// ===========================================================================
// ArrangementToolbarCore.h
// Visible toolbar with tool buttons (Select, Split/Blade, Eraser, etc.)
// Shows at top of arrangement view with clear icons
// ===========================================================================
#pragma once
#include <JuceHeader.h>
#include "EditorToolCore.h"
#include "../../../Source/UICore/ToolbarPress.h"
#include <functional>

namespace ArrangementEditor
{
    class ArrangementToolbarCore : public juce::Component,
                                   public juce::TooltipClient,
                                   private EditorToolState::Listener
    {
    public:
        ArrangementToolbarCore(EditorToolState& toolState);
        void setMetronomeEnabledQuery(std::function<bool()> q) { m_isMetronomeEnabled = std::move(q); repaint(); }
        void setMetronomeToggleAction(std::function<void()> a) { m_toggleMetronome = std::move(a); }
        ~ArrangementToolbarCore() override;

        void paint(juce::Graphics& g) override;
        void resized() override;

        juce::String getTooltip() override { return m_currentTooltip; }

        // Mobile Tools uses the same canonical state and callbacks as the desktop strip.
        bool isAutoArmEnabled() const { return m_isAutoArmEnabled && m_isAutoArmEnabled(); }
        bool isAutoPlaylistEnabled() const { return m_isAutoPlaylistEnabled && m_isAutoPlaylistEnabled(); }
        void toggleAutoArm() { if (m_toggleAutoArm) m_toggleAutoArm(); repaint(); }
        void toggleAutoPlaylist() { if (m_toggleAutoPlaylist) m_toggleAutoPlaylist(); repaint(); }
        void requestAddTrack() { if (onAddTrackRequested) onAddTrackRequested(); }
        void chooseSnapMode(int index)
        {
            if (index < 0 || index > 8) return;
            setSelectedSnapModeIndex(index);
            if (onSnapModeSelected) onSnapModeSelected(index);
        }
        static juce::String snapLabel(int index) { return snapModeLabelForIndex(index); }

        void setSelectedSnapModeIndex(int index);
        int getSelectedSnapModeIndex() const noexcept { return m_selectedSnapModeIndex; }

        std::function<void(EditorTool)> onToolChanged;
        std::function<void(int)> onSnapModeSelected;

        // Compact "+" add-track button (no permanent "Add New Track" text).
        std::function<void()> onAddTrackRequested;

        /** Real button component for the Quick New Track entry point.
         *  As a real JUCE component it consumes its own mouse/touch events
         *  exclusively — a pointer-down on "+" can never fall through to a
         *  lane, clip, or track scrolled underneath the pinned toolbar. */
        class AddTrackButton final : public DAW::phoneui::ToolbarButton
        {
        public:
            AddTrackButton() : ToolbarButton("Quick New Track", "Create named tracks and buses in Quick Workflow.") {}

            // APEX signal-core tokens (mirrors the toolbar's local Col set —
            // kept private to this component so it never collides with the
            // per-file Col namespaces used across ArrangementEditor).
            static constexpr uint32_t kBtnNormal = 0xFF111522; // panelC
            static constexpr uint32_t kBtnHover  = 0xFF1A2233; // borderSoftA
            static constexpr uint32_t kBorder    = 0xFF22283A; // borderSoftB
            static constexpr uint32_t kAccent    = 0xFFFF1678; // magenta

            void paintButton(juce::Graphics& g, bool shouldDrawButtonAsHighlighted,
                             bool shouldDrawButtonAsDown) override
            {
                const auto bounds = getLocalBounds().toFloat();
                const auto base = shouldDrawButtonAsDown || shouldDrawButtonAsHighlighted
                    ? fromU32(kBtnHover)
                    : fromU32(kBtnNormal);
                g.setColour(base);
                g.fillRoundedRectangle(bounds, 4.f);
                g.setColour(fromU32(kBorder));
                g.drawRoundedRectangle(bounds.reduced(0.5f), 4.f, 1.f);
                g.setColour(fromU32(kAccent));
                g.setFont(juce::Font("Segoe UI", 20.f, juce::Font::plain));
                g.drawText("+", getLocalBounds(), juce::Justification::centred);
            }

        private:
            static juce::Colour fromU32(uint32_t c)
            {
                return juce::Colour(
                    (uint8_t)(c >> 16), (uint8_t)(c >> 8),
                    (uint8_t)c,         (uint8_t)(c >> 24));
            }
        };

        /** Screen/anchor bounds of the Quick New Track button (for the Quick
         *  Track Builder popup anchoring and for tests). */
        juce::Rectangle<int> getAddTrackButtonBounds() const noexcept { return m_addTrackBounds; }
        juce::Rectangle<int> getAddTrackButtonScreenBounds() const
        {
            return m_addTrackBounds.isEmpty() ? m_addTrackBounds
                                              : m_addTrackBounds + getScreenPosition();
        }

        // Brush is a track preference, separate from the active clip tool.
        std::function<void()> onToggleAutomationBrush;
        bool canToggleBrush() const { return m_brushButton.isEnabled(); }
        juce::String brushLabel() const
        {
            if (!canToggleBrush()) return "Brush: Select track";
            return m_brushButton.getToggleState() ? "Brush: On" : "Brush: Off";
        }
        void setBrushState(bool available, bool active);
        void toggleBrush() { if (onToggleAutomationBrush) onToggleAutomationBrush(); }

        // Automation record arm toggle
        void setAutoArmEnabledQuery(std::function<bool()> q) { m_isAutoArmEnabled = std::move(q); repaint(); }
        void setAutoArmToggleAction(std::function<void()> a) { m_toggleAutoArm = std::move(a); }

        // Arrangement-level master for automatic recording playlists.
        void setAutoPlaylistEnabledQuery(std::function<bool()> q)
        {
            m_isAutoPlaylistEnabled = std::move(q);
            repaint();
        }
        void setAutoPlaylistToggleAction(std::function<void()> a)
        {
            m_toggleAutoPlaylist = std::move(a);
        }

    private:
        EditorToolState& m_toolState;

        std::function<bool()> m_isMetronomeEnabled;
        std::function<void()> m_toggleMetronome;
        std::function<bool()> m_isAutoArmEnabled;
        std::function<void()> m_toggleAutoArm;
        std::function<bool()> m_isAutoPlaylistEnabled;
        std::function<void()> m_toggleAutoPlaylist;

        struct ToolButton
        {
            EditorTool tool;
            juce::Rectangle<int> bounds;
            juce::String label;
            juce::String icon;
            bool hovered = false;
        };

        class BrushButton final : public DAW::phoneui::ToolbarButton
        {
        public:
            BrushButton() : ToolbarButton("Brush") {}
            void paintButton(juce::Graphics&, bool hover, bool down) override;
        };
        BrushButton m_brushButton;
        DAW::phoneui::MultipleSelectButton m_multiSelectButton;
        DAW::phoneui::ToolbarPress m_press{*this};
        DAW::phoneui::ToolHintCard m_multiHint;
        std::vector<ToolButton> m_buttons;
        juce::Rectangle<int> m_snapButtonBounds;
        juce::Rectangle<int> m_metronomeBounds;
        juce::Rectangle<int> m_autoArmBounds;
        juce::Rectangle<int> m_autoPlaylistBounds;
        juce::Rectangle<int> m_addTrackBounds;
        AddTrackButton m_addTrackBtn;
        juce::Rectangle<int> m_moreBounds;
        void showMoreTools();
        void activateTool(EditorTool tool);
        bool m_metronomeHovered = false;
        bool m_snapButtonHovered = false;
        bool m_autoArmHovered = false;
        bool m_autoPlaylistHovered = false;
        int m_selectedSnapModeIndex = 0;
        juce::String m_currentTooltip;

        void buildButtons();
        void mouseMove(const juce::MouseEvent& e) override;
        void mouseExit(const juce::MouseEvent& e) override;
        void mouseDown(const juce::MouseEvent& e) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent& e) override;
        void visibilityChanged() override;
        void activateAt(const juce::MouseEvent& e);
        void showSnapMenu();
        void updateTooltip(juce::Point<int> pos);
        static juce::String snapModeLabelForIndex(int index);

        // EditorToolState::Listener
        void activeToolChanged(EditorTool newTool) override;

        static juce::Colour fromU32(uint32_t c)
        {
            return juce::Colour(
                (uint8_t)(c >> 16), (uint8_t)(c >> 8),
                (uint8_t)c,         (uint8_t)(c >> 24));
        }
    };

} // namespace ArrangementEditor
