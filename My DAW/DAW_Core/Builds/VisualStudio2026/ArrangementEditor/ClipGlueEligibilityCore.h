#pragma once
#include "ClipGlueTransactionCore.h"
#include "../../../Source/AutomationCore/AutomationManagerCore.h"
#include "../../../Source/PluginHostCore/ClipRegionPluginCore.h"
#include <functional>

namespace ArrangementEditor::GlueRender
{
    // Preflight only: source identity does NOT establish equality with the
    // engine's gain smoothing / pitch / pan renderer. The caller still needs
    // a certified pre-track render before creating a transaction.
    struct SelectionPreflight
    {
        juce::String error;
        std::vector<ClipGlueTransaction::Original> originals;
        Plan plan;
        bool valid() const { return error.isEmpty() && plan.valid(); }
    };

    inline SelectionPreflight preflightSelection(DAW::ClipManager& clips,
        DAW::AudioFileManager& files, const std::vector<DAW::ClipID>& ids,
        const std::function<bool(const DAW::ClipID&)>& isLocked,
        const std::function<bool(const DAW::ClipID&)>& hasVocalTuneState,
        DAW::AutomationManagerCore* automation,
        DAW::ClipRegionPluginCore* plugins,
        std::int64_t maxFrames)
    {
        SelectionPreflight result;
        auto reject = [&](const char* reason)
        {
            result.error = reason;
            result.originals.clear();
            result.plan = {};
            return result;
        };
        if (ids.size() < 2) return reject("Select at least two audio clips.");
        // Unknown external state must never be interpreted as safe.
        if (!isLocked || !hasVocalTuneState || !automation || !plugins)
            return reject("Clip state cannot be verified.");
        result.originals = ClipGlueTransaction::capture(clips, files, ids);
        if (result.originals.size() != ids.size())
            return reject("All selected clips must contain loaded audio.");

        DAW::TrackID track;
        juce::String playlist;
        std::vector<Region> regions;
        std::set<DAW::ClipID> selected(ids.begin(), ids.end());
        for (const auto& id : ids)
        {
            auto* clip = dynamic_cast<DAW::AudioClip*>(clips.getClip(id));
            if (!clip || isLocked(id) || !clip->isPlaylistAudible())
                return reject("Locked or hidden clips cannot be consolidated.");
            if (track.isEmpty()) { track = clip->getTrackID(); playlist = clip->getPlaylistId(); }
            if (track.isEmpty() || clip->getTrackID() != track
                || clip->getPlaylistId() != playlist)
                return reject("Select clips on one track and one playlist.");
            if (plugins->hasPluginsForClip(id)
                || automation->captureClipAutomationState(id).getNumChildren() > 0
                || hasVocalTuneState(id))
                return reject("Clip effects, tuning or automation need an isolated DSP render.");
            if (clip->getAutoCrossfadeState().hasAnyRange())
                return reject("Crossfaded clips need an isolated DSP render.");
            regions.push_back({clip->getStartPosition(), clip->getProcessedTimelineLength(), 0, false});
        }
        result.plan = makePlan(regions, maxFrames);
        if (!result.plan.valid())
            return reject("The selected clips overlap or exceed the render limit.");

        const auto end = result.plan.start + result.plan.length;
        // A newly continuous region would otherwise create automatic
        // crossfades against unrelated clips occupying the original gaps.
        for (auto* other : clips.getAllClips())
        {
            if (!other || selected.count(other->getID()) || other->getTrackID() != track
                || other->getPlaylistId() != playlist || !other->isPlaylistAudible()) continue;
            const auto start = other->getStartPosition();
            auto length = other->getLength();
            if (auto* audio = dynamic_cast<DAW::AudioClip*>(other))
                length = audio->getProcessedTimelineLength();
            if (length <= 0 || start < 0
                || start > std::numeric_limits<std::int64_t>::max() - length)
                return reject("An unrelated clip has invalid bounds.");
            if (start < end && start + length > result.plan.start)
                return reject("An unselected clip intersects the consolidation span.");
        }
        return result;
    }
}
