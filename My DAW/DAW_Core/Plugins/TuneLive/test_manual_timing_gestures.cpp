#include <JuceHeader.h>
#include "../../Source/VocalTuneUI/ApexTuneEditorComponent.h"
#include "../../Source/VocalTuneCore/ApexTuneTimeMapCore.h"
#include <iostream>
using namespace apex::vocaltune;
static int failures=0,checks=0;
static void check(bool ok,const char* label) {++checks; failures+=!ok; std::cout<<(ok?"PASS ":"FAIL ")<<label<<'\n';}
static juce::MouseEvent event(juce::Component& c,float x,float origin,int mods,bool dragged) {
    return {juce::Desktop::getInstance().getMainMouseSource(),{x,155.f},juce::ModifierKeys(mods),
        1.f,0.f,0.f,0.f,0.f,&c,&c,juce::Time::getCurrentTime(),{origin,155.f},juce::Time::getCurrentTime(),1,dragged};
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
    check(editor.keyPressed(juce::KeyPress('z',ctrl,0)) && state.timeAnchors.empty(),"one undo reverts entire multi-event timing gesture");
    check(editor.keyPressed(juce::KeyPress('y',ctrl,0)) && state.timeAnchors==moved,"redo restores timing map");
    trace->setSize(1000,490);
    trace->mouseDown(event(*trace,360,360,juce::ModifierKeys::leftButtonModifier,false));
    trace->mouseDrag(event(*trace,380,360,juce::ModifierKeys::leftButtonModifier,true));
    trace->mouseUp(event(*trace,380,360,0,true));
    check(ApexTuneTimeMapCore::toOutput(state.timeAnchors,300)==380 && ApexTuneTimeMapCore::toOutput(state.timeAnchors,500)==560,"real boundary hit test follows mapped note and stretches shared edge");
    check(editor.keyPressed(juce::KeyPress('z',ctrl,0)) && state.timeAnchors==moved,"undo of boundary gesture restores preceding movement");
    trace->setSize(1000,490);
    trace->mouseDown(event(*trace,460,460,alt,false));
    trace->mouseDrag(event(*trace,490,460,alt,true));
    trace->mouseDrag(event(*trace,460,460,alt,true));
    trace->mouseUp(event(*trace,460,460,0,true));
    check(state.timeAnchors==moved,"returning pointer to mouse-down restores map exactly");
    // Render the actual canvas with mapped waveform/trace/notes/playhead.
    trace->setPlayheadSample(360);
    juce::Image image(juce::Image::ARGB,1000,490,true); juce::Graphics graphics(image); trace->paint(graphics);
    check(image.isValid(),"real mapped canvas paints successfully");
    std::cout<<"MANUAL_GESTURE_CHECKS "<<checks<<" failures="<<failures<<'\n';return failures?1:0;
}
