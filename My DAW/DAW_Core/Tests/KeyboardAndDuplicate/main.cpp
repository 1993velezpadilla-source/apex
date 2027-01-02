#include "../../Source/CommandCore/DuplicateTrackCommand.h"
#include "../../Source/CommandCore/CommandManager.h"
#include "../../Source/ParametricEQCore/ParametricEQNativePluginFormat.h"
#include "../../Source/KeyBindingCore/KeyBindingManager.h"
#include "../../Source/ShortcutCore/ShortcutEngineCore.h"
#include "../../Source/UICore/KeyboardShortcutsPage.h"
#include "../../Source/UICore/DuplicateTrackChoice.h"
#include <iostream>
#include <stdexcept>

namespace {
using namespace DAW;
using A = ActionID;
using K = juce::KeyPress;
using Format = APEX::ParametricEQ::NativePluginFormat;
int checks = 0;
void require(bool ok, const juce::String& message)
{
    if (!ok) throw std::runtime_error(message.toStdString());
    ++checks;
}

void testProfiles()
{
    auto& keys = KeyBindingManager::getInstance();
    auto& catalog = ShortcutProfileManager::getInstance();
    const auto saved = catalog.getActiveIndex();
    require(keys.getProfileNames().size() == 9, "profile count");
    const int cmd = juce::ModifierKeys::commandModifier;
    for (const auto& name : keys.getProfileNames())
    {
        require(keys.loadProfile(name), name);
        require(keys.detectConflicts().empty(), "overlapping entries in " + name);
        const auto& help = catalog.getActiveProfile();
        const auto& active = keys.getActiveProfile();
        require(help.profileId == active.id && help.entries.size() == active.bindings.size(), "reference mismatch");
        for (size_t i = 0; i < active.bindings.size(); ++i)
        {
            const auto& b = active.bindings[i];
            const auto& row = help.entries[i];
            require(row.command.isNotEmpty() && row.shortcut.isNotEmpty() && row.shortcut == b.description(),
                    "empty or incorrect help for " + name);
            int hits = 0;
            auto registration = ActionManager::getInstance().scoped(b.action, [&hits] { ++hits; });
            require(keys.handleKeyPress(b.key, b.context) && hits == 1, "dispatch " + name + " " + row.shortcut);
        }
        require(keys.resolve(K('s', cmd, 0)) == A::ProjectSave, "lowercase save");
        require(keys.resolve(K('z', cmd | juce::ModifierKeys::shiftModifier, 0)) == A::EditRedo, "redo");
        require(keys.resolve(K('Z', cmd | juce::ModifierKeys::shiftModifier | juce::ModifierKeys::altModifier, 0))
                    == A::None, "extra modifiers leaked into undo");
        require(keys.resolve(K(K::rightKey), "mixer") == A::TrackNext, "mixer focus");
        std::cout << name << " " << help.entries.size() << " keys\n";
    }
    keys.loadProfile("APEX");
    require(keys.resolve(K('D', cmd | juce::ModifierKeys::shiftModifier, 0)) == A::TrackDuplicate
        && keys.resolve(K('D', cmd, 0)) == A::ClipDuplicate, "separate track/clip actions");
    require(keys.resolve(K('s', cmd | juce::ModifierKeys::leftButtonModifier, 0)) == A::ProjectSave,
            "mouse buttons blocked the keyboard");
    keys.loadProfile("FL Studio");
    require(keys.resolve(K(K::F9Key)) == A::ViewToggleMixer && keys.resolve(K('r')) == A::TransportRecord,
            "FL mixer/record");
    require(keys.resolve(K('B', cmd, 0)) == A::ClipDuplicate && keys.resolve(K('D', cmd, 0)) == A::ClipDeselect,
            "FL duplicate/deselect");
    require(keys.resolve(K('R', cmd, 0)) == A::RenderExportMix, "FL export cannot start a take");
    keys.loadProfile("Ableton Live");
    require(keys.resolve(K(K::F9Key)) == A::TransportRecord &&
        keys.resolve(K('M', cmd | juce::ModifierKeys::altModifier, 0)) == A::ViewToggleMixer, "Live F9");
    require(keys.resolve(K('R')) == A::None, "previous layout leaked");
    require(!keys.loadProfile("missing") && keys.getActiveProfile().id == "ableton_live", "bad name");
    require(ShortcutPersistenceManager::getInstance().get(ShortcutPersistenceManager::kActiveProfileId)
            == "ableton_live", "persist active ID");
    catalog.setActiveByIndex(saved);
}

// Reproduce the ApplicationCore track listener's create/retain-chain contract.
struct Session final : TrackManager::Listener
{
    TrackManager tracks;
    juce::AudioPluginFormatManager formats;
    std::map<TrackID, std::shared_ptr<PluginChainCore>> chains;
    Session()
    {
        formats.addFormat(std::make_unique<Format>());
        tracks.addListener(this);
    }
    ~Session() override { tracks.removeListener(this); }
    void trackAdded(Track* track) override
    {
        auto& chain = chains[track->getID()];
        if (!chain)
        {
            chain = std::make_shared<PluginChainCore>();
            chain->prepare(48000, 128);
        }
        track->setPluginChain(chain.get());
    }
    bool duplicate(Track& source, bool withPlugins)
    {
        juce::String error;
        auto staged = withPlugins ? prepareDuplicatePlugins(*source.getPluginChain(), formats, error) : nullptr;
        if (withPlugins) require(staged != nullptr, "staging failed " + error);
        return CommandManager::getInstance().executeChecked(std::make_unique<DuplicateTrackCommand>(
            tracks, formats, [this](const TrackID& id) { return chains.at(id); }, source, std::move(staged)));
    }
};

void renderIfRequested(juce::Component& component, const juce::String& name)
{
    const auto output = juce::SystemStats::getEnvironmentVariable("APEX_KEYBOARD_FRAMES", {});
    if (output.isEmpty()) return;
    auto folder = juce::File(output);
    require(folder.createDirectory().wasOk(), "frame directory");
    auto image = component.createComponentSnapshot(component.getLocalBounds());
    juce::FileOutputStream stream(folder.getChildFile(name + ".png"));
    stream.setPosition(0);
    stream.truncate();
    require(stream.openedOk() && juce::PNGImageFormat().writeImageToStream(image, stream), "write image");
}

void testKeyboardPage()
{
    auto& registry = ShortcutProfileManager::getInstance();
    const int original = registry.getActiveIndex();
    KeyboardShortcutsPage page;
    page.setSize(350, 680);
    page.open();
    auto* selector = dynamic_cast<juce::ComboBox*>(page.findChildWithID("keyboard.profile"));
    auto* search = dynamic_cast<juce::TextEditor*>(page.findChildWithID("keyboard.search"));
    require(selector && search && selector->getNumItems() == 9, "profile picker or search missing");
    for (int i = 0; i < selector->getNumItems(); ++i)
    {
        selector->setSelectedItemIndex(i, juce::sendNotificationSync);
        const auto text = page.referenceText();
        require(registry.getActiveIndex() == i && text.contains(selector->getItemText(i)), "picker/clipboard");
        for (const auto& row : registry.getActiveProfile().entries)
            require(text.contains(page.nativeKey(row.shortcut) + "    " + row.command), "incomplete copy");
    }
    selector->setSelectedItemIndex(0, juce::sendNotificationSync);
    for (auto size : {juce::Point<int>(320, 540), {350,680}, {740,340}, {1060,680}})
    {
        page.setSize(size.x, size.y);
        require(!selector->getBounds().intersects(search->getBounds()) &&
                page.getLocalBounds().contains(search->getBounds()), "responsive profile layout");
        renderIfRequested(page, "keyboard-" + juce::String(size.x));
    }
    selector->setSelectedItemIndex(1, juce::sendNotificationSync);
    search->setText("F9", false);
    search->onTextChange();
    auto* list = dynamic_cast<juce::ListBox*>(page.findChildWithID("keyboard.commands"));
    require(list && list->getListBoxModel()->getNumRows() == 2 && list->getListBoxModel()->getNameForRow(1).containsIgnoreCase("mixer"),
            "search key FL");
    selector->setSelectedItemIndex(2, juce::sendNotificationSync);
    require(list->getListBoxModel()->getNumRows() == 2 && list->getListBoxModel()->getNameForRow(1).containsIgnoreCase("record"),
            "stale search after switching to Live");
    renderIfRequested(page, "live-f9");
    registry.setActiveByIndex(original);
}

void testDuplicate()
{
    Session session;
    auto& tm = session.tracks;
    auto& history = CommandManager::getInstance();
    auto* source = tm.createTrack("Vocal");
    auto& fx = *source->getPluginChain();
    juce::Component anchor;
    anchor.setSize(350, 680);
    anchor.setVisible(true);
    int choice = -1;
    const auto ask = [&] { UI::chooseDuplicateTrackPlugins(anchor, *source, [&](bool with) { choice = with ? 1 : 0; }); };
    UI::chooseDuplicateTrackPlugins(anchor, *tm.createMasterTrack(), [&](bool) { choice = 1; });
    require(choice == -1 && !juce::Component::getCurrentlyModalComponent(), "master track offered duplication");
    ask();
    require(choice == 0 && !juce::Component::getCurrentlyModalComponent(), "empty track opened a popup");
    require(session.duplicate(*source, false) && tm.getNumTracks() == 2, "direct duplicate");
    require(history.undo() && tm.getNumTracks() == 1, "empty undo");
    require(history.redo() && tm.getNumTracks() == 2 && tm.getTrack(1)->getName() == "Vocal (copy)"
        && tm.getTrack(1)->getPluginChain()->getNumActiveSlots() == 0, "empty redo");
    require(history.undo(), "remove empty copy");
    juce::String error;
    for (int i = 0; i < 2; ++i)
    {
        const int index = fx.appendPlugin(Format::createDescription(), PluginInsertOptions{}, session.formats, error);
        require(index == i, "insert native EQ " + error);
        fx.setSlotBypassed(i, true);
        require(duplicateNeedsPluginChoice(*source), "bypassed insert omitted");
    }
   #if !JUCE_WINDOWS
    // Offscreen JUCE peers can exercise the actual modal sheet on Linux.
    for (int selected : {-1, 0, 1})
    {
        choice = -1;
        ask();
        auto* sheet = dynamic_cast<UI::ApexSelectionSheet*>(juce::Component::getCurrentlyModalComponent());
        require(sheet && choice == -1, "missing modal or early command");
        require(!KeyBindingManager::focusAcceptsShortcuts(), "modal allowed global shortcuts");
        if (selected < 0)
        {
            renderIfRequested(*sheet, "duplicate");
            sheet->keyPressed(K(K::escapeKey));
        }
        else
        {
            juce::ListBox* choices = nullptr;
            for (auto* child : sheet->getChildren())
                if (auto* list = dynamic_cast<juce::ListBox*>(child)) choices = list;
            require(choices && choices->getListBoxModel()->getNumRows() == 2, "expected two alternatives");
            choices->getListBoxModel()->returnKeyPressed(selected);
        }
        juce::MessageManager::getInstance()->runDispatchLoopUntil(25);
        require(choice == (selected < 0 ? -1 : 1 - selected) && tm.getNumTracks() == 1, "wrong duplicate option");
    }
   #endif
    fx.setSlotBypassed(1, false);
    fx.setSlotMix(0, 0.31f);
    fx.setSlotMixBypass(1, true);
    fx.setChainOutputMix(0.76f);
    const auto gain = [](PluginChainCore& chain, int index)
    {
        auto* processor = dynamic_cast<APEX::ParametricEQ::Processor*>(chain.getSlot(index)->getProcessor());
        return processor->getParametricEQParameter(APEX::ParametricEQ::kOutputGainParameter);
    };
    gain(fx, 0)->setValueNotifyingHost(0.28f);
    gain(fx, 1)->setValueNotifyingHost(0.74f);
    const float first = gain(fx, 0)->getValue(), second = gain(fx, 1)->getValue();
    require(std::abs(first-second) > 0.1f, "fixture values identical");
    require(session.duplicate(*source, false), "without plugins");
    require(tm.getTrack(1)->getPluginChain()->getNumSlots() == 0 && fx.getNumSlots() == 2, "clean rack");
    require(history.undo(), "no-FX undo");
    require(session.duplicate(*source, true) && tm.getNumTracks() == 2, "with plugins");
    const auto copyId = tm.getTrack(1)->getID();
    auto& copy = *tm.getTrack(1)->getPluginChain();
    const auto verify = [&]
    {
        require(copy.getNumSlots() == 2 && &copy != &fx, "independent rack");
        for (int i = 0; i < 2; ++i)
            require(copy.getSlot(i)->getPluginInstanceId() != fx.getSlot(i)->getPluginInstanceId()
                && copy.getSlot(i)->getProcessor() != fx.getSlot(i)->getProcessor(), "shared instance");
        require(copy.getSlot(0)->isBypassed() && !copy.getSlot(1)->isBypassed() &&
                copy.getSlotMixBypass(1), "bypasses lost");
        require(std::abs(copy.getSlotMix(0) - .31f) < .001f &&
                std::abs(copy.getChainOutputMix() - .76f) < .001f, "mix changed");
        require(std::abs(gain(copy, 0)->getValue() - first) < .001f &&
                std::abs(gain(copy, 1)->getValue() - second) < .001f, "state or ordering changed");
    };
    verify();
    const auto firstId = copy.getSlot(0)->getPluginInstanceId();
    gain(copy, 0)->setValueNotifyingHost(.9f);
    require(gain(fx, 0)->getValue() == first, "editing duplicate changed source");
    tm.trackDeletionGate = [](const TrackID&) { return false; };
    require(!history.undo() && copy.getNumSlots() == 2, "failed undo destroyed FX");
    tm.trackDeletionGate = {};
    require(history.undo() && tm.getNumTracks() == 1 && copy.getNumSlots() == 0, "one-step undo");
    gain(fx, 1)->setValueNotifyingHost(.1f);
    require(history.redo() && tm.getTrack(1)->getID() == copyId, "redo lost track ID");
    verify();
    require(copy.getSlot(0)->getPluginInstanceId() == firstId, "redo lost plugin ID");
    require(history.undo(), "final undo");
    juce::AudioPluginFormatManager missing;
    require(!prepareDuplicatePlugins(fx, missing, error) && tm.getNumTracks() == 1, "missing plugin failure");
    history.clearHistory();
}
}

int main(int argc, char* argv[])
{
    try
    {
        juce::ScopedJuceInitialiser_GUI juce;
        if (argc == 2 && juce::String(argv[1]) == "--print-profiles")
        {
            for (const auto& profile : ShortcutProfileManager::getInstance().getProfiles())
                for (const auto& entry : profile.entries)
                    std::cout << profile.displayName << '\t' << entry.category << '\t' << entry.command
                              << '\t' << KeyboardShortcutsPage::nativeKey(entry.shortcut) << '\t'
                              << entry.context << '\n';
            return 0;
        }
        if (argc == 2 && juce::String(argv[1]) == "--print-apex")
        {
            std::cout << KeyboardShortcutsPage::referenceText(
                ShortcutProfileData::reference(KeyBindingProfile::createDefault()));
            return 0;
        }
        testProfiles();
        testKeyboardPage();
        testDuplicate();
        std::cout << "PASS " << checks << " checks\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "FAIL after " << checks << " checks. " << e.what() << "\n";
        return 1;
    }
}
