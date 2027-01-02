#pragma once
#include "Command.h"
#include "PluginEditScope.h"
#include "../TrackCore/Track.h"
#include "../PluginHostCore/PluginChainCore.h"

namespace DAW
{
// The radial menu and the keyboard both arrive here on the message thread.
// A bypassed insert still owns settings. Empty slots do not count as plugins.
inline bool duplicateNeedsPluginChoice(const Track& source)
{
    auto* chain = source.getPluginChain();
    return chain && chain->getNumActiveSlots() > 0;
}

// Prepare the copy away from the live graph. No new track is visible during
// capture, loading, or asynchronous AUv3 instantiation.
inline std::shared_ptr<PluginChainCore> prepareDuplicatePlugins(
    const PluginChainCore& source, juce::AudioPluginFormatManager& formats, juce::String& error)
{
    juce::ValueTree snapshot;
    if (!source.canCapturePreset(error) || !source.captureStateForPersistence(snapshot, error))
        return {};
    if (snapshot.getNumChildren() == 0)
    {
        error = "The original track no longer has plugins.";
        return {};
    }
    for (auto slot : snapshot)
        slot.setProperty("pluginInstanceId", juce::Uuid().toString(), nullptr);

    auto staged = std::make_shared<PluginChainCore>();
    staged->prepare(source.getPreparedSampleRate(), source.getPreparedBlockSize());
    if (!staged->restoreState(snapshot, formats, error)) return {};
    return staged;
}

class DuplicateTrackCommand final : public Command
{
public:
    using ChainLookup = std::function<std::weak_ptr<PluginChainCore>(const TrackID&)>;

    DuplicateTrackCommand(TrackManager& tracks, juce::AudioPluginFormatManager& formats,
                          ChainLookup lookup, const Track& source, std::shared_ptr<PluginChainCore> staged)
        : tracks_(tracks), formats_(formats), lookup_(std::move(lookup)),
          name_(source.getName() + " (copy)"), role_(source.getRole()), staged_(std::move(staged)) {}

    juce::String getDescription() const override { return "Duplicate Track"; }
    juce::String getCategory() const override { return "Track"; }
    void execute() override { (void) tryExecute(); }
    void undo() override { (void) tryUndo(); }

    bool tryExecute() override
    {
        juce::ScopedValueSetter<bool> replay(PluginEditScope::replaying, true);
        juce::String error;
        if (staged_ && !staged_->canCapturePreset(error)) return false;

        // Preserve Duplicate Track's original blank-lane behaviour. Never
        // inherit source clips, input monitoring, arming, or automation IDs.
        auto* track = trackState_.isValid() ? tracks_.recreateTrackFromState(trackState_)
            : (role_ == TrackRole::MIDI || role_ == TrackRole::Instrument
                ? tracks_.createMidiTrack(name_) : tracks_.createTrack(name_));
        if (!track) return false;
        id_ = track->getID();
        if (role_ != track->getRole()) track->setRole(role_);
        if (!trackState_.isValid()) trackState_ = track->getState();
        if (!staged_ && !plugins_.isValid()) return true;

        // ApplicationCore::trackAdded has prepared the destination by now.
        auto destination = lookup_(id_).lock();
        juce::ValueTree before;
        const bool ok = destination && destination->getNumSlots() == 0
            && (staged_ ? destination->commitPreparedPreset(*staged_, before, plugins_, error)
                        : destination->restoreState(plugins_, formats_, error));
        if (!ok)
        {
            juce::Logger::writeToLog("Duplicate Track failed. " + error);
            removeCopy();
            return false;
        }
        staged_.reset();
        return true;
    }

    bool tryUndo() override
    {
        juce::ScopedValueSetter<bool> replay(PluginEditScope::replaying, true);
        return removeCopy();
    }

private:
    bool removeCopy()
    {
        auto destination = lookup_(id_).lock();
        if (!tracks_.deleteTrack(id_)) return false;
        // The project keeps chains keyed by track ID after a deletion. Don't
        // serialize an orphan rack or keep processing its pending AU requests.
        if (destination && (destination->getNumSlots() || destination->pendingPresetUnits()))
        {
            juce::String ignored;
            destination->restoreState(juce::ValueTree("PluginChain"), formats_, ignored);
        }
        return true;
    }

    TrackManager& tracks_;
    juce::AudioPluginFormatManager& formats_;
    ChainLookup lookup_;
    juce::String name_;
    TrackRole role_;
    TrackID id_;
    std::shared_ptr<PluginChainCore> staged_;
    juce::ValueTree trackState_, plugins_;
};
}
