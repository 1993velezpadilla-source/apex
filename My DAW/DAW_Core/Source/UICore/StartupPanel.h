#pragma once
#include "GraphicsQuality.h"
#include <JuceHeader.h>
#include <array>
#include "ApexBrand.h"
#include "RecentProjects.h"

namespace DAW {

class StartupPanel : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onNewProject;
    std::function<void()> onOpenProject;
    std::function<void()> onAudioSettings;
    std::function<void(const juce::File&)> onOpenRecent;
    std::function<void()> onRescanPlugins;
    std::function<void()> onUpgradeProject;
    std::function<void()> onDismissed;

   #if JUCE_ANDROID || JUCE_IOS
    static constexpr bool kDefaultMobileLayout = true;
   #else
    static constexpr bool kDefaultMobileLayout = false;
   #endif
    explicit StartupPanel(bool mobileLayout = kDefaultMobileLayout) : mobileLayout_(mobileLayout)
    {
        setAlwaysOnTop(true);
        if (::DAW::graphics::isLite())
        {
            setOpaque(true);
        }
        (void) ApexBrand::get();
        loadRecentFiles();
        addAction(0, "New Project", [this] { if (onNewProject) onNewProject(); });
        addAction(1, "Open Project", [this] { if (onOpenProject) onOpenProject(); });
        addAction(4, "Open Recent Project", [this] { recentProjects().show(actions_[4], *this); });
        addAction(2, "Audio Settings", [this] { if (onAudioSettings) onAudioSettings(); });
        if (!mobileLayout_)
            addAction(3, "Rescan Plugins", [this] { if (onRescanPlugins) onRescanPlugins(); });
        addAction(5, "Close", [this] { dismiss(); });
    }

    void setProjectName(const juce::String& name) { setTitle(name); }

    void setPluginInfo(int loadedCount, int failureCount)
    {
        actions_[3].detail = juce::String(loadedCount) + " loaded";
        if (failureCount > 0) actions_[3].detail += " / " + juce::String(failureCount) + " failed";
        actions_[3].repaint();
    }

    void setRecentFiles(const std::vector<juce::File>& files)
    {
        recentFiles_.clear();
        for (const auto& f : files)
        {
            if (f.existsAsFile() && std::find(recentFiles_.begin(), recentFiles_.end(), f) == recentFiles_.end())
                recentFiles_.push_back(f);
            if (recentFiles_.size() == 10) break;
        }
        actions_[4].detail = recentFiles_.empty() ? juce::String("No recent projects")
                                                 : recentFiles_.front().getFileNameWithoutExtension();
        actions_[4].repaint();
    }

    void addRecentFile(const juce::File& file)
    {
        if (!file.existsAsFile()) return;
        auto files = recentFiles_;
        files.insert(files.begin(), file);
        setRecentFiles(files);
        saveRecentFiles();
    }

    // The project catalog validates its own snapshot on the document worker.
    std::vector<juce::File> recentFilesSnapshot() const { return recentFiles_; }

    RecentProjects recentProjects()
    {
        const auto files = recentFiles_;
        setRecentFiles(files);
        juce::Component::SafePointer<StartupPanel> safe(this);
        return { recentFiles_, [safe](const juce::File& file)
        {
            if (safe && file.existsAsFile() && safe->onOpenRecent)
                safe->onOpenRecent(file);
        } };
    }

    // The editor may have been constructed behind the movie. Start the
    // transition from the actual handoff, independent of plug-in scanning.
    void beginEntrance()
    {
        if (::DAW::graphics::isLite())
        {
            black_ = 0.f;
        }
        else
        {
            revealStart_ = juce::Time::getMillisecondCounterHiRes();
            black_ = 1.f;
            startTimerHz(60);
        }
        repaint();
    }

    void visibilityChanged() override
    {
        if (isVisible() && firstReveal_)
        {
            firstReveal_ = false;
            beginEntrance();
        }
        else if (!isVisible())
        {
            stopTimer();
            black_ = 0.f;
        }
    }

    void dismiss()
    {
        const bool wasVisible = isVisible();
        setVisible(false);
        if (wasVisible && onDismissed) onDismissed();
    }

    juce::Rectangle<int> getActionBounds(int id) const noexcept
    {
        if (id == 14) return actions_[5].getBounds();
        if (id == 5) return actions_[4].getBounds(); // 4 was the retired Upgrade action
        return id >= 0 && id < 4 ? actions_[(size_t)id].getBounds() : juce::Rectangle<int>{};
    }

    void resized() override
    {
        const int w = getWidth(), h = getHeight();
        const bool wide = w >= 560 && h < 440;
        const int gap = h < 390 ? 5 : 9;
        const int pad = w < 380 || h < 390 ? 12 : 20;
        card_ = getLocalBounds().withSizeKeepingCentre(
            juce::jmax(0, juce::jmin(w - (w < 420 ? 20 : 40), wide ? 690 : (mobileLayout_ ? 440 : 504))),
            juce::jmax(0, juce::jmin(h - 18, wide ? 320 : (mobileLayout_ ? 444 : 460))));
        auto content = card_.reduced(pad);
        const int lane = juce::jmax(0, juce::jmin(74, (content.getHeight() - (wide ? 0 : 56) - gap * 4) / 4));
        if (wide)
        {
            hero_ = content.removeFromLeft(content.getWidth() * 35 / 100);
            content.removeFromLeft(pad);
        }
        else
            hero_ = content.removeFromTop(juce::jmax(0, content.getHeight() - 4 * lane - gap * 4));
        const int closeSize = juce::jmin(44, hero_.getHeight());
        actions_[5].setBounds(wide ? card_.getX() + 2 : card_.getRight() - closeSize - 2,
                              card_.getY() + 2, closeSize, closeSize);
        content = content.withSizeKeepingCentre(content.getWidth(), 4 * lane + gap * 4);
        for (int index : {0, 1, 4})
        {
            actions_[(size_t)index].setBounds(content.removeFromTop(lane));
            content.removeFromTop(gap);
        }
        content.removeFromTop(gap);
        if (!mobileLayout_)
        {
            actions_[3].setBounds(content.removeFromRight((content.getWidth() - gap) / 2));
            content.removeFromRight(gap);
        }
        actions_[2].setBounds(content);
    }

    void paint(juce::Graphics& g) override
    {
        using C = juce::Colour;
        const auto hero = hero_.toFloat();
        const float ax = hero.getCentreX(), ay = hero.getCentreY();
        if (::DAW::graphics::isLite())
        {
            g.fillAll(lite::canvas);
            const auto r = card_.toFloat();
            g.setColour(lite::panel);
            g.fillRoundedRectangle(r, 9.f);
            g.setColour(lite::edge);
            g.drawRoundedRectangle(r.reduced(.5f), 9.f, 1.f);
            g.setColour(lite::rose);
            g.fillRect(r.getX()+12.f,r.getY(),r.getWidth()-24.f,2.f);
        }
        else
        {
            g.fillAll(C(0xe8030409));
            const auto r = card_.toFloat();
            const auto cx = r.getCentreX(), y = r.getY();
            for (int i = 1; i <= 5; ++i)
            {
                g.setColour(C(0x16000000));
                g.fillRoundedRectangle(r.expanded(i * 2.f).translated(0, 4.f), 18.f + i);
            }
            g.setGradientFill(juce::ColourGradient(C(0xff171725), cx, y, C(0xff0a0b12), cx, r.getBottom(), false));
            g.fillRoundedRectangle(r, 19.f);
            g.setGradientFill(juce::ColourGradient(C(0x35592882), ax + 36, ay, C(0x00491465), ax + 215, ay, true));
            g.fillRoundedRectangle(r, 19.f);
            g.setGradientFill(juce::ColourGradient(C(0x32ae1455), ax - 48, ay, C(0x00bf286d), ax - 210, ay, true));
            g.fillRoundedRectangle(r, 19.f);
            juce::ColourGradient edge(C(0xff494352), cx, y, C(0xff282936), cx, r.getBottom(), false);
            edge.addColour(.35, C(0xff353344));
            g.setGradientFill(edge);
            g.drawRoundedRectangle(r.reduced(.5f), 19.f, 1.f);
            juce::ColourGradient shine(C(0x00ff4d98), r.getX(), y, C(0x009e7bff), r.getRight(), y, false);
            shine.addColour(.32, C(0xffff4196));
            shine.addColour(.5, C(0xffffbbd6));
            shine.addColour(.68, C(0xffa479ff));
            g.setGradientFill(shine);
            g.fillRect(r.getX(), y, r.getWidth(), 1.5f);
        }
        const bool subtitle = hero.getHeight() >= 70;
        const float width = juce::jmin(182.f, hero.getWidth() * .68f, hero.getHeight() * 2.45f);
        ApexBrand::get().wordmark(g, {ax - width / 2, ay - (subtitle ? 33.f : 19.f), width, 36.f}, false);
        if (subtitle)
        {
            g.setColour(C(0xffbfb6cb));
            g.setFont(juce::Font(juce::FontOptions(12.f)).withExtraKerningFactor(.05f));
            g.drawText("Powered by Bubble Gum Engine", hero.withY(ay + 8).withHeight(19), juce::Justification::centred);
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        if (black_ > 0) g.fillAll(juce::Colours::black.withAlpha(black_));
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mouseWasDraggedSinceMouseDown()) return;
        // Physical events go straight to the child buttons. Also support
        // coordinate-based accessibility clients targeting the panel itself.
        for (auto& button : actions_)
            if (button.isVisible() && button.getBounds().contains(e.getMouseDownPosition())
                && button.getBounds().contains(e.getPosition()))
            {
                auto action = button.onClick;
                if (action) action();
                return;
            }
        if (!card_.contains(e.getPosition()) && !card_.contains(e.getMouseDownPosition())) dismiss();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey) return false;
        dismiss();
        return true;
    }

private:
    void timerCallback() override
    {
        const auto t = juce::jlimit(0.f, 1.f,
            (float)((juce::Time::getMillisecondCounterHiRes() - revealStart_) / 460.0));
        black_ = 1.f - t * t * (3.f - 2.f * t);
        if (t >= 1.f) stopTimer();
        repaint();
    }

    struct Action final : juce::TextButton
    {
        int id = 0;
        juce::String detail;
        void paintButton(juce::Graphics& g, bool over, bool down) override
        {
            using C = juce::Colour;
            const auto b = getLocalBounds().toFloat().reduced(.6f);
            const bool hot = over || hasKeyboardFocus(false);
            const bool utility = id == 2 || id == 3;
            const bool tight = getWidth() < 184;
            const auto ink = C(0xfff6f4ff);
            const C accent(id == 0 ? 0xffff5a9f : id == 1 ? 0xffba99ff : id == 4 ? 0xff83b6ff : 0xffa9aec2);
            const float mid = b.getCentreY();
            if (id == 5)
            {
                g.setColour(hot ? ink : C(0xffacaaba));
                const float x = b.getCentreX();
                g.drawLine(x-4, mid-4, x+4, mid+4, 1.6f);
                g.drawLine(x-4, mid+4, x+4, mid-4, 1.6f);
                return;
            }
            if (::DAW::graphics::isLite())
            {
                lite::button(g, b, id == 0 || down, hot);
            }
            else
            {
                g.setGradientFill(juce::ColourGradient(C(id == 0 ? 0xff3a1b31 : utility ? 0xff14151f : 0xff1c1d2b),
                    0, mid, C(id == 0 ? 0xff221724 : 0xff13141e), b.getRight(), mid, false));
                g.fillRoundedRectangle(b, 11.f);
                if (down || hot)
                {
                    g.setColour(accent.withAlpha(down ? .20f : .09f));
                    g.fillRoundedRectangle(b, 11.f);
                }
                g.setColour(hot ? accent : id == 0 ? C(0xff8c345e) : C(0xff303140));
                g.drawRoundedRectangle(b, 11.f, 1.f);
            }
            const float x = tight ? 16.f : 29.f;
            const bool icon = !tight || getWidth() >= 155;
            if (icon)
            {
                if (!utility && getHeight() >= 44)
                {
                    g.setColour(accent.withAlpha(.11f));
                    g.fillRoundedRectangle(x-17, mid-17, 34.f, 34.f, 9.f);
                }
                drawIcon(g, x, mid, accent);
            }
            auto text = b.withTrimmedLeft(!icon ? 4.f : tight ? 31.f : 58.f)
                         .withTrimmedRight(utility ? 5.f : 38.f);
            const auto align = icon ? juce::Justification::centredLeft : juce::Justification::centred;
            const bool sub = detail.isNotEmpty() && getHeight() >= 55;
            g.setColour(ink);
            g.setFont(juce::Font(juce::FontOptions(utility ? (tight ? 13.f : 15.f) : 17.f, juce::Font::bold)));
            g.drawText(getButtonText(), text.translated(0, sub ? -9.f : 0.f), align);
            if (sub)
            {
                g.setFont(juce::Font(juce::FontOptions(13.f)));
                g.setColour(C(0xffabaabc));
                g.drawText(detail, text.translated(0, 10.f), align);
            }
            if (!utility)
            {
                const float end = b.getRight()-21;
                g.setColour(accent);
                if (id == 4)
                {
                    g.drawLine(end-5, mid-2, end, mid+3, 1.6f);
                    g.drawLine(end, mid+3, end+5, mid-2, 1.6f);
                }
                else
                {
                    g.drawLine(end-2, mid-5, end+3, mid, 1.6f);
                    g.drawLine(end+3, mid, end-2, mid+5, 1.6f);
                }
            }
        }

        void drawIcon(juce::Graphics& g, float x, float y, juce::Colour colour)
        {
            juce::Graphics::ScopedSaveState state(g);
            g.addTransform(juce::AffineTransform::translation(x, y));
            g.setColour(colour);
            juce::Path p;
            if (id == 0)
            {
                p.startNewSubPath(-8,0); p.lineTo(8,0);
                p.startNewSubPath(0,-8); p.lineTo(0,8);
            }
            if (id == 1)
            {
                p.startNewSubPath(-9,-6); p.lineTo(-2,-6); p.lineTo(1,-3);
                p.lineTo(9,-3); p.lineTo(9,7); p.lineTo(-9,7); p.closeSubPath();
                p.startNewSubPath(-9,0); p.lineTo(9,0);
            }
            if (id == 2)
            {
                for (int i = 0; i < 3; ++i)
                {
                    const float a = float(i-1)*7.f, b = i == 1 ? 3.f : -3.f;
                    p.startNewSubPath(a,-8); p.lineTo(a,b-2);
                    p.addEllipse(a-2,b-2,4.f,4.f);
                    p.startNewSubPath(a,b+2); p.lineTo(a,8);
                }
            }
            if (id == 3 || id == 4)
            {
                p.addCentredArc(0,0,8,8,0,-1.3f,4.06f,true);
                p.startNewSubPath(-9,-6); p.lineTo(-8,-1); p.lineTo(-3,-2);
                if (id == 4) { p.startNewSubPath(0,-4); p.lineTo(0,0); p.lineTo(3,2); }
            }
            g.strokePath(p, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    };

    void addAction(int index, const juce::String& label, std::function<void()> action)
    {
        auto& button = actions_[(size_t)index];
        button.id = index;
        button.setButtonText(label);
        button.setTitle(label);
        if (index == 0) button.detail = "Start a blank session";
        if (index == 1) button.detail = "Browse project files";
        if (index == 2) button.detail = "Input and output";
        button.onClick = std::move(action);
        addAndMakeVisible(button);
    }

    const bool mobileLayout_;
    bool firstReveal_ = true;
    double revealStart_ = 0.0;
    float black_ = 0.f;
    std::array<Action, 6> actions_;
    juce::Rectangle<int> hero_, card_;
    std::vector<juce::File> recentFiles_;

    juce::File getSettingsFile() const
    {
        return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("DAW_Core").getChildFile("recent_projects.txt");
    }

    void loadRecentFiles()
    {
        auto f = getSettingsFile();
        std::vector<juce::File> files;
        auto lines = juce::StringArray::fromLines(f.loadFileAsString());
        for (auto& line : lines)
        {
            if (juce::File::isAbsolutePath(line)) files.emplace_back(line);
        }
        setRecentFiles(files);
    }

    void saveRecentFiles()
    {
        auto f = getSettingsFile();
        f.getParentDirectory().createDirectory();
        juce::StringArray lines;
        for (auto& file : recentFiles_)
            lines.add(file.getFullPathName());
        f.replaceWithText(lines.joinIntoString("\n"));
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StartupPanel)
};

} // namespace DAW
