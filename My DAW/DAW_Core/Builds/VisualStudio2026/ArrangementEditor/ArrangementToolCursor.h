#pragma once
#include "EditorToolCore.h"
#include "../../../Source/UICore/CursorThemeCore.h"

namespace ArrangementEditor
{
inline juce::MouseCursor cursorForTool(EditorTool tool)
{
    using C = DAW::CursorThemeCore;
    switch (tool)
    {
        case EditorTool::Split: return C::getToolCursor(C::CursorKind::Scissors);
        case EditorTool::RazorEdit: return C::getToolCursor(C::CursorKind::RazorArea);
        case EditorTool::Eraser: return C::getToolCursor(C::CursorKind::EraseTool);
        case EditorTool::Draw: return C::getToolCursor(C::CursorKind::DrawTool);
        case EditorTool::Glue: return C::getToolCursor(C::CursorKind::GlueTool);
        case EditorTool::Mute: return C::getToolCursor(C::CursorKind::MuteTool);
        case EditorTool::Stretch: return C::getToolCursor(C::CursorKind::StretchTool);
        case EditorTool::Zoom: return C::getToolCursor(C::CursorKind::ZoomTool);
        case EditorTool::TimeScrub: return C::getToolCursor(C::CursorKind::ScrubTool);
        case EditorTool::MultiSelect: return C::getToolCursor(C::CursorKind::MultiTool);
        case EditorTool::Select: break;
    }
    return C::getDefaultArrow();
}
}
