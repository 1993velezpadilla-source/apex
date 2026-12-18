#pragma once
#include <JuceHeader.h>

namespace DAW {
// Snapshot at menu-open time. Actions keep the file itself, never a mutable
// list index, and the owning panel supplies a lifetime-checked callback.
struct RecentProjects
{
    std::vector<juce::File> files;
    std::function<void(const juce::File&)> open;

    juce::PopupMenu menu() const
    {
        juce::PopupMenu result;
        for (const auto& file : files)
        {
            auto title = file.getFileNameWithoutExtension();
            if (std::count_if(files.begin(), files.end(), [&](const auto& f)
                { return f.getFileNameWithoutExtension() == title; }) > 1)
                title += "  /  " + file.getParentDirectory().getFileName();
            result.addItem(title, true, false, [file, invoke = open]
            {
                if (invoke) invoke(file);
            });
        }
        if (files.empty()) result.addItem(1, "No recent projects", false);
        return result;
    }

    void show(juce::Component& button, juce::Component& parent) const
    {
        auto options = juce::PopupMenu::Options().withTargetComponent(&button)
            .withParentComponent(&parent).withDeletionCheck(button)
            .withMinimumWidth(juce::jmin(parent.getWidth() - 16, juce::jmax(260, button.getWidth())))
            .withMaximumNumColumns(1).withStandardItemHeight(46)
            .withPreferredPopupDirection(juce::PopupMenu::Options::PopupDirection::downwards);
        menu().showMenuAsync(options);
    }
};
}
