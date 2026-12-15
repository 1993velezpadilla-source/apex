#pragma once
#include "../TrackCore/Track.h"
#include "../PluginHostCore/PluginChainCore.h"
#include "../PluginHostCore/ClipRegionPluginCore.h"
#include "../../../../Research/LiveTuneV3/Native/ApexLiveTuneV3ResearchProcessor.h"

namespace DAW {
// Called by the editor on the message thread. Retired chains can still be
// pinned by a render snapshot; only current project tracks receive edits.
inline int sendAutoKeyToSession(int tonality, const TrackManager& tracks,
                                const std::map<TrackID,std::shared_ptr<PluginChainCore>>& chains,
                                const ClipRegionPluginCore& clips)
{
    if (tonality < 0 || tonality >= 24) return 0;
    int receivers = 0;
    const auto visit = [&](juce::AudioProcessor* instance) {
        if (auto* tune = dynamic_cast<apex::v3::native::Processor*>(instance)) {
            tune->applyAutoKey(tonality);
            ++receivers;
        }
    };
    for (const auto& [trackId, chain] : chains) {
        if (!chain || !tracks.getTrack(trackId)) continue;
        for (int i = 0; i < chain->getNumSlots(); ++i)
            if (auto* slot = chain->getSlot(i)) visit(slot->getProcessor());
    }
    clips.visitLoadedProcessors(visit);
    return receivers;
}
}
