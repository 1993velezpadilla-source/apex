#include <JuceHeader.h>
#include "../../../Source/UICore/TrackPlaylistPanel.h"

namespace
{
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
        DAW::AudioFileManager::rebuildWaveformOverview(*pcm);
        files.shareSnapshotForClip(pcm,clip->getID());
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
        expectEquals(forward.getPixelAt(500,50).getARGB(),juce::uint32(0xff315977));
        expectEquals(forward.getPixelAt(570,50).getARGB(),juce::uint32(0xff0e111c));
        clip->setReversed(true);
        const auto reverse=render();
        expectEquals(peaks(reverse,181),0);
        expect(peaks(reverse,539)>0);
    }
};
static PlaylistWorkflowTests playlistWorkflowTests;
}
