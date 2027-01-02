#pragma once
#include "ApexSelectionSheet.h"
#include "../CommandCore/DuplicateTrackCommand.h"

namespace DAW::UI
{
inline void chooseDuplicateTrackPlugins(juce::Component& anchor, const Track& source,
                                        std::function<void(bool)> complete)
{
    if (source.isMaster()) return;
    if (!duplicateNeedsPluginChoice(source))
    {
        complete(false);
        return;
    }
    ApexSelectionSheet::show(anchor, "Duplicate Track",
        {{1, "With Plugins", "Copy current settings, mix and bypass"},
         {2, "Without Plugins", "Start with an empty FX chain"}},
        [complete = std::move(complete)](int choice)
        {
            if (choice == 1 || choice == 2) complete(choice == 1);
        }, 0, false, true);
}
}
