#include "../../Source/SelectionCore/TrackSelectionGesture.h"
#include "../../Source/UICore/MobilePanelGeometry.h"
#include "../../Source/UICore/MixerSendTarget.h"
#include "../../Source/UICore/MixerRoutingArt.h"
#include "../../Source/UICore/MixerMetalFrame.h"
#include "../../Source/UICore/SendTouchGesture.h"
#include "../../Source/Bubblegum/BubblegumSendStateCore.h"
#include "../../Source/Bubblegum/BubblegumSidechainStateCore.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/ArrangementToolCursor.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/EditorToolCore.h"
#include "../../Source/UICore/CursorThemeCore.h"
#include "../../Source/ProjectCore/ProjectPackageWriter.h"
#include "../../Source/ProjectCore/ProjectCatalog.h"
#include "../../Source/UICore/ApexMessageDialog.h"
#include "../../Source/UICore/CrashRecoveryDialogComponent.h"
#include "../../Source/AutomationSequence/AutomationSequenceDialogComponent.h"
#include "TransferSession.h"
#include <iostream>
#include <stdexcept>

static int checks=0;
static void require(bool good,const char* message) { ++checks; if (!good) throw std::runtime_error(message); }
static void frame(juce::Component& c,const juce::File& folder,const juce::String& name)
{
    juce::MemoryOutputStream png;
    require(juce::PNGImageFormat().writeImageToStream(c.createComponentSnapshot(c.getLocalBounds()),png)
        && folder.getChildFile(name+".png").replaceWithData(png.getData(),png.getDataSize()),"frame write failed");
}
static void mixerSendSockets()
{
    using namespace DAW;
    RoutingGraph graph;
    auto* a = graph.addNode("Verse", RoutingNodeType::Track, "a");
    auto* b = graph.addNode("Reverb", RoutingNodeType::Bus, "b");
    auto* c = graph.addNode("Delay", RoutingNodeType::Bus, "c");
    require(canAddMixerSend(graph,"a","b"), "missing send socket");
    require(!canAddMixerSend(graph,"a","a") && !canAddMixerSend(graph,"a","deleted")
        && !canAddMixerSend(graph,"master","a") && !canAddMixerSend(graph,"a","master"),
        "illegal or occupied destination");
    BubblegumSendStateCore sends;
    const auto initial = graph.getConnectionCount();
    auto tap = [&](bool dragged)
    {
        SendTouchGesture gesture;
        gesture.begin(2,100,100,false);
        if (dragged) gesture.move(2,100,77);
        const auto release = gesture.release(2,100,100);
        if (gesture.mayActivate(release,false) && canAddMixerSend(graph,"a","b"))
            sends.createSend(graph,"a","b");
    };
    tap(true);
    require(graph.getConnectionCount()==initial,"scroll created a send");
    tap(false);
    tap(false);
    require(graph.getConnectionCount()==initial+1 && sends.sendExists(graph,"a","b"),"duplicate send");
    require(!canAddMixerSend(graph,"b","a"), "feedback loop offered");
    sends.setSendActive(graph,"a","b",false);
    require(!canAddMixerSend(graph,"a","b"),"bypassed send shown as unused");
    graph.connect(b->id,c->id,ConnectionType::PreSend);
    require(!canAddMixerSend(graph,"b","c") && !canAddMixerSend(graph,"c","a"),
        "pre-fader send or indirect feedback path offered");
    graph.connect(a->id,c->id,ConnectionType::Sidechain);
    require(canAddMixerSend(graph,"a","c"),"sidechain masked valid separate send");
    BubblegumSidechainStateCore sidechains;
    require(canAddMixerSend(graph,"a","b",true) && !canAddMixerSend(graph,"b","a",true),
            "sidechain coexistence or cycle check");
    sidechains.createSidechain(graph,"a","b");
    require(!canAddMixerSend(graph,"a","b",true),"duplicate SC offered");
    sends.deleteSend(graph,"a","b");
    require(sidechains.sidechainExists(graph,"a","b") && !sends.sendExists(graph,"a","b"),
            "send removal affected SC or merely bypassed");
    sends.createSend(graph,"a","b");
    sidechains.deleteSidechain(graph,"a","b");
    require(sends.sendExists(graph,"a","b") && !sidechains.sidechainExists(graph,"a","b"),
            "SC removal affected audio or merely bypassed");
    sends.deleteSend(graph,"a","b");
    require(canAddMixerSend(graph,"a","b"),"removed send did not free its socket");

    juce::Image image(juce::Image::ARGB, 360, 420, true);
    // Native images on Windows finish drawing at EndDraw. Release the
    // graphics context before mapping any pixels for the assertions.
    {
        juce::Graphics g(image);
        hardware::chassis(g,100,400,44,60,false,juce::Colours::red,true);
        MixerRoutingArt::emptySocket(g,{160,365},false);
        MixerRoutingArt::socket(g,{210,365},juce::Colours::magenta,1.f,true);
    }
    for (int tool = int(ArrangementEditor::EditorTool::Split);
         tool <= int(ArrangementEditor::EditorTool::MultiSelect); ++tool)
    {
        using Theme = DAW::CursorThemeCore;
        const auto kind = Theme::kindForCursor(ArrangementEditor::cursorForTool(ArrangementEditor::EditorTool(tool)));
        require(int(kind) == int(Theme::CursorKind::Scissors)+tool-1,"wrong tool cursor");
        require(Theme::imageForDisplay(kind).getWidth() == 64,"stylus cursor resolution");
    }
    // A selected channel now follows its track hue at both ends of the
    // strip. This production contour replaced the old rainbow spectrum.
    juce::Image blue(juce::Image::ARGB, 100, 400, true);
    {
        juce::Graphics g(blue);
        hardware::chassis(g,100,400,44,60,false,juce::Colours::blue,true);
    }
    for (int y : {183,329})
    {
        const auto redRail = image.getPixelAt(2,y);
        const auto blueRail = blue.getPixelAt(2,y);
        require(redRail.getRed() > redRail.getGreen() + 25 && redRail.getRed() > redRail.getBlue() + 25,
                "red selected strip lost its track colour");
        require(blueRail.getBlue() > blueRail.getGreen() + 25 && blueRail.getBlue() > blueRail.getRed() + 25,
                "blue selected strip lost its track colour");
    }
    const auto grey = image.getPixelAt(160,365);
    require(grey.getAlpha()>220 && std::abs(grey.getRed()-grey.getBlue())<32,
        "empty send indicator invisible or coloured");
    require(image.getPixelAt(217,365).getAlpha()>175,"active jack has not expanded");
}

static void trackGroupTaps()
{
    using Gesture = DAW::TrackSelectionGesture;
    using Target = DAW::SelectionTarget;
    using Keys = juce::ModifierKeys;
    constexpr auto tracks = DAW::SelectionKind::Track;
    DAW::MultiSelectionCore group;
    ArrangementEditor::EditorToolState tools;
    const auto a = Target::track("Intro"), b = Target::track("Hook"), c = Target::track("Verse");
    const std::vector<Target> order {a, b, c};
    group.add(Target::clip("Intro", "take1"));
    group.add(Target::clip("Hook", "take2"));
    tools.toggleMultipleSelect();
    const auto tap = [&](int zone, int source, const Target& target, int dy = 0)
    {
        DAW::mobile::PhoneTransportTapState press;
        press.begin(zone, source);
        press.move(source, 0, dy);
        if (!press.release(source, zone, 0, 0)) return;
        Keys mods(Keys::leftButtonModifier);
        if (tools.getActiveTool() == ArrangementEditor::EditorTool::MultiSelect)
        {
            mods = Gesture::groupTap(mods);
            require(mods.isCommandDown() && !mods.isPopupMenu(), "Group tap mistaken for a context click");
        }
        Gesture::apply(group, target, mods, order);
    };
    tap(6, 0, a); // header
    tap(5, 1, b); // folded row
    tap(1, 2, c); // mixer
    require(group.count(tracks) == 3 && group.getPrimaryTarget(tracks) == c, "Group did not span three rows");
    tap(1, 2, b, 28);
    tap(6, 0, a, 32);
    require(group.count(tracks) == 3, "Scroll out and back toggled a member");
    tap(6, 1, b);
    require(!group.contains(b) && group.count(tracks) == 2 && group.getPrimaryTarget(tracks) == c,
            "Removing a member changed the other tracks");
    tap(5, 1, c);
    require(group.count(tracks) == 1 && group.getPrimaryTarget(tracks) == a, "Lost remaining primary");
    tap(1, 0, a);
    require(group.isEmpty(tracks) && !group.getPrimaryTarget(tracks).isValid(), "Last track stayed selected");
    tap(6, 1, a); tap(1, 0, b);
    Gesture::apply(group, a, Keys(Keys::rightButtonModifier), order);
    require(group.count(tracks) == 2 && group.getPrimaryTarget(tracks) == a, "Context click changed group");
    tools.toggleMultipleSelect();
    tap(6, 0, c);
    require(group.count(tracks) == 1 && group.contains(c), "Switching MultiSelect off did not restore a normal tap");
    Gesture::apply(group, b, Keys(Keys::commandModifier), order);
    require(group.count(tracks) == 2 && group.contains(b), "Keyboard toggle broken");
    Gesture::apply(group, a, Keys(Keys::shiftModifier), order);
    require(group.count(tracks) == 2 && group.contains(a) && !group.contains(c), "Shift range broken");
    Gesture::apply(group, c, Gesture::groupTap(Keys(Keys::shiftModifier)), order);
    require(group.count(tracks) == 3, "Additive range broken");
    require(group.count(DAW::SelectionKind::Clip) == 2, "Track taps changed selected clips");
}

// Provider metadata can be unavailable; EOF must still be checked against
// a known source length when verifying a completed save.
static void documentStreams()
{
    using IO = DAW::ProjectDocumentIO;
    using Target = IO::SaveTarget;
    for (bool provider : {false, true})
    {
        require(IO::targetForSave(true, provider, false, false) ==
                (provider ? Target::existingProvider : Target::existingLocal), "Save incorrectly prompts for a saved project");
        require(IO::targetForSave(false, provider, false, false) == Target::chooseLocation, "Untitled bypassed Save As");
        require(IO::targetForSave(true, provider, true, false) == Target::chooseLocation, "Archive could be overwritten as XML");
        require(IO::targetForSave(true, provider, false, true) == Target::chooseLocation, "Recovered revision bypassed Save As");
    }

    using Theme = DAW::CursorThemeCore;
    const auto builtCursors = [] {
        int n=0;
        for (int i=0; i<static_cast<int>(Theme::CursorKind::NumKinds); ++i)
            if (Theme::imageForDisplay(static_cast<Theme::CursorKind>(i)).isValid()) ++n;
        return n;
    };
    const auto arrow = Theme::getDefaultArrow();
    const auto beforeHover = builtCursors();
    require(Theme::kindForCursor(arrow)==Theme::CursorKind::Arrow, "Pen hover lost arrow artwork");
    require(builtCursors()==beforeHover, "Identifying an arrow generated unrelated cursors");
    require(Theme::getStandard(juce::MouseCursor::PointingHandCursor) == Theme::getDefaultArrow(), "Click target uses grab cursor");
    require(Theme::getStandard(juce::MouseCursor::LeftRightResizeCursor) == Theme::getResizeWE(), "Resize fell back to system artwork");
    juce::Image hover, grab;
    int hx=0, hy=0, gx=0, gy=0;
    require(Theme::getCursorArtwork(Theme::CursorKind::Hand, hover, hx, hy), "No hover cursor artwork");
    require(Theme::getCursorArtwork(Theme::CursorKind::DragHand, grab, gx, gy), "No active grab cursor artwork");
    require(hx==gx && hy==gy, "Grab changed the pointer anchor");
    require(hover.getWidth()==32 && hover.getHeight()==32 && grab.getWidth()==32 && grab.getHeight()==32, "Cursor artwork changed canvas size");
    int changed=0;
    for (int y=0; y<32; ++y)
        for (int x=0; x<32; ++x)
            if (hover.getPixelAt(x,y)!=grab.getPixelAt(x,y)) ++changed;
    require(changed>50, "Open and closed hands lack distinct silhouettes");

    require(Theme::imageForDisplay(Theme::CursorKind::Hand).getWidth()==64 &&
            Theme::imageForDisplay(Theme::CursorKind::DragHand).getWidth()==64,
            "High-DPI cursor images missing");
    require(Theme::kindForCursor(Theme::getHand())==Theme::CursorKind::Hand &&
            Theme::kindForCursor(Theme::getDraggingHand())==Theme::CursorKind::DragHand,
            "Pencil lost the grab state");
    require(Theme::getStandard(juce::MouseCursor::TopLeftCornerResizeCursor)==Theme::getResizeNWSE() &&
            Theme::getStandard(juce::MouseCursor::TopRightCornerResizeCursor)==Theme::getResizeNESW() &&
            Theme::getStandard(juce::MouseCursor::UpDownResizeCursor)==Theme::getResizeNS(),
            "Custom resize cursor directions lost");
    DAW::ApexCursorLookAndFeel look;
    juce::Component grip;
    grip.setMouseCursor(juce::MouseCursor::DraggingHandCursor);
    require(look.getMouseCursorFor(grip)==Theme::getHand(), "Idle grip starts clenched");
    grip.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    require(look.getMouseCursorFor(grip)==Theme::getDefaultArrow(), "Button gained the hand cursor");
    for (bool vertical : {false,true})
    {
        juce::ScrollBar bar(vertical);
        bar.setLookAndFeel(&look);
        bar.setSize(vertical ? 16 : 240,vertical ? 240 : 16);
        bar.setRangeLimits(0.,100.);
        bar.setCurrentRange(40.,20.);
        auto hits=[&](int p){return look.thumbAt(bar, vertical ? juce::Point<int>(8,p) : juce::Point<int>(p,8));};
        require(hits(120) && !hits(18) && !hits(220),"Scrollbar track incorrectly identified as draggable");
        bar.setCurrentRange(0.,100.);
        require(!hits(120),"Disabled scrollbar has grab cursor");
        bar.setLookAndFeel(nullptr);
    }

    struct UnknownLength : juce::MemoryInputStream
    {
        UnknownLength() : juce::MemoryInputStream("audio",5,false) {}
        juce::int64 getTotalLength() override { return 0; }
    } unknown;
    juce::MemoryOutputStream copied;
    require(DAW::ProjectDocumentIO::copy(unknown,copied,true) && copied.toString()=="audio", "unknown-size provider skipped backup bytes");
    juce::MemoryInputStream empty("",0,false);
    juce::MemoryOutputStream ignored;
    require(!DAW::ProjectDocumentIO::copy(empty,ignored),"empty project accepted");
    juce::MemoryInputStream emptyBackup("",0,false);
    require(DAW::ProjectDocumentIO::copy(emptyBackup,ignored,true),"new empty destination could not be backed up");
    struct PrematureEOF : juce::MemoryInputStream
    {
        PrematureEOF() : juce::MemoryInputStream("audio",5,false) {}
        int read(void*,int) override { return 0; }
    } left,right;
    require(!DAW::ProjectDocumentIO::equal(left,right),"failed source and provider reads falsely passed verification");
}

static void providerReopen(const juce::File& root)
{
    using IO = DAW::ProjectDocumentIO;
    const auto apex = root.getChildFile("private");
    const auto projects = apex.getChildFile("Projects");
    const auto provider = root.getChildFile("Files").getChildFile("Session 1.DAWPROJ");
    const auto local = projects.getChildFile(juce::Uuid().toString()).getChildFile(provider.getFileName());
    const auto imported = projects.getChildFile(juce::Uuid().toString()).getChildFile(provider.getFileName());
    juce::String error;
    require(provider.getParentDirectory().createDirectory().wasOk() && provider.replaceWithText("<DAWProject/>"),
            "provider setup failed");
    const juce::URL origin(provider);
    require(IO::importDocument(origin, local, error), "initial provider open failed");
    IO::rememberOrigin(local, origin, apex);
    for (int n = 1; n <= 3; ++n)
    {
        const auto restored = IO::recallOrigin(local, apex);
        require(restored && restored->toString(true) == origin.toString(true), "Recent lost the original provider destination");
        const auto revision = "<DAWProject take=\"" + juce::String(n) + "\"/>";
        require(local.replaceWithText(revision) && IO::publish(local, *restored, error), "repeat save failed");
        IO::rememberOrigin(local, *restored, apex);
        require(provider.loadFileAsString() == revision, "repeat save missed the selected file");
        require(IO::importDocument(origin, imported, error), "repeat provider open failed");
        require(IO::matchingWorkingCopy(imported, origin, apex) == local, "reopening duplicated the private project");
    }
    require(provider.getParentDirectory().getNumberOfChildFiles(juce::File::findFiles) == 1,
            "Save created a duplicate provider project");
    const auto other = juce::URL(root.getChildFile("Other").getChildFile(provider.getFileName()));
    require(IO::matchingWorkingCopy(imported, other, apex) == juce::File(), "same-name project inherited a different origin");
    require(imported.replaceWithText("<DAWProject take=\"4\"/>") && imported.getSize() == local.getSize()
            && IO::matchingWorkingCopy(imported, origin, apex) == juce::File(), "different revision replaced a private copy");
    require(!IO::recallOrigin(local.getSiblingFile("Session 1.unsent.dawproj"), apex),
            "a recovery copy inherited the original provider");
    require(!IO::recallOrigin(provider, apex), "non-private project inherited the original provider");
    const juce::URL content("content://com.example.documents/session1?account=alpha");
    IO::rememberOrigin(imported, content, apex);
    const auto grant = IO::recallOrigin(imported, apex);
    require(grant && grant->toString(true) == content.toString(true), "content URI was converted to a file path or stripped");
}

static void archive(const juce::File& root)
{
    const auto original=root.getChildFile("original"); original.createDirectory();
    const auto a=original.getChildFile("a.wav"), b=original.getChildFile("b.wav");
    require(a.replaceWithText("real-source-a-123")&&b.replaceWithText("real-source-b-456"),"fixture write failed");
    juce::ValueTree state("DAWProject");state.setProperty("version",10,nullptr);
    juce::ValueTree clips("Clips"),clip("AudioClip");
    clip.setProperty("id","clip1",nullptr);clip.setProperty("sourceFile",a.getFullPathName(),nullptr);
    clip.setProperty("startPosition",(juce::int64)48000,nullptr);
    juce::ValueTree tune("ApexTuneClipState");tune.setProperty("sourceFile",a.getFullPathName(),nullptr);
    tune.setProperty("rootNote",6,nullptr);clip.addChild(tune,-1,nullptr);clips.addChild(clip,-1,nullptr);state.addChild(clips,-1,nullptr);
    juce::ValueTree playlists("Playlists"),take("AudioClip");take.setProperty("sourceFile",b.getFullPathName(),nullptr);
    playlists.addChild(take,-1,nullptr);state.addChild(playlists,-1,nullptr);
    juce::ValueTree plugin("PluginChains");plugin.setProperty("data","opaque-plugin-state-ABCD==",nullptr);state.addChild(plugin,-1,nullptr);
    const auto originalXML=state.toXmlString();
    auto package=root.getChildFile("Song.apexzip");juce::String error;
    require(DAW::PortableProjectCore::pack(state,package,error),error.toRawUTF8());
    require(state.toXmlString()==originalXML,"packing mutated live snapshot");
    juce::ZipFile zip(package);require(zip.getNumEntries()==4,"duplicate media was not deduplicated");
    original.deleteRecursively();
    juce::File project;
    require(DAW::PortableProjectCore::unpack(package,root.getChildFile("device2"),project,error),error.toRawUTF8());
    auto xml=juce::XmlDocument::parse(project);require(xml!=nullptr,"extracted project not readable");
    auto restored=juce::ValueTree::fromXml(*xml);
    auto restoredClip=restored.getChildWithName("Clips").getChild(0);
    require(juce::File(restoredClip.getProperty("sourceFile").toString()).loadFileAsString()=="real-source-a-123","media failed after original removed");
    require(restoredClip.getProperty("startPosition")==clip.getProperty("startPosition"),"clip timing lost");
    require(restoredClip.getChild(0).getProperty("sourceFile")==restoredClip.getProperty("sourceFile"),"tune source not relocated");
    require(restored.getChildWithName("PluginChains").toXmlString()==plugin.toXmlString(),"opaque plugin state changed");
    require(juce::File(restored.getChildWithName("Playlists").getChild(0).getProperty("sourceFile").toString()).existsAsFile(),"inactive playlist take missing");
    using Writer = DAW::ProjectPackageWriter;
    using Package = DAW::PortableProjectCore;
    using IO = DAW::ProjectDocumentIO;
    const auto data = root.getChildFile("AppData");
    const auto local = data.getChildFile("Projects").getChildFile(juce::Uuid().toString()).getChildFile("Voz.apex");
    const auto external = root.getChildFile("Voz.apex");
    const auto other = root.getChildFile("New Mix.apex");
    const auto oldZip = root.getChildFile("Old.zip");
    require(package.copyFileTo(oldZip), "zip legacy fixture");
    require(Writer::projectName("Voz.apex") == "Voz.apex" && Writer::projectName("Voz.2") == "Voz.2.apex",
            "extension handling");
    require(Writer::write(restored, local, juce::URL(external), {}, error), "Save As with provider");
    require(local.hasIdenticalContentTo(external), "private mirror did not match");
    IO::rememberOrigin(local, juce::URL(external), data);
    const auto origin = IO::recallOrigin(local, data);
    require(origin && origin->getLocalFile() == external, "provider identity lost on relaunch");
    require(Writer::write(restored, other, {}, {}, error), "independent copy failed");
    const auto revision = Package::checksum(other);
    auto edited = restored.createCopy();
    edited.setProperty("lyrics", "Second session", nullptr);
    require(Writer::write(edited, local, *origin, {}, error), "Save to same provider failed");
    require(local.hasIdenticalContentTo(external) && revision == Package::checksum(other), "other project overwritten");
    const auto newRevision = Package::checksum(local);
    require(newRevision != revision, "latest changes missing");
    const auto history = local.getParentDirectory().getChildFile(".backups/Voz.history")
        .findChildFiles(juce::File::findFiles, false, "*.apex");
    require(history.size() == 1 && history[0].hasIdenticalContentTo(other), "previous complete package missing");
    require(!Writer::write(edited, local, *origin, other, error), "mismatched Files export accepted");
    require(newRevision == Package::checksum(local), "mismatched export replaced project");
    require(Writer::write(edited, local, *origin, external, error), "verified Files export failed");
    require(!Writer::write(state, local, *origin, {}, error), "missing source saved");
    auto emptySource = edited.createCopy();
    emptySource.getChildWithName("Clips").getChild(0).removeProperty("sourceFile", nullptr);
    require(!Writer::write(emptySource, local, *origin, {}, error), "empty audio clip saved");
    require(newRevision == Package::checksum(local) && local.hasIdenticalContentTo(external), "failed Save changed project");
    const auto clean = root.getChildFile("After Update");
    juce::ValueTree reopened;
    for (auto file : {package, oldZip, other, local, external})
    {
        require(Package::openDocument(file, reopened, error, clean), "fresh installation failed to open project");
        auto c = reopened.getChildWithName("Clips").getChild(0);
        require(juce::File(c.getProperty("sourceFile").toString()).loadFileAsString() == "real-source-a-123",
                "open did not restore exact audio");
        require(c.getProperty("sourceFile") == c.getChild(0).getProperty("sourceFile"), "tuner source lost");
    }
    require(reopened.getProperty("lyrics").toString() == "Second session", "Save lost edits");
    require(clean.findChildFiles(juce::File::findFiles, true, "*.wav").size() == 2, "duplicate working media on reopen");
    require(local.getSiblingFile("Voz.autosave.latest.apex").replaceWithText("<DAWProject/>"), "fixture");
    const auto catalog = DAW::ProjectCatalog::read(data.getChildFile("Projects"), data.getChildFile("favourites.json"),
                                                   {local, other, oldZip, package});
    require(catalog.items.size() == 4, "package browser lost or duplicated an item");
    juce::MemoryBlock prior;
    require(package.loadFileAsData(prior),"could not capture original package bytes");
    auto unchanged=[&] { juce::MemoryBlock current;return package.loadFileAsData(current) && current==prior; };
    require(!DAW::PortableProjectCore::pack(state,package,error),"missing sources incorrectly exported");
    require(unchanged(),"failed export replaced prior package");

    DAW::FilePublicationCore::injectFailureForTesting(DAW::PublicationFaultPoint::BeforeReplace);
    require(!DAW::PortableProjectCore::pack(restored,package,error),"publication fault ignored");
    DAW::FilePublicationCore::clearFailureForTesting();
    require(unchanged(),"publication fault destroyed prior package");
    juce::ZipFile::Builder corrupt;
    for (int i=0;i<zip.getNumEntries();++i)
    {
        const auto* entry=zip.getEntry(i);
        if (entry->filename.startsWith("Media/"))
        {
            const juce::String replacement="changed-source!!";
            corrupt.addEntry(new juce::MemoryInputStream(replacement.toRawUTF8(),replacement.getNumBytesAsUTF8(),true),0,entry->filename,juce::Time());
        }
        else corrupt.addEntry(zip.createStreamForEntry(i),0,entry->filename,juce::Time());
    }
    auto corruptFile=root.getChildFile("corrupt.apexzip");
    {juce::FileOutputStream out(corruptFile);require(corrupt.writeToStream(out,nullptr),"corrupt fixture write failed");}
    require(!DAW::PortableProjectCore::unpack(corruptFile,root.getChildFile("corrupt-unpack"),project,error),"modified media accepted");
    require(!root.getChildFile("corrupt-unpack").exists(),"failed extraction was not cleaned up");

    for (const auto& name : {"../escape","/absolute","Media/../../escape","C:/outside","Media\\outside"})
        require(!DAW::PortableProjectCore::safeName(name),"unsafe entry accepted");
    require(DAW::PortableProjectCore::localEntryName("Media/0/CON.wav") == "Media/0/Audio.wav", "reserved Windows filename not relocated");
    require(DAW::PortableProjectCore::localEntryName("Media/1/Lead?.wav") == "Media/1/Audio.wav", "mobile filename not relocated");
    require(DAW::PortableProjectCore::localEntryName("Media/2/Lead (2).wav") == "Media/2/Lead (2).wav", "portable filename changed");
    juce::ZipFile::Builder bad;
    const juce::String evil="bad";
    bad.addEntry(new juce::MemoryInputStream(evil.toRawUTF8(),3,true),0,"../escape",juce::Time());
    bad.addEntry(new juce::MemoryInputStream(evil.toRawUTF8(),3,true),0,"project.dawproj",juce::Time());
    const auto badFile=root.getChildFile("bad.zip");
    {juce::FileOutputStream out(badFile);require(bad.writeToStream(out,nullptr),"bad fixture failed");}
    require(!DAW::PortableProjectCore::unpack(badFile,root.getChildFile("unsafe"),project,error),"zip traversal accepted");
    require(!root.getChildFile("escape").exists(),"zip escaped extraction folder");
    auto copy=root.getChildFile("provider-copy.apexzip");
    require(DAW::ProjectDocumentIO::importDocument(juce::URL(package),copy,error),"document copy failed");
    auto first=package.createInputStream(),second=copy.createInputStream();
    require(first&&second&&DAW::ProjectDocumentIO::equal(*first,*second),"provider copy bytes changed");
    require(DAW::ProjectDocumentIO::publish(package,juce::URL(copy),error),error.toRawUTF8());
    auto shortFile=root.getChildFile("short.xml");shortFile.replaceWithText("<DAWProject/>");
    require(DAW::ProjectDocumentIO::publish(shortFile,juce::URL(copy),error),error.toRawUTF8());
    require(copy.loadFileAsString()=="<DAWProject/>","shorter save retained old tail bytes");
    auto empty=root.getChildFile("empty.dawproj");empty.create();
    require(!DAW::ProjectDocumentIO::importDocument(juce::URL(empty),root.getChildFile("empty-copy"),error),"empty project imported");
}
static void ui(const juce::File& frames)
{
    for (auto size : {juce::Point<int>(360,680),{393,735},{740,340},{880,660}})
    {
        const auto suffix=juce::String(size.x)+"x"+juce::String(size.y);
        DAW::UI::ApexMessageDialog confirm("Clear Current Automation","Delete automation for the current target only?","Delete","Cancel",{});
        confirm.setSize(size.x,size.y);
        for(auto* c:confirm.getChildren())require(confirm.getLocalBounds().contains(c->getBounds()),"confirmation child offscreen");
        frame(confirm,frames,"automation-"+suffix);
        DAW::RecoveryInfo info;info.wasUnsavedProject=true;info.autosaveTime=juce::Time::getCurrentTime();
        DAW::CrashRecoveryDialogComponent recovery(info);recovery.setSize(size.x-24,juce::jmin(430,size.y-60));
        frame(recovery,frames,"recovery-"+suffix);
        APEX::AutomationSeq::AutomationSequenceDialogComponent sequence({}, {}, {}, {});
        sequence.setSize(size.x-16,size.y-64);
        frame(sequence,frames,"sequence-"+suffix);
        // Rotation uses the same instance and preserves controls/parameters.
        sequence.setSize(740,340);sequence.setSize(size.x-16,size.y-64);
        for(auto* c:sequence.getChildren())
            if(c->isVisible())require(c->getWidth()>0 && c->getHeight()>0 && sequence.getLocalBounds().contains(c->getBounds()),"sequence control offscreen or collapsed");
    }
}
int main(int argc,char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto root=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("apex-mobile-test-"+juce::Uuid().toString());root.createDirectory();
    if (argc == 4 && juce::String(argv[1]) == "--exchange")
    {
        try
        {
            const auto cwd = juce::File::getCurrentWorkingDirectory();
            const auto output = cwd.getChildFile(argv[3]);
            if (juce::String(argv[2]) == "--create") TransferSession::produce(output);
            else TransferSession::receive(cwd.getChildFile(argv[2]), output);
            std::cout << "PASS portable project exchange " << output.getFileName() << std::endl;
            return 0;
        }
        catch (const std::exception& e) { std::cerr << e.what() << std::endl; return 1; }
    }
    const bool documentsOnly = argc == 2 && juce::String(argv[1]) == "--documents-only";
    const auto frames = argc > 1 && !documentsOnly ? juce::File::getCurrentWorkingDirectory().getChildFile(argv[1])
                                                  : root.getChildFile("frames");
    if (!documentsOnly) frames.createDirectory();
    try
    {
        documentStreams();
        providerReopen(root);
        archive(root);
        if (!documentsOnly)
        {
            mixerSendSockets();
            trackGroupTaps();
            ui(frames);
        }
        std::cout << "PASS " << checks << " checks\n";
        root.deleteRecursively();
        return 0;
    }
    catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<": "<<e.what()<<"\n";return 1;}
}
