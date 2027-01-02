#pragma once
#include <JuceHeader.h>
#include "../ActionCore/ActionID.h"

namespace DAW {

struct KeyBinding
{
    ActionID action = ActionID::None;
    juce::KeyPress key;
    juce::String context = "global";

    // The text character may be a control code, a composed character or zero.
    // Use the logical key and only keyboard modifiers, including on touch PCs.
    static int normalisedCode(int code) noexcept
    {
        if (code >= 'a' && code <= 'z') return code - 'a' + 'A';
       #if JUCE_ANDROID || JUCE_IOS
        // JUCE's mobile peers report the keypad as ordinary characters.
        if (code == juce::KeyPress::numberPadMultiply) return '*';
        if (code == juce::KeyPress::numberPadDivide) return '/';
        if (code == juce::KeyPress::numberPad0) return '0';
       #endif
        return code;
    }

    bool matches(const juce::KeyPress& input) const noexcept
    {
        return normalisedCode(key.getKeyCode()) == normalisedCode(input.getKeyCode())
            && key.getModifiers().withoutMouseButtons() == input.getModifiers().withoutMouseButtons();
    }

    // Canonical text for search, menu hints, the reference and clipboard.
    juce::String description() const
    {
        juce::String result;
        const auto mods = key.getModifiers();
        if (mods.isCommandDown()) result += "Ctrl+";
        if (mods.isAltDown()) result += "Alt+";
        if (mods.isShiftDown()) result += "Shift+";
        using K = juce::KeyPress;
        const int code = key.getKeyCode();
        if (code == K::spaceKey) return result + "Space";
        if (code == K::returnKey) return result + "Enter";
        if (code == K::homeKey) return result + "Home";
        if (code == K::endKey) return result + "End";
        if (code == K::insertKey) return result + "Insert";
        if (code == K::backspaceKey) return result + "Backspace";
        if (code == K::deleteKey) return result + "Delete";
        if (code == K::leftKey) return result + "Left";
        if (code == K::rightKey) return result + "Right";
        if (code == K::upKey) return result + "Up";
        if (code == K::downKey) return result + "Down";
       #if JUCE_ANDROID || JUCE_IOS
        if (code == K::numberPad0) return result + "0";
        if (code == K::numberPadDivide) return result + "/";
       #endif
        if (code == K::numberPadMultiply) return result + "Num *";
        if (code == K::numberPadDivide) return result + "Num /";
        if (code == K::numberPad0) return result + "Num 0";
        if (code == K::numberPad3) return result + "Num 3";
        return result + K(code).getTextDescription();
    }
};

// The only factory bindings. Each profile is a subset of commands implemented
// by APEX. No invisible default-profile fallback for unbound keys.
struct KeyBindingProfile
{
    juce::String name;
    std::vector<KeyBinding> bindings;
    juce::String id;

    using A = ActionID;
    using K = juce::KeyPress;
    static constexpr int primary = juce::ModifierKeys::commandModifier;
    static constexpr int shift = juce::ModifierKeys::shiftModifier;
    static constexpr int alt = juce::ModifierKeys::altModifier;

    void add(A action, int key, int mods = 0, const char* context = "global")
    {
        if (key <= 0) return; // Insert has no key code on Apple's JUCE peers.
        bindings.push_back({action, K(key, mods, 0), context});
    }

    static KeyBindingProfile common(const char* name, const char* id)
    {
        KeyBindingProfile p{name, {}, id};
        p.add(A::TransportPlayStop, K::spaceKey);
        if (p.id != "fl_studio") p.add(A::ProjectNew, 'N', primary);
        p.add(A::ProjectOpen, 'O', primary);
        p.add(A::ProjectSave, 'S', primary);
        p.add(A::ProjectSaveAs, 'S', primary | (p.id == "studio_one" ? alt : shift));
        p.add(A::EditUndo, 'Z', primary);
        p.add(A::EditRedo, 'Z', primary | shift);
       #if !JUCE_MAC && !JUCE_IOS
        if (p.id != "pro_tools" && p.id != "logic_pro" && p.id != "fl_studio")
            p.add(A::EditRedo, 'Y', primary);
       #endif
        p.add(A::EditSelectAll, 'A', primary);
        p.add(A::ClipCopy, 'C', primary);
        p.add(A::ClipCut, 'X', primary);
        p.add(A::ClipPaste, 'V', primary);
        p.add(A::ClipDelete, K::deleteKey);
        p.add(A::ClipDelete, K::backspaceKey);
        // Use the same APEX navigation keys on every profile. Plain arrows
        // belong to the mixer only when it owns focus.
        p.add(A::ZoomIn, K::rightKey, primary);
        p.add(A::ZoomOut, K::leftKey, primary);
        p.add(A::ZoomVerticalIn, K::upKey, primary);
        p.add(A::ZoomVerticalOut, K::downKey, primary);
        p.add(A::TrackPrevious, K::leftKey, 0, "mixer");
        p.add(A::TrackPrevious, K::upKey, 0, "mixer");
        p.add(A::TrackNext, K::rightKey, 0, "mixer");
        p.add(A::TrackNext, K::downKey, 0, "mixer");
        return p;
    }

    static KeyBindingProfile createDefault()
    {
        auto p = common("APEX", "apex");
        p.add(A::TransportRecord, 'R', primary);
        p.add(A::TransportJumpStart, K::homeKey);
        p.add(A::TransportJumpEnd, K::endKey);
        p.add(A::TransportToggleLoop, 'L');
        p.add(A::CycleMetronome, 'K');
        p.add(A::MarkerAdd, 'M', primary);
        p.add(A::MarkerPrevious, K::leftKey);
        p.add(A::MarkerNext, K::rightKey);
        p.add(A::ImportFiles, 'I', primary);
        p.add(A::RenderExportMix, 'E', primary | shift);
        p.add(A::TrackAddAudio, 'T', primary);
        p.add(A::TrackDuplicate, 'D', primary | shift);
        p.add(A::TrackDeleteSelected, K::deleteKey, shift);
        p.add(A::TrackMuteSelected, 'M', alt);
        p.add(A::TrackSoloSelected, 'S', alt);
        p.add(A::TrackArmSelected, 'R', alt);
        p.add(A::ClipSplit, 'E');
        p.add(A::ClipDuplicate, 'D', primary);
        p.add(A::ClipDeselect, 'A', primary | shift);
        p.add(A::ClipGlue, 'G', shift);
        p.add(A::ToolSelect, 'S');
        p.add(A::ToolSelect, 'R');
        p.add(A::ToolSplit, 'B');
        p.add(A::ToolEraser, 'E', shift);
        p.add(A::ToolDraw, 'D');
        p.add(A::ToolStretch, 'X');
        p.add(A::ToolMute, 'M', shift);
        p.add(A::ToolZoom, 'Z');
        p.add(A::ToolScrub, 'T', shift);
        p.add(A::ViewToggleSettings, 'G');
        p.add(A::ViewToggleMixer, 'M');
        p.add(A::ViewToggleTrackList, 'T');
        p.add(A::ViewToggleHistory, 'H', primary | shift);
       #if !JUCE_IOS && !JUCE_ANDROID
        p.add(A::ViewToggleFullScreen, K::F11Key);
       #endif
        return p;
    }

    static KeyBindingProfile createFLStudio()
    {
        auto p = common("FL Studio", "fl_studio");
        p.add(A::TransportRecord, 'R');
        p.add(A::TransportJumpStart, K::homeKey);
        p.add(A::CycleMetronome, 'M', primary);
        p.add(A::ViewToggleMixer, K::F9Key);
        p.add(A::RenderExportMix, 'R', primary);
        p.add(A::EditUndo, 'Z', primary | alt);
        p.add(A::ClipDuplicate, 'B', primary);
        p.add(A::ClipDeselect, 'D', primary);
        p.add(A::ClipSplit, K::insertKey);
        p.add(A::ClipGlue, 'G', primary);
        p.add(A::MarkerAdd, 'T', alt);
        p.add(A::ToolSelect, 'E');
        p.add(A::ToolSplit, 'C');
        p.add(A::ToolEraser, 'D');
        p.add(A::ToolDraw, 'P');
        p.add(A::ToolMute, 'T');
        p.add(A::ToolZoom, 'Z');
        return p;
    }

    static KeyBindingProfile createAbletonLive()
    {
        auto p = common("Ableton Live", "ableton_live");
        p.add(A::TransportRecord, K::F9Key);
        p.add(A::TransportJumpStart, K::homeKey);
        p.add(A::TransportJumpEnd, K::endKey);
        p.add(A::TransportToggleLoop, 'L', primary);
        p.add(A::CycleMetronome, 'O');
        p.add(A::ViewToggleMixer, 'M', primary | alt);
        p.add(A::ViewToggleSettings, ',', primary);
        p.add(A::ClipSplit, 'E', primary);
        p.add(A::ClipDuplicate, 'D', primary);
        p.add(A::TrackAddAudio, 'T', primary);
        p.add(A::RenderExportMix, 'R', primary | shift);
        return p;
    }

    static KeyBindingProfile createProTools()
    {
        auto p = common("Pro Tools", "pro_tools");
        p.add(A::TransportRecord, K::F12Key);
       #if !JUCE_ANDROID && !JUCE_IOS
        // Avoid recording from the ordinary 3 key on mobile peers.
        p.add(A::TransportRecord, K::numberPad3);
       #endif
        p.add(A::TransportRecord, K::spaceKey, primary);
        p.add(A::TransportJumpStart, K::returnKey);
        p.add(A::TransportToggleLoop, 'L', primary | shift);
        p.add(A::ViewToggleMixer, '=', primary);
        p.add(A::ClipDuplicate, 'D', primary);
        p.add(A::ClipSplit, 'E', primary);
        p.add(A::TrackAddAudio, 'N', primary | shift);
        p.add(A::TrackDuplicate, 'D', alt | shift);
        p.add(A::ImportFiles, 'I', primary | shift);
        return p;
    }

    static KeyBindingProfile createLogicPro()
    {
        auto p = common("Logic Pro", "logic_pro");
        p.add(A::TransportRecord, 'R');
        p.add(A::TransportStop, K::numberPad0);
        p.add(A::TransportToggleLoop, 'C');
        p.add(A::TransportJumpStart, K::returnKey);
        p.add(A::CycleMetronome, 'K');
        p.add(A::ViewToggleMixer, 'X');
        p.add(A::TrackAddAudio, 'A', primary | alt);
        p.add(A::TrackDuplicate, 'D', primary);
        p.add(A::TrackMuteSelected, 'M');
        p.add(A::TrackSoloSelected, 'S');
        p.add(A::ClipSplit, 'T', primary);
        p.add(A::ClipDuplicate, 'R', primary);
        return p;
    }

    static KeyBindingProfile createReaper()
    {
        auto p = common("REAPER", "reaper");
        p.add(A::TransportRecord, 'R', primary);
        p.add(A::TransportToggleLoop, 'R');
        p.add(A::TransportJumpStart, K::homeKey);
        p.add(A::TransportJumpEnd, K::endKey);
        p.add(A::ViewToggleMixer, 'M', primary);
        p.add(A::TrackAddAudio, 'T', primary);
        p.add(A::ClipSplit, 'S');
        p.add(A::ClipDuplicate, 'D', primary);
        p.add(A::MarkerAdd, 'M');
        p.add(A::ImportFiles, K::insertKey);
        p.add(A::ViewToggleSettings, 'P', primary);
        return p;
    }

    static KeyBindingProfile createStudioOne()
    {
        auto p = common("Studio One", "studio_one");
        p.add(A::TransportRecord, K::numberPadMultiply);
        p.add(A::TransportStop, K::numberPad0);
        p.add(A::TransportToggleLoop, K::numberPadDivide);
        p.add(A::TrackAddAudio, 'T');
        p.add(A::TrackArmSelected, 'R');
        p.add(A::TrackMuteSelected, 'M');
        p.add(A::TrackSoloSelected, 'S');
        p.add(A::ViewToggleMixer, K::F3Key);
        p.add(A::ClipDuplicate, 'D');
        p.add(A::ClipSplit, 'X', alt);
        return p;
    }

    static KeyBindingProfile createCubase()
    {
        auto p = common("Cubase", "cubase");
        p.add(A::TransportRecord, K::numberPadMultiply);
        p.add(A::TransportStop, K::numberPad0);
        p.add(A::TransportToggleLoop, K::numberPadDivide);
        p.add(A::CycleMetronome, 'C');
        p.add(A::MarkerNext, 'N', shift);
        p.add(A::MarkerPrevious, 'B', shift);
        p.add(A::TrackArmSelected, 'R');
        p.add(A::TrackMuteSelected, 'M');
        p.add(A::TrackSoloSelected, 'S');
        p.add(A::ViewToggleMixer, K::F3Key);
        p.add(A::ClipDuplicate, 'D', primary);
        p.add(A::ClipSplit, 'X', alt);
        return p;
    }

    static KeyBindingProfile createCakewalk()
    {
        auto p = common("Cakewalk", "cakewalk");
        p.add(A::TransportRecord, 'R');
        p.add(A::TransportToggleLoop, 'L');
        p.add(A::TransportJumpStart, K::homeKey);
        p.add(A::TransportJumpEnd, K::endKey);
        p.add(A::TrackAddAudio, 'T', primary);
        p.add(A::ViewToggleMixer, '2', alt);
        p.add(A::ViewToggleTrackList, '1', alt);
        p.add(A::ClipSplit, 'S');
        p.add(A::ToolSelect, K::F6Key);
        return p;
    }
};

} // namespace DAW
