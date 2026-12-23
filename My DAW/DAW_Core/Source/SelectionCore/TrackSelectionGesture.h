#pragma once
#include "MultiSelectionCore.h"

namespace DAW
{
struct TrackSelectionGesture
{
    // Only use this for an accepted group tap. JUCE treats Ctrl as a
    // context click on iOS/macOS. Command maps to Ctrl on Windows/Android.
    static juce::ModifierKeys groupTap(juce::ModifierKeys mods) noexcept
    {
        static_assert((juce::ModifierKeys::commandModifier & juce::ModifierKeys::popupMenuClickModifier) == 0);
        return mods.withFlags(juce::ModifierKeys::commandModifier);
    }

    static void apply(MultiSelectionCore& selection, const SelectionTarget& target,
                      juce::ModifierKeys mods, const std::vector<SelectionTarget>& visible)
    {
        if (mods.isPopupMenu())
            selection.selectContext(target);
        else if (mods.isShiftDown())
            selection.selectRange(target, visible, mods.isCommandDown() || mods.isCtrlDown());
        else if (mods.isCommandDown() || mods.isCtrlDown())
            selection.toggle(target);
        else
            selection.selectSingle(target);
    }
};
} // namespace DAW
