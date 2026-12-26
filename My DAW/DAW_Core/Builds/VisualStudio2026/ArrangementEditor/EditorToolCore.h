// ===========================================================================
// EditorToolCore.h
// Global tool state for the arrangement editor.
// One tool is active at a time. All mouse events route through the active tool.
// ===========================================================================
#pragma once
#include <JuceHeader.h>
#include "../../../Source/UICore/ApexRadialSelection.h"
#include <functional>
#include <string>

namespace ArrangementEditor
{
    enum class EditorTool
    {
        Select,       // click to select, drag to move
        Split,        // click on clip = cut at cursor position
        RazorEdit,    // drag time/track area = REAPER-style area edit
        Eraser,       // click on clip = delete it
        Draw,         // click empty lane = create new empty clip
        Glue,         // click adjacent clips = merge them
        Mute,         // click clip = toggle mute
        Stretch,      // drag edge of clip = time-stretch (default is trim)
        Zoom,         // drag to zoom into region
        TimeScrub,    // drag timeline = scrub playhead
        MultiSelect
    };

    inline std::string toolName(EditorTool t)
    {
        switch (t)
        {
        case EditorTool::MultiSelect: return "Multiple Select";
        case EditorTool::Select:    return "Select";
        case EditorTool::Split:     return "Split";
        case EditorTool::RazorEdit: return "Razor Edit";
        case EditorTool::Eraser:    return "Eraser";
        case EditorTool::Draw:      return "Draw";
        case EditorTool::Glue:      return "Glue";
        case EditorTool::Mute:      return "Mute";
        case EditorTool::Stretch:   return "Stretch";
        case EditorTool::Zoom:      return "Zoom";
        case EditorTool::TimeScrub: return "Time Scrub";
        default:                    return "Unknown";
        }
    }

    inline char toolShortcut(EditorTool t)
    {
        switch (t)
        {
        case EditorTool::Select:    return 'S';
        case EditorTool::Split:     return 'B';
        case EditorTool::RazorEdit: return 'R';
        case EditorTool::Eraser:    return 'E';
        case EditorTool::Draw:      return 'D';
        case EditorTool::Glue:      return 'G';
        case EditorTool::Mute:      return 'M';
        case EditorTool::Stretch:   return 'X';
        case EditorTool::Zoom:      return 'Z';
        case EditorTool::TimeScrub: return 'T';
        default:                    return ' ';
        }
    }

    // -----------------------------------------------------------------------
    // Global tool state
    // -----------------------------------------------------------------------
    class EditorToolState
    {
    public:
        // -----------------------------------------------------------------------
        // Listener interface — supports multiple observers
        // -----------------------------------------------------------------------
        struct Listener
        {
            virtual ~Listener() = default;
            virtual void activeToolChanged(EditorTool newTool) = 0;
        };

        void addListener(Listener* l)    { m_listeners.add(l); }
        void removeListener(Listener* l) { m_listeners.remove(l); }

        EditorTool getActiveTool() const { return m_active; }
        bool useTouchBladeSwipe() const noexcept { return touchBladeSwipe_; }
        void setTouchBladeSwipe(bool enabled)
        {
            if (touchBladeSwipe_ == enabled) return;
            touchBladeSwipe_ = enabled;
            if (m_active == EditorTool::Split)
                m_listeners.call([](Listener& l) { l.activeToolChanged(EditorTool::Split); });
        }

        juce::Value multipleSelectEnabled { juce::var(false) };

        void toggleTool(EditorTool requested)
        {
            setActiveTool(DAW::ApexRadialSelection::toggle(m_active, requested, EditorTool::Select));
        }

        void toggleMultipleSelect()
        {
            toggleTool(EditorTool::MultiSelect);
        }

        // Recall the most recent distinct tool. Repeated system gestures
        // switch back without firing an action on the clip underneath.
        void recallPencilTool(bool eraser)
        {
            setActiveTool(eraser && m_active != EditorTool::Eraser ? EditorTool::Eraser : m_previous);
        }

        void setActiveTool(EditorTool t)
        {
            if (m_active == t)
            {
                DBG("[ToolState] Tool already active: " << toolName(t));
                return;
            }

            m_previous = m_active;
            m_active = t;
            multipleSelectEnabled = (t == EditorTool::MultiSelect);

            DBG("[ToolState] Active tool changed to: " << toolName(t));

            // Notify all registered listeners
            m_listeners.call([t](Listener& l) { l.activeToolChanged(t); });

            // Keep legacy single-callback support
            if (onToolChanged) onToolChanged(t);
        }

        // Legacy single callback — kept for backward compatibility
        std::function<void(EditorTool)> onToolChanged;

    private:
        EditorTool m_active = EditorTool::Select, m_previous = EditorTool::Select;
        bool touchBladeSwipe_ = true;
        juce::ListenerList<Listener> m_listeners;
    };

} // namespace ArrangementEditor
