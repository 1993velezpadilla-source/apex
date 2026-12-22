#pragma once
#include "../UICore/ApexSelectionSheet.h"
#include <JuceHeader.h>
#include "../PluginScanCore/PluginScanAuditLogCore.h"
#include "../ThemeCore/Theme.h"
#include "../UICore/MobilePanelGeometry.h"
#include "PluginScannerCore.h"
#include "PluginHostingProductPolicyCore.h"

namespace DAW {

/**
 * PluginBrowserPanel
 *
 * Nucleus: searchable, categorized FX explorer.
 * Groups plugins by:  Vendor → Name [Format]
 * Has a search bar at the top.
 * Double-click or drag a plugin to add to selected track.
 */
class PluginBrowserPanel : public juce::Component
#if JUCE_IOS && JUCE_PLUGINHOST_AU
    , private juce::ChangeListener, private juce::Timer
#endif
{
public:
    static constexpr int kPreferredWidth = 240;
    static constexpr int kRowH = 22;

    /** Fired when user double-clicks a plugin to add it. */
    std::function<void(const juce::PluginDescription&)> onPluginSelected;

    std::function<void()> onOpenVocalTune;

    /** Fired only by the explicit context-menu sandbox action. */
    std::function<void(const juce::PluginDescription&)> onPluginSelectedSandboxed;

    /** Fired when user starts dragging a plugin (for drop onto a track). */
    std::function<void(const juce::PluginDescription&)> onPluginDragStarted;

    explicit PluginBrowserPanel(PluginScannerCore& scanner)
        : scanner_(scanner)
    {
        searchBox_.setTextToShowWhenEmpty("Search plugins...", juce::Colours::grey);
        searchBox_.onTextChange = [this] { rebuildList(false); };
        addAndMakeVisible(searchBox_);

        viewport_.setScrollBarsShown(true, false);
        viewport_.setViewedComponent(&listContent_, false);
        addAndMakeVisible(viewport_);

        rebuildList();
       #if JUCE_IOS && JUCE_PLUGINHOST_AU
        scanner_.getKnownPlugins().addChangeListener(this);
       #endif
    }

   #if JUCE_IOS && JUCE_PLUGINHOST_AU
    ~PluginBrowserPanel() override
    {
        stopTimer();
        scanner_.getKnownPlugins().removeChangeListener(this);
    }
   #endif

    /** Only phone presentation enlarges FX search and plugin row hit targets. */
    void setPhonePresentation(bool phone)
    {
        if (phonePresentation_ == phone)
            return;
        phonePresentation_ = phone;
        resized();
        repaint();
    }

    /** Refresh from scanner's known plugin list. */
    void refresh() { rebuildList(); }

    int getVisiblePluginItemCount() const
    {
        int count = 0;
        for (const auto& row : rows_)
            if (!row.isHeader)
                ++count;
        return count;
    }

    void paint(juce::Graphics& g) override
    {
        auto& t = Theme::getInstance();
        g.fillAll(t.colors.backgroundDark.darker(0.05f));

        // The decorative summary header is omitted on phones to leave a
        // complete touch row visible in short landscape browser windows.
        if (phonePresentation_)
            return;
        auto header = getLocalBounds().removeFromTop(28).toFloat();
        g.setColour(t.colors.surface.darker(0.1f));
        g.fillRect(header);
        g.setFont(juce::Font(10.f, juce::Font::bold));
        g.setColour(t.colors.accent);
        g.drawText("PLUGIN BROWSER", header.reduced(8.f, 0.f), juce::Justification::centredLeft);
        g.setColour(t.colors.textSecondary.withAlpha(0.5f));
        g.drawText(juce::String(scanner_.getKnownPlugins().getNumTypes()) + " plugins",
                   header.reduced(8.f, 0.f), juce::Justification::centredRight);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        b.removeFromTop(mobile::pluginBrowserHeaderHeight(phonePresentation_));
        searchBox_.setBounds(
            b.removeFromTop(mobile::pluginBrowserSearchSlotHeight(phonePresentation_)).reduced(4, 2));
        viewport_.setBounds(b);
        layoutList();
    }

private:
    PluginScannerCore& scanner_;
    bool phonePresentation_ = false;
    juce::TextEditor searchBox_;
    juce::Viewport   viewport_;
    juce::Component  listContent_;

    struct RowData
    {
        bool isHeader = false;
        juce::String text;
        juce::PluginDescription desc;
        bool clipEditor = false;
    };
    std::vector<RowData> rows_;
    juce::OwnedArray<juce::Component> rowWidgets_;
    int selectedRowIndex_ = -1;

   #if JUCE_IOS && JUCE_PLUGINHOST_AU
    void changeListenerCallback(juce::ChangeBroadcaster*) override
    {
        // The scanner already updated the list. Never delete a row under a
        // live touch or re-enumerate the registry from a list notification.
        startTimer(100);
    }

    void timerCallback() override
    {
        if (juce::Desktop::getInstance().getNumDraggingMouseSources() != 0) return;
        stopTimer();
        rebuildList(false);
        repaint();
    }
   #endif

    void rebuildList(bool refreshCatalog = true)
    {
        // Search the current snapshot without enumerating extensions per key.
        if (refreshCatalog)
            scanner_.ensureBrowserVisibleDataReady("PluginBrowserPanel::rebuildList");
        selectedRowIndex_ = -1;

        auto knownCount = scanner_.getKnownPlugins().getNumTypes();
        auto filter = searchBox_.getText().trim().toLowerCase();
        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "PluginBrowserPanel::rebuildList start"
                " knownPluginCount=" + juce::String(knownCount)
                + " filter=\"" + filter + "\"");

        rows_.clear();
        rowWidgets_.clear();
        listContent_.removeAllChildren();

        auto& known = scanner_.getKnownPlugins();
        const auto& list = known.getTypes();

        const juce::String editorName = "APEX Vocal Tune (Clips)";
        if (filter.isEmpty() || editorName.containsIgnoreCase(filter))
        {
            rows_.push_back({true, "Clip editors", {}});
            rows_.push_back({false, editorName, {}, true});
        }

        // Group by manufacturer
        juce::StringArray manufacturers;
        for (auto& d : list)
            manufacturers.addIfNotAlreadyThere(d.manufacturerName);
        manufacturers.sort(true);

        for (auto& mfr : manufacturers)
        {
            bool anyMatch = false;
            std::vector<RowData> mfrRows;

            for (auto& d : list)
            {
                if (d.manufacturerName != mfr) continue;
                auto label = d.name + "  [" + d.pluginFormatName + "]";
                if (d.pluginFormatName == "APEX Native" && d.fileOrIdentifier == "APEX::VocalTune")
                    label = "APEX Vocal Tune (Transfer)  [APEX Native]";
               #if JUCE_IOS && JUCE_PLUGINHOST_AU
                if (d.pluginFormatName == "AudioUnit")
                    label = "[AUv3]  " + d.name;
               #endif
                if (filter.isNotEmpty() && !label.containsIgnoreCase(filter) &&
                    !d.manufacturerName.containsIgnoreCase(filter))
                    continue;

                mfrRows.push_back({ false, label, d });
                anyMatch = true;
            }

            if (anyMatch)
            {
                rows_.push_back({ true, mfr, {} });
                for (auto& r : mfrRows)
                    rows_.push_back(std::move(r));
            }
        }

        // Create widgets
        for (int i = 0; i < (int)rows_.size(); ++i)
        {
            auto* w = new PluginRow(*this, i);
            rowWidgets_.add(w);
            listContent_.addAndMakeVisible(w);
        }

        layoutList();

        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "PluginBrowserPanel::rebuildList end"
                " knownPluginCount=" + juce::String(knownCount)
                + " browserItemCount=" + juce::String(getVisiblePluginItemCount())
                + " rowCount=" + juce::String((int) rows_.size()));
    }

    void activateRow(int rowIndex)
    {
        if (rowIndex < 0 || rowIndex >= (int) rows_.size())
            return;

        auto& row = rows_[(size_t) rowIndex];
        if (row.isHeader)
            return;

        selectedRowIndex_ = rowIndex;
        listContent_.repaint();

        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "PluginBrowserPanel::activateRow"
                " rowIndex=" + juce::String(rowIndex)
                + " plugin=\"" + row.desc.name + "\""
                + " manufacturer=\"" + row.desc.manufacturerName + "\""
                + " format=\"" + row.desc.pluginFormatName + "\"");

        if (row.clipEditor) { if (onOpenVocalTune) onOpenVocalTune(); return; }
        if (onPluginSelected)
            onPluginSelected(row.desc);
    }

    void showRowContextMenu(int rowIndex)
    {
        if (rowIndex < 0 || rowIndex >= static_cast<int>(rows_.size()))
            return;

        const auto& row = rows_[static_cast<std::size_t>(rowIndex)];
        if (row.isHeader)
            return;

        selectedRowIndex_ = rowIndex;
        listContent_.repaint();
        if (row.clipEditor) { activateRow(rowIndex); return; }
        const auto description = row.desc;

        juce::PopupMenu menu;
        menu.addItem(1, "Load");
        if (PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
            menu.addItem(2, "Load Sandboxed");

        juce::Component::SafePointer<PluginBrowserPanel> safeThis(this);
        ::DAW::UI::showApexMenu(menu,
            juce::PopupMenu::Options().withTargetComponent(this),
            [safeThis, description](int result)
            {
                if (!safeThis)
                    return;
                if (result == 1 && safeThis->onPluginSelected)
                    safeThis->onPluginSelected(description);
                else if (result == 2
                         && PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled
                         && safeThis->onPluginSelectedSandboxed)
                    safeThis->onPluginSelectedSandboxed(description);
            });
    }

    void layoutList()
    {
        int y = 0;
        const int rowHeight = mobile::pluginBrowserRowHeight(phonePresentation_);
        const int w = mobile::pluginBrowserListWidth(
            viewport_.getWidth(), viewport_.getHeight(),
            static_cast<int>(rowWidgets_.size()), rowHeight,
            viewport_.getScrollBarThickness());
        for (auto* widget : rowWidgets_)
        {
            widget->setBounds(0, y, w, rowHeight);
            y += rowHeight;
        }
        listContent_.setSize(juce::jmax(1, w), juce::jmax(y, viewport_.getHeight()));
    }

    class PluginRow : public juce::Component
    {
    public:
        PluginRow(PluginBrowserPanel& owner, int index)
            : owner_(owner), index_(index) {}

        void paint(juce::Graphics& g) override
        {
            auto& t = Theme::getInstance();
            auto& rd = owner_.rows_[index_];
            auto b = getLocalBounds().toFloat();

            if (rd.isHeader)
            {
                g.setColour(t.colors.surface.darker(0.05f));
                g.fillRect(b);
                g.setFont(juce::Font(9.5f, juce::Font::bold));
                g.setColour(t.colors.accent.withAlpha(0.8f));
                g.drawText(rd.text, b.reduced(8.f, 0.f), juce::Justification::centredLeft);
            }
            else
            {
                if (index_ == owner_.selectedRowIndex_)
                {
                    g.setColour(t.colors.accent.withAlpha(0.18f));
                    g.fillRect(b);
                }
                if (hovered_)
                {
                    g.setColour(t.colors.accent.withAlpha(0.1f));
                    g.fillRect(b);
                }
                g.setFont(juce::Font(10.f));
                g.setColour(t.colors.text);
                g.drawText(rd.text, b.reduced(16.f, 0.f), juce::Justification::centredLeft, true);
            }
        }

        void mouseEnter(const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

        void mouseDown(const juce::MouseEvent& e) override
        {
            suppressNextActivation_ = false;
            phoneTapEligible_ = true;
            if (e.mods.isPopupMenu())
            {
                suppressNextActivation_ = true;
                owner_.showRowContextMenu(index_);
            }
        }

        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (owner_.phonePresentation_)
                phoneTapEligible_ = mobile::phoneTapGestureRemainsEligible(
                    phoneTapEligible_,
                    e.getDistanceFromDragStartX(), e.getDistanceFromDragStartY());
        }

        void mouseUp(const juce::MouseEvent& e) override
        {
            if (suppressNextActivation_ || e.mods.isPopupMenu())
            {
                suppressNextActivation_ = false;
                return;
            }
            // On phones, JUCE can deliver mouseUp to the original row after
            // a finger swipe or an off-row release. Never load an FX as a
            // side effect of scrolling; desktop selection is unchanged.
            if (!mobile::pluginBrowserRowTapActivates(
                    owner_.phonePresentation_,
                    e.getDistanceFromDragStartX(), e.getDistanceFromDragStartY(),
                    getLocalBounds().contains(e.getPosition()) && phoneTapEligible_))
                return;
            owner_.activateRow(index_);
        }

    private:
        PluginBrowserPanel& owner_;
        int  index_;
        bool hovered_ = false;
        bool suppressNextActivation_ = false;
        bool phoneTapEligible_ = true;
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginBrowserPanel)
};

} // namespace DAW
