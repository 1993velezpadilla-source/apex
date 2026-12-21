#include "PluginChainCore.h"

#include "../PluginSandboxCore/SandboxedPluginProxyCore.h"

namespace DAW {

namespace
{
PluginSandboxPreparation sandboxPreparationFromInsertOptions(
    const PluginInsertOptions& options)
{
    PluginSandboxPreparation preparation;
    const auto& layout = options.restoredLayoutTree;
    if (layout.isValid() && layout.hasType("Layout"))
    {
        // The worker transport currently has an 8-channel physical bound.
        // A persisted layout is a hint, not permission to widen that protocol.
        const auto inputChannels = juce::jlimit(
            1, 8, static_cast<int>(layout.getProperty("mainInputChannels", 0)));
        const auto outputChannels = juce::jlimit(
            1, 8, static_cast<int>(layout.getProperty("mainOutputChannels", 0)));
        if (static_cast<int>(layout.getProperty("mainInputChannels", 0)) > 0)
            preparation.mainInputChannels = static_cast<std::uint32_t>(inputChannels);
        if (static_cast<int>(layout.getProperty("mainOutputChannels", 0)) > 0)
            preparation.mainOutputChannels = static_cast<std::uint32_t>(outputChannels);
    }
    return preparation;
}
}

#if JUCE_IOS && JUCE_PLUGINHOST_AU
// JUCE completes creation on the message thread. Neither the completion nor
// a retained audio snapshot should keep a discarded project active.
struct PluginChainCore::AudioUnitRequest
{
    int index = -1;
    std::weak_ptr<PluginInstanceCore> original;
    juce::ValueTree savedSlot;
    std::function<void()> beforeCommit;
    std::function<void(int, juce::String)> completion;
};

int PluginChainCore::resolveAudioUnitTarget(const AudioUnitRequest& request) const
{
    const auto pending = std::any_of(pendingAudioUnits_.begin(), pendingAudioUnits_.end(),
        [&request](const auto& weak) { return weak.lock().get() == &request; });
    if (!pending) return -1;
    if (request.savedSlot.isValid())
    {
        // Look up the original placeholder by identity, even when a slot
        // ahead of it has since been moved or deleted.
        for (const auto& entry : deferredRecoverySlots_)
            if (entry.second == request.savedSlot && getSlot(entry.first) == nullptr)
                return entry.first;
        return -1;
    }
    if (request.index == -1) return (int) slots_.size();
    const auto original = request.original.lock();
    return original && getSlot(request.index) == original.get() ? request.index : -1;
}

void PluginChainCore::loadAudioUnitAsync(int index, const juce::PluginDescription& desc,
                                        juce::AudioPluginFormatManager& manager,
                                        std::function<void(int, juce::String)> completion,
                                        juce::ValueTree savedSlot,
                                        std::function<void()> beforeCommit)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const auto weakChain = weak_from_this();
    const auto deferred = deferredRecoverySlots_.find(index);
    const bool validTarget = savedSlot.isValid()
        ? deferred != deferredRecoverySlots_.end() && deferred->second == savedSlot
        : index == -1 || getSlot(index) != nullptr;

    if (!validTarget || weakChain.expired() || sampleRate_ <= 0 || blockSize_ <= 0
        || !isAudioUnit(desc) || desc.fileOrIdentifier.isEmpty() || desc.isInstrument)
    {
        if (completion) completion(-1, "Audio Unit effect or destination unavailable.");
        return;
    }

    // Supersede an older replacement for this target only. Other saved
    // effects and independent append requests may finish in any order.
    pendingAudioUnits_.erase(std::remove_if(pendingAudioUnits_.begin(), pendingAudioUnits_.end(),
        [this, index](const auto& weak)
        {
            const auto other = weak.lock();
            return !other || (index >= 0 && other->index >= 0
                              && resolveAudioUnitTarget(*other) == index);
        }), pendingAudioUnits_.end());
    auto request = std::make_shared<AudioUnitRequest>();
    request->index = index;
    if (index >= 0) request->original = slots_[(size_t) index];
    request->savedSlot = savedSlot;
    request->beforeCommit = std::move(beforeCommit);
    request->completion = std::move(completion);
    pendingAudioUnits_.push_back(request);

    try
    {
        manager.createPluginInstanceAsync(desc, sampleRate_, blockSize_,
            [weakChain, request](std::unique_ptr<juce::AudioPluginInstance> instance,
                                 const juce::String& creationError)
            {
                JUCE_ASSERT_MESSAGE_THREAD
                const auto chain = weakChain.lock();
                int installed = -1;
                juce::String error;
                if (!chain)
                    error = "The destination track was closed.";
                else if (!instance)
                    error = creationError.isEmpty() ? juce::String("Could not open Audio Unit.") : creationError;
                else
                    installed = chain->installAudioUnit(*request, std::move(instance), error);
                if (auto done = std::move(request->completion))
                    done(installed, error);
            });
    }
    catch (...)
    {
        if (auto done = std::move(request->completion))
            done(-1, "Could not start Audio Unit creation.");
    }
}

int PluginChainCore::installAudioUnit(const AudioUnitRequest& request,
                                      std::unique_ptr<juce::AudioPluginInstance> instance,
                                      juce::String& error)
{
    const int target = resolveAudioUnitTarget(request);
    const auto fail = [&error](juce::String message) { error = std::move(message); return -1; };
    if (target < 0) return fail("Audio Unit destination changed.");
    if (sampleRate_ <= 0 || blockSize_ <= 0 || offlinePrepared_)
        return fail("Audio engine is unavailable.");

    // Negotiate the current route (it may have changed since creation).
    // Preparation and preset loading take place off the live graph and
    // outside the realtime admission gate, before registering automation.
    std::shared_ptr<PluginInstanceCore> candidate;
    const auto& saved = request.savedSlot;
    auto bypass = std::make_unique<BypassCrossfadeCore>();
    bypass->prepare(sampleRate_);
    try
    {
        if (instance->getBusCount(true) < 1 || instance->getBusCount(false) < 1)
            return fail("The Audio Unit must have audio input and output buses.");
        logInstantiationDiag(instance.get(), "loadAudioUnitAsync");
        candidate = makeSharedPlugin(std::move(instance));
        attachPlayhead(candidate.get());
        if (const auto layout = saved.getChildWithName("Layout"); layout.isValid())
            candidate->applyRestoredLayout(layout);
        candidate->prepare(sampleRate_, blockSize_, getEnabledAuxInputBusesForSlot(target));
        if (!candidate->isPrepared())
            return fail("The Audio Unit could not prepare for this audio route.");

        if (saved.isValid())
        {
            candidate->setPluginInstanceId(saved.getProperty("pluginInstanceId", "").toString());
            const bool bypassed = saved.getProperty("bypassed", false);
            candidate->setBypassed(bypassed);
            bypass->setTargetBypassed(bypassed);
            candidate->setSlotMixNormalized((float) saved.getProperty("slotMixNormalized", 1.0f));
            candidate->setSlotMixBypass((bool) saved.getProperty("slotMixBypass", false));
            const auto data = saved.getChildWithName("State").getProperty("data", "").toString();
            if (data.isNotEmpty())
            {
                juce::MemoryOutputStream decoded;
                if (!juce::Base64::convertFromBase64(decoded, data))
                    return fail("Invalid saved Audio Unit state.");
                juce::MemoryBlock state(decoded.getData(), decoded.getDataSize());
                if (!candidate->restorePluginState(state, error))
                    return fail(error.isNotEmpty() ? error : juce::String("Audio Unit rejected saved state."));
            }
        }
    }
    catch (...)
    {
        return fail("Audio Unit failed during preparation or state restoration.");
    }

    if (resolveAudioUnitTarget(request) != target) return fail("Audio Unit destination changed.");
    if (request.beforeCommit) request.beforeCommit();
    if (resolveAudioUnitTarget(request) != target) return fail("Audio Unit destination changed.");
    {
        ControlEditScope edit(*this);
        if (!edit) return fail("Audio engine busy. Please retry.");
        if (request.index == -1)
        {
            slots_.push_back(std::move(candidate));
            bypassCores_.push_back(std::move(bypass));
        }
        else
        {
            if (auto& old = slots_[(size_t) target])
            {
                removeSlotAutomation(target);
                old->closeEditor();
                retiredSlots_.push_back(std::move(old));
            }
            retireBypassCore(std::move(bypassCores_[(size_t) target]));
            slots_[(size_t) target] = std::move(candidate);
            bypassCores_[(size_t) target] = std::move(bypass);
            deferredRecoverySlots_.erase(target);
        }
        prepareSidechainScratchCapacity(blockSize_);
        refreshAutomationContexts();
        publishSnapshot();
    }
    notifyChanged();
    return target;
}
#endif

int PluginChainCore::appendSandboxedPlugin(const juce::PluginDescription& description,
                                           juce::String& errorMsg,
                                           const PluginSandboxPreparation& preparationIn,
                                           bool publishAndNotify)
{
#if JUCE_ANDROID
    juce::ignoreUnused(description, preparationIn, publishAndNotify);
    errorMsg = "Sandboxing is not supported on Android. Use an in-process native plugin.";
    return -1;
#else

    if (sampleRate_ <= 0.0 || blockSize_ <= 0)
    {
        errorMsg = "Audio engine is not prepared yet.";
        return -1;
    }

    if (description.fileOrIdentifier.isEmpty()
        || description.pluginFormatName != "VST3")
    {
        errorMsg = "Sandboxed slots currently accept exact VST3 components only.";
        return -1;
    }

    if (description.isInstrument)
    {
        errorMsg = "Sandboxed instrument/MIDI plugins are not supported yet; choose InProcess explicitly.";
        return -1;
    }

    PluginSandboxPreparation preparation = preparationIn;
    preparation.sampleRate = sampleRate_;
    // The chain's prepared block size is the MAXIMUM host callback size. The
    // sandbox quantum Q (blockSamples) keeps the caller-provided value; a
    // larger host callback is reblocked into exact Q-sample worker quanta.
    if (preparation.maximumHostBlockSamples == 0)
        preparation.maximumHostBlockSamples = static_cast<std::uint32_t>(blockSize_);
    if (preparation.mainInputChannels == 0)
        preparation.mainInputChannels = 2;
    if (preparation.mainOutputChannels == 0)
        preparation.mainOutputChannels = 2;

    auto proxy = std::make_unique<SandboxedPluginProxyCore>(description);

    // Phase E2B: canonical APEX automation delivery for sandboxed slots uses
    // the frozen E2A sidecar transport. E2A is opt-in and must be enabled
    // BEFORE the proxy's first prepare (frozen E2A contract). The default
    // stays disabled for every other E2A consumer.
    {
        juce::String automationEnableError;
        proxy->enableAutomationTransport(automationEnableError);
    }

    const auto result = proxy->prepare(preparation);
    if (result != SandboxedPluginProxyCore::PrepareResult::Prepared)
    {
        errorMsg = proxy->processDiagnostics().error.isNotEmpty()
            ? proxy->processDiagnostics().error
            : juce::String("Sandboxed plugin failed to prepare (result=")
                + juce::String(static_cast<int>(result)) + ")";
        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "PluginChainCore::appendSandboxedPlugin failure"
                " plugin=\"" + description.name + "\""
                " error=\"" + errorMsg + "\"");
        return -1;
    }

    auto wrapped = makeSharedSandboxedPlugin(std::move(proxy));

    // Mirror the in-process appendPlugin flow: prepare the slot through the
    // chain's normal lifecycle so the published snapshot observes a prepared,
    // processable slot. The proxy is already prepared; prepareSandboxed skips
    // the worker restart for an identical rate/block configuration.
    wrapped->prepare(sampleRate_, blockSize_, getEnabledAuxInputBusesForSlot((int) slots_.size()));
    if (! wrapped->isPrepared())
    {
        errorMsg = "Sandboxed plugin failed during chain prepare and was not inserted.";
        return -1;
    }

    // Sidechain and parent-side editor features remain unsupported for this
    // sandbox path. E2B automation context is configured after insertion below.
    // The proxy is the sole bypass authority, so this slot publishes a null
    // chain bypass core.
    const int slotIndex = static_cast<int>(slots_.size());
    slots_.push_back(std::move(wrapped));
    bypassCores_.push_back(nullptr);
    prepareSidechainScratchCapacity(blockSize_);

    // The sandbox worker is already prepared at this point, so configure the
    // slot only now: this builds the E2B ordinal bindings and seeds them from
    // the actual worker values. configureSlotAutomation intentionally returns
    // after the slot context for sandboxed slots because no parent-side
    // AudioProcessor exists to register with the APEX parameter registry.
    configureSlotAutomation(slots_[static_cast<std::size_t>(slotIndex)].get(),
                            slotIndex);

    if (publishAndNotify)
    {
        publishSnapshot();
        notifyChanged();
    }
    PluginScanAuditLogCore::appendLine(
        "plugin_ui_flow.log",
        "PluginChainCore::appendSandboxedPlugin success"
            " plugin=\"" + description.name + "\""
            + " slotIndex=" + juce::String((int) slots_.size() - 1)
            + " slotCount=" + juce::String((int) slots_.size()));
    return (int) slots_.size() - 1;
#endif
}

bool PluginChainCore::loadSandboxedPlugin(int slotIndex,
                                          const juce::PluginDescription& description,
                                          const PluginInsertOptions& options,
                                          juce::String& errorMsg)
{
#if JUCE_ANDROID
    juce::ignoreUnused(slotIndex, description, options);
    errorMsg = "Android does not support Windows plugin sandboxing.";
    return false;
#else

    if (slotIndex < 0)
    {
        errorMsg = "Invalid plugin slot index for sandbox replacement.";
        return false;
    }

    if (! getEnabledAuxInputBusesForSlot(slotIndex).isEmpty())
    {
        errorMsg = "Sandboxed sidechain plugins are not supported while an active sidechain is assigned.";
        return false;
    }

    // Build the replacement through the existing appendSandboxedPlugin path.
    // It constructs only the parent proxy and starts the worker; it never asks
    // the parent format manager to create an AudioPluginInstance. Publication
    // is suppressed until the candidate occupies the requested slot.
    const int originalSlotCount = static_cast<int>(slots_.size());
    const int candidateIndex = appendSandboxedPlugin(
        description, errorMsg, sandboxPreparationFromInsertOptions(options), false);
    if (candidateIndex < 0)
        return false;

    jassert(candidateIndex == originalSlotCount);
    if (slots_.empty() || bypassCores_.empty())
    {
        errorMsg = "Sandbox replacement candidate was not retained by the chain.";
        return false;
    }

    // Detach the temporary end-slot bookkeeping before rebinding the same
    // PluginInstanceCore to its requested stable slot index.  The sandbox
    // worker/proxy remains the same object throughout this move.
    removeSlotAutomation(candidateIndex);
    auto candidate = std::move(slots_.back());
    slots_.pop_back();
    bypassCores_.pop_back();

    if (slotIndex < static_cast<int>(slots_.size()))
    {
        if (slots_[static_cast<std::size_t>(slotIndex)] != nullptr)
        {
            removeSlotAutomation(slotIndex);
            slots_[static_cast<std::size_t>(slotIndex)]->closeEditor();
            retiredSlots_.push_back(std::move(slots_[static_cast<std::size_t>(slotIndex)]));
            retireBypassCore(std::move(bypassCores_[static_cast<std::size_t>(slotIndex)]));
        }

        slots_[static_cast<std::size_t>(slotIndex)] = std::move(candidate);
        bypassCores_[static_cast<std::size_t>(slotIndex)] = nullptr;
    }
    else
    {
        while (static_cast<int>(slots_.size()) < slotIndex)
        {
            slots_.push_back(nullptr);
            auto bypassCore = std::make_unique<BypassCrossfadeCore>();
            bypassCore->prepare(sampleRate_);
            bypassCores_.push_back(std::move(bypassCore));
        }
        slots_.push_back(std::move(candidate));
        bypassCores_.push_back(nullptr);
    }

    configureSlotAutomation(slots_[static_cast<std::size_t>(slotIndex)].get(), slotIndex);
    prepareSidechainScratchCapacity(blockSize_);
    refreshAutomationContexts();

    if (options.publishAndNotify)
    {
        publishSnapshot();
        notifyChanged();
    }

    PluginScanAuditLogCore::appendLine(
        "plugin_ui_flow.log",
        "PluginChainCore::loadSandboxedPlugin success"
            " slotIndex=" + juce::String(slotIndex)
            + " plugin=\"" + description.name + "\""
            + " slotCount=" + juce::String(static_cast<int>(slots_.size())));
    return true;
#endif
}

std::shared_ptr<PluginInstanceCore> PluginChainCore::makeSharedSandboxedPlugin(
    std::unique_ptr<SandboxedPluginProxyCore> proxy)
{
#if JUCE_ANDROID
    juce::ignoreUnused(proxy);
    return {};
#else

    return std::shared_ptr<PluginInstanceCore>(
        new PluginInstanceCore(std::move(proxy)),
        [](PluginInstanceCore* p)
        {
            auto* mm = juce::MessageManager::getInstanceWithoutCreating();
            if (mm != nullptr && mm->isThisTheMessageThread())
            {
                delete p;
            }
            else if (mm != nullptr && retirePluginForMessageThreadDeletion(p))
            {
                // Queued — drainRetiredPlugins() deletes on the message thread.
            }
            else
            {
                // Static teardown or retire queue exhausted: leak with a
                // diagnostic instead of risking realtime destruction.
                jassertfalse;
            }
        });
#endif
}

void PluginChainCore::pollSandboxHealth()
{
#if JUCE_ANDROID
    // No worker processes or sandbox health polling on Android.
#else

    for (auto& slot : slots_)
    {
        // Keep the owning instance alive for the entire control-plane
        // recovery-completion handshake. The proxy retains no raw callback
        // into PluginInstanceCore, so chain removal cannot leave a dangling
        // recovery target.
        auto slotOwner = slot;
        if (slotOwner == nullptr || ! slotOwner->isSandboxed())
            continue;
        if (auto* proxy = slotOwner->getSandboxProxy())
        {
            proxy->pollHealthAndRecover();
            if (proxy->recoveryCompletionPending())
                slotOwner->completeSandboxRecovery();
        }
    }
#endif
}

} // namespace DAW
