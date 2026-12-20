#include "../../Source/UICore/StartupPanel.h"
#include "../../Source/UICore/SongwriterNotepad.h"
#include "../../Source/UICore/SendTouchGesture.h"
#include "../../Source/UICore/BubblegumV2PanelUI.h"
#include "../../Source/UICore/BubblegumMatrixLayout.h"
#include "../../Source/LinkAudio/ConversionProgress.h"
#include <iostream>
#include <stdexcept>

static int checks=0;
static void require(bool good,const char* message){++checks;if(!good)throw std::runtime_error(message);}
static juce::Component* childNamed(juce::Component& c,const juce::String& name)
{
    if(c.getName()==name)return &c;
    for(auto* child:c.getChildren())if(auto* found=childNamed(*child,name))return found;
    return nullptr;
}
static void frame(juce::Component& c,const juce::File& folder,const juce::String& name)
{
    const auto image=c.createComponentSnapshot(c.getLocalBounds());juce::MemoryOutputStream png;
    require(juce::PNGImageFormat().writeImageToStream(image,png)&&folder.getChildFile(name+".png").replaceWithData(png.getData(),png.getDataSize()),"GUI frame write failed");
}
static juce::MouseEvent eventFor(juce::Component& c,juce::Point<float> point,bool dragged=false)
{
    const auto now=juce::Time::getCurrentTime();
    return {juce::Desktop::getInstance().getMainMouseSource(),point,juce::ModifierKeys::leftButtonModifier,
        1,0,0,0,0,&c,&c,now,point,now,1,dragged};
}
static void startup(const juce::File& folder)
{
    for(bool mobile:{false,true})
    {
        DAW::StartupPanel panel(mobile);panel.setRecentFiles({});
        int newCount=0,openCount=0,audioCount=0,rescanCount=0,upgradeCount=0;
        panel.onNewProject=[&]{++newCount;};panel.onOpenProject=[&]{++openCount;};
        panel.onAudioSettings=[&]{++audioCount;};panel.onRescanPlugins=[&]{++rescanCount;};panel.onUpgradeProject=[&]{++upgradeCount;};
        const std::vector<juce::Point<int>> sizes=mobile?std::vector<juce::Point<int>>{{360,680},{740,340},{320,300}}:std::vector<juce::Point<int>>{{1080,650}};
        for(const auto size:sizes)
        {
            panel.setSize(size.x,size.y);
            frame(panel,folder,juce::String(mobile?"startup-mobile-":"startup-desktop-")+juce::String(size.x)+"x"+juce::String(size.y));
            for(int i=0;i<3;++i)
            {
                const auto bounds=panel.getActionBounds(i);
                require(bounds.getHeight()>=44&&panel.getLocalBounds().contains(bounds),"startup action clipped or too small");
                panel.mouseUp(eventFor(panel,bounds.getCentre().toFloat()));
            }
            const auto recent = panel.getActionBounds(5);
            require(recent.getHeight() >= 44 && panel.getLocalBounds().contains(recent), "recent project target clipped");
            for (int other : {0, 1, 2, 3, 14})
                require(!recent.intersects(panel.getActionBounds(other)), "recent project target overlaps another action");
            require(panel.getActionBounds(4).isEmpty(),"removed Upgrade Project retained a hit target");
            require(panel.getActionBounds(3).isEmpty()==mobile,"Rescan Plugins platform visibility incorrect");
            if(!mobile)panel.mouseUp(eventFor(panel,panel.getActionBounds(3).getCentre().toFloat()));
            const auto before=newCount;panel.mouseUp(eventFor(panel,panel.getActionBounds(0).getCentre().toFloat(),true));
            require(newCount==before,"startup action fired after a drag");
            for(auto* child:panel.getChildren())if(auto* button=dynamic_cast<juce::Button*>(child))
            {
                require(button->getButtonText()!="Upgrade Project","Upgrade Project still accessible");
                require(!mobile||button->getButtonText()!="Rescan Plugins","mobile Rescan Plugins still accessible");
            }
        }
        const auto token = juce::Uuid().toString();
        auto first = folder.getChildFile(token + "-first.dawproj");
        auto next = folder.getChildFile(token + "-next.dawproj");
        require(first.replaceWithText("a") && next.replaceWithText("b"), "recent fixture creation failed");
        panel.setRecentFiles({first, next, first, folder.getChildFile("absent.dawproj")});
        juce::File opened;
        panel.onOpenRecent = [&](const auto& file) { opened = file; };
        const auto history = panel.recentProjects();
        require(history.files.size() == 2 && history.files.front() == first, "recent files out of order or repeated");
        auto dropdown = history.menu();
        require(dropdown.getNumItems() == 2, "incorrect recent menu");
        juce::PopupMenu::MenuItemIterator it(dropdown);
        require(it.next() && it.getItem().action != nullptr, "missing recent action");
        panel.setRecentFiles({next, first});
        it.getItem().action();
        require(opened == first, "recent menu used mutable index");
        first.deleteFile(); next.deleteFile();
        require(panel.recentProjects().files.empty(), "deleted files still listed");
        require(newCount==(int)sizes.size()&&openCount==newCount&&audioCount==newCount,"startup action callbacks broken");
        require(upgradeCount==0&&rescanCount==(mobile?0:1),"removed startup action fired");
    }
}
static void notes(const juce::File& folder)
{
    const juce::String text=juce::String::fromUTF8("Notas: canci\xc3\xb3n\nSecond line - lyrics and ideas");
    for(bool phone:{false,true})
    {
        juce::Component root;root.setSize(phone?360:1080,phone?680:750);
        juce::String saved;int edits=0;
        DAW::SongwriterNotepad pad("Initial lyric",[&](const juce::String& s){saved=s;});
        root.addAndMakeVisible(pad);pad.onLyricsEdited=[&]{++edits;};pad.setPhonePresentation(phone);
        if(!phone)pad.setBounds(120,80,460,350);
        auto* editor=dynamic_cast<juce::TextEditor*>(childNamed(pad,"NotesText"));
        auto* minimize=dynamic_cast<juce::Button*>(childNamed(pad,"NotesMinimize"));
        auto* restore=dynamic_cast<juce::Button*>(childNamed(pad,"NotesRestore"));
        auto* close=dynamic_cast<juce::Button*>(childNamed(pad,"NotesClose"));
        require(editor&&minimize&&restore&&close,"Notes controls missing");
        require(saved.isEmpty()&&edits==0&&editor->getText()=="Initial lyric","opening Notes rewrote project lyrics");
        auto* lyrics=dynamic_cast<DAW::NotesEditor*>(editor);
        auto* ruler=dynamic_cast<DAW::NotesRuler*>(childNamed(pad,"NotesRuler"));
        auto button=[&](const juce::String& name)
        {
            auto* b=dynamic_cast<juce::Button*>(childNamed(pad,"Notes"+name));
            require(b && b->getHeight()>=44 && b->getWidth()>=44 && b->getY()>=editor->getBottom(),
                    "Missing or overlapping Notes transport target");
            return b;
        };
        require(lyrics && ruler && ruler->getBottom()<=editor->getY(),"Notes ruler overlaps lyrics");
        require(editor->areScrollbarsShown()!=phone,"Desktop/mobile scrollbar policy");
        DAW::NotesRuler::Timeline timeline{0,180,92,false,false};
        int seeks=0;
        pad.bindTimeline([&]{return timeline;},[&](double t){timeline.seconds=t;++seeks;});
        pad.onPlay=[&]{timeline.playing=true;};
        pad.onStop=[&]{timeline.playing=false;};
        pad.onHome=[&]{timeline.seconds=0;};
        button("Play")->onClick();
        require(timeline.playing && button("Play")->getToggleState(),"Notes play");
        ruler->mouseDown(eventFor(*ruler,{float(ruler->getWidth()-10),18}));
        require(timeline.seconds==180,"Notes seek end");
        ruler->mouseDrag(eventFor(*ruler,{float(ruler->getWidth()/2),18},true));
        ruler->mouseUp(eventFor(*ruler,{float(ruler->getWidth()/2),18},true));
        require(std::abs(timeline.seconds-90)<1 && seeks==2,"Notes scrub backwards");
        button("Stop")->onClick();
        button("Return to start")->onClick();
        require(!timeline.playing && timeline.seconds==0,"Notes stop/return");
        int recordPresses=0;
        pad.onRecord=[&]{++recordPresses; timeline.recording=!timeline.recording;};
        button("Record")->onClick();
        require(recordPresses==1 && button("Record")->getToggleState()
                && !button("Play")->isEnabled() && button("Stop")->isEnabled(),"Notes Record state");
        ruler->mouseDown(eventFor(*ruler,{88,20}));
        require(seeks==2 && !button("Return to start")->isEnabled(),"Recording allowed Notes seek");
        button("Record")->onClick();
        require(recordPresses==2 && !button("Record")->getToggleState()
                && button("Play")->isEnabled() && edits==0,"Notes recording stop altered lyrics");
        juce::Viewport* viewport=nullptr;
        for(auto* child:editor->getChildren())
            if(auto* v=dynamic_cast<juce::Viewport*>(child)) viewport=v;
        require(viewport!=nullptr,"Missing editor viewport");
        const auto longText=juce::String::repeatedString("Intro and Hook lyrics\n",100);
        editor->setText(longText,false);
        editor->setCaretPosition(0);
        viewport->setViewPosition(0,0);
        lyrics->beginTouch(60,120);
        lyrics->dragTouch(62,30,90);
        lyrics->endTouch(62,30,110);
        require(viewport->getViewPositionY()==90 && editor->getHighlightedRegion().isEmpty()
                && editor->getCaretPosition()==0 && editor->getText()==longText,"Scroll edited or selected lyrics");
        lyrics->beginTouch(40,25);
        lyrics->dragTouch(110,65,520);
        lyrics->endTouch(110,65,540);
        require(!editor->getHighlightedRegion().isEmpty(),"Deliberate touch selection lost");
        lyrics->beginTouch(60,30);
        lyrics->endTouch(60,30,45);
        require(editor->getHighlightedRegion().isEmpty(),"Single tap left selection");
        editor->insertTextAtCaret("added");
        const auto edited=editor->getText();
        button("Undo")->onClick();
        require(editor->getText()==longText,"Undo did not restore lyrics");
        button("Redo")->onClick();
        require(editor->getText()==edited,"Redo did not restore lyrics");
        timeline.seconds=54;
        ruler->refresh();
        editor->setText({},false);
        frame(pad,folder,phone?"notes-empty-portrait":"notes-empty-desktop");
        require(saved.isEmpty()&&edits==0,"empty Notes presentation rewrote lyrics");
        editor->setText(text,false);editor->onTextChange();
        require(saved==text&&edits==1,"Notes text bridge changed Unicode or missed dirty notification");
        const auto expanded=pad.getBounds();
        frame(pad,folder,phone?"notes-portrait":"notes-desktop");
        auto* recordButton=button("Record");
        timeline.recording=true;
        ruler->refresh();
        frame(pad,folder,phone?"notes-record-portrait":"notes-record-desktop");
        minimize->onClick();
        require(!recordButton->isVisible() && timeline.recording,"Minimizing changed the take");
        require(pad.isNotesBubble()&&pad.getWidth()==64&&pad.getHeight()==64,"Notes did not minimize to a bubble on this platform");
        require(!editor->isVisible()&&!ruler->isVisible()&&restore->isVisible(),"Notes bubble retained editor hit target");
        frame(pad,folder,phone?"notes-bubble-mobile":"notes-bubble-desktop");
        auto* bubbleComponent=static_cast<juce::Component*>(restore);
        bubbleComponent->mouseDown(eventFor(*restore,{32,24}));
        bubbleComponent->mouseDrag(eventFor(*restore,{-400,-300},true));
        bubbleComponent->mouseUp(eventFor(*restore,{-400,-300},true));
        require(root.getLocalBounds().contains(pad.getBounds())&&pad.isNotesBubble(),"bubble drag escaped the window or accidentally opened Notes");
        restore->onClick();
        require(!pad.isNotesBubble()&&editor->isVisible()&&pad.getBounds()==expanded,"Notes restore lost layout");
        require(editor->getText()==text&&saved==text&&edits==1,"Notes minimize/restore changed text");
        require(recordButton->isVisible() && recordButton->getToggleState(),"Restore lost Record");
        timeline.recording=false;
        ruler->refresh();
        if(!phone)
        {
            const float x=float(DAW::FloatingWindowBase::kBtnPadL+DAW::FloatingWindowBase::kBtnSize+DAW::FloatingWindowBase::kBtnGap+DAW::FloatingWindowBase::kBtnSize/2);
            pad.mouseDown(eventFor(pad,{x,float(DAW::FloatingWindowBase::kTitleH/2)}));
            require(pad.isNotesBubble(),"desktop title-bar minimize failed to create Notes bubble");
            restore->onClick();
            require(pad.getBounds()==expanded&&editor->getText()==text,"desktop title-bar restore lost bounds or text");
        }
        if(phone){root.setSize(740,340);require(pad.getBounds()==root.getLocalBounds(),"Notes failed landscape resize");frame(pad,folder,"notes-landscape");}
        close->onClick();require(!pad.isVisible()&&saved==text,"closing Notes lost text");
    }
}
static void matrixLayout()
{
    using namespace DAW::BubblegumMatrix;
    using Panel = DAW::BubblegumV2PanelUI;
    for (bool full : {false, true})
    {
        const int width = full ? 1280 : Panel::kPanelW;
        const auto desktop = button(width, true, full);
        const auto phone = button(width, false, full);
        require(phone.w == 0 && phone.h == 0, "Matrix retained a hit target on mobile");
        require(desktop.w > 0 && desktop.h > 0 && desktop.x >= 0 && desktop.y >= 0
                && desktop.x + desktop.w <= width
                && desktop.y + desktop.h <= Panel::kHeaderH,
                "Matrix toggle clipped or missing in desktop header");
    }

    require(layout(1280, 720, 0, 0).columns == 0, "Matrix created cards without sources");
    const auto check = [](int width, int height, int sources, int destinations)
    {
        const auto grid = DAW::BubblegumMatrix::layout(width, height, sources, destinations);
        require(grid.columns > 0 && grid.columns <= sources && grid.width > 0 && grid.gap >= 0,
                "Invalid Matrix source columns");
        const int right = grid.left + grid.columns * grid.width + (grid.columns - 1) * grid.gap;
        require(grid.left >= 0 && right <= width, "Matrix card extends past viewport width");
        require(grid.top >= 0 && grid.height > 0 && grid.top + grid.height <= height
                && grid.rows > 0 && grid.rows <= destinations
                && grid.height >= heading + grid.rows * rowHeight + footer,
                "Matrix visible destination rows do not fit the first card");
        return grid;
    };
    check(1280, 720, 1, 1);
    const auto wide = check(1440, 780, 32, 32);
    const auto narrow = check(408, 500, 32, 32);
    const auto shortView = check(408, 320, 32, 32);
    require(narrow.columns == 1 && wide.columns > narrow.columns && shortView.rows < narrow.rows,
            "Matrix failed to adapt source cards to parent resize");
}
static void gestures()
{
    using Gesture=DAW::SendTouchGesture;using Release=Gesture::Release;
    Gesture g;
    require(g.begin(0,100,100,true)&&g.level(),"active send was not claimed immediately");
    require(g.move(0,100,95)&&g.level()&&g.moved(),"quick send drag became scroll");
    require(g.move(0,100,400)&&g.level(),"send drag lost ownership outside initial row");
    require(g.release(0,100,400)==Release::Level,"send drag did not finish as level edit");
    require(g.begin(0,20,100,false),"scroll gesture rejected");
    require(g.move(0,20,125)&&!g.level()&&g.moved(),"row background did not remain scroll");
    require(g.move(0,20,100)&&g.release(0,20,100)==Release::None,"scroll back to origin accidentally became a tap");
    require(g.begin(0,100,100,true),"second level gesture rejected");
    require(!g.begin(1,110,100,true)&&g.cancelled(),"second finger did not cancel toggle eligibility");
    require(!g.move(0,100,75),"cancelled multi-touch gesture continued editing");
    require(g.release(1,110,100)==Release::Ignore,"second finger released the first gesture");
    require(g.release(0,100,100)==Release::Level&&g.cancelled(),"cancelled level did not close its existing gesture");
    require(g.begin(4,100,100,true)&&g.release(4,101,100)==Release::Level&&!g.moved(),"clean level tap no longer eligible for toggle");
    require(g.begin(4,20,100,false)&&g.release(4,20,100)==Release::Tap,"inactive send tap failed");
}
static void linkReading(const juce::File& folder)
{
    using namespace DAW::LinkAudio;
    ConversionProgress p;
    juce::TemporaryFile test(folder.getChildFile("link-reading"));
    const auto& dir=test.getFile();
    p.update(dir);
    require(p.status=="Reading media link... 0%", "reading must start at zero");
    require(dir.createDirectory().wasOk(), "cannot create temporary link workspace");
    const auto marker=dir.getChildFile("reading.step");
    auto report=[&](const juce::String& event) {
        require(marker.replaceWithText(juce::String(readingStep(event))), "cannot write reading milestone");
        p.update(dir);
    };
    report("[generic] Extracting URL: https://example.invalid/manifest");
    require(p.readingPercent==20, "do not interpret the URL as a manifest");
    report("[youtube] clip: Downloading android player API JSON");
    require(p.status=="Reading media link... 50%", "missing inline reading percentage");
    report("[generic] clip: Downloading webpage");
    require(p.readingPercent==50, "a retry must not regress reading progress");
    report("[info] clip: Downloading 1 format(s): 251");
    require(dir.getChildFile("media.json").replaceWithText("{"), "cannot write incomplete metadata");
    p.update(dir);
    require(p.reading && p.readingPercent==90, "incomplete metadata must not finish reading");
    require(dir.getChildFile("media.json").replaceWithText(R"({"duration":15})"), "cannot finish metadata");
    p.update(dir);
    require(!p.reading && p.readingPercent==100 && p.value==ConversionProgress::readingShare,
            "reading completion must not complete the download");
    require(readingLabel(100)=="Reading media link... 100%", "wrong reading completion text");
    require(dir.deleteRecursively(), "cannot clean up link test");
}
int main(int argc,char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    try{
        const auto folder=juce::File::getCurrentWorkingDirectory().getChildFile(argc>1?argv[1]:"interface-cleanup-frames");
        require(folder.createDirectory().wasOk(),"cannot create frames directory");
        gestures();matrixLayout();startup(folder);notes(folder);linkReading(folder);
        std::cout<<"PASS "<<checks<<" Notes desktop/mobile lifecycle, startup actions, Matrix layout and send-touch ownership assertions\n";
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
