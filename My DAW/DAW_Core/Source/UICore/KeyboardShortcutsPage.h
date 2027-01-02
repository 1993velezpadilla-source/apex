#pragma once
#include "ApexSelectionSheet.h"
#include "../ThemeCore/Theme.h"
#include "../ShortcutCore/ShortcutEngineCore.h"

namespace DAW {

// A dedicated Settings tab. Keep the profile and search visible when the
// reference scrolls, particularly on a phone in landscape.
class KeyboardShortcutsPage final : public juce::Component,
                                    private juce::ListBoxModel,
                                    private ShortcutProfileManager::Listener,
                                    private juce::Timer
{
public:
    KeyboardShortcutsPage()
    {
        auto& t = Theme::getInstance();
        auto& registry = ShortcutProfileManager::getInstance();
        setWantsKeyboardFocus(true);
        getProperties().set("apexKeyboardReference", true);
        profile_.setName("Keyboard profile");
        profile_.setComponentID("keyboard.profile");
        profile_.addItemList(registry.getProfileNames(), 1);
        profile_.setSelectedItemIndex(registry.getActiveIndex(), juce::dontSendNotification);
        profile_.setColour(juce::ComboBox::backgroundColourId, t.colors.smoke);
        profile_.setColour(juce::ComboBox::outlineColourId, t.colors.champagne.withAlpha(0.65f));
        profile_.setColour(juce::ComboBox::textColourId, t.colors.pearl);
        profile_.onChange = [this]
        {
            ShortcutEngineCore::getInstance().switchProfile(profile_.getSelectedItemIndex());
        };
        addAndMakeVisible(profile_);
        search_.setName("Find a command or key");
        search_.setComponentID("keyboard.search");
        search_.setTextToShowWhenEmpty("Search actions or keys", t.colors.textSecondary);
        search_.setColour(juce::TextEditor::backgroundColourId, t.colors.smoke);
        search_.setColour(juce::TextEditor::textColourId, t.colors.text);
        search_.setColour(juce::TextEditor::outlineColourId, t.colors.pewter);
        search_.setColour(juce::TextEditor::focusedOutlineColourId, t.colors.champagne);
        search_.setIndents(10, 0);
        search_.setJustification(juce::Justification::centredLeft);
        search_.onTextChange = [this] { refresh(); };
        search_.onEscapeKey = [this] { escape(); };
        addAndMakeVisible(search_);
        for (auto* button : {&back_, &copy_, &done_})
        {
            button->setColour(juce::TextButton::buttonColourId, t.colors.smoke);
            button->setColour(juce::TextButton::textColourOffId, t.colors.pearl);
            addAndMakeVisible(button);
        }
        done_.setColour(juce::TextButton::buttonColourId, t.colors.champagne);
        done_.setColour(juce::TextButton::textColourOffId, t.colors.obsidian);
        done_.onClick = [this] { if (onDone) onDone(); };
        back_.onClick = [this] { if (onBack) onBack(); };
        copy_.onClick = [this]
        {
            juce::SystemClipboard::copyTextToClipboard(referenceText());
            copy_.setButtonText("Copied");
            startTimer(1400);
        };
        list_.setModel(this);
        list_.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list_.getViewport()->setScrollBarThickness(7);
        list_.getViewport()->setScrollBarsShown(true, false);
        list_.getViewport()->setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
        list_.setName("Active keyboard shortcuts");
        list_.setComponentID("keyboard.commands");
        addAndMakeVisible(list_);
        registry.addListener(this);
        refresh();
    }

    ~KeyboardShortcutsPage() override
    {
        ShortcutProfileManager::getInstance().removeListener(this);
        list_.setModel(nullptr);
    }

    std::function<void()> onBack, onDone;

    void open()
    {
        search_.setText({}, false);
        profile_.setSelectedItemIndex(ShortcutProfileManager::getInstance().getActiveIndex(),
                                      juce::dontSendNotification);
        refresh();
        setVisible(true);
        toFront(false);
        if (isShowing()) grabKeyboardFocus();
    }

    static juce::String nativeKey(juce::String key)
    {
       #if JUCE_IOS || JUCE_MAC
        return key.replace("Ctrl+", "Cmd+").replace("Alt+", "Option+").replace("Enter", "Return");
       #else
        return key;
       #endif
    }

    static juce::String referenceText(const ShortcutProfile& active = ShortcutEngineCore::getInstance().activeProfile())
    {
        auto text = "APEX  /  " + active.displayName + "  /  Keyboard Shortcuts\n";
        for (const auto& section : ShortcutSearchEngine::filter(active, {}))
        {
            text += "\n" + section.category + "\n";
            for (const auto& row : section.entries)
                text += nativeKey(row.shortcut) + "    " + row.command + "\n";
        }
        return text;
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced(getWidth() < 450 ? 10 : 18, 8);
        if (r.getWidth() > 900) r = r.withSizeKeepingCentre(900, r.getHeight());
        const int h = getHeight() < 380 ? 38 : 44;
        auto top = r.removeFromTop(h);
        done_.setBounds(top.removeFromRight(60));
        back_.setBounds(top.removeFromLeft(top.getWidth() < 290 ? 42 : 78));
        back_.setButtonText(back_.getWidth() < 60 ? "<" : "< Settings");
        title_ = top.reduced(3, 0);
        r.removeFromTop(8);
        auto choose = r.removeFromTop(h);
        copy_.setBounds(choose.removeFromRight(80));
        choose.removeFromRight(8);
        if (choose.getWidth() >= 380)
        {
            profile_.setBounds(choose.removeFromLeft(juce::jmin(280, choose.getWidth() / 2)));
            choose.removeFromLeft(8);
            search_.setBounds(choose);
        }
        else
        {
            profile_.setBounds(choose);
            r.removeFromTop(6);
            search_.setBounds(r.removeFromTop(h));
        }
        countArea_ = r.removeFromTop(28);
        list_.setRowHeight(r.getWidth() < 370 ? 46 : 36);
        list_.setBounds(r);
    }

    void paint(juce::Graphics& g) override
    {
        const auto& t = Theme::getInstance();
        g.setColour(t.colors.obsidian);
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 14.0f);
        g.setColour(t.colors.pewter);
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.6f), 14.0f, 1.0f);
        g.setFont(t.fonts.bold.withHeight(title_.getWidth() < 210 ? 15.0f : 18.0f));
        g.setColour(t.colors.pearl);
        g.drawFittedText("Keyboard Shortcuts", title_, juce::Justification::centred, 1, 0.78f);
        g.setFont(t.fonts.small.withHeight(12.0f));
        g.setColour(t.colors.champagne);
        const auto total = ShortcutEngineCore::getInstance().activeProfile().entries.size();
        const auto caption = rows_.empty() ? juce::String("No matching shortcuts")
            : juce::String(matches_) + " of " + juce::String((int)total) + " shortcuts";
        g.drawText(caption, countArea_, juce::Justification::centredLeft);
        g.setColour(t.colors.textSecondary);
        g.drawText("Active profile", countArea_, juce::Justification::centredRight);
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey) { escape(); return true; }
        if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'F' || key.getKeyCode() == 'f'))
        {
            search_.grabKeyboardFocus();
            search_.selectAll();
            return true;
        }
        return false;
    }

private:
    void escape()
    {
        if (search_.getText().isNotEmpty()) search_.clear();
        else if (onDone) onDone();
    }

    void timerCallback() override { stopTimer(); copy_.setButtonText("Copy all"); }

    void shortcutProfileChanged(const ShortcutProfile&) override
    {
        profile_.setSelectedItemIndex(ShortcutProfileManager::getInstance().getActiveIndex(),
                                      juce::dontSendNotification);
        timerCallback();
        refresh();
    }

    void refresh()
    {
        const auto query = search_.getText().trim().replace("Cmd+", "Ctrl+", true)
            .replace("Option+", "Alt+", true).replace("Return", "Enter", true);
        rows_.clear();
        matches_ = 0;
        for (const auto& group : ShortcutEngineCore::getInstance().searchActiveProfile(query))
        {
            rows_.push_back({group.category, {}, {}, {}});
            for (const auto& entry : group.entries)
            {
                rows_.push_back(entry);
                ++matches_;
            }
        }
        list_.updateContent();
        list_.getViewport()->setViewPosition(0, 0);
        list_.repaint();
        repaint();
    }

    int getNumRows() override { return (int)rows_.size(); }
    juce::String getNameForRow(int row) override
    {
        if (!juce::isPositiveAndBelow(row, rows_.size())) return {};
        const auto& entry = rows_[(size_t)row];
        return entry.command.isEmpty() ? entry.category : entry.command + ", " + nativeKey(entry.shortcut);
    }

    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (!juce::isPositiveAndBelow(row, rows_.size())) return;
        const auto& entry = rows_[(size_t)row];
        const auto& t = Theme::getInstance();
        auto bounds = juce::Rectangle<int>(0, 0, width - 4, height).reduced(0, 1);
        if (entry.command.isEmpty())
        {
            g.setColour(t.colors.champagne);
            g.setFont(t.fonts.bold.withHeight(13.0f));
            g.drawText(entry.category.toUpperCase(), bounds.reduced(6, 0), juce::Justification::centredLeft);
            return;
        }
        g.setColour(selected ? t.colors.pewter.withAlpha(0.55f) : t.colors.graphite);
        g.fillRoundedRectangle(bounds.toFloat(), 6.0f);
        bounds.reduce(8, 3);
        const auto key = nativeKey(entry.shortcut);
        const auto font = t.fonts.bold.withHeight(13.0f);
        int keyWidth = juce::GlyphArrangement::getStringWidthInt(font, key) + 20;
        keyWidth = juce::jlimit(50, juce::jmax(50, bounds.getWidth() / 2), keyWidth);
        auto badge = bounds.removeFromRight(keyWidth).withSizeKeepingCentre(keyWidth, 24);
        g.setColour(t.colors.smoke);
        g.fillRoundedRectangle(badge.toFloat(), 4.0f);
        g.setColour(t.colors.champagne);
        g.setFont(font);
        g.drawFittedText(key, badge.reduced(3, 0), juce::Justification::centred, 1, 0.8f);
        g.setColour(t.colors.text);
        g.setFont(t.fonts.regular.withHeight(14.0f));
        g.drawFittedText(entry.command, bounds.withTrimmedRight(6), juce::Justification::centredLeft, 2);
    }

    UI::ApexChoiceBox profile_;
    juce::TextEditor search_;
    juce::TextButton back_{"< Settings"}, done_{"Done"}, copy_{"Copy all"};
    juce::ListBox list_;
    std::vector<ShortcutEntry> rows_;
    juce::Rectangle<int> title_, countArea_;
    int matches_ = 0;
};
}
