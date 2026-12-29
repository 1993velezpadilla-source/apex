#pragma once
#include <JuceHeader.h>
#include "PluginPlayheadInfoCore.h"
#include "HostedPluginIsolationCore.h"
#include "../ClipCore/Clip.h"
#include "../AudioEngineCore/TrackFreezeEdits.h"
#include "../CommandCore/PluginEditHistory.h"
#include "../PluginSafetyCore/PluginSafeLoadWrapperCore.h"
#include "../PluginSafetyCore/PluginSehGuardCore.h"
#include "../PluginStorageCore/PluginDescriptionPersistenceCore.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <functional>
#include <stdexcept>
#include <memory>
#include <limits>
#include <unordered_map>
#include <vector>

namespace DAW {

class ClipRegionPluginCore
{
public:
    ClipRegionPluginCore() = default;

    struct LoadResult
    {
        bool success = false;
        juce::String message;
        juce::AudioPluginInstance* instance = nullptr;
        bool reusedExisting = false;
    };

    struct Entry : private juce::AudioProcessorListener
    {
        juce::String instanceId;
        ClipID clipId;
        juce::PluginDescription description;
        std::unique_ptr<juce::AudioPluginInstance> instance;
        std::unique_ptr<juce::AudioProcessorEditor> editor;
        double sampleRate = 44100.0;
        int blockSize = 512;
        std::atomic<bool> bypassed { false };   // atomic: read on the audio thread via the published snapshot
        // Prepared on the message thread; never resize or negotiate buses in DSP.
        juce::AudioBuffer<float> processScratch;
        int processWidth = 0;
        int mainInputChannels = 0;
        int mainOutputChannels = 0;
        std::atomic<bool> processFaulted { false };
        juce::MemoryBlock unresolvedState;      // opaque state retained when plugin is missing

        ~Entry() override
        {
            if (listening_ && instance) instance->removeListener(this);
        }

    private:
        friend class ClipRegionPluginCore;
        PluginParameterHistory history_;
        juce::Component::SafePointer<juce::AudioProcessorEditor> openEditor_;
        bool listening_ = false, current_ = false;

        void bindHistory(const PluginEdit::Target& route)
        {
            if (!instance || listening_) return;
            history_.bind(route, instance.get(), clipId, instanceId);
            instance->addListener(this);
            listening_ = true;
        }

        static bool isEditable(juce::AudioProcessorParameter* param)
        {
            // JUCE reserves category group 2 for meter readouts.
            return param != nullptr && (static_cast<int>(param->getCategory()) >> 16) != 2;
        }

        void audioProcessorParameterChanged(juce::AudioProcessor* processor, int index, float value) override
        {
            if (!PluginParameterHistory::onMessageThread() || !current_) return;
            if (auto* param = processor->getParameters()[index]; isEditable(param))
            {
                TrackFreezeEdits::touchClipFx(clipId);
                history_.value(*param, index, value, openEditor_ != nullptr || processor->getActiveEditor() != nullptr);
            }
        }

        void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor* processor, int index) override
        {
            gesture(processor, index, true);
        }

        void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor* processor, int index) override
        {
            gesture(processor, index, false);
        }

        void gesture(juce::AudioProcessor* processor, int index, bool starting)
        {
            if (!PluginParameterHistory::onMessageThread() || !current_) return;
            if (auto* param = processor->getParameters()[index]; isEditable(param))
                history_.gesture(*param, index, starting);
        }

        void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails&) override {}
    };

    struct EntryInfo
    {
        juce::String instanceId;
        juce::String name;
        juce::String manufacturer;
        juce::String format;
        bool bypassed = false;
    };

    struct EntryStateSnapshot
    {
        juce::String instanceId;
        juce::PluginDescription description;
        juce::MemoryBlock state;
        bool bypassed = false;
        bool unresolved = false;
    };

    using ClipStateSnapshot = std::vector<EntryStateSnapshot>;

    void setPlayheadInfoCore(PluginPlayheadInfoCore* playheadInfo) noexcept
    {
        playheadInfo_ = playheadInfo;
        for (auto& [id, entries] : entriesByClip_)
            for (auto& entry : entries)
                if (entry && entry->instance)
                    entry->instance->setPlayHead(playheadInfo_ ? playheadInfo_->getPlayhead() : nullptr);
    }

    void prepare(double sampleRate, int blockSize)
    {
        ++editPreparationGeneration_;
        sampleRate_ = sampleRate;
        blockSize_ = blockSize;
        offlinePrepared_ = false;
        scratchMidi_.clear();

        for (auto& [id, entries] : entriesByClip_)
        {
            for (auto& entry : entries)
            {
                if (!entry || !entry->instance) continue;
                entry->sampleRate = sampleRate_;
                entry->blockSize = blockSize_;
                entry->instance->setRateAndBufferSizeDetails(sampleRate_, blockSize_);
                DBG("[APEX-DIAG-PREPARE] plugin=" << entry->instance->getName()
                    << " sampleRate=" << sampleRate_
                    << " blockSize=" << blockSize_
                    << " calledFrom=" << __FUNCTION__);
                const auto result = safelyPrepareToPlay(entry->instance.get(), sampleRate_, blockSize_);
                if (!result.succeeded)
                {
                    entry->processFaulted.store(true, std::memory_order_release);
                    if (!entry->bypassed.exchange(true, std::memory_order_acq_rel))
                        TrackFreezeEdits::touchClipFx(entry->clipId);
                    continue;
                }
                configureEntryProcessBuffers(*entry);
            }
        }
    }

    void prepareForOffline(double sampleRate, int blockSize)
    {
        if (sampleRate <= 0.0 || blockSize <= 0)
        {
            jassertfalse;
            return;
        }

        ++editPreparationGeneration_;
        sampleRate_ = sampleRate;
        blockSize_ = blockSize;
        offlinePrepared_ = true;
        scratchMidi_.clear();

        for (auto& [id, entries] : entriesByClip_)
        {
            juce::ignoreUnused(id);
            for (auto& entry : entries)
            {
                if (!entry || !entry->instance) continue;
                entry->sampleRate = sampleRate_;
                entry->blockSize = blockSize_;
                entry->instance->releaseResources();
                entry->instance->setNonRealtime(true);
                entry->instance->setRateAndBufferSizeDetails(sampleRate_, blockSize_);
                DBG("[APEX-DIAG-PREPARE] plugin=" << entry->instance->getName()
                    << " sampleRate=" << sampleRate_
                    << " blockSize=" << blockSize_
                    << " calledFrom=" << __FUNCTION__);
                const auto result = safelyPrepareToPlay(entry->instance.get(), sampleRate_, blockSize_);
                if (!result.succeeded)
                {
                    entry->processFaulted.store(true, std::memory_order_release);
                    if (!entry->bypassed.exchange(true, std::memory_order_acq_rel))
                        TrackFreezeEdits::touchClipFx(entry->clipId);
                    continue;
                }
                configureEntryProcessBuffers(*entry);
            }
        }
    }

    void restoreRealtimePrepare(double sampleRate, int blockSize)
    {
        if (sampleRate <= 0.0 || blockSize <= 0)
            return;

        ++editPreparationGeneration_;
        sampleRate_ = sampleRate;
        blockSize_ = blockSize;
        offlinePrepared_ = false;
        scratchMidi_.clear();

        for (auto& [id, entries] : entriesByClip_)
        {
            juce::ignoreUnused(id);
            for (auto& entry : entries)
            {
                if (!entry || !entry->instance) continue;
                entry->sampleRate = sampleRate_;
                entry->blockSize = blockSize_;
                entry->instance->releaseResources();
                entry->instance->setNonRealtime(false);
                entry->instance->setRateAndBufferSizeDetails(sampleRate_, blockSize_);
                DBG("[APEX-DIAG-PREPARE] plugin=" << entry->instance->getName()
                    << " sampleRate=" << sampleRate_
                    << " blockSize=" << blockSize_
                    << " calledFrom=" << __FUNCTION__);
                const auto result = safelyPrepareToPlay(entry->instance.get(), sampleRate_, blockSize_);
                if (!result.succeeded)
                {
                    entry->processFaulted.store(true, std::memory_order_release);
                    if (!entry->bypassed.exchange(true, std::memory_order_acq_rel))
                        TrackFreezeEdits::touchClipFx(entry->clipId);
                    continue;
                }
                configureEntryProcessBuffers(*entry);
            }
        }
    }

    void releaseResources()
    {
        ++editPreparationGeneration_;
        for (auto& [id, entries] : entriesByClip_)
            for (auto& entry : entries)
                if (entry && entry->instance)
                    entry->instance->releaseResources();
    }

    LoadResult loadForClip(const ClipID& clipId,
                           const juce::PluginDescription& desc,
                           juce::AudioPluginFormatManager& formatManager,
                           bool publishImmediately = true)
    {
        jassert(sampleRate_ > 0.0 && "sampleRate_ read before prepareToPlay");
        jassert(blockSize_  > 0   && "blockSize_ read before prepareToPlay");
        if (sampleRate_ <= 0.0 || blockSize_ <= 0)
            return { false, "Audio engine is not prepared yet.", nullptr, false };

        auto loaded = PluginSafeLoadWrapperCore::createPluginInstance(
            formatManager, desc, sampleRate_, blockSize_, "clip_region_plugin");

        if (!loaded.instance)
            return { false,
                     loaded.userFacingMessage.isNotEmpty() ? loaded.userFacingMessage : "Could not load clip-region plugin.",
                     nullptr,
                     false };

        loaded.instance->setPlayHead(playheadInfo_ ? playheadInfo_->getPlayhead() : nullptr);
        loaded.instance->setRateAndBufferSizeDetails(sampleRate_, blockSize_);
        DBG("[APEX-DIAG-INSTANTIATE] track=" << clipId
            << " isMaster=NO"
            << " plugin=" << loaded.instance->getName()
            << " ptr=0x" << juce::String::toHexString((juce::pointer_sized_int)loaded.instance.get())
            << " inputChannels=" << loaded.instance->getTotalNumInputChannels()
            << " outputChannels=" << loaded.instance->getTotalNumOutputChannels()
            << " mainInputLayout=" << (loaded.instance->getBusCount(true) > 0
                ? loaded.instance->getChannelLayoutOfBus(true, 0).getDescription() : juce::String("none"))
            << " mainOutputLayout=" << (loaded.instance->getBusCount(false) > 0
                ? loaded.instance->getChannelLayoutOfBus(false, 0).getDescription() : juce::String("none")));
        DBG("[APEX-DIAG-PREPARE] plugin=" << loaded.instance->getName()
            << " sampleRate=" << sampleRate_
            << " blockSize=" << blockSize_
            << " calledFrom=" << __FUNCTION__);
        if (!safelyPrepareToPlay(loaded.instance.get(), sampleRate_, blockSize_).succeeded)
            return { false, "Clip plugin failed during prepareToPlay.", nullptr, false };

        auto entry = std::make_shared<Entry>();
        entry->instanceId = makeInstanceId(clipId);
        entry->clipId = clipId;
        entry->description = desc;
        entry->sampleRate = sampleRate_;
        entry->blockSize = blockSize_;
        entry->instance = std::move(loaded.instance);
        configureEntryProcessBuffers(*entry);

        auto* raw = entry.get();
        entriesByClip_[clipId].push_back(std::move(entry));
        if (publishImmediately) publishEntries();

        DBG("[ClipRegionPlugin] loaded dedicated plugin=" << desc.name << " clipId=" << clipId);
        return { true, {}, raw->instance.get(), false };
    }

    // Visit the session-owned entries on the message thread, including bypassed clips.
    template<typename Visitor>
    void visitLoadedProcessors(Visitor&& visit) const
    {
        for (const auto& group : entriesByClip_)
            for (const auto& entry : group.second)
                if (entry && entry->instance) visit(entry->instance.get());
    }

    Entry* findEntryById(const ClipID& clipId, const juce::String& instanceId)
    {
        auto it = entriesByClip_.find(clipId);
        if (it == entriesByClip_.end()) return nullptr;

        for (auto& entry : it->second)
            if (entry != nullptr && entry->instanceId == instanceId)
                return entry.get();

        return nullptr;
    }

    // The native editor is owned by a separate document window. The host's
    // guarded createEditor() path doesn't populate JUCE's active editor field.
    void observeEditor(const ClipID& clipId, const juce::String& instanceId, juce::AudioProcessorEditor* editor)
    {
        if (auto* entry = findEntryById(clipId, instanceId); entry && entry->instance)
        {
            entry->history_.refresh(entry->instance.get());
            entry->openEditor_ = editor;
        }
    }

    std::vector<EntryInfo> getEntriesForClip(const ClipID& clipId) const
    {
        std::vector<EntryInfo> result;
        auto it = entriesByClip_.find(clipId);
        if (it == entriesByClip_.end()) return result;

        for (const auto& entry : it->second)
        {
            if (!entry) continue;
            result.push_back({ entry->instanceId,
                               entry->description.name + (entry->instance ? (entry->processFaulted.load(std::memory_order_acquire)
                                   ? juce::String(" [DSP disabled]") : juce::String())
                               : juce::String(" [Missing]")),
                               entry->description.manufacturerName,
                               entry->description.pluginFormatName,
                               entry->bypassed.load (std::memory_order_acquire) });
        }

        return result;
    }

    /** Capture a detached message-thread snapshot of one clip's plugin chain. */
    ClipStateSnapshot captureClipState(const ClipID& clipId) const
    {
        ClipStateSnapshot snapshot;
        auto it = entriesByClip_.find(clipId);
        if (it == entriesByClip_.end())
            return snapshot;

        snapshot.reserve(it->second.size());
        for (const auto& entry : it->second)
        {
            if (!entry) continue;

            EntryStateSnapshot saved;
            saved.instanceId = entry->instanceId;
            saved.description = entry->description;
            saved.bypassed = entry->bypassed.load(std::memory_order_acquire);
            if (entry->instance) entry->instance->getStateInformation(saved.state);
            else
            {
                saved.state = entry->unresolvedState;
                saved.unresolved = true;
            }
            snapshot.push_back(std::move(saved));
        }
        return snapshot;
    }


    /** Capture all per-clip chains. Fail the project save rather than discard an FX state. */
    bool captureProjectState(juce::ValueTree& state, juce::String& error) const
    {
        jassert(juce::MessageManager::existsAndIsCurrentThread());
        error.clear();
        state = juce::ValueTree("ClipRegionPlugins");
        for (const auto& [clipId, entries] : entriesByClip_)
        {
            juce::ValueTree clipNode("ClipFxClip");
            clipNode.setProperty("clipId", clipId, nullptr);
            for (const auto& entry : entries)
            {
                if (!entry) continue;
                juce::MemoryBlock blob = entry->unresolvedState;
                if (entry->instance)
                {
                    try
                    {
                        blob.reset();
                        entry->instance->getStateInformation(blob);
                    }
                    catch (const std::exception& e)
                    {
                        error = "Clip '" + clipId + "' FX '" + entry->description.name
                            + "' capture failed: " + juce::String(e.what());
                        state = {};
                        return false;
                    }
                    catch (...)
                    {
                        error = "Clip '" + clipId + "' FX '" + entry->description.name + "' capture failed";
                        state = {};
                        return false;
                    }
                }
                juce::ValueTree slot("ClipFxSlot");
                slot.setProperty("instanceId", entry->instanceId, nullptr);
                slot.setProperty("bypassed", entry->bypassed.load(std::memory_order_acquire), nullptr);
                slot.addChild(PluginDescriptionPersistenceCore::toValueTree(entry->description), -1, nullptr);
                juce::ValueTree savedState("State");
                savedState.setProperty("data", blob.getSize() > 0
                    ? juce::Base64::toBase64(blob.getData(), blob.getSize()) : juce::String(), nullptr);
                slot.addChild(savedState, -1, nullptr);
                clipNode.addChild(slot, -1, nullptr);
            }
            if (clipNode.getNumChildren() > 0)
                state.addChild(clipNode, -1, nullptr);
        }
        return true;
    }

    /** Parse and validate first; missing processors become lossless silent placeholders. */
    bool restoreProjectState(const juce::ValueTree& state,
                             juce::AudioPluginFormatManager& formatManager,
                             const std::function<bool(const ClipID&)>& clipExists,
                             juce::String& diagnostic,
                             const juce::KnownPluginList* registry = nullptr)
    {
        jassert(juce::MessageManager::existsAndIsCurrentThread());
        diagnostic.clear();
        if (!state.isValid())
        {
            clearAllEntries(); // old projects had no clip-region FX records
            return true;
        }
        if (!state.hasType("ClipRegionPlugins"))
        {
            diagnostic = "Invalid ClipRegionPlugins project node";
            return false;
        }
        std::vector<std::pair<ClipID, EntryStateSnapshot>> parsed;
        juce::StringArray seenIds;
        for (int c = 0; c < state.getNumChildren(); ++c)
        {
            const auto clipNode = state.getChild(c);
            const ClipID clipId = clipNode.getProperty("clipId").toString();
            if (!clipNode.hasType("ClipFxClip") || clipId.isEmpty()
                || (clipExists && !clipExists(clipId)))
            {
                diagnostic = "Invalid or missing clip FX owner: " + clipId;
                return false;
            }
            for (int i = 0; i < clipNode.getNumChildren(); ++i)
            {
                const auto slot = clipNode.getChild(i);
                const auto descNode = slot.getChildWithName("Description");
                const auto dataNode = slot.getChildWithName("State");
                EntryStateSnapshot saved;
                saved.instanceId = slot.getProperty("instanceId").toString();
                if (!slot.hasType("ClipFxSlot") || saved.instanceId.isEmpty()
                    || seenIds.contains(saved.instanceId) || !descNode.isValid()
                    || !dataNode.isValid())
                {
                    diagnostic = "Malformed or duplicate clip FX instance: " + saved.instanceId;
                    return false;
                }
                seenIds.add(saved.instanceId);
                saved.description = PluginDescriptionPersistenceCore::fromValueTree(descNode);
                if ((bool)slot.getProperty("portableSlot", false))
                    saved.description = PluginDescriptionPersistenceCore::resolvePortableClass(saved.description, registry);
                if (saved.description.pluginFormatName.isEmpty()
                    || saved.description.fileOrIdentifier.isEmpty())
                {
                    diagnostic = "Invalid clip FX plugin identity: " + saved.instanceId;
                    return false;
                }
                saved.bypassed = (bool) slot.getProperty("bypassed", false);
                const auto base64 = dataNode.getProperty("data").toString();
                if (base64.isNotEmpty())
                {
                    juce::MemoryOutputStream decoded;
                    if (!juce::Base64::convertFromBase64(decoded, base64))
                    {
                        diagnostic = "Invalid clip FX Base64 state: " + saved.instanceId;
                        return false;
                    }
                    saved.state = juce::MemoryBlock(decoded.getData(), decoded.getDataSize());
                }
                parsed.emplace_back(clipId, std::move(saved));
            }
        }

        clearAllEntries();
        for (const auto& [clipId, saved] : parsed)
        {
            // Bind history only after the saved ID and initial parameter state are restored.
            const auto loaded = loadForClip(clipId, saved.description, formatManager, false);
            bool usable = loaded.success && loaded.instance != nullptr;
            if (usable && saved.state.getSize() > 0)
            {
                try
                {
                    if (saved.state.getSize() > static_cast<size_t>(std::numeric_limits<int>::max()))
                        throw std::runtime_error("Clip FX state exceeds int range");
                    loaded.instance->setStateInformation(saved.state.getData(),
                                                         static_cast<int>(saved.state.getSize()));
                }
                catch (...) { usable = false; }
            }
            if (usable)
            {
                if (auto* entry = findEntryByInstance(clipId, loaded.instance))
                {
                    entry->instanceId = saved.instanceId;
                    entry->bypassed.store(saved.bypassed, std::memory_order_release);
                }
            }
            else
            {
                if (loaded.instance)
                    if (auto* entry = findEntryByInstance(clipId, loaded.instance))
                        removeEntry(clipId, entry->instanceId);
                auto unresolved = std::make_shared<Entry>();
                unresolved->instanceId = saved.instanceId;
                unresolved->clipId = clipId;
                unresolved->description = saved.description;
                unresolved->bypassed.store(saved.bypassed, std::memory_order_release);
                unresolved->unresolvedState = saved.state;
                entriesByClip_[clipId].push_back(std::move(unresolved));
                if (diagnostic.isNotEmpty()) diagnostic += "; ";
                diagnostic += "Clip '" + clipId + "' plugin '" + saved.description.name
                    + "' missing: opaque state preserved";
            }
        }
        publishEntries();
        return true;
    }

    /** Must be called with realtime callbacks suspended and drained. */
    void clearAllEntries()
    {
        entriesByClip_.clear();
        publishEntries();
    }

    // Keep the actual prepared processors alive across a stopped-transport
    // structural edit. This preserves runtime history (delay lines, detector
    // state, etc.) that getStateInformation() need not serialize.
    struct RetainedEditChain
    {
        ClipID owner;
        double sampleRate = 0.0;
        int blockSize = 0;
        uint64_t generation = 0;
        std::vector<std::shared_ptr<Entry>> entries;
    };

    RetainedEditChain retainEditChain(const ClipID& clipId) const
    {
        RetainedEditChain result{clipId,sampleRate_,blockSize_,editPreparationGeneration_,{}};
        if (auto it=entriesByClip_.find(clipId); it!=entriesByClip_.end())
            result.entries=it->second;
        return result;
    }

    // No reload, prepareToPlay, or preset restoration on the rollback path.
    // An engine reconfiguration invalidates the retained runtime history.
    bool canRestoreRetainedEditChain(const RetainedEditChain& chain) const
    {
        if (chain.owner.isEmpty() || chain.entries.empty()
            || chain.sampleRate!=sampleRate_ || chain.blockSize!=blockSize_
            || chain.generation!=editPreparationGeneration_
            || entriesByClip_.find(chain.owner)!=entriesByClip_.end()) return false;
        for (const auto& entry:chain.entries)
            if (!entry || entry->clipId!=chain.owner) return false;
        return true;
    }

    bool restoreRetainedEditChain(const RetainedEditChain& chain)
    {
        if (!canRestoreRetainedEditChain(chain)) return false;
        entriesByClip_.emplace(chain.owner,chain.entries);
        publishEntries();
        return true;
    }

    /** Remove the complete runtime chain for one clip. */
    void removeAllEntriesForClip(const ClipID& clipId)
    {
        if (entriesByClip_.erase(clipId) > 0)
            publishEntries();
    }

    /** Restore one clip's chain from a detached snapshot. */
    bool restoreClipState(const ClipID& clipId,
                          const ClipStateSnapshot& snapshot,
                          juce::AudioPluginFormatManager& formatManager,
                          bool preserveInstanceIds = true)
    {
        // Keep the actual previous processors alive. Do not publish any
        // partially restored chain or attempt to reload the old plugins on failure.
        std::vector<std::shared_ptr<Entry>> previous;
        if (auto it = entriesByClip_.find(clipId); it != entriesByClip_.end())
        {
            previous = std::move(it->second);
            entriesByClip_.erase(it);
        }
        bool success = false;
        try { success = appendSnapshotEntries(clipId, snapshot, formatManager, preserveInstanceIds); }
        catch (...) { success = false; }
        if (!success)
        {
            entriesByClip_.erase(clipId);
            if (!previous.empty()) entriesByClip_[clipId] = std::move(previous);
        }
        publishEntries();
        return success;
    }

    /** Restore a single insert in place. Keep the other live processors and
        their editors intact, and publish only a fully restored chain. */
    bool insertSavedEntry(const ClipID& clipId, const EntryStateSnapshot& saved, int index,
                          juce::AudioPluginFormatManager& manager)
    {
        if (clipId.isEmpty() || index < 0 || saved.instanceId.isEmpty()) return false;
        auto existing = entriesByClip_.find(clipId);
        const bool wasMissing = existing == entriesByClip_.end();
        const auto previousSize = wasMissing ? 0u : existing->second.size();
        if (static_cast<size_t>(index) > previousSize || findEntryById(clipId, saved.instanceId)) return false;

        // appendSnapshotEntries may fail after creating the processor (e.g.
        // a rejected preset). Until the final rotation only the tail is new.
        size_t insertion = previousSize;
        try
        {
            if (appendSnapshotEntries(clipId, {saved}, manager, true))
            {
                auto& entries = entriesByClip_.at(clipId);
                std::rotate(entries.begin() + index, entries.end() - 1, entries.end());
                insertion = static_cast<size_t>(index);
                publishEntries();
                return true;
            }
        }
        catch (...) {}

        if (auto it = entriesByClip_.find(clipId); it != entriesByClip_.end())
        {
            auto& entries = it->second;
            if (entries.size() > previousSize) entries.erase(entries.begin() + insertion);
            if (wasMissing && entries.empty()) entriesByClip_.erase(it);
        }
        return false;
    }

    /** Clone a chain into a distinct clip-keyed runtime chain. */
    bool cloneClipState(const ClipID& sourceClipId,
                        const ClipID& targetClipId,
                        juce::AudioPluginFormatManager& formatManager)
    {
        return restoreClipState(targetClipId, captureClipState(sourceClipId), formatManager, false);
    }

    /** Return source-instance to target-instance IDs in chain order. */
    std::vector<std::pair<juce::String, juce::String>> getInstanceIdMapping(
        const ClipStateSnapshot& sourceSnapshot,
        const ClipID& targetClipId) const
    {
        std::vector<std::pair<juce::String, juce::String>> mapping;
        const auto targetEntries = getEntriesForClip(targetClipId);
        const auto count = juce::jmin(sourceSnapshot.size(), targetEntries.size());
        mapping.reserve(count);
        for (size_t i = 0; i < count; ++i)
            mapping.emplace_back(sourceSnapshot[i].instanceId, targetEntries[i].instanceId);
        return mapping;
    }

    bool loadPreset(const ClipID& clip, const juce::String& id, const juce::MemoryBlock& state)
    {
        auto* entry = findEntryById(clip,id);
        if (!entry || !entry->instance) return false;
        juce::MemoryBlock before;
        try { entry->instance->getStateInformation(before); }
        catch (...) { return false; }
        return PluginEdit::loadPreset(editRoute_,clip,id,before,state);
    }

    // Message-thread revision for the clip FX panel, including Undo and Redo.
    std::uint64_t editRevision() const noexcept { return editRevision_; }

    void setBypassed(const ClipID& clipId, const juce::String& instanceId, bool bypassed)
    {
        if (auto* entry = findEntryById(clipId, instanceId))
            if (entry->bypassed.exchange(bypassed, std::memory_order_acq_rel) != bypassed)
            {
                TrackFreezeEdits::touchClipFx(clipId);
                ++editRevision_;
            }
    }

    void editBypassed(const ClipID& clipId, const juce::String& instanceId, bool bypassed)
    {
        auto* entry = findEntryById(clipId, instanceId);
        if (!entry) return;
        const bool before = entry->bypassed.exchange(bypassed, std::memory_order_acq_rel);
        if (before == bypassed) return;
        TrackFreezeEdits::touchClipFx(clipId);
        ++editRevision_;
        PluginEdit::record(editRoute_, clipId, PluginEdit::Kind::Bypass, "Clip FX Bypass",
                           {{instanceId, {}, -1, float(before), float(bypassed)}}, PluginEditScope::next());
    }

    /** Move one clip's live processor to a new index without recreating it.
     *  Called on the message thread. The audio thread reads a newly published
     *  immutable ordering on its next block, while keeping every Entry alive.
     */
    bool moveEntry(const ClipID& clipId, int fromIndex, int toIndex)
    {
        auto it = entriesByClip_.find(clipId);
        if (it == entriesByClip_.end())
            return false;

        auto& entries = it->second;
        const int count = static_cast<int>(entries.size());
        if (fromIndex < 0 || fromIndex >= count
            || toIndex < 0 || toIndex >= count || fromIndex == toIndex)
            return false;

        auto moved = std::move(entries[static_cast<size_t>(fromIndex)]);
        entries.erase(entries.begin() + fromIndex);
        entries.insert(entries.begin() + toIndex, std::move(moved));
        publishEntries();
        return true;
    }

    void removeEntry(const ClipID& clipId, const juce::String& instanceId)
    {
        auto it = entriesByClip_.find(clipId);
        if (it == entriesByClip_.end()) return;

        auto& entries = it->second;
        entries.erase(std::remove_if(entries.begin(), entries.end(),
            [&instanceId](const std::shared_ptr<Entry>& entry)
            {
                return entry != nullptr && entry->instanceId == instanceId;
            }), entries.end());

        if (entries.empty())
            entriesByClip_.erase(it);
        publishEntries();
    }

    Entry* findEntry(const ClipID& clipId, const juce::PluginDescription& desc)
    {
        auto it = entriesByClip_.find(clipId);
        if (it == entriesByClip_.end()) return nullptr;

        for (auto& entry : it->second)
        {
            if (entry != nullptr
                && entry->description.name == desc.name
                && entry->description.pluginFormatName == desc.pluginFormatName
                && entry->description.fileOrIdentifier == desc.fileOrIdentifier)
                return entry.get();
        }

        return nullptr;
    }

    /** C4: audio-thread entry query — reads the published immutable snapshot
     *  (lock-free, allocation-free), never the live map. */
    bool hasPluginsForClip(const ClipID& clipId) const
    {
        auto snap = std::atomic_load_explicit (&publishedEntries_, std::memory_order_acquire);
        if (snap == nullptr)
            return false;
        auto it = snap->find (clipId);
        return it != snap->end() && ! it->second.empty();
    }

    void processClipBlock(const ClipID& clipId, juce::AudioBuffer<float>& buffer, int numSamples)
    {
        if (buffer.getNumChannels() <= 0 || numSamples <= 0 || buffer.getNumSamples() < numSamples)
        {
            jassertfalse;
            return;
        }

        if (HostedPluginIsolationCore::shouldBypassHostedDsp())
            return;

        // Hold the published snapshot for the duration of the block — entries
        // stay alive even if the message thread removes them concurrently.
        auto snap = std::atomic_load_explicit (&publishedEntries_, std::memory_order_acquire);
        if (snap == nullptr)
            return;
        auto it = snap->find (clipId);
        if (it == snap->end()) return;

        if (offlinePrepared_ && numSamples > blockSize_)
        {
            jassertfalse;
            juce::Logger::writeToLog("[EXPORT CHAIN][WARN] clip-region plugin not prepared for export block clipId=" + clipId
                + " preparedBlock=" + juce::String(blockSize_)
                + " processSamples=" + juce::String(numSamples));
            return;
        }

        scratchMidi_.clear();
        for (const auto& entry : it->second)
        {
            if (!entry || !entry->instance || entry->bypassed.load(std::memory_order_acquire))
                continue;

            // The clip engine supplies stereo, but hosted VST3/AU buses may be
            // mono, asymmetric, or include enabled auxiliary inputs. Passing a
            // fixed two-channel view directly can make the plugin read past the
            // supplied channel-pointer array and crash on the first Play block.
            // Present the full prepared bus width, with undriven aux buses
            // zeroed, and only commit processed samples if DSP succeeds.
            const int width = entry->processWidth;
            auto& scratch = entry->processScratch;
            if (width < 2 || numSamples > entry->blockSize
                || scratch.getNumChannels() < width
                || scratch.getNumSamples() < numSamples)
            {
                entry->processFaulted.store(true, std::memory_order_release);
                if (!entry->bypassed.exchange(true, std::memory_order_acq_rel))
                    TrackFreezeEdits::touchClipFx(entry->clipId);
                continue; // Keep dry clip audible; never allocate in callback.
            }

            for (int ch = 0; ch < width; ++ch)
                scratch.clear(ch, 0, numSamples);

            if (entry->mainInputChannels == 1 && buffer.getNumChannels() >= 2)
            {
                scratch.addFrom(0, 0, buffer, 0, 0, numSamples, 0.5f);
                scratch.addFrom(0, 0, buffer, 1, 0, numSamples, 0.5f);
            }
            else
            {
                const int mainToCopy = juce::jmin(entry->mainInputChannels,
                                                  buffer.getNumChannels());
                for (int ch = 0; ch < mainToCopy; ++ch)
                    scratch.copyFrom(ch, 0, buffer, ch, 0, numSamples);
            }

            juce::AudioBuffer<float> processView(scratch.getArrayOfWritePointers(),
                                                   width, numSamples);
            if (!safelyProcessBlock(entry->instance.get(), processView, scratchMidi_).succeeded)
            {
                entry->processFaulted.store(true, std::memory_order_release);
                if (!entry->bypassed.exchange(true, std::memory_order_acq_rel))
                    TrackFreezeEdits::touchClipFx(entry->clipId);
                continue; // Preserve input; avoid repeating a failing callback.
            }

            const int mainOut = entry->mainOutputChannels;
            if (mainOut == 1)
            {
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.copyFrom(ch, 0, scratch, 0, 0, numSamples);
            }
            else if (mainOut >= 2)
            {
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.copyFrom(ch, 0, scratch, juce::jmin(ch, mainOut - 1),
                                    0, numSamples);
            }
            // No output bus (MIDI-only processor): retain incoming clip audio.
        }
    }

private:
    // Clip FX use a separate weak route. PluginEdit's owner key is the clip
    // ID, so moving the clip to another track doesn't redirect history.
    bool applyPluginEdit(const PluginEdit& edit, bool forward)
    {
        if (edit.changes.empty()) return false;
        if (edit.kind == PluginEdit::Kind::Preset)
        {
            auto* entry = findEntryById(edit.track,edit.changes.front().instance);
            if (!entry || !entry->instance) return false;
            const auto restore = [entry](const juce::MemoryBlock& state)
            {
                return safelySetStateInformation(entry->instance.get(),state.getData(),int(state.getSize())).succeeded;
            };
            const bool ok = restore(edit.preset(forward));
            if (!ok) restore(edit.preset(!forward));
            entry->history_.refresh(entry->instance.get());
            entry->instance->updateHostDisplay();
            if (entry->openEditor_) entry->openEditor_->repaint();
            TrackFreezeEdits::touchClipFx(edit.track);
            ++editRevision_;
            return ok;
        }
        if (edit.kind == PluginEdit::Kind::Bypass)
        {
            const auto& change = edit.changes.front();
            if (edit.changes.size() != 1 || !findEntryById(edit.track, change.instance)) return false;
            setBypassed(edit.track, change.instance, (forward ? change.after : change.before) != 0.f);
            return true;
        }
        if (edit.kind != PluginEdit::Kind::Parameter) return false;

        // Resolve the entire gesture first, including linked/multiband edits.
        // A missing effect or parameter must not partially modify another one.
        std::vector<std::pair<juce::AudioProcessorParameter*, float>> resolved;
        for (const auto& change : edit.changes)
        {
            auto* entry = findEntryById(edit.track, change.instance);
            if (!entry || !entry->instance) return false;
            auto* param = PluginParameterHistory::resolve(*entry->instance, change);
            if (!Entry::isEditable(param)) return false;
            resolved.emplace_back(param, forward ? change.after : change.before);
        }
        for (const auto& [param, value] : resolved)
            param->setValueNotifyingHost(value);
        return true;
    }

    static void configureEntryProcessBuffers(Entry& entry)
    {
        if (entry.instance == nullptr)
            return;
        auto& plugin = *entry.instance;
        // getTotalNumInputChannels includes enabled sidechain/auxiliary buses.
        // Reserve all channels before publication, not from processClipBlock().
        entry.processWidth = juce::jmax(2, juce::jmax(plugin.getTotalNumInputChannels(),
                                                     plugin.getTotalNumOutputChannels()));
        entry.mainInputChannels = plugin.getBusCount(true) > 0
            ? plugin.getChannelLayoutOfBus(true, 0).size() : 0;
        entry.mainOutputChannels = plugin.getBusCount(false) > 0
            ? plugin.getChannelLayoutOfBus(false, 0).size() : 0;
        entry.processScratch.setSize(entry.processWidth, juce::jmax(1, entry.blockSize));
        entry.processScratch.clear();
        entry.processFaulted.store(false, std::memory_order_release);
    }

    PluginPlayheadInfoCore* playheadInfo_ = nullptr;
    double sampleRate_ = 0.0;
    int blockSize_ = 0;
    bool offlinePrepared_ = false;
    std::map<ClipID, std::vector<std::shared_ptr<Entry>>> entriesByClip_;
    juce::MidiBuffer scratchMidi_;
    uint64_t nextInstanceId_ = 1;
    uint64_t editPreparationGeneration_ = 0;
    std::uint64_t editRevision_ = 0;

    // ── C4: published immutable entries for the audio thread ─────────────
    using EntriesSnapshot = std::map<ClipID, std::vector<std::shared_ptr<Entry>>>;
    std::shared_ptr<const EntriesSnapshot> publishedEntries_;
    // Retired snapshot destroyed at the NEXT publish (message thread), so the
    // audio thread is never the last owner of a replaced snapshot.
    std::shared_ptr<const EntriesSnapshot> retiredEntriesSnapshot_;
    std::shared_ptr<PluginEdit::Route> editRoute_ = std::make_shared<PluginEdit::Route>(
        [this](const PluginEdit& edit, bool forward) { return applyPluginEdit(edit, forward); });

    /** MESSAGE THREAD only. Publishes the current entries as an immutable
     *  snapshot (shared ownership keeps entries alive for in-flight blocks). */
    void publishEntries()
    {
        auto snap = std::make_shared<EntriesSnapshot>();
        for (const auto& [clipId, entries] : entriesByClip_)
        {
            auto& vec = (*snap)[clipId];
            vec.reserve (entries.size());
            for (const auto& e : entries)
                if (e)
                {
                    e->bindHistory(editRoute_);
                    vec.push_back(e);
                }
        }
        std::shared_ptr<const EntriesSnapshot> immutable = std::move (snap);
        auto old = std::atomic_exchange_explicit (&publishedEntries_, immutable, std::memory_order_acq_rel);
        // Update message-thread membership only after the new snapshot is
        // complete. Detached processors can outlive their clip in edit history.
        if (old)
            for (const auto& group : *old)
            {
                if (immutable->find(group.first) == immutable->end())
                    TrackFreezeEdits::touchClipFx(group.first);
                for (const auto& entry : group.second)
                    entry->current_ = false;
            }
        for (const auto& group : *immutable)
        {
            // A republish for a different clip must leave this freeze intact.
            if (!old || old->find(group.first) == old->end() || old->at(group.first) != group.second)
                TrackFreezeEdits::touchClipFx(group.first);
            for (const auto& entry : group.second)
                entry->current_ = true;
        }
        retiredEntriesSnapshot_ = std::move (old);
        ++editRevision_;
    }

    Entry* findEntryByInstance(const ClipID& clipId,
                               juce::AudioPluginInstance* instance) noexcept
    {
        auto it = entriesByClip_.find(clipId);
        if (it == entriesByClip_.end())
            return nullptr;

        for (auto& entry : it->second)
            if (entry != nullptr && entry->instance.get() == instance)
                return entry.get();
        return nullptr;
    }

    bool appendSnapshotEntries(const ClipID& clipId,
                               const ClipStateSnapshot& snapshot,
                               juce::AudioPluginFormatManager& formatManager,
                               bool preserveInstanceIds)
    {
        juce::StringArray ids;
        for (const auto& saved : snapshot)
        {
            if (saved.instanceId.isEmpty() || ids.contains(saved.instanceId)
                || saved.state.getSize() > static_cast<size_t>(std::numeric_limits<int>::max()))
                return false;
            ids.add(saved.instanceId);
            const auto prefix = clipId + "_clipfx_";
            const auto desired = preserveInstanceIds
                ? saved.instanceId : prefix + "clone_" + saved.instanceId;
            if (findEntryById(clipId, desired)) return false;
            // An already missing plugin is a lossless placeholder. Editing
            // its clip must not discard the opaque preset or automation ID.
            if (saved.unresolved)
            {
                auto entry = std::make_shared<Entry>();
                entry->clipId = clipId;
                entry->instanceId = desired;
                entry->description = saved.description;
                entry->unresolvedState = saved.state;
                entry->bypassed.store(saved.bypassed, std::memory_order_release);
                entriesByClip_[clipId].push_back(std::move(entry));
                continue;
            }
            auto loaded = loadForClip(clipId, saved.description, formatManager, false);
            if (!loaded.success || !loaded.instance) return false;
            if (saved.state.getSize() > 0)
                loaded.instance->setStateInformation(saved.state.getData(),
                    static_cast<int>(saved.state.getSize()));
            auto* entry = findEntryByInstance(clipId, loaded.instance);
            if (!entry) return false;

            // Historical IDs belong to their original clip. A split/clone
            // needs a different, deterministic ID for its own automation.
            if (auto* collision = findEntryById(clipId, desired); collision && collision != entry)
                return false;
            entry->instanceId = desired;
            entry->bypassed.store(saved.bypassed, std::memory_order_release);
        }
        return true;
    }

    void logProcessBlockDiag(juce::AudioPluginInstance* pluginInstance, const juce::AudioBuffer<float>& buffer) const
    {
#if APEX_AUDIO_DEBUG_LOGS
        static std::unordered_map<void*, int> apexDiagLastChannelCount;
        void* pluginKey = (void*)pluginInstance;
        const int currentChannels = buffer.getNumChannels();
        auto it = apexDiagLastChannelCount.find(pluginKey);
        if (it == apexDiagLastChannelCount.end())
        {
            apexDiagLastChannelCount.emplace(pluginKey, currentChannels);
            DBG("[APEX-DIAG-PROCESSBLOCK] plugin=" << (pluginInstance != nullptr ? pluginInstance->getName() : juce::String("null"))
                << " ptr=0x" << juce::String::toHexString((juce::pointer_sized_int)pluginKey)
                << " bufferChannels=" << currentChannels
                << " bufferSamples=" << buffer.getNumSamples());
        }
        else if (it->second != currentChannels)
        {
            DBG("[APEX-DIAG-PROCESSBLOCK] plugin=" << (pluginInstance != nullptr ? pluginInstance->getName() : juce::String("null"))
                << " ptr=0x" << juce::String::toHexString((juce::pointer_sized_int)pluginKey)
                << " bufferChannels=" << currentChannels
                << " bufferSamples=" << buffer.getNumSamples());
            it->second = currentChannels;
        }
#else
        (void) pluginInstance;
        (void) buffer;
#endif
    }

    juce::String makeInstanceId(const ClipID& clipId)
    {
        juce::String candidate;
        do { candidate = clipId + "_clipfx_" + juce::String((juce::int64) nextInstanceId_++); }
        while (findEntryById(clipId, candidate) != nullptr);
        return candidate;
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ClipRegionPluginCore)
};

} // namespace DAW
