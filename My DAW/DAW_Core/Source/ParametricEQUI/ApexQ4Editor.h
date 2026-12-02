#pragma once
// APEX EQ — clean-room, standalone native editor.
// Native APEX visual language: deep-space navy, signal cyan and warm metal.
// Palette references: ThemeCore/Theme.cpp (APEX tokens) and
// TuneLiveUI/ApexTuneLiveVisualTheme.h (studio cyan / warm gold).
// Interaction principles are independent of the visual skin.
// It does NOT import or subclass the retired Prism GUI, its theme, inspectors,
// toolbars or preset widgets. All DSP, IDs and serialized state stay APEX-owned.
#include "../ParametricEQCore/ParametricEQProcessor.h"
#include "../PluginHostCore/ApexEvoEyeStamp.h"
#include <array>
#include <cmath>
#include <optional>
#include <limits>
#include <cstdint>
#include <memory>
#include <vector>

namespace APEX::ParametricEQ
{
// User presets are independent of plugin instances and DAW session files.
// All I/O is invoked by the editor/message thread, never from processBlock.
// Version 1 uses the append-only canonical parameter index ABI.
class PrismUserPresetStore final
{
public:
    using State = std::array<float, kNumParameters>;
    static constexpr int maxPresets = 256;
    explicit PrismUserPresetStore (juce::File directory) : root (std::move (directory)) {}

    static juce::File defaultDirectory()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("APEX").getChildFile ("Prism EQ").getChildFile ("Presets");
    }
    static bool validName (const juce::String& name)
    {
        return name.isNotEmpty() && name.length() <= 64 && name == name.trim()
            && name.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-")
            && name.containsAnyOf ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
    }
    juce::StringArray names() const
    {
        juce::StringArray result;
        for (const auto& file : root.findChildFiles (juce::File::findFiles, false, "Preset-*.apexpreset"))
        {
            const auto name = file.getFileNameWithoutExtension().substring (7);
            if (validName (name)) result.add (name);
        }
        result.sort (true);
        return result;
    }
    bool save (const juce::String& name, const State& state)
    {
        if (! validName (name) || names().contains (name, true) || names().size() >= maxPresets
            || root.createDirectory().failed()) return false;
        juce::MemoryOutputStream bytes;
        bytes.writeInt (magic);
        bytes.writeInt (version);
        bytes.writeInt (kNumParameters);
        for (const float value : state)
        {
            if (! std::isfinite (value) || value < 0.0f || value > 1.0f) return false;
            bytes.writeFloat (value);
        }
        const auto destination = pathFor (name);
        juce::TemporaryFile temp (destination);
        if (! temp.getFile().replaceWithData (bytes.getData(), bytes.getDataSize())) return false;
        if (destination.exists()) return false;
        return temp.overwriteTargetFileWithTemporary();
    }
    std::optional<State> load (const juce::String& name) const
    {
        if (! validName (name)) return std::nullopt;
        const auto file = pathFor (name);
        // Reject oversized/truncated/corrupt input before any host mutation.
        const auto size = file.getSize();
        if (size != 12 + 4 * kNumParameters) return std::nullopt;
        juce::MemoryBlock bytes;
        if (! file.loadFileAsData (bytes) || bytes.getSize() != static_cast<std::size_t> (size))
            return std::nullopt;
        juce::MemoryInputStream in (bytes, false);
        if (in.readInt() != magic || in.readInt() != version || in.readInt() != kNumParameters)
            return std::nullopt;
        State result {};
        for (auto& value : result)
        {
            value = in.readFloat();
            if (! std::isfinite (value) || value < 0.0f || value > 1.0f) return std::nullopt;
        }
        return result;
    }
    bool rename (const juce::String& oldName, const juce::String& newName)
    {
        if (! validName (oldName) || ! validName (newName)
            || names().contains (newName, true) || ! load (oldName)) return false;
        return pathFor (oldName).moveFileTo (pathFor (newName));
    }
    bool remove (const juce::String& name)
    {
        if (! validName (name)) return false;
        const auto file = pathFor (name);
        return file.existsAsFile() && file.deleteFile();
    }
private:
    static constexpr int magic = 0x50525841; // AXRP, little endian
    static constexpr int version = 1;
    juce::File pathFor (const juce::String& name) const
    {
        return root.getChildFile ("Preset-" + name + ".apexpreset");
    }
    juce::File root;
};

// Real press-and-hold audition — never starts from touching an EQ node.
class ApexQ4SoloHold final : public juce::TextButton
{
public:
    std::function<void (bool)> setHolding;
    ApexQ4SoloHold() : juce::TextButton ("SOLO") {}
    void mouseDown (const juce::MouseEvent&) override
    {
        if (setHolding) setHolding (true);
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (setHolding) setHolding (false);
    }
    void mouseExit (const juce::MouseEvent&) override
    {
        if (setHolding) setHolding (false);
    }
};

// Shared paint/hit geometry uses JUCE's actual rotary area, which already
// excludes the editable text box. Reserve only the title and outer ring.
struct ApexQ4DialGeometry
{
    juce::Point<float> centre;
    float radius;
    static ApexQ4DialGeometry from (juce::Rectangle<int> bounds, bool ring) noexcept
    {
        const float inset = ring ? 22.0f : 8.0f;
        const float available = std::min (bounds.getWidth() - inset,
                                          bounds.getHeight() - 16.0f - inset);
        return {{ bounds.getCentreX() * 1.0f,
                  bounds.getY() + (bounds.getHeight() - 16.0f) * 0.5f },
                std::clamp (available * 0.5f, 5.0f, 31.0f)};
    }
};

// APEX-native version of the quick dynamic range ring surrounding Gain.
// Drag the OUTER ring to write the existing hosted per-band Range parameter;
// drag the inner knob normally to change static gain. No audio-thread calls.
class ApexQ4DynamicGainDial final : public juce::Slider
{
public:
    std::function<void()> onRangeBegin, onRangeEnd, onRangeClear;
    std::function<void(float)> onRangeDelta;
    bool ringEditable = false, rangeEnabled = false, meterValid = false;
    float rangeDb = 0.0f, measuredDb = 0.0f;

    bool isOnRangeRing (juce::Point<float> at) const noexcept
    {
        if (! ringEditable) return false;
        const auto geometry = ApexQ4DialGeometry::from (
            getLookAndFeel().getSliderLayout (*const_cast<ApexQ4DynamicGainDial*> (this)).sliderBounds, true);
        const float radius = geometry.radius;
        const float d = at.getDistanceFrom (geometry.centre);
        // The outermost annulus is reserved for dynamics. The inner arc
        // and center preserve all ordinary static-gain edit gestures.
        return d >= radius + 2.0f && d <= radius + 12.5f;
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (isOnRangeRing (e.position))
        {
            rangeDragging_ = true;
            originY_ = e.position.y;
            if (onRangeBegin) onRangeBegin();
            return;
        }
        juce::Slider::mouseDown (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (rangeDragging_)
        {
            if (onRangeDelta)
                onRangeDelta ((originY_ - e.position.y) * 0.22f);
            return;
        }
        juce::Slider::mouseDrag (e);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (rangeDragging_)
        {
            rangeDragging_ = false;
            if (onRangeEnd) onRangeEnd();
            return;
        }
        juce::Slider::mouseUp (e);
    }
    void mouseWheelMove (const juce::MouseEvent& e,
                         const juce::MouseWheelDetails& wheel) override
    {
        if (isOnRangeRing (e.position)
            && std::abs (wheel.deltaY) > 1.0e-6f)
        {
            if (onRangeBegin) onRangeBegin();
            if (onRangeDelta)
                onRangeDelta (wheel.deltaY * (
                    e.mods.isShiftDown() ? 0.25f : 1.5f));
            if (onRangeEnd) onRangeEnd();
            return;
        }
        juce::Slider::mouseWheelMove (e, wheel);
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (isOnRangeRing (e.position))
        {
            if (rangeDragging_)
            {
                rangeDragging_ = false;
                if (onRangeEnd) onRangeEnd();
            }
            if (onRangeClear) onRangeClear();
            return;
        }
        juce::Slider::mouseDoubleClick (e);
    }
    void cancelRangeDrag() noexcept { rangeDragging_ = false; }
    bool isRangeDragging() const noexcept { return rangeDragging_; }

private:
    bool rangeDragging_ = false;
    float originY_ = 0.0f;
};

// Direct slope editing: click opens choices, drag/wheel edits the filter.
class ApexQ4SlopeButton final : public juce::TextButton
{
public:
    std::function<bool()> beginEdit;
    std::function<void(float, bool)> editDelta;
    std::function<void()> endEdit;
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! isEnabled() || ! e.mods.isLeftButtonDown()) return;
        pressed_ = true;
        dragged_ = false;
        origin_ = e.getScreenPosition().toFloat();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! pressed_) return;
        const auto displacement = e.getScreenPosition().toFloat() - origin_;
        if (! dragged_)
        {
            if (displacement.getDistanceFromOrigin() < 4.0f) return;
            dragged_ = true;
            if (! beginEdit || ! beginEdit()) { pressed_ = false; return; }
        }
        if (editDelta)
            editDelta (displacement.x - displacement.y, e.mods.isShiftDown());
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! pressed_) return;
        const bool wasDragged = dragged_;
        pressed_ = dragged_ = false;
        if (wasDragged)
        {
            if (endEdit) endEdit();
        }
        else if (getLocalBounds().contains (e.getPosition()))
            triggerClick();
    }
    void mouseWheelMove (const juce::MouseEvent& e,
                         const juce::MouseWheelDetails& wheel) override
    {
        if (pressed_ || ! isEnabled() || std::abs (wheel.deltaY) < 1.0e-6f)
            return;
        if (beginEdit && beginEdit())
        {
            const bool fine = e.mods.isShiftDown();
            if (editDelta)
                editDelta (fine ? wheel.deltaY * 12.0f
                                : std::copysign (12.0f, wheel.deltaY), fine);
            if (endEdit) endEdit();
        }
    }
    void cancelPointer() noexcept { pressed_ = dragged_ = false; }
private:
    bool pressed_ = false, dragged_ = false;
    juce::Point<float> origin_;
};

// A non-dismissive menu row: touch drag, wheel and numeric entry all
// edit the real slope. A token prevents a dismissed row ending a later gesture.
class ApexQ4FractionalSlopeRow final : public juce::PopupMenu::CustomComponent
{
public:
    std::function<std::uint64_t()> begin;
    std::function<void(std::uint64_t, float)> update;
    std::function<void(std::uint64_t)> finish;

    explicit ApexQ4FractionalSlopeRow (float initial)
        : juce::PopupMenu::CustomComponent (false)
    {
        slider_.setSliderStyle (juce::Slider::LinearHorizontal);
        slider_.setTextBoxStyle (juce::Slider::TextBoxRight, false, 77, 30);
        slider_.setRange (0.0, 96.0, 0.1);
        slider_.setTextValueSuffix (" dB/oct");
        slider_.setNumDecimalPlacesToDisplay (1);
        slider_.setTitle ("Fractional slope");
        slider_.setValue (initial, juce::dontSendNotification);
        addAndMakeVisible (slider_);
        slider_.onDragStart = [this]
        {
            pointerActive_ = true;
            token_ = begin ? begin() : 0;
        };
        slider_.onValueChange = [this]
        {
            if (pointerActive_)
            {
                if (token_ != 0 && update)
                    update (token_, static_cast<float> (slider_.getValue()));
                return;
            }
            // Typed values and wheel changes are single transactions.
            const auto token = begin ? begin() : 0;
            if (token != 0)
            {
                if (update) update (token, static_cast<float> (slider_.getValue()));
                if (finish) finish (token);
            }
        };
        slider_.onDragEnd = [this] { closeGesture(); };
    }
    ~ApexQ4FractionalSlopeRow() override { closeGesture(); }
    void getIdealSize (int& width, int& height) override
    {
        width = 236; height = 48;
    }
    void resized() override { slider_.setBounds (getLocalBounds().reduced (6, 4)); }
private:
    void closeGesture()
    {
        const auto token = token_;
        token_ = 0;
        pointerActive_ = false;
        if (token != 0 && finish) finish (token);
    }
    juce::Slider slider_;
    std::uint64_t token_ = 0;
    bool pointerActive_ = false;
};

class ApexQ4DetectorFrequencyRow final : public juce::PopupMenu::CustomComponent
{
public:
    std::function<std::uint64_t()> begin;
    std::function<float(std::uint64_t, float)> update;
    std::function<void(std::uint64_t)> finish;

    ApexQ4DetectorFrequencyRow (float initial, const juce::String& title, bool percent = false)
        : juce::PopupMenu::CustomComponent (false)
    {
        slider_.setSliderStyle (juce::Slider::LinearHorizontal);
        slider_.setTextBoxStyle (juce::Slider::TextBoxRight, false, 91, 30);
        if (percent)
        {
            slider_.setRange (0.0, 100.0, 0.1);
            slider_.setTextValueSuffix ("%");
        }
        else
        {
            slider_.setRange (5.0, 40000.0, 0.1);
            slider_.setSkewFactorFromMidPoint (std::sqrt (5.0 * 40000.0));
            slider_.setTextValueSuffix (" Hz");
        }
        slider_.setNumDecimalPlacesToDisplay (1);
        slider_.setTitle (title);
        slider_.setValue (initial, juce::dontSendNotification);
        addAndMakeVisible (slider_);
        slider_.onDragStart = [this]
        {
            pointerActive_ = true;
            token_ = begin ? begin() : 0;
        };
        slider_.onValueChange = [this]
        {
            if (pointerActive_)
            {
                if (token_ != 0 && update)
                    slider_.setValue (update (token_, static_cast<float> (slider_.getValue())), juce::dontSendNotification);
                return;
            }
            // Typed values and wheel changes are single transactions.
            const auto token = begin ? begin() : 0;
            if (token != 0)
            {
                if (update) slider_.setValue (update (token, static_cast<float> (slider_.getValue())), juce::dontSendNotification);
                if (finish) finish (token);
            }
        };
        slider_.onDragEnd = [this] { closeGesture(); };
    }
    ~ApexQ4DetectorFrequencyRow() override { closeGesture(); }
    void getIdealSize (int& width, int& height) override
    {
        width = 254; height = 48;
    }
    void resized() override { slider_.setBounds (getLocalBounds().reduced (6, 4)); }
private:
    void closeGesture()
    {
        const auto token = token_;
        token_ = 0;
        pointerActive_ = false;
        if (token != 0 && finish) finish (token);
    }
    juce::Slider slider_;
    std::uint64_t token_ = 0;
    bool pointerActive_ = false;
};

// Searchable, scrollable native preset browser. One tap loads a row;
// leave it open to compare sounds. No graph events pass through the overlay.
class PrismPresetNavigation final
{
public:
    static constexpr int recentLimit = 20;
    explicit PrismPresetNavigation (juce::File directory)
        : root (std::move (directory)) { reload(); }
    juce::StringArray favorites, recents;
    static juce::String factoryKey (int id) { return "F:" + juce::String (id); }
    static juce::String userKey (const juce::String& name) { return "U:" + name; }
    static bool validKey (const juce::String& key)
    {
        if (key.startsWith ("U:")) return PrismUserPresetStore::validName (key.substring (2));
        if (! key.startsWith ("F:")) return false;
        const auto value = key.substring (2);
        return value.length() == 3 && value.containsOnly ("0123456789")
            && value.getIntValue() >= 100 && value.getIntValue() < 1000;
    }
    void reload()
    {
        favorites.clear(); recents.clear();
        const auto file = root.getChildFile ("Navigation-v1.txt");
        if (! file.existsAsFile() || file.getSize() > 65536) return;
        juce::StringArray lines;
        lines.addLines (file.loadFileAsString());
        if (lines.isEmpty() || lines[0] != "APEX-PRISM-NAV-1") return;
        for (int i = 1; i < lines.size(); ++i)
        {
            const auto line = lines[i];
            const auto key = line.substring (2);
            if (! validKey (key)) continue;
            if (line.startsWith ("S|") && favorites.size() < 512)
                favorites.addIfNotAlreadyThere (key, true);
            if (line.startsWith ("R|") && recents.size() < recentLimit)
                recents.addIfNotAlreadyThere (key, true);
        }
    }
    bool toggleFavorite (const juce::String& key)
    {
        if (! validKey (key)) return false;
        reload();
        if (favorites.contains (key, true)) favorites.removeString (key, true);
        else
        {
            if (favorites.size() >= 512) return false;
            favorites.add (key);
        }
        return persist();
    }
    bool record (const juce::String& key)
    {
        if (! validKey (key)) return false;
        reload();
        if (! recents.isEmpty() && recents[0].equalsIgnoreCase (key)) return true;
        recents.removeString (key, true);
        recents.insert (0, key);
        while (recents.size() > recentLimit) recents.remove (recents.size() - 1);
        return persist();
    }
    bool migrate (const juce::String& oldKey, const juce::String& newKey = {})
    {
        if (! validKey (oldKey) || (newKey.isNotEmpty() && ! validKey (newKey))) return false;
        reload();
        bool changed = false;
        for (auto* list : { &favorites, &recents })
        {
            const int index = list->indexOf (oldKey, true);
            if (index < 0) continue;
            changed = true;
            if (newKey.isEmpty() || list->contains (newKey, true)) list->remove (index);
            else list->set (index, newKey);
        }
        return ! changed || persist();
    }
private:
    bool persist()
    {
        if (root.createDirectory().failed()) return false;
        juce::String data = "APEX-PRISM-NAV-1\n";
        for (const auto& key : favorites) data += "S|" + key + "\n";
        for (const auto& key : recents) data += "R|" + key + "\n";
        juce::TemporaryFile temp (root.getChildFile ("Navigation-v1.txt"));
        return temp.getFile().replaceWithText (data) && temp.overwriteTargetFileWithTemporary();
    }
    juce::File root;
};

class PrismPresetBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    struct Entry { int id; juce::String name, category; bool enabled; };
    struct ActionRow { juce::String title, detail; bool enabled = true; std::function<void()> invoke; };
    std::function<bool(int)> recall;
    std::function<void(int)> toggleFavorite;
    std::function<void()> close, options;
    PrismPresetBrowser()
    {
        addAndMakeVisible (search);
        search.setTextToShowWhenEmpty ("Search presets...", juce::Colour (0xffa6adbc));
        search.setMultiLine (false);
        search.onTextChange = [this] { filter(); };
        search.onReturnKey = [this]
        {
            const int row = list.getSelectedRow();
            choose (row >= 0 ? row : 0);
        };
        search.onEscapeKey = [this] { if (close) close(); };
        addAndMakeVisible (category);
        category.setButtonText ("All presets");
        category.setTooltip ("Choose a preset category");
        category.onClick = [this]
        {
            if (actionPage) { returnToPresets(); return; }
            std::vector<ActionRow> rows;
            for (int i = 0; i < categoryNames.size(); ++i)
                rows.push_back ({ categoryNames[i], i == selectedCategory ? "Selected" : "", true,
                    [this, i] { setCategory (i); returnToPresets(); } });
            showActionPage ("Categories", std::move (rows));
        };
        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (44);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff120d15));
        list.setColour (juce::ListBox::outlineColourId, juce::Colour (0xff493442));
        list.setOutlineThickness (0);
        list.getViewport()->getVerticalScrollBar().setColour (
            juce::ScrollBar::thumbColourId, juce::Colour (0xffc04b83));
        list.getViewport()->getVerticalScrollBar().setColour (
            juce::ScrollBar::trackColourId, juce::Colour (0xff211921));
        for (auto* b : { &previous, &next, &manage, &done, &favorite })
            addAndMakeVisible (*b);
        previous.onClick = [this] { step (-1); };
        next.onClick = [this] { step (1); };
        manage.onClick = [this] { if (actionPage) returnToPresets(); else if (options) options(); };
        done.onClick = [this] { if (close) close(); };
        favorite.onClick = [this] { if (toggleFavorite && activeId >= 0) toggleFavorite (activeId); };
        favorite.setTooltip ("Add or remove the active preset from Favorites");
        favorite.setEnabled (false);
        setWantsKeyboardFocus (true);
    }
    ~PrismPresetBrowser() override { list.setModel (nullptr); }
    void setEntries (std::vector<Entry> values, int active)
    {
        entries = std::move (values);
        activeId = active;
        search.setText ({}, false);
        categoryNames.clear();
        for (const auto* name : { "All presets", "Favorites", "Recent presets" }) categoryNames.add (name);
        for (const auto& item : entries) categoryNames.addIfNotAlreadyThere (item.category);
        selectedCategory = 0;
        recentOrder = recents;
        returnToPresets();
    }
    void setActive (int id) { activeId = id; syncFavorite(); list.repaint(); }
    void setNavigation (juce::StringArray stars, juce::StringArray recent)
    {
        favorites = std::move (stars);
        recents = std::move (recent);
        // Freeze traversal order while auditioning Recent presets. Updating
        // the persisted MRU must not make Next bounce between two entries.
        if (selectedCategory != 2) recentOrder = recents;
        filter();
    }
    static juce::String keyFor (const Entry& entry)
    {
        return entry.id < 1000 ? PrismPresetNavigation::factoryKey (entry.id)
                              : PrismPresetNavigation::userKey (entry.name);
    }
    void step (int delta)
    {
        if (actionPage) return;
        const int n = static_cast<int> (visible.size());
        if (n == 0) return;
        int start = -1;
        for (int i = 0; i < n; ++i)
            if (entries[visible[static_cast<std::size_t> (i)]].id == activeId)
            { start = i; break; }
        if (start < 0) start = delta > 0 ? -1 : 0;
        for (int offset = 1; offset <= n; ++offset)
        {
            const int row = (start + delta * offset + n * 2) % n;
            if (entries[visible[static_cast<std::size_t> (row)]].enabled)
            { choose (row); return; }
        }
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced (10);
        auto bar = area.removeFromTop (40);
        done.setBounds (bar.removeFromRight (44).reduced (1));
        manage.setBounds (bar.removeFromRight (78).reduced (1));
        search.setBounds (bar.reduced (2));
        area.removeFromTop (5);
        // Action pages do not need the category strip or audition footer.
        // Reclaim both for additional 44px rows, especially on short landscape.
        category.setVisible (! actionPage);
        if (! actionPage)
        {
            category.setBounds (area.removeFromTop (36));
            area.removeFromTop (4);
            auto nav = area.removeFromBottom (44);
            previous.setBounds (nav.removeFromLeft (86).reduced (1));
            next.setBounds (nav.removeFromRight (86).reduced (1));
            favorite.setBounds (nav.withSizeKeepingCentre (std::min (102, nav.getWidth()), 42));
            area.removeFromBottom (5);
        }
        list.setBounds (area);
    }
    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (1.5f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff291c29), b.getTopLeft(),
            juce::Colour (0xff120d15), b.getBottomRight(), false));
        g.fillRoundedRectangle (b, 14.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffffbb67).withAlpha (0.55f), b.getTopLeft(),
            juce::Colour (0xffff1678).withAlpha (0.65f), b.getBottomRight(), false));
        g.drawRoundedRectangle (b, 14.0f, 1.0f);
        if (actionPage)
        {
            g.setColour (juce::Colour (0xffffd8a1));
            g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
            g.drawFittedText (pageTitle, search.getBounds(), juce::Justification::centredLeft, 1);
        }
    }
    void paintOverChildren (juce::Graphics& g) override
    {
        if (getNumRowsConst() == 0)
        {
            g.setColour (juce::Colour (0xffa6adbc));
            g.setFont (juce::FontOptions (13.0f));
            g.drawFittedText ("No matching presets", list.getBounds().reduced (12),
                              juce::Justification::centred, 1);
        }
    }
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() == juce::KeyPress::escapeKey)
        { if (actionPage) returnToPresets(); else if (close) close(); return true; }
        if (key.getKeyCode() == '[') { step (-1); return true; }
        if (key.getKeyCode() == ']') { step (1); return true; }
        return false;
    }
    void setSearchForTesting (const juce::String& q) { search.setText (q, false); filter(); }
    void setCategoryForTesting (const juce::String& name)
    {
        const int index = categoryNames.indexOf (name);
        if (index >= 0) setCategory (index);
    }
    void showActionPage (const juce::String& heading, std::vector<ActionRow> rows)
    {
        pageTitle = heading;
        actions = std::move (rows);
        actionPage = true;
        search.setVisible (false);
        manage.setButtonText ("Back");
        manage.setTooltip ("Return to presets");
        for (auto* button : { &previous, &next, &favorite }) button->setVisible (false);
        list.deselectAllRows();
        list.updateContent();
        resized();
        if (getNumRowsConst() > 0) list.scrollToEnsureRowIsOnscreen (0);
        list.repaint(); repaint();
    }
    void returnToPresets()
    {
        actionPage = false;
        actions.clear();
        search.setVisible (true);
        category.setButtonText (categoryNames[selectedCategory] + "  v");
        manage.setButtonText ("Options");
        manage.setTooltip ("Preset options");
        for (auto* button : { &previous, &next, &favorite }) button->setVisible (true);
        resized();
        filter();
    }
    bool actionPageForTesting() const { return actionPage; }
    juce::Rectangle<int> listBoundsForTesting() const { return list.getBounds(); }
    int rowHeightForTesting() const { return list.getRowHeight(); }
    bool categoryVisibleForTesting() const { return category.isVisible(); }
    juce::Rectangle<int> backBoundsForTesting() const { return manage.getBounds(); }
    int actionCountForTesting() const { return static_cast<int> (actions.size()); }
    int visibleCountForTesting() const { return static_cast<int> (visible.size()); }
    int visibleIdForTesting (int row) const
    {
        return row >= 0 && row < static_cast<int> (visible.size()) ? entries[visible[static_cast<std::size_t> (row)]].id : -1;
    }
    void chooseForTesting (int row) { choose (row); }
private:
    int getNumRowsConst() const { return actionPage ? static_cast<int> (actions.size()) : static_cast<int> (visible.size()); }
    void setCategory (int index)
    {
        selectedCategory = juce::jlimit (0, std::max (0, categoryNames.size() - 1), index);
        category.setButtonText (categoryNames[selectedCategory] + "  v");
        recentOrder = recents;
        if (! actionPage) filter();
    }
    int getNumRows() override { return getNumRowsConst(); }
    void filter()
    {
        if (actionPage) return;
        visible.clear();
        const auto query = search.getText().trim();
        const auto words = juce::StringArray::fromTokens (query, false);
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            const auto haystack = entries[i].name + " " + entries[i].category;
            const int categoryId = selectedCategory + 1;
            const auto key = keyFor (entries[i]);
            bool match = categoryId <= 1 || (categoryId == 2 && favorites.contains (key, true))
                || (categoryId == 3 && recentOrder.contains (key, true))
                || (categoryId >= 4 && entries[i].category == categoryNames[selectedCategory]);
            for (const auto& word : words)
                if (word.isNotEmpty() && ! haystack.containsIgnoreCase (word)) match = false;
            if (match) visible.push_back (i);
        }
        if (selectedCategory == 2)
            std::stable_sort (visible.begin(), visible.end(), [this] (std::size_t a, std::size_t b)
            {
                return recentOrder.indexOf (keyFor (entries[a]), true)
                    < recentOrder.indexOf (keyFor (entries[b]), true);
            });
        list.deselectAllRows();
        list.updateContent();
        for (int i = 0; i < getNumRowsConst(); ++i)
            if (visibleIdForTesting (i) == activeId)
            { list.selectRow (i); break; }
        syncFavorite();
        list.repaint(); repaint();
    }
    void syncFavorite()
    {
        const auto item = std::find_if (entries.begin(), entries.end(),
            [this] (const Entry& e) { return e.id == activeId; });
        const bool available = item != entries.end();
        const bool starred = available && favorites.contains (keyFor (*item), true);
        favorite.setEnabled (available);
        favorite.setButtonText (starred ? "Fav -" : "Fav +");
        favorite.setToggleState (starred, juce::dontSendNotification);
    }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= getNumRowsConst()) return;
        if (actionPage)
        {
            const auto& action = actions[static_cast<std::size_t> (row)];
            if (selected)
            {
                g.setColour (juce::Colour (0xff422338));
                g.fillRoundedRectangle (2.0f, 1.0f, static_cast<float> (w - 4), static_cast<float> (h - 2), 7.0f);
            }
            g.setColour (juce::Colour (0xfff2f4fa).withAlpha (action.enabled ? 1.0f : 0.45f));
            g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
            g.drawFittedText (action.title, 12, 3, w - 32, action.detail.isEmpty() ? h - 6 : 22,
                              juce::Justification::centredLeft, 1);
            if (action.detail.isNotEmpty())
            {
                g.setColour (juce::Colour (0xffa6adbc));
                g.setFont (juce::FontOptions (11.0f));
                g.drawFittedText (action.detail, 12, 25, w - 32, 15, juce::Justification::centredLeft, 1);
            }
            return;
        }
        const auto& item = entries[visible[static_cast<std::size_t> (row)]];
        if (selected || item.id == activeId)
        {
            g.setColour (juce::Colour (0xff422338));
            g.fillRoundedRectangle (2.0f, 1.0f, static_cast<float> (w - 4),
                                    static_cast<float> (h - 2), 5.0f);
        }
        g.setColour (juce::Colour (0xfff2f4fa).withAlpha (item.enabled ? 1.0f : 0.42f));
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawFittedText (item.name, 12, 3, std::max (1, w - 37), 22, juce::Justification::centredLeft, 1);
        g.setColour (juce::Colour (0xffa6adbc));
        g.setFont (juce::FontOptions (10.5f));
        g.drawFittedText (item.category, 12, 25, std::max (1, w - 37), 15, juce::Justification::centredLeft, 1);
        if (favorites.contains (keyFor (item), true))
        {
            g.setColour (juce::Colour (0xffffbb67));
            g.setFont (juce::FontOptions (13.0f));
            g.drawFittedText ("*", w - 28, 3, 20, 17, juce::Justification::centred, 1);
        }
        if (item.id == activeId)
        {
            g.setColour (juce::Colour (0xffffbb67));
            g.fillEllipse (static_cast<float> (w - 19), static_cast<float> (h / 2 - 4), 8.0f, 8.0f);
        }
    }
    void choose (int row)
    {
        if (row < 0 || row >= getNumRowsConst()) return;
        if (actionPage)
        {
            const auto action = actions[static_cast<std::size_t> (row)];
            if (action.enabled && action.invoke) action.invoke();
            return;
        }
        const auto item = entries[visible[static_cast<std::size_t> (row)]];
        if (! item.enabled || ! recall || ! recall (item.id)) return;
        activeId = item.id;
        filter();
        for (int i = 0; i < getNumRowsConst(); ++i)
            if (visibleIdForTesting (i) == activeId)
            { list.selectRow (i); list.scrollToEnsureRowIsOnscreen (i); break; }
        list.repaint();
    }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override { choose (row); }
    void returnKeyPressed (int row) override { choose (row); }
    std::vector<Entry> entries;
    std::vector<std::size_t> visible;
    juce::StringArray favorites, recents, recentOrder;
    int activeId = -1;
    juce::TextEditor search;
    juce::TextButton category;
    juce::StringArray categoryNames { "All presets", "Favorites", "Recent presets" };
    int selectedCategory = 0;
    bool actionPage = false;
    juce::String pageTitle;
    std::vector<ActionRow> actions;
    juce::ListBox list;
    juce::TextButton previous { "< Prev" }, next { "Next >" }, manage { "Options" }, done { "X" }, favorite { "Fav +" };
};

// Full-editor input shield, underneath the preset browser only.
// A dismissal consumes the initiating pointer event instead of editing EQ.
class PrismPresetScrim final : public juce::Component
{
public:
    std::function<void()> dismiss;
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.28f));
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dismiss) dismiss();
    }
};

// All preset confirmations and naming are embedded in the editor.
class PrismPresetSheet final : public juce::Component
{
public:
    using Action = std::function<void(const juce::String&)>;
    std::function<void()> dismiss;
    PrismPresetSheet()
    {
        addAndMakeVisible (input);
        input.setMultiLine (false);
        input.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff100c13));
        input.setColour (juce::TextEditor::textColourId, juce::Colour (0xfff2f4fa));
        input.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff5d3a50));
        input.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xffffbb67));
        addAndMakeVisible (accept);
        addAndMakeVisible (cancel);
        accept.onClick = [this] { submit(); };
        cancel.onClick = [this] { close(); };
        input.onReturnKey = [this] { submit(); };
        input.onEscapeKey = [this] { close(); };
        setWantsKeyboardFocus (true);
        setAlwaysOnTop (true);
    }
    void configure (const juce::String& heading, const juce::String& description,
                    const juce::String& verb, bool edit, const juce::String& value,
                    Action callback, bool destructive = false)
    {
        title = heading; detail = description; action = std::move (callback);
        input.setVisible (edit);
        input.setText (value, false);
        accept.setButtonText (verb);
        cancel.setVisible (static_cast<bool> (action));
        accept.getProperties().set ("apexPresetPrimary", true);
        accept.getProperties().set ("apexPresetDestructive", destructive);
        resized(); repaint();
    }
    void activate()
    {
        setVisible (true); toFront (false);
        if (! isShowing()) return;
        if (input.isVisible()) { input.grabKeyboardFocus(); input.selectAll(); }
        else grabKeyboardFocus();
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced (18);
        auto bottom = area.removeFromBottom (44);
        accept.setBounds (bottom.removeFromRight (std::min (130, bottom.getWidth() / 2)).reduced (2));
        cancel.setBounds (bottom.removeFromRight (std::min (112, bottom.getWidth())).reduced (2));
        area.removeFromTop (32);
        if (input.isVisible()) input.setBounds (area.removeFromBottom (42).reduced (0, 3));
    }
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.5f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff30202d), b.getTopLeft(),
            juce::Colour (0xff120d15), b.getBottomRight(), false));
        g.fillRoundedRectangle (b, 14.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffffbb67).withAlpha (0.72f), b.getTopLeft(),
            juce::Colour (0xffff1678).withAlpha (0.65f), b.getBottomRight(), false));
        g.drawRoundedRectangle (b, 14.0f, 1.0f);
        auto a = getLocalBounds().reduced (18);
        g.setColour (juce::Colour (0xffffbb67));
        g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
        g.drawFittedText (title, a.removeFromTop (29), juce::Justification::centredLeft, 1);
        a.removeFromBottom (48 + (input.isVisible() ? 42 : 0));
        g.setColour (juce::Colour (0xffd8ced9));
        g.setFont (juce::FontOptions (13.0f));
        g.drawFittedText (detail, a.reduced (0, 3), juce::Justification::centredLeft, 4);
    }
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() == juce::KeyPress::escapeKey) { close(); return true; }
        if (key.getKeyCode() == juce::KeyPress::returnKey) { submit(); return true; }
        return true;
    }
    void close()
    {
        action = {}; setVisible (false);
        if (dismiss) dismiss();
    }
    void submit()
    {
        auto callback = std::move (action);
        const auto value = input.getText().trim();
        close();
        if (callback) callback (value);
    }
    void setInputForTesting (const juce::String& value) { input.setText (value, false); }
private:
    juce::String title, detail;
    juce::TextEditor input;
    juce::TextButton accept, cancel { "Cancel" };
    Action action;
};

class ApexQ4Editor final : public juce::AudioProcessorEditor,
                           private juce::Timer
{
public:
    explicit ApexQ4Editor (Processor& processor)
        : juce::AudioProcessorEditor (processor), processor_ (processor)
    {
        setOpaque (true);
        setResizable (true, true);
        // The editor, not an invisible Windows shortcut proxy, receives
        // keyboard focus after graph gestures for desktop + hardware keys.
        setWantsKeyboardFocus (true);
        setLookAndFeel (&look_);

        auto attach = [this] (juce::TextButton& b, const char* label)
        {
            b.setButtonText (label);
            b.setClickingTogglesState (false);
            addAndMakeVisible (b);
        };
        attach (undo_, "UNDO"); attach (redo_, "REDO");
        attach (compare_, "A/B"); attach (copy_, "COPY");
        attach (preset_, "Presets");
        preset_.setTooltip ("Browse and search presets");
        attach (presetPrevious_, "<");
        attach (presetNext_, ">");
        presetPrevious_.setTooltip ("Previous factory preset");
        presetNext_.setTooltip ("Next factory preset");
        addChildComponent (presetScrim_);
        addChildComponent (presetBrowser_);
        addChildComponent (presetSheet_);
        presetSheet_.dismiss = [this]
        {
            if (! presetBrowser_.isVisible()) presetScrim_.setVisible (false);
            if (isShowing()) grabKeyboardFocus();
        };
        presetScrim_.setAlwaysOnTop (true);
        presetBrowser_.setAlwaysOnTop (true);
        presetScrim_.dismiss = [this]
        {
            if (presetSheet_.isVisible()) presetSheet_.close();
            else closePresetBrowser();
        };
        presetBrowser_.recall = [this] (int id) { return recallBrowserPreset (id); };
        presetBrowser_.toggleFavorite = [this] (int id)
        {
            const auto key = browserPresetKey (id);
            PrismPresetNavigation nav (PrismUserPresetStore::defaultDirectory());
            if (! nav.toggleFavorite (key)) { presetError ("Unable to update Favorites."); return; }
            presetBrowser_.setNavigation (nav.favorites, nav.recents);
        };
        presetBrowser_.close = [this] { closePresetBrowser(); };
        presetBrowser_.options = [this] { openPresetActions(); };
        attach (phase_, "Zero Latency");
        attach (analyzer_, "ANALYZER: PRE + POST");
        attach (displayRange_, "12 dB");
        attach (globalBypass_, "POWER");
        attach (autoGain_, "AUTO GAIN");
        phase_.setTooltip ("Processing phase: Zero Latency or Linear Phase");
        analyzer_.setTooltip ("Spectrum analyzer: Pre, Post, both or off");
        displayRange_.setTooltip ("EQ display gain range");
        globalBypass_.setTooltip ("Enable or bypass Prism EQ");
        autoGain_.setTooltip ("Automatic output gain compensation");
        for (auto* button : std::array<juce::TextButton*, 5> {{
            &phase_, &analyzer_, &displayRange_, &autoGain_, &globalBypass_ }})
        {
            button->getProperties().set (juce::Identifier ("apexContextControl"), true);
            button->getProperties().set (juce::Identifier ("apexFooterControl"), true);
        }
        attach (bandPower_, "ON");
        attach (shape_, "Bell"); attach (slope_, "12 dB/oct");
        attach (placement_, "STEREO");
        attach (dynamic_, "DYN");
        addAndMakeVisible (soloHold_);
        soloHold_.setHolding = [this] (bool held)
        {
            if (keyHolding_) return;
            if (held && selected_ >= 0 && ! auditionHolding_)
            {
                ++auditionToken_;
                auditionHolding_ = processor_.beginAudition (selected_, auditionToken_);
            }
            else if (! held && auditionHolding_)
            {
                processor_.endAudition (auditionToken_);
                auditionHolding_ = false;
            }
        };
        attach (advanced_, "MORE");
        attach (closeBand_, "X");
        // Dynamic EQ controls are contextual: no permanently visible sheet.
        // All values go to the existing APEX canonical hosted parameters,
        // preserving automation, project serialization and DSP behavior.
        attach (dynToggle_, "DYN ON");
        attach (dynSpectral_, "SPECTRAL");
        attach (dynFilter_, "BAND DETECTOR");
        attach (detectorDone_, "DONE");
        detectorDone_.setVisible (false);
        detectorDone_.setTooltip ("Return to normal EQ editing");
        detectorDone_.onClick = [this] { invalidateDetectorMenu(); };
        addAndMakeVisible (keyHold_);
        keyHold_.setButtonText ("LISTEN");
        keyHold_.setTooltip ("Hold to monitor the actual Dynamic EQ detector; release to return.");
        keyHold_.setHolding = [this] (bool held)
        {
            if (held && selected_ >= 0 && ! auditionHolding_)
            {
                ++auditionToken_;
                keyHolding_ = processor_.beginAudition (selected_, auditionToken_, true);
                auditionHolding_ = keyHolding_;
            }
            else if (! held && keyHolding_)
            {
                processor_.endAudition (auditionToken_);
                keyHolding_ = auditionHolding_ = false;
            }
        };
        attach (dynClose_, "CLOSE");
        attach (dynClear_, "RESET");
        // Flat contextual chrome is shared across floating and docked modes.
        // Keep the main APEX toolbar and its established interaction styling.
        for (auto* button : std::array<juce::Button*, 14> {{
            &bandPower_, &shape_, &slope_, &placement_, &dynamic_, &soloHold_,
            &advanced_, &closeBand_, &dynToggle_, &dynSpectral_, &dynFilter_,
            &keyHold_, &dynClose_, &dynClear_ }})
            button->getProperties().set (juce::Identifier ("apexContextControl"), true);
        shape_.getProperties().set (juce::Identifier ("apexShapeControl"), true);
        dynClear_.setTooltip (
            "Clear the selected band's dynamic range, leaving the static"
            " frequency, gain and Q unchanged");
        dynClear_.onClick = [this] { clearSelectedDynamics(); };
        constexpr const char* names[] = {
            "THRESHOLD", "RANGE", "ATTACK", "RELEASE"
        };
        constexpr DynamicBandOffset offsets[] = {
            DynamicBandOffset::Threshold, DynamicBandOffset::Range,
            DynamicBandOffset::Attack, DynamicBandOffset::Release
        };
        for (int i = 0; i < 4; ++i)
        {
            dynamicNames_[static_cast<std::size_t> (i)].setText (
                names[i], juce::dontSendNotification);
            dynamicNames_[static_cast<std::size_t> (i)].setColour (
                juce::Label::textColourId, juce::Colour (0xffa6adbc));
            dynamicNames_[static_cast<std::size_t> (i)].setJustificationType (
                juce::Justification::centredLeft);
            addAndMakeVisible (dynamicNames_[static_cast<std::size_t> (i)]);
            setupDynamicSlider (
                dynamicSliders_[static_cast<std::size_t> (i)], offsets[i]);
            dynamicSliders_[static_cast<std::size_t> (i)].setTitle (names[i]);
        }
        dynToggle_.onClick = [this]
        {
            if (selected_ >= 0)
            {
                toggleParameter (dynamicParameterIndex (
                    selected_, DynamicBandOffset::Enable));
                sync();
            }
        };
        dynSpectral_.onClick = [this]
        {
            if (selected_ >= 0)
            {
                toggleParameter (spectralBandParameterIndex (selected_));
                sync();
            }
        };
        dynFilter_.onClick = [this]
        {
            if (selected_ >= 0 && param (spectralBandParameterIndex (selected_))->getBool())
                showSpectralOptionsMenu();
            else showDynamicsTriggerMenu();
        };
        dynClose_.onClick = [this] { setDynamicExpanded (false); };

        undo_.onClick = [this] { historyStep (-1); };
        redo_.onClick = [this] { historyStep (1); };
        compare_.onClick = [this] { switchCompare(); };
        copy_.onClick = [this] { copySnapshot(); };
        preset_.onClick = [this] { togglePresetBrowser(); };
        presetPrevious_.onClick = [this] { stepFactoryPreset (-1); };
        presetNext_.onClick = [this] { stepFactoryPreset (1); };
        phase_.onClick = [this] { toggleParameter (kPhaseModeParameter); sync(); };
        analyzer_.onClick = [this] { showAnalyzerMenu(); };
        displayRange_.onClick = [this]
        {
            rangeIndex_ = (rangeIndex_ + 1) % 4;
            const float ranges[] = { 3.0f, 6.0f, 12.0f, 30.0f };
            rangeDb_ = ranges[rangeIndex_];
            displayRange_.setButtonText (juce::String (static_cast<int> (rangeDb_))
                                         + " dB");
            curveDirty_ = true; repaint();
        };
        globalBypass_.onClick = [this]
        {
            toggleParameter (kGlobalBypassParameter); sync();
        };
        autoGain_.onClick = [this]
        {
            toggleParameter (kOutputAutoGainParameter); sync();
        };
        bandPower_.onClick = [this]
        {
            if (selected_ >= 0)
                toggleParameter (parameterIndex (selected_, BandParameterOffset::Bypass));
            sync(); repaint();
        };
        shape_.onClick = [this] { showShapeMenu(); };
        slope_.onClick = [this] { showSlopeMenu(); };
        slope_.setTooltip ("Click for slope choices. Drag or scroll for fixed slopes; Shift for fine adjustment.");
        slope_.beginEdit = [this] { return beginSlopeEdit(); };
        slope_.editDelta = [this] (float pixels, bool fine) { updateSlopeEdit (pixels, fine); };
        slope_.endEdit = [this] { endSlopeEdit(); };
        placement_.onClick = [this] { showPlacementMenu(); };
        dynamic_.onClick = [this] { setDynamicExpanded (! dynamicExpanded_); };
        advanced_.onClick = [this] { showAdvancedMenu(); };
        closeBand_.onClick = [this] { select (-1); };

        setupDial (freq_, BandParameterOffset::Frequency, "FREQ");
        setupDial (gain_, BandParameterOffset::Gain, "GAIN");
        setupDial (q_, BandParameterOffset::Q, "Q");
        gain_.onRangeBegin = [this] { beginGainRingGesture(); };
        gain_.onRangeDelta = [this] (float deltaDb) {
            dragGainRingRange (deltaDb);
        };
        gain_.onRangeEnd = [this] { endGainRingGesture(); };
        gain_.onRangeClear = [this] { clearSelectedDynamics(); };
        setSelectedVisible (false);
        setDynamicControlsVisible (false);

        lastAnalyzerMode_ = processor_.getAnalyzerMode();
        if (lastAnalyzerMode_ == Analysis::SpectrumTapMode::Closed)
        {
            processor_.setAnalyzerMode (Analysis::SpectrumTapMode::Both);
            analyzerAutoStarted_ = true;
        }
        lastAnalyzerMode_ = processor_.getAnalyzerMode();
        setSize (1000, 640);
        history_[0] = capture();
        historyCount_ = 1;
        historyPosition_ = 0;
        startTimerHz (50);
    }

    ~ApexQ4Editor() override
    {
        stopTimer();
        processor_.setSpectralActivityBand (-1);
        detectorGraphMode_ = false;
        invalidateDetectorMenu();
        endSlopeEdit();
        if (dragBand_ >= 0)
            finishGestures();
        // Closing the plugin mid-ring-drag must balance the hosted
        // automation begin/end pair, even when no mouseUp is delivered.
        if (rangeDragBand_ >= 0)
        {
            param (dynamicParameterIndex (
                rangeDragBand_, DynamicBandOffset::Range))
                ->endChangeGesture();
            rangeDragBand_ = -1;
        }
        endGainRingGesture();
        if (auditionHolding_) processor_.endAudition (auditionToken_);
        processor_.cancelAudition();
        if (analyzerAutoStarted_ &&
            processor_.getAnalyzerMode() == Analysis::SpectrumTapMode::Both)
            processor_.setAnalyzerMode (Analysis::SpectrumTapMode::Closed);
        setLookAndFeel (nullptr);
    }

    void setPremiumLayout (bool enabled)
    {
        if (premiumLayout_ == enabled) return;
        premiumLayout_ = enabled;
        look_.setPremium (enabled);
        resized(); sync(); syncAnalyzerText(); repaint();
    }
    bool usesPremiumDock() const noexcept
    {
        return premiumLayout_ && ! mobileHudMode() && getWidth() >= 320 && getHeight() >= 440;
    }

    int footerHeight() const noexcept
    {
        return getWidth() < 670 ? 48 : 44;
    }
    bool compactFooter() const noexcept { return getWidth() < 670; }
    bool mobileHudMode() const noexcept
    {
       #if JUCE_ANDROID || JUCE_IOS
        return true;
       #else
        return mobileHudForTesting_;
       #endif
    }
    bool bandHudVisible() const noexcept
    {
        return selected_ >= 0 && (! mobileHudMode() || mobileHudOpen_);
    }
    bool usesLandscapeBandStrip() const noexcept
    {
        return getWidth() >= 720 && getHeight() <= 420;
    }
    void resized() override
    {
        const int w = getWidth(), h = getHeight();
        const bool phone = w < 670;
        const bool narrow = w < 460;
        const bool dock = usesPremiumDock();
        const int foot = footerHeight();
        const int railHeight = dock ? 166 : 0;
        graph_ = { 0, 42, w, std::max (140, h - 42 - foot - railHeight) };
        premiumRail_ = dock ? juce::Rectangle<int> (0, graph_.getBottom(), w, railHeight)
                            : juce::Rectangle<int>();
        const int b = 32;
        undo_.setBounds (w > 620 ? 222 : 137, 5, b, b);
        redo_.setBounds (w > 620 ? 256 : 169, 5, b, b);
        compare_.setBounds (w > 620 ? 301 : 209, 5, 42, b);
        copy_.setBounds (w > 620 ? 350 : 254, 5, 50, b);
        // The canonical boot-eye logo occupies its own reserved upper-right
        // space; unlike the rejected Prism UI it cannot cover live controls.
        const int logoWidth = w < 670 ? 61 : 82;
        bootEyeBounds_ = { w - logoWidth - 8, 6, logoWidth, 28 };
        if (phone)
            preset_.setBounds (165, 5,
                               std::max (44, w - 165 - logoWidth - 17), b);
        else
            preset_.setBounds (std::max (405, w / 2 - 110), 5,
                               std::min (220, std::max (92,
                                   w - std::max (405, w / 2 - 110)
                                   - logoWidth - 30)), b);
        auto presetSlot = preset_.getBounds();
        const bool inlineArrows = presetSlot.getWidth() >= 168;
        presetPrevious_.setVisible (inlineArrows);
        presetNext_.setVisible (inlineArrows);
        if (inlineArrows)
        {
            presetPrevious_.setBounds (presetSlot.removeFromLeft (32));
            presetNext_.setBounds (presetSlot.removeFromRight (32));
            preset_.setBounds (presetSlot);
        }
        presetScrim_.setBounds (getLocalBounds());
        presetSheet_.setBounds (getLocalBounds().withSizeKeepingCentre (
            std::min (410, std::max (1, w - 20)), std::min (218, std::max (1, h - 12))));
        if (presetSheet_.isVisible()) presetSheet_.toFront (false);
        presetBrowser_.setBounds (getLocalBounds().reduced (6)
            .withSizeKeepingCentre (std::min (520, std::max (1, w - 12)),
                                    std::min (560, std::max (1, h - 12))));
        if (presetBrowser_.isVisible()) presetBrowser_.toFront (false);
        refreshPresetCaption();
        for (auto* secondary : { &undo_, &redo_, &compare_, &copy_ })
            secondary->setVisible (! phone);
        // One responsive command rail, including narrow portrait. Keep every
        // action one tap away and avoid stretching controls across desktop.
        // Keep desktop commands close; give the longer measured FFT mode
        // extra breathing room on portrait without sacrificing footer height.
        const int railWidth = std::min (std::max (0, w - 8), 580);
        const int railX = (w - railWidth) / 2;
        const int y = h - foot + 2;
        const std::array<int, 5> widths = phone
            ? std::array<int, 5> {{ 20, 32, 15, 16, 17 }}
            : std::array<int, 5> {{ 23, 32, 13, 16, 16 }};
        juce::TextButton* buttons[] = { &phase_, &analyzer_, &displayRange_, &autoGain_, &globalBypass_ };
        int x = railX, pct = 0;
        for (int i = 0; i < 5; ++i)
        {
            pct += widths[i];
            const int right = railX + railWidth * pct / 100;
            buttons[i]->setBounds (x, y, right - x, foot - 4);
            x = right;
        }
        syncAnalyzerText();
        syncFooterText();

        // Context controls are genuinely floating OVER the frequency display,
        // directly beneath the selected EQ nodes: NO permanent bottom sheet.
        // The canvas does not shrink when switching bands.
        // Adversarial visual pass: the manual uses a SMALL transient
        // contextual strip, never a large persistent parameter sheet.
        // Preserve 44px+ touch controls and a fully-visible 20px text box.
        const bool shortWide = usesLandscapeBandStrip();
        const bool compactMobile = mobileHudMode();
        const int controlWidth = std::min (
            compactMobile ? 304 : narrow ? 302 : ((phone || shortWide) ? 344 : 382), w - 18);
        // Preserve large dials whenever a collision-free placement exists.
        // Landscape can use the space beside a node instead of forcing
        // the three controls into a tiny vertical strip underneath it.
        const int preferredHeight = compactMobile ? 132 : shortWide ? 146 : h <= 420 ? 116 : 146;
        int controlHeight = preferredHeight;
        if (dock)
        {
            controlHeight = 146;
            const int total = dynamicExpanded_ && w >= 720 ? controlWidth + 8 + 306 : controlWidth;
            panel_ = { (w - total) / 2, premiumRail_.getY() + 10, controlWidth, controlHeight };
        }
        else
        {
        const int minX = 9, maxX = std::max (minX, w - controlWidth - 9);
        const int minY = graph_.getY() + 8;
        const int hudBottomInset = h <= 420 ? 8 : 29;
        const auto selectedPoint = selected_ < 0
            ? graph_.getCentre().toFloat() : nodePoint (selected_).toFloat();
        const auto clampX = [=] (int x) { return juce::jlimit (minX, maxX, x); };
        const int baseX = clampX (juce::roundToInt (selectedPoint.x) - controlWidth / 2);
        const bool reserveDynamicRoom = dynamicExpanded_ && phone && ! narrow;
        std::array<juce::Rectangle<int>, kMaxBands> protectedNodes {};
        int nodeCount = 0;
        for (int band = 0; band < kMaxBands; ++band)
        {
            if (! param (parameterIndex (band, BandParameterOffset::Enabled))->getBool()) continue;
            const auto p = nodePoint (band);
            protectedNodes[static_cast<std::size_t> (nodeCount++)] = { p.x - 24, p.y - 24, 48, 48 };
        }
        const auto tag = selected_ >= 0 ? selectedTagBounds (selected_) : juce::Rectangle<int>();
        double bestPenalty = std::numeric_limits<double>::infinity();
        juce::Rectangle<int> bestPanel { baseX, minY, controlWidth, preferredHeight };
        for (const int height : std::array<int, 4> {{ preferredHeight, 126, 116, 104 }})
        {
            if (height > preferredHeight || (compactMobile && height != preferredHeight)) continue;
            const int maxY = std::max (minY, graph_.getBottom() - height - hudBottomInset);
            const auto clampY = [=] (int y) { return juce::jlimit (minY, maxY, y); };
            const int below = clampY (juce::roundToInt (selectedPoint.y) + 49);
            const int above = clampY (juce::roundToInt (selectedPoint.y) - height - 49);
            std::array<int, 6 + 2 * kMaxBands> xs {};
            std::array<int, 11 + 2 * kMaxBands> ys {};
            int nx = 0, ny = 0;
            for (int x : { baseX, clampX (juce::roundToInt (selectedPoint.x) - controlWidth + 32),
                clampX (juce::roundToInt (selectedPoint.x) + 32), minX, maxX,
                clampX ((w - controlWidth) / 2) }) xs[static_cast<std::size_t> (nx++)] = x;
            for (int y : { below, above, clampY (below + 28), clampY (below - 28),
                clampY (above + 28), clampY (above - 28), maxY,
                clampY (maxY - 48), minY, clampY (tag.getBottom() + 3),
                clampY (tag.getY() - height - 3) }) ys[static_cast<std::size_t> (ny++)] = y;
            for (int i = 0; i < nodeCount; ++i)
            {
                const auto node = protectedNodes[static_cast<std::size_t> (i)];
                xs[static_cast<std::size_t> (nx++)] = clampX (node.getX() - controlWidth);
                xs[static_cast<std::size_t> (nx++)] = clampX (node.getRight());
                ys[static_cast<std::size_t> (ny++)] = clampY (node.getY() - height);
                ys[static_cast<std::size_t> (ny++)] = clampY (node.getBottom());
            }
            for (int iy = 0; iy < ny; ++iy)
                for (int ix = 0; ix < nx; ++ix)
                {
                    const int x = xs[static_cast<std::size_t> (ix)], y = ys[static_cast<std::size_t> (iy)];
                    const juce::Rectangle<int> candidate { x, y, controlWidth, height };
                    double cost = reserveDynamicRoom ? (maxY - y) * 2.5
                        : std::min (std::abs (y - below), std::abs (y - above) + 37) * 2.2;
                    cost += std::abs (candidate.getCentreX() - juce::roundToInt (selectedPoint.x)) * 0.12;
                    cost += (preferredHeight - height) * 250.0;
                    if (h <= 420 && ! shortWide && y < tag.getBottom()) cost += 20000.0;
                    if (! tag.isEmpty() && candidate.expanded (3).intersects (tag)) cost += 120000.0;
                    for (int i = 0; i < nodeCount; ++i)
                        if (candidate.intersects (protectedNodes[static_cast<std::size_t> (i)]))
                            cost += 500000.0;
                    if (cost < bestPenalty)
                    {
                        bestPenalty = cost;
                        bestPanel = candidate;
                        controlHeight = height;
                    }
                }
            if (height == preferredHeight && bestPenalty < 10000.0) break;
        }
        panel_ = bestPanel;
        // PASS 15: on roomy desktop the expanded Dynamic EQ is an integral
        // part of ONE floating control surface (main dials left, dynamics
        // right), not a remotely positioned, tall secondary sheet.
        // Keep the graph and selected tooltip authoritative when choosing
        // where the whole 804x180 card may sit.
        if (isWideUnifiedDynamics())
        {
            constexpr int spacing = 8, dynamicsWidth = 306;
            constexpr int unitedHeight = 172;
            const int unitedWidth = controlWidth + spacing + dynamicsWidth;
            const int leftMax = std::max (9, w - unitedWidth - 9);
            const int topMin = graph_.getY() + 8;
            const int topMax = std::max (topMin,
                graph_.getBottom() - unitedHeight - 8);
            const auto clipX = [=] (int x) {
                return juce::jlimit (9, leftMax, x);
            };
            const auto clipY = [=] (int y) {
                return juce::jlimit (topMin, topMax, y);
            };
            const std::array<int, 6> xs {{
                clipX (juce::roundToInt (selectedPoint.x) - unitedWidth / 2),
                clipX (juce::roundToInt (selectedPoint.x) - unitedWidth + 60),
                clipX (juce::roundToInt (selectedPoint.x) - 60),
                9, leftMax, clipX ((w - unitedWidth) / 2)
            }};
            const int desiredBelow = clipY (
                juce::roundToInt (selectedPoint.y) + 54);
            const int desiredAbove = clipY (
                juce::roundToInt (selectedPoint.y) - unitedHeight - 54);
            const std::array<int, 7> ys {{
                desiredBelow, desiredAbove, topMin, topMax,
                clipY (desiredBelow - 45), clipY (desiredAbove + 45),
                clipY ((topMin + topMax) / 2)
            }};
            double leastCost = std::numeric_limits<double>::infinity();
            juce::Rectangle<int> best { xs[0], ys[0],
                                         unitedWidth, unitedHeight };
            for (const int x : xs)
            {
                for (const int y : ys)
                {
                    const juce::Rectangle<int> candidate {
                        x, y, unitedWidth, unitedHeight
                    };
                    double cost = std::min (
                        std::abs (y - desiredBelow),
                        std::abs (y - desiredAbove) + 30) * 2.0;
                    cost += std::abs (candidate.getCentreX()
                                - juce::roundToInt (selectedPoint.x)) * 0.13;
                    for (int band = 0; band < kMaxBands; ++band)
                    {
                        if (! param (parameterIndex (band,
                              BandParameterOffset::Enabled))->getBool())
                            continue;
                        const auto point = nodePoint (band);
                        if (candidate.expanded (25).contains (point))
                            cost += band == selected_ ? 3000000.0 : 900000.0;
                    }
                    const auto tag = selectedTagBounds (selected_);
                    const auto crossing = candidate.expanded (3)
                        .getIntersection (tag);
                    if (! crossing.isEmpty())
                        cost += crossing.getWidth()
                              * crossing.getHeight() * 1200.0;
                    if (cost < leastCost)
                    {
                        leastCost = cost;
                        best = candidate;
                    }
                }
            }
            panel_ = { best.getX(), best.getY()
                + (unitedHeight - controlHeight) / 2,
                controlWidth, controlHeight };
        }
        } // floating rollback layout
        const int px = panel_.getX(), py = panel_.getY();
        if (phone || shortWide || compactMobile)
        {
            // One touch strip for portrait and short landscape. Keep all
            // six direct actions in the same order through orientation changes.
            const int usable = controlWidth - 8;
            const int base = std::min (44, usable / 6);
            const int extra = usable - 6 * base;
            const std::array<int, 6> widths = compactMobile
                ? std::array<int, 6> {{ base, base + extra, base, base, base, base }}
                : std::array<int, 6> {{ base, base + extra / 2, base + extra / 6,
                    base + extra / 6, base + extra / 6,
                    base + extra - extra / 2 - 3 * (extra / 6) }};
            juce::Component* buttons[] = {
                &bandPower_, &shape_, &dynamic_, &soloHold_, &advanced_, &closeBand_
            };
            int x = px + 4;
            for (std::size_t i = 0; i < widths.size(); ++i)
            {
                buttons[i]->setBounds (x, py + 3, widths[i], 44);
                x += widths[i];
            }
        }
        else
        {
            // Compact desktop strip, retaining all eight original actions.
            bandPower_.setBounds (px + 4, py + 7, 28, 30);
            shape_.setBounds (px + 34, py + 7, 62, 30);
            slope_.setBounds (px + 98, py + 7, 72, 30);
            placement_.setBounds (px + 172, py + 7, 53, 30);
            dynamic_.setBounds (px + 227, py + 7, 47, 30);
            soloHold_.setBounds (px + 276, py + 7, 38, 30);
            advanced_.setBounds (px + 316, py + 7, 34, 30);
            closeBand_.setBounds (px + 352, py + 7, 26, 30);
            dynamic_.setVisible (bandHudVisible());
        }
        const bool touchStrip = phone || shortWide || compactMobile;
        const int sliderY = py + (touchStrip ? 49 : dock ? 45 : 43);
        // Compact centred cluster: independent hit rectangles and editable
        // readouts, rather than stretching the three dials across the toolbar.
        constexpr int dialGap = 4;
        const int cw = std::max (1, std::min (88, (controlWidth - 18 - 2 * dialGap) / 3));
        const int clusterWidth = 3 * cw + 2 * dialGap;
        const int clusterX = px + (controlWidth - clusterWidth) / 2;
        const int sliderHeight = controlHeight - (touchStrip ? 53 : dock ? 49 : 47);
        const int readoutWidth = std::max (1, cw - 4);
        for (auto* dial : std::array<juce::Slider*, 3> {{ &freq_, &gain_, &q_ }})
        {
            // Moving the contextual surface with a node should never rebuild
            // the editable readout or disturb its active keyboard focus.
            dial->getProperties().set (juce::Identifier ("apexUniformDial"), compactMobile);
            if (dial->getTextBoxWidth() != readoutWidth)
                dial->setTextBoxStyle (juce::Slider::TextBoxBelow, false, readoutWidth, 21);
        }
        freq_.setBounds (clusterX, sliderY, cw, sliderHeight);
        gain_.setBounds (clusterX + cw + dialGap, sliderY, cw, sliderHeight);
        q_.setBounds (clusterX + 2 * (cw + dialGap), sliderY, cw, sliderHeight);
        soloHold_.toFront (false);
        layoutDynamicControls();
        if (presetBrowser_.isVisible()) presetBrowser_.toFront (false);
        curveDirty_ = true;
    }

    void paint (juce::Graphics& g) override
    {
        drawCachedStaticCanvas (g, g.getInternalContext().getPhysicalPixelScaleFactor());
        drawSpectrum (g);
        if (! detectorGraphMode_) drawSpectralActivity (g);
        if (curveDirty_)
            rebuildResponse();
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto& settings = cachedBands_[static_cast<std::size_t> (band)];
            if (! settings.enabled || settings.bypassed)
                continue;
            const auto colour = bandColour (band);
            g.setColour (colour.withAlpha (0.07f));
            g.fillPath (bandAreas_[static_cast<std::size_t> (band)]);
            g.setColour (colour.withAlpha (0.34f));
            g.strokePath (bandCurves_[static_cast<std::size_t> (band)],
                          juce::PathStrokeType (1.2f));
        }
        g.setColour (juce::Colour (0xffffbb67).withAlpha (0.19f));
        g.strokePath (response_, juce::PathStrokeType (5.0f,
            juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (responseCurveColour());
        g.strokePath (response_, juce::PathStrokeType (2.0f,
            juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        // Official workflow: a subtle EQ response preview appears on hover,
        // dashed if another band is selected (then a single tap deselects).
        if (hover_.has_value() && dragBand_ < 0 && hitBand (*hover_) < 0)
        {
            juce::Path preview, dashed;
            const float baseline = dbToY (0.0);
            const float extent = baseline - hover_->y;
            const float centreX = hover_->x;
            for (int step = 0; step <= 70; ++step)
            {
                const float x = std::max (0.0f, centreX - getWidth() * 0.17f)
                    + step * (getWidth() * 0.34f / 70.0f);
                const float scale = (x - centreX) / (getWidth() * 0.049f);
                const float y = baseline - extent * std::exp (-0.5f * scale * scale);
                if (step == 0) preview.startNewSubPath (x, y);
                else preview.lineTo (x, y);
            }
            g.setColour (juce::Colour (0xffffd8a1).withAlpha (0.45f));
            if (selected_ >= 0)
            {
                const float pattern[] = { 4.0f, 5.0f };
                juce::PathStrokeType (1.3f).createDashedStroke (
                    dashed, preview, pattern, 2);
                g.strokePath (dashed, juce::PathStrokeType (1.3f));
            }
            else
                g.strokePath (preview, juce::PathStrokeType (1.3f));
        }

        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto& s = cachedBands_[static_cast<std::size_t> (band)];
            if (! s.enabled) continue;
            const auto pt = nodePoint (band);
            const bool primary = band == selected_;
            const bool linked = selectedMask_[static_cast<std::size_t> (band)];
            const float nodeRadius = primary ? 9.5f : 8.0f;
            const float rimRadius = primary ? 12.0f : 10.5f;
            const auto colour = s.bypassed ? juce::Colour (0xff687083) : bandColour (band);
            const juce::Rectangle<float> bezel (pt.x - rimRadius, pt.y - rimRadius,
                                                2.0f * rimRadius, 2.0f * rimRadius);
            // Selected and linked markers get a restrained, local halo.
            // Even at 15px radius the drawing fits the existing 22/24px hit envelope.
            if (linked && ! s.bypassed)
            {
                g.setColour (colour.withAlpha (primary ? 0.14f : 0.08f));
                g.fillEllipse (bezel.expanded (2.0f));
            }
            g.setColour (juce::Colour (0xff09070b).withAlpha (0.98f));
            g.fillEllipse (bezel);
            juce::ColourGradient nodeRim (
                primary && ! s.bypassed ? juce::Colour (0xffffe3af) : colour.brighter (0.4f),
                bezel.getTopLeft(), colour.darker (0.5f), bezel.getBottomRight(), false);
            nodeRim.addColour (0.52, colour);
            g.setGradientFill (nodeRim);
            g.drawEllipse (bezel.reduced (0.8f), 1.5f);
            const auto face = juce::Rectangle<float> (pt.x - nodeRadius, pt.y - nodeRadius,
                                                        nodeRadius * 2, nodeRadius * 2);
            // A miniature polished jewel, with the same band identity and
            // unchanged hit geometry as the original flat dot.
            juce::ColourGradient jewel (colour.brighter (0.55f),
                face.getTopLeft(), colour.darker (0.75f), face.getBottomRight(), false);
            jewel.addColour (0.26, colour.brighter (0.20f));
            jewel.addColour (0.58, colour.darker (0.30f));
            jewel.addColour (0.83, colour);
            g.setGradientFill (jewel);
            g.fillEllipse (face);
            const auto glint = face.reduced (nodeRadius * 0.48f)
                .translated (-nodeRadius * 0.17f, -nodeRadius * 0.28f);
            g.setGradientFill (juce::ColourGradient (
                juce::Colours::white.withAlpha (0.46f), glint.getTopLeft(),
                juce::Colours::white.withAlpha (0.0f), glint.getBottomRight(), false));
            g.fillEllipse (glint);
            g.setColour (colour.brighter (0.45f).withAlpha (0.92f));
            g.drawEllipse (face.reduced (0.5f), 0.8f);
            g.setColour (juce::Colour (0xff09070b));
            g.drawEllipse (face.expanded (1.0f), 1.0f);
            g.setColour (band == selected_ && ! s.bypassed
                ? juce::Colour (0xffffd8a1) : colour.brighter (0.35f).withAlpha (0.85f));
            g.drawEllipse (bezel.reduced (0.8f), 0.65f);
            if (param (dynamicParameterIndex (
                    band, DynamicBandOffset::Enable))->getBool()
                && ! s.bypassed)
            {
                const float hostedRange = param (
                    dynamicParameterIndex (band, DynamicBandOffset::Range))
                        ->getUnitsValue();
                const float maxRange = std::abs (hostedRange);
                // Outer range arc is tied to the REAL hosted parameter.
                // A second, thinner arc represents the last coherent
                // audio-thread ResponseFrame gain, never a fake meter.
                const float maxAngle = juce::MathConstants<float>::pi
                                       * 2.0f * std::clamp (
                                           maxRange / 24.0f, 0.0f, 1.0f);
                if (maxAngle > 0.003f)
                {
                    juce::Path rangeArc;
                    const float startAngle =
                        juce::MathConstants<float>::pi * 0.25f;
                    rangeArc.addCentredArc (static_cast<float> (pt.x),
                        static_cast<float> (pt.y), 17.0f, 17.0f, 0.0f,
                        startAngle, startAngle + maxAngle, true);
                    // Shared visual sign semantics: red for downward
                    // compression (positive legacy HOST range), magenta
                    // for upward expansion (negative legacy HOST range).
                    // The user's manual display sign is its inverse.
                    g.setColour ((hostedRange > 0.0f
                        ? juce::Colour (0xfff45c75)
                        : juce::Colour (0xffff1678)).withAlpha (0.77f));
                    g.strokePath (rangeArc, juce::PathStrokeType (2.2f));
                }
                if (dynamicMeterValid_
                    && (lastDynamicActiveMask_ & (1u << band)) != 0)
                {
                    const float measuredDb = dynamicGainDbDisplay_[
                        static_cast<std::size_t> (band)];
                    const float gr = std::abs (measuredDb);
                    if (gr >= 0.1f)
                    {
                        juce::Path actualArc;
                        const float radians = juce::MathConstants<float>::pi
                            * 2.0f * std::clamp (gr / 24.0f, 0.0f, 1.0f);
                        const float start =
                            juce::MathConstants<float>::pi * 0.25f;
                        actualArc.addCentredArc (
                            static_cast<float> (pt.x),
                            static_cast<float> (pt.y), 21.0f, 21.0f, 0.0f,
                            start, start + radians, true);
                        g.setColour (measuredDb < 0.0f
                            ? juce::Colour (0xffee8e65)
                            : juce::Colour (0xff78d5af));
                        g.strokePath (actualArc, juce::PathStrokeType (2.7f));
                    }
                }
            }
            if (selectedMask_[static_cast<std::size_t> (band)])
            {
                // Multiple selected bands remain visibly linked while only
                // the primary band gets the detailed value tooltip.
                g.setColour (juce::Colour (0xffffd8a1).withAlpha (
                    band == selected_ ? 0.90f : 0.54f));
                g.drawEllipse (bezel.reduced (0.8f), 1.0f);
            }
            if (band == selected_ && (! mobileHudMode() || ! bandHudVisible())
                && (! usesPremiumDock() || dragBand_ >= 0 || (dynamicExpanded_ && getWidth() < 720)))
            {
                g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
                auto label = juce::String (s.frequencyHz, 0) + " Hz   "
                    + juce::String (s.gainDb, 2) + " dB   Q "
                    + juce::String (s.q, 2);
                if (dynamicMeterValid_
                    && (lastDynamicActiveMask_ & (1u << band)) != 0)
                    label += "   DYN "
                        + juce::String (dynamicGainDbDisplay_[
                            static_cast<std::size_t> (band)], 1) + " dB";
                // Long signed DYN readouts previously squeezed into 214px,
                // obscuring gain/Q values. Use a responsive measured-data tag
                // without cutting off the audio-derived dynamic gain number.
                const auto tag = selectedTagBounds (band);
                g.setColour (juce::Colour (0xff1b141e));
                g.fillRoundedRectangle (tag.toFloat(), 8.0f);
                g.setColour (juce::Colour (0xffff1678).withAlpha (0.18f));
                g.drawRoundedRectangle (tag.toFloat().reduced (0.5f), 8.0f, 0.7f);
                g.setColour (juce::Colours::white);
                g.drawFittedText (label, tag.reduced (4, 1),
                                  juce::Justification::centred, 1);
            }
        }

        // PASS 13 visual critic: this explains the origin of plotted data.
        // PRE/POST are measured audio, unlike the warm gold DSP transfer
        // function. Rendering it after the curves keeps the caption legible.
        if (detectorGraphMode_) drawDetectorGraph (g);
        else drawSpectrumLegend (g);

        // Touchscreen-friendly group selection: explicitly opt in via MORE.
        // The badge communicates that node taps LINK/UNLINK rather than
        // editing frequency/gain. Linked nodes can still be dragged as a group.
        if (touchMultiSelectMode_ && ! detectorGraphMode_)
        {
            const auto badge = juce::Rectangle<int> (
                graph_.getX() + 12, graph_.getY() + 29,
                std::min (graph_.getWidth() - 24, 277), 23);
            g.setColour (juce::Colour (0xff272f31).withAlpha (0.96f));
            g.fillRoundedRectangle (badge.toFloat(), 5.0f);
            g.setColour (juce::Colour (0xff83d9b7));
            g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
            g.drawFittedText ("TOUCH LINK ON  |  TAP NODES / DRAG GROUP",
                badge.reduced (7, 1), juce::Justification::centredLeft, 1);
        }

        if (usesPremiumDock())
        {
            // A separate work surface: no contextual control covers the FFT.
            g.setColour (juce::Colour (0xff120d15));
            g.fillRect (premiumRail_);
            g.setColour (juce::Colour (0xff332332));
            g.drawHorizontalLine (premiumRail_.getY(), 0.0f, static_cast<float> (getWidth()));
            if (selected_ < 0)
            {
                g.setFont (juce::FontOptions (14.0f));
                g.setColour (juce::Colour (0xffa6adbc));
                g.drawFittedText ("Select or create a band to edit", premiumRail_.reduced (16),
                                  juce::Justification::centred, 1);
            }
        }
        // Optional expanded dynamics, only while explicitly requested.
        // Never occupies permanent graph height or changes filter response
        // coordinates. The four editable rows bind directly to the DSP.
        if (! detectorGraphMode_ && dynamicExpanded_ && selected_ >= 0)
        {
            const bool unified = isWideUnifiedDynamics()
                && ! unifiedDynamicBounds_.isEmpty();
            const auto background = unified ? unifiedDynamicBounds_
                                            : dynamicPanel_;
            if (! usesPremiumDock())
            {
            // One translucent paint pass, no stacked shadow that would
            // increase effective opacity. Controls remain fully opaque.
            paintFloatingSurface (g, background.toFloat(), false);
            } // no card chrome in premium dock
            if (unified)
            {
                // The band and dynamic controls share a single container:
                // separator is decorative, not a detached second card.
                const int seamX = panel_.getRight() + 4;
                g.setColour (juce::Colour (0xff584050).withAlpha (0.68f));
                g.drawVerticalLine (seamX,
                    static_cast<float> (background.getY() + 13),
                    static_cast<float> (background.getBottom() - 13));
                g.setColour (bandColour (selected_).withAlpha (0.90f));
                g.fillRoundedRectangle (
                    static_cast<float> (background.getX() + 10),
                    static_cast<float> (background.getY() + 6),
                    static_cast<float> (panel_.getWidth() - 20),
                    2.0f, 1.0f);
            }
            g.setColour (juce::Colour (0xffffbb67));
            g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
            const bool compactKeyHeader = dynamicPanel_.getWidth() < 330;
            const int titleWidth = compactKeyHeader ? 40 : 112;
            g.drawText (compactKeyHeader ? "DYN" : "DYNAMIC EQ", dynamicPanel_.getX() + 10,
                        dynamicPanel_.getY() + 5, titleWidth, 22,
                        juce::Justification::centredLeft);
            // Display actual DSP gain sampled from the lock-free ResponseCore.
            // This is a signed number because APEX supports upward as well
            // as downward dynamics; never label synthetic values as GR.
            const auto db = dynamicGainDbDisplay_[
                static_cast<std::size_t> (selected_)];
            const auto metering = dynamicMeterValid_
                && (lastDynamicActiveMask_ & (1u << selected_)) != 0;
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.setColour (juce::Colour (0xfff2f4fa));
            const auto readout = metering
                ? juce::String (db >= 0.0f ? "+" : "")
                    + juce::String (db, 1) + " dB"
                : juce::String ("— dB");
            const int readoutLeft = dynamicPanel_.getX() + 10 + titleWidth;
            g.drawFittedText (readout, readoutLeft,
                dynamicPanel_.getY() + 6, std::max (1, keyHold_.getX() - readoutLeft - 4), 22,
                juce::Justification::centredRight, 1);
        }

        // Small unobtrusive header — *not* the old Prism blue toolbar.
        g.setGradientFill (juce::ColourGradient (
            juce::Colour (0xff1b141e), 0.0f, 0.0f,
            juce::Colour (0xff0b080d), 0.0f, 42.0f, false));
        g.fillRect (0, 0, getWidth(), 42);
        // A restrained magenta brand hairline; no extra height or hit targets.
        g.setGradientFill (juce::ColourGradient (
            juce::Colour (0xffff1678).withAlpha (0.68f), 12.0f, 39.0f,
            juce::Colour (0xffff1678).withAlpha (0.0f), 88.0f, 39.0f, false));
        g.fillRect (12.0f, 38.0f, 76.0f, 1.0f);
        g.setColour (juce::Colour (0xff332332));
        g.drawHorizontalLine (41, 0.0f, static_cast<float> (getWidth()));
        g.setColour (juce::Colour (0xffffbb67));
        g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
        g.drawFittedText ("APEX", 12, 6, 87, 29,
                          juce::Justification::centredLeft, 1);
        g.setColour (juce::Colour (0xffa6adbc));
        g.setFont (juce::FontOptions (13.5f));
        g.drawFittedText ("EQ", 94, 9, 43, 25,
                          juce::Justification::centredLeft, 1);
        // The SAME unanimated eye rendered by the APEX boot-up screen.
        // No invented replacement logo and no bitmap copy.
        APEX::Branding::EvoEyeStamp::paint (
            g, bootEyeBounds_.toFloat());

        // In narrow portraits and low-height landscape host windows there
        // isn't space for BOTH editing cards at once. Show the requested
        // dynamics controls alone and restore FREQ/GAIN/Q when closed.
        if (! detectorGraphMode_ && bandHudVisible() && ! hideBandHudForDynamics()
            && ! isWideUnifiedDynamics() && ! usesPremiumDock())
        {
            paintFloatingSurface (g, panel_.toFloat(), true);
        }

        const int footerY = getHeight() - footerHeight();
        g.setGradientFill (juce::ColourGradient (
            juce::Colour (0xff1c111b), 0.0f, static_cast<float> (footerY),
            juce::Colour (0xff0b080d), 0.0f, static_cast<float> (getHeight()), false));
        g.fillRect (0, footerY, getWidth(), getHeight() - footerY);
        g.setColour (juce::Colour (0xff332332));
        g.drawHorizontalLine (footerY, 0.0f,
                              static_cast<float> (getWidth()));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (detectorGraphMode_)
        {
            if (graph_.contains (e.getPosition()) && ! e.mods.isPopupMenu())
            {
                grabKeyboardFocus();
                beginDetectorGraphPointer (e.position);
            }
            return;
        }
        pendingCurveCreate_ = false;
        touchPendingBand_ = -1;
        rangeDragBand_ = -1;
        hover_.reset();
        if (! graph_.contains (e.getPosition())
            || (bandHudVisible() && ! hideBandHudForDynamics() && panel_.contains (e.getPosition()))
            || (isWideUnifiedDynamics()
                && unifiedDynamicBounds_.contains (e.getPosition())))
            return;
        dragBand_ = hitBand (e.position);
        // Keep the keyboard command target on the graph. Do not steal it
        // from active text boxes while they are being typed into.
        grabKeyboardFocus();
        if (e.mods.isPopupMenu())
        {
            openGraphContext (dragBand_);
            dragBand_ = -1;
            return;
        }
        if (dragBand_ >= 0)
        {
            if (e.mods.isCtrlDown() || e.mods.isCommandDown())
            {
                // Pro-Q desktop workflow: Ctrl/Cmd-click an existing handle
                // toggles membership in the grouped selection, while
                // Ctrl/Cmd-click the background creates a new band.
                toggleSelectedBand (dragBand_);
                dragBand_ = -1;
                return;
            }
            if (e.mods.isAltDown())
            {
                toggleParameter (parameterIndex (dragBand_,
                    BandParameterOffset::Bypass));
                select (dragBand_);
                dragBand_ = -1;
                return;
            }
            const auto ringCentre = nodePoint (dragBand_).toFloat();
            const auto radius = e.position.getDistanceFrom (ringCentre);
            if (radius >= 13.0f && radius <= 24.0f
                && param (dynamicParameterIndex (
                    dragBand_, DynamicBandOffset::Enable))->getBool())
            {
                const int band = dragBand_;
                const bool keepGroup = selectedMask_[
                    static_cast<std::size_t> (band)] && selectedCount() > 1;
                select (band, keepGroup);
                rangeDragBand_ = band;
                rangeDragOriginY_ = e.position.y;
                auto* range = param (dynamicParameterIndex (
                    band, DynamicBandOffset::Range));
                rangeDragStartDb_ = range->getUnitsValue();
                range->beginChangeGesture();
                dragBand_ = -1;
                return;
            }
            if (touchMultiSelectMode_)
            {
                // Defer a touch tap until mouseUp, so a swipe can still begin
                // a proper host automation gesture and move the whole group.
                // This also avoids changing the band selection on pointer-down.
                touchPendingBand_ = dragBand_;
                touchPendingOrigin_ = e.position;
                dragBand_ = -1;
                return;
            }
            const bool keepGroup = selectedMask_[
                static_cast<std::size_t> (dragBand_)] && selectedCount() > 1;
            if (! mobileHudMode() || selected_ != dragBand_)
                select (dragBand_, keepGroup);
            beginNodeGesture (dragBand_, e.position);
            return;
        }

        const bool forceCreate = e.mods.isCtrlDown()
                              || e.mods.isCommandDown();
        // Blank-canvas touch is intentionally inert in LINK mode. Otherwise
        // an accidental touch while grouping inserts a new EQ band.
        if (touchMultiSelectMode_ && ! forceCreate)
            return;
        // Manual p.9: one click deselects while other bands are selected;
        // Ctrl-click adds immediately; dragging the yellow response creates
        // a band regardless of selected state.
        if (selected_ >= 0 && ! forceCreate)
        {
            pendingCurveCreate_ = nearResultCurve (e.position);
            pendingOrigin_ = e.position;
            pendingDynamic_ = e.mods.isAltDown();
            pendingSpectral_ = pendingDynamic_ && e.mods.isShiftDown();
            select (-1);
            return;
        }
        // On touch, an empty-grid tap must not create a node. A drag from
        // the result curve or an explicit double tap still creates one.
        if (mobileHudMode() && ! forceCreate)
        {
            pendingCurveCreate_ = nearResultCurve (e.position);
            pendingOrigin_ = e.position;
            pendingDynamic_ = e.mods.isAltDown();
            pendingSpectral_ = pendingDynamic_ && e.mods.isShiftDown();
            return;
        }
        // Desktop mouse click retains its original creation behavior.
        createBand (e.position, e.mods.isAltDown(),
                    e.mods.isAltDown() && e.mods.isShiftDown());
        if (selected_ >= 0)
        {
            beginNodeGesture (selected_, e.position);
            createdDuringGesture_ = true;
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (! detectorGraphMode_ && graph_.contains (e.getPosition())
            && (! bandHudVisible() || ! panel_.contains (e.getPosition()))
            && hitBand (e.position) < 0)
            hover_ = e.position;
        else
            hover_.reset();
        repaint();
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        hover_.reset();
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (detectorGraphMode_)
        {
            dragDetectorGraphPointer (e.position.x, e.mods.isShiftDown());
            return;
        }
        if (touchPendingBand_ >= 0)
        {
            if (e.position.getDistanceFrom (touchPendingOrigin_) < 7.0f)
                return;
            const int band = touchPendingBand_;
            const auto origin = touchPendingOrigin_;
            touchPendingBand_ = -1;
            // An unlinked band joins before dragging; an already linked
            // band remains linked. Do not toggle membership on swipe.
            select (band, true);
            beginNodeGesture (band, origin);
        }
        if (rangeDragBand_ >= 0)
        {
            // Up/down on the OUTER dynamic ring changes its signed range
            // in decibels with host automation, never frequency or gain.
            const float multiplier = e.mods.isShiftDown() ? 0.035f : 0.15f;
            setUnits (dynamicParameterIndex (
                rangeDragBand_, DynamicBandOffset::Range),
                rangeDragStartDb_
                    + (rangeDragOriginY_ - e.position.y) * multiplier);
            repaint();
            return;
        }
        if (pendingCurveCreate_)
        {
            if (e.position.getDistanceFrom (pendingOrigin_) < 7.0f)
                return;
            pendingCurveCreate_ = false;
            createBand (pendingOrigin_, pendingDynamic_, pendingSpectral_);
            if (selected_ < 0) return;
            beginNodeGesture (selected_, pendingOrigin_);
            createdDuringGesture_ = true;
        }
        if (dragBand_ < 0) return;
        auto pt = e.position;
        if (e.mods.isShiftDown() && ! createdDuringGesture_)
        {
            pt.x = dragOrigin_.x + (pt.x - dragOrigin_.x) * 0.15f;
            pt.y = dragOrigin_.y + (pt.y - dragOrigin_.y) * 0.15f;
        }
        if (e.mods.isAltDown() && ! createdDuringGesture_)
        {
            const float dx = std::abs (pt.x - dragOrigin_.x);
            const float dy = std::abs (pt.y - dragOrigin_.y);
            if (dx > dy) pt.y = dragOrigin_.y;
            else pt.x = dragOrigin_.x;
        }
        const float newHz = static_cast<float> (xToHz (pt.x));
        const float newGain = static_cast<float> (yToDb (pt.y));
        const double frequencyRatio = newHz
            / std::max (20.0f, dragStartHz_);
        const float gainDelta = newGain - dragStartGain_;
        // Use a frequency RATIO, not an additive Hz offset. Selected bands
        // shift by equivalent musical octaves while preserving intervals.
        // Gain moves by equal dB offsets. Each hosted parameter receives an
        // independent, balanced automation gesture.
        for (int band = 0; band < kMaxBands; ++band)
        {
            if (! gestureMask_[static_cast<std::size_t> (band)])
                continue;
            setUnits (parameterIndex (band, BandParameterOffset::Frequency),
                static_cast<float> (std::clamp (
                    groupStartHz_[static_cast<std::size_t> (band)]
                        * frequencyRatio, 20.0, 30000.0)));
            setUnits (parameterIndex (band, BandParameterOffset::Gain),
                groupStartGain_[static_cast<std::size_t> (band)]
                    + gainDelta);
        }
        curveDirty_ = true;
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (detectorGraphMode_)
        {
            finishDetectorGraphPointer();
            return;
        }
        if (touchPendingBand_ >= 0)
        {
            const int band = touchPendingBand_;
            touchPendingBand_ = -1;
            toggleSelectedBand (band);
            // No DSP parameter gesture or undo entry for selection only.
            return;
        }
        if (rangeDragBand_ >= 0)
        {
            param (dynamicParameterIndex (
                rangeDragBand_, DynamicBandOffset::Range))
                ->endChangeGesture();
            rangeDragBand_ = -1;
            commitHistory();
        }
        pendingCurveCreate_ = false;
        if (dragBand_ >= 0) finishGestures();
        dragBand_ = -1;
        createdDuringGesture_ = false;
        sync();
        // A touch HUD is parked at its opening position. Releasing a node
        // must not make the panel jump or obscure the next intended tap.
        if (! mobileHudMode()) resized();
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (detectorGraphMode_ || touchMultiSelectMode_) return; // explicit modes do not add nodes
        if (! graph_.contains (e.getPosition())
            || (bandHudVisible() && ! hideBandHudForDynamics() && panel_.contains (e.getPosition()))
            || (isWideUnifiedDynamics()
                && unifiedDynamicBounds_.contains (e.getPosition())))
            return;
        pendingCurveCreate_ = false;
        const int band = hitBand (e.position);
        if (band >= 0)
        {
            select (band);
            if (mobileHudMode())
            {
                mobileHudOpen_ = true;
                resized();
                sync(); repaint();
            }
            return;
        }
        createBand (e.position, e.mods.isAltDown(),
                    e.mods.isAltDown() && e.mods.isShiftDown());
    }

    void mouseWheelMove (const juce::MouseEvent& event,
                         const juce::MouseWheelDetails& wheel) override
    {
        if (detectorGraphMode_) return;
        const int band = hitBand (event.position);
        if (band < 0 || std::abs (wheel.deltaY) < 1.0e-6f) return;
        const bool fine = event.mods.isShiftDown();
        if (event.mods.isAltDown())
        {
            // Official manual: Alt-wheel adjusts the hosted dynamic range;
            // Alt+Ctrl/Cmd reversely links gain and range (musical trade-off).
            // Unlike static wheel/Q, this always operates in actual dB
            // units, independent of log-scaled hosted parameter widths.
            const bool tradeGain = event.mods.isCtrlDown()
                                   || event.mods.isCommandDown();
            const bool grouped = selectedCount() > 1
                && selectedMask_[static_cast<std::size_t> (band)];
            const float amountDb = wheel.deltaY * (fine ? 0.35f : 2.0f);
            for (int b = 0; b < kMaxBands; ++b)
            {
                if (grouped ? ! selectedMask_[static_cast<std::size_t> (b)]
                            : b != band)
                    continue;
                if (! supportsDynamicShape (param (parameterIndex (
                        b, BandParameterOffset::Shape))->getChoiceIndex()))
                    continue;
                auto* range = param (dynamicParameterIndex (
                    b, DynamicBandOffset::Range));
                auto* enabled = param (dynamicParameterIndex (
                    b, DynamicBandOffset::Enable));
                auto* gain = param (parameterIndex (
                    b, BandParameterOffset::Gain));
                range->beginChangeGesture();
                if (tradeGain) gain->beginChangeGesture();
                const auto targetRange =
                    range->getUnitsValue() + amountDb;
                range->setValueNotifyingHost (
                    range->toNormalised (targetRange));
                // Range defaults to zero (static). Enabling dynamics only
                // after a NONZERO adjustment never changes static bands
                // unexpectedly when moving the cursor over them.
                if (! enabled->getBool()
                    && std::abs (range->getUnitsValue()) > 0.001f)
                {
                    // A newly created dynamic band uses its own bandpass
                    // detector by default, matching the expected Band key.
                    // Existing saved-session detector modes remain intact.
                    setUnits (dynamicFilterParameterIndex (b), 1.0f);
                    enabled->beginChangeGesture();
                    enabled->setValueNotifyingHost (1.0f);
                    enabled->endChangeGesture();
                }
                else if (enabled->getBool()
                         && std::abs (range->getUnitsValue()) <= 0.001f)
                {
                    enabled->beginChangeGesture();
                    enabled->setValueNotifyingHost (0.0f);
                    enabled->endChangeGesture();
                }
                if (tradeGain)
                {
                    gain->setValueNotifyingHost (
                        gain->toNormalised (gain->getUnitsValue()
                                            - amountDb));
                    gain->endChangeGesture();
                }
                range->endChangeGesture();
            }
            if (selected_ < 0 || ! grouped)
                select (band);
            commitHistory();
            curveDirty_ = true;
            sync();
            repaint();
            return;
        }
        const int idx = parameterIndex (band,
            (event.mods.isCtrlDown() || event.mods.isCommandDown())
                ? BandParameterOffset::Gain : BandParameterOffset::Q);
        auto* p = param (idx);
        p->beginChangeGesture();
        p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f,
            p->getValue() + wheel.deltaY
              * (fine ? 0.012f : 0.055f)));
        p->endChangeGesture();
        select (band);
        commitHistory();
        curveDirty_ = true;
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        const auto modifiers = key.getModifiers();
        const bool command = modifiers.isCtrlDown()
                          || modifiers.isCommandDown();
        const int code = key.getKeyCode();
        if (presetSheet_.isVisible()) return presetSheet_.keyPressed (key);
        if (presetBrowser_.isVisible())
        {
            if (code == juce::KeyPress::escapeKey) closePresetBrowser();
            else if (code == '[') presetBrowser_.step (-1);
            else if (code == ']') presetBrowser_.step (1);
            return true;
        }
        if (command && (code == 'z' || code == 'Z'))
        {
            historyStep (modifiers.isShiftDown() ? 1 : -1);
            return true;
        }
        if (command && (code == 'y' || code == 'Y'))
        {
            historyStep (1);
            return true;
        }
        if (detectorGraphMode_)
        {
            if (code == juce::KeyPress::escapeKey) invalidateDetectorMenu();
            return true; // no static node nudges/deletes in detector mode
        }
        if (code == juce::KeyPress::escapeKey)
        {
            // ESC must leave no hidden linked group or sticky DYN controls.
            if (touchMultiSelectMode_)
                setTouchMultiSelectMode (false);
            select (-1);
            return true;
        }
        if (selected_ < 0 || command || modifiers.isAltDown())
            return false;
        if (code == juce::KeyPress::deleteKey
            || code == juce::KeyPress::backspaceKey)
        {
            deleteSelectedBands();
            return true;
        }
        if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey
            || code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
        {
            nudgeSelectedBands (code, modifiers.isShiftDown());
            return true;
        }
        return false;
    }

    float measuredDynamicDbForTesting (int band) const noexcept
    {
        return band >= 0 && band < kMaxBands && dynamicMeterValid_
            ? dynamicGainDbDisplay_[static_cast<std::size_t> (band)]
            : 0.0f;
    }
    bool hasMeasuredDynamicFrameForTesting (int band) const noexcept
    {
        return dynamicMeterValid_ && band >= 0 && band < kMaxBands
            && (lastDynamicActiveMask_ & (1u << band)) != 0;
    }
    void refreshMeasuredDynamicsForTesting() { updateMeasuredDynamics(); }

    // Native mouse event injection for CI adversarial gesture tests.
    // Production callbacks are invoked, rather than simulating parameters.
    void injectGraphPointerForTesting (juce::Point<float> pt, int action,
                                       juce::ModifierKeys modifiers = {})
    {
        auto* mouse = juce::Desktop::getInstance().getMouseSource (0);
        if (mouse == nullptr)
        {
            addToDesktop (0);
            mouse = juce::Desktop::getInstance().getMouseSource (0);
        }
        if (mouse == nullptr) return;
        const auto now = juce::Time::getCurrentTime();
        const juce::MouseEvent event (
            *mouse, pt, modifiers, 1.0f,
            0.0f, 0.0f, 0.0f, 0.0f, this, this,
            now, pt, now, action == 3 ? 2 : 1, action == 1);
        if (action == 0) mouseDown (event);
        if (action == 1) mouseDrag (event);
        if (action == 2) mouseUp (event);
        if (action == 3) mouseDoubleClick (event);
    }

    void injectGraphWheelForTesting (juce::Point<float> pt, float deltaY,
                                      juce::ModifierKeys modifiers)
    {
        auto* mouse = juce::Desktop::getInstance().getMouseSource (0);
        if (mouse == nullptr) return;
        const auto now = juce::Time::getCurrentTime();
        const juce::MouseEvent event (
            *mouse, pt, modifiers, 1.0f,
            0.0f, 0.0f, 0.0f, 0.0f, this, this,
            now, pt, now, 1, false);
        juce::MouseWheelDetails wheel;
        wheel.deltaY = deltaY;
        mouseWheelMove (event, wheel);
    }

    // Exact native-offscreen snapshot test (not a generated concept image).
    void setMobileHudForTesting (bool enabled)
    {
        mobileHudForTesting_ = enabled;
        mobileHudOpen_ = false;
        resized();
    }
    bool bandHudVisibleForTesting() const noexcept { return bandHudVisible(); }
    void closeBandHudForTesting() { select (-1); }
    int selectedBandForTesting() const noexcept { return selected_; }
    int selectedBandCountForTesting() const noexcept { return selectedCount(); }
    bool isBandSelectedForTesting (int band) const noexcept
    {
        return band >= 0 && band < kMaxBands
            && selectedMask_[static_cast<std::size_t> (band)];
    }
    juce::Rectangle<int> graphBoundsForTesting() const noexcept { return graph_; }
    juce::Rectangle<int> panelBoundsForTesting() const noexcept { return panel_; }
    static constexpr float floatingOpacityForTesting() noexcept { return floatingSurfaceOpacity; }
    static juce::Colour floatingSurfacePixelForTesting (juce::Colour underlay, bool sculpted)
    {
        juce::Image image (juce::Image::RGB, 382, 146, true);
        {
            juce::Graphics g (image);
            g.fillAll (underlay);
            paintFloatingSurface (g, image.getBounds().toFloat(), sculpted);
        }
        return image.getPixelAt (191, 73);
    }
    std::array<juce::Rectangle<int>, 5> footerBoundsForTesting() const noexcept
    {
        return {{ phase_.getBounds(), analyzer_.getBounds(), displayRange_.getBounds(),
                  autoGain_.getBounds(), globalBypass_.getBounds() }};
    }
    std::array<juce::Rectangle<int>, 3> primaryDialBoundsForTesting() const noexcept
    {
        return {{ freq_.getBounds(), gain_.getBounds(), q_.getBounds() }};
    }
    juce::Rectangle<int> selectedTagBoundsForTesting() const noexcept
    {
        return selectedTagBounds (selected_);
    }
    bool sendKeyboardShortcutForTesting (const juce::KeyPress& key)
    {
        return keyPressed (key);
    }
    juce::Rectangle<int> dynamicPanelBoundsForTesting() const noexcept
    {
        return dynamicPanel_;
    }
    juce::Rectangle<int> unifiedDynamicBoundsForTesting() const noexcept
    {
        return unifiedDynamicBounds_;
    }
    bool unifiedDynamicVisibleForTesting() const noexcept
    {
        return isWideUnifiedDynamics() && ! unifiedDynamicBounds_.isEmpty();
    }
    bool dynamicPanelVisibleForTesting() const noexcept
    {
        return dynamicExpanded_ && selected_ >= 0;
    }
    bool primaryHudVisibleForTesting() const noexcept
    {
        return selected_ >= 0 && bandPower_.isVisible();
    }
    void expandDynamicForTesting (bool show) { setDynamicExpanded (show); }
    std::array<juce::Slider*, 4> dynamicSlidersForTesting()
    {
        return {{ &dynamicSliders_[0], &dynamicSliders_[1],
                  &dynamicSliders_[2], &dynamicSliders_[3] }};
    }
    void toggleDynamicOnForTesting()
    {
        // JUCE Button::triggerClick() posts a message asynchronously.
        // Unit assertions run synchronously on this test's message thread;
        // invoking the ACTUAL production callback avoids a false negative
        // caused by checking before the queued click was dispatched.
        if (dynToggle_.onClick)
            dynToggle_.onClick();
    }
    juce::Rectangle<int> nodeHitAreaForTesting (int band) const
    {
        if (band < 0 || band >= kMaxBands)
            return {};
        const auto p = nodePoint (band);
        return { p.x - 22, p.y - 22, 44, 44 };
    }
    std::array<juce::Rectangle<int>, 8> contextualHeaderBoundsForTesting() const
    {
        // Hidden mobile controls retain historical desktop bounds in JUCE.
        // The adversarial critic must test ACTUAL interactive hit regions
        // only, never stale rectangles from a prior responsive breakpoint.
        const auto live = [] (const juce::Component& component)
        {
            return component.isVisible() ? component.getBounds()
                                         : juce::Rectangle<int> {};
        };
        return {{ live (bandPower_), live (shape_), live (slope_),
                  live (placement_), live (soloHold_), live (advanced_),
                  live (closeBand_), live (dynamic_) }};
    }
    juce::Rectangle<int> bootEyeBoundsForTesting() const noexcept
    {
        return bootEyeBounds_;
    }
    juce::Rectangle<int> presetBoundsForTesting() const noexcept
    {
        return preset_.getBounds();
    }
    bool hasMeasuredSpectrumForTesting() const noexcept
    {
        return spectrumReady_ && spectrumShown_[0] && spectrumShown_[1];
    }
    juce::Colour spectrumTraceColourForTesting (bool post) const noexcept
    {
        return spectrumTraceColour (post ? 1 : 0);
    }
    juce::Colour eqTransferColourForTesting() const noexcept
    {
        return responseCurveColour();
    }
    juce::Colour bandDialColourForTesting (int dial) const
    {
        const auto* slider = dial == 0 ? &freq_ : dial == 1 ? &gain_ : &q_;
        return slider->findColour (juce::Slider::rotarySliderFillColourId);
    }
    juce::Rectangle<int> spectrumLegendBoundsForTesting() const noexcept
    {
        return spectrumLegendBounds();
    }
    bool gainRingEditableForTesting() const noexcept
    {
        return gain_.ringEditable;
    }
    float gainRingRangeForTesting() const noexcept { return gain_.rangeDb; }
    bool gainRingMeterValidForTesting() const noexcept
    {
        return gain_.meterValid;
    }
    float gainRingMeasuredDbForTesting() const noexcept
    {
        return gain_.measuredDb;
    }
    bool gainRingTouchTargetForTesting (juce::Point<float> p) const noexcept
    {
        return gain_.isOnRangeRing (p);
    }
    int hitBandForTesting (juce::Point<float> p) const { return hitBand (p); }
    float dialRadiusForTesting (juce::Slider& dial)
    {
        return ApexQ4DialGeometry::from (
            dial.getLookAndFeel().getSliderLayout (dial).sliderBounds,
            &dial == &gain_ && gain_.ringEditable).radius;
    }
    bool hasMeasuredSpectralGainForTesting() const noexcept
    {
        if (selected_ < 0 || spectralActivity_.band != selected_
            || spectralMeterAge_ > 8
            || spectralActivityEpoch_ != processor_.getResponseCore().getPrepareEpoch())
            return false;
        for (auto db : spectralActivity_.gainDb)
            if (std::isfinite (db) && std::abs (db) >= 0.05f) return true;
        return false;
    }
    ApexQ4DialGeometry gainDialGeometryForTesting()
    {
        return ApexQ4DialGeometry::from (gain_.getLookAndFeel().getSliderLayout (gain_).sliderBounds, true);
    }
    juce::Rectangle<int> gainKnobBoundsForTesting() const noexcept
    {
        return gain_.getBounds();
    }
    void dragGainRangeForTesting (float deltaDb)
    {
        beginGainRingGesture();
        dragGainRingRange (deltaDb);
        endGainRingGesture();
    }
    void clearSelectedDynamicsForTesting()
    {
        clearSelectedDynamics();
    }
    juce::Rectangle<int> detectorListenBoundsForTesting() const noexcept
    {
        return keyHold_.isVisible() ? keyHold_.getBounds() : juce::Rectangle<int> {};
    }
    juce::Rectangle<int> dynamicResetBoundsForTesting() const noexcept
    {
        return dynClear_.isVisible() ? dynClear_.getBounds()
                                     : juce::Rectangle<int>();
    }
    juce::Range<float> measuredSpectrumDomainXForTesting() const noexcept
    {
        return measuredSpectrumDomainX();
    }
    // Never seeds artificial analyser data. Only latches a worker FFT frame.
    void refreshMeasuredSpectrumForTesting() { timerCallback(); }
    unsigned int timerCanvasRepaintsForTesting() const noexcept { return timerCanvasRepaints_; }
    unsigned int timerCanvasSkipsForTesting() const noexcept { return timerCanvasSkips_; }
    void setSpectrumFreezeForTesting (bool frozen) { setAnalyzerFrozen (frozen); }
    bool spectrumFrozenForTesting() const noexcept { return analyzerFrozen_; }
    void setPeakHoldForTesting (bool enabled) { setPeakHoldEnabled (enabled); }
    bool hasPeakHoldForTesting (bool post) const noexcept
    {
        return heldPeakReady_[post ? 1 : 0];
    }
    float heldPeakAtHzForTesting (bool post, float frequencyHz) const noexcept
    {
        if (! heldPeakReady_[post ? 1 : 0] || spectrumBinHz_ <= 0.0f)
            return -120.0f;
        const auto bin = std::clamp (static_cast<int> (
            std::round (frequencyHz / spectrumBinHz_)), 0,
            Analysis::SpectrumAnalyzerCore::kSpectrumBins - 1);
        return heldPeaks_[post ? 1 : 0][static_cast<std::size_t> (bin)];
    }
    int spectrumFrameIndexForTesting() const noexcept { return spectrumIndex_; }
    void clearHeldPeaksForTesting() { clearHeldPeaks(); }
    float measuredSpectrumAtHzForTesting (bool post, float frequencyHz) const noexcept
    {
        if (! spectrumReady_ || ! spectrumShown_[post ? 1 : 0]
            || spectrumBinHz_ <= 0.0f)
            return -120.0f;
        const auto bin = std::clamp (static_cast<int> (
            std::round (frequencyHz / spectrumBinHz_)), 0,
            Analysis::SpectrumAnalyzerCore::kSpectrumBins - 1);
        return spectrum_[post ? 1 : 0][static_cast<std::size_t> (bin)];
    }
    void setSpectrumSmoothingForTesting (double octaveWidth)
    {
        spectrumSmoothingOctaves_ = std::clamp (octaveWidth,
                                                1.0 / 72.0, 1.0 / 6.0);
    }
    float cachedSpectrumErrorForTesting (bool post)
    {
        const auto domain = measuredSpectrumDomainX();
        const int points = std::clamp (getWidth() / 2, 160, 950);
        prepareSpectrumKernel (points, domain.getStart(), domain.getEnd());
        const auto& bins = spectrum_[post ? 1 : 0];
        prepareSpectrumPower (bins, spectrumRenderPower_);
        float maximum = 0.0f;
        for (int i = 0; i <= points; ++i)
        {
            const float x = domain.getStart() + domain.getLength() * static_cast<float> (i) / points;
            const double hz = xToHz (x);
            if (hz < 20.0 || hz / spectrumBinHz_ > Analysis::SpectrumAnalyzerCore::kSpectrumBins - 1.0) continue;
            maximum = std::max (maximum, std::abs (displayedSpectrumDb (post ? 1 : 0, hz)
                - renderSpectrumDb (i, spectrumRenderPower_, bins)));
        }
        return maximum;
    }
    float displayedSpectrumDbForTesting (bool post, float frequencyHz)
        const noexcept
    {
        return displayedSpectrumDb (post ? 1 : 0, frequencyHz);
    }
    float maximumMeasuredSpectrumDbForTesting (bool post) const noexcept
    {
        if (! spectrumReady_ || ! spectrumShown_[post ? 1 : 0])
            return -120.0f;
        const auto& bins = spectrum_[post ? 1 : 0];
        return *std::max_element (bins.begin() + 2, bins.end());
    }
    int activeBandsForTesting() const noexcept
    {
        int result = 0;
        for (int b = 0; b < kMaxBands; ++b)
            if (param (parameterIndex (b, BandParameterOffset::Enabled))->getBool())
                ++result;
        return result;
    }
    void selectBandForTesting (int band) { select (band); }
    std::uint64_t beginDetectorEditForTesting (DynamicFreeKeyOffset offset)
    { return beginDetectorEdit (offset); }
    float updateDetectorEditForTesting (std::uint64_t token, float hz)
    { return updateDetectorEdit (token, hz); }
    void finishDetectorEditForTesting (std::uint64_t token)
    { finishDetectorEdit (token); }
    bool enterDetectorGraphForTesting() { return enterDetectorGraph(); }
    bool detectorGraphModeForTesting() const { return detectorGraphMode_; }
    juce::Rectangle<int> detectorHandleForTesting (DynamicFreeKeyOffset offset) const
    { return detectorHandle (offset); }
    bool beginDetectorGraphPointerForTesting (juce::Point<float> p)
    { return beginDetectorGraphPointer (p); }
    void dragDetectorGraphPointerForTesting (float x, bool fine)
    { dragDetectorGraphPointer (x, fine); }
    void finishDetectorGraphPointerForTesting() { finishDetectorGraphPointer(); }
    std::uint64_t beginSpectralDensityEditForTesting() { return beginSpectralDensityEdit(); }
    float updateSpectralDensityEditForTesting (std::uint64_t token, float percent)
    { return updateSpectralDensityEdit (token, percent); }
    void finishSpectralDensityEditForTesting (std::uint64_t token) { finishSpectralDensityEdit (token); }
    bool beginSlopeEditForTesting() { return beginSlopeEdit(); }
    void updateSlopeEditForTesting (float pixels, bool fine) { updateSlopeEdit (pixels, fine); }
    void endSlopeEditForTesting() { endSlopeEdit(); }
    std::uint64_t slopeGestureTokenForTesting() const { return slopeGestureSerial_; }
    void updateSlopeAbsoluteForTesting (std::uint64_t token, float value)
    { updateSlopeAbsolute (token, value); }
    void finishSlopeTokenForTesting (std::uint64_t token) { finishSlopeToken (token); }
    void applyBandMenuChoiceForTesting (int primary, const std::array<bool, kMaxBands>& mask,
                                        int kind, float value)
    {
        applyBandMenuChoice (primary, mask, kind, value);
    }
    void setTouchMultiSelectForTesting (bool on) { setTouchMultiSelectMode (on); }
    bool touchMultiSelectForTesting() const noexcept { return touchMultiSelectMode_; }
    void undoForTesting() { historyStep (-1); }
    void redoForTesting() { historyStep (1); }
    void createBandForTesting (juce::Point<float> pt) { createBand (pt); }
    void resetAllBandsForTesting() { resetToFlat(); }
    bool loadFactoryPresetForTesting (int index) { return loadFactoryPreset (index); }
    PrismPresetBrowser& presetBrowserForTesting() { return presetBrowser_; }
    bool presetScrimVisibleForTesting() const { return presetScrim_.isVisible(); }
    PrismPresetSheet& presetSheetForTesting() { return presetSheet_; }
    void openPresetActionsForTesting() { openPresetActions(); }
    void showPresetErrorForTesting() { presetError ("Preset requires the prepared spectral engine."); }
    void showPresetSaveForTesting() { promptUserPresetName(); }
    juce::Rectangle<int> presetScrimBoundsForTesting() const { return presetScrim_.getBounds(); }
    void dismissPresetScrimForTesting() { if (presetScrim_.dismiss) presetScrim_.dismiss(); }
    bool applyUserPresetStateForTesting (const std::array<float, kNumParameters>& state)
    { return applyUserPresetState (state, "Test Preset"); }
    void togglePresetBrowserForTesting() { togglePresetBrowser(); }
    void stepFactoryPresetForTesting (int direction) { stepFactoryPreset (direction); }
    juce::String activePresetNameForTesting() const { return activePresetName_; }
    static int factoryPresetCountForTesting() noexcept { return static_cast<int> (factoryNames.size()); }
    void refreshForTesting() { curveDirty_ = true; sync(); repaint(); }
    void rebuildResponseForTesting() { rebuildResponse(); }
    unsigned int staticCanvasBuildsForTesting() const noexcept { return staticCanvasBuilds_; }
    juce::Point<int> staticCanvasPixelsForTesting() const noexcept
    { return { staticCanvas_.getWidth(), staticCanvas_.getHeight() }; }
    void advanceDisplayRangeForTesting() { displayRange_.onClick(); }
    juce::Image renderStaticCanvasForTesting (bool useCache, float scale = 1.0f)
    {
        juce::Image image (juce::Image::RGB, getWidth(), getHeight(), true);
        juce::Graphics g (image);
        if (useCache) drawCachedStaticCanvas (g, scale);
        else paintStaticCanvas (g);
        return image;
    }
    unsigned int bandResponseBuildsForTesting (int band) const noexcept
    { return bandResponseBuilds_[static_cast<std::size_t> (band)]; }
    double responseCacheErrorForTesting (int band) const
    {
        const auto index = static_cast<std::size_t> (band);
        const auto s = settingsForBand (band);
        if (! s.enabled || s.bypassed) return 0.0;
        double error = 0.0;
        const int count = juce::jlimit (200, 510, getWidth() / 3);
        for (int i = 0; i < count; ++i)
        {
            const float x = getWidth() * static_cast<float> (i) / static_cast<float> (count - 1);
            const double amp = std::abs (ResponseCore::bandResponse (
                s, responseDesignMode(), std::max (8000.0, processor_.getSampleRate()), xToHz (x)));
            error = std::max (error, std::abs (bandResponseDb_[index][static_cast<std::size_t> (i)]
                - 20.0 * std::log10 (std::max (1.0e-8, amp))));
        }
        return error;
    }

private:
    // Cache only the fixed background/grid, never measured FFT, controls,
    // band nodes or meters. Match the actual graphics device's pixel scale.
    void paintStaticCanvas (juce::Graphics& g) const
    {
        g.fillAll (juce::Colour (0xff090b0e));
        juce::ColourGradient canvas (juce::Colour (0xff161c20),
            graph_.getTopLeft().toFloat(), juce::Colour (0xff090b0e),
            graph_.getBottomRight().toFloat(), false);
        canvas.addColour (0.48, juce::Colour (0xff101518));
        canvas.addColour (0.78, juce::Colour (0xff0c1013));
        g.setGradientFill (canvas);
        g.fillRect (graph_);
        // Restrained APEX magenta light in the corners, not a decorative
        // waveform: all plotted curves below remain measured audio / DSP.
        {
            juce::Graphics::ScopedSaveState clipped (g);
            g.reduceClipRegion (graph_);
            const auto b = graph_.toFloat();
            const auto magenta = juce::Colour (0xffff1678);
            g.setGradientFill (juce::ColourGradient (
                magenta.withAlpha (0.035f), b.getTopLeft(),
                magenta.withAlpha (0.0f),
                b.getTopLeft() + juce::Point<float> (b.getWidth() * 0.55f, b.getHeight() * 0.30f), true));
            g.fillRect (b);
            g.setGradientFill (juce::ColourGradient (
                magenta.withAlpha (0.025f), b.getBottomRight(),
                magenta.withAlpha (0.0f),
                b.getBottomRight() - juce::Point<float> (b.getWidth() * 0.45f, b.getHeight() * 0.32f), true));
            g.fillRect (b);
        }

        // Continuous low-contrast spectrum grid, without giant UI cards.
        constexpr std::array<double, 10> marks {{
            20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000
        }};
        g.setFont (juce::FontOptions (10.0f));
        for (double hz : marks)
        {
            const int x = hzToX (hz);
            g.setColour (juce::Colour (0xff364147).withAlpha (0.45f));
            g.drawVerticalLine (x, static_cast<float> (graph_.getY()),
                               static_cast<float> (graph_.getBottom()));
            g.setColour (juce::Colour (0xff8996aa));
            g.drawText (hz >= 1000
                      ? juce::String (static_cast<int> (hz / 1000)) + "k"
                      : juce::String (static_cast<int> (hz)),
                std::clamp (x - 20, 1, std::max (1, getWidth() - 41)), graph_.getBottom() - 23, 40, 14,
                juce::Justification::centred);
        }
        for (int tick = -4; tick <= 4; ++tick)
        {
            const float db = tick * rangeDb_ / 4.0f;
            const int y = dbToY (db);
            g.setColour (tick == 0 ? juce::Colour (0xff536067)
                                    : juce::Colour (0xff252e33));
            g.drawHorizontalLine (y, 0.0f,
                                  static_cast<float> (getWidth()));
            g.setColour (juce::Colour (0xffa6adbc));
            g.drawText ((db > 0 ? "+" : "") + juce::String (db, 0),
                getWidth() - 43, y - 10, 38, 18, juce::Justification::centredRight);
        }
    }
    void drawCachedStaticCanvas (juce::Graphics& g, float scale)
    {
        constexpr double maxPixels = 4.0 * 1024.0 * 1024.0;
        const auto bounds = getLocalBounds();
        if (bounds.isEmpty()) return;
        if (! std::isfinite (scale) || scale < 1.0f
            || static_cast<double> (bounds.getWidth()) * bounds.getHeight()
                * scale * scale > maxPixels)
        {
            staticCanvas_ = {};
            paintStaticCanvas (g);
            return;
        }
        const int pixelW = static_cast<int> (std::ceil (bounds.getWidth() * scale));
        const int pixelH = static_cast<int> (std::ceil (bounds.getHeight() * scale));
        if (static_cast<double> (pixelW) * pixelH > maxPixels)
        {
            staticCanvas_ = {};
            paintStaticCanvas (g);
            return;
        }
        if (! staticCanvas_.isValid() || staticCanvasBounds_ != bounds
            || staticCanvasGraph_ != graph_ || staticCanvasRange_ != rangeDb_
            || staticCanvasScale_ != scale)
        {
            staticCanvas_ = {};
            staticCanvas_ = juce::Image (juce::Image::RGB, pixelW, pixelH, true);
            if (! staticCanvas_.isValid())
            {
                paintStaticCanvas (g);
                return;
            }
            {
                juce::Graphics cached (staticCanvas_);
                cached.addTransform (juce::AffineTransform::scale (
                    static_cast<float> (pixelW) / bounds.getWidth(),
                    static_cast<float> (pixelH) / bounds.getHeight()));
                paintStaticCanvas (cached);
            }
            staticCanvasBounds_ = bounds;
            staticCanvasGraph_ = graph_;
            staticCanvasRange_ = rangeDb_;
            staticCanvasScale_ = scale;
            ++staticCanvasBuilds_;
        }
        g.drawImage (staticCanvas_, bounds.toFloat(), juce::RectanglePlacement::stretchToFit);
    }

    struct EQ4Look final : juce::LookAndFeel_V4
    {
        EQ4Look()
        {
            setColour (juce::Slider::rotarySliderFillColourId,
                       juce::Colour (0xffffbb67));
            setColour (juce::Slider::textBoxTextColourId, juce::Colours::white);
            setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff120d15));
            setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff584050));
            setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xffffbb67));
            setColour (juce::PopupMenu::backgroundColourId,
                       juce::Colour (0xff171019));
            setColour (juce::PopupMenu::textColourId, juce::Colour (0xfff2f4fa));
            setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff422338));
            setColour (juce::PopupMenu::highlightedTextColourId, juce::Colour (0xffffd8a1));
        }
        bool premium = false;
        void setPremium (bool enabled)
        {
            premium = enabled;
            // Readout typography and transparent idle backgrounds are shared
            // by both layouts. Editable numeric fields remain native labels.
            setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        }
        juce::Label* createSliderTextBox (juce::Slider& slider) override
        {
            auto* label = juce::LookAndFeel_V4::createSliderTextBox (slider);
            label->setFont (juce::FontOptions (13.0f, juce::Font::bold));
            label->setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff120d15));
            label->setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xffffbb67));
            return label;
        }
        void drawButtonBackground (juce::Graphics& g, juce::Button& b,
                                   const juce::Colour&, bool over, bool down) override
        {
            auto area = b.getLocalBounds().toFloat();
            if (static_cast<bool> (b.getProperties().getWithDefault ("apexPresetPrimary", false)))
            {
                const bool destructive = static_cast<bool> (b.getProperties().getWithDefault ("apexPresetDestructive", false));
                g.setColour (juce::Colour (destructive ? 0xff652039 : down ? 0xff522d43 : 0xff382335));
                g.fillRoundedRectangle (area.reduced (1.0f), 9.0f);
                g.setColour (juce::Colour (destructive ? 0xffff628d : 0xffffbb67).withAlpha (over ? 1.0f : 0.55f));
                g.drawRoundedRectangle (area.reduced (1.5f), 9.0f, 1.0f);
                return;
            }
            const bool contextual = static_cast<bool> (
                b.getProperties().getWithDefault (juce::Identifier ("apexContextControl"), false));
            const bool shapeControl = static_cast<bool> (
                b.getProperties().getWithDefault (juce::Identifier ("apexShapeControl"), false));
            if (shapeControl)
            {
                const float pillHeight = b.getButtonText() != "Bell" && b.getHeight() >= 40 ? 36.0f : 27.0f;
                const auto pill = area.reduced (2.0f, std::max (2.0f, (area.getHeight() - pillHeight) * 0.5f));
                g.setGradientFill (juce::ColourGradient (
                    juce::Colour (over || down ? 0xff4b263b : 0xff30202d),
                    pill.getTopLeft(), juce::Colour (0xff100b10), pill.getBottomRight(), false));
                g.fillRoundedRectangle (pill, pill.getHeight() * 0.5f);
                g.setColour (juce::Colour (0xffffd8a1).withAlpha (b.hasKeyboardFocus (true) ? 1.0f : 0.46f));
                g.drawRoundedRectangle (pill.reduced (0.5f), pill.getHeight() * 0.5f, 0.8f);
                g.setColour (juce::Colour (0xffff1678).withAlpha (over || down ? 0.60f : 0.30f));
                g.fillRoundedRectangle (pill.getCentreX() - pill.getWidth() * 0.22f,
                    pill.getBottom() - 2.0f, pill.getWidth() * 0.44f, 1.0f, 0.5f);
                return;
            }
            if (contextual || premium)
            {
                if (over || down || b.hasKeyboardFocus (true))
                {
                    g.setColour (juce::Colour (down ? 0xff462136 : 0xff3c2435));
                    g.fillRoundedRectangle (area.reduced (2), 6.0f);
                    if (b.hasKeyboardFocus (true))
                    {
                        g.setColour (juce::Colour (0xffffbb67).withAlpha (0.75f));
                        g.drawRoundedRectangle (area.reduced (2.5f), 6.0f, 1.0f);
                    }
                }
                return;
            }
            g.setColour (juce::Colour (down ? 0xff462136
                                   : over ? 0xff30202d : 0xff1b141e));
            g.fillRoundedRectangle (area.reduced (1), 5.0f);
            g.setColour (juce::Colour (0xffff1678).withAlpha (over || down ? 0.48f : 0.19f));
            g.drawRoundedRectangle (area.reduced (1.5f), 5.0f, 0.75f);
        }
        // Common, resolution-independent filter symbols. These are icons,
        // not sampled DSP curves, and never change the actual filter.
        static juce::Path shapeGlyph (const juce::String& label)
        {
            juce::Path p;
            if (label == "Bell" || label == "Notch" || label == "Band Pass")
            {
                const float base = label == "Band Pass" ? 14.0f : 9.0f;
                const float peak = label == "Notch" ? 15.0f : 2.0f;
                p.startNewSubPath (1, base);
                p.cubicTo (7, base, 7, peak, 12, peak);
                p.cubicTo (17, peak, 17, base, 23, base);
            }
            else if (label == "Low Shelf" || label == "High Shelf")
            {
                const float left = label == "Low Shelf" ? 3.0f : 12.0f;
                const float right = label == "Low Shelf" ? 12.0f : 3.0f;
                p.startNewSubPath (1, left);
                p.cubicTo (10, left, 14, right, 23, right);
            }
            else if (label == "Low Cut" || label == "High Cut")
            {
                const bool low = label == "Low Cut";
                p.startNewSubPath (1, low ? 15.0f : 3.0f);
                p.cubicTo (9, low ? 15.0f : 3.0f,
                           10, low ? 3.0f : 15.0f, 23, low ? 3.0f : 15.0f);
            }
            else if (label == "Tilt" || label == "Flat Tilt")
            {
                p.startNewSubPath (1, 3);
                if (label == "Flat Tilt") p.lineTo (23, 13);
                else p.cubicTo (7, 3, 17, 13, 23, 13);
            }
            else
            {
                p.startNewSubPath (1, 8);
                p.lineTo (23, 8);
            }
            return p;
        }
        static void paintShapeGlyph (juce::Graphics& g, const juce::String& label,
                                     juce::Rectangle<float> bounds)
        {
            auto p = shapeGlyph (label);
            p.applyTransform (juce::AffineTransform::scale (bounds.getWidth() / 24.0f,
                bounds.getHeight() / 16.0f).translated (bounds.getX(), bounds.getY()));
            g.setColour (juce::Colour (0xffff1678).withAlpha (0.20f));
            g.strokePath (p, juce::PathStrokeType (3.0f,
                juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (juce::Colour (0xffffe3af));
            g.strokePath (p, juce::PathStrokeType (1.45f,
                juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        void drawButtonText (juce::Graphics& g, juce::TextButton& b,
                             bool, bool) override
        {
            const auto label = b.getButtonText();
            const bool active = label == "ON" || label.endsWith (" ON")
                || label == "DYN EDIT" || label == "LINEAR" || label == "LINEAR PHASE";
            const bool bypass = label == "BYPASS";
            const bool contextual = static_cast<bool> (
                b.getProperties().getWithDefault (juce::Identifier ("apexContextControl"), false));
            const bool footer = static_cast<bool> (
                b.getProperties().getWithDefault (juce::Identifier ("apexFooterControl"), false));
            // Analyzer state is presentation metadata from the real tap,
            // not guessed from abbreviated or localized button captions.
            const int fftMode = static_cast<int> (b.getProperties().getWithDefault (
                juce::Identifier ("apexAnalyzerMode"), -1));
            const bool fftActive = footer && fftMode > 0;
            const bool fftFrozen = static_cast<bool> (b.getProperties().getWithDefault (
                juce::Identifier ("apexAnalyzerFrozen"), false));
            const auto colour = fftActive && fftMode < 3
                ? ApexQ4Editor::spectrumTraceColour (fftMode - 1)
                : juce::Colour (bypass ? 0xffee9b87
                    : (contextual || premium) && active ? 0xffffbb67 : 0xfff2f4fa);
            g.setColour (colour.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.42f));
            g.setFont (juce::FontOptions (std::clamp (b.getHeight() * 0.35f, 11.0f, 12.5f),
                (active || bypass || fftActive) ? juce::Font::bold : juce::Font::plain));
            auto textArea = b.getLocalBounds().reduced (2);
            // Fine separators give the footer a machined-console rhythm
            // without introducing new controls or shrinking hit targets.
            if (footer && label != "ZERO" && label != "ZERO LATENCY"
                && label != "LINEAR" && label != "LINEAR PHASE"
                && label != "NATURAL" && label != "NATURAL PHASE")
            {
                g.setColour (juce::Colour (0xff94677f).withAlpha (0.28f));
                const float mid = b.getHeight() * 0.5f;
                g.drawLine (0.5f, mid - 8.0f, 0.5f, mid + 8.0f, 0.7f);
                g.setColour (colour.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.42f));
            }
            if (fftActive)
            {
                const float cx = b.getWidth() * 0.5f;
                const float y = static_cast<float> (b.getHeight()) - 6.0f;
                const float alpha = (fftFrozen ? 0.55f : 1.0f)
                    * (b.isEnabled() ? 1.0f : 0.42f);
                if (fftMode == 1 || fftMode == 3)
                {
                    g.setColour (ApexQ4Editor::spectrumTraceColour (0).withAlpha (alpha));
                    g.fillRoundedRectangle (cx - (fftMode == 3 ? 13.0f : 6.0f),
                        y, 12.0f, 2.0f, 1.0f);
                }
                if (fftMode == 2 || fftMode == 3)
                {
                    g.setColour (ApexQ4Editor::spectrumTraceColour (1).withAlpha (alpha));
                    g.fillRoundedRectangle (cx + (fftMode == 3 ? 1.0f : -6.0f),
                        y, 12.0f, 2.0f, 1.0f);
                }
                g.setColour (colour.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.42f));
                textArea.translate (0, -2);
            }
            else if (footer && (active || bypass))
            {
                auto indicator = juce::Rectangle<float> (0, 0, 16.0f, 2.0f)
                    .withCentre ({ b.getWidth() * 0.5f, b.getHeight() - 5.0f });
                g.fillRoundedRectangle (indicator, 1.0f);
                textArea.translate (0, -2);
            }
            // At touch sizes, long filter names use two lines instead of
            // shrinking the symbol or truncating the accessible full name.
            const bool shapeControl = static_cast<bool> (
                b.getProperties().getWithDefault (juce::Identifier ("apexShapeControl"), false));
            if (shapeControl)
            {
                const bool stacked = label != "Bell" && b.getHeight() >= 40;
                if (stacked)
                {
                    auto icon = textArea.removeFromTop (19).toFloat();
                    paintShapeGlyph (g, label, icon.withSizeKeepingCentre (23.0f, 14.0f));
                    g.setColour (colour.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.42f));
                    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
                    g.drawFittedText (label, textArea.reduced (1, 0), juce::Justification::centredTop, 1);
                    return;
                }
                if (b.getWidth() >= 54 && (label == "Bell" || b.getWidth() >= 94))
                {
                    const float gx = static_cast<float> (textArea.getX() + 3);
                    const float gy = static_cast<float> (textArea.getCentreY()) - 7.0f;
                    paintShapeGlyph (g, label, { gx, gy, 21.0f, 14.0f });
                    textArea.removeFromLeft (23);
                }
                g.setColour (colour.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.42f));
                g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            }
            g.drawFittedText (label, textArea, juce::Justification::centred, 1);
        }
        // Procedural radial metal is generated once, on first GUI paint.
        // The same tiny texture serves every dial and orientation; no per-frame
        // pixel loops, external artwork or work on the audio thread.
        static const juce::Image& radialMetalFace()
        {
            static const juce::Image texture = []
            {
                constexpr int size = 128;
                juce::Image image (juce::Image::ARGB, size, size, true);
                for (int y = 0; y < size; ++y)
                    for (int x = 0; x < size; ++x)
                    {
                        const float dx = (x + 0.5f - size * 0.5f) / (size * 0.5f);
                        const float dy = (y + 0.5f - size * 0.5f) / (size * 0.5f);
                        const float r2 = dx * dx + dy * dy;
                        if (r2 >= 1.0f) continue;
                        const float r = std::sqrt (r2);
                        const float a = std::atan2 (dy, dx);
                        const float sweep = 0.5f + 0.5f * std::cos (2.0f * (a - 0.80f));
                        const float sheen = std::pow (sweep, 3.0f);
                        const float grain = 0.5f + 0.5f * std::sin (r * 180.0f);
                        const float hub = std::min (1.0f, r * 12.0f);
                        const float v = std::clamp (24.0f + hub * (12.0f + 94.0f * sheen
                            + 4.0f * grain) + 12.0f * r, 0.0f, 220.0f);
                        image.setPixelAt (x, y, juce::Colour::fromRGB (
                            static_cast<juce::uint8> (v + 5.0f),
                            static_cast<juce::uint8> (v),
                            static_cast<juce::uint8> (v + 3.0f)).withAlpha (
                                std::clamp ((1.0f - r) * size * 0.5f, 0.0f, 1.0f)));
                    }
                return image;
            }();
            return texture;
        }

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h,
                               float value, float start, float end,
                               juce::Slider& slider) override
        {
            auto* rangeDial = dynamic_cast<ApexQ4DynamicGainDial*> (&slider);
            const bool uniform = static_cast<bool> (slider.getProperties().getWithDefault (
                juce::Identifier ("apexUniformDial"), false));
            const auto geometry = ApexQ4DialGeometry::from ({ x, y, w, h },
                uniform || (rangeDial != nullptr && rangeDial->ringEditable));
            const float radius = geometry.radius;
            const auto cx = geometry.centre.x;
            const auto cy = geometry.centre.y;
            juce::Path track, arc;
            track.addCentredArc (cx, cy, radius, radius, 0,
                                 start, end, true);
            arc.addCentredArc (cx, cy, radius, radius, 0,
                               start, start + value * (end - start), true);
            g.setColour (juce::Colour (0xff51444e));
            g.strokePath (track, juce::PathStrokeType (2.0f,
                juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            // PASS 13: matching the selected band colour across the node
            // and its three interactive controls makes the active filter
            // legible without confusing its controls with the GOLD overall
            // response and the cool-colored measured PRE/POST audio.
            const auto dialInk = slider.findColour (juce::Slider::rotarySliderFillColourId);
            g.setColour (dialInk.withAlpha (0.13f));
            g.strokePath (arc, juce::PathStrokeType (4.5f,
                juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (dialInk);
            g.strokePath (arc, juce::PathStrokeType (2.9f,
                juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            const float angle = start + value * (end - start);
            const float inner = std::max (1.0f, radius - 4.0f);
            const juce::Rectangle<float> face (cx - inner, cy - inner, inner * 2.0f, inner * 2.0f);
            g.setColour (juce::Colour (0xff080609));
            g.fillEllipse (face);
            const auto brushed = face.reduced (std::min (2.0f, inner * 0.12f));
            g.setOpacity (1.0f);
            g.drawImage (radialMetalFace(), brushed, juce::RectanglePlacement::stretchToFit);
            // Fine warm-metal bevel, independent of the coloured value arc.
            juce::ColourGradient bevel (juce::Colour (0xffffe3af).withAlpha (0.56f),
                brushed.getTopLeft(), juce::Colour (0xff5f4651).withAlpha (0.70f),
                brushed.getBottomRight(), false);
            bevel.addColour (0.5, juce::Colour (0xff30232e));
            g.setGradientFill (bevel);
            g.drawEllipse (brushed.reduced (0.3f), 0.9f);
            g.setColour (juce::Colour (0xffe9d1b6).withAlpha (0.36f));
            g.drawEllipse (brushed.reduced (0.5f), 0.65f);
            g.setColour (juce::Colour (0xffc3b5bd).withAlpha (0.38f));
            g.drawEllipse (cx - inner + 0.5f, cy - inner + 0.5f,
                inner * 2.0f - 1.0f, inner * 2.0f - 1.0f, 0.8f);
            const float needle = std::max (2.0f, radius - 6.0f);
            const float needleStart = needle * 0.45f;
            const juce::Line<float> index (
                cx + std::sin (angle) * needleStart, cy - std::cos (angle) * needleStart,
                cx + std::sin (angle) * needle, cy - std::cos (angle) * needle);
            g.setColour (juce::Colour (0xffffbb67).withAlpha (0.22f));
            g.drawLine (index, 3.6f);
            g.setColour (juce::Colour (0xffffe3af));
            g.drawLine (index, 1.8f);

            // Visible on the selected GAIN knob: editable DYN range ring
            // (red attenuation / magenta expansion) + a yellow *measured*
            // gain-change needle. The yellow meter NEVER runs without a
            // valid coherent audio-thread ResponseFrame.
            if (auto* gainDial = rangeDial)
            {
                if (gainDial->ringEditable)
                {
                    const float outer = radius + 7.0f;
                    juce::Path rangeTrack, rangeStroke, measuredStroke;
                    rangeTrack.addCentredArc (cx, cy, outer, outer, 0.0f,
                                             start, end, true);
                    g.setColour (juce::Colour (0xff6c606c).withAlpha (0.45f));
                    g.strokePath (rangeTrack, juce::PathStrokeType (3.7f));
                    // Visual UI sign follows the manual; preserved host
                    // engine still clips the original ±24 dB parameter.
                    const float rangeRatio = std::clamp (
                        std::abs (gainDial->rangeDb) / 24.0f, 0.0f, 1.0f);
                    if (gainDial->rangeEnabled && rangeRatio > 0.001f)
                    {
                        rangeStroke.addCentredArc (cx, cy, outer, outer, 0.0f,
                            start, start + rangeRatio * (end - start), true);
                        g.setColour (gainDial->rangeDb < 0.0f
                            ? juce::Colour (0xfff45c75)
                            : juce::Colour (0xffff1678));
                        g.strokePath (rangeStroke, juce::PathStrokeType (4.0f));
                        if (gainDial->meterValid
                            && std::abs (gainDial->measuredDb) > 0.05f)
                        {
                            const float meteredRatio = std::clamp (
                                std::abs (gainDial->measuredDb) / 24.0f,
                                0.0f, rangeRatio);
                            measuredStroke.addCentredArc (
                                cx, cy, outer - 3.0f, outer - 3.0f, 0.0f,
                                start, start + meteredRatio * (end - start),
                                true);
                            g.setColour (juce::Colour (0xffffbb67));
                            g.strokePath (measuredStroke,
                                          juce::PathStrokeType (2.5f));
                        }
                    }

                }
            }
            g.setColour (juce::Colour (0xffa6adbc));
            g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
            g.drawFittedText (slider.getTitle(), x, y + h - 15, w, 14,
                              juce::Justification::centred, 1);
        }
    };

    // Separate audio (cool slate + teal) from the filter response (gold).
    // PASS 12's real FFT spectrum was rendered in nearly the same yellow
    // as the EQ transfer curve, making two independent signals look like
    // one and obscuring the actual shape while monitoring dense material.
    static juce::Colour spectrumTraceColour (int mode) noexcept
    {
        return mode == 0 ? juce::Colour (0xffa34cff)
                         : juce::Colour (0xff68a4a4);
    }
    // Owner-approved 55% background alpha. Never apply Component::setAlpha:
    // that would also fade rotary controls, labels and numeric readouts.
    static constexpr float floatingSurfaceOpacity = 0.55f;
    static void paintFloatingSurface (juce::Graphics& g, juce::Rectangle<float> b,
                                      bool sculpted)
    {
        if (b.isEmpty()) return;
        juce::Path surface;
        if (sculpted)
        {
            const float x = b.getX(), y = b.getY(), right = b.getRight(), bottom = b.getBottom();
            const float inset = std::min (24.0f, std::max (0.0f, (b.getWidth() - 280.0f) * 0.5f));
            const float r = std::min (12.0f, b.getHeight() * 0.12f);
            surface.startNewSubPath (x + r, y);
            surface.lineTo (right - r, y);
            surface.quadraticTo (right, y, right, y + r);
            surface.lineTo (right, y + 40.0f);
            surface.cubicTo (right, y + 52.0f, right - inset, y + 54.0f, right - inset, y + 64.0f);
            surface.lineTo (right - inset, bottom - r);
            surface.quadraticTo (right - inset, bottom, right - inset - r, bottom);
            surface.lineTo (x + inset + r, bottom);
            surface.quadraticTo (x + inset, bottom, x + inset, bottom - r);
            surface.lineTo (x + inset, y + 64.0f);
            surface.cubicTo (x + inset, y + 54.0f, x, y + 52.0f, x, y + 40.0f);
            surface.lineTo (x, y + r);
            surface.quadraticTo (x, y, x + r, y);
            surface.closeSubPath();
        }
        else
            surface.addRoundedRectangle (b, 16.0f);
        juce::ColourGradient glass (
            juce::Colour (0xff3c2435).withAlpha (floatingSurfaceOpacity), b.getX(), b.getY(),
            juce::Colour (0xff181019).withAlpha (floatingSurfaceOpacity), b.getX(), b.getBottom(), false);
        glass.addColour (0.18, juce::Colour (0xff30222d).withAlpha (floatingSurfaceOpacity));
        glass.addColour (0.48, juce::Colour (0xff211921).withAlpha (floatingSurfaceOpacity));
        glass.addColour (0.86, juce::Colour (0xff231721).withAlpha (floatingSurfaceOpacity));
        g.setGradientFill (glass);
        g.fillPath (surface);
        // Edge-only specular reflection. No extra interior fill passes:
        // the interior still transmits precisely the approved 45% underlay.
        juce::ColourGradient edgeLight (
            juce::Colour (0xffffbb67).withAlpha (0.13f), b.getTopLeft(),
            juce::Colour (0xffff1678).withAlpha (0.19f), b.getBottomRight(), false);
        edgeLight.addColour (0.48, juce::Colour (0xffff1678).withAlpha (0.015f));
        g.setGradientFill (edgeLight);
        g.strokePath (surface, juce::PathStrokeType (2.4f));
        juce::ColourGradient rim (
            juce::Colour (0xffffd8a1).withAlpha (0.68f), b.getTopLeft(),
            juce::Colour (0xffff1678).withAlpha (0.68f), b.getBottomRight(), false);
        rim.addColour (0.30, juce::Colour (0xff94677f).withAlpha (0.24f));
        rim.addColour (0.66, juce::Colour (0xfff05a9b).withAlpha (0.46f));
        g.setGradientFill (rim);
        g.strokePath (surface, juce::PathStrokeType (0.9f));
    }
    static juce::Colour responseCurveColour() noexcept
    {
        return juce::Colour (0xffffbb67);
    }
    juce::Rectangle<int> spectrumLegendBounds() const noexcept
    {
        if (! spectrumReady_) return {};
        const int count = static_cast<int> (spectrumShown_[0])
                        + static_cast<int> (spectrumShown_[1]);
        if (count == 0) return {};
        return { graph_.getX() + 12, graph_.getY() + 6,
                 14 + count * 61, 21 };
    }
    void drawSpectrumLegend (juce::Graphics& g) const
    {
        const auto area = spectrumLegendBounds();
        if (area.isEmpty()) return;
        if (! premiumLayout_)
        {
            g.setColour (juce::Colour (0xff1b141e).withAlpha (0.91f));
            g.fillRoundedRectangle (area.toFloat(), 5.0f);
            g.setColour (juce::Colour (0xff584050).withAlpha (0.70f));
            g.drawRoundedRectangle (area.toFloat().reduced (0.5f), 5.0f, 0.7f);
        }
        g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
        int x = area.getX() + 8;
        for (int mode = 0; mode < 2; ++mode)
        {
            if (! spectrumShown_[static_cast<std::size_t> (mode)]) continue;
            g.setColour (spectrumTraceColour (mode));
            g.fillEllipse (static_cast<float> (x),
                           static_cast<float> (area.getCentreY() - 3), 7.0f, 7.0f);
            g.setColour (juce::Colour (0xfff2f4fa));
            g.drawText (mode == 0 ? "PRE" : "POST", x + 11,
                        area.getY() + 2, 43, 17,
                        juce::Justification::centredLeft);
            x += 61;
        }
    }
    static bool supportsDynamicShape (int shapeId) noexcept
    {
        return shapeId == static_cast<int> (FilterShape::Bell)
            || shapeId == static_cast<int> (FilterShape::LowShelf)
            || shapeId == static_cast<int> (FilterShape::HighShelf)
            || shapeId == static_cast<int> (FilterShape::FlatTilt);
    }
    static juce::Colour bandColour (int index)
    {
        constexpr std::array<juce::uint32, 10> hex {{
            0xffff3dce, 0xff00c8ff, 0xffedc24a, 0xff70c883, 0xffe88664,
            0xff8377e3, 0xff79d2a6, 0xffef89aa, 0xffa7d86a, 0xffddaa72
        }};
        return juce::Colour (hex[static_cast<std::size_t> (index % 10)]);
    }
    ParametricEQParameter* param (int index) const
    {
        return processor_.getParametricEQParameter (index);
    }
    void setUnits (int index, float units)
    {
        auto* p = param (index);
        p->setValueNotifyingHost (p->toNormalised (units));
    }
    void toggleParameter (int idx)
    {
        auto* p = param (idx);
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getBool() ? 0.0f : 1.0f);
        p->endChangeGesture();
        commitHistory();
        curveDirty_ = true;
    }
    void setupDial (juce::Slider& slider,
                    BandParameterOffset offset, const char* title)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 88, 21);
        // Opaque numerals, discreet local backing for contrast over the FFT.
        slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        slider.setRange (0.0, 1.0);
        slider.setTitle (title);
        slider.onDragStart = [this, offset]
        {
            if (selected_ >= 0)
                param (parameterIndex (selected_, offset))->beginChangeGesture();
        };
        slider.onDragEnd = [this, offset]
        {
            if (selected_ >= 0)
                param (parameterIndex (selected_, offset))->endChangeGesture();
            commitHistory();
        };
        slider.onValueChange = [this, &slider, offset]
        {
            if (selected_ >= 0 && ! syncing_)
            {
                param (parameterIndex (selected_, offset))->setValueNotifyingHost (
                    static_cast<float> (slider.getValue()));
                if (! slider.isMouseButtonDown()) commitHistory();
                curveDirty_ = true; repaint();
            }
        };
        slider.textFromValueFunction = [this, offset] (double value)
        {
            if (selected_ < 0) return juce::String (value, 2);
            return param (parameterIndex (selected_, offset))->getText (
                static_cast<float> (value), 0);
        };
        slider.valueFromTextFunction = [this, offset] (const juce::String& text)
        {
            if (selected_ < 0) return 0.0;
            return static_cast<double> (param (
                parameterIndex (selected_, offset))->getValueForText (text));
        };
        addAndMakeVisible (slider);
    }
    void setupDynamicSlider (juce::Slider& slider,
                             DynamicBandOffset offset)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 65, 22);
        slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        slider.setRange (0.0, 1.0);
        slider.setMouseDragSensitivity (160);
        slider.onDragStart = [this, offset]
        {
            if (selected_ >= 0)
                param (dynamicParameterIndex (
                    selected_, offset))->beginChangeGesture();
        };
        slider.onDragEnd = [this, offset]
        {
            if (selected_ >= 0)
                param (dynamicParameterIndex (
                    selected_, offset))->endChangeGesture();
            commitHistory();
        };
        slider.onValueChange = [this, &slider, offset]
        {
            if (selected_ >= 0 && ! syncing_)
            {
                auto* p = param (dynamicParameterIndex (selected_, offset));
                const auto next = static_cast<float> (
                    offset == DynamicBandOffset::Range
                        ? 1.0 - slider.getValue() : slider.getValue());
                if (std::abs (p->getValue() - next) < 0.000001f)
                    return;
                if (offset == DynamicBandOffset::Threshold)
                {
                    // An explicit threshold edit opts this band out of AUTO.
                    // Syncing, selecting or reopening the editor cannot do so.
                    auto* automatic = param (
                        dynamicAutoThresholdParameterIndex (selected_));
                    if (automatic->getBool())
                    {
                        automatic->beginChangeGesture();
                        automatic->setValueNotifyingHost (0.0f);
                        automatic->endChangeGesture();
                    }
                }
                p->setValueNotifyingHost (next);
                if (offset == DynamicBandOffset::Threshold)
                    sync();
                if (! slider.isMouseButtonDown())
                    commitHistory();
                repaint();
            }
        };
        slider.textFromValueFunction = [this, offset] (double uiValue)
        {
            if (selected_ < 0) return juce::String (uiValue, 2);
            auto* parameter = param (dynamicParameterIndex (
                selected_, offset));
            if (offset == DynamicBandOffset::Range)
            {
                // APEX ABI: HOST +dB = compression, HOST -dB = expansion.
                // Display the OPPOSITE signed number familiar from the
                // reference, without changing any saved automation value.
                const auto displayDb = -parameter->fromNormalised (
                    static_cast<float> (1.0 - uiValue));
                return juce::String (displayDb >= 0.0f ? "+" : "")
                    + juce::String (displayDb, 1) + " dB";
            }
            return parameter->getText (static_cast<float> (uiValue), 0);
        };
        slider.valueFromTextFunction = [this, offset] (
            const juce::String& text)
        {
            if (selected_ < 0) return 0.0;
            auto* parameter = param (dynamicParameterIndex (
                selected_, offset));
            if (offset == DynamicBandOffset::Range)
            {
                // Parse the USER signed dB first, negate in UNITS, then
                // normalize the legacy hosted range. Merely reversing the
                // normalized result of getValueForText(text) cancels out
                // with the onValueChange inversion and writes +7.5 rather
                // than -7.5 for typed +7.5 dB expansion.
                const float displayedDb = text.getFloatValue();
                const float hostNormalised = parameter->toNormalised (
                    -displayedDb);
                return static_cast<double> (1.0f - hostNormalised);
            }
            return static_cast<double> (
                parameter->getValueForText (text));
        };
        addAndMakeVisible (slider);
    }
    void beginGainRingGesture()
    {
        if (selected_ < 0 || ! gain_.ringEditable) return;
        endGainRingGesture();
        gainRingGestureBand_ = selected_;
        auto* range = param (dynamicParameterIndex (
            gainRingGestureBand_, DynamicBandOffset::Range));
        gainRingInitialDb_ = range->getUnitsValue();
        range->beginChangeGesture();
    }
    void dragGainRingRange (float deltaDb)
    {
        if (gainRingGestureBand_ < 0) return;
        auto* range = param (dynamicParameterIndex (
            gainRingGestureBand_, DynamicBandOffset::Range));
        // The original APEX hosted ABI uses POSITIVE range for downward
        // compression. The Pro-Q-style USER ring is negative for downward
        // compression, positive for upward expansion. Reverse only this UI
        // gesture: preserve every stored VST3 automation value/session.
        const float target = std::clamp (gainRingInitialDb_ - deltaDb,
                                         -24.0f, 24.0f);
        range->setValueNotifyingHost (range->toNormalised (target));
        auto* enabled = param (dynamicParameterIndex (
            gainRingGestureBand_, DynamicBandOffset::Enable));
        if (std::abs (range->getUnitsValue()) > 0.001f)
        {
            if (! enabled->getBool())
            {
                // Only newly enabled dynamics receives the band-limited key
                // default; opening an old session never rewrites its state.
                setUnits (dynamicFilterParameterIndex (
                    gainRingGestureBand_), 1.0f);
                enabled->beginChangeGesture();
                enabled->setValueNotifyingHost (1.0f);
                enabled->endChangeGesture();
            }
        }
        else if (enabled->getBool())
        {
            // Manual zero-ring semantics: range 0 restores a static band,
            // not an armed but inaudible dynamic processor.
            enabled->beginChangeGesture();
            enabled->setValueNotifyingHost (0.0f);
            enabled->endChangeGesture();
        }
        sync();
        repaint();
    }
    void endGainRingGesture()
    {
        if (gainRingGestureBand_ < 0) return;
        param (dynamicParameterIndex (
            gainRingGestureBand_, DynamicBandOffset::Range))
            ->endChangeGesture();
        gainRingGestureBand_ = -1;
        commitHistory();
        sync();
        repaint();
    }
    void setDynamicControlsVisible (bool visible)
    {
        if (! visible && keyHolding_) keyHold_.setHolding (false);
        const std::array<juce::Component*, 6> buttons {{
            &dynToggle_, &dynSpectral_, &dynFilter_, &dynClose_,
            &dynClear_, &keyHold_
        }};
        for (auto* widget : buttons)
            widget->setVisible (visible);
        for (int i = 0; i < 4; ++i)
        {
            dynamicNames_[static_cast<std::size_t> (i)].setVisible (false);
            dynamicSliders_[static_cast<std::size_t> (i)].setVisible (visible);
        }
    }
    void setDynamicExpanded (bool expanded)
    {
        if (! expanded) invalidateDetectorMenu();
        dynamicExpanded_ = expanded && bandHudVisible();
        setDynamicControlsVisible (dynamicExpanded_);
        resized();
        repaint();
    }
    bool isWideUnifiedDynamics() const noexcept
    {
        return ! mobileHudMode() && ! usesPremiumDock() && dynamicExpanded_ && selected_ >= 0
            && getWidth() >= 1280 && graph_.getHeight() >= 460;
    }
    void layoutDynamicControls()
    {
        detectorDone_.setVisible (detectorGraphMode_);
        detectorDone_.setBounds (graph_.getRight() - 76, graph_.getY() + 3, 70, 44);
        if (detectorGraphMode_)
        {
            unifiedDynamicBounds_ = {};
            setDynamicControlsVisible (false);
            setSelectedVisible (false);
            detectorDone_.toFront (false);
            return;
        }
        const bool visible = dynamicExpanded_ && selected_ >= 0;
        unifiedDynamicBounds_ = {};
        setDynamicControlsVisible (visible);
        // Must run on both OPEN and CLOSE. Otherwise the mobile FREQ/GAIN/Q
        // controls remained hidden after closing the Dynamics overlay.
        const bool compactDynamics = hideBandHudForDynamics();
        setSelectedVisible (selected_ >= 0 && ! compactDynamics);
        if (! visible) return;
        if (usesPremiumDock())
        {
            const int width = std::min (306, getWidth() - 18);
            const int x = getWidth() >= 720 ? panel_.getRight() + 8 : (getWidth() - width) / 2;
            dynamicPanel_ = { x, premiumRail_.getY() + 2, width, 164 };
        }
        else if (isWideUnifiedDynamics())
        {
            constexpr int dynamicsWidth = 306;
            constexpr int unitedHeight = 172;
            dynamicPanel_ = { panel_.getRight() + 8,
                panel_.getCentreY() - unitedHeight / 2,
                dynamicsWidth, unitedHeight };
            unifiedDynamicBounds_ = {
                panel_.getX(), dynamicPanel_.getY(),
                panel_.getWidth() + 8 + dynamicsWidth, unitedHeight
            };
        }
        else
        {
        const int w = getWidth();
        // Ultra-wide/short host windows (e.g. 900x300) leave no vertical
        // escape from a band's value tag. Prefer a narrower, still touch-
        // accessible 260px card so it can park to the tag's right or left.
        // Four dynamic sliders still retain >=160px edit targets.
        const bool shortLandscape = w >= 720 && graph_.getHeight() < 260;
        const int panelWidth = std::min (
            w - 18, w < 460 ? 302 : (shortLandscape ? 286 : 306));
        // Keep the actual node interaction envelopes clear, including
        // nonselected bands. In narrow portrait a shorter card may fit in
        // the gap between two nodes where the full-height card cannot.
        const int minX = 9, maxX = std::max (minX, w - panelWidth - 9);
        const int minY = graph_.getY() + 8;
        const auto cx = [=] (int x) { return juce::jlimit (minX, maxX, x); };
        const auto node = nodePoint (selected_);
        const auto tag = selectedTagBounds (selected_).expanded (3);
        std::array<juce::Rectangle<int>, kMaxBands + 2> obstacles {};
        int count = 0;
        obstacles[static_cast<std::size_t> (count++)] = tag;
        if (! compactDynamics)
            obstacles[static_cast<std::size_t> (count++)] = panel_.expanded (6);
        for (int band = 0; band < kMaxBands; ++band)
        {
            if (! param (parameterIndex (band, BandParameterOffset::Enabled))->getBool()) continue;
            const auto p = nodePoint (band);
            const int radius = band == selected_ ? 31 : 24;
            obstacles[static_cast<std::size_t> (count++)] =
                { p.x - radius, p.y - radius, 2 * radius, 2 * radius };
        }
        const bool preferAttached = w >= 900 && graph_.getHeight() >= 460 && ! compactDynamics;
        const int preferredHeight = std::min (172, std::max (152, graph_.getHeight() - 18));
        auto best = juce::Rectangle<int> (minX, minY, panelWidth, preferredHeight);
        double lowestPenalty = std::numeric_limits<double>::infinity();
        for (int height : std::array<int, 3> {{ preferredHeight, 160, 152 }})
        {
            if (height > preferredHeight) continue;
            const int maxY = std::max (minY, graph_.getBottom() - height - 10);
            const auto cy = [=] (int y) { return juce::jlimit (minY, maxY, y); };
            const int attachLeft = cx (panel_.getX());
            const int attachRight = cx (panel_.getRight() - panelWidth);
            const int attachBelow = cy (panel_.getBottom() + 8);
            const int attachAbove = cy (panel_.getY() - height - 8);
            std::array<int, 5 + 2 * (kMaxBands + 2)> xs {};
            std::array<int, 9 + 2 * (kMaxBands + 2)> ys {};
            int nx = 0, ny = 0;
            for (int x : { minX, maxX, cx ((minX + maxX) / 2), attachLeft, attachRight })
                xs[static_cast<std::size_t> (nx++)] = x;
            for (int y : { minY, maxY, cy ((minY + maxY) / 2),
                cy (minY + (maxY - minY) / 4), cy (minY + (maxY - minY) * 3 / 4),
                attachAbove, attachBelow, cy (node.y - height - 32), cy (node.y + 32) })
                ys[static_cast<std::size_t> (ny++)] = y;
            for (int i = 0; i < count; ++i)
            {
                const auto obstacle = obstacles[static_cast<std::size_t> (i)];
                xs[static_cast<std::size_t> (nx++)] = cx (obstacle.getX() - panelWidth);
                xs[static_cast<std::size_t> (nx++)] = cx (obstacle.getRight());
                ys[static_cast<std::size_t> (ny++)] = cy (obstacle.getY() - height);
                ys[static_cast<std::size_t> (ny++)] = cy (obstacle.getBottom());
            }
            for (int ix = 0; ix < nx; ++ix)
                for (int iy = 0; iy < ny; ++iy)
                {
                    const int x = xs[static_cast<std::size_t> (ix)], y = ys[static_cast<std::size_t> (iy)];
                    const juce::Rectangle<int> candidate { x, y, panelWidth, height };
                    double cost = (preferredHeight - height) * 250.0
                        + (maxY - y) * 0.12 + (x - minX) * 0.05;
                    for (int i = 0; i < count; ++i)
                    {
                        const auto overlap = candidate.getIntersection (obstacles[static_cast<std::size_t> (i)]);
                        if (! overlap.isEmpty())
                            cost += 1000000.0 + 1000.0 * overlap.getWidth() * overlap.getHeight();
                    }
                    if (preferAttached)
                        cost += 12.0 * (std::min (std::abs (x - attachLeft), std::abs (x - attachRight))
                            + std::min (std::abs (y - attachBelow), std::abs (y - attachAbove) + 35));
                    if (cost < lowestPenalty)
                    {
                        lowestPenalty = cost;
                        best = candidate;
                    }
                }
            if (height == preferredHeight && lowestPenalty < 100000.0) break;
        }
        dynamicPanel_ = best;
        } // legacy phone/tablet/short-height non-overlap placement
        const int px = dynamicPanel_.getX(), py = dynamicPanel_.getY();
        const int pw = dynamicPanel_.getWidth();
        const bool shortCard = dynamicPanel_.getHeight() < 172;
        const bool touchCard = getWidth() < 670 || usesLandscapeBandStrip();
        const int top = shortCard ? 3 : 5;
        // Spend additional vertical space on touch commands only where
        // enough room remains for the four editable parameter dials.
        const int touchRow = juce::jlimit (32, 38,
            (dynamicPanel_.getHeight() - 88) / 2);
        const int topHeight = touchCard ? touchRow : (shortCard ? 30 : 31);
        const int second = touchCard ? top + topHeight + 2 : (shortCard ? 34 : 38);
        const int secondHeight = touchCard ? touchRow : (shortCard ? 30 : 35);
        dynClose_.setBounds (px + pw - 59, py + top, 51, topHeight);
        // Compact variant exposes reset inside KEY/MORE menu instead of
        // squeezing a sub-44px button over the live threshold readout.
        // LISTEN replaces the redundant reset shortcut (still in KEY menu).
        keyHold_.setBounds (px + pw - 132, py + top, 70, topHeight);
        dynClear_.setVisible (false);
        const int actionWidth = pw - 24;
        const int toggleWidth = actionWidth * 27 / 100;
        const int spectralWidth = actionWidth * 33 / 100;
        dynToggle_.setBounds (px + 8, py + second, toggleWidth, secondHeight);
        dynSpectral_.setBounds (px + 12 + toggleWidth, py + second,
                                spectralWidth, secondHeight);
        dynFilter_.setBounds (px + 16 + toggleWidth + spectralWidth, py + second,
                              actionWidth - toggleWidth - spectralWidth, secondHeight);
        const int knobTop = py + second + secondHeight + 2;
        const int knobWidth = (pw - 12) / 4;
        for (int i = 0; i < 4; ++i)
        {
            auto& knob = dynamicSliders_[static_cast<std::size_t> (i)];
            const int readoutWidth = std::min (65, knobWidth - 2);
            if (knob.getTextBoxWidth() != readoutWidth)
                knob.setTextBoxStyle (juce::Slider::TextBoxBelow, false, readoutWidth, 22);
            knob.setBounds (px + 6 + i * knobWidth, knobTop, knobWidth,
                            dynamicPanel_.getBottom() - knobTop - 5);
        }
        // These controls must remain accessible when the main band HUD
        // occupies another part of the graph.
        for (auto* widget : { &dynClose_, &dynToggle_,
                              &dynSpectral_, &dynFilter_, &dynClear_ })
            if (widget->isVisible()) widget->toFront (false);
        keyHold_.toFront (false);
        for (auto& slider : dynamicSliders_)
            slider.toFront (false);
    }
    bool hideBandHudForDynamics() const noexcept
    {
        // The selected strip is 450px wide while the dynamics card is at
        // least 260px wide. At <=300px host height, keeping BOTH overlays
        // visible cannot be reliably collision-free across band positions.
        if (mobileHudMode()) return dynamicExpanded_ && selected_ >= 0;
        if (usesPremiumDock()) return dynamicExpanded_ && selected_ >= 0 && getWidth() < 720;
        return dynamicExpanded_ && selected_ >= 0
            && (getWidth() < 460
                || (getWidth() >= 720 && graph_.getHeight() < 260));
    }
    void setSelectedVisible (bool visible)
    {
        visible = visible && bandHudVisible();
        // CRITIC FIX: visibility is breakpoint-specific. Calling the old
        // blanket "visible=true" inside layoutDynamicControls() incorrectly
        // re-enabled hidden mobile controls using stale desktop coordinates.
        // That put five hit targets OUTSIDE the real contextual panel.
        const std::array<juce::Component*, 11> widgets {{
            &bandPower_, &shape_, &slope_, &placement_, &dynamic_,
            &advanced_, &closeBand_, &soloHold_, &freq_, &gain_, &q_
        }};
        for (auto* widget : widgets)
            widget->setVisible (visible);
        if (visible && (mobileHudMode() || usesLandscapeBandStrip() || getWidth() < 670))
        {
            // Both controls remain in MORE; DYN is always a direct action.
            slope_.setVisible (false);
            placement_.setVisible (false);
        }
    }
    int selectedCount() const noexcept
    {
        return static_cast<int> (std::count (
            selectedMask_.begin(), selectedMask_.end(), true));
    }
    void select (int index, bool retainGroup = false)
    {
        invalidateDetectorMenu();
        ++slopeMenuSerial_;
        slope_.cancelPointer();
        endSlopeEdit();
        if (index < 0 || index >= kMaxBands
            || ! param (parameterIndex (
                index, BandParameterOffset::Enabled))->getBool())
            index = -1;
        if (! retainGroup)
            selectedMask_.fill (false);
        // Selection changes can occur while touching the ring on mobile.
        // Balance the old hosted gesture before switching its parameter ID.
        if (index != selected_ && gainRingGestureBand_ >= 0)
        {
            gain_.cancelRangeDrag();
            endGainRingGesture();
        }
        if (index != selected_ && keyHolding_) keyHold_.setHolding (false);
        if (mobileHudMode() && (index != selected_ || index < 0))
        {
            mobileHudOpen_ = false;
            dynamicExpanded_ = false;
        }
        selected_ = index;
        if (index >= 0)
            selectedMask_[static_cast<std::size_t> (index)] = true;
        setSelectedVisible (selected_ >= 0);
        if (selected_ < 0)
            dynamicExpanded_ = false;
        setDynamicControlsVisible (dynamicExpanded_);
        sync(); resized(); repaint();
    }
    void resetToFlat()
    {
        invalidateDetectorMenu();
        ++slopeMenuSerial_;
        slope_.cancelPointer();
        endSlopeEdit();
        // Preset reset previously skipped the editor's undo stack.
        // Treat it as ONE host-automated command across all active bands.
        if (auditionHolding_)
        {
            processor_.endAudition (auditionToken_);
            keyHolding_ = auditionHolding_ = false;
        }
        for (int band = 0; band < kMaxBands; ++band)
        {
            auto* enabled = param (parameterIndex (
                band, BandParameterOffset::Enabled));
            if (! enabled->getBool()) continue;
            enabled->beginChangeGesture();
            enabled->setValueNotifyingHost (0.0f);
            enabled->endChangeGesture();
        }
        select (-1);
        commitHistory();
        curveDirty_ = true;
    }
    void deleteSelectedBands()
    {
        invalidateDetectorMenu();
        if (selected_ < 0) return;
        if (auditionHolding_)
        {
            processor_.endAudition (auditionToken_);
            keyHolding_ = auditionHolding_ = false;
        }
        // One deletion command can disable MANY hosted EQ nodes, yet it
        // creates exactly one history snapshot and balanced host gestures.
        for (int band = 0; band < kMaxBands; ++band)
        {
            if (! selectedMask_[static_cast<std::size_t> (band)])
                continue;
            auto* enabled = param (parameterIndex (
                band, BandParameterOffset::Enabled));
            if (! enabled->getBool()) continue;
            enabled->beginChangeGesture();
            enabled->setValueNotifyingHost (0.0f);
            enabled->endChangeGesture();
        }
        select (-1);
        commitHistory();
        curveDirty_ = true;
    }
    void nudgeSelectedBands (int direction, bool fine)
    {
        const bool frequency = direction == juce::KeyPress::leftKey
                            || direction == juce::KeyPress::rightKey;
        const bool positive = direction == juce::KeyPress::rightKey
                           || direction == juce::KeyPress::upKey;
        // Horizontal keys move a SEMITONE on the logarithmic musical axis,
        // SHIFT fine tune = 0.1 semitone. Vertical keys use 1 / 0.1 dB.
        const double ratio = std::exp2 (
            (positive ? 1.0 : -1.0) * (fine ? 0.1 : 1.0) / 12.0);
        const float gainStep = (positive ? 1.0f : -1.0f)
                             * (fine ? 0.1f : 1.0f);
        for (int band = 0; band < kMaxBands; ++band)
        {
            if (! selectedMask_[static_cast<std::size_t> (band)])
                continue;
            if (! param (parameterIndex (
                band, BandParameterOffset::Enabled))->getBool())
                continue;
            auto* parameter = param (parameterIndex (band,
                frequency ? BandParameterOffset::Frequency
                          : BandParameterOffset::Gain));
            const auto current = parameter->getUnitsValue();
            const auto target = frequency
                ? static_cast<float> (std::clamp (
                    current * ratio, 20.0, 30000.0))
                : current + gainStep;
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (parameter->toNormalised (target));
            parameter->endChangeGesture();
        }
        commitHistory();
        curveDirty_ = true;
        sync();
        resized();
        repaint();
    }
    void setTouchMultiSelectMode (bool enabled)
    {
        touchPendingBand_ = -1;
        touchMultiSelectMode_ = enabled;
        // Exiting explicit link mode always leaves a single primary band.
        // Otherwise a future ordinary node drag may unexpectedly move all.
        if (! enabled && selectedCount() > 1)
            select (selected_);
        repaint();
    }
    void toggleSelectedBand (int band)
    {
        invalidateDetectorMenu();
        ++slopeMenuSerial_;
        slope_.cancelPointer();
        endSlopeEdit();
        if (band < 0 || band >= kMaxBands
            || ! param (parameterIndex (band,
                BandParameterOffset::Enabled))->getBool())
            return;
        const auto index = static_cast<std::size_t> (band);
        if (keyHolding_) keyHold_.setHolding (false);
        selectedMask_[index] = ! selectedMask_[index];
        if (selectedMask_[index])
            selected_ = band;
        else if (selected_ == band)
        {
            selected_ = -1;
            for (int other = 0; other < kMaxBands; ++other)
                if (selectedMask_[static_cast<std::size_t> (other)])
                    selected_ = other;
        }
        setSelectedVisible (selected_ >= 0);
        if (selected_ < 0)
        {
            dynamicExpanded_ = false;
            mobileHudOpen_ = false;
        }
        setDynamicControlsVisible (dynamicExpanded_);
        sync(); resized(); repaint();
    }
    void finishGestures()
    {
        if (dragBand_ < 0) return;
        for (int band = 0; band < kMaxBands; ++band)
        {
            if (! gestureMask_[static_cast<std::size_t> (band)])
                continue;
            param (parameterIndex (band, BandParameterOffset::Frequency))
                ->endChangeGesture();
            param (parameterIndex (band, BandParameterOffset::Gain))
                ->endChangeGesture();
        }
        gestureMask_.fill (false);
        commitHistory();
    }
    void syncDialColours()
    {
        const auto ink = selected_ >= 0 ? bandColour (selected_) : juce::Colour (0xffffbb67);
        const auto update = [ink] (juce::Slider& dial)
        {
            if (dial.findColour (juce::Slider::rotarySliderFillColourId) != ink)
                dial.setColour (juce::Slider::rotarySliderFillColourId, ink);
        };
        update (freq_); update (gain_); update (q_);
        for (auto& dial : dynamicSliders_) update (dial);
    }
    void sync()
    {
        syncDialColours();
        syncing_ = true;
        syncFooterText();
        if (selected_ >= 0)
        {
            freq_.setValue (param (parameterIndex (selected_,
                BandParameterOffset::Frequency))->getValue(), juce::dontSendNotification);
            gain_.setValue (param (parameterIndex (selected_,
                BandParameterOffset::Gain))->getValue(), juce::dontSendNotification);
            q_.setValue (param (parameterIndex (selected_,
                BandParameterOffset::Q))->getValue(), juce::dontSendNotification);
            static const char* shapeNames[] = {
                "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut",
                "Notch", "Band Pass", "Tilt", "Flat Tilt", "All Pass"
            };
            shape_.setButtonText (shapeNames[juce::jlimit (0, 9,
                param (parameterIndex (selected_, BandParameterOffset::Shape))
                    ->getChoiceIndex())]);
            auto* slope = param (parameterIndex (selected_, BandParameterOffset::Slope));
            slope_.setButtonText (slope->getText (slope->getValue(), 0));
            placement_.setButtonText (channelPlacementName (
                static_cast<ChannelPlacement> (juce::jlimit (0, 4,
                    param (placementParameterIndex (selected_))->getChoiceIndex()))));
            const bool by = param (parameterIndex (
                selected_, BandParameterOffset::Bypass))->getBool();
            bandPower_.setButtonText (by ? "OFF" : "ON");
            const bool isDynamic = param (dynamicParameterIndex (
                selected_, DynamicBandOffset::Enable))->getBool();
            const auto shapeId = param (parameterIndex (
                selected_, BandParameterOffset::Shape))->getChoiceIndex();
            // Pro-Q-style dynamic ring is only meaningful for gain-bearing
            // Bell / shelving / Flat Tilt bands. No nonfunctional rings
            // on cut filters, notch or all-pass.
            gain_.ringEditable = supportsDynamicShape (shapeId);
            gain_.rangeEnabled = isDynamic;
            gain_.rangeDb = -param (dynamicParameterIndex (
                selected_, DynamicBandOffset::Range))->getUnitsValue();
            gain_.meterValid = dynamicMeterValid_
                && (lastDynamicActiveMask_ & (1u << selected_)) != 0;
            gain_.measuredDb = dynamicGainDbDisplay_[
                static_cast<std::size_t> (selected_)];
            const bool autoThreshold = param (
                dynamicAutoThresholdParameterIndex (selected_))->getBool();
            dynamicSliders_[0].setTitle (autoThreshold ? "THR AUTO" : "THRESHOLD");
            dynamicSliders_[0].setTooltip (autoThreshold
                ? "Automatic threshold active (per FFT bin in spectral mode). Adjust to switch to manual."
                : "Manual threshold. Restore AUTO from the band menu.");
            const bool adaptiveTiming = param (spectralBandParameterIndex (selected_))->getBool()
                && param (spectralAdaptiveTimingParameterIndex (selected_))->getBool();
            dynamicSliders_[2].setTitle (adaptiveTiming ? "ATK BASE" : "ATTACK");
            dynamicSliders_[3].setTitle (adaptiveTiming ? "REL BASE" : "RELEASE");
            dynamicSliders_[2].setTooltip (adaptiveTiming ? "Base attack time; spectral timing adapts per frequency." : "Manual attack time.");
            dynamicSliders_[3].setTooltip (adaptiveTiming ? "Base release time; spectral timing adapts per frequency." : "Manual release time.");
            dynamic_.setButtonText (isDynamic ? "DYN EDIT" : "DYN");
            dynToggle_.setButtonText (isDynamic ? "DYN ON" : "DYN OFF");
            dynSpectral_.setButtonText (
                param (spectralBandParameterIndex (selected_))->getBool()
                    ? "SPECTRAL ON" : "SPECTRAL");
            const bool bandKey = param (
                dynamicFilterParameterIndex (selected_))->getBool();
            const bool freeKey = param (dynamicFreeKeyParameterIndex (
                selected_, DynamicFreeKeyOffset::Enable))->getBool();
            const bool spectralSelected = param (spectralBandParameterIndex (selected_))->getBool();
            dynFilter_.setButtonText (spectralSelected ? "SPECTRAL  v"
                : freeKey ? "KEY: FREE  v" : bandKey ? "KEY: BAND  v" : "KEY: FULL  v");
            const bool canListen = isDynamic && ! param (kPhaseModeParameter)->getBool()
                && ! param (kSpectralArmParameter)->getBool();
            if (! canListen && keyHolding_) keyHold_.setHolding (false);
            keyHold_.setEnabled (canListen);
            dynFilter_.setTooltip (spectralSelected
                ? "Independent spectral density and tilt; inherit global settings or override this band."
                : "Select band-limited, full-band or independent detector frequency range.");
            constexpr DynamicBandOffset offsets[] = {
                DynamicBandOffset::Threshold, DynamicBandOffset::Range,
                DynamicBandOffset::Attack, DynamicBandOffset::Release
            };
            for (int i = 0; i < 4; ++i)
            {
                const auto host = param (dynamicParameterIndex (
                    selected_, offsets[i]))->getValue();
                // UI representation of signed range reverses the old ABI
                // direction; the underlying session/automation is unchanged.
                dynamicSliders_[static_cast<std::size_t> (i)].setValue (
                    offsets[i] == DynamicBandOffset::Range ? 1.0f - host : host,
                    juce::dontSendNotification);
            }
        }
        syncing_ = false;
    }
    void beginNodeGesture (int band, juce::Point<float> at)
    {
        if (band < 0 || band >= kMaxBands) return;
        dragBand_ = band;
        dragOrigin_ = at;
        createdDuringGesture_ = false;
        auto* hz = param (parameterIndex (band, BandParameterOffset::Frequency));
        auto* gain = param (parameterIndex (band, BandParameterOffset::Gain));
        dragStartHz_ = hz->getUnitsValue();
        dragStartGain_ = gain->getUnitsValue();
        gestureMask_.fill (false);
        for (int other = 0; other < kMaxBands; ++other)
        {
            if (! selectedMask_[static_cast<std::size_t> (other)])
                continue;
            if (! param (parameterIndex (other,
                BandParameterOffset::Enabled))->getBool())
                continue;
            gestureMask_[static_cast<std::size_t> (other)] = true;
            groupStartHz_[static_cast<std::size_t> (other)] =
                param (parameterIndex (other,
                    BandParameterOffset::Frequency))->getUnitsValue();
            groupStartGain_[static_cast<std::size_t> (other)] =
                param (parameterIndex (other,
                    BandParameterOffset::Gain))->getUnitsValue();
            param (parameterIndex (other,
                BandParameterOffset::Frequency))->beginChangeGesture();
            param (parameterIndex (other,
                BandParameterOffset::Gain))->beginChangeGesture();
        }
    }
    bool nearResultCurve (juce::Point<float> at) const
    {
        const auto hz = xToHz (at.x);
        double gainDb = 0.0;
        const auto rate = std::max (8000.0, processor_.getSampleRate());
        const auto mode = param (kDesignModeParameter)->getBool()
            ? DesignMode::AnalogMatched : DesignMode::Realtime;
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto s = settingsForBand (band);
            if (! s.enabled || s.bypassed) continue;
            const auto response = ResponseCore::bandResponse (s, mode, rate, hz);
            gainDb += 20.0 * std::log10 (std::max (1.0e-8,
                                                   std::abs (response)));
        }
        return std::abs (at.y - dbToY (gainDb)) <= 16.0f;
    }
    void createBand (juce::Point<float> pt, bool dynamic = false,
                     bool spectral = false)
    {
        int slot = -1;
        for (int i = 0; i < kMaxBands; ++i)
            if (! param (parameterIndex (i, BandParameterOffset::Enabled))->getBool())
            {
                slot = i; break;
            }
        if (slot < 0) return;
        // Deleted bands leave frozen host parameter slots; explicitly reset
        // all per-band modes before reuse or stale dynamics could reactivate.
        setUnits (dynamicParameterIndex (
            slot, DynamicBandOffset::Enable), 0.0f);
        setUnits (dynamicParameterIndex (
            slot, DynamicBandOffset::Range), 0.0f);
        setUnits (spectralBandParameterIndex (slot), 0.0f);
        setUnits (spectralOverrideParameterIndex (slot, SpectralOverrideOffset::DensityOverride), 0.0f);
        setUnits (spectralOverrideParameterIndex (slot, SpectralOverrideOffset::Density), 0.5f);
        // New bands start with spectral tilt enabled even when a legacy global setting is off.
        setUnits (spectralOverrideParameterIndex (slot, SpectralOverrideOffset::TiltOverride), 1.0f);
        setUnits (spectralOverrideParameterIndex (slot, SpectralOverrideOffset::Tilt), 1.0f);
        setUnits (spectralAdaptiveTimingParameterIndex (slot), 0.0f);
        // Only newly authored/reused slots receive the AUTO default.
        // Do not change the processor default: old projects rely on manual.
        setUnits (dynamicAutoThresholdParameterIndex (slot), 1.0f);
        setUnits (dynamicSourceOverrideParameterIndex (slot), 0.0f);
        setUnits (dynamicFreeKeyParameterIndex (slot, DynamicFreeKeyOffset::Enable), 0.0f);
        setUnits (dynamicFreeKeyParameterIndex (slot, DynamicFreeKeyOffset::LowHz), 100.0f);
        setUnits (dynamicFreeKeyParameterIndex (slot, DynamicFreeKeyOffset::HighHz), 8000.0f);
        setUnits (dynamicFilterParameterIndex (slot), 1.0f);
        setUnits (placementParameterIndex (slot),
                  static_cast<float> (ChannelPlacement::Stereo));
        setUnits (parameterIndex (slot, BandParameterOffset::Frequency),
                  static_cast<float> (xToHz (pt.x)));
        setUnits (parameterIndex (slot, BandParameterOffset::Gain),
                  static_cast<float> (yToDb (pt.y)));
        setUnits (parameterIndex (slot, BandParameterOffset::Q), 1.0f);
        // Source manual p.9: filter type follows creation location.
        // Extremes become cut filters; outer spectral zones are shelves.
        // The centre remains a Bell until the user chooses another shape.
        const float ratio = std::clamp (pt.x
            / static_cast<float> (std::max (1, getWidth())), 0.0f, 1.0f);
        const auto shape = ratio < 0.045f ? FilterShape::LowCut
                         : ratio > 0.955f ? FilterShape::HighCut
                         : ratio < 0.17f ? FilterShape::LowShelf
                         : ratio > 0.83f ? FilterShape::HighShelf
                         : FilterShape::Bell;
        setUnits (parameterIndex (slot, BandParameterOffset::Shape),
                  static_cast<float> (shape));
        setUnits (parameterIndex (slot, BandParameterOffset::Bypass), 0.0f);
        // Alt creates a real dynamic band; Alt+Shift creates a spectral
        // candidate. Spectral PDC remains deferred safely until prepare.
        if (dynamic && ! spectral
            && supportsDynamicShape (static_cast<int> (shape)))
        {
            setUnits (dynamicParameterIndex (
                slot, DynamicBandOffset::Enable), 1.0f);
            setUnits (dynamicParameterIndex (
                slot, DynamicBandOffset::Range), 6.0f);
            setUnits (dynamicFilterParameterIndex (slot), 1.0f);
        }
        if (spectral)
            setUnits (spectralBandParameterIndex (slot), 1.0f);
        setUnits (parameterIndex (slot, BandParameterOffset::Enabled), 1.0f);
        commitHistory();
        curveDirty_ = true;
        select (slot);
    }
    float hzToX (double hz) const
    {
        const double lo = std::log (20.0), hi = std::log (30000.0);
        return static_cast<float> ((std::log (std::clamp (
            hz, 20.0, 30000.0)) - lo) / (hi - lo) * getWidth());
    }
    double xToHz (float x) const
    {
        return 20.0 * std::exp ((std::clamp (x, 0.0f,
            static_cast<float> (std::max (1, getWidth())))
            / std::max (1, getWidth())) * std::log (1500.0));
    }
    float dbToY (double db) const
    {
        const float usable = static_cast<float> (
            std::max (1, graph_.getHeight() - 56));
        return graph_.getY() + 20.0f + usable * 0.5f
             - static_cast<float> (db / rangeDb_) * usable * 0.5f;
    }
    double yToDb (float y) const
    {
        const float usable = static_cast<float> (
            std::max (1, graph_.getHeight() - 56));
        const double value = rangeDb_
            * (1.0 - 2.0 * (y - graph_.getY() - 20.0f) / usable);
        return std::clamp (value, -static_cast<double> (rangeDb_),
                                   static_cast<double> (rangeDb_));
    }
    juce::Rectangle<int> selectedTagBounds (int band) const noexcept
    {
        if (band < 0 || band >= kMaxBands) return {};
        const auto pt = nodePoint (band);
        const bool hasDynamics = param (dynamicParameterIndex (
            band, DynamicBandOffset::Enable))->getBool();
        const int width = std::min (
            hasDynamics ? 308 : 224, std::max (20, graph_.getWidth() - 10));
        return juce::Rectangle<int> (
            pt.x - width / 2, pt.y - 37, width, 22)
                .constrainedWithin (graph_.reduced (5));
    }
    juce::Point<int> nodePoint (int band) const
    {
        const auto* h = param (parameterIndex (band, BandParameterOffset::Frequency));
        const auto* g = param (parameterIndex (band, BandParameterOffset::Gain));
        return { juce::roundToInt (hzToX (h->getUnitsValue())),
                 juce::roundToInt (dbToY (g->getUnitsValue())) };
    }
    int hitBand (juce::Point<float> pt) const
    {
        int best = -1;
        float nearest = std::numeric_limits<float>::infinity();
        for (int b = kMaxBands - 1; b >= 0; --b)
        {
            if (! param (parameterIndex (b, BandParameterOffset::Enabled))->getBool())
                continue;
            // Range rings visibly extend to ~22.4 px radius. Their 24 px
            // interaction envelope must not be clipped by a 22 px node hit
            // test, or the outermost ring taps become impossible.
            const bool dynamic = param (dynamicParameterIndex (
                b, DynamicBandOffset::Enable))->getBool();
            const float radius = dynamic ? 24.0f : 22.0f;
            const float distance = pt.getDistanceFrom (nodePoint (b).toFloat());
            if (distance <= radius && (distance < nearest
                || (distance == nearest && b == selected_)))
            {
                best = b;
                nearest = distance;
            }
        }
        return best;
    }
    BandSettings settingsForBand (int band) const
    {
        BandSettings s;
        s.enabled = param (parameterIndex (band, BandParameterOffset::Enabled))->getBool();
        s.bypassed = param (parameterIndex (band, BandParameterOffset::Bypass))->getBool();
        s.shape = static_cast<FilterShape> (
            param (parameterIndex (band, BandParameterOffset::Shape))->getChoiceIndex());
        s.placement = static_cast<ChannelPlacement> (
            param (placementParameterIndex (band))->getChoiceIndex());
        s.frequencyHz = param (parameterIndex (band, BandParameterOffset::Frequency))
            ->getUnitsValue();
        s.gainDb = param (parameterIndex (band, BandParameterOffset::Gain))->getUnitsValue();
        s.q = param (parameterIndex (band, BandParameterOffset::Q))->getUnitsValue();
        s.slopeDbPerOctave = param (parameterIndex (
            band, BandParameterOffset::Slope))->getUnitsValue();
        return s;
    }
    static bool sameResponseSettings (const BandSettings& a, const BandSettings& b) noexcept
    {
        return a.enabled == b.enabled && a.bypassed == b.bypassed
            && a.shape == b.shape && a.placement == b.placement
            && a.frequencyHz == b.frequencyHz && a.gainDb == b.gainDb
            && a.q == b.q && a.slopeDbPerOctave == b.slopeDbPerOctave;
    }
    DesignMode responseDesignMode() const
    {
        return param (kDesignModeParameter)->getBool()
            ? DesignMode::AnalogMatched : DesignMode::Realtime;
    }
    void rebuildResponse()
    {
        response_.clear();
        const int count = juce::jlimit (200, 510, getWidth() / 3);
        const auto rate = std::max (8000.0, processor_.getSampleRate());
        const auto mode = responseDesignMode();
        const bool domainChanged = responseWidth_ != getWidth()
            || responseRate_ != rate || responseMode_ != mode;
        const bool geometryChanged = domainChanged
            || responseGraph_ != graph_ || responseRange_ != rangeDb_;
        if (domainChanged)
        {
            responseWidth_ = getWidth();
            responseRate_ = rate;
            responseMode_ = mode;
            for (int i = 0; i < count; ++i)
            {
                const float x = getWidth() * static_cast<float> (i)
                    / static_cast<float> (count - 1);
                responseHz_[static_cast<std::size_t> (i)] = xToHz (x);
            }
        }
        responseGraph_ = graph_;
        responseRange_ = rangeDb_;
        std::array<double, 510> total {};
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto index = static_cast<std::size_t> (band);
            const auto s = settingsForBand (band);
            const bool settingsChanged = ! sameResponseSettings (s, cachedBands_[index]);
            cachedBands_[index] = s;
            if (! s.enabled || s.bypassed)
            {
                bandCurves_[index].clear();
                bandAreas_[index].clear();
                continue;
            }
            auto& values = bandResponseDb_[index];
            if (domainChanged || settingsChanged)
            {
                ++bandResponseBuilds_[index];
                for (int i = 0; i < count; ++i)
                {
                    const auto point = static_cast<std::size_t> (i);
                    const double amp = std::abs (ResponseCore::bandResponse (
                        s, mode, rate, responseHz_[point]));
                    values[point] = 20.0 * std::log10 (std::max (1.0e-8, amp));
                }
            }
            if (geometryChanged || settingsChanged)
            {
                auto& path = bandCurves_[index];
                path.clear();
                for (int i = 0; i < count; ++i)
                {
                    const float x = getWidth() * static_cast<float> (i)
                        / static_cast<float> (count - 1);
                    const float y = dbToY (values[static_cast<std::size_t> (i)]);
                    if (i == 0) path.startNewSubPath (x, y);
                    else path.lineTo (x, y);
                }
                auto& area = bandAreas_[index];
                area = path;
                area.lineTo (graph_.getRight(), dbToY (0));
                area.lineTo (graph_.getX(), dbToY (0));
                area.closeSubPath();
            }
            for (int i = 0; i < count; ++i)
                total[static_cast<std::size_t> (i)] += values[static_cast<std::size_t> (i)];
        }
        for (int i = 0; i < count; ++i)
        {
            const float x = getWidth() * static_cast<float> (i)
                / static_cast<float> (count - 1);
            const float y = dbToY (total[static_cast<std::size_t> (i)]);
            if (i == 0) response_.startNewSubPath (x, y);
            else response_.lineTo (x, y);
        }
        curveDirty_ = false;
    }
    float displayedSpectrumDb (int mode, double frequencyHz,
                               bool usePeakHold = false) const noexcept
    {
        if (mode < 0 || mode > 1 || spectrumBinHz_ <= 0.0f
            || frequencyHz < 20.0)
            return -120.0f;
        const auto& measured = usePeakHold
            ? heldPeaks_[static_cast<std::size_t> (mode)]
            : spectrum_[static_cast<std::size_t> (mode)];
        const int count = Analysis::SpectrumAnalyzerCore::kSpectrumBins;
        const double fractional = frequencyHz / spectrumBinHz_;
        if (fractional > count - 1.0) return -120.0f;

        // Linear power integration, not a made-up spectrum or synthetic
        // harmonics. Gaussian kernel width 1/18 octave: smooth only the
        // PRESENTATION (spatial frequency axis). Native worker measurements,
        // true harmonic locations and PRE/POST delta remain unchanged.
        const double sigma = spectrumSmoothingOctaves_ * std::log (2.0);
        const double lower = frequencyHz * std::exp (-2.5 * sigma);
        const double upper = frequencyHz * std::exp ( 2.5 * sigma);
        const int first = std::max (1, static_cast<int> (
            std::floor (lower / spectrumBinHz_)));
        const int last = std::min (count - 1, static_cast<int> (
            std::ceil (upper / spectrumBinHz_)));
        double totalPower = 0.0, totalWeight = 0.0;
        for (int bin = first; bin <= last; ++bin)
        {
            const float db = measured[static_cast<std::size_t> (bin)];
            if (! std::isfinite (db)) continue;
            const double hz = bin * static_cast<double> (spectrumBinHz_);
            const double distance = std::log (hz / frequencyHz) / sigma;
            const double weight = std::exp (-0.5 * distance * distance);
            totalPower += weight * std::pow (10.0, db * 0.1);
            totalWeight += weight;
        }
        if (totalWeight > 1.0e-8)
            return static_cast<float> (10.0 * std::log10 (
                std::max (1.0e-13, totalPower / totalWeight)));

        // Below FFT resolution, use its nearest measured bin rather than
        // extrapolating harmonics or hiding all information at 20–50 Hz.
        const int nearest = std::clamp (
            static_cast<int> (std::round (fractional)), 1, count - 1);
        return measured[static_cast<std::size_t> (nearest)];
    }

    juce::Range<float> measuredSpectrumDomainX() const noexcept
    {
        // The EQ graph always spans 20 Hz–30 kHz, but at 48 kHz a REAL
        // FFT contains audio only to Nyquist (~24 kHz). Never extend its
        // filled shape to the unmeasured 30 kHz side of the canvas.
        const double highestMeasuredHz = std::clamp (
            static_cast<double> (spectrumBinHz_)
                * (Analysis::SpectrumAnalyzerCore::kSpectrumBins - 1),
            20.0, 30000.0);
        return { hzToX (20.0), hzToX (highestMeasuredHz) };
    }
    // Cache the logarithmic Gaussian kernel for the current display geometry.
    // Recompute only on resize, FFT bin spacing or smoothing changes, never
    // for every sample of every paint. All work remains on the UI thread.
    struct SpectrumKernelPoint
    {
        int first = 1, nearest = 1;
        std::vector<float> weights;
    };
    void prepareSpectrumKernel (int points, float firstX, float lastX)
    {
        if (spectrumKernelWidth_ == getWidth() && spectrumKernelBinHz_ == spectrumBinHz_
            && spectrumKernelSmoothing_ == spectrumSmoothingOctaves_
            && spectrumKernel_.size() == static_cast<std::size_t> (points + 1)) return;
        ++spectrumRenderRevision_;
        spectrumKernelWidth_ = getWidth();
        spectrumKernelBinHz_ = spectrumBinHz_;
        spectrumKernelSmoothing_ = spectrumSmoothingOctaves_;
        spectrumKernel_.resize (static_cast<std::size_t> (points + 1));
        const auto sigma = spectrumSmoothingOctaves_ * std::log (2.0);
        const double lowFactor = std::exp (-2.5 * sigma), highFactor = std::exp (2.5 * sigma);
        constexpr int count = Analysis::SpectrumAnalyzerCore::kSpectrumBins;
        for (int i = 0; i <= points; ++i)
        {
            const float x = firstX + (lastX - firstX) * static_cast<float> (i) / points;
            const auto hz = xToHz (x);
            auto& p = spectrumKernel_[static_cast<std::size_t> (i)];
            p.first = std::max (1, static_cast<int> (std::floor (hz * lowFactor / spectrumBinHz_)));
            const int last = std::min (count - 1, static_cast<int> (std::ceil (hz * highFactor / spectrumBinHz_)));
            p.nearest = std::clamp (static_cast<int> (std::round (hz / spectrumBinHz_)), 1, count - 1);
            p.weights.resize (static_cast<std::size_t> (std::max (0, last - p.first + 1)));
            for (int bin = p.first; bin <= last; ++bin)
            {
                const double distance = std::log (bin * static_cast<double> (spectrumBinHz_) / hz) / sigma;
                p.weights[static_cast<std::size_t> (bin - p.first)] = static_cast<float> (std::exp (-0.5 * distance * distance));
            }
        }
    }
    using SpectrumBins = std::array<float, Analysis::SpectrumAnalyzerCore::kSpectrumBins>;
    static void prepareSpectrumPower (const SpectrumBins& source, SpectrumBins& power) noexcept
    {
        for (std::size_t i = 0; i < source.size(); ++i)
            power[i] = std::isfinite (source[i])
                ? static_cast<float> (std::pow (10.0, source[i] * 0.1))
                : -1.0f;
    }
    float renderSpectrumDb (int sample, const SpectrumBins& power, const SpectrumBins& source) const noexcept
    {
        const auto& p = spectrumKernel_[static_cast<std::size_t> (sample)];
        double sum = 0.0, weightSum = 0.0;
        for (std::size_t k = 0; k < p.weights.size(); ++k)
        {
            const float v = power[static_cast<std::size_t> (p.first) + k];
            if (v < 0.0f) continue;
            sum += static_cast<double> (v) * p.weights[k];
            weightSum += p.weights[k];
        }
        return weightSum > 1.0e-8
            ? static_cast<float> (10.0 * std::log10 (std::max (1.0e-13, sum / weightSum)))
            : source[static_cast<std::size_t> (p.nearest)];
    }
    const std::vector<float>& cachedSpectrumTrace (int mode, bool peak, int points)
    {
        auto& trace = spectrumTraceCache_[static_cast<std::size_t> (mode + (peak ? 2 : 0))];
        if (trace.revision != spectrumRenderRevision_
            || trace.db.size() != static_cast<std::size_t> (points + 1))
        {
            const auto& source = peak ? heldPeaks_[static_cast<std::size_t> (mode)]
                                      : spectrum_[static_cast<std::size_t> (mode)];
            prepareSpectrumPower (source, spectrumRenderPower_);
            trace.db.resize (static_cast<std::size_t> (points + 1));
            for (int i = 0; i <= points; ++i)
                trace.db[static_cast<std::size_t> (i)] = renderSpectrumDb (i, spectrumRenderPower_, source);
            trace.revision = spectrumRenderRevision_;
        }
        return trace.db;
    }
    void drawSpectrum (juce::Graphics& g)
    {
        if (! spectrumReady_) return;
        const auto measuredDomain = measuredSpectrumDomainX();
        const float firstMeasuredX = measuredDomain.getStart();
        const float lastMeasuredX = measuredDomain.getEnd();
        if (lastMeasuredX <= firstMeasuredX) return;
        const int points = std::clamp (getWidth() / 2, 160, 950);
        prepareSpectrumKernel (points, firstMeasuredX, lastMeasuredX);
        for (int mode = 0; mode < 2; ++mode)
        {
            if (! spectrumShown_[mode]) continue;
            const auto& trace = cachedSpectrumTrace (mode, false, points);
            juce::Path spectrum;
            bool begun = false;
            const float bottom = static_cast<float> (graph_.getBottom() - 25);
            float firstDrawnX = firstMeasuredX, lastDrawnX = firstMeasuredX;
            for (int sample = 0; sample <= points; ++sample)
            {
                // Integrate PRE and POST only over the ACTUALLY measured
                // frequency domain (and end at precisely the final FFT bin).
                // The previous implementation sampled the full 30 kHz EQ
                // canvas, then closed the spectrum fill at 30 kHz, creating
                // a large fabricated triangular area above Nyquist.
                const float x = firstMeasuredX
                    + (lastMeasuredX - firstMeasuredX)
                       * static_cast<float> (sample)
                       / static_cast<float> (points);
                const double hz = xToHz (x);
                if (hz < 20.0) continue;
                // Log-frequency power integration of ACTUAL FFT bins.
                // Raw PRE/POST values remain untouched and testable.
                const float db = trace[static_cast<std::size_t> (sample)];
                if (! std::isfinite (db)) continue;
                const float y = bottom
                    - (std::clamp (db, -108.0f, -8.0f) + 108.0f)
                      * (graph_.getHeight() - 49) / 100.0f;
                if (! begun)
                {
                    spectrum.startNewSubPath (x, y);
                    firstDrawnX = x;
                    begun = true;
                }
                else spectrum.lineTo (x, y);
                lastDrawnX = x;
            }
            if (! begun) continue;
            // PASS 13: tinted cool FFT traces distinguish REAL measured
            // audio from the warmer gold EQ transfer curve at a glance.
            // Muted lilac PRE and teal POST remain distinguishable even
            // under dense harmonic audio without claiming synthetic data.
            juce::Path fill (spectrum);
            fill.lineTo (lastDrawnX, bottom);
            fill.lineTo (firstDrawnX, bottom);
            fill.closeSubPath();
            const auto ink = spectrumTraceColour (mode);
            // A quiet, neutral teal trace with a fading fill, never a blue sheet.
            g.setGradientFill (juce::ColourGradient (
                ink.withAlpha (mode == 0 ? 0.030f : 0.045f),
                0.0f, static_cast<float> (graph_.getY()),
                ink.withAlpha (0.0f), 0.0f, bottom, false));
            g.fillPath (fill);
            g.setColour (ink.withAlpha (mode == 0 ? 0.44f : 0.70f));
            g.strokePath (spectrum, juce::PathStrokeType (
                mode == 0 ? 1.0f : 1.45f));
            // Peak hold visualizes bin-wise maxima of REAL worker FFT frames.
            // It never invents sound or infers peaks from the EQ response.
            if (peakHoldEnabled_ && heldPeakReady_[static_cast<std::size_t> (mode)])
            {
                juce::Path peakPath, dashed;
                const auto& peakTrace = cachedSpectrumTrace (mode, true, points);
                bool first = true;
                for (int sample = 0; sample <= points; ++sample)
                {
                    const float x = firstMeasuredX
                        + (lastMeasuredX - firstMeasuredX)
                           * static_cast<float> (sample)
                           / static_cast<float> (points);
                    const double hz = xToHz (x);
                    if (hz < 20.0) continue;
                    const float db = peakTrace[static_cast<std::size_t> (sample)];
                    if (! std::isfinite (db)) continue;
                    const float y = bottom
                        - (std::clamp (db, -108.0f, -8.0f) + 108.0f)
                          * (graph_.getHeight() - 49) / 100.0f;
                    if (first) { peakPath.startNewSubPath (x, y); first = false; }
                    else peakPath.lineTo (x, y);
                }
                if (! first)
                {
                    constexpr float dash[] = { 3.0f, 4.0f };
                    juce::PathStrokeType (1.0f).createDashedStroke (
                        dashed, peakPath, dash, 2);
                    g.setColour (ink.withAlpha (mode == 0 ? 0.33f : 0.60f));
                    g.strokePath (dashed, juce::PathStrokeType (1.0f));
                }
            }
        }
        if (analyzerFrozen_)
        {
            g.setColour (juce::Colour (0xffffbb67).withAlpha (0.85f));
            g.setFont (juce::FontOptions (11.0f));
            g.drawText ("FFT FROZEN", graph_.getX() + 16,
                        graph_.getY() + 8, 105, 20,
                        juce::Justification::centredLeft);
        }
    }

    void clearHeldPeaks() noexcept
    {
        ++spectrumRenderRevision_;
        for (auto& bins : heldPeaks_) bins.fill (-120.0f);
        heldPeakReady_.fill (false);
    }
    void collectMeasuredPeaks() noexcept
    {
        if (! peakHoldEnabled_ || ! spectrumReady_) return;
        ++spectrumRenderRevision_;
        for (int mode = 0; mode < 2; ++mode)
        {
            if (! spectrumShown_[static_cast<std::size_t> (mode)]) continue;
            auto& held = heldPeaks_[static_cast<std::size_t> (mode)];
            const auto& bins = spectrum_[static_cast<std::size_t> (mode)];
            for (std::size_t i = 0; i < bins.size(); ++i)
                if (std::isfinite (bins[i]))
                    held[i] = std::max (held[i], bins[i]);
            heldPeakReady_[static_cast<std::size_t> (mode)] = true;
        }
    }
    void setPeakHoldEnabled (bool enabled)
    {
        peakHoldEnabled_ = enabled;
        clearHeldPeaks();
        // Seed with the currently visible real frame on first activation.
        if (enabled) collectMeasuredPeaks();
        repaint();
    }
    void setAnalyzerFrozen (bool freeze)
    {
        if (freeze && ! spectrumReady_) return;
        analyzerFrozen_ = freeze;
        if (! freeze) spectrumIndex_ = -1; // reacquire latest on resume
        syncAnalyzerText();
        repaint();
    }
    // A processor-side mode change (state restore, automation or another
    // controller) must retire the old UI epoch even while display is frozen.
    void resetSpectrumForMode (Analysis::SpectrumTapMode mode)
    {
        lastAnalyzerMode_ = mode;
        spectrumReady_ = false;
        spectrumShown_.fill (false);
        spectrumIndex_ = -1;
        analyzerFrozen_ = false;
        clearHeldPeaks();
        if (mode == Analysis::SpectrumTapMode::Closed) peakHoldEnabled_ = false;
    }
    void showAnalyzerMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("REAL FFT ANALYZER");
        static constexpr const char* modes[] = {
            "Off", "Pre-EQ", "Post-EQ", "Pre + Post"
        };
        for (int i = 0; i < 4; ++i)
            menu.addItem (i + 1, modes[i], true,
                static_cast<int> (processor_.getAnalyzerMode()) == i);
        menu.addSeparator();
        menu.addSectionHeader ("FREQUENCY SMOOTHING (DISPLAY ONLY)");
        menu.addItem (11, "Precise - 1/36 octave", true,
                      spectrumSmoothingOctaves_ < 1.0 / 26.0);
        menu.addItem (12, "Natural - 1/18 octave", true,
                      spectrumSmoothingOctaves_ >= 1.0 / 26.0
                      && spectrumSmoothingOctaves_ < 1.0 / 13.0);
        menu.addItem (13, "Smooth - 1/9 octave", true,
                      spectrumSmoothingOctaves_ >= 1.0 / 13.0);
        menu.addSeparator();
        menu.addSectionHeader ("CAPTURE — DISPLAY ONLY");
        menu.addItem (21, "Freeze measured FFT", spectrumReady_,
                      analyzerFrozen_);
        menu.addItem (22, "Peak hold (real FFT maxima)",
                      processor_.getAnalyzerMode() != Analysis::SpectrumTapMode::Closed,
                      peakHoldEnabled_);
        menu.addItem (23, "Clear held peaks", peakHoldEnabled_
                      && (heldPeakReady_[0] || heldPeakReady_[1]));
        juce::Component::SafePointer<ApexQ4Editor> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options()
            .withTargetComponent (&analyzer_), [safe] (int id)
        {
            if (auto* editor = safe.getComponent())
            {
                if (id >= 1 && id <= 4)
                {
                    editor->processor_.setAnalyzerMode (
                        static_cast<Analysis::SpectrumTapMode> (id - 1));
                    editor->analyzerAutoStarted_ = false;
                    editor->resetSpectrumForMode (editor->processor_.getAnalyzerMode());
                    editor->syncAnalyzerText();
                }
                if (id == 21) editor->setAnalyzerFrozen (
                    ! editor->analyzerFrozen_);
                if (id == 22) editor->setPeakHoldEnabled (
                    ! editor->peakHoldEnabled_);
                if (id == 23) editor->clearHeldPeaks();
                if (id >= 11 && id <= 13)
                    editor->spectrumSmoothingOctaves_ =
                        id == 11 ? 1.0 / 36.0
                          : id == 12 ? 1.0 / 18.0 : 1.0 / 9.0;
                editor->repaint();
            }
        });
    }
    void syncFooterText()
    {
        const bool linear = param (kPhaseModeParameter)->getBool();
        const bool bypass = param (kGlobalBypassParameter)->getBool();
        const bool automatic = param (kOutputAutoGainParameter)->getBool();
        phase_.setButtonText (linear ? (compactFooter() ? "LINEAR" : "LINEAR PHASE")
                                    : (compactFooter() ? "ZERO" : "ZERO LATENCY"));
        globalBypass_.setButtonText (bypass ? "BYPASS" : (compactFooter() ? "ON" : "POWER ON"));
        autoGain_.setButtonText (automatic ? "AUTO ON" : (compactFooter() ? "AUTO" : "AUTO GAIN"));
    }
    void syncAnalyzerText()
    {
        static const char* labels[] = {
            "ANALYZER OFF", "ANALYZER: PRE", "ANALYZER: POST",
            "ANALYZER: PRE + POST"
        };
        static const char* compact[] = { "FFT OFF", "FFT PRE", "FFT POST", "PRE + POST" };
        const int mode = juce::jlimit (0, 3,
            static_cast<int> (processor_.getAnalyzerMode()));
        auto& properties = analyzer_.getProperties();
        const bool changed = static_cast<int> (properties.getWithDefault (
            juce::Identifier ("apexAnalyzerMode"), -1)) != mode
            || static_cast<bool> (properties.getWithDefault (
                juce::Identifier ("apexAnalyzerFrozen"), false)) != analyzerFrozen_;
        if (changed)
        {
            properties.set (juce::Identifier ("apexAnalyzerMode"), mode);
            properties.set (juce::Identifier ("apexAnalyzerFrozen"), analyzerFrozen_);
            analyzer_.repaint();
        }
        analyzer_.setButtonText (analyzerFrozen_ ? "FFT FROZEN"
            : (compactFooter() ? compact : labels)[mode]);
    }
    // A contextual choice belongs to the selection that opened it.
    // Do not retarget an asynchronous popup after a touch selection change.
    void applyBandMenuChoice (int primary, const std::array<bool, kMaxBands>& mask,
                              int kind, float value)
    {
        if (primary < 0 || selected_ != primary || selectedMask_ != mask)
            return;
        bool changed = false;
        for (int band = 0; band < kMaxBands; ++band)
        {
            if (! mask[static_cast<std::size_t> (band)]
                || ! param (parameterIndex (band, BandParameterOffset::Enabled))->getBool())
                continue;
            const int index = kind == 0 ? parameterIndex (band, BandParameterOffset::Shape)
                            : kind == 1 ? parameterIndex (band, BandParameterOffset::Slope)
                                        : placementParameterIndex (band);
            auto* p = param (index);
            const auto normalized = p->toNormalised (value);
            if (std::abs (p->getValue() - normalized) < 0.000001f)
                continue;
            p->beginChangeGesture();
            p->setValueNotifyingHost (normalized);
            p->endChangeGesture();
            changed = true;
        }
        if (changed)
        {
            commitHistory();
            curveDirty_ = true; sync(); repaint();
        }
    }
    void showShapeMenu()
    {
        if (selected_ < 0) return;
        juce::PopupMenu menu;
        static const char* names[] = {
            "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut",
            "Notch", "Band Pass", "Tilt", "Flat Tilt", "All Pass"
        };
        for (int i = 0; i < 10; ++i)
        {
            juce::Image icon (juce::Image::ARGB, 32, 24, true);
            juce::Graphics iconGraphics (icon);
            EQ4Look::paintShapeGlyph (iconGraphics, names[i], { 4.0f, 4.0f, 24.0f, 16.0f });
            menu.addItem (i + 1, names[i], true,
                param (parameterIndex (selected_, BandParameterOffset::Shape))
                    ->getChoiceIndex() == i, icon);
        }
        const auto primary = selected_;
        const auto mask = selectedMask_;
        juce::Component::SafePointer<ApexQ4Editor> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options()
            .withTargetComponent (&shape_).withMinimumWidth (180)
            .withStandardItemHeight (getWidth() < 670 || usesLandscapeBandStrip() ? 40 : 30),
            [safe, primary, mask] (int id)
        {
            if (auto* e = safe.getComponent(); e != nullptr && id >= 1 && id <= 10)
                e->applyBandMenuChoice (primary, mask, 0, static_cast<float> (id - 1));
        });
    }
    bool beginSlopeEdit()
    {
        endSlopeEdit();
        ++slopeGestureSerial_;
        if (selected_ < 0) return false;
        slopeEditMask_.fill (false);
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto slot = static_cast<std::size_t> (band);
            if (! selectedMask_[slot]
                || ! param (parameterIndex (band, BandParameterOffset::Enabled))->getBool())
                continue;
            const auto shape = static_cast<FilterShape> (param (parameterIndex (
                band, BandParameterOffset::Shape))->getChoiceIndex());
            if (! isCutShape (shape)) continue;
            auto* p = param (parameterIndex (band, BandParameterOffset::Slope));
            slopeEditMask_[slot] = true;
            slopeStart_[slot] = p->getUnitsValue();
            p->beginChangeGesture();
        }
        return std::any_of (slopeEditMask_.begin(), slopeEditMask_.end(),
                            [] (bool active) { return active; });
    }
    void updateSlopeEdit (float pixels, bool fine)
    {
        if (! std::isfinite (pixels)) return;
        constexpr std::array<float, 10> steps {{ 0, 6, 12, 18, 24, 30, 36, 48, 72, 96 }};
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto slot = static_cast<std::size_t> (band);
            if (! slopeEditMask_[slot]) continue;
            if (! param (parameterIndex (band, BandParameterOffset::Enabled))->getBool())
                continue;
            const auto shape = static_cast<FilterShape> (param (parameterIndex (
                band, BandParameterOffset::Shape))->getChoiceIndex());
            if (! isCutShape (shape)) continue;
            float target = slopeStart_[slot];
            if (fine)
                target = std::clamp (target + pixels * 0.1f, 0.0f, 96.0f);
            else
            {
                const auto delta = static_cast<int> (std::round (std::clamp (
                    pixels / 12.0f, -10.0f, 10.0f)));
                if (delta > 0)
                {
                    const auto it = std::upper_bound (steps.begin(), steps.end(), target + 0.001f);
                    const int index = static_cast<int> (it - steps.begin()) + delta - 1;
                    target = steps[static_cast<std::size_t> (std::clamp (index, 0, 9))];
                }
                else if (delta < 0)
                {
                    const auto it = std::lower_bound (steps.begin(), steps.end(), target - 0.001f);
                    const int index = static_cast<int> (it - steps.begin()) + delta;
                    target = steps[static_cast<std::size_t> (std::clamp (index, 0, 9))];
                }
            }
            auto* p = param (parameterIndex (band, BandParameterOffset::Slope));
            p->setValueNotifyingHost (p->toNormalised (target));
        }
        curveDirty_ = true; sync(); repaint();
    }
    void endSlopeEdit()
    {
        ++slopeGestureSerial_;
        bool changed = false;
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto slot = static_cast<std::size_t> (band);
            if (! slopeEditMask_[slot]) continue;
            auto* p = param (parameterIndex (band, BandParameterOffset::Slope));
            p->endChangeGesture();
            changed |= std::abs (p->getUnitsValue() - slopeStart_[slot]) > 0.0001f;
            slopeEditMask_[slot] = false;
        }
        if (changed) commitHistory();
    }
    void updateSlopeAbsolute (std::uint64_t token, float value)
    {
        if (token != slopeGestureSerial_ || ! std::isfinite (value)) return;
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto slot = static_cast<std::size_t> (band);
            if (! slopeEditMask_[slot]
                || ! param (parameterIndex (band, BandParameterOffset::Enabled))->getBool())
                continue;
            const auto shape = static_cast<FilterShape> (param (parameterIndex (
                band, BandParameterOffset::Shape))->getChoiceIndex());
            if (! isCutShape (shape)) continue;
            auto* p = param (parameterIndex (band, BandParameterOffset::Slope));
            const auto next = p->toNormalised (std::clamp (value, 0.0f, 96.0f));
            if (std::abs (p->getValue() - next) > 0.000001f)
                p->setValueNotifyingHost (next);
        }
        curveDirty_ = true; sync(); repaint();
    }
    void finishSlopeToken (std::uint64_t token)
    {
        if (token != 0 && token == slopeGestureSerial_) endSlopeEdit();
    }
    void showSlopeMenu()
    {
        if (selected_ < 0) return;
        const auto primary = selected_;
        const auto mask = selectedMask_;
        const auto context = ++slopeMenuSerial_;
        const auto shape = static_cast<FilterShape> (param (parameterIndex (
            primary, BandParameterOffset::Shape))->getChoiceIndex());
        if (! isCutShape (shape)) return;
        juce::PopupMenu menu;
        static constexpr int slopes[] = { 0, 6, 12, 18, 24, 30, 36, 48, 72, 96 };
        const auto current = param (parameterIndex (primary, BandParameterOffset::Slope))->getUnitsValue();
        for (int i = 0; i < 10; ++i)
            menu.addItem (i + 1, juce::String (slopes[i]) + " dB/oct", true,
                          std::abs (current - static_cast<float> (slopes[i])) < 0.001f);
        menu.addSeparator();
        menu.addSectionHeader ("Fractional slope");
        juce::Component::SafePointer<ApexQ4Editor> safe (this);
        auto row = std::make_unique<ApexQ4FractionalSlopeRow> (current);
        row->begin = [safe, primary, mask, context]() -> std::uint64_t
        {
            auto* e = safe.getComponent();
            if (e == nullptr || e->slopeMenuSerial_ != context
                || e->selected_ != primary || e->selectedMask_ != mask)
                return 0;
            return e->beginSlopeEdit() ? e->slopeGestureSerial_ : 0;
        };
        row->update = [safe] (std::uint64_t token, float value)
        {
            if (auto* e = safe.getComponent()) e->updateSlopeAbsolute (token, value);
        };
        row->finish = [safe] (std::uint64_t token)
        {
            if (auto* e = safe.getComponent()) e->finishSlopeToken (token);
        };
        menu.addCustomItem (100, std::move (row));
        auto* target = slope_.isVisible() ? static_cast<juce::Component*> (&slope_)
                                         : static_cast<juce::Component*> (&advanced_);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target),
            [safe, primary, mask, context] (int id)
        {
            auto* e = safe.getComponent();
            if (e == nullptr || e->slopeMenuSerial_ != context
                || e->selected_ != primary || e->selectedMask_ != mask
                || id < 1 || id > 10) return;
            if (e->beginSlopeEdit())
            {
                const auto token = e->slopeGestureSerial_;
                e->updateSlopeAbsolute (token, static_cast<float> (slopes[id - 1]));
                e->finishSlopeToken (token);
            }
        });
    }
    void showPlacementMenu()
    {
        if (selected_ < 0) return;
        juce::PopupMenu menu;
        const auto current = param (placementParameterIndex (selected_))->getChoiceIndex();
        for (int i = 0; i < kChannelPlacementCount; ++i)
            menu.addItem (i + 1, channelPlacementName (
                static_cast<ChannelPlacement> (i)), true, current == i);
        const auto primary = selected_;
        const auto mask = selectedMask_;
        juce::Component::SafePointer<ApexQ4Editor> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options()
            .withTargetComponent (&placement_), [safe, primary, mask] (int id)
        {
            if (auto* e = safe.getComponent(); e != nullptr && id >= 1 && id <= kChannelPlacementCount)
                e->applyBandMenuChoice (primary, mask, 2, static_cast<float> (id - 1));
        });
    }
    void clearSelectedDynamics()
    {
        invalidateDetectorMenu();
        if (selected_ < 0) return;
        // The official selected-band workflow clears ALL linked bands in
        // one undo step, while touching no static EQ gain/frequency/Q.
        // A zero-range band remains a valid static EQ node.
        for (int band = 0; band < kMaxBands; ++band)
        {
            if (! selectedMask_[static_cast<std::size_t> (band)]
                || ! param (parameterIndex (
                    band, BandParameterOffset::Enabled))->getBool())
                continue;
            auto* range = param (dynamicParameterIndex (
                band, DynamicBandOffset::Range));
            auto* enabled = param (dynamicParameterIndex (
                band, DynamicBandOffset::Enable));
            range->beginChangeGesture();
            range->setValueNotifyingHost (range->toNormalised (0.0f));
            range->endChangeGesture();
            enabled->beginChangeGesture();
            enabled->setValueNotifyingHost (0.0f);
            enabled->endChangeGesture();
        }
        commitHistory();
        sync();
        repaint();
    }
    // One hosted gesture per endpoint and one undo snapshot per drag.
    bool canEditDetector (int band) const
    {
        return band >= 0 && band < kMaxBands && selected_ == band
            && param (parameterIndex (band, BandParameterOffset::Enabled))->getBool()
            && ! param (spectralBandParameterIndex (band))->getBool();
    }
    void finishDetectorEdit (std::uint64_t token)
    {
        if (detectorEditBand_ < 0 || token == 0 || token != detectorGestureSerial_) return;
        const int band = detectorEditBand_;
        param (dynamicFreeKeyParameterIndex (band, detectorEditOffset_))->endChangeGesture();
        if (detectorEnableGesture_)
            param (dynamicFreeKeyParameterIndex (band, DynamicFreeKeyOffset::Enable))->endChangeGesture();
        detectorEditBand_ = -1;
        detectorEnableGesture_ = false;
        commitHistory();
    }
    void invalidateDetectorMenu()
    {
        ++detectorMenuSerial_;
        finishSpectralDensityEdit (spectralDensityGestureSerial_);
        detectorGraphToken_ = 0;
        finishDetectorEdit (detectorGestureSerial_);
        if (detectorGraphMode_)
        {
            detectorGraphMode_ = false;
            resized();
            repaint();
        }
    }
    bool enterDetectorGraph()
    {
        invalidateDetectorMenu();
        if (! canEditDetector (selected_) || dragBand_ >= 0 || rangeDragBand_ >= 0)
            return false;
        detectorGraphMode_ = true;
        hover_.reset();
        pendingCurveCreate_ = false;
        touchPendingBand_ = -1;
        resized(); repaint();
        return true;
    }
    juce::Rectangle<int> detectorHandle (DynamicFreeKeyOffset offset) const
    {
        if (! detectorGraphMode_ || ! canEditDetector (selected_)) return {};
        const auto hz = param (dynamicFreeKeyParameterIndex (selected_, offset))->getUnitsValue();
        const int x = juce::roundToInt (std::clamp (hzToX (hz), 22.0f,
            static_cast<float> (std::max (22, graph_.getWidth() - 22))));
        // Separate vertical lanes keep both 44px touch targets reachable
        // even when the frequency endpoints are only fractions of a Hz apart.
        const int y = graph_.getY() + (offset == DynamicFreeKeyOffset::LowHz ? 67 : 111);
        return { x - 22, y - 22, 44, 44 };
    }
    void drawDetectorGraph (juce::Graphics& g) const
    {
        if (! canEditDetector (selected_)) return;
        const auto low = param (dynamicFreeKeyParameterIndex (selected_, DynamicFreeKeyOffset::LowHz))->getUnitsValue();
        const auto high = param (dynamicFreeKeyParameterIndex (selected_, DynamicFreeKeyOffset::HighHz))->getUnitsValue();
        const bool active = param (dynamicFreeKeyParameterIndex (selected_, DynamicFreeKeyOffset::Enable))->getBool();
        const auto ink = juce::Colour (0xffc3a1e8);
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (graph_);
        const float a = hzToX (std::min (low, high));
        const float b = hzToX (std::max (low, high));
        g.setColour (ink.withAlpha (active ? 0.12f : 0.06f));
        g.fillRect (a, static_cast<float> (graph_.getY()), std::max (1.0f, b-a),
                    static_cast<float> (graph_.getHeight()));
        g.setColour (ink.withAlpha (0.75f));
        g.drawVerticalLine (juce::roundToInt (a), static_cast<float> (graph_.getY() + 47),
                           static_cast<float> (graph_.getBottom() - 25));
        g.drawVerticalLine (juce::roundToInt (b), static_cast<float> (graph_.getY() + 47),
                           static_cast<float> (graph_.getBottom() - 25));
        g.setColour (juce::Colour (0xff1b141e).withAlpha (0.95f));
        g.fillRect (graph_.getX(), graph_.getY(), graph_.getWidth(), 44);
        g.setColour (ink);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawFittedText (active ? "FREE KEY — detector range" : "FREE KEY — drag to activate",
            graph_.getX() + 7, graph_.getY() + 3, std::max (1, graph_.getWidth() - 88), 18,
            juce::Justification::centredLeft, 1);
        g.setFont (juce::FontOptions (11.0f));
        g.drawFittedText (juce::String (low, 1) + " – " + juce::String (high, 1) + " Hz",
            graph_.getX() + 7, graph_.getY() + 22, std::max (1, graph_.getWidth() - 88), 18,
            juce::Justification::centredLeft, 1);
        for (const auto offset : { DynamicFreeKeyOffset::LowHz, DynamicFreeKeyOffset::HighHz })
        {
            const auto bounds = detectorHandle (offset);
            g.setColour (juce::Colour (0xff291e29));
            g.fillRoundedRectangle (bounds.toFloat().reduced (3.0f), 8.0f);
            g.setColour (ink);
            g.drawRoundedRectangle (bounds.toFloat().reduced (3.5f), 8.0f, 1.5f);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawFittedText (offset == DynamicFreeKeyOffset::LowHz ? "LOW" : "HIGH",
                bounds.reduced (4), juce::Justification::centred, 1);
        }
    }
    bool beginDetectorGraphPointer (juce::Point<float> point)
    {
        if (! detectorGraphMode_ || ! canEditDetector (selected_)) return false;
        finishDetectorGraphPointer();
        for (const auto offset : { DynamicFreeKeyOffset::LowHz, DynamicFreeKeyOffset::HighHz })
        {
            if (! detectorHandle (offset).toFloat().contains (point)) continue;
            detectorGraphToken_ = beginDetectorEdit (offset);
            detectorGraphOriginX_ = point.x;
            detectorGraphStartHz_ = param (dynamicFreeKeyParameterIndex (selected_, offset))->getUnitsValue();
            return detectorGraphToken_ != 0;
        }
        return false;
    }
    void dragDetectorGraphPointer (float x, bool fine)
    {
        if (detectorGraphToken_ == 0 || ! std::isfinite (x)) return;
        const double dx = (x - detectorGraphOriginX_) * (fine ? 0.15 : 1.0);
        const double exponent = std::clamp (dx / std::max (1, graph_.getWidth()) * std::log (1500.0), -16.0, 16.0);
        updateDetectorEdit (detectorGraphToken_, static_cast<float> (
            detectorGraphStartHz_ * std::exp (exponent)));
    }
    void finishDetectorGraphPointer()
    {
        finishDetectorEdit (detectorGraphToken_);
        detectorGraphToken_ = 0;
        repaint();
    }
    std::uint64_t beginDetectorEdit (DynamicFreeKeyOffset offset)
    {
        finishDetectorEdit (detectorGestureSerial_);
        if (! canEditDetector (selected_)
            || (offset != DynamicFreeKeyOffset::LowHz && offset != DynamicFreeKeyOffset::HighHz)) return 0;
        detectorEditBand_ = selected_;
        detectorEditOffset_ = offset;
        auto* endpoint = param (dynamicFreeKeyParameterIndex (selected_, offset));
        endpoint->beginChangeGesture();
        if (++detectorGestureSerial_ == 0) ++detectorGestureSerial_;
        return detectorGestureSerial_;
    }
    float updateDetectorEdit (std::uint64_t token, float value)
    {
        if (token == 0 || token != detectorGestureSerial_ || detectorEditBand_ < 0)
            return value;
        const auto band = detectorEditBand_;
        auto* endpoint = param (dynamicFreeKeyParameterIndex (band, detectorEditOffset_));
        const auto old = endpoint->getUnitsValue();
        if (! canEditDetector (band) || ! std::isfinite (value)) return old;
        const bool low = detectorEditOffset_ == DynamicFreeKeyOffset::LowHz;
        const auto other = param (dynamicFreeKeyParameterIndex (band,
            low ? DynamicFreeKeyOffset::HighHz : DynamicFreeKeyOffset::LowHz))->getUnitsValue();
        const float min = low ? 5.0f : other + 0.1f;
        const float max = low ? other - 0.1f : 40000.0f;
        if (min > max) return old;
        const auto next = endpoint->toNormalised (std::clamp (value, min, max));
        if (std::abs (next - endpoint->getValue()) > 0.0000001f)
        {
            auto* enable = param (dynamicFreeKeyParameterIndex (band, DynamicFreeKeyOffset::Enable));
            if (! enable->getBool())
            {
                if (! detectorEnableGesture_)
                {
                    enable->beginChangeGesture();
                    detectorEnableGesture_ = true;
                }
                enable->setValueNotifyingHost (1.0f);
            }
            endpoint->setValueNotifyingHost (next);
            sync(); repaint();
        }
        return endpoint->getUnitsValue();
    }
    void showDynamicsTriggerMenu()
    {
        if (selected_ < 0) return;
        invalidateDetectorMenu();
        const auto context = detectorMenuSerial_;
        const int primary = selected_;
        const auto mask = selectedMask_;
        const bool filter = param (dynamicFilterParameterIndex (primary))->getBool();
        const bool freeKey = param (dynamicFreeKeyParameterIndex (
            primary, DynamicFreeKeyOffset::Enable))->getBool();
        const auto low = param (dynamicFreeKeyParameterIndex (
            primary, DynamicFreeKeyOffset::LowHz))->getUnitsValue();
        const auto high = param (dynamicFreeKeyParameterIndex (
            primary, DynamicFreeKeyOffset::HighHz))->getUnitsValue();
        const int source = param (dynamicSourceOverrideParameterIndex (primary))->getChoiceIndex();
        const bool spectral = param (spectralBandParameterIndex (primary))->getBool();
        juce::PopupMenu menu;
        menu.addSectionHeader ("DYNAMIC TRIGGER FREQUENCY");
        menu.addItem (1, "Band-limited (follow this EQ band)", ! spectral, filter && ! freeKey);
        menu.addItem (2, "Full-band (wideband key)", ! spectral, ! filter && ! freeKey);
        menu.addItem (8, "Free detector range", ! spectral, freeKey);
        menu.addItem (9, "Edit FREE range on spectrum...", ! spectral);
        static constexpr int frequencies[] = { 5, 20, 40, 80, 100, 150, 250, 400,
            600, 800, 1000, 1400, 2000, 3000, 4000, 6000, 8000, 12000, 16000, 20000, 40000 };
        juce::PopupMenu loMenu, hiMenu;
        for (int i = 0; i < 21; ++i)
        {
            const float f = static_cast<float> (frequencies[i]);
            const auto name = juce::String (frequencies[i]) + " Hz";
            loMenu.addItem (100 + i, name, f < high, std::abs (low - f) < 0.1f);
            hiMenu.addItem (200 + i, name, f > low, std::abs (high - f) < 0.1f);
        }
        menu.addSubMenu ("Low cut: " + juce::String (low, 0) + " Hz", loMenu, ! spectral);
        menu.addSubMenu ("High cut: " + juce::String (high, 0) + " Hz", hiMenu, ! spectral);
        juce::Component::SafePointer<ApexQ4Editor> safe (this);
        if (! spectral)
        {
            menu.addSectionHeader ("Low cut — drag / type Hz");
            auto addEndpoint = [&] (int id, DynamicFreeKeyOffset offset, float initial, const juce::String& title)
            {
                auto row = std::make_unique<ApexQ4DetectorFrequencyRow> (initial, title);
                row->begin = [safe, primary, mask, context, offset]() -> std::uint64_t
                {
                    auto* e = safe.getComponent();
                    if (e == nullptr || e->detectorMenuSerial_ != context
                        || e->selected_ != primary || e->selectedMask_ != mask) return 0;
                    return e->beginDetectorEdit (offset);
                };
                row->update = [safe] (std::uint64_t token, float value)
                {
                    if (auto* e = safe.getComponent()) return e->updateDetectorEdit (token, value);
                    return value;
                };
                row->finish = [safe] (std::uint64_t token)
                {
                    if (auto* e = safe.getComponent()) e->finishDetectorEdit (token);
                };
                menu.addCustomItem (id, std::move (row));
            };
            addEndpoint (301, DynamicFreeKeyOffset::LowHz, low, "Detector low cut");
            menu.addSectionHeader ("High cut — drag / type Hz");
            addEndpoint (302, DynamicFreeKeyOffset::HighHz, high, "Detector high cut");
        }
        menu.addSeparator();
        menu.addSectionHeader ("DYNAMIC EQ SOURCE — THIS BAND");
        menu.addItem (6, "Inherit global source", ! spectral, source == 0);
        menu.addItem (3, "Internal program signal", ! spectral, source == 1);
        menu.addItem (4, "External sidechain bus", ! spectral, source == 2);
        if (spectral)
            menu.addItem (7, "Spectral source routing is separate", false);
        menu.addSeparator();
        menu.addItem (5, "Clear selected band's dynamics");
        menu.showMenuAsync (juce::PopupMenu::Options()
            .withTargetComponent (&dynFilter_), [safe, primary, mask, context] (int id)
        {
            auto* e = safe.getComponent();
            if (e == nullptr || e->detectorMenuSerial_ != context
                || e->selected_ != primary || e->selectedMask_ != mask
                || ! e->param (parameterIndex (primary, BandParameterOffset::Enabled))->getBool())
                return;
            e->invalidateDetectorMenu();
            const bool isSpectral = e->param (spectralBandParameterIndex (primary))->getBool();
            auto write = [e] (int index, float units)
            {
                auto* p = e->param (index);
                const auto next = p->toNormalised (units);
                if (std::abs (p->getValue() - next) < 0.000001f) return;
                p->beginChangeGesture();
                p->setValueNotifyingHost (next);
                p->endChangeGesture();
            };
            if (! isSpectral && (id == 1 || id == 2 || id == 8
                || (id >= 100 && id < 121) || (id >= 200 && id < 221)))
            {
                const auto enable = dynamicFreeKeyParameterIndex (primary, DynamicFreeKeyOffset::Enable);
                if (id == 1 || id == 2)
                {
                    write (dynamicFilterParameterIndex (primary), id == 1 ? 1.0f : 0.0f);
                    write (enable, 0.0f);
                }
                else
                {
                    if (id >= 100 && id < 121)
                    {
                        const auto f = static_cast<float> (frequencies[id - 100]);
                        if (f >= e->param (dynamicFreeKeyParameterIndex (
                                primary, DynamicFreeKeyOffset::HighHz))->getUnitsValue()) return;
                        write (dynamicFreeKeyParameterIndex (primary, DynamicFreeKeyOffset::LowHz), f);
                    }
                    if (id >= 200 && id < 221)
                    {
                        const auto f = static_cast<float> (frequencies[id - 200]);
                        if (f <= e->param (dynamicFreeKeyParameterIndex (
                                primary, DynamicFreeKeyOffset::LowHz))->getUnitsValue()) return;
                        write (dynamicFreeKeyParameterIndex (primary, DynamicFreeKeyOffset::HighHz), f);
                    }
                    write (enable, 1.0f);
                }
                e->commitHistory();
            }
            if ((id == 3 || id == 4 || id == 6)
                && ! e->param (spectralBandParameterIndex (primary))->getBool())
            {
                write (dynamicSourceOverrideParameterIndex (primary),
                       id == 6 ? 0.0f : id == 3 ? 1.0f : 2.0f);
                e->commitHistory();
            }
            if (id == 5) e->clearSelectedDynamics();
            if (id == 9 && ! isSpectral) e->enterDetectorGraph();
            e->sync(); e->repaint();
        });
    }
    bool canEditSpectralDensity (int band) const
    {
        return band >= 0 && band < kMaxBands && band == selected_
            && param (parameterIndex (band, BandParameterOffset::Enabled))->getBool()
            && param (spectralBandParameterIndex (band))->getBool();
    }
    std::uint64_t beginSpectralDensityEdit()
    {
        finishSpectralDensityEdit (spectralDensityGestureSerial_);
        if (! canEditSpectralDensity (selected_)) return 0;
        spectralDensityEditBand_ = selected_;
        param (spectralOverrideParameterIndex (selected_, SpectralOverrideOffset::Density))->beginChangeGesture();
        if (++spectralDensityGestureSerial_ == 0) ++spectralDensityGestureSerial_;
        return spectralDensityGestureSerial_;
    }
    float updateSpectralDensityEdit (std::uint64_t token, float percent)
    {
        if (token == 0 || token != spectralDensityGestureSerial_ || spectralDensityEditBand_ < 0)
            return percent;
        const int band = spectralDensityEditBand_;
        auto* value = param (spectralOverrideParameterIndex (band, SpectralOverrideOffset::Density));
        auto* overrideParam = param (spectralOverrideParameterIndex (band, SpectralOverrideOffset::DensityOverride));
        const auto effective = overrideParam->getBool() ? value->getUnitsValue()
            : param (kSpectralDensityParameter)->getUnitsValue();
        if (! canEditSpectralDensity (band) || ! std::isfinite (percent))
            return effective * 100.0f;
        const auto next = std::clamp (percent * 0.01f, 0.0f, 1.0f);
        // A click without changing the inherited value must not create an override.
        if (std::abs (next - effective) > 0.0000001f)
        {
            value->setValueNotifyingHost (value->toNormalised (next));
            if (! overrideParam->getBool())
            {
                if (! spectralDensityOverrideGesture_)
                {
                    overrideParam->beginChangeGesture();
                    spectralDensityOverrideGesture_ = true;
                }
                overrideParam->setValueNotifyingHost (1.0f);
            }
            sync(); repaint();
        }
        return (overrideParam->getBool() ? value->getUnitsValue()
            : param (kSpectralDensityParameter)->getUnitsValue()) * 100.0f;
    }
    void finishSpectralDensityEdit (std::uint64_t token)
    {
        if (token == 0 || token != spectralDensityGestureSerial_ || spectralDensityEditBand_ < 0)
            return;
        const int band = spectralDensityEditBand_;
        param (spectralOverrideParameterIndex (band, SpectralOverrideOffset::Density))->endChangeGesture();
        if (spectralDensityOverrideGesture_)
            param (spectralOverrideParameterIndex (band, SpectralOverrideOffset::DensityOverride))->endChangeGesture();
        spectralDensityEditBand_ = -1;
        spectralDensityOverrideGesture_ = false;
        commitHistory();
    }
    void showSpectralOptionsMenu()
    {
        if (selected_ < 0) return;
        invalidateDetectorMenu();
        const auto context = detectorMenuSerial_;
        const int band = selected_;
        const auto mask = selectedMask_;
        const auto local = [this, band] (SpectralOverrideOffset offset)
        { return param (spectralOverrideParameterIndex (band, offset)); };
        const bool densityLocal = local (SpectralOverrideOffset::DensityOverride)->getBool();
        const bool tiltLocal = local (SpectralOverrideOffset::TiltOverride)->getBool();
        const auto density = densityLocal ? local (SpectralOverrideOffset::Density)->getUnitsValue()
            : param (kSpectralDensityParameter)->getUnitsValue();
        const bool tilt = tiltLocal ? local (SpectralOverrideOffset::Tilt)->getBool()
            : param (kSpectralTiltParameter)->getBool();
        juce::PopupMenu menu;
        menu.addSectionHeader ("SPECTRAL DENSITY — THIS BAND");
        menu.addItem (1, "Inherit global density", true, ! densityLocal);
        juce::Component::SafePointer<ApexQ4Editor> safe (this);
        auto row = std::make_unique<ApexQ4DetectorFrequencyRow> (density * 100.0f, "Spectral Density", true);
        row->begin = [safe, band, mask, context]() -> std::uint64_t
        {
            auto* e = safe.getComponent();
            if (! e || e->detectorMenuSerial_ != context || e->selected_ != band || e->selectedMask_ != mask)
                return 0;
            return e->beginSpectralDensityEdit();
        };
        row->update = [safe] (std::uint64_t token, float percent)
        {
            if (auto* e = safe.getComponent()) return e->updateSpectralDensityEdit (token, percent);
            return percent;
        };
        row->finish = [safe] (std::uint64_t token)
        {
            if (auto* e = safe.getComponent()) e->finishSpectralDensityEdit (token);
        };
        menu.addSectionHeader ("Density — drag / type %");
        menu.addCustomItem (301, std::move (row));
        for (int i = 0; i <= 10; ++i)
            menu.addItem (100 + i, juce::String (i * 10) + "%", true,
                densityLocal && std::abs (density - i * 0.1f) < 0.001f);
        menu.addSeparator();
        menu.addSectionHeader ("SPECTRAL TILT — THIS BAND");
        menu.addItem (2, "Inherit global tilt", true, ! tiltLocal);
        menu.addItem (3, "Tilt off", true, tiltLocal && ! tilt);
        menu.addItem (4, "Tilt on (+3 dB/oct)", true, tiltLocal && tilt);
        menu.addSeparator();
        menu.addSectionHeader ("SPECTRAL ATTACK / RELEASE");
        const bool adaptive = param (spectralAdaptiveTimingParameterIndex (band))->getBool();
        menu.addItem (6, "Manual timing", true, ! adaptive);
        menu.addItem (7, "Adaptive timing", true, adaptive);
        menu.addSeparator();
        menu.addItem (5, "Spectral processing needs host reprepare", false);
        auto* target = dynFilter_.isVisible() ? static_cast<juce::Component*> (&dynFilter_)
                                            : static_cast<juce::Component*> (&advanced_);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target),
            [safe, band, mask, context] (int id)
        {
            auto* e = safe.getComponent();
            if (! e || e->detectorMenuSerial_ != context || e->selected_ != band
                || e->selectedMask_ != mask || ! e->param (parameterIndex (
                    band, BandParameterOffset::Enabled))->getBool()
                || ! e->param (spectralBandParameterIndex (band))->getBool()) return;
            e->invalidateDetectorMenu();
            auto write = [e, band] (SpectralOverrideOffset offset, float units)
            {
                auto* p = e->param (spectralOverrideParameterIndex (band, offset));
                const auto next = p->toNormalised (units);
                if (std::abs (p->getValue() - next) < 0.0000001f) return;
                p->beginChangeGesture(); p->setValueNotifyingHost (next); p->endChangeGesture();
            };
            if (id == 1) write (SpectralOverrideOffset::DensityOverride, 0.0f);
            if (id >= 100 && id <= 110)
            {
                write (SpectralOverrideOffset::Density, (id - 100) * 0.1f);
                write (SpectralOverrideOffset::DensityOverride, 1.0f);
            }
            if (id == 2) write (SpectralOverrideOffset::TiltOverride, 0.0f);
            if (id == 3 || id == 4)
            {
                write (SpectralOverrideOffset::Tilt, id == 4 ? 1.0f : 0.0f);
                write (SpectralOverrideOffset::TiltOverride, 1.0f);
            }
            if (id == 6 || id == 7)
            {
                auto* p = e->param (spectralAdaptiveTimingParameterIndex (band));
                const float next = id == 7 ? 1.0f : 0.0f;
                if (p->getValue() != next)
                {
                    p->beginChangeGesture(); p->setValueNotifyingHost (next); p->endChangeGesture();
                }
            }
            e->commitHistory(); e->sync(); e->repaint();
        });
    }
    void showAdvancedMenu()
    {
        if (selected_ < 0) return;
        juce::PopupMenu menu;
        menu.addItem (1, "Toggle Dynamic EQ");
        menu.addItem (2, "Toggle Spectral Dynamics");
        menu.addItem (3, "Solo: use HOLD control on band strip", false);
        menu.addItem (4, "Reset selected band");
        menu.addItem (5, "Delete band");
        menu.addSeparator();
        menu.addItem (9, "Open dynamic EQ controls...");
        menu.addItem (12, "Dynamic trigger / sidechain...");
        menu.addItem (15, "Spectral density / tilt...", param (spectralBandParameterIndex (selected_))->getBool());
        menu.addItem (13, "Clear selected band's dynamics");
        menu.addItem (14, "AUTO dynamic threshold (signal-adaptive)",
                      true, param (dynamicAutoThresholdParameterIndex (
                          selected_))->getBool());
        menu.addSectionHeader ("KEYBOARD — WHEN CANVAS HAS FOCUS");
        menu.addItem (31, "Arrow keys: freq (semi) / gain (dB)", false);
        menu.addItem (32, "Shift+arrows: fine adjustments", false);
        menu.addItem (33, "Delete: remove selected / linked bands", false);
        menu.addItem (34, "Ctrl+Z / Ctrl+Y: undo / redo", false);
        menu.addSeparator();
        menu.addItem (10, "Touch multi-select (tap to link bands)", true,
                      touchMultiSelectMode_);
        menu.addItem (11, "Unlink other bands", selectedCount() > 1);
        menu.addSeparator();
        menu.addItem (6, "Filter slope...");
        menu.addItem (7, "Channel placement...");
        menu.addItem (8, "Filter shape...");
        menu.addSeparator();
        menu.addItem (40, "Premium workspace (preview)", true, premiumLayout_);
        juce::Component::SafePointer<ApexQ4Editor> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options()
            .withTargetComponent (&advanced_), [safe] (int id)
        {
            if (auto* e = safe.getComponent(); e != nullptr && e->selected_ >= 0)
            {
                const int band = e->selected_;
                if (id == 1)
                    e->toggleParameter (dynamicParameterIndex (
                        band, DynamicBandOffset::Enable));
                else if (id == 2)
                    e->toggleParameter (spectralBandParameterIndex (band));
                else if (id == 4)
                {
                    e->setUnits (parameterIndex (band,
                        BandParameterOffset::Gain), 0.0f);
                    e->setUnits (parameterIndex (band,
                        BandParameterOffset::Q), 1.0f);
                    e->commitHistory();
                }
                else if (id == 5)
                {
                    e->setUnits (parameterIndex (band,
                        BandParameterOffset::Enabled), 0.0f);
                    e->select (-1);
                    e->commitHistory();
                }
                else if (id == 9)
                    e->setDynamicExpanded (true);
                else if (id == 12)
                    e->showDynamicsTriggerMenu();
                else if (id == 15)
                    e->showSpectralOptionsMenu();
                else if (id == 13)
                    e->clearSelectedDynamics();
                else if (id == 14)
                {
                    e->toggleParameter (dynamicAutoThresholdParameterIndex (
                        band));
                    e->commitHistory();
                }
                else if (id == 10)
                    e->setTouchMultiSelectMode (! e->touchMultiSelectMode_);
                else if (id == 11)
                    e->select (band);
                else if (id == 6)
                    e->showSlopeMenu();
                else if (id == 7)
                    e->showPlacementMenu();
                else if (id == 8)
                    e->showShapeMenu();
                else if (id == 40)
                    e->setPremiumLayout (! e->premiumLayout_);
                e->curveDirty_ = true; e->sync(); e->repaint();
            }
        });
    }
    void openGraphContext (int band)
    {
        juce::PopupMenu menu;
        if (band >= 0)
        {
            menu.addItem (1, "Bypass band");
            menu.addItem (2, "Delete band");
            menu.addItem (3, "Dynamic EQ on/off");
        }
        menu.addItem (4, "Add new EQ band");
        juce::Component::SafePointer<ApexQ4Editor> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options()
            .withTargetComponent (this), [safe, band] (int id)
        {
            if (auto* e = safe.getComponent(); e != nullptr)
            {
                if (band >= 0 && id == 1)
                    e->toggleParameter (parameterIndex (
                        band, BandParameterOffset::Bypass));
                if (band >= 0 && id == 2)
                {
                    e->setUnits (parameterIndex (band,
                        BandParameterOffset::Enabled), 0.0f);
                    e->select (-1);
                    e->commitHistory();
                }
                if (band >= 0 && id == 3)
                    e->toggleParameter (dynamicParameterIndex (
                        band, DynamicBandOffset::Enable));
                if (id == 4)
                    e->createBand ({ static_cast<float> (e->getWidth()) * 0.5f,
                                    static_cast<float> (e->graph_.getCentreY()) });
                e->curveDirty_ = true; e->repaint();
            }
        });
    }
    using Snapshot = std::array<float, kNumParameters>;
    Snapshot capture() const
    {
        Snapshot s {};
        for (int i = 0; i < kNumParameters; ++i)
            s[static_cast<std::size_t> (i)] = param (i)->getValue();
        return s;
    }
    void restore (const Snapshot& s)
    {
        for (int i = 0; i < kNumParameters; ++i)
            if (param (i)->getValue() != s[static_cast<std::size_t> (i)])
                param (i)->setValueNotifyingHost (s[static_cast<std::size_t> (i)]);
        curveDirty_ = true; sync(); repaint();
    }
    void commitHistory()
    {
        const auto state = capture();
        if (historyCount_ > 0 && state == history_[static_cast<std::size_t> (historyPosition_)])
            return;
        if (historyPosition_ + 1 < historyCount_)
            historyCount_ = historyPosition_ + 1;
        if (historyCount_ == static_cast<int> (history_.size()))
        {
            std::move (history_.begin() + 1, history_.end(), history_.begin());
            --historyCount_;
            --historyPosition_;
        }
        history_[static_cast<std::size_t> (historyCount_)] = state;
        historyPosition_ = historyCount_++;
    }
    void historyStep (int offset)
    {
        invalidateDetectorMenu();
        ++slopeMenuSerial_;
        slope_.cancelPointer();
        endSlopeEdit();
        if (historyCount_ == 0) return;
        const int index = juce::jlimit (0, historyCount_ - 1, historyPosition_ + offset);
        historyPosition_ = index;
        restore (history_[static_cast<std::size_t> (index)]);
    }
    void copySnapshot()
    {
        compareCopy_ = capture();
        hasCopy_ = true;
    }
    void switchCompare()
    {
        invalidateDetectorMenu();
        ++slopeMenuSerial_;
        slope_.cancelPointer();
        endSlopeEdit();
        if (! hasCopy_) { copySnapshot(); return; }
        auto current = capture();
        restore (compareCopy_);
        compareCopy_ = current;
    }
    // Original APEX starting points; not imported third-party preset data.
    // A preset changes the band bank only, preserving output, global bypass,
    // processing phase, character, detector routing and spectral latency arm.
    struct FactoryBand
    {
        FilterShape shape;
        float hz, gain, q;
        float slope = 12.0f;
        float attenuation = 0.0f;
        float threshold = -24.0f;
        float spectralDensity = -1.0f; // negative means conventional dynamic EQ
    };
    static constexpr int firstSpectralPreset = 60;
    inline static constexpr std::array<const char*, 66> factoryNames {{
        "Vocal Foundation", "Lead Vocal Air", "Vocal Mud Control",
        "Vocal Presence Control", "Vocal De-ess Dynamic", "Vocal Warmth",
        "Kick Definition", "Bass Clarity", "Guitar Body", "Keys Air",
        "Mix Bus Gentle", "Rumble Cleanup",
        "Rap Lead Focus",
        "Rap Double Tuck",
        "Adlib Telephone",
        "Pop Lead Polish",
        "Breathy Vocal Balance",
        "Deep Voice Clarity",
        "Bright Voice Softener",
        "Backing Vocal Space",
        "Vocal Bus Cohesion",
        "Plosive Control",
        "Nasal Vocal Control",
        "Vocal Boxiness Control",
        "Spoken Word Clean",
        "Air Without Sibilance",
        "Kick Sub Weight",
        "Snare Crack",
        "Snare Ring Control",
        "Hi Hat Smooth",
        "Overhead Balance",
        "Tom Punch",
        "Drum Bus Tame",
        "808 Sub Control",
        "Electric Bass Punch",
        "Bass Mid Translation",
        "Bass Boom Control",
        "Synth Bass Slot",
        "Acoustic Guitar Clean",
        "Electric Guitar Edge",
        "Piano Balance",
        "Piano Hammer Tame",
        "Synth Pad Space",
        "Strings Smooth",
        "Brass Presence",
        "Pluck Definition",
        "Master Air",
        "Master Low Balance",
        "Master Warmth",
        "Mix Presence Polish",
        "Mix Harshness Tame",
        "Master Sub Cleanup",
        "Mix Broad Tilt",
        "Dynamic Low Mud",
        "Dynamic Upper Mid",
        "Dynamic Sibilance High",
        "Dynamic Low Shelf",
        "Dynamic High Shelf",
        "Hum 60 Hz Cleanup",
        "Band Limited Monitor",
        "Spectral Vocal Resonance", "Spectral De-ess",
        "Spectral Low Mid Cleanup", "Spectral Presence Softener",
        "Spectral Cymbal Smooth", "Spectral Mix Polish"
    }};
    bool spectralPresetsReady() const noexcept
    {
        return processor_.isSpectralModeArmedForTesting()
            && ! processor_.isSpectralRepreparePendingForTesting();
    }
    bool loadFactoryPreset (int index)
    {
        if (index < 0 || index >= static_cast<int> (factoryNames.size()))
            return false;
        // Never silently fall back to conventional dynamics for a spectral recipe.
        if (index >= firstSpectralPreset && ! spectralPresetsReady())
            return false;
        invalidateDetectorMenu();
        ++slopeMenuSerial_;
        slope_.cancelPointer();
        endSlopeEdit();
        if (auditionHolding_)
        {
            processor_.endAudition (auditionToken_);
            keyHolding_ = auditionHolding_ = false;
        }
        select (-1);
        commitHistory();
        auto target = capture();
        const auto defaults = [&](int id)
        {
            target[static_cast<std::size_t> (id)] = param (id)->getDefaultValue();
        };
        const auto put = [&](int id, float units)
        {
            target[static_cast<std::size_t> (id)] = param (id)->toNormalised (units);
        };
        // Reset every per-band parameter, including disabled slots, before
        // writing a recipe. No stale spectral / detector flags on reused bands.
        for (int band = 0; band < kMaxBands; ++band)
        {
            for (int j = 0; j < kParametersPerBand; ++j)
                defaults (parameterIndex (band, static_cast<BandParameterOffset> (j)));
            for (int j = 0; j < kDynamicParametersPerBand; ++j)
                defaults (dynamicParameterIndex (band, static_cast<DynamicBandOffset> (j)));
            for (int j = 0; j < kDynamicFreeKeyParametersPerBand; ++j)
                defaults (dynamicFreeKeyParameterIndex (band, static_cast<DynamicFreeKeyOffset> (j)));
            for (int j = 0; j < kSpectralOverrideParametersPerBand; ++j)
                defaults (spectralOverrideParameterIndex (band, static_cast<SpectralOverrideOffset> (j)));
            defaults (placementParameterIndex (band));
            defaults (dynamicFilterParameterIndex (band));
            defaults (dynamicAutoThresholdParameterIndex (band));
            defaults (dynamicSourceOverrideParameterIndex (band));
            defaults (spectralAdaptiveTimingParameterIndex (band));
            put (parameterIndex (band, BandParameterOffset::Enabled), 0.0f);
            put (parameterIndex (band, BandParameterOffset::Bypass), 0.0f);
            put (dynamicParameterIndex (band, DynamicBandOffset::Enable), 0.0f);
            put (spectralBandParameterIndex (band), 0.0f);
        }
        int band = 0;
        const auto add = [&](FactoryBand b)
        {
            if (band >= kMaxBands) return;
            const int slot = band++;
            put (parameterIndex (slot, BandParameterOffset::Shape), static_cast<float> (b.shape));
            put (parameterIndex (slot, BandParameterOffset::Frequency), b.hz);
            put (parameterIndex (slot, BandParameterOffset::Gain), b.gain);
            put (parameterIndex (slot, BandParameterOffset::Q), b.q);
            put (parameterIndex (slot, BandParameterOffset::Slope), b.slope);
            put (placementParameterIndex (slot), static_cast<float> (ChannelPlacement::Stereo));
            if (b.attenuation > 0.0f)
            {
                // Positive HOST range means downward attenuation; display
                // sign is inverted by the editor, exactly like manual edits.
                put (dynamicParameterIndex (slot, DynamicBandOffset::Range), b.attenuation);
                put (dynamicParameterIndex (slot, DynamicBandOffset::Threshold), b.threshold);
                put (dynamicAutoThresholdParameterIndex (slot), 0.0f);
                put (dynamicFilterParameterIndex (slot), 1.0f);
                put (dynamicParameterIndex (slot, DynamicBandOffset::Enable), 1.0f);
                if (b.spectralDensity >= 0.0f)
                {
                    put (spectralBandParameterIndex (slot), 1.0f);
                    put (spectralOverrideParameterIndex (slot, SpectralOverrideOffset::DensityOverride), 1.0f);
                    put (spectralOverrideParameterIndex (slot, SpectralOverrideOffset::Density), b.spectralDensity);
                    put (spectralOverrideParameterIndex (slot, SpectralOverrideOffset::TiltOverride), 1.0f);
                    put (spectralOverrideParameterIndex (slot, SpectralOverrideOffset::Tilt), 1.0f);
                    put (spectralAdaptiveTimingParameterIndex (slot), 1.0f);
                    put (dynamicAutoThresholdParameterIndex (slot), 1.0f);
                }
            }
            put (parameterIndex (slot, BandParameterOffset::Enabled), 1.0f);
        };
        using F = FilterShape;
        switch (index)
        {
            case 0: add ({ F::LowCut, 75, 0, 0.707f }); add ({ F::Bell, 260, -2, 1.1f }); add ({ F::HighShelf, 11000, 1.5f, 0.7f }); break;
            case 1: add ({ F::LowCut, 85, 0, 0.707f }); add ({ F::Bell, 350, -1.5f, 1.2f }); add ({ F::HighShelf, 12000, 3, 0.7f }); break;
            case 2: add ({ F::Bell, 220, -2.5f, 1.1f }); add ({ F::Bell, 480, -1.5f, 1.5f }); break;
            case 3: add ({ F::Bell, 3200, 0, 2.0f, 12, 3.0f, -22 }); break;
            case 4: add ({ F::Bell, 6800, 0, 2.5f, 12, 5.0f, -24 }); break;
            case 5: add ({ F::LowCut, 60, 0, 0.707f }); add ({ F::Bell, 160, 1.5f, 0.8f }); add ({ F::HighShelf, 9000, -1, 0.7f }); break;
            case 6: add ({ F::LowCut, 28, 0, 0.707f }); add ({ F::Bell, 65, 2, 1.1f }); add ({ F::Bell, 350, -2, 1.4f }); add ({ F::Bell, 3500, 1.5f, 1.1f }); break;
            case 7: add ({ F::LowCut, 28, 0, 0.707f }); add ({ F::Bell, 240, -2, 1.2f }); add ({ F::Bell, 900, 1.5f, 1.0f }); break;
            case 8: add ({ F::LowCut, 90, 0, 0.707f }); add ({ F::Bell, 220, 1, 0.9f }); add ({ F::Bell, 2800, -1.5f, 1.8f }); break;
            case 9: add ({ F::LowCut, 50, 0, 0.707f }); add ({ F::Bell, 350, -1, 1.0f }); add ({ F::HighShelf, 9000, 1.5f, 0.7f }); break;
            case 10: add ({ F::LowShelf, 100, 0.7f, 0.7f }); add ({ F::Bell, 300, -0.7f, 1.0f }); add ({ F::HighShelf, 12000, 0.8f, 0.7f }); break;
            case 11: add ({ F::LowCut, 35, 0, 0.707f, 24 }); break;
            case 12: add ({ F::LowCut, 85, 0, 0.707f }); add ({ F::Bell, 230, -2.5f, 1.1f }); add ({ F::Bell, 2400, 1.5f, 0.9f }); add ({ F::HighShelf, 10500, 1.5f, 0.7f }); break;
            case 13: add ({ F::LowCut, 120, 0, 0.707f }); add ({ F::Bell, 2500, -2, 1.1f }); add ({ F::HighShelf, 9500, -1.5f, 0.7f }); break;
            case 14: add ({ F::LowCut, 350, 0, 0.707f, 24 }); add ({ F::HighCut, 4200, 0, 0.707f, 24 }); add ({ F::Bell, 1500, 2, 1.0f }); break;
            case 15: add ({ F::LowCut, 75, 0, 0.707f }); add ({ F::Bell, 320, -1.5f, 1.2f }); add ({ F::Bell, 4500, 0, 2.0f, 12, 2.5f, -22 }); add ({ F::HighShelf, 12500, 2, 0.7f }); break;
            case 16: add ({ F::LowCut, 95, 0, 0.707f }); add ({ F::Bell, 7200, 0, 2.5f, 12, 3.5f, -26 }); add ({ F::HighShelf, 13000, -1.5f, 0.7f }); break;
            case 17: add ({ F::LowCut, 55, 0, 0.707f }); add ({ F::Bell, 180, -2, 1.0f }); add ({ F::Bell, 2800, 1.5f, 0.9f }); break;
            case 18: add ({ F::Bell, 3000, 0, 1.5f, 12, 3.0f, -24 }); add ({ F::HighShelf, 9500, -1.5f, 0.7f }); break;
            case 19: add ({ F::LowCut, 125, 0, 0.707f }); add ({ F::Bell, 400, -2, 1.2f }); add ({ F::Bell, 2200, -1.5f, 1.0f }); add ({ F::HighShelf, 10000, 1, 0.7f }); break;
            case 20: add ({ F::LowCut, 65, 0, 0.707f }); add ({ F::Bell, 290, -1, 1.0f }); add ({ F::HighShelf, 11500, 1, 0.7f }); break;
            case 21: add ({ F::LowCut, 65, 0, 0.707f }); add ({ F::LowShelf, 125, 0, 0.8f, 12, 5.0f, -20 }); break;
            case 22: add ({ F::Bell, 950, 0, 2.4f, 12, 3.5f, -22 }); break;
            case 23: add ({ F::Bell, 480, -1, 1.3f }); add ({ F::Bell, 680, 0, 2.2f, 12, 3.0f, -24 }); break;
            case 24: add ({ F::LowCut, 90, 0, 0.707f }); add ({ F::Bell, 260, -2, 1.2f }); add ({ F::Bell, 3300, 1, 1.0f }); break;
            case 25: add ({ F::Bell, 6200, 0, 2.8f, 12, 4.0f, -24 }); add ({ F::HighShelf, 14500, 2, 0.7f }); break;
            case 26: add ({ F::LowCut, 25, 0, 0.707f }); add ({ F::Bell, 48, 2.5f, 1.1f }); add ({ F::Bell, 230, -2, 1.2f }); break;
            case 27: add ({ F::LowCut, 90, 0, 0.707f }); add ({ F::Bell, 200, 1.5f, 1.1f }); add ({ F::Bell, 4200, 2, 1.3f }); break;
            case 28: add ({ F::Bell, 780, 0, 4.0f, 12, 4.0f, -20 }); break;
            case 29: add ({ F::LowCut, 350, 0, 0.707f }); add ({ F::Bell, 7800, 0, 2.0f, 12, 3.5f, -25 }); break;
            case 30: add ({ F::LowCut, 90, 0, 0.707f }); add ({ F::Bell, 3500, -1, 1.2f }); add ({ F::HighShelf, 12000, 1, 0.7f }); break;
            case 31: add ({ F::LowCut, 45, 0, 0.707f }); add ({ F::Bell, 110, 2, 1.0f }); add ({ F::Bell, 430, -2, 1.4f }); break;
            case 32: add ({ F::Bell, 300, -1, 1.0f }); add ({ F::HighShelf, 7500, 0, 0.8f, 12, 2.0f, -16 }); break;
            case 33: add ({ F::LowCut, 23, 0, 0.707f }); add ({ F::Bell, 45, 0, 1.0f, 12, 3.0f, -18 }); add ({ F::HighCut, 11000, 0, 0.707f }); break;
            case 34: add ({ F::LowCut, 35, 0, 0.707f }); add ({ F::Bell, 95, 1.5f, 1.0f }); add ({ F::Bell, 320, -1.5f, 1.2f }); add ({ F::Bell, 1800, 1.5f, 0.9f }); break;
            case 35: add ({ F::Bell, 700, 2, 0.9f }); add ({ F::Bell, 1800, 1, 1.1f }); break;
            case 36: add ({ F::Bell, 95, 0, 1.1f, 12, 4.0f, -20 }); break;
            case 37: add ({ F::LowCut, 28, 0, 0.707f }); add ({ F::Bell, 65, -1.5f, 1.2f }); add ({ F::Bell, 220, -2, 1.0f }); break;
            case 38: add ({ F::LowCut, 85, 0, 0.707f }); add ({ F::Bell, 220, -1.5f, 1.1f }); add ({ F::HighShelf, 10000, 1.5f, 0.7f }); break;
            case 39: add ({ F::LowCut, 95, 0, 0.707f }); add ({ F::Bell, 350, -2, 1.2f }); add ({ F::Bell, 2200, 1.5f, 1.0f }); add ({ F::HighCut, 10000, 0, 0.707f }); break;
            case 40: add ({ F::LowCut, 40, 0, 0.707f }); add ({ F::Bell, 280, -1.5f, 1.0f }); add ({ F::HighShelf, 10000, 1, 0.7f }); break;
            case 41: add ({ F::Bell, 2800, 0, 1.8f, 12, 3.0f, -22 }); break;
            case 42: add ({ F::LowCut, 130, 0, 0.707f }); add ({ F::Bell, 2800, -1.5f, 0.9f }); break;
            case 43: add ({ F::LowCut, 75, 0, 0.707f }); add ({ F::Bell, 4300, 0, 1.8f, 12, 3.0f, -24 }); break;
            case 44: add ({ F::LowCut, 70, 0, 0.707f }); add ({ F::Bell, 400, -1.5f, 1.2f }); add ({ F::Bell, 1700, 1.5f, 0.9f }); break;
            case 45: add ({ F::LowCut, 100, 0, 0.707f }); add ({ F::Bell, 650, -1, 1.3f }); add ({ F::HighShelf, 8500, 1.5f, 0.7f }); break;
            case 46: add ({ F::HighShelf, 14000, 0.8f, 0.7f }); break;
            case 47: add ({ F::LowShelf, 95, -0.8f, 0.7f }); add ({ F::Bell, 270, -0.5f, 1.0f }); break;
            case 48: add ({ F::LowShelf, 140, 0.6f, 0.7f }); add ({ F::HighShelf, 10000, -0.5f, 0.7f }); break;
            case 49: add ({ F::Bell, 1800, 0.7f, 0.8f }); add ({ F::HighShelf, 12000, 0.5f, 0.7f }); break;
            case 50: add ({ F::Bell, 3600, 0, 1.5f, 12, 1.5f, -14 }); break;
            case 51: add ({ F::LowCut, 22, 0, 0.707f, 12 }); break;
            case 52: add ({ F::LowShelf, 160, -0.5f, 0.7f }); add ({ F::HighShelf, 7000, 0.5f, 0.7f }); break;
            case 53: add ({ F::Bell, 240, 0, 1.2f, 12, 3.0f, -20 }); break;
            case 54: add ({ F::Bell, 2500, 0, 1.7f, 12, 3.0f, -22 }); break;
            case 55: add ({ F::Bell, 8500, 0, 2.5f, 12, 4.0f, -25 }); break;
            case 56: add ({ F::LowShelf, 110, 0, 0.7f, 12, 3.0f, -18 }); break;
            case 57: add ({ F::HighShelf, 8500, 0, 0.7f, 12, 2.5f, -22 }); break;
            case 58: add ({ F::Notch, 60, 0, 10.0f }); add ({ F::Notch, 120, 0, 10.0f }); break;
            case 59: add ({ F::LowCut, 300, 0, 0.707f, 24 }); add ({ F::HighCut, 3400, 0, 0.707f, 24 }); break;
            case 60: add ({ F::Bell, 2400, 0, 1.3f, 12, 3.0f, -24, 0.60f }); break;
            case 61: add ({ F::Bell, 6800, 0, 2.2f, 12, 4.0f, -26, 0.70f }); break;
            case 62: add ({ F::Bell, 320, 0, 1.0f, 12, 3.0f, -24, 0.55f }); break;
            case 63: add ({ F::Bell, 3900, 0, 1.5f, 12, 2.5f, -24, 0.65f }); break;
            case 64: add ({ F::HighShelf, 7500, 0, 0.8f, 12, 3.0f, -24, 0.75f }); break;
            case 65: add ({ F::Bell, 420, 0, 0.9f, 12, 1.2f, -20, 0.40f }); add ({ F::Bell, 3100, 0, 1.1f, 12, 1.5f, -20, 0.45f }); break;
            default: return false;
        }
        applyPresetSnapshot (target);
        rememberPreset (index + 100, factoryNames[static_cast<std::size_t> (index)]);
        return true;
    }
    void applyPresetSnapshot (const Snapshot& target)
    {
        const auto write = [&](int id, float value)
        {
            auto* p = param (id);
            if (p->getValue() == value) return;
            p->beginChangeGesture();
            p->setValueNotifyingHost (value);
            p->endChangeGesture();
        };
        // Disable old bands before changing their coefficients; enable the
        // finished new bank last. Reuse the existing DSP smoothing path.
        for (int i = 0; i < kMaxBands; ++i)
            write (parameterIndex (i, BandParameterOffset::Enabled), 0.0f);
        for (int id = 0; id < kNumParameters; ++id)
        {
            if (id < kBandParameterCount && id % kParametersPerBand == 0) continue;
            write (id, target[static_cast<std::size_t> (id)]);
        }
        for (int i = 0; i < kMaxBands; ++i)
        {
            const int id = parameterIndex (i, BandParameterOffset::Enabled);
            write (id, target[static_cast<std::size_t> (id)]);
        }
        commitHistory();
        curveDirty_ = true;
        int first = -1;
        for (int band = 0; band < kMaxBands; ++band)
            if (param (parameterIndex (band, BandParameterOffset::Enabled))->getBool())
            { first = band; break; }
        select (first);
    }
    bool loadUserPreset (const juce::String& name)
    {
        PrismUserPresetStore store (PrismUserPresetStore::defaultDirectory());
        auto state = store.load (name);
        return state.has_value() && applyUserPresetState (*state, name);
    }
    bool applyUserPresetState (Snapshot state, const juce::String& name)
    {
        // Custom files can contain spectral bands too. Reject before history,
        // gestures or parameters change if the required engine is unavailable.
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto enabled = [&](int id) { return state[static_cast<std::size_t> (id)] >= 0.5f; };
            if (enabled (parameterIndex (band, BandParameterOffset::Enabled))
                && ! enabled (parameterIndex (band, BandParameterOffset::Bypass))
                && enabled (dynamicParameterIndex (band, DynamicBandOffset::Enable))
                && enabled (spectralBandParameterIndex (band))
                && ! spectralPresetsReady())
                return false;
        }
        invalidateDetectorMenu();
        ++slopeMenuSerial_;
        slope_.cancelPointer();
        endSlopeEdit();
        if (auditionHolding_)
        {
            processor_.endAudition (auditionToken_);
            keyHolding_ = auditionHolding_ = false;
        }
        select (-1);
        commitHistory();
        // Loading a preset must not arm new latency while recording, or
        // un-bypass a plugin the user intentionally disabled.
        for (int id : { kPhaseModeParameter, kSpectralArmParameter, kGlobalBypassParameter })
            state[static_cast<std::size_t> (id)] = param (id)->getValue();
        applyPresetSnapshot (state);
        rememberPreset (-1, name);
        return true;
    }
    void showPresetSheet (const juce::String& title, const juce::String& description,
                          const juce::String& verb, bool edit = false,
                          const juce::String& initial = {}, PrismPresetSheet::Action action = {},
                          bool destructive = false)
    {
        closePresetBrowser();
        presetSheet_.configure (title, description, verb, edit, initial, std::move (action), destructive);
        presetScrim_.setVisible (true);
        presetScrim_.toFront (false);
        presetSheet_.activate();
    }
    void presetError (const juce::String& message)
    {
        showPresetSheet ("Prism EQ", message, "OK");
    }
    void promptUserPresetName (const juce::String& oldName = {})
    {
        const bool renaming = oldName.isNotEmpty();
        showPresetSheet (renaming ? "Rename preset" : "Save preset",
            "Use 1-64 letters, numbers, spaces, hyphens or underscores.",
            renaming ? "Rename" : "Save", true, renaming ? oldName : "My Vocal EQ",
            [this, oldName] (const juce::String& name)
            {
                PrismUserPresetStore store (PrismUserPresetStore::defaultDirectory());
                const bool ok = oldName.isNotEmpty() ? store.rename (oldName, name)
                                                     : store.save (name, capture());
                if (! ok) { presetError ("Preset not saved. Check the name, storage, or duplicates."); return; }
                if (oldName.isNotEmpty())
                {
                    PrismPresetNavigation nav (PrismUserPresetStore::defaultDirectory());
                    if (! nav.migrate (PrismPresetNavigation::userKey (oldName), PrismPresetNavigation::userKey (name)))
                        presetError ("Preset renamed, but navigation history could not be updated.");
                    if ((activePresetId_ < 100 || activePresetId_ >= 1000) && activePresetName_ == oldName)
                    { activePresetName_ = name; refreshPresetCaption(); }
                }
                else
                {
                    rememberPreset (-1, name);
                    recordPresetNavigation (PrismPresetNavigation::userKey (name));
                }
            });
    }
    void confirmDeleteUserPreset (const juce::String& name)
    {
        showPresetSheet ("Delete preset", "Permanently delete " + name + "?",
            "Delete", false, {}, [this, name] (const juce::String&)
            {
                PrismUserPresetStore store (PrismUserPresetStore::defaultDirectory());
                if (! store.remove (name)) { presetError ("Unable to delete preset."); return; }
                PrismPresetNavigation nav (PrismUserPresetStore::defaultDirectory());
                if (! nav.migrate (PrismPresetNavigation::userKey (name)))
                    presetError ("Preset deleted, but navigation history could not be updated.");
                if ((activePresetId_ < 100 || activePresetId_ >= 1000) && activePresetName_ == name)
                {
                    activePresetId_ = -1;
                    activePresetName_.clear();
                    activePresetState_.reset();
                    refreshPresetCaption();
                }
            }, true);
    }
    static const char* factoryCategory (int i)
    {
        if (i >= firstSpectralPreset) return "Spectral EQ";
        if (i < 6 || (i >= 12 && i < 26)) return "Vocals";
        if (i == 6 || (i >= 26 && i < 33)) return "Drums and Percussion";
        if (i == 7 || (i >= 33 && i < 38)) return "Bass";
        if (i == 8 || i == 9 || (i >= 38 && i < 46)) return "Instruments";
        if (i == 10 || (i >= 46 && i < 53)) return "Mix and Mastering";
        return "Dynamic and Utility";
    }
    void rememberPreset (int id, const juce::String& name)
    {
        activePresetId_ = id;
        activePresetName_ = name;
        activePresetState_ = capture();
        presetBrowser_.setActive (id);
        refreshPresetCaption();
    }
    void refreshPresetCaption()
    {
        const bool edited = activePresetState_.has_value() && capture() != *activePresetState_;
        const auto name = activePresetName_.isEmpty() ? juce::String ("Presets") : activePresetName_;
        const auto label = name + (edited ? " *" : "");
        const auto shown = preset_.getWidth() >= 106 ? label : juce::String ("Presets") + (edited ? " *" : "");
        if (preset_.getButtonText() != shown) preset_.setButtonText (shown);
        preset_.setTooltip (label + " - Browse presets");
    }
    void stepFactoryPreset (int direction)
    {
        const int n = spectralPresetsReady() ? static_cast<int> (factoryNames.size()) : firstSpectralPreset;
        const int current = activePresetId_ >= 100 && activePresetId_ < 100 + n
            ? activePresetId_ - 100 : direction > 0 ? -1 : 0;
        const int index = (current + direction + n) % n;
        if (loadFactoryPreset (index)) recordPresetNavigation (PrismPresetNavigation::factoryKey (100 + index));
    }
    juce::String browserPresetKey (int id) const
    {
        if (id >= 100 && id < 100 + static_cast<int> (factoryNames.size()))
            return PrismPresetNavigation::factoryKey (id);
        const int index = id - 1000;
        if (index >= 0 && index < browserUserNames_.size())
            return PrismPresetNavigation::userKey (browserUserNames_[index]);
        return {};
    }
    void recordPresetNavigation (const juce::String& key)
    {
        PrismPresetNavigation nav (PrismUserPresetStore::defaultDirectory());
        if (nav.record (key) && presetBrowser_.isVisible())
            presetBrowser_.setNavigation (nav.favorites, nav.recents);
    }
    bool recallBrowserPreset (int id)
    {
        if (id >= 100 && id < 100 + static_cast<int> (factoryNames.size()))
        {
            if (! loadFactoryPreset (id - 100)) return false;
            recordPresetNavigation (browserPresetKey (id));
            return true;
        }
        const int index = id - 1000;
        if (index < 0 || index >= browserUserNames_.size()) return false;
        if (! loadUserPreset (browserUserNames_[index]))
        { presetError ("Preset is missing, invalid, or requires the prepared spectral engine."); return false; }
        activePresetId_ = id;
        presetBrowser_.setActive (id);
        recordPresetNavigation (browserPresetKey (id));
        return true;
    }
    void closePresetBrowser()
    {
        presetBrowser_.setVisible (false);
        presetScrim_.setVisible (false);
        if (isShowing()) grabKeyboardFocus();
    }
    void togglePresetBrowser()
    {
        if (presetBrowser_.isVisible()) { closePresetBrowser(); return; }
        std::vector<PrismPresetBrowser::Entry> items;
        for (int i = 0; i < static_cast<int> (factoryNames.size()); ++i)
            items.push_back ({ 100 + i, factoryNames[static_cast<std::size_t> (i)],
                factoryCategory (i), i < firstSpectralPreset || spectralPresetsReady() });
        PrismUserPresetStore store (PrismUserPresetStore::defaultDirectory());
        browserUserNames_ = store.names();
        int selectedId = activePresetId_ >= 100 && activePresetId_ < 1000 ? activePresetId_ : -1;
        for (int i = 0; i < std::min (browserUserNames_.size(), PrismUserPresetStore::maxPresets); ++i)
        {
            items.push_back ({ 1000 + i, browserUserNames_[i], "My Presets", true });
            if ((activePresetId_ < 100 || activePresetId_ >= 1000)
                && browserUserNames_[i] == activePresetName_) selectedId = 1000 + i;
        }
        presetBrowser_.setEntries (std::move (items), selectedId);
        PrismPresetNavigation nav (PrismUserPresetStore::defaultDirectory());
        presetBrowser_.setNavigation (nav.favorites, nav.recents);
        presetScrim_.setVisible (true);
        presetScrim_.toFront (false);
        presetBrowser_.setVisible (true);
        presetBrowser_.toFront (false);
    }
    void openPresetActions()
    {
        using Row = PrismPresetBrowser::ActionRow;
        std::vector<Row> rows;
        rows.push_back ({ "Save current as...", "My Presets", true, [this] { promptUserPresetName(); } });
        PrismUserPresetStore store (PrismUserPresetStore::defaultDirectory());
        const auto names = store.names();
        for (bool rename : { true, false })
            rows.push_back ({ rename ? "Rename a preset" : "Delete a preset", "My Presets",
                ! names.isEmpty(), [this, names, rename]
                {
                    std::vector<Row> choices;
                    for (const auto& name : names)
                        choices.push_back ({ name, "My Presets", true, [this, name, rename]
                        {
                            if (rename) promptUserPresetName (name);
                            else confirmDeleteUserPreset (name);
                        } });
                    presetBrowser_.showActionPage (rename ? "Rename preset" : "Delete preset", std::move (choices));
                } });
        rows.push_back ({ "Undo", "Previous EQ state", historyPosition_ > 0,
            [this] { closePresetBrowser(); historyStep (-1); } });
        rows.push_back ({ "Redo", "Next EQ state", historyPosition_ + 1 < historyCount_,
            [this] { closePresetBrowser(); historyStep (1); } });
        rows.push_back ({ "Copy current EQ to A/B", "", true,
            [this] { copySnapshot(); presetBrowser_.returnToPresets(); } });
        rows.push_back ({ "Swap A/B", "", hasCopy_,
            [this] { switchCompare(); presetBrowser_.returnToPresets(); } });
        rows.push_back ({ "Reset to flat", "", true,
            [this] { closePresetBrowser(); resetToFlat(); } });
        if (! spectralPresetsReady())
        {
            const bool armed = param (kSpectralArmParameter)->getBool();
            rows.push_back ({ armed ? "Restart audio to activate" : "Arm spectral engine",
                "Requires audio restart", ! armed, [this]
                {
                    if (! param (kSpectralArmParameter)->getBool()) toggleParameter (kSpectralArmParameter);
                    presetError ("Spectral engine armed. Restart audio before loading spectral presets.");
                } });
        }
        presetBrowser_.showActionPage ("Preset options", std::move (rows));
    }
    void drawSpectralActivity (juce::Graphics& g) const
    {
        if (selected_ < 0 || spectralActivity_.band != selected_
            || spectralActivityEpoch_ != processor_.getResponseCore().getPrepareEpoch()
            || ! param (spectralBandParameterIndex (selected_))->getBool()
            || ! param (dynamicParameterIndex (selected_, DynamicBandOffset::Enable))->getBool()
            || param (kGlobalBypassParameter)->getBool()
            || spectralMeterAge_ > 8) return;
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (graph_);
        // Discrete FFT bins, not a fabricated high-resolution transfer curve.
        // A narrow bar encodes the signed gain applied inside the wet STFT.
        const auto zeroY = dbToY (0.0);
        for (int bin = 1; bin < SpectralDynamicsCore::kBins; ++bin)
        {
            const double hz = bin * spectralActivityRate_ / SpectralDynamicsCore::kFftSize;
            if (hz < 20.0 || hz > 30000.0) continue;
            const auto db = spectralActivity_.gainDb[static_cast<std::size_t> (bin)];
            if (! std::isfinite (db) || std::abs (db) < 0.05f) continue;
            const float y = dbToY (std::clamp (db, -rangeDb_, rangeDb_));
            g.setColour ((db < 0.0f ? juce::Colour (0xffe77b9e)
                                   : juce::Colour (0xff79d5b2)).withAlpha (0.65f));
            g.drawLine (hzToX (hz), zeroY, hzToX (hz), y, 1.5f);
        }
        const auto legend = juce::Rectangle<int> (graph_.getRight() - 166, graph_.getY() + 5, 160, 20);
        if (graph_.getWidth() >= 320)
        {
            g.setColour (juce::Colour (0xff1b141e).withAlpha (0.92f));
            g.fillRoundedRectangle (legend.toFloat(), 4.0f);
            g.setColour (juce::Colour (0xffd5b6ef));
            g.setFont (juce::FontOptions (10.0f));
            g.drawFittedText ("SPECTRAL GAIN · WET FFT", legend.reduced (4),
                              juce::Justification::centred, 1);
        }
    }
    void updateMeasuredDynamics()
    {
        // The audio thread publishes gain reduction in a coherent fixed-size
        // SPSC ResponseFrame. Never read audio-owned doubles directly!
        ResponseFrame frame;
        if (! processor_.getResponseCore().consumeLatest (frame))
        {
            spectralMeterAge_ = std::min (9, spectralMeterAge_ + 1);
            return;
        }
        spectralActivity_ = frame.spectralActivity;
        spectralActivityRate_ = frame.sampleRate;
        spectralActivityEpoch_ = frame.prepareEpoch;
        spectralMeterAge_ = 0;
        lastDynamicActiveMask_ = frame.dynamicActiveMask;
        dynamicMeterValid_ = true;
        for (int band = 0; band < kMaxBands; ++band)
        {
            const auto index = static_cast<std::size_t> (band);
            const double value = (lastDynamicActiveMask_ & (1u << band)) != 0
                && std::isfinite (frame.dynamicGainDb[index])
                ? std::clamp (frame.dynamicGainDb[index], -24.0, 24.0)
                : 0.0;
            // Motion smoothing only applies to the visual meter. The
            // audio/DSP values and original ResponseFrame remain untouched.
            const float incoming = static_cast<float> (value);
            dynamicGainDbDisplay_[index] = 0.194f * incoming
                + 0.806f * dynamicGainDbDisplay_[index];
        }
    }
    void timerCallback() override
    {
        // Keep the 50 Hz polling cadence. Only invalidate the canvas when
        // its visible inputs change, not merely because a timer fired.
        const auto previousMeter = dynamicGainDbDisplay_;
        const auto previousMask = lastDynamicActiveMask_;
        const bool previousMeterValid = dynamicMeterValid_;
        const bool previousSpectralVisible = spectralOverlayWasVisible_;
        bool canvasChanged = detectorGraphMode_;
        if (detectorGraphMode_ && ! canEditDetector (selected_)) invalidateDetectorMenu();
        if (spectralDensityEditBand_ >= 0 && ! canEditSpectralDensity (spectralDensityEditBand_))
            invalidateDetectorMenu();
        processor_.setSpectralActivityBand (selected_ >= 0
            && param (spectralBandParameterIndex (selected_))->getBool() ? selected_ : -1);
        updateMeasuredDynamics();
        const auto mode = processor_.getAnalyzerMode();
        if (mode != lastAnalyzerMode_)
        {
            analyzerAutoStarted_ = false;
            resetSpectrumForMode (mode);
            canvasChanged = true;
        }
        // Visual freeze must not block the FFT worker or the DSP meter.
        if (! analyzerFrozen_ && mode != Analysis::SpectrumTapMode::Closed)
        {
          const auto capture = processor_.getAnalyzer().acquireSnapshot();
          if (capture.isValid() && capture.index() != spectrumIndex_)
          {
            if (capture.discontinuous()
                || std::abs (capture.binHz() - spectrumBinHz_) > 0.01f)
                clearHeldPeaks();
            canvasChanged = true;
            ++spectrumRenderRevision_;
            spectrumIndex_ = capture.index();
            spectrumBinHz_ = std::max (0.1f, capture.binHz());
            spectrumShown_[0] = capture.preActive() && capture.preDb() != nullptr;
            spectrumShown_[1] = capture.postActive() && capture.postDb() != nullptr;
            if (spectrumShown_[0])
                std::copy_n (capture.preDb(),
                    Analysis::SpectrumAnalyzerCore::kSpectrumBins,
                    spectrum_[0].begin());
            if (spectrumShown_[1])
                std::copy_n (capture.postDb(),
                    Analysis::SpectrumAnalyzerCore::kSpectrumBins,
                    spectrum_[1].begin());
            spectrumReady_ = spectrumShown_[0] || spectrumShown_[1];
            collectMeasuredPeaks();
          }
        }
        bool changed = responseRate_ != std::max (8000.0, processor_.getSampleRate())
            || responseMode_ != responseDesignMode();
        for (int b = 0; b < kMaxBands; ++b)
        {
            const auto index = static_cast<std::size_t> (b);
            const auto settings = settingsForBand (b);
            if (! sameResponseSettings (settings, cachedBands_[index]))
                changed = true;
            const bool dynamic = settings.enabled && ! settings.bypassed
                && param (dynamicParameterIndex (b, DynamicBandOffset::Enable))->getBool();
            const float range = dynamic ? param (dynamicParameterIndex (
                b, DynamicBandOffset::Range))->getUnitsValue() : 0.0f;
            if (dynamic != lastPaintDynamic_[index] || range != lastPaintRange_[index])
                canvasChanged = true;
            lastPaintDynamic_[index] = dynamic;
            lastPaintRange_[index] = range;
            // Only an active, visible band meter can change the graph.
            // Selected dynamic readouts also depend on validity and mask.
            if ((settings.enabled && dynamic) || b == selected_)
            {
                const auto bit = 1u << b;
                const bool wasActive = previousMeterValid && (previousMask & bit) != 0;
                const bool active = dynamicMeterValid_ && (lastDynamicActiveMask_ & bit) != 0;
                if (wasActive != active
                    || (active && previousMeter[index] != dynamicGainDbDisplay_[index]))
                    canvasChanged = true;
            }
        }
        spectralOverlayWasVisible_ = ! detectorGraphMode_ && selected_ >= 0
            && spectralActivity_.band == selected_
            && spectralActivityEpoch_ == processor_.getResponseCore().getPrepareEpoch()
            && param (spectralBandParameterIndex (selected_))->getBool()
            && param (dynamicParameterIndex (selected_, DynamicBandOffset::Enable))->getBool()
            && ! param (kGlobalBypassParameter)->getBool()
            && spectralMeterAge_ <= 8;
        // Preserve live spectral bars and repaint once when their data expires.
        canvasChanged = canvasChanged || spectralOverlayWasVisible_ || previousSpectralVisible;
        if (changed) curveDirty_ = true;
        const bool previousRingEditable = gain_.ringEditable;
        const bool previousRangeEnabled = gain_.rangeEnabled;
        const float previousRangeDb = gain_.rangeDb;
        const bool previousGainMeter = gain_.meterValid;
        const float previousGainDb = gain_.measuredDb;
        if (selected_ >= 0 && (++controlRefreshTick_ % 2 == 0)
            && (dragBand_ < 0 || (mobileHudMode() && bandHudVisible()))) sync();
        // Refresh measured response without polling audio-owned state
        // from the GUI paint path. The visuals are never synthetic.
        if (selected_ >= 0)
        {
            gain_.meterValid = dynamicMeterValid_
                && (lastDynamicActiveMask_ & (1u << selected_)) != 0;
            gain_.measuredDb = dynamicGainDbDisplay_[
                static_cast<std::size_t> (selected_)];
            if (previousRingEditable != gain_.ringEditable
                || previousRangeEnabled != gain_.rangeEnabled
                || previousRangeDb != gain_.rangeDb
                || previousGainMeter != gain_.meterValid
                || (gain_.meterValid && previousGainDb != gain_.measuredDb))
                gain_.repaint();
        }
        syncAnalyzerText();
        if (++presetCaptionTick_ >= 10)
        {
            presetCaptionTick_ = 0;
            refreshPresetCaption();
        }
        if (canvasChanged || curveDirty_)
        {
            ++timerCanvasRepaints_;
            repaint();
        }
        else
            ++timerCanvasSkips_;
    }

    Processor& processor_;
    EQ4Look look_;
    bool premiumLayout_ = false;
    bool mobileHudForTesting_ = false, mobileHudOpen_ = false;
    juce::Rectangle<int> premiumRail_ {};
    juce::Rectangle<int> graph_ {}, panel_ {}, dynamicPanel_ {},
                         unifiedDynamicBounds_ {}, bootEyeBounds_ {};
    juce::TextButton undo_, redo_, compare_, copy_, preset_, phase_,
        analyzer_, displayRange_, globalBypass_, autoGain_, presetPrevious_, presetNext_;
    PrismPresetScrim presetScrim_;
    PrismPresetBrowser presetBrowser_;
    PrismPresetSheet presetSheet_;
    juce::StringArray browserUserNames_;
    juce::String activePresetName_;
    int activePresetId_ = -1, presetCaptionTick_ = 0;
    unsigned int controlRefreshTick_ = 0;
    unsigned int timerCanvasRepaints_ = 0, timerCanvasSkips_ = 0;
    bool spectralOverlayWasVisible_ = false;
    std::array<bool, kMaxBands> lastPaintDynamic_ {};
    std::array<float, kMaxBands> lastPaintRange_ {};
    std::optional<std::array<float, kNumParameters>> activePresetState_;
    juce::TextButton bandPower_, shape_, placement_, dynamic_,
        advanced_, closeBand_;
    ApexQ4SlopeButton slope_;
    std::uint64_t slopeGestureSerial_ = 0, slopeMenuSerial_ = 0;
    std::uint64_t detectorGestureSerial_ = 0, detectorMenuSerial_ = 0;
    int detectorEditBand_ = -1;
    DynamicFreeKeyOffset detectorEditOffset_ = DynamicFreeKeyOffset::LowHz;
    bool detectorEnableGesture_ = false;
    std::uint64_t spectralDensityGestureSerial_ = 0;
    int spectralDensityEditBand_ = -1;
    bool spectralDensityOverrideGesture_ = false;
    bool detectorGraphMode_ = false;
    std::uint64_t detectorGraphToken_ = 0;
    float detectorGraphOriginX_ = 0.0f, detectorGraphStartHz_ = 0.0f;
    juce::TextButton detectorDone_;
    std::array<bool, kMaxBands> slopeEditMask_ {};
    std::array<float, kMaxBands> slopeStart_ {};
    ApexQ4SoloHold soloHold_, keyHold_;
    bool keyHolding_ = false;
    juce::Slider freq_, q_;
    ApexQ4DynamicGainDial gain_;
    std::array<juce::Slider, 4> dynamicSliders_ {};
    std::array<juce::Label, 4> dynamicNames_ {};
    juce::TextButton dynToggle_, dynSpectral_, dynFilter_, dynClose_,
                     dynClear_;
    bool dynamicExpanded_ = false;
    std::array<float, kMaxBands> dynamicGainDbDisplay_ {};
    std::uint32_t lastDynamicActiveMask_ = 0;
    bool dynamicMeterValid_ = false;
    SpectralDynamicsCore::Activity spectralActivity_ {};
    double spectralActivityRate_ = 48000.0;
    std::uint64_t spectralActivityEpoch_ = 0;
    int spectralMeterAge_ = 9;
    int rangeDragBand_ = -1;
    int gainRingGestureBand_ = -1;
    float gainRingInitialDb_ = 0.0f;
    // Explicit touch link mode; tap toggles membership, swipe starts a host
    // gesture. No allocations/locks or new audio-thread parameters.
    bool touchMultiSelectMode_ = false;
    int touchPendingBand_ = -1;
    juce::Point<float> touchPendingOrigin_ {};
    float rangeDragOriginY_ = 0.0f;
    float rangeDragStartDb_ = 0.0f;
    int selected_ = -1, dragBand_ = -1, rangeIndex_ = 2;
    bool pendingCurveCreate_ = false, createdDuringGesture_ = false;
    bool pendingDynamic_ = false, pendingSpectral_ = false;
    juce::Point<float> pendingOrigin_ {};
    std::optional<juce::Point<float>> hover_;
    std::array<bool, kMaxBands> selectedMask_ {};
    std::array<bool, kMaxBands> gestureMask_ {};
    std::array<double, kMaxBands> groupStartHz_ {};
    std::array<float, kMaxBands> groupStartGain_ {};
    juce::Image staticCanvas_;
    juce::Rectangle<int> staticCanvasBounds_ {}, staticCanvasGraph_ {};
    float staticCanvasRange_ = 0.0f, staticCanvasScale_ = 0.0f;
    unsigned int staticCanvasBuilds_ = 0;
    float rangeDb_ = 12.0f;
    bool syncing_ = false, curveDirty_ = true;
    juce::Point<float> dragOrigin_;
    float dragStartHz_ = 1000.0f, dragStartGain_ = 0.0f;
    juce::Path response_;
    std::array<juce::Path, kMaxBands> bandCurves_ {}, bandAreas_ {};
    std::array<BandSettings, kMaxBands> cachedBands_ {};
    std::array<std::array<double, 510>, kMaxBands> bandResponseDb_ {};
    std::array<double, 510> responseHz_ {};
    std::array<unsigned int, kMaxBands> bandResponseBuilds_ {};
    int responseWidth_ = -1;
    double responseRate_ = 0.0;
    DesignMode responseMode_ = DesignMode::Realtime;
    juce::Rectangle<int> responseGraph_ {};
    float responseRange_ = 0.0f;
    std::array<std::array<float, Analysis::SpectrumAnalyzerCore::kSpectrumBins>, 2>
        spectrum_ {};
    std::array<bool, 2> spectrumShown_ {{ false, false }};
    float spectrumBinHz_ = 11.71875f;
    int spectrumIndex_ = -1;
    bool spectrumReady_ = false;
    bool analyzerFrozen_ = false;
    bool peakHoldEnabled_ = false;
    std::array<std::array<float, Analysis::SpectrumAnalyzerCore::kSpectrumBins>, 2>
        heldPeaks_ {};
    std::array<bool, 2> heldPeakReady_ {{ false, false }};
    double spectrumSmoothingOctaves_ = 1.0 / 18.0;
    int spectrumKernelWidth_ = -1;
    float spectrumKernelBinHz_ = 0.0f;
    double spectrumKernelSmoothing_ = 0.0;
    std::vector<SpectrumKernelPoint> spectrumKernel_;
    SpectrumBins spectrumRenderPower_ {};
    struct SpectrumTraceCache
    {
        std::uint64_t revision = 0;
        std::vector<float> db;
    };
    std::uint64_t spectrumRenderRevision_ = 1;
    std::array<SpectrumTraceCache, 4> spectrumTraceCache_ {};
    Analysis::SpectrumTapMode lastAnalyzerMode_ = Analysis::SpectrumTapMode::Closed;
    bool analyzerAutoStarted_ = false;
    std::uint32_t auditionToken_ = 0;
    bool auditionHolding_ = false;
    std::array<Snapshot, 16> history_ {};
    int historyCount_ = 0, historyPosition_ = 0;
    Snapshot compareCopy_ {};
    bool hasCopy_ = false;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ApexQ4Editor)
};
} // namespace APEX::ParametricEQ
