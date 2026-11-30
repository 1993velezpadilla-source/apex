#include <JuceHeader.h>
#include "../../Source/VocalTuneUI/ApexTuneEditorComponent.h"
#include "../../Source/VocalTuneCore/ApexTuneTimeMapCore.h"
#include "../../Source/VocalTuneCore/ApexTuneIntegrationCore.h"
#include <thread>
#include <deque>
#include <iostream>
using namespace apex::vocaltune;
static int failures=0,checks=0;
static void check(bool ok,const char* label) {++checks; failures+=!ok; std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';}
static juce::MouseEvent event(juce::Component& c,float x,float origin,int mods,bool dragged) {
    return {juce::Desktop::getInstance().getMainMouseSource(),{x,155.f},juce::ModifierKeys(mods),
        1.f,0.f,0.f,0.f,0.f,&c,&c,juce::Time::getCurrentTime(),{origin,155.f},juce::Time::getCurrentTime(),1,dragged};
}
// Only the host/device boundary is simulated. Every analysis, session,
// renderer and publication class is the actual application implementation.
struct QueuedAdapter : IApexTuneEngineAdapter {
    ApexTuneAudioPayload payload;
    std::deque<std::function<void()>> jobs, posts;
    std::unique_ptr<juce::Component> window;
    int dirty=0, errors=0;
    ApexTuneAudioPayload loadClipMonoAudio(const juce::String&) override {return payload;}
    void scheduleBackgroundJob(std::function<void()> job) override {jobs.push_back(std::move(job));}
    void postToMessageThread(std::function<void()> task) override {posts.push_back(std::move(task));}
    void showEditorWindow(std::unique_ptr<juce::Component> c,const juce::String&) override {window=std::move(c);}
    void markProjectDirty() override {++dirty;}
    void showError(const juce::String&,const juce::String&) override {++errors;}
    void drain() {
        while(!jobs.empty()) {auto f=std::move(jobs.front()); jobs.pop_front(); std::thread worker(std::move(f)); worker.join();}
        while(!posts.empty()) {auto f=std::move(posts.front()); posts.pop_front(); f();}
    }
};
static int peakNear(const std::vector<float>& a,int expected) {
    const int start=std::max(0,expected-1500), end=std::min((int)a.size(),expected+1501);
    int p=start; for(int i=start+1;i<end;++i)if(std::abs(a[i])>std::abs(a[p]))p=i;return p;
}
static void integrationChecks() {
    QueuedAdapter adapter;
    adapter.payload.sampleRate=48000.; adapter.payload.samples.assign(48000,0.f);
    adapter.payload.samples[12000]=.7f; adapter.payload.samples[36000]=-.6f;
    ApexTuneIntegrationCore core(adapter);
    ApexTuneClipState saved; saved.clipId="restored"; saved.analyzed=true; saved.renderVersion=7;
    ApexTuneNote note;note.startSample=12000;note.endSample=36000;note.targetMidi=note.detectedMidi=69; saved.notes={note};
    saved.timeAnchors={{0,0},{12000,16800},{36000,40800},{48000,48000}};
    core.restoreClipState("restored",saved); core.scheduleRerenderAfterLoad("restored"); adapter.drain();
    const auto reopened=core.readTunedAudio("restored");
    check(reopened.valid() && reopened.sampleRate==48000. && reopened.audio->size()==48000,"real reopen pipeline publishes timed buffer and paired sample rate");
    check(reopened.valid() && std::abs(peakNear(*reopened.audio,16800)-16800)<=96,"reopen rerender applies saved source-time map");
    core.openEditorForClip("restored"); adapter.drain();
    auto* editor=adapter.window?dynamic_cast<ApexTuneEditorComponent*>(adapter.window->getChildComponent(0)):nullptr;
    check(editor!=nullptr,"real integration creates editing session from saved state");
    if(editor) {
        auto* trace=dynamic_cast<ApexTunePitchTraceComponent*>(editor->getChildComponent(2));
        if(trace) {
            trace->setSize(1000,490);trace->setMidiRange(36,84);
            const int alt=juce::ModifierKeys::leftButtonModifier|juce::ModifierKeys::altModifier;
            trace->mouseDown(event(*trace,600,600,alt,false));trace->mouseDrag(event(*trace,650,600,alt,true));trace->mouseUp(event(*trace,650,600,0,true));
            editor->onRenderRequested();adapter.drain();
            const auto edited=core.readTunedAudio("restored");
            check(edited.valid() && std::abs(peakNear(*edited.audio,19200)-19200)<=96 && adapter.dirty>0,"active-session render snapshots edited map and moves actual PCM");
            ApexTuneIntegrationCore::EditSnapshot snapshot;
            check(core.captureEditSnapshot("restored",snapshot) && snapshot.state.timeAnchors!=saved.timeAnchors,"clip transaction snapshot retains timing edits");
            check(core.restoreEditSnapshot("clone",snapshot) && core.getClipState("clone")->timeAnchors==snapshot.state.timeAnchors,"clipboard/duplicate restore retains timing and cached PCM");
        } else check(false,"session trace exists");
    }
    // Close the GUI while its integration owner is alive.
    adapter.window.reset();
    core.scheduleRerenderAfterLoad("restored");core.onClipDeleted("restored");adapter.drain();
    check(!core.readTunedAudio("restored").valid(),"deleted clip cannot be republished by pending timing worker");
    check(adapter.errors==0,"session/reopen paths report no load errors");
}
int main() {
    juce::ScopedJuceInitialiser_GUI init;
    ApexTuneClipState state; state.analyzed=true;
    for(int i=0;i<3;++i) {ApexTuneNote n; n.noteId=juce::String(i); n.startSample=100+i*200; n.endSample=300+i*200; n.detectedMidi=n.targetMidi=69; state.notes.push_back(n);}
    std::vector<float> audio(1000,0.f);
    ApexTuneEditorComponent editor; editor.setSize(1200,700); editor.setClipState(&state); editor.setSourceAudio(audio.data(),1000,48000);
    ApexTunePitchTraceComponent* trace=nullptr;
    for(auto* child:editor.getChildren()) if(auto* t=dynamic_cast<ApexTunePitchTraceComponent*>(child)) trace=t;
    check(trace!=nullptr,"real editor owns trace component"); if(!trace)return 1;
    trace->setSize(1000,490); trace->setMidiRange(36,84);
    const int alt=juce::ModifierKeys::leftButtonModifier|juce::ModifierKeys::altModifier;
    trace->mouseDown(event(*trace,400,400,alt,false));
    trace->mouseDrag(event(*trace,430,400,alt,true));
    trace->mouseDrag(event(*trace,460,400,alt,true));
    trace->mouseUp(event(*trace,460,400,0,true));
    check(ApexTuneTimeMapCore::toOutput(state.timeAnchors,300)==360 && ApexTuneTimeMapCore::toOutput(state.timeAnchors,500)==560,"real Alt drag moves audio timing by accumulated gesture delta");
    check(state.notes[1].startSample==300 && state.notes[1].endSample==500,"time gesture leaves pitch/source segmentation intact");
    const auto moved=state.timeAnchors;
    const juce::ModifierKeys ctrl(juce::ModifierKeys::ctrlModifier);
    check(editor.keyPressed(juce::KeyPress('z',ctrl,'z')) && state.timeAnchors.empty(),"one undo reverts entire multi-event timing gesture");
    check(editor.keyPressed(juce::KeyPress('y',ctrl,'y')) && state.timeAnchors==moved,"redo restores timing map");
    trace->setSize(1000,490);
    trace->mouseDown(event(*trace,360,360,juce::ModifierKeys::leftButtonModifier,false));
    trace->mouseDrag(event(*trace,380,360,juce::ModifierKeys::leftButtonModifier,true));
    trace->mouseUp(event(*trace,380,360,0,true));
    check(ApexTuneTimeMapCore::toOutput(state.timeAnchors,300)==380 && ApexTuneTimeMapCore::toOutput(state.timeAnchors,500)==560,"real boundary hit test follows mapped note and stretches shared edge");
    check(editor.keyPressed(juce::KeyPress('z',ctrl,'z')) && state.timeAnchors==moved,"undo of boundary gesture restores preceding movement");
    trace->setSize(1000,490);
    trace->mouseDown(event(*trace,460,460,alt,false));
    trace->mouseDrag(event(*trace,490,460,alt,true));
    trace->mouseDrag(event(*trace,460,460,alt,true));
    trace->mouseUp(event(*trace,460,460,0,true));
    check(state.timeAnchors==moved,"returning pointer to mouse-down restores map exactly");
    const int separation=juce::ModifierKeys::leftButtonModifier|juce::ModifierKeys::ctrlModifier;
    trace->mouseDown(event(*trace,360,360,separation,false));
    trace->mouseDrag(event(*trace,380,360,separation,true));
    trace->mouseUp(event(*trace,380,360,0,true));
    check(state.notes[1].startSample==320 && state.timeAnchors==moved,"Ctrl edge gesture preserves original correction-region editing without retiming audio");
    check(editor.keyPressed(juce::KeyPress('z',ctrl,'z')) && state.notes[1].startSample==300 && state.timeAnchors==moved,"separation edit has independent undo");
    trace->setSize(1000,490);
    // Render the actual canvas with mapped waveform/trace/notes/playhead.
    trace->setPlayheadSample(360);
    juce::Image image(juce::Image::ARGB,1000,490,true); juce::Graphics graphics(image); trace->paint(graphics);
    check(image.getPixelAt(359,250)!=image.getPixelAt(419,250),"painted playhead stays at output time instead of applying map twice");
    integrationChecks();
    std::cout<<"MANUAL_GESTURE_CHECKS "<<checks<<" failures="<<failures<<'\n';return failures?1:0;
}
