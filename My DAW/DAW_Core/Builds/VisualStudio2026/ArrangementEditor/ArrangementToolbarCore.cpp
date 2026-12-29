#include "../../../Source/UICore/GraphicsQuality.h"
// ===========================================================================
// ArrangementToolbarCore.cpp
// ===========================================================================
#include "../../../Source/UICore/ApexSelectionSheet.h"
#include "../../../Source/UICore/ApexPhoneToolsVisuals.h"
#include "ArrangementToolbarCore.h"
#include "../../../Source/UICore/ArrangementHeaderLayout.h"

namespace ArrangementEditor
{
    namespace Col
    {
        // APEX signal-core tokens (see ThemeCore::ApexTokens)
        constexpr uint32_t bg = 0xFF070A10;        // deepestB
        constexpr uint32_t text = 0xFFA6ADBC;      // textSecondary
        constexpr uint32_t accent = 0xFFFF1678;    // magenta
        constexpr uint32_t btnNormal = 0xFF111522; // panelC
        constexpr uint32_t btnHover = 0xFF1A2233;  // borderSoftA
        constexpr uint32_t border = 0xFF22283A;    // borderSoftB
        constexpr uint32_t pink = 0xFFFF1678;      // classic eraser pink half
    }

    ArrangementToolbarCore::ArrangementToolbarCore(EditorToolState& toolState)
        : m_toolState(toolState)
    {
        // Keep consistent with TrackList top header (48px) so the arrangement content
        // doesn't overlap the toolbar when laid out.
        buildButtons();

        // Real component for the Quick New Track "+" — exclusive pointer
        // consumption (click-through fix): the button is the deepest
        // hit-test winner inside its bounds, so nothing underneath (lane,
        // clip, Master track) can receive the same pointer interaction.
        m_addTrackBtn.setClickingTogglesState(false);
        m_multiSelectButton.getToggleStateValue().referTo(m_toolState.multipleSelectEnabled);
        m_multiSelectButton.onHint = [this](const auto& title, const auto& help) {
            m_multiHint.showFor(m_multiSelectButton, m_multiSelectButton.getLocalBounds(), title, help);
        };
        m_multiSelectButton.onClick = [this] {
            if (!m_multiSelectButton.allowCommand()) return;
            m_toolState.toggleMultipleSelect();
            if (onToolChanged) onToolChanged(m_toolState.getActiveTool());
        };
        addAndMakeVisible(m_multiSelectButton);
        m_brushButton.onClick = [this] { toggleBrush(); };
        m_brushButton.setEnabled(false);
        addChildComponent(m_brushButton);
        addChildComponent(m_addTrackBtn);
        setSize(800, 48);
        m_addTrackBtn.onClick = [this]
        {
            if (onAddTrackRequested)
                onAddTrackRequested();
        };

        m_toolState.addListener(this);
    }

    ArrangementToolbarCore::~ArrangementToolbarCore()
    {
        m_toolState.removeListener(this);
    }

    void ArrangementToolbarCore::BrushButton::paintButton(juce::Graphics& g, bool hover, bool down)
    {
        const auto bounds = getLocalBounds().toFloat();
        const bool active = getToggleState();
        g.setColour(fromU32(active ? Col::accent : (hover || down) ? Col::btnHover : Col::btnNormal));
        g.fillRoundedRectangle(bounds, 4.f);
        g.setColour(fromU32(active ? Col::accent : Col::border));
        g.drawRoundedRectangle(bounds.reduced(.5f), 4.f, 1.f);
        const auto ink = fromU32(active ? 0xFFFFFFFF : Col::text).withAlpha(isEnabled() ? 1.f : .45f);
        DAW::phoneui::drawGlyph(g, DAW::phoneui::Glyph::Brush,
            bounds.withTrimmedBottom(11.f).withSizeKeepingCentre(20.f, 20.f), ink);
        g.setColour(ink);
        g.setFont(juce::Font(juce::FontOptions(10.f)));
        g.drawText("Brush", getLocalBounds().removeFromBottom(14), juce::Justification::centred);
    }

    void ArrangementToolbarCore::setBrushState(bool available, bool active)
    {
        if (available == m_brushButton.isEnabled() && active == m_brushButton.getToggleState()) return;
        m_brushButton.setEnabled(available);
        m_brushButton.setToggleState(active, juce::dontSendNotification);
        m_brushButton.setTooltip(brushLabel() + "\n" + DAW::phoneui::toolHint("Brush"));
    }

    void ArrangementToolbarCore::buildButtons()
    {
        m_buttons.clear();

        const struct { EditorTool tool; juce::String label; juce::String icon; } tools[] = {
            { EditorTool::Select,    "Select",    juce::CharPointer_UTF8("\xe2\x86\x92") },
            { EditorTool::MultiSelect, "Multi",     "+" },
            { EditorTool::Split,     "Blade",     juce::CharPointer_UTF8("\xe2\x9c\x82") },
            { EditorTool::Eraser,    "Eraser",    juce::CharPointer_UTF8("") }, // custom classic eraser
            { EditorTool::Draw,      "Draw",      juce::CharPointer_UTF8("\xe2\x9c\x8e") },
            { EditorTool::Glue,      "Glue",      juce::CharPointer_UTF8("\xe2\x8a\x95") },
            { EditorTool::Mute,      "Mute",      juce::CharPointer_UTF8("\xf0\x9f\x94\x87") },
            { EditorTool::Stretch,   "Stretch",   juce::CharPointer_UTF8("\xe2\x86\x94") },
            { EditorTool::Zoom,      "Zoom",      juce::CharPointer_UTF8("\xf0\x9f\x94\x8d") },
            { EditorTool::TimeScrub, "Scrub",     juce::CharPointer_UTF8("\xe2\x8f\xa9") }
        };

        for (auto& t : tools)
        {
            ToolButton btn;
            btn.tool = t.tool;
            btn.label = t.label;
            btn.icon = t.icon;
            m_buttons.push_back(btn);
        }
    }

    void ArrangementToolbarCore::paint(juce::Graphics& g)
    {
        auto b = getLocalBounds();

        // Background
        if (::DAW::graphics::isLite())
        {
            g.setColour(juce::Colour(0xff15171e));
            g.fillRect(b);
        }
        else
        {
            g.setColour(fromU32(Col::bg));
            g.fillRect(b);

        }
        // Bottom border
        g.setColour(fromU32(Col::border));
        g.drawHorizontalLine(b.getBottom() - 1, 0.f, (float)b.getWidth());

        // ── Functional group separators ─────────────────────────────────────
        // Group 1: edit tools (Select..Scrub). Group 2: snap/metro/auto-arm.
        // Group 3: compact "+" add-track. Subtle vertical hairlines separate
        // the groups so the toolbar reads as functional clusters.
        if (!m_buttons.empty() && !m_buttons.back().bounds.isEmpty() && !m_autoPlaylistBounds.isEmpty())
        {
            const int sepX = m_buttons.back().bounds.getRight() + 8;
            g.setColour(fromU32(Col::border).withAlpha(0.6f));
            g.drawVerticalLine(sepX, 10.f, (float)(b.getHeight() - 10));
        }
        if (!m_autoPlaylistBounds.isEmpty())
        {
            const int sepX = m_autoPlaylistBounds.getRight() + 5;
            g.setColour(fromU32(Col::border).withAlpha(0.6f));
            g.drawVerticalLine(sepX, 10.f, (float)(b.getHeight() - 10));
        }

        // Metronome button (positioned rightmost — painted first so it goes
        // behind more important controls when clipped).
        if (!m_metronomeBounds.isEmpty())
        {
            const bool active = m_isMetronomeEnabled ? m_isMetronomeEnabled() : false;
            const auto base = active ? fromU32(Col::accent) : fromU32(m_metronomeHovered ? Col::btnHover : Col::btnNormal);
            g.setColour(base);
            g.fillRoundedRectangle(m_metronomeBounds.toFloat(), 4.f);
            g.setColour(fromU32(active ? Col::accent : Col::border));
            g.drawRoundedRectangle(m_metronomeBounds.toFloat().reduced(0.5f), 4.f, 1.f);

            g.setColour(fromU32(active ? 0xFFFFFFFF : Col::text));
            g.setFont(juce::Font("Segoe UI", 18.f, juce::Font::plain));
            g.drawText(juce::String(juce::CharPointer_UTF8("\xF0\x9F\x8E\xB5")), m_metronomeBounds.withTrimmedBottom(12), juce::Justification::centred);
            g.setFont(juce::Font("Segoe UI", 10.f, juce::Font::plain));
            g.drawText("Metro", m_metronomeBounds.withTrimmedTop(20), juce::Justification::centred);
        }

        // Snap button
        if (!m_snapButtonBounds.isEmpty())
        {
            const bool snapActive = m_selectedSnapModeIndex > 0;
            if (snapActive)
            {
                g.setColour(fromU32(Col::accent));
                g.fillRoundedRectangle(m_snapButtonBounds.toFloat(), 4.f);
            }
            else if (m_snapButtonHovered)
            {
                g.setColour(fromU32(Col::btnHover));
                g.fillRoundedRectangle(m_snapButtonBounds.toFloat(), 4.f);
            }
            else
            {
                g.setColour(fromU32(Col::btnNormal));
                g.fillRoundedRectangle(m_snapButtonBounds.toFloat(), 4.f);
            }

            g.setColour(fromU32(snapActive ? Col::accent : Col::border));
            g.drawRoundedRectangle(m_snapButtonBounds.toFloat().reduced(0.5f), 4.f, 1.f);

            g.setColour(fromU32(snapActive ? 0xFFFFFFFF : Col::text));
            g.setFont(juce::Font("Segoe UI", 10.f, juce::Font::plain));
            g.drawText("Snap", m_snapButtonBounds.getX(), m_snapButtonBounds.getY() + 3,
                       m_snapButtonBounds.getWidth(), 10, juce::Justification::centred);

            g.setFont(juce::Font("Segoe UI", 11.f, juce::Font::bold));
            g.drawText(snapModeLabelForIndex(m_selectedSnapModeIndex),
                       m_snapButtonBounds.getX() + 6, m_snapButtonBounds.getY() + 13,
                       m_snapButtonBounds.getWidth() - 18, 14, juce::Justification::centredLeft, true);

            juce::Path arrow;
            const float arrowCx = (float)m_snapButtonBounds.getRight() - 9.0f;
            const float arrowCy = (float)m_snapButtonBounds.getCentreY() + 3.0f;
            arrow.addTriangle(arrowCx - 3.0f, arrowCy - 1.5f,
                              arrowCx + 3.0f, arrowCy - 1.5f,
                              arrowCx,         arrowCy + 2.5f);
            g.fillPath(arrow);
        }

        // Tool buttons — icons only (words removed; tooltips carry the names).
        for (auto& btn : m_buttons)
        {
            if (btn.bounds.isEmpty() || btn.tool == EditorTool::MultiSelect) continue;
            bool isActive = (m_toolState.getActiveTool() == btn.tool);

            // Button background
            if (isActive)
            {
                g.setColour(fromU32(Col::accent));
                g.fillRoundedRectangle(btn.bounds.toFloat(), 4.f);
            }
            else if (btn.hovered)
            {
                g.setColour(fromU32(Col::btnHover));
                g.fillRoundedRectangle(btn.bounds.toFloat(), 4.f);
            }
            else
            {
                g.setColour(fromU32(Col::btnNormal));
                g.fillRoundedRectangle(btn.bounds.toFloat(), 4.f);
            }

            // Border
            g.setColour(fromU32(isActive ? Col::accent : Col::border));
            g.drawRoundedRectangle(btn.bounds.toFloat().reduced(0.5f), 4.f, 1.f);

            const auto iconInk = fromU32(isActive ? 0xFFFFFFFF : Col::text)
                .withAlpha(1.f);
            DAW::phoneui::drawGlyph(g, DAW::phoneui::glyphFor(juce::String(toolName(btn.tool))),
                btn.bounds.toFloat().withSizeKeepingCentre(20.f,20.f), iconInk);

            // Keyboard shortcut hint
            char key = toolShortcut(btn.tool);
            if (key != ' ' && btn.bounds.getWidth() >= 40)
            {
                g.setColour(fromU32(Col::text).withAlpha(0.5f));
                g.setFont(juce::Font("Segoe UI", 8.f, juce::Font::plain));
                g.drawText(juce::String::charToString(key),
                          btn.bounds.getX() + 2, btn.bounds.getY() + 2, 12, 12,
                          juce::Justification::centred);
            }
        }

        // Automation arm button — painted last so it is visible even when the
        // toolbar is narrow enough to clip the rightmost controls.
        if (!m_autoArmBounds.isEmpty())
        {
            const bool active = m_isAutoArmEnabled ? m_isAutoArmEnabled() : false;
            const auto base = active ? juce::Colour(0xFFE74C3C) : fromU32(m_autoArmHovered ? Col::btnHover : Col::btnNormal);
            g.setColour(base);
            g.fillRoundedRectangle(m_autoArmBounds.toFloat(), 4.f);
            g.setColour(fromU32(active ? 0xFFE74C3C : Col::border));
            g.drawRoundedRectangle(m_autoArmBounds.toFloat().reduced(0.5f), 4.f, 1.f);

            g.setColour(fromU32(active ? 0xFFFFFFFF : Col::text));
            g.setFont(juce::Font("Segoe UI", 18.f, juce::Font::plain));
            g.drawText(juce::CharPointer_UTF8("\xe2\x9a\xbf"), m_autoArmBounds.withTrimmedBottom(12), juce::Justification::centred);
            g.setFont(juce::Font("Segoe UI", 10.f, juce::Font::plain));
            g.drawText("Auto", m_autoArmBounds.withTrimmedTop(20), juce::Justification::centred);
        }

        // Master automatic playlist switch. Default OFF = manual recording.
        if (!m_autoPlaylistBounds.isEmpty())
        {
            const bool active = m_isAutoPlaylistEnabled && m_isAutoPlaylistEnabled();
            g.setColour(fromU32(active ? Col::accent
                                      : (m_autoPlaylistHovered ? Col::btnHover : Col::btnNormal)));
            g.fillRoundedRectangle(m_autoPlaylistBounds.toFloat(), 4.f);
            g.setColour(fromU32(active ? Col::accent : Col::border));
            g.drawRoundedRectangle(m_autoPlaylistBounds.toFloat().reduced(0.5f), 4.f, 1.f);
            g.setColour(fromU32(active ? 0xFFFFFFFF : Col::text));
            g.setFont(juce::Font("Segoe UI", 11.f, juce::Font::bold));
            g.drawText("AUTO PL", m_autoPlaylistBounds.withTrimmedBottom(17),
                       juce::Justification::centred);
            g.setFont(juce::Font("Segoe UI", 10.f, juce::Font::plain));
            g.drawText(active ? "ON" : "OFF", m_autoPlaylistBounds.withTrimmedTop(22),
                       juce::Justification::centred);
        }

        if (!m_moreBounds.isEmpty())
        {
            g.setColour(fromU32(Col::btnNormal));
            g.fillRoundedRectangle(m_moreBounds.toFloat(), 4.f);
            g.setColour(fromU32(Col::border));
            g.drawRoundedRectangle(m_moreBounds.toFloat().reduced(0.5f), 4.f, 1.f);
            g.setColour(fromU32(Col::text));
            const auto centre = m_moreBounds.getCentre().toFloat();
            for (int k = -1; k <= 1; ++k)
                g.fillEllipse(centre.x + k * 7.f - 1.75f, centre.y - 1.75f, 3.5f, 3.5f);
        }
        m_press.paint(g);
    }

    void ArrangementToolbarCore::resized()
    {
        m_press.cancel();
        m_multiHint.dismiss();
       #if JUCE_ANDROID || JUCE_IOS
        constexpr bool mobile = true;
       #else
        constexpr bool mobile = false;
       #endif
        const auto row = DAW::mobile::arrangementStrip(getWidth(), getHeight(), mobile);
        const auto box = [](DAW::mobile::PanelBounds p) -> juce::Rectangle<int>
        {
            return {p.x, p.y, p.width, p.height};
        };
        jassert(m_buttons.size() == row.tools.size());
        for (size_t i = 0; i < m_buttons.size(); ++i)
        {
            auto& btn = m_buttons[i];
            btn.bounds = i < row.tools.size() ? box(row.tools[i]) : juce::Rectangle<int>{};
            btn.hovered = false;
            if (btn.tool == EditorTool::MultiSelect)
            {
                m_multiSelectButton.setBounds(btn.bounds);
                m_multiSelectButton.setVisible(!btn.bounds.isEmpty());
            }
        }
        m_brushButton.setBounds(box(row.brush));
        m_brushButton.setVisible(row.brush.width > 0);
        m_addTrackBounds = box(row.add);
        m_addTrackBtn.setBounds(m_addTrackBounds);
        m_addTrackBtn.setVisible(!m_addTrackBounds.isEmpty());
        m_snapButtonBounds = box(row.snap);
        m_metronomeBounds = box(row.metro);
        m_autoPlaylistBounds = box(row.playlist);
        m_autoArmBounds = box(row.arm);
        m_moreBounds = box(row.more);
        m_snapButtonHovered = m_metronomeHovered = m_autoArmHovered = m_autoPlaylistHovered = false;
        m_currentTooltip.clear();
    }

    void ArrangementToolbarCore::activateTool(EditorTool tool)
    {
        if (tool == EditorTool::Glue)
        {
            if (onToolChanged) onToolChanged(tool);
            return;
        }
        m_toolState.toggleTool(tool);
        if (onToolChanged) onToolChanged(m_toolState.getActiveTool());
        repaint();
    }

    void ArrangementToolbarCore::showMoreTools()
    {
        juce::PopupMenu menu;
        for (size_t i = 0; i < m_buttons.size(); ++i)
        {
            const auto& btn = m_buttons[i];
            if (btn.bounds.isEmpty())
                menu.addItem((int)i + 1, btn.label, true, m_toolState.getActiveTool() == btn.tool);
        }
        if (!m_brushButton.isVisible())
            menu.addItem(104, brushLabel(), canToggleBrush(), m_brushButton.getToggleState());
        if (m_autoPlaylistBounds.isEmpty()) menu.addItem(101, "Auto playlist", true, isAutoPlaylistEnabled());
        if (m_autoArmBounds.isEmpty()) menu.addItem(102, "Auto arm", true, isAutoArmEnabled());
        if (m_metronomeBounds.isEmpty()) menu.addItem(103, "Metronome", true, m_isMetronomeEnabled && m_isMetronomeEnabled());
        if (m_snapButtonBounds.isEmpty())
        {
            juce::PopupMenu snap;
            for (int i = 0; i <= 8; ++i)
                snap.addItem(110 + i, snapModeLabelForIndex(i), true, i == m_selectedSnapModeIndex);
            menu.addSubMenu("Snap", snap);
        }
        const auto options = juce::PopupMenu::Options().withTargetComponent(this)
            .withTargetScreenArea(localAreaToGlobal(m_moreBounds));
        ::DAW::UI::showApexMenu(menu, options,
            [safe = juce::Component::SafePointer<ArrangementToolbarCore>(this)](int choice)
            {
                if (!safe || choice <= 0) return;
                if (choice <= (int)safe->m_buttons.size())
                    safe->activateTool(safe->m_buttons[(size_t)(choice - 1)].tool);
                else if (choice == 101) safe->toggleAutoPlaylist();
                else if (choice == 102) safe->toggleAutoArm();
                else if (choice == 103 && safe->m_toggleMetronome) safe->m_toggleMetronome();
                else if (choice == 104) safe->toggleBrush();
                else if (choice >= 110 && choice <= 118) safe->chooseSnapMode(choice - 110);
                if (safe) safe->repaint();
            });
    }

    void ArrangementToolbarCore::setSelectedSnapModeIndex(int index)
    {
        index = juce::jlimit(0, 8, index);
        if (m_selectedSnapModeIndex == index)
            return;

        m_selectedSnapModeIndex = index;
        repaint();
    }

    void ArrangementToolbarCore::mouseMove(const juce::MouseEvent& e)
    {
        bool needsRepaint = false;
        for (auto& btn : m_buttons)
        {
            bool wasHovered = btn.hovered;
            btn.hovered = btn.bounds.contains(e.getPosition());
            if (wasHovered != btn.hovered)
                needsRepaint = true;
        }
        const bool wasSnapHovered = m_snapButtonHovered;
        m_snapButtonHovered = m_snapButtonBounds.contains(e.getPosition());
        if (wasSnapHovered != m_snapButtonHovered)
            needsRepaint = true;

        const bool wasMetroHovered = m_metronomeHovered;
        m_metronomeHovered = m_metronomeBounds.contains(e.getPosition());
        if (wasMetroHovered != m_metronomeHovered)
            needsRepaint = true;

        const bool wasAutoArmHovered = m_autoArmHovered;
        m_autoArmHovered = m_autoArmBounds.contains(e.getPosition());
        if (wasAutoArmHovered != m_autoArmHovered)
            needsRepaint = true;

        const bool wasAutoPlaylistHovered = m_autoPlaylistHovered;
        m_autoPlaylistHovered = m_autoPlaylistBounds.contains(e.getPosition());
        if (wasAutoPlaylistHovered != m_autoPlaylistHovered)
            needsRepaint = true;

        updateTooltip(e.getPosition());

        if (needsRepaint)
            repaint();
    }

    void ArrangementToolbarCore::mouseExit(const juce::MouseEvent&)
    {
        for (auto& btn : m_buttons)
            btn.hovered = false;
        m_snapButtonHovered = false;
        m_metronomeHovered = false;
        m_autoArmHovered = false;
        m_autoPlaylistHovered = false;
        m_currentTooltip = {};
        repaint();
    }

    void ArrangementToolbarCore::mouseDown(const juce::MouseEvent& e)
    {
        if (!DAW::ApexPointerPolicy::isDirect(e) || e.mods.isRightButtonDown())
            return activateAt(e);
        const auto point = e.getPosition();
        for (const auto& btn : m_buttons)
            if (btn.bounds.contains(point))
            {
                m_press.begin(e, btn.bounds, juce::String(toolName(btn.tool)));
                return;
            }
        if (m_snapButtonBounds.contains(point)) m_press.begin(e, m_snapButtonBounds, "Snap");
        else if (m_autoPlaylistBounds.contains(point)) m_press.begin(e, m_autoPlaylistBounds, "Auto Playlist");
        else if (m_autoArmBounds.contains(point)) m_press.begin(e, m_autoArmBounds, "Automation");
        else if (m_metronomeBounds.contains(point))
            m_press.begin(e, m_metronomeBounds, "Metronome", "Toggle the metronome click during playback and recording.");
        else if (m_moreBounds.contains(point))
            m_press.begin(e, m_moreBounds, "More tools", "Show the editing tools and settings that do not fit on this toolbar.");
    }

    void ArrangementToolbarCore::mouseDrag(const juce::MouseEvent& e)
    {
        if (DAW::ApexPointerPolicy::isDirect(e)) m_press.move(e);
    }

    void ArrangementToolbarCore::mouseUp(const juce::MouseEvent& e)
    {
        if (DAW::ApexPointerPolicy::isDirect(e) && m_press.release(e)) activateAt(e);
    }

    void ArrangementToolbarCore::visibilityChanged()
    {
        if (!isShowing()) { m_press.cancel(); m_multiHint.dismiss(); }
    }

    void ArrangementToolbarCore::activateAt(const juce::MouseEvent& e)
    {
        if (m_snapButtonBounds.contains(e.getPosition()))
        {
            showSnapMenu();
            return;
        }

        if (m_metronomeBounds.contains(e.getPosition()))
        {
            if (m_toggleMetronome)
                m_toggleMetronome();
            repaint();
            return;
        }

        if (m_autoArmBounds.contains(e.getPosition()))
        {
            if (m_toggleAutoArm)
                m_toggleAutoArm();
            repaint();
            return;
        }
        if (m_autoPlaylistBounds.contains(e.getPosition()))
        {
            if (m_toggleAutoPlaylist)
                m_toggleAutoPlaylist();
            repaint();
            return;
        }

        if (m_moreBounds.contains(e.getPosition()))
        {
            showMoreTools();
            return;
        }

        for (auto& btn : m_buttons)
        {
            if (btn.bounds.contains(e.getPosition()))
            {
                if (btn.tool == EditorTool::Split && e.mods.isRightButtonDown())
                {
                    juce::PopupMenu menu;
                    menu.addItem(1,"Split: Swipe",true,m_toolState.useTouchBladeSwipe());
                    menu.addItem(2,"Split: Tap",true,!m_toolState.useTouchBladeSwipe());
                    ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options().withTargetComponent(this),
                        [safe=juce::Component::SafePointer<ArrangementToolbarCore>(this)](int result)
                        { if (safe && result != 0) safe->m_toolState.setTouchBladeSwipe(result == 1); });
                    return;
                }
                activateTool(btn.tool);
                return;
            }
        }
    }

    void ArrangementToolbarCore::activeToolChanged(EditorTool newTool)
    {
        DBG("[Toolbar] Listener received active tool: " << toolName(newTool));
        repaint();
    }

    void ArrangementToolbarCore::updateTooltip(juce::Point<int> pos)
    {
        // Tool buttons — detailed descriptions with keyboard shortcuts
        for (auto& btn : m_buttons)
        {
            if (btn.bounds.contains(pos))
            {
                juce::String tip;
                const char key = toolShortcut(btn.tool);
                const juce::String keyStr = (key != ' ')
                    ? (juce::String(" [") + juce::String::charToString(key) + juce::String("]"))
                    : juce::String();

                const juce::String name(toolName(btn.tool));
                tip = name + keyStr
                    + "\n" + DAW::phoneui::toolHint(name);
                if (btn.tool == EditorTool::Split) tip += "\nRight-click Split to choose touch behavior.";
                m_currentTooltip = tip;
                return;
            }
        }

        // Automation arm button
        if (m_autoArmBounds.contains(pos))
        {
            const bool armed = m_isAutoArmEnabled ? m_isAutoArmEnabled() : false;
            m_currentTooltip = "Automation Record Arm"
                + juce::String(armed ? " (ON)" : " (OFF)")
                + "\nToggle automation recording for all tracks."
                + "\nWhen enabled, parameter changes during playback"
                + "\nare recorded as automation data in Touch mode."
                + "\nClick to toggle on or off.";
            return;
        }

        if (m_autoPlaylistBounds.contains(pos))
        {
            const bool enabled = m_isAutoPlaylistEnabled && m_isAutoPlaylistEnabled();
            m_currentTooltip = "Auto Playlists" + juce::String(enabled ? " (ON)" : " (OFF)")
                + "\nON: automatically archive overlapping takes and loop passes."
                + "\nOFF: manual workflow, no new playlists created by recording."
                + "\nUse each track's WAV menu > New Playlist or Duplicate Main"
                + "\nto prepare alternate takes manually, as in Pro Tools."
                + "\nChange modes only between recordings.";
            return;
        }

        // Snap button
        if (m_snapButtonBounds.contains(pos))
        {
            const juce::String mode = snapModeLabelForIndex(m_selectedSnapModeIndex);
            m_currentTooltip = "Snap to Grid — " + mode
                + "\nToggle snap-to-grid for clip movement and editing."
                + "\nClick to open the grid division menu."
                + "\nCurrent grid: " + mode
                + "\nSelect Free, 1/32, 1/16, 1/8, 1/4, 1/2,"
                + "\n1 Bar, 2 Bar, or 4 Bar divisions.";
            return;
        }

        // Metronome button
        if (m_metronomeBounds.contains(pos))
        {
            const bool active = m_isMetronomeEnabled ? m_isMetronomeEnabled() : false;
            m_currentTooltip = "Metronome"
                + juce::String(active ? " (ON)" : " (OFF)")
                + "\nToggle the metronome click track."
                + "\nPlays a click sound on each beat during"
                + "\nplayback and recording to help keep time."
                + "\nClick to toggle on or off.";
            return;
        }

        // Compact "+" add-track button — real child component; hover state
        // comes from the button itself (m_addTrackBtn.isOver()).
        if (m_moreBounds.contains(pos)) { m_currentTooltip = "More tools"; return; }
        if (m_addTrackBtn.isVisible() && m_addTrackBtn.isOver())
        {
            m_currentTooltip = juce::String("Quick Track Builder")
                + "\nOpen the Quick Track Builder to create named, colored"
                + "\ntracks and buses — or tap a role to create one instantly.";
            return;
        }

        // Empty area — no tooltip
        m_currentTooltip = {};
    }

    void ArrangementToolbarCore::showSnapMenu()
    {
        juce::PopupMenu menu;
        for (int i = 0; i <= 8; ++i)
            menu.addItem(i + 1, snapModeLabelForIndex(i), true, i == m_selectedSnapModeIndex);

        const auto targetArea = localAreaToGlobal(m_snapButtonBounds);
        auto options = juce::PopupMenu::Options().withTargetComponent(this)
                                                .withTargetScreenArea(targetArea);
        juce::Component::SafePointer<ArrangementToolbarCore> safeThis(this);
        ::DAW::UI::showApexMenu(menu, options, [safeThis](int result)
        {
            if (safeThis == nullptr || result <= 0)
                return;

            safeThis->setSelectedSnapModeIndex(result - 1);
            if (safeThis->onSnapModeSelected)
                safeThis->onSnapModeSelected(result - 1);
        });
    }

    juce::String ArrangementToolbarCore::snapModeLabelForIndex(int index)
    {
        switch (index)
        {
        case 1:  return "1/32";
        case 2:  return "1/16";
        case 3:  return "1/8";
        case 4:  return "1/4";
        case 5:  return "1/2";
        case 6:  return "1 Bar";
        case 7:  return "2 Bar";
        case 8:  return "4 Bar";
        default: return "Free";
        }
    }

} // namespace ArrangementEditor