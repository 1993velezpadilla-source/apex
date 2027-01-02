#pragma once
#include <JuceHeader.h>
#include "PickerTouch.h"
#include "ApexPhoneToolsVisuals.h"
#include <optional>
#if JUCE_IOS && JUCE_PLUGINHOST_AU
 #include "../../../../Apple/AudioUnitHostSigning.h"
#endif
#include <vector>
#include <array>
#include <functional>
#include <algorithm>

namespace DAW::UI
{
// JUCE keeps ordinary siblings behind always-on-top children, even after
// toFront(). A modal sheet opened by an embedded FX editor must stay visible.
inline void matchOverlayLayer(juce::Component& overlay, juce::Component& anchor, juce::Component& root)
{
   #if JUCE_ANDROID
    // A picker can be launched from the mixer while a separate FX editor
    // floats above it. A modal sheet must cover both, regardless of its anchor.
    juce::ignoreUnused(anchor, root);
    overlay.setAlwaysOnTop(true);
   #else
    for (auto* child = &anchor; child != nullptr && child != &root; child = child->getParentComponent())
        if (child->isAlwaysOnTop())
        {
            overlay.setAlwaysOnTop(true);
            break;
        }
   #endif
}

// Optional help for a single action. The public id is the original menu id.
struct ApexMenuHint { int id = 0; juce::String text; };

// One flat, virtualized, bounded choice surface. It stores item identity, never
// returns a filtered row index, and commits on release rather than touch-down.
class ApexSelectionSheet final : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    struct Choice { int id=0; juce::String name,detail; bool native=false, enabled=true, ticked=false; };
    using Completion=std::function<void(int)>;
    using RefreshExternal=std::function<bool(bool, juce::String&, std::vector<Choice>&)>;

    static void show(juce::Component& anchor,juce::String title,
                     std::vector<Choice> choices,Completion completion,
                     int selected=0,bool pluginFilters=false,bool actionMenu=false,juce::Component* overlayParent=nullptr,bool notifyCancel=false,
                     RefreshExternal refreshExternal={}, ApexMenuHint hint={})
    {
        auto* root=anchor.getTopLevelComponent();
        if(auto* window=dynamic_cast<juce::ResizableWindow*>(root))
            if(auto* content=window->getContentComponent())root=content;
        // Fullscreen editors can themselves be always-on-top siblings of the main view.
        if (overlayParent) root = overlayParent;
        if(root==nullptr)return;
        auto* sheet=new ApexSelectionSheet(std::move(title),std::move(choices),
                                            std::move(completion),selected,pluginFilters,actionMenu);
        if (hint.id > 0 && hint.text.isNotEmpty())
            sheet->hint_ = std::make_unique<RowHint>(*sheet, std::move(hint));
        sheet->anchor_=&anchor;
        sheet->refreshExternal_=std::move(refreshExternal);
        sheet->notifyCancel_=notifyCancel;
       #if JUCE_WINDOWS
        // Native plugin HWND children draw above JUCE siblings. A temporary
        // peer keeps the same flat sheet visible above third-party editors.
        sheet->setBounds(root->getScreenBounds());
        sheet->addToDesktop(juce::ComponentPeer::windowIsTemporary);
        sheet->setVisible(true);
       #else
        root->addAndMakeVisible(sheet);
        matchOverlayLayer(*sheet, anchor, *root);
        sheet->setBounds(root->getLocalBounds());
       #endif
        const bool takeFocus = sheet->isShowing();
        sheet->toFront(takeFocus);
        sheet->enterModalState(takeFocus, nullptr, true);
        sheet->startTimerHz(5);
    }

    ~ApexSelectionSheet() override { stopTimer();hint_.reset();list_.setModel(nullptr);setLookAndFeel(nullptr); }
    void parentSizeChanged() override
    { if(auto* p=getParentComponent())setBounds(p->getLocalBounds()); }
    void parentHierarchyChanged() override
    {if(!isOnDesktop()&&getParentComponent()==nullptr&&isCurrentlyModal())finish(0);}
    bool keyPressed(const juce::KeyPress& key) override
    {
        if(key==juce::KeyPress::escapeKey){finish(0);return true;}
        return false;
    }
    void inputAttemptWhenModal() override { finish(0); }
    void mouseDown(const juce::MouseEvent& e) override
    { if(!surface_.contains(e.getPosition()))finish(0); }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xb0000000));
        auto r=surface_.toFloat();
        g.setColour(juce::Colour(0xff11131e));g.fillRoundedRectangle(r,14);
        g.setColour(juce::Colour(0xff56316b));g.drawRoundedRectangle(r,14,1);
        g.setColour(juce::Colour(0xffff379c));
        g.setFont(juce::Font(juce::FontOptions(17.0f,juce::Font::bold)));
        g.drawText(title_,surface_.reduced(16,8).removeFromTop(30).withTrimmedRight(54),juce::Justification::centredLeft);
        if (actionMenu_) return;
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        g.setColour(juce::Colour(0xff969aaf));
        const bool external = filter_ == 2 && externalSummary_.isNotEmpty();
        if (surface_.getHeight() >= 320)
            g.drawFittedText(external ? externalSummary_ : juce::String(visible_.size())+" results  /  tap to select",
                             surface_.withTrimmedTop(surface_.getHeight()-26).reduced(16,0),
                             juce::Justification::centredLeft, 1, 0.85f);
        if(visible_.empty())
        {
            juce::String message = "No matches. Try another name, vendor or format.";
           #if JUCE_IOS && JUCE_PLUGINHOST_AU
            // An empty registry needs the same diagnosis even if a search
            // is active. Keep the ordinary no-match hint for a populated list.
            if (filter_ == 2 && (search_.getText().trim().isEmpty()
                || (external && std::none_of(choices_.begin(), choices_.end(),
                                              [](const Choice& c) { return !c.native; }))))
            {
                if (!external)
                    message = "AUv3 effects are available in Track FX and Master FX.\n"
                              "Open the mixer's FX panel and tap Add Effect, then AUv3.";
                else if (hostSigning_ == ios::HostSigning::missingProfilePermission)
                    message = "APEX requests Inter-App Audio, but its embedded profile does not list it.\n"
                              "Update the profile for the APEX App ID and sign APEX again.";
                else if (hostSigning_ == ios::HostSigning::missingRequestOnly)
                    message = "Inter-App Audio is listed in the profile but missing from the APEX signature.\n"
                              "Keep inter-app-audio enabled when signing APEX. Your effects can stay installed.";
                else if (hostSigning_ == ios::HostSigning::missingBoth)
                    message = "Inter-App Audio is missing from both APEX and its profile.\n"
                              "Enable it for the APEX App ID, update the profile and sign APEX again.";
                else if (hostSigning_ == ios::HostSigning::missing)
                    message = "Inter-App Audio is missing from the installed APEX signature.\n"
                              "Check the final signing profile and enable inter-app-audio for APEX.";
                else
                {
                    message = "No compatible AUv3 effects found. Instruments and MIDI plug-ins cannot be inserted here.\n";
                    if (hostSigning_ == ios::HostSigning::unknown)
                        message += "Could not read the app's signing permission. Check Inter-App Audio.";
                    else if (hostSigning_ == ios::HostSigning::requested)
                        message += "Inter-App Audio is in the signature. Tap AUv3 to rescan.";
                    else
                        message += "Tap AUv3 to scan again.";
                }
            }
           #endif
            g.setFont(juce::Font(juce::FontOptions(14.0f)));
            g.setColour(juce::Colour(0xffa8acbd));
            g.drawFittedText(message,list_.getBounds().reduced(12,4),juce::Justification::centred,5);
        }
    }
    void resized() override
    {
        touch_.cancel();
        if (hint_) hint_->cancel();
        const int preferredHeight = actionMenu_ ? 64 + 48 * static_cast<int>(choices_.size()) : 560;
        surface_=juce::Rectangle<int>(std::max(1,std::min(actionMenu_ ? 320 : 620,getWidth()-16)),
                                      std::max(1,std::min(preferredHeight,getHeight()-16)))
                    .withCentre(getLocalBounds().getCentre());
        auto a=surface_.reduced(12,10);
        const bool compact = surface_.getHeight() < 320;
        auto header=a.removeFromTop(actionMenu_ || !compact ? 44 : 36);
        close_.setBounds(header.removeFromRight(actionMenu_ ? 52 : 44));
        if (!actionMenu_) { search_.setBounds(a.removeFromTop(compact ? 36 : 44).reduced(2,1));a.removeFromTop(4); }
        if(filters_)
        {
            auto chips=a.removeFromTop(compact ? 34 : 42);const int cw=chips.getWidth()/3;
            for(int i=0;i<3;++i)filtersButtons_[i].setBounds(chips.removeFromLeft(cw).reduced(2));
            a.removeFromTop(4);
        }
        if (!actionMenu_ && !compact) a.removeFromBottom(22);
        list_.setBounds(a);
        list_.setRowHeight(actionMenu_ || !compact ? 48 : 44);
    }

   #if JUCE_IOS && JUCE_PLUGINHOST_AU && TARGET_OS_SIMULATOR
    bool searchExternalForProbe(const juce::String& name)
    {
        if (!refreshExternal_ || !filtersButtons_[2].isShowing()) return false;
        filtersButtons_[2].onClick();
        search_.setText(name,false);
        rebuild();
        return true;
    }
    bool chooseExternalForProbe(const juce::String& name)
    {
        if (finishing_ || !anchor_ || filter_ != 2 || search_.getText() != name || visible_.size() != 1)
            return false;
        const auto& choice = choices_[visible_.front()];
        if (choice.native || !choice.enabled || choice.id <= 0) return false;
        activate(0);
        return true;
    }
   #endif

    // QA uses this production renderer, not a screenshot painted from a mock.
    static bool writeDiagnosticFrames(const juce::File& folder)
    {
        if(folder.createDirectory().failed())return false;
        std::vector<Choice> choices{{17,"APEX Precision C","APEX  /  APEX Native",true},
                                   {31,"APEX Prism EQ","APEX  /  APEX Native",true},
                                   {94,"External format fixture","Third-party test vendor  /  VST3",false}};
        for(int n=0;n<80;++n)choices.push_back({100+n,"Catalog fixture "+juce::String(n),"Third-party test vendor  /  VST3",false});
        for(auto size:std::array<juce::Point<int>,3>{{{350,680},{740,340},{1080,700}}})
        {
            ApexSelectionSheet s("ADD EFFECT",choices,{},17,true);s.setSize(size.x,size.y);
            s.filter_=2;s.rebuild();if(s.visible_.size()!=81||s.choices_[s.visible_[0]].id!=94)return false;
            s.filter_=1;s.rebuild();if(s.visible_.size()!=2)return false;
            s.filter_=0;s.search_.setText("Prism",false);s.rebuild();
            if(s.visible_.size()!=1||s.choices_[s.visible_[0]].id!=31)return false;
            s.search_.setText({},false);s.rebuild();
            auto image=s.createComponentSnapshot(s.getLocalBounds());
            juce::FileOutputStream stream(folder.getChildFile("picker-"+juce::String(size.x)+"x"+juce::String(size.y)+".png"));
            if(!stream.openedOk()||!juce::PNGImageFormat().writeImageToStream(image,stream))return false;
        }
        return folder.getChildFile("picker-report.txt").replaceWithText(
            "APEX_SELECTION_SHEET_PASS sizes=3 stable_ids=true native_external_filters=true search=true virtual_rows=83\n");
    }

private:
    // Observe the existing list gesture. The ListBox model remains the only
    // place that runs an action, and decides before mouseUp reaches listeners.
    class RowHint final : private juce::MouseListener, private juce::Timer
    {
    public:
        RowHint(ApexSelectionSheet& s, ApexMenuHint h) : sheet(s), hint(std::move(h))
        {
            sheet.addChildComponent(card);
            sheet.list_.addMouseListener(this,true);
        }
        ~RowHint() override { sheet.list_.removeMouseListener(this); cancel(); }

        bool matches(int row) const
        {
            return juce::isPositiveAndBelow(row,sheet.visible_.size())
                && sheet.choices_[sheet.visible_[row]].id == hint.id;
        }
        void cancel()
        {
            stopTimer();
            card.dismiss();
            ripple.cancel();
            pressed.reset();
            hovering = shown = false;
        }
        bool consumes(int row, const juce::MouseEvent& e)
        {
            if (!matches(row)) return false;
            if (!stationary(e) || e.mods.isPopupMenu()) return true;
            // The info icon is a separate target. Never run the action when
            // a tap starts or ends on it. A slow UI may also deliver Up first.
            const auto pos=e.getEventRelativeTo(&sheet.list_);
            const int infoLeft=sheet.list_.getRowPosition(row,true).getRight()-38;
            const bool info=pos.getMouseDownX()>=infoLeft || pos.x>=infoLeft;
            if (!shown && (info || e.getLengthOfMousePress() >= holdMs)) reveal();
            return shown;
        }

    private:
        int rowAt(const juce::MouseEvent& e) const
        {
            auto& list=sheet.list_;
            const auto p=e.getEventRelativeTo(&list).getPosition();
            if (!list.getLocalBounds().contains(p)) return -1;
            const int row=list.getRowContainingPosition(p.x,p.y);
            return matches(row) && list.getRowPosition(row,true).contains(p) ? row : -1;
        }
        void mouseDown(const juce::MouseEvent& e) override
        {
            cancel();
            rowIndex=rowAt(e);
            if (rowIndex<0 || !sheet.touch_.accepts(e)
                || juce::Desktop::getInstance().getNumDraggingMouseSources()>1) return;
            pressed=e.source;
            initialY=sheet.list_.getViewport()->getViewPositionY();
            if (e.mods.isPopupMenu()) return reveal();
            ripple.begin(e,holdMs,8);
            startTimer(holdMs);
        }
        bool stationary(const juce::MouseEvent& e) const
        {
            return pressed && *pressed==e.source && rowAt(e)==rowIndex
                && initialY==sheet.list_.getViewport()->getViewPositionY()
                && e.getDistanceFromDragStart()<8 && sheet.touch_.accepts(e);
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (!stationary(e)) cancel();
        }
        void mouseUp(const juce::MouseEvent&) override
        {
            stopTimer();
            pressed.reset();
            ripple.cancel();
        }
        void mouseMove(const juce::MouseEvent& e) override
        {
            if (!e.source.isMouse() || e.mods.isAnyMouseButtonDown() || pressed) return;
            const int row=rowAt(e);
            if (row<0) return cancel();
            if (hovering || shown) return;
            hovering=true;
            rowIndex=row;
            initialY=sheet.list_.getViewport()->getViewPositionY();
            startTimer(holdMs);
        }
        void mouseEnter(const juce::MouseEvent& e) override { mouseMove(e); }
        void mouseExit(const juce::MouseEvent&) override { if (hovering) cancel(); }
        void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override { cancel(); }
        void timerCallback() override
        {
            if ((!hovering && (!pressed || !pressed->isDragging()))
                 || juce::Desktop::getInstance().getNumDraggingMouseSources()>1
                 || initialY!=sheet.list_.getViewport()->getViewPositionY()) return cancel();
            reveal();
        }
        void reveal()
        {
            stopTimer();
            if (!matches(rowIndex) || !sheet.isShowing()) return cancel();
            shown=true;
            // Parent to the modal sheet, not its top-level window. The card
            // must absorb a dismiss tap instead of triggering the row under it.
            auto& list=sheet.list_;
            const auto row=sheet.getLocalArea(&list,list.getRowPosition(rowIndex,true).getIntersection(list.getLocalBounds()));
            const int w=juce::jmin(370,sheet.getWidth()-8);
            const bool below=row.getY()<96;
            const int h=juce::jmin(90,(below ? sheet.getHeight()-row.getBottom() : row.getY())-3);
            if (w<100 || h<40) return;
            card.setBounds((sheet.getWidth()-w)/2,below ? row.getBottom() : row.getY()-h,w,h);
            card.setAnchor(w/2,below);
            card.show(sheet.choices_[sheet.visible_[rowIndex]].name,hint.text);
            card.toFront(false);
        }
        static constexpr int holdMs=480;
        ApexSelectionSheet& sheet;
        ApexMenuHint hint;
        phoneui::ToolHintCard card;
        ::apex::HoldRipple ripple;
        std::optional<juce::MouseInputSource> pressed;
        int rowIndex=-1, initialY=0;
        bool hovering=false, shown=false;
    };

    class SheetLook final : public juce::LookAndFeel_V4
    {
        void drawButtonBackground(juce::Graphics& g,juce::Button& b,const juce::Colour&,bool over,bool down) override
        {
            auto r=b.getLocalBounds().toFloat().reduced(.5f);
            g.setColour(juce::Colour(b.getToggleState()?0xff773d9e:over||down?0xff34324b:0xff242636));
            g.fillRoundedRectangle(r,7);
        }
        juce::Font getTextButtonFont(juce::TextButton&,int) override
        {return juce::Font(juce::FontOptions(12.0f));}
    } look_;
    ApexSelectionSheet(juce::String title,std::vector<Choice> choices,Completion completion,int selected,bool filters,bool actionMenu=false)
        :title_(std::move(title)),choices_(std::move(choices)),completion_(std::move(completion)),selected_(selected),filters_(filters),actionMenu_(actionMenu)
    {
        setWantsKeyboardFocus(true);setLookAndFeel(&look_);
        search_.setTextToShowWhenEmpty(filters_ ? "Search name, vendor or format" : "Search",juce::Colour(0xff898ea4));
        search_.setColour(juce::TextEditor::backgroundColourId,juce::Colour(0xff1b1e2d));
        search_.setColour(juce::TextEditor::textColourId,juce::Colour(0xffeeedf7));
        search_.setColour(juce::TextEditor::outlineColourId,juce::Colour(0xff45405b));
        search_.setColour(juce::TextEditor::focusedOutlineColourId,juce::Colour(0xffb46bea));
        search_.setFont(juce::Font(juce::FontOptions(14.0f)));
        search_.setJustification(juce::Justification::centredLeft);
        search_.onTextChange=[this]{rebuild();};
        search_.onEscapeKey=[this]{finish(0);};
        search_.onReturnKey=[this]{activate(std::max(0,list_.getSelectedRow()));};
        addChildComponent(search_);search_.setVisible(!actionMenu_);
        close_.setButtonText(actionMenu_ ? "Close" : "X");close_.onClick=[this]{finish(0);};addAndMakeVisible(close_);
        constexpr std::array<const char*,3> names{{"ALL","APEX","THIRD-PARTY"}};
        for(int i=0;i<3;++i)
        {
            auto& b=filtersButtons_[i];b.setButtonText(names[i]);
            b.onClick=[this,i]{
                const bool switching = filter_ != i;
                filter_ = i;
                if (i == 2 && refreshExternal_)
                {
                    // An explicit tap bypasses the metadata refresh interval.
                   #if JUCE_IOS && JUCE_PLUGINHOST_AU
                    hostSigning_ = ios::installedHostSigning();
                   #endif
                    if (switching) search_.setText({},false);
                    refreshEffects(true);
                }
                else rebuild();
            };
            b.setVisible(filters_);addChildComponent(b);
        }
       #if JUCE_IOS && JUCE_PLUGINHOST_AU
        if (filters_) filtersButtons_[2].setButtonText("AUv3");
       #endif
        list_.setRowSelectedOnMouseDown(false);
        list_.setModel(this);list_.setColour(juce::ListBox::backgroundColourId,juce::Colours::transparentBlack);
        list_.getViewport()->setScrollBarsShown(true,false);
        list_.getViewport()->setScrollBarThickness(6);
        list_.getViewport()->getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId,juce::Colour(0xff785394));
        addAndMakeVisible(list_);rebuild();
    }
    void refreshEffects(bool force)
    {
        const auto position = list_.getViewport()->getViewPosition();
        if (!refreshExternal_(force, externalSummary_, choices_)) return;
        rebuild();
        if (!force) list_.getViewport()->setViewPosition(position);
    }
    void timerCallback() override
    {
        if (!anchor_ || !anchor_->isShowing()) return finish(0);
        if (!refreshExternal_ || filter_ == 1 || !isShowing()
            || juce::Desktop::getInstance().getNumDraggingMouseSources() != 0)
            return;
        // Keep ALL and AUv3 live during searches and partial results. The
        // catalog limits polling to once per second. An unchanged revision
        // leaves the rows untouched and never resets the user's scroll.
        refreshEffects(false);
    }
    void rebuild()
    {
        touch_.cancel();
        if (hint_) hint_->cancel();
        list_.getViewport()->setViewPosition(0, 0);
        visible_.clear();const auto text=search_.getText().trim();
        for(std::size_t i=0;i<choices_.size();++i)
        {
            const auto& c=choices_[i];
            if((filter_==1&&!c.native)||(filter_==2&&c.native))continue;
            if(text.isNotEmpty()&&!(c.name+" "+c.detail).containsIgnoreCase(text))continue;
            visible_.push_back((int)i);
        }
        for(int i=0;i<3;++i)filtersButtons_[i].setToggleState(i==filter_,juce::dontSendNotification);
        list_.updateContent();list_.deselectAllRows();
        for(std::size_t i=0;i<visible_.size();++i)
            if(choices_[visible_[i]].id==selected_)list_.selectRow((int)i, text.isNotEmpty());
        repaint();
    }
    int getNumRows() override{return (int)visible_.size();}
    void paintListBoxItem(int row,juce::Graphics& g,int width,int height,bool selected) override
    {
        if(row<0||row>=(int)visible_.size())return;
        const auto& c=choices_[visible_[row]];
        auto r=juce::Rectangle<float>(2,2,(float)width-4,(float)height-4);
        g.setColour(juce::Colour(selected||c.id==selected_?0xff382542:0xff1c1f2c));g.fillRoundedRectangle(r,7);
        g.setColour(c.native?juce::Colour(0xffff389e):juce::Colour(0xffae82f4));g.fillRoundedRectangle(9,12,3,20,1);
        g.setColour(juce::Colour(0xfff3f1fa));g.setFont(juce::Font(juce::FontOptions(14.0f)));
        g.setOpacity(c.enabled ? 1.0f : 0.42f);
        const auto label = (c.ticked ? juce::String::charToString(0x2713)+"  " : juce::String{})+c.name;
        if (hint_ && hint_->matches(row))
        {
            g.drawFittedText(label,20,3,width-54,c.detail.isEmpty()?height-6:21,juce::Justification::centredLeft,1,0.8f);
            auto icon=juce::Rectangle<float>(16,16).withCentre({float(width-19),float(height)/2});
            g.setColour(juce::Colour(0xff72e8ff));
            g.drawEllipse(icon,1.f);
            g.setFont(juce::Font(juce::FontOptions(12.f,juce::Font::bold)));
            g.drawText("i",icon,juce::Justification::centred);
        }
        else g.drawText(label,20,3,width-40,c.detail.isEmpty()?height-6:21,juce::Justification::centredLeft,true);
        if(c.detail.isNotEmpty())
        {
            g.setFont(juce::Font(juce::FontOptions(10.5f)));g.setColour(juce::Colour(0xffa2a7bd));
            g.drawFittedText(c.detail,20,23,width-40,16,juce::Justification::centredLeft,1,0.78f);
        }
    }
    void listBoxItemClicked(int row,const juce::MouseEvent& e) override
    {
        if (hint_ && hint_->consumes(row,e))
        {
            list_.deselectAllRows();
            touch_.restoreAfterSuppressedClick(e);
            return;
        }
        if (e.source.isTouch())
        {
            if (touch_.accepts(e)) activate(row);
            else
            {
                // ListBox selects a row before consulting the model. Undo a
                // speculative selection so Return cannot open it after a swipe.
                list_.deselectAllRows();
                touch_.restoreAfterSuppressedClick(e);
            }
            return;
        }
        if (!e.mouseWasDraggedSinceMouseDown() && e.getDistanceFromDragStart()<7) activate(row);
    }
    void returnKeyPressed(int row) override {activate(row);}
    void activate(int row)
    {if(row>=0&&row<(int)visible_.size()&&choices_[visible_[row]].enabled)finish(choices_[visible_[row]].id);}
    void finish(int id)
    {
        if(finishing_)return;finishing_=true;stopTimer();
        auto fn=std::move(completion_);auto anchor=anchor_;
        const bool notify = notifyCancel_;
        setVisible(false);exitModalState(id);
        juce::MessageManager::callAsync([fn=std::move(fn),id,anchor,notify]() mutable {
            if(id!=0 || notify){if(fn && anchor)fn(id);}
            else if(anchor&&anchor->isShowing())anchor->grabKeyboardFocus();
        });
    }
    RefreshExternal refreshExternal_;
    juce::String externalSummary_;
   #if JUCE_IOS && JUCE_PLUGINHOST_AU
    ios::HostSigning hostSigning_ = ios::HostSigning::unknown;
   #endif
    juce::String title_;std::vector<Choice> choices_;std::vector<int> visible_;Completion completion_;
    int selected_=0,filter_=0;bool filters_=false,actionMenu_=false,finishing_=false,notifyCancel_=false;
    juce::Component::SafePointer<juce::Component> anchor_;
    juce::Rectangle<int> surface_;
    juce::TextEditor search_;juce::TextButton close_;
    std::array<juce::TextButton,3> filtersButtons_;
    juce::ListBox list_;
    PickerTouch touch_ { *list_.getViewport() };
    std::unique_ptr<RowHint> hint_;
};

// Preserve each action and its original menu ID when displaying a searchable
// flat list. Section paths distinguish identically named plugin parameters.
inline void showApexMenu(juce::PopupMenu& menu, const juce::PopupMenu::Options& options,
                         std::function<void(int)> completion = {}, ApexMenuHint hint = {})
{
    auto* anchor = options.getTargetComponent();
    if (!anchor) anchor = juce::Desktop::getInstance().findComponentAt(options.getTargetScreenArea().getCentre());
    if (!anchor) anchor = juce::Component::getCurrentlyFocusedComponent();
    std::vector<ApexSelectionSheet::Choice> choices;
    struct Action { int menuId; std::function<void()> invoke; };
    std::vector<Action> actions;
    int hintChoice=0;
    auto collect = [&](auto& visit, const juce::PopupMenu& level, juce::String path, bool enabled) -> bool {
        juce::String section;
        juce::PopupMenu::MenuItemIterator it(level);
        while (it.next()) {
            const auto& item=it.getItem();
            if (item.customComponent || item.customCallback || item.commandManager) return false;
            if (item.isSectionHeader) { section=item.text; continue; }
            if (item.isSeparator) continue;
            auto detail=path;
            if (section.isNotEmpty()) detail+=(detail.isEmpty()?"":" / ")+section;
            if (item.subMenu) {
                if (!visit(visit,*item.subMenu,detail+(detail.isEmpty()?"":" / ")+item.text,
                           enabled && item.isEnabled)) return false;
            } else if (item.itemID || item.action) {
                actions.push_back({item.itemID,item.action});
                if (hint.id>0 && item.itemID==hint.id) hintChoice=int(actions.size());
                if (item.shortcutKeyDescription.isNotEmpty())
                    detail+=(detail.isEmpty()?"":"  ")+item.shortcutKeyDescription;
                choices.push_back({int(actions.size()),item.text,detail,true,enabled && item.isEnabled,item.isTicked});
            }
        }
        return true;
    };
    if (!anchor || !collect(collect,menu,{},true) || choices.empty()) {
        menu.showMenuAsync(options,std::move(completion));
        return;
    }
    const bool compact=choices.size()<=8;
    auto title=anchor->getTitle();
    if (title.isEmpty()) title=anchor->getName();
    ApexSelectionSheet::show(*anchor,title.isEmpty()?"Actions":title,std::move(choices),
        [actions=std::move(actions),done=std::move(completion)](int id) {
            if (id<=0) { if (done) done(0); return; }
            const auto& entry=actions.at(size_t(id-1));
            if (done) done(entry.menuId);
            if (entry.invoke) entry.invoke();
        },0,false,compact,nullptr,true,{}, {hintChoice, std::move(hint.text)});
}

class ApexChoiceBox : public juce::ComboBox
{
public:
    // A touch beginning over a selector may be navigating the containing
    // settings panel. Keep the mouse, keyboard and text editing paths native.
    void mouseDown(const juce::MouseEvent& e) override
    {
        touchSource_ = -1;
        if (!e.source.isTouch() || isTextEditable()) return juce::ComboBox::mouseDown(e);
        if (!isEnabled() || e.mods.isPopupMenu() || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1) return;
        touchSource_ = e.source.getIndex();
        touchDown_ = e.getScreenPosition();
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || isTextEditable()) return juce::ComboBox::mouseDrag(e);
        if (!stationary(e)) touchSource_ = -1;
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || isTextEditable()) return juce::ComboBox::mouseUp(e);
        const bool tap = stationary(e);
        touchSource_ = -1;
        if (tap && isEnabled() && !isPopupActive() && getLocalBounds().contains(e.getEventRelativeTo(this).getPosition()))
            showPopup();
    }

    void showPopup() override
    {
        std::vector<ApexSelectionSheet::Choice> choices;
        for(int i=0;i<getNumItems();++i)
            choices.push_back({getItemId(i),getItemText(i),{},true,isItemEnabled(getItemId(i))});
        juce::Component::SafePointer<ApexChoiceBox> safe(this);
        ApexSelectionSheet::show(*this,getName().isNotEmpty()?getName().replace("C3 ","").replace("PRECISION ",""):(getTitle().isNotEmpty()?getTitle():"Select"),std::move(choices),
            [safe](int id){
                if (safe) safe->hidePopup();
                if (safe && id != 0) safe->setSelectedId(id, juce::sendNotificationSync);
            },getSelectedId(),false,false,nullptr,true);
    }
private:
    bool stationary(const juce::MouseEvent& e) const
    {
        return e.source.getIndex() == touchSource_ && touchDown_.getDistanceFrom(e.getScreenPosition()) < 8
            && juce::Desktop::getInstance().getNumDraggingMouseSources() <= 1;
    }
    int touchSource_ = -1;
    juce::Point<int> touchDown_;
};
}
