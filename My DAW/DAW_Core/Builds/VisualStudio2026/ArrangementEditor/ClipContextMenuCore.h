// ===========================================================================
// ClipContextMenuCore.h
// Context menu completo para clips de arrangement.
//
// ITEMS:
//   Pitch / Time  → submenú con modo + knobs (abre PropertiesWindow)
//   Presets       → submenú con 7 presets + 5 safe defaults por tipo
//   Bounce        → render a nuevo buffer (baked audio)
//   Freeze        → freeze temporal para ahorrar CPU
//   Unfreeze      → restaurar procesamiento en vivo
//   ─────────────
//   (estado actual mostrado en items disabled)
//
// FLUJO:
//   1. User right-clicks clip en arrangement.
//   2. ArrangementViewCore llama ClipContextMenuCore::show(clip, pos, callbacks).
//   3. Callbacks hacen el trabajo real (undo, DSP, UI update).
//
// THREAD SAFETY:
//   Toda la lógica en message thread. Callbacks deben ser message-thread safe.
// ===========================================================================
#pragma once
#include "ArrangementClipModel.h"
#include "TimePitchPresetsCore.h"
#include "TimePitchUICore.h"
#include "TimePitchUndoActions.h"
#include "ClipFreezeState.h"
#include "../../../Source/AutomationCore/AutomationLaneCore.h"
#include "../../../Source/AutomationCore/AutomationQuickCreateCore.h"
#include "ClipAutomationPanel.h"
#include "../../../Source/UICore/ApexRadialContextMenu.h"
#include <JuceHeader.h>
#include <array>
#include <functional>

namespace ArrangementEditor
{

// ---------------------------------------------------------------------------
// Callbacks que ArrangementViewCore debe proveer
// ---------------------------------------------------------------------------
struct ClipContextCallbacks
{
    // Context menus are asynchronous. The clip may be deleted/replaced
    // while a wheel is open: resolve the current model by stable UUID.
    std::function<ArrangementClipModel*(const juce::Uuid&)> resolveClipById;
    // Standard DAW clip operations
    std::function<void(ArrangementClipModel*)>    cutClip;
    std::function<void(ArrangementClipModel*)>    copyClip;
    std::function<void(ArrangementClipModel*)>    duplicateClip;
    std::function<juce::PopupMenu(ArrangementClipModel*, bool move)> playlistDestinations;
    std::function<void(ArrangementClipModel*)>    deleteClip;
    std::function<void()> deleteSelection;
    std::function<void(ArrangementClipModel*)>    renameClip;
    std::function<void(ArrangementClipModel*)>    openClipProperties;
    std::function<void(ArrangementClipModel*)>    muteClip;
    std::function<void(ArrangementClipModel*)>    loopClip;
    std::function<bool()>                         canPaste;
    std::function<void(double /*time*/, int /*track*/)> pasteClip;

    // Pitch/Time: open the properties panel for the clip
    std::function<void(ArrangementClipModel*)>    openTimePitchPanel;

    // Apply preset: (clip, presetName) — caller creates undo action
    std::function<void(ArrangementClipModel*, const std::string&)> applyPreset;

    // Bounce: render clip to baked audio (async)
    std::function<void(ArrangementClipModel*)>    bounceClip;

    // Freeze / Unfreeze
    std::function<void(ArrangementClipModel*)>    freezeClip;
    std::function<void(ArrangementClipModel*)>    unfreezeClip;

    // Reset to identity (no pitch/stretch)
    std::function<void(ArrangementClipModel*)>    resetTimePitch;

    // Automation quick-create for the clicked clip/track.
    std::function<void(ArrangementClipModel*, const juce::String&)> createAutomationForClip;

    // Open or remove automation for precisely this engine clip (not its parent track).
    std::function<void(ArrangementClipModel*)> openAutomateClipPanel;
    std::function<void(ArrangementClipModel*)> removeClipAutomation;
    std::function<void(ArrangementClipModel*, juce::Colour, bool)> recolorClip;
    std::function<void(ArrangementClipModel*)> toggleTapeStop;
    std::function<bool(ArrangementClipModel*)> isTapeStopActive;

    // Open Vocal Tune for the clicked clip.
    std::function<void(ArrangementClipModel*)> openVocalTune;

    // Toggle bypass for Vocal Tune on the clicked clip.
    std::function<void(ArrangementClipModel*)> toggleVocalTuneBypass;

    // Returns true if Vocal Tune is currently bypassed for the clip.
    std::function<bool(ArrangementClipModel*)> isVocalTuneBypassed;

    // Offline denoise on the clicked clip or the current multi-selection.
    std::function<void(ArrangementClipModel*)> voiceCleaner;

    // Toggle normalize on a clip (calls normalizePeak / revert).
    std::function<void(ArrangementClipModel*)> normalizeClip;

    // Returns true if clip is currently normalized.
    std::function<bool(ArrangementClipModel*)> isClipNormalized;

    // Context: where the right-click happened (for paste)
    double clickTime  = 0.0;
    int    clickTrack = 0;

    // Preset curve visibility. Applying a preset creates a clip pitch/stretch
    // automation curve; it is never forced into the timeline on its own. These
    // callbacks back the Presets menu's "Show Preset Curve" toggle, which is
    // separate from the normal automation-lane visibility because the preset
    // curve is its own automation pair.
    std::function<bool(const ArrangementClipModel*)> isPresetCurveVisible;
    std::function<void(const ArrangementClipModel*)> togglePresetCurveVisibility;
};

// ---------------------------------------------------------------------------
// ClipContextMenuCore
// ---------------------------------------------------------------------------
class ClipContextMenuCore
{
public:
    // -----------------------------------------------------------------------
    // show — builds and shows the PopupMenu for the given clip.
    // pos: screen position for the menu.
    // freezeState: nullptr if clip has no freeze state yet.
    // -----------------------------------------------------------------------
    // showOnClip — right-click on an existing clip
    static void show(ArrangementClipModel*       clip,
                     juce::Point<int>             screenPos,
                     const ClipContextCallbacks&  cb,
                     const ClipFreezeState*       freezeState = nullptr,
                     juce::Component*             contextOwner = nullptr)
    {
        if (!clip) return;

        juce::PopupMenu menu;

        // ── Standard clip edit operations ─────────────────────────────────
        // Delete must be in the FIRST radial page, never hidden behind More.
        if (cb.deleteSelection)
            menu.addItem(kIdDeleteSelection, "Delete selected clips", true);
        menu.addItem(kIdDelete, cb.deleteSelection ? "Delete this clip" : "Delete", cb.deleteClip != nullptr);
        menu.addItem(kIdCut,       "Cut",       cb.cutClip       != nullptr);
        menu.addItem(kIdCopy,      "Copy",      cb.copyClip      != nullptr);
        menu.addItem(kIdDuplicate, "Duplicate", cb.duplicateClip != nullptr);
        if (cb.playlistDestinations)
        {
            for (const bool move : {true,false})
            {
                const juce::String label = move ? "Move to Playlist" : "Copy to Playlist";
                auto destinations = cb.playlistDestinations(clip,move);
                if (destinations.getNumItems()==1)
                {
                    juce::PopupMenu::MenuItemIterator it(destinations);
                    if (it.next())
                    {
                        auto single=it.getItem();
                        single.text=label+": "+single.text;
                        menu.addItem(single);
                    }
                }
                else
                    menu.addSubMenu(label,destinations,destinations.getNumItems()>0);
            }
        }
        menu.addSeparator();
        menu.addItem(kIdPaste,     "Paste",
                     cb.pasteClip != nullptr && cb.canPaste && cb.canPaste());
        menu.addSeparator();
        menu.addItem(kIdMute,  clip->muted ? "Unmute" : "Mute", cb.muteClip != nullptr);
        menu.addItem(kIdRename, juce::String(juce::CharPointer_UTF8("Rename\xe2\x80\xa6")), cb.renameClip != nullptr);
        menu.addItem(kIdClipProperties, "Clip Properties...", cb.openClipProperties != nullptr);
        menu.addSeparator();

        // Presets are clip-local DSP state, with checked active item.
        // The same item is a toggle: selecting an active preset resets it.
        menu.addSubMenu("Presets", buildPresetsMenu(*clip, cb), cb.applyPreset != nullptr);
        menu.addSubMenu("Recolor Clip", buildClipColorsMenu(), cb.recolorClip != nullptr);
        menu.addSeparator();
        {
            const bool normalized = cb.isClipNormalized ? cb.isClipNormalized(clip) : false;
            juce::PopupMenu::Item normItem;
            normItem.itemID    = kIdNormalize;
            normItem.text      = normalized ? "Revert Normalize" : "Normalize";
            normItem.isEnabled = cb.normalizeClip != nullptr;
            normItem.isTicked  = normalized;
            menu.addItem(normItem);
        }

        menu.addSeparator();

        // ── Automation ────────────────────────────────────────────────────
        menu.addItem(kIdAutomateThisClip,
                     juce::String(juce::CharPointer_UTF8("\xf0\x9f\x8e\x9b  Automate This Clip\xe2\x80\xa6")),
                     cb.openAutomateClipPanel != nullptr);
        menu.addItem(kIdRemoveClipAutomation, "Remove Clip Automation",
                     cb.removeClipAutomation != nullptr);
        // Vocal Tune and its bypass are intentionally absent from clip menus.


        // ── Show ──────────────────────────────────────────
        const auto stableId = clip->id;
        DAW::ApexRadialContextMenu::show(std::move(menu), contextOwner, screenPos,
            [stableId, cb, clip](int result)
            {
                // APEX arrangement supplies a resolver, so an outstanding
                // popup can NEVER dereference a deleted/rebuilt clip.
                auto* current = cb.resolveClipById ? cb.resolveClipById(stableId) : clip;
                if (current != nullptr) handleResult(result, current, cb);
            }, "Clip Edit");
    }

    // showOnEmptyTrack — right-click on empty arrangement space (no clip)
    static void showOnEmptyTrack(juce::Point<int>            screenPos,
                                 const ClipContextCallbacks& cb,
                                 juce::Component*             contextOwner = nullptr)
    {
        juce::PopupMenu menu;
        const bool hasPaste = cb.pasteClip != nullptr && cb.canPaste && cb.canPaste();
        menu.addItem(kIdPaste, "Paste", hasPaste);

        DAW::ApexRadialContextMenu::show(std::move(menu), contextOwner, screenPos,
            [cb](int result)
            {
                if (result == kIdPaste && cb.pasteClip)
                    cb.pasteClip(cb.clickTime, cb.clickTrack);
            });
    }

private:
    // Menu item IDs
    enum IDs : int
    {
        kIdCut              = 1,
        kIdCopy             = 2,
        kIdDuplicate        = 3,
        kIdPaste            = 4,
        kIdDelete           = 5,
        kIdDeleteSelection  = 26,
        kIdMute             = 6,
        kIdRename           = 7,
        kIdClipProperties   = 8,
        kIdPitchTimePanel   = 10,
        kIdBounce           = 11,
        kIdFreeze           = 12,
        kIdUnfreeze         = 13,
        kIdReset            = 14,
        kIdAutomateThisClip = 20,
        kIdVocalTune        = 21,
        kIdVocalTuneBypass  = 22,
        kIdNormalize        = 23,
        kIdVoiceCleaner     = 24,
        kIdRemoveClipAutomation = 25,
        kIdClipColourBase = 400,
        kIdFollowTrackColour = 408,
        kIdTapeStop = 109,
        kIdAutomationBase   = 300,
        // Presets: 100-106
        kIdPresetBase       = 100,
        // Preset curve visibility toggle (inside the Presets submenu)
        kIdPresetCurveVisible = 107,
        // Safe Defaults: 200-204
        kIdSafeDefaultBase  = 200,
    };

    static juce::String buildStatusString(const ArrangementClipModel& clip,
                                           const ClipFreezeState* fs)
    {
        const auto& tp = clip.timePitch;
        juce::String s = TimePitchUICore::modeName(tp.mode);

        if (std::abs(tp.pitchSemitones) > 0.05)
            s += "  " + juce::String(tp.pitchSemitones > 0 ? "+" : "")
               + juce::String(tp.pitchSemitones, 1) + "st";

        if (std::abs(tp.stretchRatio - 1.0) > 0.01)
            s += "  " + juce::String((int)std::round(tp.stretchRatio * 100)) + "%";

        if (fs && fs->frozen) s += "  \xf0\x9f\xa7\x8a Frozen";

        return s;
    }

    /** True when the clip's current time/pitch state matches the preset's
     *  state within tolerance. Used to show the checkmark on the active
     *  preset and to toggle it off when clicked again. */
    static bool presetMatchesState(const TimePitchPreset& preset, const TimePitchState& state) noexcept
    {
        return preset.state.mode == state.mode
            && std::abs(preset.state.pitchSemitones - state.pitchSemitones) < 0.05
            && std::abs(preset.state.stretchRatio - state.stretchRatio) < 0.01
            && std::abs(preset.state.fineTuneCents - state.fineTuneCents) < 0.1
            && preset.state.preserveFormants == state.preserveFormants
            && std::abs(preset.state.formantSemitones - state.formantSemitones) < 0.05;
    }

    static juce::PopupMenu buildPresetsMenu(const ArrangementClipModel& clip,
                                            const ClipContextCallbacks& cb)
    {
        juce::PopupMenu sub;
        juce::PopupMenu::Item tape;
        tape.itemID = kIdTapeStop;
        tape.text = "Tape Stop";
        tape.isEnabled = cb.toggleTapeStop != nullptr;
        tape.isTicked = cb.isTapeStopActive
            ? cb.isTapeStopActive(const_cast<ArrangementClipModel*>(&clip)) : false;
        sub.addItem(tape);
        sub.addSeparator();
        const auto names = TimePitchPresetsCore::allNames();
        const auto presets = TimePitchPresetsCore::allPresets();
        for (int i = 0; i < (int)names.size(); ++i)
        {
            juce::PopupMenu::Item item;
            item.itemID    = kIdPresetBase + i;
            item.text      = names[i];
            item.isEnabled = true;
            item.isTicked  = presetMatchesState(presets[(size_t)i], clip.timePitch);
            sub.addItem(item);
        }

        // The preset curve (clip pitch/stretch automation) is its own lane
        // pair. Applying a preset creates it silently; this toggle reveals or
        // hides it independently of the normal automation-lane visibility.
        sub.addSeparator();
        {
            juce::PopupMenu::Item toggle;
            toggle.itemID    = kIdPresetCurveVisible;
            toggle.text      = "Show Preset Curve";
            toggle.isEnabled = cb.togglePresetCurveVisibility != nullptr;
            toggle.isTicked  = cb.isPresetCurveVisible
                                 ? cb.isPresetCurveVisible(&clip)
                                 : false;
            sub.addItem(toggle);
        }
        return sub;
    }

    static juce::PopupMenu buildClipColorsMenu()
    {
        juce::PopupMenu sub;
        const auto colors = clipPalette();
        const char* names[] = {"Orange", "Green", "Pink", "Blue",
                               "Yellow", "Purple", "Red", "Cyan"};
        for (int index = 0; index < (int)colors.size(); ++index)
            sub.addItem(kIdClipColourBase + index, names[index]);
        sub.addSeparator();
        sub.addItem(kIdFollowTrackColour, "Follow Track Color");
        return sub;
    }

    static std::array<juce::Colour, 8> clipPalette()
    {
        return {juce::Colour(0xFFE07B39), juce::Colour(0xFF4EC94E),
                juce::Colour(0xFFE0559A), juce::Colour(0xFF60A0E0),
                juce::Colour(0xFFE0D060), juce::Colour(0xFFB060E0),
                juce::Colour(0xFFE06060), juce::Colour(0xFF60E0D0)};
    }

    static juce::PopupMenu buildSafeDefaultsMenu()
    {
        juce::PopupMenu sub;
        sub.addItem(kIdSafeDefaultBase + 0, "Vocals  \xe2\x86\x92  Vocal Clean");
        sub.addItem(kIdSafeDefaultBase + 1, "Drums   \xe2\x86\x92  Percussion");
        sub.addItem(kIdSafeDefaultBase + 2, "Loops   \xe2\x86\x92  Stretch");
        sub.addItem(kIdSafeDefaultBase + 3, "FX      \xe2\x86\x92  Texture");
        sub.addItem(kIdSafeDefaultBase + 4, "Chipmunk / Demon  \xe2\x86\x92  Resample");
        return sub;
    }

    // Map safe default index → preset name
    static const char* safeDefaultPresetName(int idx)
    {
        switch (idx)
        {
            case 0: return "Vocal Clean";
            case 1: return "Percussion"; // special: sets mode only
            case 2: return "Stretch";    // special: sets mode only
            case 3: return "Texture Cloud";
            case 4: return "Resample";   // special
            default: return nullptr;
        }
    }

    static void handleResult(int result,
                              ArrangementClipModel* clip,
                              const ClipContextCallbacks& cb)
    {
        if (!clip) return;

        if (result == kIdCut)
        {
            if (cb.cutClip) cb.cutClip(clip);
        }
        else if (result == kIdCopy)
        {
            if (cb.copyClip) cb.copyClip(clip);
        }
        else if (result == kIdDuplicate)
        {
            if (cb.duplicateClip) cb.duplicateClip(clip);
        }
        else if (result == kIdPaste)
        {
            if (cb.pasteClip) cb.pasteClip(cb.clickTime, cb.clickTrack);
        }
        else if (result == kIdDeleteSelection)
        {
            if (cb.deleteSelection) cb.deleteSelection();
        }
        else if (result == kIdDelete)
        {
            if (cb.deleteClip) cb.deleteClip(clip);
        }
        else if (result == kIdMute)
        {
            if (cb.muteClip) cb.muteClip(clip);
        }
        else if (result == kIdRename)
        {
            if (cb.renameClip) cb.renameClip(clip);
        }
        else if (result == kIdClipProperties)
        {
            if (cb.openClipProperties) cb.openClipProperties(clip);
        }
        else if (result == kIdPitchTimePanel)
        {
            if (cb.openTimePitchPanel) cb.openTimePitchPanel(clip);
        }
        else if (result == kIdBounce)
        {
            if (cb.bounceClip) cb.bounceClip(clip);
        }
        else if (result == kIdFreeze)
        {
            if (cb.freezeClip) cb.freezeClip(clip);
        }
        else if (result == kIdUnfreeze)
        {
            if (cb.unfreezeClip) cb.unfreezeClip(clip);
        }
        else if (result == kIdReset)
        {
            if (cb.resetTimePitch) cb.resetTimePitch(clip);
        }
        else if (result == kIdAutomateThisClip)
        {
            if (cb.openAutomateClipPanel) cb.openAutomateClipPanel(clip);
        }
        else if (result == kIdRemoveClipAutomation)
        {
            if (cb.removeClipAutomation) cb.removeClipAutomation(clip);
        }
        else if (result == kIdNormalize)
        {
            if (cb.normalizeClip) cb.normalizeClip(clip);
        }
        else if (result == kIdTapeStop)
        {
            if (cb.toggleTapeStop)
                cb.toggleTapeStop(clip);
        }
        else if (result == kIdPresetCurveVisible)
        {
            if (cb.togglePresetCurveVisibility) cb.togglePresetCurveVisibility(clip);
        }
        else if (result >= kIdPresetBase && result < kIdPresetBase + 7)
        {
            const int idx = result - kIdPresetBase;
            const auto names = TimePitchPresetsCore::allNames();
            if (idx < (int)names.size())
            {
                const auto presets = TimePitchPresetsCore::allPresets();
                if (presetMatchesState(presets[(size_t)idx], clip->timePitch))
                {
                    // Toggle off: clicking the active preset removes the effect.
                    if (cb.resetTimePitch) cb.resetTimePitch(clip);
                }
                else if (cb.applyPreset)
                {
                    cb.applyPreset(clip, names[idx]);
                }
            }
        }
        else if (result >= kIdClipColourBase && result < kIdClipColourBase + 8)
        {
            if (cb.recolorClip)
                cb.recolorClip(clip, clipPalette()[(size_t)(result - kIdClipColourBase)], true);
        }
        else if (result == kIdFollowTrackColour)
        {
            if (cb.recolorClip)
                cb.recolorClip(clip, clip->trackColour, false);
        }
        else if (result >= kIdSafeDefaultBase && result < kIdSafeDefaultBase + 5)
        {
            const int idx = result - kIdSafeDefaultBase;
            applySafeDefault(idx, clip, cb);
        }
    }

    static void applySafeDefault(int idx, ArrangementClipModel* clip,
                                  const ClipContextCallbacks& cb)
    {
        // Safe defaults: apply mode + sensible parameters
        switch (idx)
        {
            case 0: // Vocals → Vocal Clean preset
                if (cb.applyPreset) cb.applyPreset(clip, "Vocal Clean");
                break;
            case 1: // Drums → Percussion mode, identity
            {
                const auto old = clip->timePitch;
                TimePitchState s;
                s.mode           = TimePitchMode::Percussion;
                s.pitchSemitones = 0.0;
                s.stretchRatio   = 1.0;
                clip->timePitch  = s;
                (void)old; // caller should wrap in undo action
                break;
            }
            case 2: // Loops → Stretch mode, identity
            {
                TimePitchState s;
                s.mode           = TimePitchMode::Stretch;
                s.pitchSemitones = 0.0;
                s.stretchRatio   = 1.0;
                clip->timePitch  = s;
                break;
            }
            case 3: // FX → Texture Cloud preset
                if (cb.applyPreset) cb.applyPreset(clip, "Texture Cloud");
                break;
            case 4: // Chipmunk/Demon → Resample, identity (user sets pitch)
            {
                TimePitchState s;
                s.mode           = TimePitchMode::Resample;
                s.pitchSemitones = 0.0;
                s.stretchRatio   = 1.0;
                clip->timePitch  = s;
                break;
            }
            default: break;
        }
    }
};

} // namespace ArrangementEditor
