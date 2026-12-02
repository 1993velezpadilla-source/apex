#include <juce_audio_utils/juce_audio_utils.h>
#include "ResearchMonitorCore.h"
#include <atomic>
#include <memory>

namespace {
using apex::v3::native::Processor;
using apex::v3::native::Monitor;

class Panel final : public juce::Component,private juce::Timer {
public:
    Panel():processor(std::make_unique<Processor>()),monitor(*processor),
        selector(devices,1,1,1,2,false,false,true,false),
        editor(processor->createEditor()){
        editor->setResizable(false,false);
        addAndMakeVisible(*editor);
        addAndMakeVisible(selector);selector.setEnabled(false);
        addAndMakeVisible(warning);
        warning.setText("RESEARCH ONLY. Use headphones at low volume. Disable hardware direct monitoring. Audio is not recorded or saved.",juce::dontSendNotification);
        warning.setJustificationType(juce::Justification::topLeft);
        warning.setColour(juce::Label::textColourId,juce::Colour::fromRGB(255,187,103));
        addAndMakeVisible(configure);configure.setButtonText("Configure audio devices");
        configure.onClick=[this]{
            if(listening)return;
            const auto error=devices.initialise(1,2,nullptr,true);
            if(error.isNotEmpty()){status.setText(error,juce::dontSendNotification);return;}
            selector.setEnabled(true);configure.setEnabled(false);
            configured=true;updateButtons();
            status.setText("Choose input/output and buffer, then confirm headphones.",juce::dontSendNotification);
        };
        addAndMakeVisible(headphones);
        headphones.setButtonText("Headphones on; direct monitoring off");
        headphones.onClick=[this]{if(!headphones.getToggleState())stop();updateButtons();};
        addAndMakeVisible(start);start.setButtonText("Start wet monitor");
        start.onClick=[this]{if(listening)stop();else startListening();};
        addAndMakeVisible(stopButton);stopButton.setButtonText("Stop / mute");
        stopButton.onClick=[this]{
            if(!listening||!monitor.isArmed())return;
            monitor.setEffectEnabled(!monitor.isEffectEnabled());
            updateButtons();
        };
        addAndMakeVisible(status);status.setJustificationType(juce::Justification::topLeft);
        status.setText("MUTED. No audio device opened.",juce::dontSendNotification);
        addAndMakeVisible(audioSettings);audioSettings.setTitle("Audio settings");audioSettings.setTooltip("Audio settings");
        audioSettings.onClick=[this]{showAudio=!showAudio;resized();};
        updateButtons();setSize(880,600);startTimerHz(4);
    }
    ~Panel() override{stopTimer();monitor.disarm();if(listening)devices.removeAudioCallback(&monitor);devices.closeAudioDevice();}
    void paint(juce::Graphics& g) override{g.fillAll(juce::Colour::fromRGB(5,11,19));}
    void resized() override{
        auto b=getLocalBounds().reduced(12);
        if(showAudio)if(auto* ui=dynamic_cast<apex::v3::native::ResearchEditor*>(editor.get()))ui->dismissChoiceMenu();
        editor->setVisible(!showAudio);
        for(juce::Component* c:std::array<juce::Component*,5>{&warning,&configure,&headphones,&start,&selector})c->setVisible(showAudio);
        status.setVisible(showAudio);
        if(!showAudio){
            editor->setBounds(b);
            if(auto* ui=dynamic_cast<apex::v3::native::ResearchEditor*>(editor.get())){
                const auto frame=getLocalArea(ui,ui->panelBounds());
                audioSettings.setBounds(ui->monitorHeaderBounds(frame,true));
                stopButton.setBounds(ui->monitorHeaderBounds(frame,false));
            }
        }else{
            auto bar=b.removeFromTop(44);
            audioSettings.setBounds(bar.removeFromRight(70));
            stopButton.setBounds(bar.removeFromLeft(100));
        }
        audioSettings.setButtonText(showAudio?"BACK":juce::String::fromUTF8("\xe2\x9a\x99"));
        audioSettings.setTitle(showAudio?"Back to Live Tune":"Audio settings");
        audioSettings.toFront(false);stopButton.toFront(false);
        if(!showAudio)return;
        warning.setBounds(b.removeFromTop(64));
        configure.setBounds(b.removeFromTop(34));
        headphones.setBounds(b.removeFromTop(34));
        start.setBounds(b.removeFromTop(38).reduced(2));
        status.setBounds(b.removeFromBottom(64));
        selector.setBounds(b.reduced(2));
    }
private:
    std::unique_ptr<Processor> processor;
    juce::AudioDeviceManager devices;
    Monitor monitor;
    juce::AudioDeviceSelectorComponent selector;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    juce::Label warning,status;
    juce::TextButton configure,start;
    apex::v3::native::MonitorHeaderButton audioSettings{true},stopButton{false};
    juce::ToggleButton headphones;
    bool configured=false,listening=false,showAudio=false;
    void updateButtons(){
        start.setButtonText(listening?"Stop monitor":"Start wet monitor");
        start.setEnabled(listening||(configured&&headphones.getToggleState()));
        stopButton.setEnabled(listening&&monitor.isArmed());stopButton.setVisible(true);
        stopButton.setMonitorPowerState(listening&&monitor.isArmed()&&monitor.isEffectEnabled());
    }
    void startListening(){
            if(!configured||listening||!headphones.getToggleState())return;
            auto* d=devices.getCurrentAudioDevice();
            if(!d||d->getActiveInputChannels().countNumberOfSetBits()<1||
                d->getActiveOutputChannels().countNumberOfSetBits()<1){
                status.setText("Select a duplex audio device.",juce::dontSendNotification);return;
            }
            devices.addAudioCallback(&monitor);
            if(!monitor.arm()){
                devices.removeAudioCallback(&monitor);
                status.setText("Cannot arm monitor. Use 8–96 kHz.",juce::dontSendNotification);return;
            }
            listening=true;selector.setEnabled(false);updateButtons();
            status.setText("LIVE — 100% wet, 25 ms nominal DSP delay, conservative output gain.",juce::dontSendNotification);
            showAudio=false;resized();
    }
    void stop(){
        monitor.disarm();
        if(listening){devices.removeAudioCallback(&monitor);listening=false;}
        selector.setEnabled(configured);
        status.setText("MUTED. Monitoring stopped.",juce::dontSendNotification);
        updateButtons();
    }
    void timerCallback() override{
        if(listening&&!monitor.isArmed()){
            stop();
            headphones.setToggleState(false,juce::dontSendNotification);updateButtons();
            status.setText("Audio device interrupted. Confirm settings and restart explicitly.",juce::dontSendNotification);
        }
    }
};

class App final : public juce::JUCEApplication {
    class Window final : public juce::DocumentWindow {
    public:
        Window():juce::DocumentWindow("APEX Live Tune V3 — Research Monitor",
            juce::Colour::fromRGB(5,11,19),allButtons){
            setUsingNativeTitleBar(true);
            setContentOwned(new Panel(),true);
            setResizable(false,false);
            centreWithSize(getWidth(),getHeight());
            setVisible(true);
        }
        void closeButtonPressed() override{juce::JUCEApplication::getInstance()->systemRequestedQuit();}
    };
    std::unique_ptr<Window> window;
public:
    const juce::String getApplicationName() override{return "APEX Live Tune V3 Research Monitor";}
    const juce::String getApplicationVersion() override{return "0.3.0-research";}
    bool moreThanOneInstanceAllowed() override{return false;}
    void initialise(const juce::String& args) override{
        if(args.contains("--self-test")){
            // No device access in this path.
            auto p=std::make_unique<Processor>();
            Monitor monitor(*p);
            juce::AudioIODeviceCallbackContext context{};
            std::array<float,32> output;output.fill(1.f);
            float* channels[]={output.data()};
            monitor.audioDeviceIOCallbackWithContext(nullptr,0,channels,1,32,context);
            bool ok=!monitor.arm()&&std::all_of(output.begin(),output.end(),[](float x){return x==0.f;});
            // Exercise the production monitor callback without a real device.
            // Compare against an independent reference processor using the
            // exact same wet/bypass calls and startup gain envelope.
            for(double rate:{44100.,48000.,96000.}){
                auto reference=std::make_unique<Processor>();
                monitor.prepareStream(rate,127);reference->prepareToPlay(rate,127);
                ok=ok&&monitor.arm();
                juce::MidiBuffer midi;
                float gain=0.f;
                const float step=.35f/float(std::max(1,int(std::round(rate*.010))));
                for(int block=0;block<240;++block){
                    const bool wet=block<80||block>=160;
                    monitor.setEffectEnabled(wet);
                    ok=ok&&monitor.isArmed()&&monitor.isEffectEnabled()==wet;
                    std::array<float,127> in{},out{};
                    juce::AudioBuffer<float> expected(1,127);
                    for(int i=0;i<127;++i){
                        in[size_t(i)]=float(.3*std::sin(6.283185307179586*273.5*(block*127+i)/rate));
                        expected.setSample(0,i,in[size_t(i)]);
                    }
                    const float* inputs[]={in.data()};float* outputs[]={out.data()};
                    monitor.audioDeviceIOCallbackWithContext(inputs,1,outputs,1,127,context);
                    if(wet)reference->processBlock(expected,midi);else reference->processBlockBypassed(expected,midi);
                    for(int i=0;i<127;++i){
                        gain=std::min(.35f,gain+step);
                        const auto target=std::clamp(expected.getSample(0,i)*gain,-.35f,.35f);
                        ok=ok&&std::abs(out[size_t(i)]-target)<=1.e-7f;
                    }
                }
                monitor.disarm();
                output.fill(1.f);
                monitor.audioDeviceIOCallbackWithContext(nullptr,0,channels,1,32,context);
                ok=ok&&std::all_of(output.begin(),output.end(),[](float x){return x==0.f;});
                monitor.audioDeviceStopped();
            }
            setApplicationReturnValue(ok?0:2);quit();return;
        }
        window=std::make_unique<Window>();
    }
    void shutdown() override{window.reset();}
};
}
START_JUCE_APPLICATION(App)
