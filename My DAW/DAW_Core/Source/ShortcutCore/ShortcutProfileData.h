#pragma once
#include "ShortcutModels.h"
#include "../KeyBindingCore/KeyBindingProfile.h"

namespace DAW::ShortcutProfileData {

// Descriptions are attached to actions, never to DAWs or particular keys.
inline ShortcutEntry describe(const KeyBinding& b)
{
    using A = ActionID;
    const auto label = [&](const char* category, const char* name) -> ShortcutEntry
    {
        return {category, name, b.description(), b.context};
    };
    switch (b.action)
    {
        case A::TransportPlayStop:   return label("Transport", "Play / stop");
        case A::TransportStop:       return label("Transport", "Stop");
        case A::TransportRecord:     return label("Transport", "Start / stop recording");
        case A::TransportToggleLoop: return label("Transport", "Loop on / off");
        case A::TransportJumpStart:  return label("Transport", "Go to start");
        case A::TransportJumpEnd:    return label("Transport", "Go to last clip end");
        case A::CycleMetronome:      return label("Transport", "Cycle metronome mode");
        case A::MarkerAdd:           return label("Transport", "Add marker");
        case A::MarkerNext:          return label("Transport", "Next marker");
        case A::MarkerPrevious:      return label("Transport", "Previous marker");
        case A::ProjectNew:          return label("Project", "New project");
        case A::ProjectOpen:         return label("Project", "Open project");
        case A::ProjectSave:         return label("Project", "Save project");
        case A::ProjectSaveAs:       return label("Project", "Save as");
        case A::ImportFiles:         return label("Project", "Import audio");
        case A::RenderExportMix:     return label("Project", "Export audio");
        case A::EditUndo:            return label("Editing", "Undo");
        case A::EditRedo:            return label("Editing", "Redo");
        case A::EditSelectAll:       return label("Editing", "Select all visible clips");
        case A::ClipDeselect:        return label("Editing", "Deselect clips");
        case A::ClipCopy:            return label("Editing", "Copy clips");
        case A::ClipCut:             return label("Editing", "Cut clips");
        case A::ClipPaste:           return label("Editing", "Paste clips");
        case A::ClipDuplicate:       return label("Editing", "Duplicate clips");
        case A::ClipSplit:           return label("Editing", "Split clips at playhead");
        case A::ClipGlue:            return label("Editing", "Glue selected clips");
        case A::ClipDelete:          return label("Editing", "Delete selected clips");
        case A::TrackAddAudio:       return label("Tracks", "Add audio track");
        case A::TrackDuplicate:      return label("Tracks", "Duplicate track");
        case A::TrackDeleteSelected: return label("Tracks", "Delete selected tracks");
        case A::TrackMuteSelected:   return label("Tracks", "Mute selected tracks");
        case A::TrackSoloSelected:   return label("Tracks", "Solo selected tracks");
        case A::TrackArmSelected:    return label("Tracks", "Arm selected tracks");
        case A::ToolSelect:          return label("Tools", "Select tool");
        case A::ToolSplit:           return label("Tools", "Split tool");
        case A::ToolEraser:          return label("Tools", "Eraser tool");
        case A::ToolDraw:            return label("Tools", "Draw tool");
        case A::ToolStretch:         return label("Tools", "Stretch tool");
        case A::ToolMute:            return label("Tools", "Mute tool");
        case A::ToolZoom:            return label("Tools", "Zoom tool");
        case A::ToolScrub:           return label("Tools", "Time scrub tool");
        case A::ViewToggleMixer:     return label("Views", "Show / hide mixer");
        case A::ViewToggleSettings:  return label("Views", "Open / close settings");
        case A::ViewToggleTrackList: return label("Views", "Show / hide track list");
        case A::ViewToggleFullScreen:return label("Views", "Toggle full screen");
        case A::ViewToggleHistory:   return label("Views", "Show / hide history");
        case A::TrackPrevious:       return label("Mixer focus", "Previous channel");
        case A::TrackNext:           return label("Mixer focus", "Next channel");
        case A::ZoomIn:              return label("Timeline", "Zoom in");
        case A::ZoomOut:             return label("Timeline", "Zoom out");
        case A::ZoomVerticalIn:      return label("Timeline", "Increase track height");
        case A::ZoomVerticalOut:     return label("Timeline", "Decrease track height");
        default:                     return {};
    }
}

inline ShortcutProfile reference(const KeyBindingProfile& bindings)
{
    ShortcutProfile result{bindings.id, bindings.name, {}};
    for (const auto& binding : bindings.bindings)
        result.entries.push_back(describe(binding));
    return result;
}

} // namespace DAW::ShortcutProfileData
