#pragma once
#include <JuceHeader.h>
#include "../ProjectCore/ProjectCatalog.h"
#include "PickerTouch.h"

namespace DAW::UI
{
// Single-use modal child. MainComponent owns its lifetime and safe-area bounds.
// Opening requires a separate button so a scrolling gesture cannot load a song.
class ProjectBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    using Open = std::function<void(const juce::File&)>;

    ProjectBrowser(juce::ThreadPool& documents, std::vector<juce::File> recent, Open open)
        : workers_(documents), open_(std::move(open))
    {
        setAlwaysOnTop(true);
        setWantsKeyboardFocus(true);
        setTitle("Project File Manager");
        for (auto* b : {&close_, &sort_, &filter_, &pin_, &files_, &openButton_})
        {
            b->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff29283c));
            b->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff713b94));
            b->setColour(juce::TextButton::textColourOffId, juce::Colours::white);
            b->setColour(juce::TextButton::textColourOnId, juce::Colours::white);
            addAndMakeVisible(b);
        }
        openButton_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xffa02569));
        close_.onClick = [this] { dismiss(); };
        files_.onClick = [this] { finish({}); };
        filter_.setClickingTogglesState(true);
        filter_.onClick = [this] { rebuild(); };
        sort_.onClick = [this]
        {
            byName_ = !byName_;
            sort_.setButtonText(byName_ ? "Sort: Name" : "Sort: Date");
            rebuild();
        };
        pin_.onClick = [this] { toggleFavourite(); };
        openButton_.onClick = [this] { openSelection(); };

        search_.setTitle("Search projects");
        search_.setTextToShowWhenEmpty("Search by project or location", juce::Colour(0xffa7a9ba));
        search_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff1c1e30));
        search_.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff423e58));
        search_.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colour(0xffb46bea));
        search_.setColour(juce::TextEditor::textColourId, juce::Colours::white);
        search_.setJustification(juce::Justification::centredLeft);
        search_.onTextChange = [this] { rebuild(); };
        search_.onEscapeKey = [this] { dismiss(); };
        search_.onReturnKey = [this] { list_.grabKeyboardFocus(); };
        addAndMakeVisible(search_);

        list_.setTitle("Saved projects");
        list_.setModel(this);
        list_.setRowSelectedOnMouseDown(false);
        list_.setRowHeight(56);
        list_.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list_.getViewport()->setScrollBarsShown(true, false);
        list_.getViewport()->setScrollBarThickness(8);
        addAndMakeVisible(list_);
        updateActions();

        SafePointer<ProjectBrowser> safe(this);
        workers_.addJob([safe, recent = std::move(recent)]
        {
            const auto root = settingsFile().getSiblingFile("Projects");
            auto data = ProjectCatalog::read(root, settingsFile(), recent);
            juce::MessageManager::callAsync([safe, data = std::move(data)]() mutable
            {
                if (!safe) return;
                safe->catalog_ = std::move(data);
                safe->loading_ = false;
                if (!safe->catalog_.favouritesReadable) safe->error_ = "Can't read favorites";
                safe->rebuild();
            });
        });
    }

    ~ProjectBrowser() override { list_.setModel(nullptr); }

    void dismiss()
    {
        open_ = {};
        setVisible(false);
        if (isCurrentlyModal()) exitModalState();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey) return false;
        dismiss();
        return true;
    }

    void resized() override
    {
        touch_.cancel();
        card_ = getLocalBounds().withSizeKeepingCentre(juce::jmin(680, getWidth() - 12),
                                                       juce::jmin(640, getHeight() - 12));
        auto area = card_.reduced(10, 6);
        auto top = area.removeFromTop(44);
        close_.setBounds(top.removeFromRight(64));
        title_ = top.reduced(6, 0);
        area.removeFromTop(4);
        auto search = area.removeFromTop(44);
        if (search.getWidth() < 424 && area.getHeight() >= 212)
        {
            search_.setBounds(search);
            area.removeFromTop(4);
            search = area.removeFromTop(44);
            sort_.setBounds(search.removeFromRight(search.getWidth() / 2));
            filter_.setBounds(search.withTrimmedRight(4));
        }
        else
        {
            sort_.setBounds(search.removeFromRight(88));
            filter_.setBounds(search.removeFromRight(90).withTrimmedRight(4));
            search_.setBounds(search.withTrimmedRight(4));
        }
        auto actions = area.removeFromBottom(44);
        const auto third = actions.getWidth() / 3;
        files_.setBounds(actions.removeFromLeft(third));
        openButton_.setBounds(actions.removeFromRight(third));
        pin_.setBounds(actions.reduced(4, 0));
        list_.setBounds(area.reduced(0, 4));
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xb0000000));
        g.setColour(juce::Colour(0xff11131e));
        g.fillRoundedRectangle(card_.toFloat(), 14);
        g.setColour(juce::Colour(0xff56316b));
        g.drawRoundedRectangle(card_.toFloat(), 14, 1);
        g.setColour(juce::Colour(0xffff58ac));
        g.setFont(juce::Font(juce::FontOptions(17.f, juce::Font::bold)));
        g.drawFittedText(error_.isNotEmpty() ? error_ : "Projects  /  " + juce::String((int) rows_.size()),
                         title_, juce::Justification::centredLeft, 1);
        if (!rows_.empty()) return;
        g.setColour(juce::Colour(0xffb9bace));
        g.setFont(juce::Font(juce::FontOptions(15.f)));
        const auto* message = loading_ ? "Finding projects..."
            : search_.getText().trim().isNotEmpty() ? "No matching projects"
            : filter_.getToggleState() ? "Select a project and tap Favorite to pin it here."
            : "No saved projects here yet. Browse Files to open a project.";
        g.drawFittedText(message, list_.getBounds().reduced(6), juce::Justification::centred, 3);
    }

private:
    static juce::File settingsFile()
    {
        return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("APEX/project-favourites.json");
    }

    void finish(juce::File file)
    {
        auto run = std::move(open_);
        dismiss();
        if (run) juce::MessageManager::callAsync([run, file] { run(file); });
    }

    int getNumRows() override { return (int) rows_.size(); }
    const ProjectCatalog::Item* item(int row) const
    {
        return juce::isPositiveAndBelow(row, (int) rows_.size()) ? &catalog_.items[rows_[(size_t) row]] : nullptr;
    }
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        const auto* entry = item(row);
        if (!entry) return;
        g.setColour(juce::Colour(selected ? 0xff48305b : 0xff1c1f2c));
        g.fillRoundedRectangle(2.f, 2.f, (float) width - 4, (float) height - 4, 7);
        g.setColour(juce::Colour(0xfff3f1fa));
        g.setFont(juce::Font(juce::FontOptions(15.f, juce::Font::bold)));
        const auto prefix = catalog_.favourites.count(entry->key) ? juce::String::charToString(0x2605) + "  " : juce::String();
        g.drawText(prefix + entry->title, 12, 4, width - 24, 24, juce::Justification::centredLeft, true);
        g.setColour(juce::Colour(0xffb6b8cc));
        g.setFont(juce::Font(juce::FontOptions(12.f)));
        const auto detail = entry->modified.formatted("%Y-%m-%d %H:%M") + "   /   "
            + juce::File::descriptionOfSizeInBytes(entry->size) + "   /   " + entry->location;
        g.drawFittedText(detail, 12, 28, width - 24, 21, juce::Justification::centredLeft, 1, 0.8f);
    }

    void selectedRowsChanged(int) override { updateActions(); }
    void returnKeyPressed(int) override { openSelection(); }
    void listBoxItemClicked(int, const juce::MouseEvent& event) override
    {
        if (event.source.isTouch() && !touch_.accepts(event))
        {
            list_.deselectAllRows();
            touch_.restoreAfterSuppressedClick(event);
        }
    }
    void openSelection()
    {
        if (auto* entry = item(list_.getSelectedRow())) finish(entry->file);
    }
    void updateActions()
    {
        const auto* entry = item(list_.getSelectedRow());
        openButton_.setEnabled(entry != nullptr);
        pin_.setEnabled(entry && catalog_.favouritesReadable && !saving_);
        pin_.setButtonText(entry && catalog_.favourites.count(entry->key) ? "Unfavorite" : "Favorite");
    }
    void rebuild()
    {
        touch_.cancel();
        list_.deselectAllRows();
        rows_ = catalog_.rows(search_.getText(), byName_, filter_.getToggleState());
        list_.updateContent();
        list_.getViewport()->setViewPosition(0, 0);
        updateActions();
        repaint();
    }
    void toggleFavourite()
    {
        const auto* entry = item(list_.getSelectedRow());
        if (!entry || saving_ || !catalog_.favouritesReadable) return;
        auto keys = catalog_.favourites;
        if (!keys.erase(entry->key)) keys.insert(entry->key);
        saving_ = true;
        updateActions();
        SafePointer<ProjectBrowser> safe(this);
        workers_.addJob([safe, keys = std::move(keys)]
        {
            const bool saved = ProjectCatalog::writeFavourites(settingsFile(), keys);
            juce::MessageManager::callAsync([safe, keys, saved]
            {
                if (!safe) return;
                safe->saving_ = false;
                safe->error_ = saved ? "" : "Could not save favorites";
                if (saved) safe->catalog_.favourites = keys;
                if (safe->filter_.getToggleState()) safe->rebuild();
                else { safe->updateActions(); safe->repaint(); }
            });
        });
    }

    juce::ThreadPool& workers_;
    Open open_;
    ProjectCatalog catalog_;
    std::vector<size_t> rows_;
    juce::Rectangle<int> card_, title_;
    juce::String error_;
    bool byName_ = false, loading_ = true, saving_ = false;
    juce::TextEditor search_;
    juce::TextButton close_{"Close"}, sort_{"Sort: Date"}, filter_{"Favorites"},
                     pin_{"Favorite"}, openButton_{"Open"};
   #if JUCE_IOS
    juce::TextButton files_{"Files / iCloud"};
   #else
    juce::TextButton files_{"Browse Files"};
   #endif
    juce::ListBox list_;
    PickerTouch touch_ { *list_.getViewport() };
};
}
