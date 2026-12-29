#include <JuceHeader.h>
#include "../../../Source/UICore/TrackPlaylistPanel.h"
#include "../../../Source/UICore/TrackList.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ArrangementViewCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipGlueStaticDspCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipRenderCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipCheckedCopyCore.h"
#include "../../../Source/SoundEngineCore/PlaylistSnapshotExchange.h"
#include "../../../Source/SoundEngineCore/PlaylistIdentityRenderSnapshot.h"
#include "../../../Source/SoundEngineCore/PlaylistIdentityTransitionRender.h"
#include "../../../Source/SoundEngineCore/PlaylistCallbackAudit.h"
#include "../../../Source/SoundEngineCore/PlaylistTrackCapture.h"
#include "../../../Source/SoundEngineCore/PlaylistSnapshotPublisher.h"
#include "../../../Source/SoundEngineCore/PlaylistTrackSynchronizer.h"
#include "../../../Source/SoundEngineCore/PlaylistRecordCoverage.h"
#include <thread>
#include <atomic>

namespace
{
class SelectedClipGripTests final : public juce::UnitTest
{
public:
    SelectedClipGripTests() : juce::UnitTest("clip.selected.grips", "APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("A second tool activation exits editing without changing restore semantics");
        {
            EditorToolState state;
            for (auto tool : {EditorTool::Split, EditorTool::Eraser, EditorTool::Draw, EditorTool::Mute,
                              EditorTool::Stretch, EditorTool::Zoom, EditorTool::TimeScrub, EditorTool::MultiSelect})
            {
                state.toggleTool(tool);
                state.setActiveTool(tool);
                expect(state.getActiveTool() == tool);
                state.toggleTool(tool);
                expect(state.getActiveTool() == EditorTool::Select);
                expect(!static_cast<bool>(state.multipleSelectEnabled.getValue()));
            }
            state.setActiveTool(EditorTool::Split);
            state.recallPencilTool(true);
            expect(state.getActiveTool() == EditorTool::Eraser);
            state.recallPencilTool(true);
            expect(state.getActiveTool() == EditorTool::Split);
            state.setActiveTool(EditorTool::MultiSelect);
            state.recallPencilTool(false);
            expect(state.getActiveTool() == EditorTool::Split);
            state.recallPencilTool(false);
            expect(state.getActiveTool() == EditorTool::MultiSelect);
            DAW::Track track("deselect-automation", "Voice");
            DAW::ApexRadialSelection::toggleTarget(track, "track.pan");
            expect(DAW::ApexRadialSelection::visibleTarget(track) == "track.pan");
            DAW::ApexRadialSelection::toggleTarget(track, "track.pan");
            expect(DAW::ApexRadialSelection::visibleTarget(track).isEmpty());
            expect(track.getActiveAutomationParameterId() == "track.pan");
        }
        beginTest("Multiple Select publishes the whole group and keeps it when switching tools");
        {
            ArrangementViewCore editor;
            ArrangementClipModel a, b;
            a.id = juce::Uuid();
            b.id = juce::Uuid();
            a.length = b.length = 1.0;
            b.startTime = 2.0;
            editor.addOrUpdateEngineClipModel(a, "first");
            editor.addOrUpdateEngineClipModel(b, "second");
            std::vector<juce::String> reported;
            editor.onClipGroupSelected = [&](const auto& ids) { reported = ids; };
            editor.onEngineClipSelectionCleared = [&] { reported.clear(); };
            editor.getToolState().toggleMultipleSelect();
            expect(editor.getToolState().getActiveTool() == EditorTool::MultiSelect);
            editor.toggleTappedClip(a.id);
            editor.toggleTappedClip(b.id);
            expect(reported == std::vector<juce::String>({"second", "first"}));
            editor.getToolState().toggleMultipleSelect();
            expect(editor.getToolState().getActiveTool() == EditorTool::Select);
            expectEquals(editor.getSelection().getSelectionCount(), 2);
            editor.getToolState().toggleMultipleSelect();
            editor.toggleTappedClip(a.id);
            expect(reported == std::vector<juce::String>({"second"}));
            editor.toggleTappedClip(b.id);
            expect(reported.empty());
        }
        beginTest("Selected edge grips never capture fades or the central move grip");
        for (auto size : { juce::Point<int>{120, 90}, {320, 120}, {900, 180} })
        {
           #if JUCE_ANDROID || JUCE_IOS
            size.x = juce::jmax(128, size.x); // Account for the wider touch targets.
           #endif
            TimelineZoomController zoom;
            ArrangementClipModel model;
            model.id = juce::Uuid();
            model.length = 3.0;
            model.sourceEndSample = 132300;
            ClipRenderCore clip(model, zoom, {}, false);
            clip.setSize(size.x, size.y);
            clip.setSelected(true);
            int begins = 0, commits = 0;
            clip.onEditBegin = [&] { ++begins; };
            clip.onEditCommit = [&] { ++commits; };
            auto event = [&](juce::Point<int> at) {
                const auto now = juce::Time::getCurrentTime();
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                    at.toFloat(), juce::ModifierKeys::leftButtonModifier,
                    1, 0, 0, 0, 0, &clip, &clip, now, at.toFloat(), now, 1, false);
            };
            const auto layout = DAW::mobile::clipHeaderLayout(size.x, size.y,
               #if JUCE_ANDROID || JUCE_IOS
                true,
               #else
                false,
               #endif
                ArrangementClipLodPolicy::drawSecondaryDetails(size.x, size.y), true);
            const int header = layout.height;
            // Selecting a clip leaves fades locked until the user taps F.
            const auto fade = layout.button(3);
            const juce::Point<int> fadeCentre { fade.x + fade.width / 2, fade.y + fade.height / 2 };
            if (size.x == 320)
            {
                // No PCM in this fixture, so only the guides can change the
                // interior pixels at one quarter of each 96-pixel fade.
                const auto render = [&] { return clip.createComponentSnapshot(clip.getLocalBounds()); };
                const auto empty = render();
                auto faded = model;
                faded.fadeInLength = faded.fadeOutLength = float(96.0 / zoom.getPixelsPerSecond());
                faded.fadeInCurve = 1.f;
                faded.fadeOutCurve = 2.f;
                clip.updateClipData(faded);
                const auto guides = [&](bool visible)
                {
                    const auto image = render();
                    for (int x : {24, size.x - 25})
                    {
                        bool changed = false, brighter = false;
                        for (int y = header + 4; y < size.y - 4; ++y)
                        {
                            const auto a = empty.getPixelAt(x, y), b = image.getPixelAt(x, y);
                            changed |= a != b;
                            brighter |= b.getBrightness() > a.getBrightness() + .1f;
                        }
                        expect(visible ? brighter : !changed, "F controls both fade guides and their shading");
                    }
                };
                guides(false);
                for (bool visible : {true, false, true, false})
                {
                    clip.mouseDown(event(fadeCentre));
                    clip.mouseUp(event(fadeCentre));
                    guides(visible);
                }
                expectEquals(clip.getClip()->fadeInLength, faded.fadeInLength);
                expectEquals(clip.getClip()->fadeOutLength, faded.fadeOutLength);
                expectEquals(clip.getClip()->fadeInCurve, faded.fadeInCurve);
                expectEquals(clip.getClip()->fadeOutCurve, faded.fadeOutCurve);
                expectEquals(begins, 0);
                expectEquals(commits, 0);
                clip.updateClipData(model);
            }
            clip.mouseDown(event(fadeCentre));
            clip.mouseUp(event(fadeCentre));
            // Fade band and trim band meet exactly, with no overlapping pixels.
            for (bool left : {true, false})
            {
                const int x = left ? 5 : size.x - 6;
                clip.mouseDown(event({x, header + 10}));
                expect(clip.getActiveGroupEditKind() == (left ? ClipGroupEditCore::Kind::FadeIn : ClipGroupEditCore::Kind::FadeOut));
                clip.mouseUp(event({x, header + 10}));
                clip.mouseDown(event({x, header + 29}));
                expect(clip.getActiveGroupEditKind() == (left ? ClipGroupEditCore::Kind::TrimLeft : ClipGroupEditCore::Kind::TrimRight));
                clip.mouseUp(event({x, header + 29}));
            }
            expectEquals(begins, 4);
            expectEquals(commits, 4);
            clip.mouseDown(event({size.x / 2, header + 12}));
            expect(clip.getActiveGroupEditKind() == ClipGroupEditCore::Kind::FadeOut);
            clip.mouseUp(event({size.x / 2, header + 12}));
            clip.mouseDown(event({size.x / 2, header + 41}));
            expect(!clip.isEditGestureActive());
            clip.mouseUp(event({size.x / 2, header + 41}));
            expectEquals(begins, 5);
            expectEquals(commits, 5);
            expectWithinAbsoluteError(clip.getClip()->length, 3.0, 0.000001);
            expectWithinAbsoluteError(clip.getClip()->fadeInLength, 0.0f, 0.000001f);
            // Both trim marks are drawn and respond at the actual clip midpoint.
            const auto image=clip.createComponentSnapshot(clip.getLocalBounds());
            auto shifted=*clip.getClip();
            shifted.timePitch.pitchSemitones=12;
            shifted.timePitch.stretchRatio=1.25;
            clip.updateClipData(shifted);
            auto shiftedImage=clip.createComponentSnapshot(clip.getLocalBounds());
            bool cleanHeader=true;
            for (int y=1;y<header;++y)
                for (int x=1;x<size.x-1;++x)
                    cleanHeader &= image.getPixelAt(x,y)==shiftedImage.getPixelAt(x,y);
            expect(cleanHeader,"Pitch changes in properties leave the header free of badges");
            clip.updateClipData(model);
            for (bool left : {true,false}) {
                const int x=left ? 3 : size.x-4;
                const auto ink=image.getPixelAt(x,size.y/2);
                expect(ink.getRed()>ink.getBlue()+80 && ink.getGreen()>ink.getBlue()+60);
                clip.mouseDown(event({x,size.y/2}));
                expect(clip.getActiveGroupEditKind()==(left ? ClipGroupEditCore::Kind::TrimLeft : ClipGroupEditCore::Kind::TrimRight));
                clip.mouseUp(event({x,size.y/2}));
            }
            clip.mouseDown(event({size.x/2,header+5}));
            expect(!clip.isEditGestureActive(),"Move dots do not start a trim or fade");
            clip.mouseUp(event({size.x/2,header+5}));
            // Each endpoint remains editable after it crosses the clip midpoint.
            auto crossed = *clip.getClip();
            crossed.fadeInLength = float(size.x * 0.75 / zoom.getPixelsPerSecond());
            clip.updateClipData(crossed);
            const int inX = int(std::lround(crossed.fadeInLength * zoom.getPixelsPerSecond())) - 7;
            clip.mouseDown(event({inX, header + 10}));
            expect(clip.getActiveGroupEditKind() == ClipGroupEditCore::Kind::FadeIn);
            clip.mouseUp(event({inX, header + 10}));
            crossed.fadeInLength = 0.f;
            crossed.fadeOutLength = float(size.x * 0.75 / zoom.getPixelsPerSecond());
            clip.updateClipData(crossed);
            const int outX = size.x - int(std::lround(crossed.fadeOutLength * zoom.getPixelsPerSecond())) + 7;
            clip.mouseDown(event({outX, header + 10}));
            expect(clip.getActiveGroupEditKind() == ClipGroupEditCore::Kind::FadeOut);
            clip.mouseUp(event({outX, header + 10}));
            if (size.x == 320)
            {
                // A very steep midpoint must remain draggable underneath
                // the opposite length square when the two fades overlap.
                using Fade = DAW::SoundEngine::ApexClipGainFadeCore;
                const float steep = float(Fade::fromBend(Fade::maxBend));
                for (bool in : {true, false})
                {
                    crossed.fadeInLength = float((in ? 240.0 : 208.0) / zoom.getPixelsPerSecond());
                    crossed.fadeOutLength = float((in ? 208.0 : 240.0) / zoom.getPixelsPerSecond());
                    crossed.fadeInCurve = crossed.fadeOutCurve = steep;
                    clip.updateClipData(crossed);
                    const int x = in ? 120 : 200;
                    clip.mouseDown(event({x, header + 21}));
                    clip.mouseDrag(event({x, header + 45}));
                    clip.mouseUp(event({x, header + 45}));
                    const auto& edited = *clip.getClip();
                    expect((in ? edited.fadeInCurve : edited.fadeOutCurve) != steep);
                    expectEquals(in ? edited.fadeOutCurve : edited.fadeInCurve, steep);
                    expectEquals(edited.fadeInLength, crossed.fadeInLength);
                    expectEquals(edited.fadeOutLength, crossed.fadeOutLength);
                    clip.mouseDown(event({x, header + 6}));
                    expect(clip.getActiveGroupEditKind() == (in ? ClipGroupEditCore::Kind::FadeOut : ClipGroupEditCore::Kind::FadeIn));
                    clip.mouseUp(event({x, header + 6}));
                }
            }
        }
    }
};
static SelectedClipGripTests selectedClipGripTests;

class PlaylistRecordCoverageTests final : public juce::UnitTest
{
public:
    PlaylistRecordCoverageTests():juce::UnitTest("playlist.record.coverage.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using Coverage=DAW::SoundEngine::PlaylistRecordCoverage;
        beginTest("Every accepted segment and missing gap preserves hardware callback length");
        for(int total=1;total<=48;++total)
            for(int first=0;first<total;++first)
                for(int size=1;size<=total-first;++size)
                {
                    Coverage c;
                    c.begin(total);
                    auto claim=c.claim(first,size);
                    expect(claim.accepted);
                    expectEquals(claim.gap,first);
                    expectEquals(c.covered(),first+size);
                    expect(!c.claim(first,size).accepted);
                    expect(!c.claim(-1,1).accepted);
                    expect(!c.claim(total,1).accepted);
                    expect(!c.claim(c.covered(),0).accepted);
                    int offered=claim.gap+size;
                    if(c.remaining()>1)
                    {
                        const int offset=c.covered()+1;
                        const auto next=c.claim(offset,1);
                        expect(next.accepted);
                        expectEquals(next.gap,1);
                        offered+=next.gap+1;
                    }
                    offered+=c.finish();
                    expectEquals(offered,total);
                    expectEquals(c.remaining(),0);
                    expect(!c.claim(0,1).accepted);
                    expectEquals(c.finish(),0);
                }
        beginTest("Missing full callback, dry full callback and partial dry fallback");
        Coverage c;
        c.begin(512);
        expectEquals(c.finish(),512);
        c.begin(512);
        expect(c.claim(0,512).accepted);
        expect(!c.claim(0,512).accepted);
        expectEquals(c.finish(),0);
        c.begin(512);
        expect(c.claim(0,173).accepted);
        expect(!c.claim(0,512).accepted);
        expectEquals(c.finish(),339);
        c.begin(std::numeric_limits<int>::max());
        const auto last=c.claim(std::numeric_limits<int>::max()-1,1);
        expect(last.accepted);
        expectEquals(last.gap,std::numeric_limits<int>::max()-1);
        expectEquals(c.finish(),0);
        c.begin(-1);
        expect(!c.claim(0,1).accepted);
        expectEquals(c.finish(),0);
    }
};
static PlaylistRecordCoverageTests playlistRecordCoverageTests;

class PlaylistLoopSegmentPlanTests final : public juce::UnitTest
{
public:
    PlaylistLoopSegmentPlanTests():juce::UnitTest("playlist.loop.segment.plan.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using Plan=DAW::SoundEngine::PlaylistLoopSegmentPlan;
        using Status=Plan::Status;
        beginTest("Segment offsets, exclusive bounds, multiple wraps and budget preflight");
        for(int start=0;start<5;++start)
            for(int length=1;length<=8;++length)
                for(int position=0;position<=start+length*2;++position)
                    for(int count=1;count<=33;++count)
                    {
                        const int end=start+length;
                        int cursor=position;
                        bool wrap=cursor>=end;
                        if(wrap)cursor=start+(cursor-end)%length;
                        auto plan=Plan::make(position,count,true,start,end,count);
                        expect(plan.status()==Status::Ready);
                        Plan::Segment segment;
                        int offset=0,segments=0;
                        while(plan.next(segment))
                        {
                            ++segments;
                            expect(segment.count>0 && segment.count<=count-offset);
                            if(segment.count<=0 || segment.count>count-offset)break;
                            expect(segment.offset==offset);
                            expect(segment.position==cursor);
                            expect(segment.discontinuity==wrap);
                            expect(segment.position+segment.count<=end);
                            for(int i=0;i<segment.count;++i)
                            {
                                expect(segment.position+i==cursor);
                                ++cursor;
                                wrap=cursor==end;
                                if(wrap)cursor=start;
                            }
                            offset+=segment.count;
                        }
                        expectEquals(offset,count);
                        expectEquals(segments,plan.segmentCount());
                        expect(plan.nextPosition()==cursor);
                        if(segments>1)
                        {
                            auto rejected=Plan::make(position,count,true,start,end,segments-1);
                            expect(rejected.status()==Status::BudgetExceeded);
                            expect(!rejected.next(segment));
                        }
                    }
        beginTest("Invalid, overflow and maximal short-loop cases are constant-time preflight");
        const auto max=std::numeric_limits<int64_t>::max();
        expect(Plan::make(-1,1,false,0,0,1).status()==Status::Invalid);
        expect(Plan::make(0,0,false,0,0,1).status()==Status::Invalid);
        expect(Plan::make(0,1,true,5,5,1).status()==Status::Invalid);
        expect(Plan::make(0,1,true,-1,5,1).status()==Status::Invalid);
        expect(Plan::make(max,1,false,0,0,1).status()==Status::Invalid);
        auto edge=Plan::make(max-1,2,true,max-2,max,2);
        expect(edge.status()==Status::Ready);
        expect(edge.nextPosition()==max-1);
        auto straight=Plan::make(max-1,1,false,0,0,1);
        expect(straight.status()==Status::Ready);
        expect(straight.nextPosition()==max);
        Plan::Segment segment;
        expect(straight.next(segment));
        expect(segment.position==max-1 && segment.offset==0 && segment.count==1 && !segment.discontinuity);
        expect(!straight.next(segment));
        auto huge=Plan::make(0,std::numeric_limits<int>::max(),true,0,1,64);
        expect(huge.status()==Status::BudgetExceeded);
        expectEquals(huge.segmentCount(),std::numeric_limits<int>::max());
        expect(!huge.next(segment));
    }
};
static PlaylistLoopSegmentPlanTests playlistLoopSegmentPlanTests;

class PlaylistSnapshotPublicationTests final : public juce::UnitTest
{
public:
    PlaylistSnapshotPublicationTests():juce::UnitTest("playlist.snapshot.publication.v1","APEX.Arrangement"){}
    void runTest() override
    {
        struct Snapshot
        {
            uint32_t generation=0;
            std::array<uint32_t,64> words{};
            explicit Snapshot(uint32_t g):generation(g){words.fill(g);}
        };
        using Exchange=DAW::SoundEngine::PlaylistSnapshotExchange<Snapshot>;
        beginTest("Pinned generations survive publication and bounded saturation");
        Exchange exchange;
        expect(!exchange.tryAcquire());
        auto publish=[&](uint32_t g)
        {
            std::unique_ptr<const Snapshot> next=std::make_unique<Snapshot>(g);
            return exchange.tryPublish(next);
        };
        expect(publish(1));auto first=exchange.tryAcquire();
        expect(publish(2));auto second=exchange.tryAcquire();
        expect(publish(3));auto third=exchange.tryAcquire();
        expect(first && second && third);
        std::unique_ptr<const Snapshot> pending=std::make_unique<Snapshot>(4);
        expect(!exchange.tryPublish(pending));expect(pending!=nullptr);
        if(first)expectEquals(first->generation,uint32_t(1));
        if(second)expectEquals(second->generation,uint32_t(2));
        if(third)expectEquals(third->generation,uint32_t(3));
        first.reset();
        expect(exchange.tryPublish(pending));expect(pending==nullptr);
        auto fourth=exchange.tryAcquire();
        if(fourth)expectEquals(fourth->generation,uint32_t(4));else expect(false);
        second.reset();third.reset();fourth.reset();
        beginTest("One block keeps a single generation even if a new publication arrives mid-block");
        DAW::SoundEngine::PlaylistBlockSnapshotReader<Snapshot> reader;
        auto* block=reader.beginBlock(exchange);
        expect(block!=nullptr);
        if(block)expectEquals(block->generation,uint32_t(4));
        expect(publish(5));
        expect(reader.current()==block);
        if(block)expectEquals(block->generation,uint32_t(4));
        block=reader.beginBlock(exchange);
        if(block)expectEquals(block->generation,uint32_t(5));else expect(false);
        Exchange other;
        expect(reader.beginBlock(other)==nullptr); // no old project audio
        reader.reset();
        beginTest("Parallel readers see immutable coherent generations under publication");
        std::atomic<bool> stop{false};
        std::atomic<uint32_t> errors{0},reads{0},ready{0};
        std::array<std::thread,4> workers;
        for(auto& worker:workers)worker=std::thread([&]
        {
            DAW::SoundEngine::PlaylistBlockSnapshotReader<Snapshot> blockReader;
            uint32_t previous=0;
            // Wait for each worker to complete a real initial read before
            // starting the writer; avoid a scheduler-dependent zero-read test.
            while(!blockReader.beginBlock(exchange))std::this_thread::yield();
            ++reads;++ready;
            while(!stop.load())
            {
                const auto* retained=blockReader.beginBlock(exchange);
                if(!retained){++errors;continue;}
                const auto generation=retained->generation;
                if(generation<previous)++errors;
                previous=generation;
                for(auto word:retained->words)if(word!=generation)++errors;
                ++reads;
            }
        });
        while(ready.load()!=workers.size())std::this_thread::yield();
        for(uint32_t g=6;g<20006;++g)publish(g);
        stop.store(true);
        for(auto& worker:workers)worker.join();
        expectEquals(errors.load(),uint32_t(0));
        expect(reads.load()>0);
    }
};
static PlaylistSnapshotPublicationTests playlistSnapshotPublicationTests;

class PlaylistIdentityRenderSnapshotTests final : public juce::UnitTest
{
public:
    PlaylistIdentityRenderSnapshotTests():juce::UnitTest("playlist.snapshot.identity.render.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using namespace DAW::SoundEngine;
        using Descriptor=PlaylistIdentityRenderDescriptor;
        using Snapshot=PlaylistIdentityRenderSnapshot;
        for(bool reverse:{false,true}) for(int channels:{1,2})
            for(int rate:{44100,48000,96000}) for(int blockSize:{31,128})
        {
            beginTest("Detached identity PCM, source lifetime and block boundaries");
            DAW::AudioFileManager files;
            auto clip=std::make_unique<DAW::AudioClip>("identity","Identity");
            clip->setTrackID("track");clip->setPlaylistId("take");
            constexpr int length=480,start=17;
            const int sourceLength=length*rate/48000;
            clip->setStartPosition(start);clip->setLength(length);
            clip->setSourceOffset(8);clip->setSourceStartSample(8);
            clip->setSourceEndSample(8+sourceLength);
            clip->setReversed(reverse);clip->setFadeInLength(40);clip->setFadeOutLength(50);
            clip->setFadeInCurve(2);clip->setFadeOutCurve(3);
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=rate;pcm->buffer.setSize(channels,sourceLength+16);
            for(int ch=0;ch<channels;++ch)for(int i=0;i<sourceLength+16;++i)
                pcm->buffer.setSample(ch,i,float((i+ch*7)%71-35)/100.f);
            files.shareSnapshotForClip(pcm,clip->getID());
            auto cache=files.getCachedAudioSnapshot(clip->getID());
            expect(!Descriptor::capture(*clip,cache,48000,{}));
            expect(!Descriptor::capture(*clip,cache,48000,{true,false}));
            ArrangementEditor::GlueRender::StaticClipDsp oracle;
            expect(oracle.prepare(*clip,cache,48000,clip->getGain()));
            juce::AudioBuffer<float> expected(2,length);
            expect(oracle.renderNext(expected,length));
            auto descriptor=Descriptor::capture(*clip,cache,48000,{true,true});
            expect(descriptor!=nullptr);if(!descriptor)continue;
            auto next=std::make_unique<Snapshot>();next->generation=1;
            next->clips.push_back(std::move(descriptor));
            PlaylistSnapshotExchange<Snapshot> exchange;
            std::unique_ptr<const Snapshot> immutable=std::move(next);
            expect(exchange.tryPublish(immutable));
            PlaylistBlockSnapshotReader<Snapshot> reader;
            auto* published=reader.beginBlock(exchange);
            expect(published!=nullptr);if(!published)continue;
            files.unloadClip(clip->getID());clip.reset();cache.reset();pcm.reset();
            juce::AudioBuffer<float> actual(2,blockSize);
            for(int pos=0;pos<start+length+blockSize;pos+=blockSize)
            {
                actual.clear();
                expect(published->addTrackBlock("track",pos,blockSize,actual));
                for(int ch=0;ch<2;++ch)for(int i=0;i<blockSize;++i)
                {
                    const int relative=pos+i-start;
                    expectEquals(actual.getSample(ch,i),
                        relative>=0 && relative<length?expected.getSample(ch,relative):0.f);
                }
            }
            reader.reset();
        }
    }
};
static PlaylistIdentityRenderSnapshotTests playlistIdentityRenderSnapshotTests;

class PlaylistTransitionTests final : public juce::UnitTest
{
public:
    PlaylistTransitionTests():juce::UnitTest("playlist.snapshot.transition.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using namespace DAW::SoundEngine;
        using Snapshot=PlaylistIdentityRenderSnapshot;
        using Descriptor=PlaylistIdentityRenderDescriptor;
        using Exchange=PlaylistSnapshotExchange<Snapshot>;
        auto publish=[](Exchange& exchange,uint64_t generation,float value)
        {
            DAW::AudioClip clip("transition","Transition");
            clip.setTrackID("track");clip.setPlaylistId("take");
            clip.setLength(2048);clip.setSourceStartSample(0);clip.setSourceEndSample(2048);
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=48000;pcm->buffer.setSize(1,2048);
            for(int i=0;i<2048;++i)pcm->buffer.setSample(0,i,value);
            auto descriptor=Descriptor::capture(clip,pcm,48000,{true,true});
            if(!descriptor)return false;
            auto snapshot=std::make_unique<Snapshot>();snapshot->generation=generation;
            snapshot->clips.push_back(std::move(descriptor));
            std::unique_ptr<const Snapshot> next=std::move(snapshot);
            return exchange.tryPublish(next);
        };
        beginTest("Five millisecond duration and exact constant-sum endpoints");
        expectEquals(PlaylistTransitionCurve::framesForRate(44100),221);
        expectEquals(PlaylistTransitionCurve::framesForRate(48000),240);
        expectEquals(PlaylistTransitionCurve::framesForRate(96000),480);
        expectEquals(PlaylistTransitionCurve::framesForRate(0),0);
        for(int n:{2,17,221,240,480})
        {
            float previous=-1.f;
            for(int i=0;i<n;++i)
            {
                const float w=PlaylistTransitionCurve::weight(i,n);
                expect(w>=previous && w>=0.f && w<=1.f);
                expectEquals(PlaylistTransitionCurve::mix(0.7f,0.7f,w),0.7f);
                previous=w;
            }
            expectEquals(PlaylistTransitionCurve::weight(0,n),0.f);
            expectEquals(PlaylistTransitionCurve::weight(n-1,n),1.f);
        }
        beginTest("Actual detached PCM transition is independent of callback block partition");
        std::vector<float> reference;
        for(int size:{1,17,31,64,128,256,512})
        {
            Exchange exchange;
            PlaylistIdentityTransitionRender::Reader reader;
            constexpr int frames=240,extent=512;
            expect(publish(exchange,1,0.4f));
            auto initial=reader.beginBlock(exchange,1,frames);
            expect(initial.to && !initial.transitioning());
            juce::AudioBuffer<float> out(2,size),old(2,size),next(2,size);
            out.clear();
            expect(PlaylistIdentityTransitionRender::addTrackBlock(initial,"track",0,out,old,next));
            const float before=out.getSample(0,0);
            expect(publish(exchange,2,-0.4f));
            std::vector<float> actual;actual.reserve(extent);
            for(int pos=0;pos<extent;)
            {
                const int count=std::min(size,extent-pos);
                auto block=reader.beginBlock(exchange,count,frames);
                out.clear();
                expect(PlaylistIdentityTransitionRender::addTrackBlock(block,"track",pos+1,out,old,next));
                for(int i=0;i<count;++i)
                {
                    const float sample=out.getSample(0,i);
                    const float target=PlaylistTransitionCurve::mix(before,-before,
                        PlaylistTransitionCurve::weight(pos+i,frames));
                    expectEquals(sample,target);
                    actual.push_back(sample);
                }
                pos+=count;
            }
            if(reference.empty())reference=actual;else expect(actual==reference);
            reader.reset();
        }
        beginTest("Rapid publication defers handover until outgoing generation finishes");
        Exchange exchange;
        PlaylistIdentityTransitionRender::Reader reader;
        expect(publish(exchange,1,0.4f));
        expect(reader.beginBlock(exchange,64,240).to!=nullptr);
        expect(publish(exchange,2,-0.4f));
        auto block=reader.beginBlock(exchange,64,240);
        expect(block.from && block.to && block.from->generation==1 && block.to->generation==2);
        expect(publish(exchange,3,0.1f));
        expect(!publish(exchange,4,0.2f)); // two leases plus published slot
        for(int i=0;i<3;++i)
        {
            block=reader.beginBlock(exchange,64,240);
            expect(block.from && block.to && block.from->generation==1 && block.to->generation==2);
        }
        block=reader.beginBlock(exchange,64,240);
        expect(block.from && block.to && block.from->generation==2 && block.to->generation==3);
        expect(publish(exchange,4,0.2f));
        Exchange empty;
        expect(reader.beginBlock(empty,64,240).to==nullptr);
        reader.reset();
    }
};
static PlaylistTransitionTests playlistTransitionTests;

class PlaylistTransportTransitionTests final : public juce::UnitTest
{
public:
    PlaylistTransportTransitionTests():juce::UnitTest("playlist.snapshot.transport.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using namespace DAW::SoundEngine;
        struct Snapshot { int generation=0; };
        using Coordinator=PlaylistTransportTransitionReader<Snapshot>;
        using Exchange=Coordinator::Exchange;
        auto publish=[](Exchange& exchange,int generation)
        {
            std::unique_ptr<const Snapshot> next=std::make_unique<Snapshot>(Snapshot{generation});
            return exchange.tryPublish(next);
        };
        for(int reason=0;reason<6;++reason)
        {
            beginTest("Transport discontinuity discards outgoing generation and starts from latest");
            Exchange exchange,other;
            Coordinator coordinator;
            expect(publish(exchange,1));
            auto block=coordinator.beginSegment(exchange,1000,64,48000,1);
            expect(block.to && block.to->generation==1 && !block.transitioning());
            expect(publish(exchange,2));
            block=coordinator.beginSegment(exchange,1064,64,48000,1);
            expect(block.from && block.to && block.from->generation==1 &&
                block.to->generation==2 && block.transitioning());
            block=coordinator.beginSegment(exchange,1128,32,48000,1);
            expect(block.transitioning());expectEquals(block.offset,64);
            expect(publish(exchange,3));
            int64_t pos=1160;double rate=48000;uint64_t epoch=1;
            Exchange* target=&exchange;
            switch(reason)
            {
                case 0:pos=6000;break; // forward seek
                case 1:pos=1000;break; // loop wrap / backward seek
                case 2:epoch=2;break;  // explicit same-position restart
                case 3:rate=96000;break;
                case 4:target=&other;expect(publish(other,3));break;
                case 5:coordinator.reset();break;
            }
            block=coordinator.beginSegment(*target,pos,32,rate,epoch);
            expect(block.to && block.to->generation==3 && !block.from && !block.transitioning());
            expectEquals(block.weightAt(0),1.f);
            expect(publish(*target,4));
            block=coordinator.beginSegment(*target,pos+32,32,rate,epoch);
            expect(block.from && block.to && block.from->generation==3 &&
                block.to->generation==4 && block.transitioning());
            expectEquals(block.offset,0);
        }
        beginTest("Invalid segment clears previous transport state; empty project does not leak audio");
        Exchange exchange,empty;
        Coordinator coordinator;
        expect(publish(exchange,1));
        expect(coordinator.beginSegment(exchange,0,32,48000,1).to!=nullptr);
        expect(!coordinator.beginSegment(exchange,-1,32,48000,1).to);
        expect(!coordinator.beginSegment(exchange,0,0,48000,1).to);
        expect(!coordinator.beginSegment(exchange,0,32,0,1).to);
        expect(!coordinator.beginSegment(exchange,std::numeric_limits<int64_t>::max()-10,32,48000,1).to);
        expect(!coordinator.beginSegment(empty,0,32,48000,1).to);
        const auto fresh=coordinator.beginSegment(exchange,0,32,48000,1);
        expect(fresh.to && !fresh.from);
    }
};
static PlaylistTransportTransitionTests playlistTransportTransitionTests;

class PlaylistCallbackAuditTests final : public juce::UnitTest
{
public:
    PlaylistCallbackAuditTests():juce::UnitTest("playlist.callback.audit.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using namespace DAW::SoundEngine;
        using Audit=PlaylistCallbackAudit;
        auto makeSnapshot=[](int generation,const DAW::TrackID& track)
        {
            auto snapshot=std::make_unique<Audit::Snapshot>();
            snapshot->generation=static_cast<uint64_t>(generation);
            DAW::AudioClip clip("audit","Audit");
            clip.setTrackID(track);clip.setLength(2048);
            clip.setSourceStartSample(0);clip.setSourceEndSample(2048);
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=48000;pcm->buffer.setSize(1,2048);
            for(int i=0;i<2048;++i)pcm->buffer.setSample(0,i,0.4f);
            auto descriptor=PlaylistIdentityRenderDescriptor::capture(clip,pcm,48000,{true,true});
            if(!descriptor)return std::unique_ptr<const Audit::Snapshot>{};
            snapshot->clips.push_back(std::move(descriptor));
            return std::unique_ptr<const Audit::Snapshot>(std::move(snapshot));
        };
        beginTest("Shadow audit does not modify audible PCM, rejects incomplete legacy blocks");
        Audit audit("track",64);
        auto invalid=makeSnapshot(1,"other");
        expect(invalid!=nullptr);expect(!audit.publish(invalid));expect(invalid!=nullptr);
        auto first=makeSnapshot(1,"track");
        expect(first!=nullptr);if(!first)return;
        juce::AudioBuffer<float> legacy(2,64);
        legacy.clear();
        expect(first->addTrackBlock("track",0,64,legacy));
        expect(audit.publish(first));
        audit.begin(0,64,48000,true,false);
        audit.compare("other",0,64,legacy,true);
        audit.compare("track",0,64,legacy,false);
        audit.compare("track",0,64,legacy,true);
        expectEquals(audit.counts().compared,uint32_t(1));
        expectEquals(audit.counts().rejected,uint32_t(1));
        expectEquals(audit.counts().mismatched,uint32_t(0));
        legacy.setSample(0,17,0.987f);
        audit.compare("track",0,64,legacy,true);
        expectEquals(audit.counts().mismatched,uint32_t(1));
        expectEquals(legacy.getSample(0,17),0.987f);
        audit.end();
        audit.compare("track",0,64,legacy,true);
        expectEquals(audit.counts().compared,uint32_t(2));
        beginTest("Generation changes are tracked separately from steady-state parity");
        auto second=makeSnapshot(2,"track");
        expect(audit.publish(second));
        audit.begin(64,64,48000,true,false);
        audit.compare("track",64,64,legacy,true);
        expectEquals(audit.counts().transitions,uint32_t(1));
        expectEquals(audit.counts().mismatched,uint32_t(1));
        audit.end();
        audit.begin(128,65,48000,true,false);
        expectEquals(audit.counts().rejected,uint32_t(2));
        audit.end();
        audit.begin(0,64,48000,false,true);
        audit.compare("track",0,64,legacy,true);
        expectEquals(audit.counts().compared,uint32_t(2));
        beginTest("Suspension discards stale block permission and requires fresh publication");
        audit.suspend();
        expect(!audit.resume());
        audit.begin(0,64,48000,true,false);
        audit.compare("track",0,64,legacy,true);
        expectEquals(audit.counts().compared,uint32_t(2));
        audit.end();
        auto third=makeSnapshot(3,"track");
        expect(audit.publish(third));
        expect(audit.resume());
        legacy.clear();
        auto reference=makeSnapshot(3,"track");
        expect(reference!=nullptr);if(!reference)return;
        expect(reference->addTrackBlock("track",0,64,legacy));
        audit.begin(0,64,48000,true,false);
        audit.compare("track",0,64,legacy,true);
        expectEquals(audit.counts().compared,uint32_t(3));
        expectEquals(audit.counts().transitions,uint32_t(1));
        // A complete suspend/publish/resume sequence between begin and
        // compare must not reuse the old callback's permission.
        audit.suspend();
        auto fourth=makeSnapshot(4,"track");
        expect(audit.publish(fourth));
        expect(audit.resume());
        audit.compare("track",0,64,legacy,true);
        expectEquals(audit.counts().compared,uint32_t(3));
        audit.end();
        audit.begin(64,64,48000,true,false);
        audit.compare("track",64,64,legacy,true);
        expectEquals(audit.counts().compared,uint32_t(4));
        expectEquals(audit.counts().transitions,uint32_t(1));
        audit.end();
    }
};
static PlaylistCallbackAuditTests playlistCallbackAuditTests;

class PlaylistTrackCaptureTests final : public juce::UnitTest
{
public:
    PlaylistTrackCaptureTests():juce::UnitTest("playlist.track.capture.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using namespace DAW::SoundEngine;
        using Capture=PlaylistTrackCapture;
        using Failure=Capture::Failure;
        DAW::AudioFileManager files;
        DAW::AudioClip first("first","First"),second("second","Second"),hidden("hidden","Hidden");
        auto configure=[](DAW::AudioClip& clip)
        {
            clip.setTrackID("track");clip.setLength(128);
            clip.setSourceStartSample(0);clip.setSourceEndSample(128);
        };
        configure(first);configure(second);configure(hidden);
        hidden.setPlaylistAudible(false);
        auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
        pcm->sampleRate=48000;pcm->buffer.setSize(2,128);pcm->buffer.clear();
        files.shareSnapshotForClip(pcm,first.getID());
        files.shareSnapshotForClip(pcm,second.getID());
        int proofs=0;
        auto proof=[&](const DAW::AudioClip&)
        {
            ++proofs;
            return PlaylistIdentityRenderDescriptor::Eligibility{true,true};
        };
        juce::Array<DAW::Clip*> track;
        track.add(&second);track.add(&hidden);track.add(&first);
        auto capture=[&]{return Capture::capture("track",track,files,48000,1,proof);};
        beginTest("Whole track capture preserves legacy render order and excludes hidden takes");
        auto result=capture();
        expect(result.snapshot!=nullptr);
        if(result)
        {
            expectEquals(int(result.snapshot->clips.size()),2);
            if(result.snapshot->clips.size()==2)
            {
                expect(result.snapshot->clips[0]->id()==second.getID());
                expect(result.snapshot->clips[1]->id()==first.getID());
            }
        }
        expectEquals(proofs,2);
        beginTest("Duplicate, invalid track and missing PCM fail without partial publication");
        track.add(&first);
        result=capture();expect(!result && result.failure==Failure::DuplicateClip);
        track.removeLast();
        first.setTrackID("other");
        result=capture();expect(!result && result.failure==Failure::InvalidClip);
        first.setTrackID("track");
        files.unloadClip(first.getID());
        result=capture();expect(!result && result.failure==Failure::MissingPCM);
        files.shareSnapshotForClip(pcm,first.getID());
        beginTest("Unproven attachments and unsupported processed clip reject entire generation");
        result=Capture::capture("track",track,files,48000,2,
            [](const DAW::AudioClip&){return PlaylistIdentityRenderDescriptor::Eligibility{};});
        expect(!result && result.failure==Failure::UnprovenEligibility);
        first.setTimeStretch(1.5f);
        result=capture();expect(!result && result.failure==Failure::UnsupportedClip);
        first.setTimeStretch(1.0f);
        beginTest("Empty audible track is a legitimate silent generation");
        first.setPlaylistAudible(false);second.setPlaylistAudible(false);
        proofs=0;
        result=capture();
        expect(result && result.snapshot->clips.empty());expectEquals(proofs,0);
        result=Capture::capture("track",track,files,0,1,proof);
        expect(!result && result.failure==Failure::InvalidContext);
    }
};
static PlaylistTrackCaptureTests playlistTrackCaptureTests;

class PlaylistSnapshotPublisherTests final : public juce::UnitTest
{
public:
    PlaylistSnapshotPublisherTests():juce::UnitTest("playlist.snapshot.publisher.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using namespace DAW::SoundEngine;
        using Publisher=PlaylistSnapshotPublisher;
        using Snapshot=Publisher::Snapshot;
        using Capture=Publisher::Capture;
        struct Sink
        {
            PlaylistSnapshotExchange<Snapshot> exchange;
            bool publish(std::unique_ptr<const Snapshot>& next) noexcept
            {return exchange.tryPublish(next);}
        } sink;
        Publisher publisher;
        auto capture=[](uint64_t revision)
        {
            auto next=std::make_unique<Snapshot>();
            next->generation=revision;
            return Capture::Result{std::move(next),Capture::Failure::None};
        };
        auto publish=[&](uint64_t revision)
        {
            expect(publisher.stage(revision,capture(revision))==Publisher::Stage::Ready);
            expect(publisher.flush(revision,sink)==Publisher::Flush::Published);
        };
        beginTest("Retained generations saturate exchange without losing pending ownership");
        publish(1);auto first=sink.exchange.tryAcquire();
        publish(2);auto second=sink.exchange.tryAcquire();
        publish(3);auto third=sink.exchange.tryAcquire();
        expect(first && second && third);
        expect(publisher.stage(4,capture(4))==Publisher::Stage::Ready);
        expect(publisher.flush(4,sink)==Publisher::Flush::Deferred);
        expect(publisher.hasPending());
        expect(publisher.publishedRevision()==3);
        beginTest("Newer edit coalesces pending generation; stale edit cannot overwrite it");
        expect(publisher.stage(5,capture(5))==Publisher::Stage::Ready);
        expect(publisher.stage(4,capture(4))==Publisher::Stage::StaleRevision);
        expect(publisher.flush(4,sink)==Publisher::Flush::StaleRevision);
        expect(publisher.hasPending());
        first.reset();
        expect(publisher.flush(5,sink)==Publisher::Flush::Published);
        auto fifth=sink.exchange.tryAcquire();
        expect(fifth && fifth->generation==5);
        expect(second && second->generation==2);
        expect(third && third->generation==3);
        expect(!publisher.hasPending());
        expect(publisher.publishedRevision()==5);
        second.reset();third.reset();fifth.reset();
        beginTest("Failed newer capture discards obsolete pending edit");
        expect(publisher.stage(6,capture(6))==Publisher::Stage::Ready);
        expect(publisher.stage(7,{nullptr,Capture::Failure::MissingPCM})==
               Publisher::Stage::InvalidCapture);
        expect(!publisher.hasPending());
        expect(publisher.flush(7,sink)==Publisher::Flush::Idle);
        expect(publisher.publishedRevision()==5);
        beginTest("A newer observed project revision invalidates queued work");
        expect(publisher.stage(8,capture(8))==Publisher::Stage::Ready);
        expect(publisher.flush(9,sink)==Publisher::Flush::StaleRevision);
        expect(!publisher.hasPending());
        expect(publisher.stage(9,capture(9))==Publisher::Stage::Ready);
        expect(publisher.flush(9,sink)==Publisher::Flush::Published);
        expect(publisher.flush(9,sink)==Publisher::Flush::Idle);
        expect(publisher.stage(10,capture(11))==Publisher::Stage::InvalidCapture);
        expect(!publisher.hasPending());
        expect(publisher.publishedRevision()==9);
    }
};
static PlaylistSnapshotPublisherTests playlistSnapshotPublisherTests;

class PlaylistVisibilityRevisionTests final : public juce::UnitTest
{
public:
    PlaylistVisibilityRevisionTests():juce::UnitTest("playlist.visibility.revision.v1","APEX.Arrangement"){}
    void runTest() override
    {
        DAW::TrackManager tracks;
        DAW::ClipManager clips;
        auto* track=tracks.createTrack("Vocal");
        auto* other=tracks.createTrack("Other");
        expect(track && other);if(!track || !other)return;
        const auto alternate=track->createPlaylist();
        const auto before=track->getPlaylistState();
        const auto initial=track->playlistVisibilityRevision();
        const auto otherInitial=other->playlistVisibilityRevision();
        auto publish=[&]{DAW::TrackPlaylistCompCore::publishPlaybackVisibility(tracks,clips);};
        beginTest("Navigation invalidates only on completed visibility publication");
        expect(track->showPlaylistAsMain("main"));
        expect(track->setTargetPlaylist(alternate));
        expect(track->playlistVisibilityRevision()==initial);
        publish();
        expect(track->playlistVisibilityRevision()==initial+1);
        expect(other->playlistVisibilityRevision()==otherInitial+1);
        expect(track->soloPlaylistLane(alternate));publish();
        expect(track->playlistVisibilityRevision()==initial+2);
        expect(track->soloPlaylistLane({}));publish();
        expect(track->playlistVisibilityRevision()==initial+3);
        beginTest("Restore and recording-style republication cannot roll back revision");
        track->restorePlaylistState(before);
        expect(track->playlistVisibilityRevision()==initial+3);
        publish();publish();
        expect(track->playlistVisibilityRevision()==initial+5);
        expect(other->playlistVisibilityRevision()==otherInitial+5);
        expect(track->getPlaylistState().isEquivalentTo(before));
    }
};
static PlaylistVisibilityRevisionTests playlistVisibilityRevisionTests;

class PlaylistTrackSynchronizerTests final : public juce::UnitTest
{
public:
    PlaylistTrackSynchronizerTests():juce::UnitTest("playlist.track.sync.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using namespace DAW::SoundEngine;
        using Sync=PlaylistTrackSynchronizer;
        using Snapshot=PlaylistIdentityRenderSnapshot;
        DAW::TrackManager tracks;
        DAW::ClipManager clips;
        DAW::AudioFileManager files;
        auto* track=tracks.createTrack("Sync");
        expect(track!=nullptr);if(!track)return;
        Sync sync(*track,clips,files);
        struct Sink
        {
            bool accept=true;
            int attempts=0;
            std::unique_ptr<const Snapshot> active;
            std::function<void()> afterPublish;
            bool publish(std::unique_ptr<const Snapshot>& next) noexcept
            {
                ++attempts;
                if(!accept)return false;
                active=std::move(next);
                if(afterPublish)afterPublish();
                return true;
            }
        } sink;
        auto proof=[](const DAW::AudioClip&)
        {return PlaylistIdentityRenderDescriptor::Eligibility{true,true};};
        auto tick=[&](uint64_t edit,double rate=48000,bool stable=true)
        {return sync.tick(edit,rate,stable,proof,sink);};
        auto visibility=[&]{DAW::TrackPlaylistCompCore::publishPlaybackVisibility(tracks,clips);};
        beginTest("Initial capture, unchanged ticks, edit and visibility coalescing");
        expect(tick(0)==Sync::Status::Published);
        expect(sync.current());expectEquals(sink.attempts,1);
        const auto initial=sync.publishedGeneration();
        expect(tick(0)==Sync::Status::Idle);
        expectEquals(sink.attempts,1);
        visibility();visibility();
        expect(tick(1)==Sync::Status::Published);
        expect(sync.publishedGeneration()==initial+1);
        expectEquals(sink.attempts,2);
        beginTest("Pending publication retries once per stable tick");
        sink.accept=false;
        expect(tick(2)==Sync::Status::Deferred);
        expect(!sync.current());
        expect(tick(2)==Sync::Status::Deferred);
        expectEquals(sink.attempts,4);
        sink.accept=true;
        expect(tick(2)==Sync::Status::Published);
        expect(sync.current());
        beginTest("Unstable capture drops pending work and resumes with a fresh generation");
        sink.accept=false;
        expect(tick(3)==Sync::Status::Deferred);
        const auto before=sync.publishedGeneration();
        const int attempts=sink.attempts;
        expect(tick(3,48000,false)==Sync::Status::Suspended);
        expect(!sync.current());
        expect(tick(3,48000,false)==Sync::Status::Suspended);
        expectEquals(sink.attempts,attempts);
        sink.accept=true;
        expect(tick(3)==Sync::Status::Published);
        expect(sync.publishedGeneration()>before+1);
        expect(tick(3,44100)==Sync::Status::Published);
        expect(tick(3,0)==Sync::Status::Suspended);
        expect(!sync.current());
        expect(tick(3,44100)==Sync::Status::Published);
        sync.invalidate();
        expect(!sync.current());
        expect(tick(3,44100)==Sync::Status::Published);
        beginTest("Delayed revisions cannot re-stage obsolete capture or flush pending work");
        sink.accept=false;
        expect(tick(5)==Sync::Status::Deferred);
        const auto last=sync.publishedGeneration();
        const int attempted=sink.attempts;
        sink.accept=true;
        expect(tick(4)==Sync::Status::Suspended);
        expect(!sync.current());
        expectEquals(sink.attempts,attempted);
        expect(sync.publishedGeneration()==last);
        expect(tick(4)==Sync::Status::Suspended);
        expect(tick(5)==Sync::Status::Published);
        expect(tick(5)==Sync::Status::Idle);
        expect(tick(7,48000,false)==Sync::Status::Suspended);
        expect(tick(6)==Sync::Status::Suspended);
        expect(tick(7)==Sync::Status::Published);
        beginTest("Publication cannot certify a candidate if its source stamp changed");
        sink.afterPublish=visibility;
        expect(tick(8)==Sync::Status::Suspended);
        expect(!sync.current());
        sink.afterPublish={};
        expect(tick(8)==Sync::Status::Published);
        expect(sync.current());
        expect(tick(8)==Sync::Status::Idle);
    }
};
static PlaylistTrackSynchronizerTests playlistTrackSynchronizerTests;









class PlaylistWorkflowTests final : public juce::UnitTest
{
public:
    PlaylistWorkflowTests():juce::UnitTest("playlist.workflow.interaction.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        DAW::TrackManager tracks;
        DAW::ClipManager clips;
        DAW::AudioFileManager files;
        auto* track=tracks.createTrack("Vocal");
        if (!track) { expect(false); return; }
        juce::StringArray lanes;
        for (int i=0;i<260;++i) lanes.add(track->createPlaylist());
        track->showPlaylistAsMain("main");
        track->setTargetPlaylist("main");
        DAW::TrackPlaylistPanel panel(tracks,clips,files);
        panel.setInlineMode(true);
        panel.setSize(1000,260*66);
        panel.setVisible(true);
        panel.showForTrack(track->getID(),48000);
        panel.followArrangementTimeline(0,48000); // One project sample per pixel.
        bool structural=true;
        panel.canModify=[] {return true;};
        panel.canEditStructure=[&] {return structural;};
        int errors=0,promotions=0,revealed=-1;
        panel.onError=[&](const juce::String& text) {expect(text.isNotEmpty());++errors;};
        panel.onRevealTake=[&](int y,int h) {expectEquals(h,66);revealed=y;};
        const auto source=juce::Desktop::getInstance().getMainMouseSource();
        auto event=[&](int x,int y,juce::Point<float> down)
        {
            return juce::MouseEvent(source,{float(x),float(y)},juce::ModifierKeys::leftButtonModifier,
                1,0,0,0,0,&panel,&panel,juce::Time::getCurrentTime(),down,
                juce::Time::getCurrentTime(),1,true);
        };
        auto phrase=[&]
        {
            panel.mouseDown(event(200,20,{200,20}));
            panel.mouseDrag(event(300,20,{200,20}));
            panel.mouseUp(event(300,20,{200,20}));
        };
        panel.onPromoteChecked=[&](const DAW::TrackID& id,const juce::String& from,
            const juce::String& target,int64_t begin,int64_t end)
        {
            expectEquals(id,track->getID());
            expectEquals(from,lanes[1]);
            expectEquals(target,juce::String("main"));
            expectEquals(begin,int64_t(39));
            expectEquals(end,int64_t(139));
            ++promotions;
            return true;
        };
        beginTest("Keyboard navigation retains the same project-time phrase and reveals the selected inline take");
        phrase();
        for (int cycle=0;cycle<32;++cycle)
        {
            expect(panel.canPromoteForLane(track->getID(),lanes[0]));
            expect(panel.keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
            expectEquals(revealed,66);
            expect(panel.canPromoteForLane(track->getID(),lanes[1]));
            panel.promoteFromTrackHeader(track->getID(),lanes[1]);
            expect(panel.keyPressed(juce::KeyPress(juce::KeyPress::upKey)));
            expectEquals(revealed,0);
        }
        expectEquals(promotions,32);
        expectEquals(track->getMainPlaylistId(),juce::String("main"));
        expectEquals(track->getTargetPlaylistId(),juce::String("main"));
        expect(track->getAuditionPlaylistId().isEmpty());
        beginTest("Takes after 128 share the same rendered, hit-tested and keyboard geometry");
        for (int i=128;i<260;++i)
        {
            int top=-1;
            const auto* lane=panel.playlistAtY(i*66+20,top);
            expect(lane!=nullptr);
            if(lane) expectEquals(lane->id,lanes[i]);
            expectEquals(top,i*66);
        }
        beginTest("Move shortcut uses the selected phrase and explicit Comp Target");
        int moveRequests=0;
        panel.onMoveChecked=[&](const DAW::TrackID& id,const juce::String& from,
            const juce::String& target,int64_t begin,int64_t end)
        {
            expectEquals(id,track->getID()); expectEquals(from,lanes[0]);
            expectEquals(target,juce::String("main"));
            expectEquals(begin,int64_t(39)); expectEquals(end,int64_t(139));
            ++moveRequests; return true;
        };
        expect(panel.keyPressed(juce::KeyPress('M',juce::ModifierKeys::shiftModifier|juce::ModifierKeys::altModifier,0)));
        expectEquals(moveRequests,1);
        beginTest("Automation target never steals the A toggle or record arm in landscape and desktop rows");
        for (int width : {192, 280})
        {
            DAW::Track audio("automation-row", "Track 1");
            DAW::TrackRow row(audio);
            row.setSize(width, 58);
            const juce::Point<float> point(width == 192 ? 128.f : 185.f, 43.f);
            const auto now = juce::Time::getCurrentTime();
            juce::MouseEvent tap(juce::Desktop::getInstance().getMainMouseSource(),
                point, juce::ModifierKeys::leftButtonModifier,
                1, 0, 0, 0, 0, &row, &row, now, point, now, 1, false);
            for (bool visible : { true, false, true, false })
            {
                row.mouseDown(tap);
                row.mouseUp(tap);
                expect(audio.isAutomationVisible() == visible);
                expect(!audio.isArmed());
            }
        }
        beginTest("Expanded headers never allocate a bitmap for all virtual take rows");
        {
            DAW::TrackRow row(*track);
            row.setHeaderImageBuffering(true);
            expect(row.getCachedComponentImage()!=nullptr);
            row.setPlaylistExtraHeight(260*66);
            expect(row.getCachedComponentImage()==nullptr);
            row.setHeaderImageBuffering(true); // Even after zoom repaint resumes.
            expect(row.getCachedComponentImage()==nullptr);
            row.setPlaylistExtraHeight(0);
            expect(row.getCachedComponentImage()!=nullptr);
            row.setHeaderImageBuffering(false);
            row.setPlaylistExtraHeight(260*66);
            row.setPlaylistExtraHeight(0);
            expect(row.getCachedComponentImage()==nullptr); // Preserve gesture cache deferral.
        }
        beginTest("Playlist-local shortcuts leave host Ctrl/Command combinations unconsumed");
        const auto navigationBefore=track->getPlaylistState();
        const auto auditionBefore=track->getAuditionPlaylistId();
        for(int command : {juce::ModifierKeys::ctrlModifier,juce::ModifierKeys::commandModifier})
        {
            const int shift=command|juce::ModifierKeys::shiftModifier;
            expect(!panel.keyPressed(juce::KeyPress('S',shift,0))); // Actual host Save As binding.
            expect(!panel.keyPressed(juce::KeyPress(juce::KeyPress::rightKey,shift,0)));
            expect(!panel.keyPressed(juce::KeyPress(juce::KeyPress::upKey,shift|juce::ModifierKeys::altModifier,0)));
            expect(!panel.keyPressed(juce::KeyPress('M',shift|juce::ModifierKeys::altModifier,0)));
        }
        expect(track->getPlaylistState().isEquivalentTo(navigationBefore));
        expectEquals(track->getAuditionPlaylistId(),auditionBefore);
        expectEquals(promotions,32); expectEquals(moveRequests,1);
        beginTest("Playback blocks structural promotion while Shift+S still auditions and Escape restores Main");
        structural=false;
        expect(!panel.canPromoteForLane(track->getID(),lanes[0]));
        expect(panel.keyPressed(juce::KeyPress('S',juce::ModifierKeys::shiftModifier,0)));
        expectEquals(track->getAuditionPlaylistId(),lanes[0]);
        expect(panel.keyPressed(juce::KeyPress(juce::KeyPress::upKey,
            juce::ModifierKeys::shiftModifier|juce::ModifierKeys::altModifier,0)));
        expectEquals(promotions,32);
        expectEquals(errors,1);
        expect(panel.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        expect(track->getAuditionPlaylistId().isEmpty());
        beginTest("Failed creation reports a reason without changing playlist identity");
        structural=true;
        panel.onCreateChecked=[](const DAW::TrackID&,const juce::String&){return false;};
        const auto before=track->getPlaylistState();
        panel.createForTrack(track->getID(),false,48000);
        expectEquals(errors,2);
        expect(track->getPlaylistState().isEquivalentTo(before));

        beginTest("Cached waveform follows reverse and processed stretch duration without a source file");
        auto* clip=clips.createAudioClip("Impulse",juce::File());
        if(!clip){expect(false);return;}
        clip->setTrackID(track->getID());
        clip->setPlaylistId(lanes[0]);
        clip->setLength(200);
        clip->setSourceStartSample(0);
        clip->setSourceEndSample(200);
        clip->setTimeStretch(2.0f);
        auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
        pcm->sampleRate=48000;
        pcm->buffer.setSize(1,200);
        pcm->buffer.clear();
        pcm->buffer.setSample(0,10,0.9f);
        pcm->buffer.setSample(0,160,0.3f);
        files.shareSnapshotForClip(pcm,clip->getID());
        // Build the fixture overview through the public renderer, without a WAV.
        juce::Image overview(juce::Image::ARGB,8,8,true);
        juce::Graphics overviewGraphics(overview);
        files.drawWaveform(clip->getID(),overviewGraphics,{0.f,0.f,8.f,8.f},0,200,juce::Colours::white);
        panel.followArrangementTimeline(0,48000);
        auto render=[&]
        {
            juce::Image image(juce::Image::ARGB,1000,66,true);
            juce::Graphics g(image);
            panel.paint(g);
            return image;
        };
        auto peaks=[](const juce::Image& image,int x)
        {
            int total=0;
            for(int col=x-4;col<=x+4;++col) for(int y=16;y<23;++y)
            {auto c=image.getPixelAt(col,y);if(c.getGreen()>150 && c.getBlue()>150)++total;}
            return total;
        };
        const auto forward=render();
        expect(peaks(forward,181)>0);
        expectEquals(peaks(forward,539),0);
        expect(forward.getPixelAt(500,50)==juce::Colour(0xff315977));
        expect(forward.getPixelAt(570,50)==juce::Colour(0xff0e111c));
        clip->setReversed(true);
        const auto reverse=render();
        expectEquals(peaks(reverse,181),0);
        expect(peaks(reverse,539)>0);
        beginTest("Legacy sourceOffset is honored even when sourceStartSample remains zero");
        clip->setReversed(false);
        clip->setSourceOffset(20);
        clip->setLength(180);
        const auto slipped=render();
        expectEquals(peaks(slipped,181),0);

        beginTest("Whole clip selection uses processed bounds and the real double-click handler");
        clip->setStartPosition(100);clip->setLength(180);clip->setTimeStretch(2.0f);
        const auto expectedEnd=100+clip->getProcessedTimelineLength();
        int wholeRequests=0;
        panel.onPromoteChecked=[&](const DAW::TrackID& id,const juce::String& from,
            const juce::String& target,int64_t begin,int64_t end)
        {
            expectEquals(id,track->getID());
            expectEquals(from,lanes[0]);
            expectEquals(target,juce::String("main"));
            expectEquals(begin,int64_t(100));
            expectEquals(end,int64_t(expectedEnd));
            ++wholeRequests;return true;
        };
        panel.mouseDoubleClick(event(561,20,{561,20})); // project sample 400, beyond dry end
        panel.mouseUp(event(561,20,{561,20}));
        expect(panel.canPromoteForLane(track->getID(),lanes[0]));
        panel.promoteFromTrackHeader(track->getID(),lanes[0]);
        expectEquals(wholeRequests,1);
        int trimRequests=0;
        panel.onTrimChecked=[&](const DAW::TrackID& id,const juce::String& lane,int64_t first,int64_t last)
        {
            expectEquals(id,track->getID());expectEquals(lane,lanes[0]);
            expectEquals(first,int64_t(200));expectEquals(last,int64_t(300));
            ++trimRequests;return true;
        };
        panel.mouseDown(event(361,20,{361,20}));
        panel.mouseDrag(event(461,20,{361,20}));
        panel.mouseUp(event(461,20,{361,20}));
        expect(panel.trimSelectedClipToHighlight());
        expectEquals(trimRequests,1);
        structural=false;
        expect(!panel.trimSelectedClipToHighlight());
        structural=true;
        expectEquals(trimRequests,1);
        expect(!panel.selectWholeClipAtSample(lanes[0],expectedEnd));
        expect(!panel.selectWholeClipAtSample(lanes[1],400));
        auto* overlap=clips.createAudioClip("Overlap",juce::File());
        if(overlap)
        {
            overlap->setTrackID(track->getID());overlap->setPlaylistId(lanes[0]);
            overlap->setStartPosition(390);overlap->setLength(20);
            expect(!panel.selectWholeClipAtSample(lanes[0],400));
            expect(panel.selectWholeClipAtSample(lanes[0],350));
        }
        else expect(false);
        beginTest("Timeline move uses the same snap callback for preview and committed destination");
        clip->setTimeStretch(1.0f);
        int moveCalls=0,snapCalls=0;
        panel.onSnapTimelineMove=[&](int64_t from,int64_t raw)
        {
            expectEquals(from,int64_t(100));expectEquals(raw,int64_t(200));
            ++snapCalls;return int64_t(240);
        };
        panel.onTimelineMoveChecked=[&](const DAW::TrackID& id,const juce::String& lane,
            const DAW::ClipID& clipId,int64_t from,int64_t to)
        {
            expectEquals(id,track->getID());expectEquals(lane,lanes[0]);
            expectEquals(clipId,clip->getID());expectEquals(from,int64_t(100));
            expectEquals(to,int64_t(240));++moveCalls;return true;
        };
        auto altEvent=[&](int x)
        {
            return juce::MouseEvent(source,{float(x),20.f},
                juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier|juce::ModifierKeys::altModifier),
                1,0,0,0,0,&panel,&panel,juce::Time::getCurrentTime(),{291.f,20.f},
                juce::Time::getCurrentTime(),1,true);
        };
        panel.mouseDown(altEvent(291));panel.mouseDrag(altEvent(391));panel.mouseUp(altEvent(391));
        expectEquals(moveCalls,1);expect(snapCalls>=2);
        panel.mouseDown(altEvent(291));panel.mouseDrag(altEvent(391));
        expect(panel.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        panel.mouseUp(altEvent(391));expectEquals(moveCalls,1);
        beginTest("Edge trim preview commits one inward range and shares snap");
        int edgeCalls=0;
        panel.onSnapTimelineMove=[](int64_t,int64_t raw){return raw;};
        panel.onTrimChecked=[&](const DAW::TrackID& id,const juce::String& lane,int64_t first,int64_t last)
        {
            expectEquals(id,track->getID());expectEquals(lane,lanes[0]);
            if(edgeCalls==0){expectEquals(first,int64_t(140));expectEquals(last,int64_t(280));}
            else {expectEquals(first,int64_t(100));expectEquals(last,int64_t(240));}
            ++edgeCalls;return true;
        };
        auto edgeEvent=[&](int x,int origin)
        {
            return juce::MouseEvent(source,{float(x),20.f},
                juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier|juce::ModifierKeys::altModifier
                    |juce::ModifierKeys::shiftModifier),
                1,0,0,0,0,&panel,&panel,juce::Time::getCurrentTime(),{float(origin),20.f},
                juce::Time::getCurrentTime(),1,true);
        };
        panel.mouseDown(edgeEvent(265,265));panel.mouseDrag(edgeEvent(305,265));
        expectEquals(edgeCalls,0);panel.mouseUp(edgeEvent(305,265));expectEquals(edgeCalls,1);
        panel.mouseDown(edgeEvent(437,437));panel.mouseDrag(edgeEvent(397,437));
        expectEquals(edgeCalls,1);panel.mouseUp(edgeEvent(397,437));expectEquals(edgeCalls,2);
        panel.mouseDown(edgeEvent(265,265));panel.mouseDrag(edgeEvent(305,265));
        expect(panel.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        panel.mouseUp(edgeEvent(305,265));expectEquals(edgeCalls,2);
        panel.mouseDown(edgeEvent(265,265));panel.mouseDrag(edgeEvent(245,265));
        panel.mouseUp(edgeEvent(245,265));expectEquals(edgeCalls,2); // legacy offset is not a proven source window
        clip->setSourceStartSample(20);
        panel.onTrimChecked=[&](const DAW::TrackID&,const juce::String&,int64_t first,int64_t last)
        {expectEquals(first,int64_t(80));expectEquals(last,int64_t(280));++edgeCalls;return true;};
        panel.mouseDown(edgeEvent(265,265));panel.mouseDrag(edgeEvent(225,265));
        expectEquals(edgeCalls,2);panel.mouseUp(edgeEvent(225,265));expectEquals(edgeCalls,3);
    }
};
static PlaylistWorkflowTests playlistWorkflowTests;

class PlaylistMoveSnapTests final : public juce::UnitTest
{
public:
    PlaylistMoveSnapTests():juce::UnitTest("playlist.move.snap.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        DAW::TrackManager tracks;DAW::ClipManager clips;DAW::AudioFileManager files;
        ArrangementEditor::ArrangementViewCore core;
        core.setAudioEngineBridge(&clips,&files,&tracks,48000,nullptr,nullptr);
        core.setTempoBpm(120.0);
        beginTest("Alternate clip move follows arranger grid and horizontal lock");
        core.setSnapMode(ArrangementEditor::SnapMode::Free);
        expectEquals(core.snapPlaylistMoveDestination(1000,13500),int64_t(13500));
        core.setSnapMode(ArrangementEditor::SnapMode::Quarter);
        expectEquals(core.snapPlaylistMoveDestination(1000,13500),int64_t(24000));
        core.setSnapMode(ArrangementEditor::SnapMode::Sixteenth);
        expectEquals(core.snapPlaylistMoveDestination(1000,13500),int64_t(12000));
        core.toggleHorizontalLock();
        expectEquals(core.snapPlaylistMoveDestination(1000,13500),int64_t(1000));
        expectEquals(core.snapPlaylistMoveDestination(1000,-1),int64_t(-1));
    }
};
static PlaylistMoveSnapTests playlistMoveSnapTests;

class PlaylistIdentityExtensionTests final : public juce::UnitTest
{
public:
    PlaylistIdentityExtensionTests():juce::UnitTest("playlist.extension.source.phase.v1","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Reader=DAW::SoundEngine::ApexIdentityFallbackReadPlanCore;
        for(bool reverse:{false,true}) for(int stride:{1,2,3})
            for(bool left:{false,true})
        {
            beginTest("Extension retains original reader indices and source bounds");
            DAW::AudioClip clip("extension","Extension");
            clip.setStartPosition(100);clip.setLength(200);
            clip.setSourceOffset(60*stride);clip.setSourceStartSample(60*stride);
            clip.setSourceEndSample(260*stride);clip.setReversed(reverse);
            clip.setFadeInLength(left?0:10);clip.setFadeOutLength(left?10:0);
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=48000*stride;pcm->buffer.setSize(1,320*stride);
            ClipCheckedCopy::Snapshot snapshot;
            snapshot.id=clip.getID();snapshot.state=clip.getState();snapshot.audio=pcm;
            std::vector<ClipCheckedCopy::Snapshot> pieces;
            std::vector<ClipCheckedCopy::Destination> dest;
            const int64_t a=left?60:100,b=left?300:340;
            const bool ok=planPlaylistIdentityExtension(snapshot,a,b,48000,pieces,dest);
            expect(ok);if(!ok)continue;
            DAW::AudioClip extended("extended","Extended");extended.restoreState(pieces.front().state);
            expectEquals(extended.getLength(),int64_t(240));
            expectEquals(extended.getFadeInLength(),clip.getFadeInLength());
            expectEquals(extended.getFadeOutLength(),clip.getFadeOutLength());
            for(int k=0;k<200;++k)
            {
                const auto old=Reader::makeReadPlan(0,k,stride,reverse,60*stride,260*stride,320*stride);
                const auto now=Reader::makeReadPlan(left?40:0,k,stride,reverse,
                    extended.getSourceStartSample(),extended.getSourceEndSample(),320*stride);
                expect(old.valid && now.valid && old.sourceIndex==now.sourceIndex);
            }
            pieces.clear();dest.clear();
            expect(!planPlaylistIdentityExtension(snapshot,left?0:100,left?300:400,48000,pieces,dest));
            expect(pieces.empty() && dest.empty());
            clip.setFadeInLength(10);clip.setFadeOutLength(10);
            snapshot.state=clip.getState();
            expect(!planPlaylistIdentityExtension(snapshot,a,b,48000,pieces,dest));
        }
    }
};
static PlaylistIdentityExtensionTests playlistIdentityExtensionTests;

// Use the actual Main and alternate renderers with the same source, rather
// than testing a second implementation of the coordinate formula. The high
// impulse is isolated from the low impulse by comparing upper waveform pixels
// against a no-waveform baseline. Known source positions are the oracle.
class PlaylistWaveformParityTests final : public juce::UnitTest
{
public:
    PlaylistWaveformParityTests():juce::UnitTest("playlist.waveform.main.alternate.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        for (int total : {200,65536,65539}) for (int crop : {0,1,2})
            for (bool reversed : {false,true}) for (float stretch : {0.5f,1.f,2.f})
            for (auto mode : {ArrangementEditor::TimePitchMode::Stretch,ArrangementEditor::TimePitchMode::Vocal})
            for (int fadeCase : {-1,0,1,2,3})
        {
            // Keep all 108 impulse fixtures and add 24 constant-envelope
            // fixtures covering each curve, reverse, and half/normal/double duration.
            const bool fadeFixture=fadeCase>=0;
            if (fadeFixture && (total!=65536 || crop!=0
                || mode!=ArrangementEditor::TimePitchMode::Stretch)) continue;
            beginTest(juce::String(fadeFixture?"Constant fade envelope: shape=":"Known-source transient alignment: shape=")
                +juce::String(fadeCase)+" samples="+juce::String(total)
                +" crop="+juce::String(crop)+" reverse="+juce::String(reversed?1:0)
                +" stretch="+juce::String(stretch)+" mode="+juce::String(static_cast<int>(mode)));
            DAW::TrackManager tracks;
            DAW::ClipManager clips;
            DAW::AudioFileManager files;
            auto* track=tracks.createTrack("Parity");
            auto* clip=clips.createAudioClip("Impulses",juce::File());
            if (!track || !clip) {expect(false);continue;}
            const auto lane=track->createPlaylist();
            track->showPlaylistAsMain("main"); track->setTargetPlaylist("main");
            const int first=crop?total/5:0, last=crop?total*9/10:total;
            const int impulse=total*2/5, retained=last-first;
            // Multiple positive and negative PCM samples per visible column
            // are necessary even at maximum stretch; avoid a sub-sample
            // fixture whose apparent envelope depends on waveform sampling.
            const int fadeSamples=retained/5;
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=48000;
            pcm->buffer.setSize(1,total);
            pcm->buffer.clear();
            if (fadeFixture)
                for (int i=0;i<total;++i) pcm->buffer.setSample(0,i,i%2?0.8f:-0.8f);
            else
            {
                pcm->buffer.setSample(0,impulse,0.9f);
                pcm->buffer.setSample(0,total*4/5,0.3f);
            }
            clip->setTrackID(track->getID()); clip->setPlaylistId(lane);
            clip->setLength(retained); clip->setSourceStartSample(crop==2?0:first);
            clip->setSourceOffset(crop==2?first:0); clip->setSourceEndSample(last);
            clip->setTimePitchMode(static_cast<int>(mode));
            clip->setTimeStretch(stretch); clip->setReversed(reversed);
            ArrangementEditor::TimelineZoomController zoom;
            ArrangementEditor::ArrangementClipModel model;
            model.id=juce::Uuid(); model.length=retained/48000.0;
            model.sourceStartSample=crop==2?0:first; model.sourceEndSample=last;
            model.sourceOffset=crop==2?first/48000.0:0.0;
            model.timePitch.mode=mode; model.timePitch.stretchRatio=stretch;
            model.reversed=reversed; model.trackColour=juce::Colour(0xff11ddcc);
            if (fadeFixture)
            {
                clip->setFadeInLength(fadeSamples); clip->setFadeOutLength(fadeSamples);
                clip->setFadeInCurve(fadeCase); clip->setFadeOutCurve((fadeCase+1)%4);
                model.fadeInLength=static_cast<float>(fadeSamples)/48000.0f; model.fadeOutLength=model.fadeInLength;
                model.fadeInCurve=static_cast<float>(fadeCase);
                model.fadeOutCurve=static_cast<float>((fadeCase+1)%4);
            }
            ArrangementEditor::ClipRenderCore main(model,zoom,{},false);
            const int width=static_cast<int>(std::llround(model.visualLength()*48000.0/retained*320));
            main.setSize(width,120); main.setEngineSampleRate(48000);
            DAW::TrackPlaylistPanel panel(tracks,clips,files);
            panel.setInlineMode(true); panel.setSize(width+222,66);
            panel.showForTrack(track->getID(),48000);
            panel.followArrangementTimeline(0,width*48000.0/clip->getProcessedTimelineLength());
            auto render=[](juce::Component& component)
            {
                juce::Image image(juce::Image::ARGB,component.getWidth(),component.getHeight(),true);
                juce::Graphics g(image); component.paint(g); return image;
            };
            const auto mainBlank=render(main), alternateBlank=render(panel);
            files.shareSnapshotForClip(pcm,clip->getID());
            juce::Image overview(juce::Image::ARGB,8,8,true);
            juce::Graphics overviewGraphics(overview);
            files.drawWaveform(clip->getID(),overviewGraphics,{0.f,0.f,8.f,8.f},0,total,juce::Colours::white);
            expect(main.getWaveformCache().setPeaksFromCachedOverview(files.getCachedAudioSnapshot(clip->getID())));
            const auto mainImage=render(main), alternateImage=render(panel);
            if (fadeFixture)
            {
                // Count changed waveform pixels relative to the same clip
                // without its cached PCM. Normalize against the unity region.
                // This exercises the real painters, not a second mapper.
                const auto extent=[](const juce::Image& image,const juce::Image& blank,int x)
                {
                    int n=0;
                    for(int y=0;y<image.getHeight();++y)
                        if(image.getPixelAt(x,y)!=blank.getPixelAt(x,y)) ++n;
                    return n;
                };
                const int mid=width/2;
                const int mainUnity=extent(mainImage,mainBlank,mid);
                const int altUnity=extent(alternateImage,alternateBlank,161+mid);
                expect(mainUnity>10,"Main unity waveform must be visible");
                expect(altUnity>10,"Alternate unity waveform must be visible");
                if(mainUnity<=10 || altUnity<=10) continue;
                const auto length=clip->getProcessedTimelineLength();
                for(double fraction : {0.05,0.10,0.20,0.30,0.70,0.80,0.90,0.95})
                {
                    const int x=static_cast<int>(fraction*width);
                    const auto position=static_cast<int>((x+0.5)/width*length);
                    const auto expected=DAW::SoundEngine::ApexClipGainFadeCore::fade(
                        position,static_cast<int>(length),fadeSamples,fadeSamples,fadeCase,(fadeCase+1)%4);
                    const double mainGain=static_cast<double>(extent(mainImage,mainBlank,x))/mainUnity;
                    const double altGain=static_cast<double>(extent(alternateImage,alternateBlank,161+x))/altUnity;
                    expect(std::abs(mainGain-expected)<0.16,
                        "Main processed fade at "+juce::String(fraction)+" expected="+juce::String(expected)+" actual="+juce::String(mainGain));
                    expect(std::abs(altGain-expected)<0.16,
                        "Alternate processed fade at "+juce::String(fraction)+" expected="+juce::String(expected)+" actual="+juce::String(altGain));
                    expect(std::abs(mainGain-altGain)<0.16,"Main/alternate envelope parity");
                }
                continue;
            }
            auto transientX=[](const juce::Image& image,const juce::Image& blank,
                int origin,int width,int top,int bottom)
            {
                double sum=0; int count=0;
                for (int x=origin+4;x<origin+width-4;++x) for(int y=top;y<bottom;++y)
                    if(image.getPixelAt(x,y)!=blank.getPixelAt(x,y)) {sum+=x-origin+0.5;++count;}
                return count?sum/count:-1.0;
            };
            const double expected=width*(reversed?last-(impulse+0.5):impulse+0.5-first)/static_cast<double>(retained);
            const double mainX=transientX(mainImage,mainBlank,0,width,40,47);
            const double alternateX=transientX(alternateImage,alternateBlank,161,width,16,22);
            expect(mainX>=0,"Main high transient must be visible");
            expect(alternateX>=0,"Alternate high transient must be visible");
            expect(std::abs(mainX-expected)<3.0,"Main source position expected="+juce::String(expected)+" actual="+juce::String(mainX));
            expect(std::abs(alternateX-expected)<3.0,"Alternate source position expected="+juce::String(expected)+" actual="+juce::String(alternateX));
            expect(std::abs(mainX-alternateX)<3.0,"Main and alternate source transients must align");
        }
    }
};
static PlaylistWaveformParityTests playlistWaveformParityTests;

class PlaylistMoveWorkflowTests final : public juce::UnitTest
{
public:
    PlaylistMoveWorkflowTests():juce::UnitTest("playlist.move.target.history.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        for (bool reversed : {false,true}) for (int sourceRate : {44100,48000,72000,96000})
        {
            constexpr int phraseLength=960,cutStart=320,cutEnd=640;
            const int sourceLength=phraseLength*sourceRate/48000;
            beginTest("Checked move retains exact source/target PCM, fades and history; reverse="
                +juce::String(reversed?1:0)+" source rate="+juce::String(sourceRate));
            DAW::TrackManager tracks;
            DAW::ClipManager clips;
            DAW::AudioFileManager files;
            DAW::AutomationManagerCore automation;
            DAW::ClipRegionPluginCore fx;
            juce::AudioPluginFormatManager formats;
            fx.prepare(48000,128);
            ArrangementEditor::ArrangementViewCore core;
            core.setAudioEngineBridge(&clips,&files,&tracks,48000,&fx,&formats);
            core.setAutomationManager(&automation);
            bool stopped=true;
            core.glueTransportStopped=[&] {return stopped;};
            core.glueHasVocalTuneState=[](const DAW::ClipID&) {return false;};
            core.glueProjectFile=[] {return juce::File();};
            auto& history=DAW::CommandManager::getInstance();
            history.clearHistory();
            struct Clear { ~Clear(){DAW::CommandManager::getInstance().clearHistory();} } clear;
            auto* track=tracks.createTrack("Vocal move");
            if(!track){expect(false);return;}
            const auto lane=track->createPlaylist();
            track->showPlaylistAsMain("main");
            track->setTargetPlaylist("main");
            auto seed=[&](const juce::String& playlist,float value)
            {
                auto* clip=clips.createAudioClip("Phrase",juce::File());
                if(!clip) return DAW::ClipID();
                clip->setTrackID(track->getID());
                clip->setPlaylistId(playlist);
                clip->setLength(phraseLength);
                clip->setSourceOffset(0);
                clip->setSourceStartSample(0);
                clip->setSourceEndSample(sourceLength);
                clip->setReversed(reversed);
                clip->setFadeInLength(20);
                clip->setFadeOutLength(20);
                auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
                pcm->sampleRate=sourceRate;
                pcm->buffer.setSize(1,sourceLength);
                for(int i=0;i<sourceLength;++i)pcm->buffer.setSample(0,i,value+float(i%37)/1000.f);
                files.shareSnapshotForClip(pcm,clip->getID());
                return clip->getID();
            };
            const auto sourceId=seed(lane,0.2f),targetId=seed("main",-0.2f);
            if(sourceId.isEmpty()||targetId.isEmpty()){expect(false);return;}
            const auto originalSource=clips.getClip(sourceId)->getState().createCopy();
            const auto originalTarget=clips.getClip(targetId)->getState().createCopy();
            auto render=[&](const juce::String& playlist)
            {
                std::vector<float> output(phraseLength,0);
                for(auto* item:clips.getClipsOnTrack(track->getID()))
                {
                    auto* audio=dynamic_cast<DAW::AudioClip*>(item);
                    if(!audio || audio->getPlaylistId()!=playlist)continue;
                    ArrangementEditor::GlueRender::StaticClipDsp dsp;
                    const auto count=int(audio->getLength());
                    juce::AudioBuffer<float> block(2,count);
                    if(!dsp.prepare(*audio,files.getCachedAudioSnapshot(audio->getID()),48000,audio->getGain())
                        || !dsp.renderNext(block,count)) {expect(false);continue;}
                    for(int i=0;i<count;++i)
                    {
                        const int at=int(audio->getStartPosition())+i;
                        if(at>=0 && at<phraseLength)output[size_t(at)]+=block.getSample(0,i);
                    }
                }
                return output;
            };
            const auto beforeSource=render(lane),beforeTarget=render("main");
            stopped=false;
            expect(!core.movePlaylistRangeChecked(track->getID(),lane,"main",cutStart,cutEnd));
            expect(!history.canUndo());
            stopped=true;
            expect(core.movePlaylistRangeChecked(track->getID(),lane,"main",cutStart,cutEnd));
            const auto applied=clips.getState().createCopy();
            for(int cycle=0;cycle<8;++cycle)
            {
                const auto movedSource=render(lane),movedTarget=render("main");
                for(int i=0;i<phraseLength;++i)
                {
                    expectEquals(movedSource[size_t(i)],i>=cutStart&&i<cutEnd?0.0f:beforeSource[size_t(i)]);
                    expectEquals(movedTarget[size_t(i)],i>=cutStart&&i<cutEnd?beforeSource[size_t(i)]:beforeTarget[size_t(i)]);
                }
                expectEquals(track->getMainPlaylistId(),juce::String("main"));
                expectEquals(track->getTargetPlaylistId(),juce::String("main"));
                expect(history.undo());
                auto* source=clips.getClip(sourceId);
                auto* target=clips.getClip(targetId);
                expect(source && target);
                if(source)expect(source->getState().isEquivalentTo(originalSource));
                if(target)expect(target->getState().isEquivalentTo(originalTarget));
                expect(!history.canUndo()); // The entire move is one command.
                expect(history.redo());
                expect(clips.getState().isEquivalentTo(applied)); // Stable fragment IDs across redo.
            }
            const auto lateId=seed(lane,0.4f);
            auto* late=clips.getClip(lateId);
            if(late){late->setStartPosition(cutStart+10);late->setLength(20);}
            expect(!history.undo()); // Never overwrite a recording added in the cut range.
            expect(clips.deleteClip(lateId));
            files.unloadClip(lateId);
            expect(history.undo());
            expect(clips.getClip(sourceId)!=nullptr && clips.getClip(targetId)!=nullptr);
        }
    }
};
static PlaylistMoveWorkflowTests playlistMoveWorkflowTests;

class PlaylistProcessedSpanTests final : public juce::UnitTest
{
public:
    PlaylistProcessedSpanTests():juce::UnitTest("playlist.processed.span.v1","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Live and persisted processed lengths agree at rounded sample boundaries");
        DAW::ClipManager clips;
        DAW::TrackManager tracks;
        auto* track=tracks.createTrack("Processed spans");
        auto* audio=clips.createAudioClip("Stretched source",juce::File());
        if (!track || !audio) {expect(false);return;}
        audio->setTrackID(track->getID()); audio->setPlaylistId("main");
        audio->setStartPosition(100);
        for (int length : {1,3,199,200,44100,48000})
            for (float stretch : {0.1f,0.5f,0.75f,1.f,1.25f,1.5f,2.f,4.f})
            {
                audio->setLength(length); audio->setTimeStretch(stretch);
                const auto expected=static_cast<int64_t>(audio->getProcessedTimelineLength());
                int64_t first=0,last=0;
                expect(playlistClipSpan(*audio,first,last));
                expect(first==100 && last-first==expected);
                expect(playlistSnapshotLength(audio->getState())==expected);
            }
        beginTest("Half-open collision checks use the stretched tail, not the dry end");
        audio->setLength(200); audio->setTimeStretch(2.f);
        ClipCheckedCopy::Snapshot snapshot;
        snapshot.id=audio->getID(); snapshot.state=audio->getState().createCopy();
        const auto original=playlistOriginalSpans({snapshot});
        const std::vector<ClipCheckedCopy::Destination> destinations{
            {juce::Uuid().toString(),track->getID(),"main",200}};
        const auto copies=playlistCopySpans({snapshot},destinations);
        expect(original.size()==1 && original.front().length==400);
        expect(copies.size()==1 && copies.front().length==400);
        expect(!playlistEditSpansClear(clips,copies,{}));
        auto touches=copies;
        if(touches.empty()) {expect(false);return;}
        touches.front().start=500;
        expect(playlistEditSpansClear(clips,touches,{}));
        touches.front().start=499;
        expect(!playlistEditSpansClear(clips,touches,{}));
        expect(playlistEditSpansClear(clips,touches,{audio->getID()}));
        beginTest("Reject non-finite, negative and overflowing durations");
        expect(playlistProcessedLength(0,1.0)==0);
        expect(playlistProcessedLength(-1,1.0)==0);
        expect(playlistProcessedLength(200,0.0)==0);
        expect(playlistProcessedLength(200,-1.0)==0);
        expect(playlistProcessedLength(200,std::numeric_limits<double>::infinity())==0);
        expect(playlistProcessedLength(200,std::numeric_limits<double>::quiet_NaN())==0);
        expect(playlistProcessedLength(std::numeric_limits<int64_t>::max(),2.0)==0);
        auto malformed=snapshot.state.createCopy();
        malformed.setProperty("length",static_cast<juce::int64>(-1),nullptr);
        expect(playlistSnapshotLength(malformed)==0);
    }
};
static PlaylistProcessedSpanTests playlistProcessedSpanTests;

class PlaylistMixedRatePhaseTests final : public juce::UnitTest
{
public:
    PlaylistMixedRatePhaseTests():juce::UnitTest("playlist.mixed.rate.phase.v1","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Reader=DAW::SoundEngine::ApexIdentityFallbackReadPlanCore;
        for(bool reversed : {false,true})
            for(int rate : {24000,32000,44100,48000,64000,72000,96000})
            {
                beginTest("Exact source index proof, rate="+juce::String(rate)
                    +" reverse="+juce::String(reversed?1:0));
                constexpr int64_t length=960,origin=37;
                const double ratio=rate/48000.0;
                const int64_t end=origin+std::llround(length*ratio),total=end+19;
                for(int64_t lo : {0,1,159,160,319,320,640})
                    for(int64_t hi : {160,320,640,960})
                    {
                        if(hi<=lo) continue;
                        const auto left=std::llround(lo*ratio),right=std::llround(hi*ratio);
                        const auto expectedFirst=reversed?end-right:origin+left;
                        const auto expectedLast=reversed?end-left:origin+right;
                        bool equivalent=expectedLast>expectedFirst;
                        for(int k=0;k<hi-lo && equivalent;++k)
                        {
                            const auto a=Reader::makeReadPlan(lo,k,ratio,reversed,origin,end,total);
                            const auto b=Reader::makeReadPlan(0,k,ratio,reversed,
                                expectedFirst,expectedLast,total);
                            equivalent=a.valid && b.valid && a.sourceIndex==b.sourceIndex;
                        }
                        int64_t first=0,last=0;
                        const bool accepted=playlistIdentitySliceBounds(ratio,length,origin,end,
                            total,reversed,lo,hi,first,last);
                        expectEquals(accepted?1:0,equivalent?1:0);
                        if(accepted) expect(first==expectedFirst && last==expectedLast);
                    }
            }
        beginTest("Fractional proof is bounded and malformed source bounds fail closed");
        int64_t first=0,last=0;
        expect(!playlistIdentitySliceBounds(0.5,960,0,480,480,false,0,320,first,last));
        expect(playlistIdentitySliceBounds(1.5,1000000,0,1500000,1500000,false,0,1000000,first,last));
        expect(!playlistIdentitySliceBounds(1.5,1000000,0,1500000,1500000,false,1,999999,first,last));
        expect(playlistIdentitySliceBounds(2.0,1000000,0,2000000,2000000,false,0,1000000,first,last));
        expect(!playlistIdentitySliceBounds(1.0,960,0,961,961,false,0,320,first,last));
        beginTest("Long aligned and prefix cuts preserve every rounded source index");
        for (double ratio : {1.5,2.0,160.0/147.0,147.0/160.0})
            for (bool reversed : {false,true})
            {
                constexpr int64_t length=2940000,origin=37;
                const int64_t lo=ratio==147.0/160.0?0:294000,hi=lo+588000;
                const auto end=origin+std::llround(length*ratio),total=end+19;
                const bool accepted=playlistIdentitySliceBounds(ratio,length,origin,end,total,
                    reversed,lo,hi,first,last);
                expect(accepted);
                if (!accepted) continue;
                bool equivalent=true;
                for (int k=0;k<hi-lo && equivalent;++k)
                {
                    const auto a=Reader::makeReadPlan(lo,k,ratio,reversed,origin,end,total);
                    const auto b=Reader::makeReadPlan(0,k,ratio,reversed,first,last,total);
                    equivalent=a.valid && b.valid && a.sourceIndex==b.sourceIndex;
                }
                expect(equivalent);
            }
    }
};
static PlaylistMixedRatePhaseTests playlistMixedRatePhaseTests;

class PlaylistWholeProcessedWorkflowTests final : public juce::UnitTest
{
public:
    PlaylistWholeProcessedWorkflowTests():juce::UnitTest("playlist.processed.whole.history.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        for(float stretch : {0.5f,1.5f,2.0f}) for(bool move : {false,true})
        {
            beginTest("Whole processed transfer retains editable state; stretch="
                +juce::String(stretch)+" move="+juce::String(move?1:0));
            DAW::TrackManager tracks;
            DAW::ClipManager clips;
            DAW::AudioFileManager files;
            DAW::AutomationManagerCore automation;
            DAW::ClipRegionPluginCore fx;
            juce::AudioPluginFormatManager formats;
            fx.prepare(48000,128);
            ArrangementEditor::ArrangementViewCore core;
            core.setAudioEngineBridge(&clips,&files,&tracks,48000,&fx,&formats);
            core.setAutomationManager(&automation);
            core.glueTransportStopped=[] {return true;};
            core.glueHasVocalTuneState=[](const DAW::ClipID&) {return false;};
            core.glueProjectFile=[] {return juce::File();};
            auto& history=DAW::CommandManager::getInstance();
            history.clearHistory();
            struct Clear { ~Clear(){DAW::CommandManager::getInstance().clearHistory();} } clear;
            auto* track=tracks.createTrack("Processed take");
            auto* clip=clips.createAudioClip("Editable stretch",juce::File());
            if(!track || !clip){expect(false);return;}
            const auto lane=track->createPlaylist();
            track->showPlaylistAsMain("main"); track->setTargetPlaylist("main");
            clip->setTrackID(track->getID()); clip->setPlaylistId(lane);
            clip->setStartPosition(100); clip->setLength(200);
            clip->setSourceOffset(0); clip->setSourceStartSample(0); clip->setSourceEndSample(200);
            clip->setTimeStretch(stretch); clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
            clip->setReversed(true); clip->setFadeInLength(20); clip->setFadeOutLength(10);
            clip->setFadeInCurve(2); clip->setFadeOutCurve(3);
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=48000; pcm->buffer.setSize(1,200);
            for(int i=0;i<200;++i) pcm->buffer.setSample(0,i,float(i)/200.f);
            const auto id=clip->getID();
            files.shareSnapshotForClip(pcm,id);
            const auto original=clip->getState().createCopy();
            const auto sourceHandle=files.getCachedAudioSnapshot(id);
            const auto end=100+clip->getProcessedTimelineLength();
            expect(!core.transferPlaylistRangeChecked(track->getID(),lane,"main",101,end,move,0));
            expect(!history.canUndo());
            expect(clips.getClip(id)!=nullptr && clips.getClip(id)->getState().isEquivalentTo(original));
            const bool transferred=core.transferPlaylistRangeChecked(track->getID(),lane,"main",100,end,move,0);
            expect(transferred);
            if(!transferred) continue;
            DAW::ClipID copied;
            for(auto* item:clips.getClipsOnTrack(track->getID()))
                if(item && item->getPlaylistId()=="main")
                {
                    expect(copied.isEmpty());
                    copied=item->getID();
                    auto expected=original.createCopy();
                    expected.setProperty("id",copied,nullptr);
                    expected.setProperty("playlistId","main",nullptr);
                    auto actual=item->getState().createCopy();
                    expected.removeProperty("selected",nullptr); actual.removeProperty("selected",nullptr);
                    expect(actual.isEquivalentTo(expected));
                    auto cache=files.getCachedAudioSnapshot(copied);
                    expect(cache && sourceHandle && &cache->getBufferRef()==&sourceHandle->getBufferRef());
                }
            expect(copied.isNotEmpty());
            expect((clips.getClip(id)==nullptr)==move);
            const auto applied=clips.getState().createCopy();
            for(int cycle=0;cycle<8;++cycle)
            {
                if(!history.undo()){expect(false,"Undo processed transfer");break;}
                expect(clips.getClip(copied)==nullptr);
                expect(clips.getClip(id)!=nullptr && clips.getClip(id)->getState().isEquivalentTo(original));
                expect(!history.canUndo());
                if(!history.redo()){expect(false,"Redo processed transfer");break;}
                expect(clips.getState().isEquivalentTo(applied));
                expect(clips.getClip(copied)!=nullptr);
            }
        }
    }
};
static PlaylistWholeProcessedWorkflowTests playlistWholeProcessedWorkflowTests;

class PlaylistAlternateSplitTests final : public juce::UnitTest
{
public:
    PlaylistAlternateSplitTests():juce::UnitTest("playlist.alternate.split.history.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        for (bool reverse : {false,true}) for(int sourceRate : {44100,48000,96000})
            for(int edit : {0,1,2,3,4,5,6})
        {
            beginTest("Checked alternate split/trim exact PCM and one undo; rate="+juce::String(sourceRate)
                +" reverse="+juce::String(reverse?1:0)+" edit="+juce::String(edit));
            DAW::TrackManager tracks;
            DAW::ClipManager clips;
            DAW::AudioFileManager files;
            DAW::AutomationManagerCore automation;
            DAW::ClipRegionPluginCore fx;
            juce::AudioPluginFormatManager formats;
            fx.prepare(48000,128);
            ArrangementEditor::ArrangementViewCore core;
            core.setAudioEngineBridge(&clips,&files,&tracks,48000,&fx,&formats);
            core.setAutomationManager(&automation);
            bool stopped=true;
            core.glueTransportStopped=[&]{return stopped;};
            core.glueHasVocalTuneState=[](const DAW::ClipID&){return false;};
            core.glueProjectFile=[]{return juce::File();};
            auto& history=DAW::CommandManager::getInstance();
            history.clearHistory();
            struct Clear { ~Clear(){DAW::CommandManager::getInstance().clearHistory();} } clear;
            auto* track=tracks.createTrack("Alternate split");
            auto* clip=clips.createAudioClip("Phrase",juce::File());
            if (!track || !clip){expect(false);return;}
            const auto lane=track->createPlaylist();
            const auto destinationLane=track->createPlaylist();
            track->showPlaylistAsMain("main");track->setTargetPlaylist("main");
            constexpr int frames=960,cut=320;
            const int keepFirst=edit==1 || edit==3?cut:0;
            const int keepLast=edit==2 || edit==3?2*cut:frames;
            constexpr int moveBy=160;
            const int displacement=edit==5?0:moveBy;
            const int sourceLength=frames*sourceRate/48000;
            clip->setTrackID(track->getID());clip->setPlaylistId(lane);
            clip->setLength(frames);clip->setSourceOffset(0);clip->setSourceStartSample(0);
            clip->setSourceEndSample(sourceLength);clip->setReversed(reverse);
            clip->setFadeInLength(20);clip->setFadeOutLength(20);
            clip->setFadeInCurve(2);clip->setFadeOutCurve(3);
            auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
            pcm->sampleRate=sourceRate;pcm->buffer.setSize(1,sourceLength);
            for(int i=0;i<sourceLength;++i)pcm->buffer.setSample(0,i,float(i%71)/100.f);
            const auto id=clip->getID();
            files.shareSnapshotForClip(pcm,id);
            const auto original=clip->getState().createCopy();
            auto render=[&](const juce::String& renderLane)
            {
                std::vector<float> result(frames+moveBy,0);
                for(auto* item:clips.getClipsOnTrack(track->getID()))
                {
                    auto* audio=dynamic_cast<DAW::AudioClip*>(item);
                    if (!audio || audio->getPlaylistId()!=renderLane) continue;
                    const auto n=static_cast<int>(audio->getLength());
                    ArrangementEditor::GlueRender::StaticClipDsp dsp;
                    juce::AudioBuffer<float> block(2,n);
                    if (!dsp.prepare(*audio,files.getCachedAudioSnapshot(audio->getID()),48000,audio->getGain())
                        || !dsp.renderNext(block,n)){expect(false);continue;}
                    for(int i=0;i<n;++i)
                    {
                        const auto at=audio->getStartPosition()+i;
                        if(at>=0 && at<frames+moveBy) result[static_cast<size_t>(at)]+=block.getSample(0,i);
                    }
                }
                return result;
            };
            const auto before=render(lane);
            expect(!core.splitAlternatePlaylistClipChecked(track->getID(),"main",cut));
            expect(!core.splitAlternatePlaylistClipChecked(track->getID(),lane,0));
            expect(!core.splitAlternatePlaylistClipChecked(track->getID(),lane,10)); // partial fade
            expect(!core.trimAlternatePlaylistClipChecked(track->getID(),"main",cut,2*cut));
            expect(!core.trimAlternatePlaylistClipChecked(track->getID(),lane,0,frames));
            expect(!core.trimAlternatePlaylistClipChecked(track->getID(),lane,10,frames));
            expect(!core.trimAlternatePlaylistClipChecked(track->getID(),lane,cut,frames+1));
            stopped=false;
            expect(!core.splitAlternatePlaylistClipChecked(track->getID(),lane,cut));
            expect(!core.trimAlternatePlaylistClipChecked(track->getID(),lane,cut,2*cut));
            expect(!core.moveAlternatePlaylistClipChecked(track->getID(),lane,id,0,moveBy));
            stopped=true;
            expect(!core.moveAlternatePlaylistClipChecked(track->getID(),lane,id,1,moveBy));
            expect(!core.moveAlternatePlaylistClipChecked(track->getID(),lane,id,0,-1));
            expect(!history.canUndo());
            expect(!core.moveAlternatePlaylistClipToLaneChecked(track->getID(),lane,"main",id,0,0));
            expect(!core.moveAlternatePlaylistClipToLaneChecked(track->getID(),lane,"missing",id,0,0));
            if(edit>=5)
            {
                auto* obstacle=clips.createAudioClip("Destination collision",juce::File());
                if(!obstacle){expect(false);return;}
                obstacle->setTrackID(track->getID());obstacle->setPlaylistId(destinationLane);
                obstacle->setStartPosition(displacement);obstacle->setLength(20);
                const auto obstacleId=obstacle->getID();
                expect(!core.moveAlternatePlaylistClipToLaneChecked(track->getID(),lane,destinationLane,id,0,displacement));
                expect(!history.canUndo());
                expect(clips.deleteClip(obstacleId));
            }
            const bool applied=edit>=5
                ? core.moveAlternatePlaylistClipToLaneChecked(track->getID(),lane,destinationLane,id,0,displacement)
                : edit==4
                ? core.moveAlternatePlaylistClipChecked(track->getID(),lane,id,0,moveBy)
                : edit==0 ? core.splitAlternatePlaylistClipChecked(track->getID(),lane,cut)
                : core.trimAlternatePlaylistClipChecked(track->getID(),lane,keepFirst,keepLast);
            expect(applied);
            if(!applied)continue;
            expect(clips.getClipsOnTrack(track->getID()).size()==(edit==0?2:1));
            if(edit>=4)
            {
                expect(clips.getClip(id)==clip);
                expect(clip->getStartPosition()==displacement);
                expect(clip->getPlaylistId()==(edit>=5?destinationLane:lane));
                auto* obstacle=clips.createAudioClip("Late recording",juce::File());
                if(obstacle)
                {
                    obstacle->setTrackID(track->getID());obstacle->setPlaylistId(lane);obstacle->setLength(20);
                    const auto obstacleId=obstacle->getID();
                    expect(!history.undo());
                    expect(clips.deleteClip(obstacleId));
                }
                else expect(false);
            }
            const auto after=clips.getState().createCopy();
            for(int cycle=0;cycle<8;++cycle)
            {
                const auto current=render(edit>=5?destinationLane:lane);
                if(edit>=5)for(float sample:render(lane))expectEquals(sample,0.f);
                for(int i=0;i<frames+moveBy;++i)
                    expectEquals(current[size_t(i)],edit>=4
                        ? (i>=displacement?before[size_t(i-displacement)]:0.0f)
                        : (i>=keepFirst && i<keepLast?before[size_t(i)]:0.0f));
                if(!history.undo()){expect(false);break;}
                expect(clips.getClip(id)!=nullptr && clips.getClip(id)->getState().isEquivalentTo(original));
                expect(!history.canUndo());
                if(!history.redo()){expect(false);break;}
                expect(clips.getState().isEquivalentTo(after));
            }
        }
    }
};
static PlaylistAlternateSplitTests playlistAlternateSplitTests;

class PlaylistNewDestinationWorkflowTests final : public juce::UnitTest
{
public:
    PlaylistNewDestinationWorkflowTests():juce::UnitTest("playlist.transfer.destination.history.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        for (bool reversed : {false,true}) for (int stride : {1,2})
            for (int mode : {1,2}) for(bool move : {false,true}) for(bool ownTarget : {false,true})
        {
            beginTest("Checked move retains exact source/target PCM, fades and history; reverse="
                +juce::String(reversed?1:0)+" stride="+juce::String(stride)+" mode="+juce::String(mode)
                +" move="+juce::String(move?1:0)+" ownTarget="+juce::String(ownTarget?1:0));
            DAW::TrackManager tracks;
            DAW::ClipManager clips;
            DAW::AudioFileManager files;
            DAW::AutomationManagerCore automation;
            DAW::ClipRegionPluginCore fx;
            juce::AudioPluginFormatManager formats;
            fx.prepare(48000,128);
            ArrangementEditor::ArrangementViewCore core;
            core.setAudioEngineBridge(&clips,&files,&tracks,48000,&fx,&formats);
            core.setAutomationManager(&automation);
            bool stopped=true;
            core.glueTransportStopped=[&] {return stopped;};
            core.glueHasVocalTuneState=[](const DAW::ClipID&) {return false;};
            core.glueProjectFile=[] {return juce::File();};
            auto& history=DAW::CommandManager::getInstance();
            history.clearHistory();
            struct Clear { ~Clear(){DAW::CommandManager::getInstance().clearHistory();} } clear;
            auto* track=tracks.createTrack("Vocal move");
            if(!track){expect(false);return;}
            const auto lane=track->createPlaylist();
            track->showPlaylistAsMain("main");
            const juce::String oldTarget=ownTarget?lane:juce::String("main");
            track->setTargetPlaylist(oldTarget);
            const auto beforePlaylists=track->getPlaylistState();
            auto seed=[&](const juce::String& playlist,float value)
            {
                auto* clip=clips.createAudioClip("Phrase",juce::File());
                if(!clip) return DAW::ClipID();
                clip->setTrackID(track->getID());
                clip->setPlaylistId(playlist);
                clip->setLength(200);
                clip->setSourceOffset(0);
                clip->setSourceStartSample(0);
                clip->setSourceEndSample(200*stride);
                clip->setReversed(reversed);
                clip->setFadeInLength(20);
                clip->setFadeOutLength(20);
                auto pcm=std::make_shared<DAW::AudioFileManager::CachedAudio>();
                pcm->sampleRate=48000*stride;
                pcm->buffer.setSize(1,200*stride);
                for(int i=0;i<200*stride;++i)pcm->buffer.setSample(0,i,value+float(i%37)/1000.f);
                files.shareSnapshotForClip(pcm,clip->getID());
                return clip->getID();
            };
            const auto sourceId=seed(lane,0.2f),targetId=seed("main",-0.2f);
            if(sourceId.isEmpty()||targetId.isEmpty()){expect(false);return;}
            const auto originalSource=clips.getClip(sourceId)->getState().createCopy();
            const auto originalTarget=clips.getClip(targetId)->getState().createCopy();
            auto render=[&](const juce::String& playlist)
            {
                std::vector<float> output(200,0);
                for(auto* item:clips.getClipsOnTrack(track->getID()))
                {
                    auto* audio=dynamic_cast<DAW::AudioClip*>(item);
                    if(!audio || audio->getPlaylistId()!=playlist)continue;
                    ArrangementEditor::GlueRender::StaticClipDsp dsp;
                    const auto count=int(audio->getLength());
                    juce::AudioBuffer<float> block(2,count);
                    if(!dsp.prepare(*audio,files.getCachedAudioSnapshot(audio->getID()),48000,audio->getGain())
                        || !dsp.renderNext(block,count)) {expect(false);continue;}
                    for(int i=0;i<count;++i)
                    {
                        const int at=int(audio->getStartPosition())+i;
                        if(at>=0 && at<200)output[size_t(at)]+=block.getSample(0,i);
                    }
                }
                return output;
            };
            const auto beforeSource=render(lane),beforeTarget=render("main");
            const auto duplicateBase=render(oldTarget);
            stopped=false;
            expect(!core.transferPlaylistRangeChecked(track->getID(),lane,oldTarget,50,100,move,mode));
            expect(!history.canUndo());
            stopped=true;
            expect(!core.transferPlaylistRangeChecked(track->getID(),lane,oldTarget,50,100,move,3));
            expect(!core.transferPlaylistRangeChecked(track->getID(),lane,"missing-destination",50,100,move,2));
            auto* unsupported=dynamic_cast<DAW::AudioClip*>(clips.getClip(sourceId));
            if(unsupported)unsupported->setTimeStretch(2.0f);
            expect(!core.transferPlaylistRangeChecked(track->getID(),lane,oldTarget,50,100,move,mode));
            expect(track->getPlaylistState().isEquivalentTo(beforePlaylists));
            expect(!history.canUndo());
            if(unsupported)unsupported->setTimeStretch(1.0f);
            expect(core.transferPlaylistRangeChecked(track->getID(),lane,oldTarget,50,100,move,mode));
            const auto destination=track->getMainPlaylistId();
            expect(destination!="main" && destination!=lane);
            const auto afterPlaylists=track->getPlaylistState();
            const auto applied=clips.getState().createCopy();
            for(int cycle=0;cycle<8;++cycle)
            {
                const auto movedSource=render(lane),movedTarget=render(destination),retainedMain=render("main");
                for(int i=0;i<200;++i)
                {
                    expectEquals(movedSource[size_t(i)],move&&i>=50&&i<100?0.0f:beforeSource[size_t(i)]);
                    expectEquals(retainedMain[size_t(i)],beforeTarget[size_t(i)]);
                    expectEquals(movedTarget[size_t(i)],i>=50&&i<100?beforeSource[size_t(i)]:(mode==2?duplicateBase[size_t(i)]:0.0f));
                }
                expectEquals(track->getMainPlaylistId(),destination);
                expectEquals(track->getTargetPlaylistId(),destination);
                expect(history.undo());
                expect(track->getPlaylistState().isEquivalentTo(beforePlaylists));
                auto* source=clips.getClip(sourceId);
                auto* target=clips.getClip(targetId);
                expect(source && target);
                if(source)expect(source->getState().isEquivalentTo(originalSource));
                if(target)expect(target->getState().isEquivalentTo(originalTarget));
                expect(!history.canUndo()); // The entire move is one command.
                expect(history.redo());
                expect(track->getPlaylistState().isEquivalentTo(afterPlaylists));
                expect(clips.getState().isEquivalentTo(applied)); // Stable fragment IDs across redo.
            }
            // Navigation is not a structural edit and must not strand the
            // preceding transfer in history. Both changed roles survive.
            const juce::String manualTarget=ownTarget?juce::String("main"):lane;
            expect(track->showPlaylistAsMain(lane));
            expect(track->setTargetPlaylist(manualTarget));
            expect(track->soloPlaylistLane(lane));
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(tracks,clips);
            for(int cycle=0;cycle<4;++cycle)
            {
                expect(history.undo());
                expectEquals(track->getMainPlaylistId(),lane);
                expectEquals(track->getTargetPlaylistId(),manualTarget);
                expectEquals(track->getAuditionPlaylistId(),lane);
                auto* restoredSource=clips.getClip(sourceId);
                expect(restoredSource!=nullptr);
                if(restoredSource) expect(restoredSource->getState().isEquivalentTo(originalSource));
                expect(history.redo());
                expectEquals(track->getMainPlaylistId(),lane);
                expectEquals(track->getTargetPlaylistId(),manualTarget);
                expectEquals(track->getAuditionPlaylistId(),lane);
                expect(clips.getState().isEquivalentTo(applied));
            }
            // Removing the currently auditioned new lane restores a valid
            // audible state, never an orphaned playlist UUID.
            expect(track->soloPlaylistLane(destination));
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(tracks,clips);
            expect(history.undo());
            expect(track->getAuditionPlaylistId().isEmpty());
            expect(history.redo());
            expect(track->getAuditionPlaylistId().isEmpty());
            // Structural metadata still rejects stale history without damage.
            const auto originalName=track->getPlaylists().back().name;
            expect(track->renamePlaylist(destination,"External rename"));
            const auto stale=track->getPlaylistState();
            expect(!history.undo());
            expect(track->getPlaylistState().isEquivalentTo(stale));
            expect(clips.getState().isEquivalentTo(applied));
            expect(track->renamePlaylist(destination,originalName));
            const auto lateId=seed(destination,0.4f);
            auto* late=clips.getClip(lateId);
            if(late){late->setStartPosition(60);late->setLength(20);}
            expect(!history.undo()); // Never overwrite a recording added in the cut range.
            expect(clips.deleteClip(lateId));
            files.unloadClip(lateId);
            expect(history.undo());
            expect(clips.getClip(sourceId)!=nullptr && clips.getClip(targetId)!=nullptr);
        }
    }
};
static PlaylistNewDestinationWorkflowTests playlistNewDestinationWorkflowTests;

class PlaylistCreateRoleHistoryTests final : public juce::UnitTest
{
public:
    PlaylistCreateRoleHistoryTests():juce::UnitTest("playlist.create.role.history.v1","APEX.Arrangement") {}
    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        for(bool duplicate : {false,true}) for(bool auditionBefore : {false,true})
        {
            beginTest("New/Duplicate history follows surviving role changes; duplicate="
                +juce::String(duplicate?1:0)+" auditionBefore="+juce::String(auditionBefore?1:0));
            DAW::TrackManager tracks;
            DAW::ClipManager clips;
            DAW::AudioFileManager files;
            ArrangementEditor::ArrangementViewCore core;
            core.setAudioEngineBridge(&clips,&files,&tracks,48000);
            bool stopped=true;
            core.glueTransportStopped=[&] {return stopped;};
            core.glueProjectFile=[] {return juce::File();};
            auto& history=DAW::CommandManager::getInstance();
            history.clearHistory();
            struct Clear {~Clear(){DAW::CommandManager::getInstance().clearHistory();}} clear;
            auto* track=tracks.createTrack("Role navigation");
            if(!track){expect(false);continue;}
            const auto laneA=track->createPlaylist(),laneB=track->createPlaylist();
            track->showPlaylistAsMain("main"); track->setTargetPlaylist("main");
            if(auditionBefore) track->soloPlaylistLane(laneA);
            const auto before=track->getPlaylistState();
            int notifications=0;
            uint64_t revision=0;
            bool applied=false;
            core.onPlaylistEditCommitted=[&](const DAW::TrackID& id,uint64_t next,bool forward)
            {
                expect(id==track->getID());
                expect(next==revision+1);
                expect(next==core.playlistEditRevision());
                revision=next;applied=forward;++notifications;
            };
            expect(core.createPlaylistChecked(track->getID(),duplicate?laneA:juce::String()));
            expectEquals(notifications,1);expect(applied);
            const auto created=track->getMainPlaylistId();
            expect(created!="main" && created!=laneA && created!=laneB);
            expect(track->getAuditionPlaylistId().isEmpty());
            // With no later navigation, command-owned role/audition changes
            // retain the existing exact snapshot Undo/Redo behavior.
            expect(history.undo());
            expectEquals(notifications,2);expect(!applied);
            expect(track->getPlaylistState().isEquivalentTo(before));
            expectEquals(track->getAuditionPlaylistId(),auditionBefore?laneA:juce::String());
            expect(history.redo());
            expectEquals(notifications,3);expect(applied);
            expectEquals(track->getMainPlaylistId(),created);
            expect(track->showPlaylistAsMain(laneA));
            expect(track->setTargetPlaylist(laneB));
            expect(track->soloPlaylistLane(laneB));
            stopped=false;
            expect(!history.undo()); // Still no structural edit during playback.
            expectEquals(notifications,3);
            stopped=true;
            for(int cycle=0;cycle<8;++cycle)
            {
                expect(history.undo());
                expectEquals(notifications,4+2*cycle);expect(!applied);
                expectEquals(static_cast<int>(track->getPlaylists().size()),3);
                expectEquals(track->getMainPlaylistId(),laneA);
                expectEquals(track->getTargetPlaylistId(),laneB);
                expectEquals(track->getAuditionPlaylistId(),laneB);
                expect(history.redo());
                expectEquals(notifications,5+2*cycle);expect(applied);
                expectEquals(static_cast<int>(track->getPlaylists().size()),4);
                expectEquals(track->getMainPlaylistId(),laneA);
                expectEquals(track->getTargetPlaylistId(),laneB);
                expectEquals(track->getAuditionPlaylistId(),laneB);
            }
        }
    }
};
static PlaylistCreateRoleHistoryTests playlistCreateRoleHistoryTests;
}
