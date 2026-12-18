#pragma once
#include <JuceHeader.h>
#include <vector>
#include <array>
#include <functional>
#include <algorithm>

namespace DAW::UI
{
// One flat, virtualized, bounded choice surface. It stores item identity, never
// returns a filtered row index, and commits on release rather than touch-down.
class ApexSelectionSheet final : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    struct Choice { int id=0; juce::String name,detail; bool native=false, enabled=true, ticked=false; };
    using Completion=std::function<void(int)>;

    static void show(juce::Component& anchor,juce::String title,
                     std::vector<Choice> choices,Completion completion,
                     int selected=0,bool pluginFilters=false,bool actionMenu=false,juce::Component* overlayParent=nullptr,bool notifyCancel=false)
    {
        auto* root=anchor.getTopLevelComponent();
        if(auto* window=dynamic_cast<juce::ResizableWindow*>(root))
            if(auto* content=window->getContentComponent())root=content;
        // Fullscreen editors can themselves be always-on-top siblings of the main view.
        if (overlayParent) root = overlayParent;
        if(root==nullptr)return;
        auto* sheet=new ApexSelectionSheet(std::move(title),std::move(choices),
                                            std::move(completion),selected,pluginFilters,actionMenu);
        sheet->anchor_=&anchor;
        sheet->notifyCancel_=notifyCancel;
       #if JUCE_WINDOWS
        // Native plugin HWND children draw above JUCE siblings. A temporary
        // peer keeps the same flat sheet visible above third-party editors.
        sheet->setBounds(root->getScreenBounds());
        sheet->addToDesktop(juce::ComponentPeer::windowIsTemporary);
        sheet->setVisible(true);
       #else
        root->addAndMakeVisible(sheet);
        sheet->setBounds(root->getLocalBounds());
       #endif
        sheet->toFront(true);sheet->enterModalState(true,nullptr,true);
        sheet->startTimerHz(5);
    }

    ~ApexSelectionSheet() override { stopTimer();list_.setModel(nullptr);setLookAndFeel(nullptr); }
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
        g.drawText(title_,surface_.reduced(16,8).removeFromTop(30),juce::Justification::centredLeft);
        if (actionMenu_) return;
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        g.setColour(juce::Colour(0xff969aaf));
        g.drawText(juce::String(visible_.size())+" results  /  tap to select",
                   surface_.withTrimmedTop(surface_.getHeight()-26).reduced(16,0),juce::Justification::centredLeft);
        if(visible_.empty())
        {
            g.setColour(juce::Colour(0xffa8acbd));
            g.drawText("No matches. Try another name, vendor or format.",list_.getBounds().reduced(12),juce::Justification::centred);
        }
    }
    void resized() override
    {
        const int preferredHeight = actionMenu_ ? 64 + 48 * static_cast<int>(choices_.size()) : 560;
        surface_=juce::Rectangle<int>(std::max(1,std::min(actionMenu_ ? 320 : 620,getWidth()-16)),
                                      std::max(1,std::min(preferredHeight,getHeight()-16)))
                    .withCentre(getLocalBounds().getCentre());
        auto a=surface_.reduced(12,10);
        auto header=a.removeFromTop(actionMenu_ ? 44 : 36);close_.setBounds(header.removeFromRight(actionMenu_ ? 52 : 32));
        if (!actionMenu_) { search_.setBounds(a.removeFromTop(34).reduced(2,2));a.removeFromTop(4); }
        if(filters_)
        {
            auto chips=a.removeFromTop(30);const int cw=chips.getWidth()/3;
            for(int i=0;i<3;++i)filtersButtons_[i].setBounds(chips.removeFromLeft(cw).reduced(2));
            a.removeFromTop(4);
        }
        if (!actionMenu_) a.removeFromBottom(22);
        list_.setBounds(a);
        list_.setRowHeight(actionMenu_ ? 48 : 44);
    }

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
        search_.onTextChange=[this]{rebuild();};
        search_.onEscapeKey=[this]{finish(0);};
        search_.onReturnKey=[this]{activate(std::max(0,list_.getSelectedRow()));};
        addChildComponent(search_);search_.setVisible(!actionMenu_);
        close_.setButtonText(actionMenu_ ? "Close" : "X");close_.onClick=[this]{finish(0);};addAndMakeVisible(close_);
        constexpr std::array<const char*,3> names{{"ALL","APEX","THIRD-PARTY"}};
        for(int i=0;i<3;++i)
        {
            auto& b=filtersButtons_[i];b.setButtonText(names[i]);
            b.onClick=[this,i]{filter_=i;rebuild();};b.setVisible(filters_);addChildComponent(b);
        }
        list_.setRowSelectedOnMouseDown(false);
        list_.setModel(this);list_.setColour(juce::ListBox::backgroundColourId,juce::Colours::transparentBlack);
        list_.getViewport()->setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
        list_.getViewport()->setScrollBarsShown(true,false);
        list_.getViewport()->setScrollBarThickness(6);
        list_.getViewport()->getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId,juce::Colour(0xff785394));
        addAndMakeVisible(list_);rebuild();
    }
    void timerCallback() override {if(!anchor_||!anchor_->isShowing())finish(0);}
    void rebuild()
    {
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
        for(std::size_t i=0;i<visible_.size();++i)if(choices_[visible_[i]].id==selected_)list_.selectRow((int)i);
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
        g.drawText((c.ticked ? juce::String::charToString(0x2713)+"  " : juce::String{})+c.name,20,3,width-40,c.detail.isEmpty()?height-6:21,juce::Justification::centredLeft,true);
        if(c.detail.isNotEmpty())
        {
            g.setFont(juce::Font(juce::FontOptions(10.5f)));g.setColour(juce::Colour(0xffa2a7bd));
            g.drawFittedText(c.detail,20,23,width-40,16,juce::Justification::centredLeft,1,0.78f);
        }
    }
    void listBoxItemClicked(int row,const juce::MouseEvent& e) override
    {if(!e.mouseWasDraggedSinceMouseDown()&&e.getDistanceFromDragStart()<7)activate(row);}
    void returnKeyPressed(int row) override {activate(row);}
    void activate(int row)
    {if(row>=0&&row<(int)visible_.size()&&choices_[visible_[row]].enabled)finish(choices_[visible_[row]].id);}
    void finish(int id)
    {
        if(finishing_)return;finishing_=true;stopTimer();
        auto fn=std::move(completion_);auto anchor=anchor_;
        setVisible(false);exitModalState(id);
        juce::MessageManager::callAsync([fn=std::move(fn),id,anchor,notify=notifyCancel_]() mutable {
            if(id!=0 || notify){if(fn && anchor)fn(id);}
            else if(anchor&&anchor->isShowing())anchor->grabKeyboardFocus();
        });
    }
    juce::String title_;std::vector<Choice> choices_;std::vector<int> visible_;Completion completion_;
    int selected_=0,filter_=0;bool filters_=false,actionMenu_=false,finishing_=false,notifyCancel_=false;
    juce::Component::SafePointer<juce::Component> anchor_;
    juce::Rectangle<int> surface_;
    juce::TextEditor search_;juce::TextButton close_;
    std::array<juce::TextButton,3> filtersButtons_;
    juce::ListBox list_;
};

// Preserve each action and its original menu ID when displaying a searchable
// flat list. Section paths distinguish identically named plugin parameters.
inline void showApexMenu(juce::PopupMenu& menu, const juce::PopupMenu::Options& options,
                         std::function<void(int)> completion = {})
{
    auto* anchor = options.getTargetComponent();
    if (!anchor) anchor = juce::Desktop::getInstance().findComponentAt(options.getTargetScreenArea().getCentre());
    if (!anchor) anchor = juce::Component::getCurrentlyFocusedComponent();
    std::vector<ApexSelectionSheet::Choice> choices;
    struct Action { int menuId; std::function<void()> invoke; };
    std::vector<Action> actions;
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
        },0,false,compact,nullptr,true);
}

class ApexChoiceBox : public juce::ComboBox
{
public:
    void showPopup() override
    {
        std::vector<ApexSelectionSheet::Choice> choices;
        for(int i=0;i<getNumItems();++i)
            choices.push_back({getItemId(i),getItemText(i),{},true,isItemEnabled(getItemId(i))});
        juce::Component::SafePointer<ApexChoiceBox> safe(this);
        ApexSelectionSheet::show(*this,getName().isNotEmpty()?getName().replace("C3 ","").replace("PRECISION ",""):(getTitle().isNotEmpty()?getTitle():"Select"),std::move(choices),
            [safe](int id){if(safe)safe->setSelectedId(id,juce::sendNotificationSync);},getSelectedId());
    }
};
}
