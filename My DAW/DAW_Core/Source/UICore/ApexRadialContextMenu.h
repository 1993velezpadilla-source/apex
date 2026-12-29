#pragma once
#include "GraphicsQuality.h"
#include <JuceHeader.h>
#include "ApexContextMenuStyle.h"
#include "ApexSelectionSheet.h"
#include "ApexRadialGeometry.h"
#include "ApexPhoneToolsVisuals.h"
#include <functional>
#include <cstddef>
#include <vector>
#include <cmath>

namespace DAW
{
/**
 * APEX FLOW / RADIAL — non-RT native menu adapter.
 *
 * Uses existing juce::PopupMenu items, their canonical actions, their
 * submenus, and their item IDs (no alternate edit engine). A root/submenu
 * holds at most 7 actions and a More wedge if paginated. The centre is a
 * dedicated BACK button, or CLOSE at the root. No menu is ever allocated
 * or painted from the audio callback.
 *
 * NOTE: JUCE customComponent/customCallback/commandManager menus require
 * the native popup path, because a radial can't faithfully embed controls.
 * A single fallback is safer than silently dropping or misfiring actions.
 */
class ApexRadialContextMenu final : public juce::Component, private juce::Timer
{
public:
    using Completion = std::function<void(int)>;
    static constexpr int kPageSize = 7;

    ~ApexRadialContextMenu() override
    {
        stopTimer();
        detachFlickSource();
    }

    static void show(juce::PopupMenu menu, juce::Component* target,
                     juce::Point<int> globalScreenPos, Completion completion = {},
                     juce::String rootTitle = "APEX", juce::Component* wheelHost = nullptr)
    {
        auto* top = wheelHost ? wheelHost : (target != nullptr ? target->getTopLevelComponent() : nullptr);
        if ((!wheelHost && ApexContextMenuStyle::get().getMode() == ApexContextMenuStyle::Mode::Classic)
            || top == nullptr || hasUnsupportedItems(menu))
        {
            auto options = juce::PopupMenu::Options()
                .withTargetScreenArea({globalScreenPos.x, globalScreenPos.y, 1, 1});
            if (target != nullptr)
                options = options.withTargetComponent(target);
            UI::showApexMenu(menu,options,std::move(completion));
            return;
        }

        // Never leave stacked input-blocking overlays behind.
        for (int i = top->getNumChildComponents() - 1; i >= 0; --i)
            if (auto* old = dynamic_cast<ApexRadialContextMenu*>(top->getChildComponent(i)))
                old->closeMenu(true, false);

        auto* overlay = new ApexRadialContextMenu(std::move(menu),
                                                   std::move(completion),std::move(rootTitle));
        top->addAndMakeVisible(overlay);
        if (target != nullptr) UI::matchOverlayLayer(*overlay, *target, *top);
        overlay->setBounds(top->getLocalBounds());
        overlay->anchor_ = top->getLocalPoint(nullptr, globalScreenPos);
        overlay->computeGeometry();
        overlay->toFront(true);
        overlay->grabKeyboardFocus();
        overlay->beginTransition(120.f);

        // MorningDAW-style press/flick/release: when the caller opens the
        // menu during right-button DOWN, the original JUCE component still
        // owns the mouse capture. Listen to that same captured source
        // (not globally) so a quick drag toward a wedge works on release.
        if (target != nullptr && juce::ModifierKeys::getCurrentModifiersRealtime().isRightButtonDown()
            && overlay->anchor_.getDistanceFrom(overlay->centre_) <= 8)
        {
            overlay->flickSource_ = target;
            overlay->watchSourceFlick_ = true;
            target->addMouseListener(overlay, false);
        }
    }

    void parentSizeChanged() override
    {
        if (auto* host = getParentComponent()) setBounds(host->getLocalBounds());
    }
    void parentHierarchyChanged() override
    {
        // A clip editor can close while its wheel is still visible. Discard
        // the unowned overlay without invoking an action on the stale clip.
        if (getParentComponent() == nullptr && !disposalScheduled_) closeMenu(false, false);
    }
    void resized() override { gesture_.cancel(); detachFlickSource(); computeGeometry(); }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (closing_) return false;
        if (key == juce::KeyPress::escapeKey || key == juce::KeyPress::backspaceKey)
        {
            gesture_.cancel(); detachFlickSource();
            backOrClose();
            return true;
        }
        if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
        { if (!gesture_.active() && !watchSourceFlick_ && hovered_>=0) activateSlot(hovered_); return true; }
        const int direction=(key==juce::KeyPress::rightKey || key==juce::KeyPress::downKey) ? 1
            : (key==juce::KeyPress::leftKey || key==juce::KeyPress::upKey) ? -1 : 0;
        if (direction!=0)
        {
            if(gesture_.active() || watchSourceFlick_) return true;
            int next=hovered_<0 ? (direction>0 ? -1 : 0) : hovered_;
            for (int i=0;i<slotCount();++i)
            {
                next=(next+direction+slotCount())%slotCount();
                if (slotEnabled(next)) { hovered_=next; repaintWheel(); break; }
            }
            return true;
        }
        return false;
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds=wheelPaintBounds().getIntersection(getLocalBounds());
        if (bounds.isEmpty()) return;
        const int scale = ::DAW::graphics::isLite() ? 1 : 2;
        if (!cachedWheel_.isValid() || cachedBounds_!=bounds || cachedWheel_.getWidth()!=scale*bounds.getWidth())
        {
            cachedBounds_=bounds;
            // Supersample only the small wheel, not the full DAW window.
            cachedWheel_=juce::Image(juce::Image::ARGB,bounds.getWidth()*scale,bounds.getHeight()*scale,true);
            juce::Graphics cg(cachedWheel_);
            cg.addTransform(juce::AffineTransform::translation(float(-bounds.getX()),float(-bounds.getY())).scaled(float(scale)));
            paintWheel(cg);
        }
        g.setOpacity(opacity_);
        g.drawImageTransformed(cachedWheel_,juce::AffineTransform::scale(1.f/scale).translated(float(bounds.getX()),float(bounds.getY())));
    }

    void paintWheel(juce::Graphics& g)
    {
        const int slots = slotCount();
        if (slots <= 0) return;

        const auto centre = centre_.toFloat();
        const float inner = radius_ * 0.34f;
        constexpr float pi = juce::MathConstants<float>::pi;
        const float step = 2.0f * pi / (float) slots;

        // Lightweight opening animation; no entire-screen alpha compositing.
        constexpr float appear = 1.f; // opacity applied once to cached wheel
        const float outer = radius_;
        const auto& c = Theme::getInstance().apex.color;

        g.setColour(c.deepestA.withAlpha(0.96f * appear));
        g.fillEllipse(centre.x - outer - 5.0f, centre.y - outer - 5.0f,
                      2.0f * (outer + 5.0f), 2.0f * (outer + 5.0f));

        for (int i = 0; i < slots; ++i)
        {
            const bool more = isMoreSlot(i);
            const auto* item = itemAtSlot(i);
            if (!more && !item) continue; // vacant slots are neutral, not resized
            const bool enabled = more || (item != nullptr && item->isEnabled);
            const bool selected = hovered_ == i;
            const float a0 = -pi / 2.0f + i * step + 0.012f;
            const float a1 = -pi / 2.0f + (i + 1) * step - 0.012f;

            juce::Path sector;
            const auto point = [&](float r, float a)
            {
                return juce::Point<float>(centre.x + r * std::cos(a),
                                          centre.y + r * std::sin(a));
            };
            sector.startNewSubPath(point(inner + 2.0f, a0));
            for (int j = 0; j <= 12; ++j)
                sector.lineTo(point(outer, a0 + (a1 - a0) * (float) j / 12.0f));
            for (int j = 12; j >= 0; --j)
                sector.lineTo(point(inner + 2.0f,
                                a0 + (a1 - a0) * (float) j / 12.0f));
            sector.closeSubPath();

            const bool active = enabled && (selected || (!more && item->isTicked));
            const auto accent = !more && item->subMenu ? c.violetBright : c.magentaBright;
            const auto base = c.panelB.interpolatedWith(accent, active ? 0.23f : 0.035f);
            if (::DAW::graphics::isLite())
            {
                g.setColour(base);
                g.fillPath(sector);
            }
            else
            {
                juce::ColourGradient surface(base.brighter(active ? 0.20f : 0.045f),
                    centre.x,centre.y-outer,c.deepestA.interpolatedWith(accent,active ? 0.16f : 0.025f),
                    centre.x,centre.y+outer,false);
                g.setGradientFill(surface);
                g.fillPath(sector);
                if (active)
                {
                    g.setColour(accent.withAlpha(0.12f*appear));
                    g.strokePath(sector,juce::PathStrokeType(5.f));
                }
            }
            g.setColour((active ? accent : c.borderSoftB).withAlpha(enabled ? 0.95f : 0.45f));
            g.strokePath(sector,juce::PathStrokeType(active ? 1.8f : 1.f));

            const bool useIcon = radius_ >= 105.f && slots >= 3;
            const auto box = ApexRadialGeometry::labelBox(i, slots, outer, useIcon);
            const juce::Rectangle<int> textBounds(centre_.x + box.x, centre_.y + box.y, box.width, box.height);
            const auto pos = juce::Point<float>((float)textBounds.getCentreX(), (float)textBounds.getY());
            juce::Graphics::ScopedSaveState wedgeState(g);
            g.reduceClipRegion(sector);
            juce::String label = more ? "More" : item->text;
            if (!more && item->subMenu != nullptr) label << " >";
            if (!more && item->isTicked) label = juce::String::charToString((juce::juce_wchar)0x2713) + " " + label;
            const auto ink = (active ? accent : c.textPrimary).withAlpha(enabled ? 0.96f : 0.35f);
            if (useIcon)
            {
                const auto labelLower = label.toLowerCase();
                auto glyph = more ? phoneui::Glyph::Tools : phoneui::glyphFor(label);
                if (labelLower.contains("playlist") || labelLower.contains("takes")
                    || levels_.back().title.contains("to Playlist")) glyph = phoneui::Glyph::Playlist;
                else if (labelLower.startsWith("rename")) glyph = phoneui::Glyph::Draw;
                else if (labelLower.startsWith("copy")) glyph = phoneui::Glyph::Duplicate;
                else if (labelLower.startsWith("paste")) glyph = phoneui::Glyph::SelectAll;
                else if (labelLower.contains("monitor") || labelLower.contains("solo")) glyph = phoneui::Glyph::Volume;
                else if (labelLower.startsWith("record arm")) glyph = phoneui::Glyph::Arm;
                else if (labelLower.startsWith("input")) glyph = phoneui::Glyph::Sends;
                else if (labelLower.contains("target")) glyph = phoneui::Glyph::Snap;
                else if (labelLower.startsWith("show") || labelLower.startsWith("hide")) glyph = phoneui::Glyph::Eye;
                else if (labelLower.startsWith("promote")) glyph = phoneui::Glyph::Return;
                const auto iconBounds = juce::Rectangle<float>(pos.x-10.f,pos.y-23.f,20.f,20.f);
                if (more)
                {
                    g.setColour(ink);
                    for (int dot=-1;dot<=1;++dot)
                        g.fillEllipse(pos.x+dot*5.f-1.5f,pos.y-15.f,3.f,3.f);
                }
                else if (item->image != nullptr)
                    item->image->drawWithin(g,iconBounds,juce::RectanglePlacement::centred,enabled ? 1.f : .4f);
                else phoneui::drawGlyph(g,glyph,iconBounds,ink);
            }
            g.setColour(ink);
            g.setFont(juce::Font(juce::FontOptions(juce::jlimit(10.f,13.f,radius_*0.085f))));
            g.drawFittedText(label, textBounds, juce::Justification::centred, 2, 0.84f);
        }

        g.setColour(c.deepestA.withAlpha(appear));
        g.fillEllipse(centre.x - inner, centre.y - inner, inner * 2.0f, inner * 2.0f);
        g.setColour(c.magentaBright.withAlpha(appear * 0.95f));
        g.drawEllipse(centre.x - inner, centre.y - inner, inner * 2.0f, inner * 2.0f, 2.0f);
        g.setColour(c.textPrimary.withAlpha(appear));
        g.setFont(juce::Font(juce::FontOptions(juce::jlimit(10.0f, 13.0f, inner * 0.35f),juce::Font::bold)));
        g.drawFittedText((levels_.size() > 1 || levels_.back().page > 0)
                             ? "BACK" : "CLOSE",
                         juce::Rectangle<int>((int)(centre.x - inner),
                                              (int)(centre.y - inner * 0.55f),
                                              (int)(inner * 2.0f), (int)inner),
                         juce::Justification::centred, 1);
        g.setColour(c.textSecondary.withAlpha(0.75f*appear));
        g.setFont(juce::Font(juce::FontOptions(juce::jlimit(8.f,10.f,inner*0.22f))));
        g.drawFittedText(levels_.back().title,
            {int(centre.x-inner+5),int(centre.y+inner*0.23f),int(inner*2-10),int(inner*0.45f)},
            juce::Justification::centred,1,0.7f);
        // Breadcrumb is informative and never steals a wedge/gesture.
        if (levels_.size() > 1 || hasMore() || levels_.back().page>0)
        {
            g.setColour(c.textSecondary.withAlpha(appear));
            g.setFont(juce::Font(juce::FontOptions(11.0f)));
            g.drawFittedText(levels_.back().title + "  ·  " + juce::String(levels_.back().page+1)
                    + "/" + juce::String(ApexRadialGeometry::pageCount(int(levels_.back().items.size()),kPageSize)),
                juce::Rectangle<int>((int)(centre.x - radius_), (int)(centre.y + radius_ + 5),
                                     (int)(radius_ * 2), 18),
                juce::Justification::centred, 1);
        }
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        if (e.eventComponent == this && !gesture_.active() && !watchSourceFlick_)
            updateHovered(e.getPosition());
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (e.eventComponent == this && gesture_.owns(pointerToken(e)))
            updateHovered(e.getPosition());
        else if (watchSourceFlick_ && isFlickEvent(e))
            updateHovered(getLocalPoint(nullptr, e.getScreenPosition()));
    }
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (closing_ || e.eventComponent != this) return;
        detachFlickSource();
        gesture_.begin(pointerToken(e),regionAt(e.getPosition()));
        if(gesture_.owns(pointerToken(e))) updateHovered(e.getPosition());
        else { hovered_=-1; repaintWheel(); }
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (closing_) return;
        if (e.eventComponent != this)
        {
            if (!watchSourceFlick_ || !isFlickEvent(e)) return;
            const auto position = getLocalPoint(nullptr, e.getScreenPosition());
            const float travel = position.toFloat().getDistanceFrom(anchor_.toFloat());
            detachFlickSource();
            // A stationary right click leaves the wheel open. The original
            // captured mouse may only commit a real wedge, not Back/Close.
            if (travel > radius_ * 0.39f && travel <= radius_ + 8.0f)
                activateSlot(regionAt(position));
            return;
        }
        const int region=gesture_.release(pointerToken(e),regionAt(e.getPosition()));
        hovered_=-1;
        repaintWheel();
        if(region==ApexRadialGesture::centre) backOrClose();
        else if(region==ApexRadialGesture::outside) closeMenu();
        else if(region>=0) activateSlot(region);
    }

private:
    static int pointerToken(const juce::MouseEvent& e) noexcept
    {
        // A pen and a finger can both report source index zero.
        return e.source.getIndex()*4+static_cast<int>(e.source.getType());
    }
    bool isFlickEvent(const juce::MouseEvent& e) const noexcept
    {
        return flickSource_!=nullptr && e.eventComponent==flickSource_.getComponent()
            && e.source.getType()==juce::MouseInputSource::InputSourceType::mouse;
    }
    int regionAt(juce::Point<int> pos) const noexcept
    {
        const float inner=radius_*0.34f;
        if(ApexRadialGeometry::isCentre(pos.x,pos.y,centre_.x,centre_.y,inner))
            return ApexRadialGesture::centre;
        if(pos.toFloat().getDistanceFrom(centre_.toFloat())>radius_+9.0f)
            return ApexRadialGesture::outside;
        const int index=ApexRadialGeometry::safeSectorAt(pos.x,pos.y,centre_.x,centre_.y,
            inner,radius_,slotCount());
        return slotEnabled(index)?index:ApexRadialGesture::neutral;
    }
    void activateSlot(int index)
    {
        if (closing_ || index<0) return;
        if (isMoreSlot(index))
        {
            ++levels_.back().page;
            pageChanged();
            return;
        }
        const auto* item = itemAtSlot(index);
        if (item == nullptr || ! item->isEnabled) return;
        if (item->subMenu != nullptr)
        {
            levels_.push_back({item->subMenu.get(), 0, item->text,
                               collectItems(*item->subMenu)});
            pageChanged();
            return;
        }

        // Return the canonical ID/action, not a forked command path.
        auto action = item->action;
        const auto id = item->itemID;
        auto completion = std::move(completion_);
        // A checked leaf is a snapshot. Do not flash the old checkmark
        // over the new state as the underlying control repaints.
        closeMenu(false, !item->isTicked);
        if (action) action();
        else if (completion && id > 0) completion(id);
    }

    struct Level
    {
        const juce::PopupMenu* menu;
        int page;
        juce::String title;
        std::vector<const juce::PopupMenu::Item*> items;
    };
    explicit ApexRadialContextMenu(juce::PopupMenu menu, Completion completion, juce::String title)
        : menu_(std::move(menu)), completion_(std::move(completion))
    {
        levels_.push_back({ &menu_, 0, std::move(title), collectItems(menu_) });
        setWantsKeyboardFocus(true);
        setInterceptsMouseClicks(true, true);
        setOpaque(false);
    }
    static bool hasUnsupportedItems(const juce::PopupMenu& menu)
    {
        juce::PopupMenu::MenuItemIterator it(menu);
        while (it.next())
        {
            const auto& item = it.getItem();
            if (item.customComponent != nullptr || item.customCallback != nullptr ||
                item.commandManager != nullptr)
                return true;
            if (item.subMenu != nullptr && hasUnsupportedItems(*item.subMenu))
                return true;
        }
        return false;
    }
    static std::vector<const juce::PopupMenu::Item*> collectItems(
        const juce::PopupMenu& source)
    {
        std::vector<const juce::PopupMenu::Item*> found;
        found.reserve((size_t) juce::jmax(0, source.getNumItems()));
        juce::PopupMenu::MenuItemIterator it(source);
        while (it.next())
        {
            const auto& item = it.getItem();
            if (!item.isSeparator && !item.isSectionHeader &&
                (item.subMenu != nullptr || item.action != nullptr || item.itemID != 0))
                found.push_back(&item);
        }
        return found;
    }
    int slotCount() const
    {
        return ApexRadialGeometry::slotCount(int(levels_.back().items.size()),kPageSize);
    }
    int actionIndex(int slot) const
    {
        return ApexRadialGeometry::actionAtSlot(slot,int(levels_.back().items.size()),
                                               levels_.back().page,kPageSize);
    }
    bool isMoreSlot(int slot) const { return actionIndex(slot)==-2; }
    const juce::PopupMenu::Item* itemAtSlot(int slot) const
    {
        const int index=actionIndex(slot);
        return index>=0 ? levels_.back().items[size_t(index)] : nullptr;
    }
    bool slotEnabled(int slot) const
    {
        const auto* item=itemAtSlot(slot);
        return isMoreSlot(slot) || (item && item->isEnabled);
    }
    bool hasMore() const
    {
        return levels_.back().items.size() > (size_t)(levels_.back().page + 1) * kPageSize;
    }
    void computeGeometry()
    {
        // Constrain the full wheel to the available parent viewport; on
        // a compact phone the same control adapts rather than clipping.
        radius_ = juce::jlimit(58.0f, 172.0f,
                       juce::jmin(getWidth(), getHeight()) * 0.43f);
        const auto previous=wheelPaintBounds();
        const float margin = radius_ + 10.0f;
        centre_ = { juce::jlimit((int)margin, juce::jmax((int)margin, getWidth() - (int)margin), anchor_.x),
                    juce::jlimit((int)margin, juce::jmax((int)margin, getHeight() - (int)margin), anchor_.y) };
        repaint(previous);
        repaintWheel();
    }
    juce::Rectangle<int> wheelPaintBounds() const
    {
        const int r=(int)std::ceil(radius_)+32;
        return {centre_.x-r,centre_.y-r,r*2,r*2};
    }
    void repaintWheel()
    {
        cachedWheel_={};
        repaint(wheelPaintBounds());
    }
    void beginTransition(float ms)
    {
        transitionStart_=juce::Time::getMillisecondCounterHiRes();
        transitionDuration_=ms;
        transitionFrom_=opacity_;
        startTimerHz(60);
    }

    void updateHovered(juce::Point<int> pos)
    {
        const int candidate=ApexRadialGeometry::safeSectorAt(pos.x,pos.y,centre_.x,
                        centre_.y,radius_*0.34f,radius_,slotCount());
        const int next=slotEnabled(candidate) ? candidate : -1;
        if (closing_) return;
        if (next != hovered_)
        {
            hovered_ = next;
            repaintWheel();
        }
    }
    void backOrClose()
    {
        if (levels_.back().page > 0)
        {
            --levels_.back().page;
            pageChanged();
        }
        else if (levels_.size() > 1)
        {
            levels_.pop_back();
            pageChanged();
        }
        else closeMenu();
    }
    void pageChanged()
    {
        gesture_.cancel(); detachFlickSource();
        hovered_=-1;
        opacity_=0.82f;
        repaintWheel();
        beginTransition(85.f);
    }
    void detachFlickSource()
    {
        if (watchSourceFlick_ && flickSource_ != nullptr)
            flickSource_->removeMouseListener(this);
        watchSourceFlick_ = false;
        flickSource_ = nullptr;
    }
    void closeMenu(bool notifyDismiss = true, bool animate = true)
    {
        if (closing_) { if (!animate) finishClose(); return; }
        stopTimer();
        detachFlickSource();
        // JUCE's showMenuAsync always completes with 0 on cancellation.
        // Preserve that contract: mixer/browser components clear their
        // "menu open" state even when the user taps outside or presses Esc.
        auto completion = std::move(completion_);
        closing_=true;
        gesture_.cancel();
        setInterceptsMouseClicks(false,false);
        giveAwayKeyboardFocus();
        if (animate && getParentComponent()!=nullptr && opacity_>0.05f)
        {
            beginTransition(90.f);
        }
        else finishClose();
        if (notifyDismiss && completion) completion(0);
    }
    void finishClose()
    {
        if (disposalScheduled_) return;
        disposalScheduled_=true;
        stopTimer();
        if (auto* parent = getParentComponent())
            parent->removeChildComponent(this);
        juce::Component::SafePointer<ApexRadialContextMenu> safe(this);
        juce::MessageManager::callAsync([safe]() mutable
        {
            if (safe != nullptr) delete safe.getComponent();
        });
    }
    void timerCallback() override
    {
        const auto t=juce::jlimit(0.f,1.f,float((juce::Time::getMillisecondCounterHiRes()-transitionStart_)/transitionDuration_));
        opacity_=float(ApexRadialGeometry::opacityAt(transitionFrom_,closing_ ? 0.f : 1.f,t));
        repaint(wheelPaintBounds()); // cached pixels only, no new text/path layout
        if (t>=1.f)
        {
            stopTimer();
            if (closing_) finishClose();
        }
    }

    juce::PopupMenu menu_;
    Completion completion_;
    std::vector<Level> levels_;
    juce::Point<int> anchor_;
    juce::Point<int> centre_;
    juce::Component::SafePointer<juce::Component> flickSource_;
    bool watchSourceFlick_ = false;
    float radius_ = 150.0f;
    juce::Image cachedWheel_;
    juce::Rectangle<int> cachedBounds_;
    double transitionStart_=0.0;
    float transitionDuration_=120.f, opacity_=0.35f, transitionFrom_=0.35f;
    bool closing_=false, disposalScheduled_=false;
    int hovered_ = -1;
    ApexRadialGesture gesture_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ApexRadialContextMenu)
};
} // namespace DAW
