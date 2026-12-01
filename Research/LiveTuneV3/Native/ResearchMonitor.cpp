#include <juce_audio_utils/juce_audio_utils.h>
#include "ApexLiveTuneV3ResearchProcessor.h"
#include <atomic>
#include <memory>

namespace {
using apex::v3::native::Processor;
class Monitor final : public juce::AudioIODeviceCallback {
public:
    explicit Monitor(Processor& processor):p(processor){}
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override{
        armed.store(false,std::memory_order_release);
        ready.store(false,std::memory_order_release);
        if(!device)return;
        const auto rate=device->getCurrentSampleRate();
        if(!std::isfinite(rate)||rate<8000||rate>96000)return;
        p.prepareToPlay(rate,std::max(1,device->getCurrentBufferSizeSamples()));
        ready.store(true,std::memory_order_release);
        gain=0;
        rampStep=.35f/float(std::max(1,int(std::round(rate*.010))));
    }
    void audioDeviceStopped() override{
        armed.store(false,std::memory_order_release);
        ready.store(false,std::memory_order_release);
        p.releaseResources();
    }
    bool arm() noexcept{
        if(!ready.load(std::memory_order_acquire))return false;
        armed.store(true,std::memory_order_release);
        return true;
    }
    void disarm() noexcept{armed.store(false,std::memory_order_release);}
    bool isArmed() const noexcept{return armed.load(std::memory_order_acquire);}
    void audioDeviceIOCallbackWithContext(const float* const* input,int inChannels,
        float* const* output,int outChannels,int n,const juce::AudioIODeviceCallbackContext&) override{
        if(n<=0)return;
        if(output)for(int c=0;c<outChannels;++c)if(output[c])std::fill_n(output[c],n,0.f);
        if(!isArmed()||!ready.load(std::memory_order_acquire)||!input||!output||outChannels<1)return;
        const float* mic=nullptr;
        for(int c=0;c<inChannels&&!mic;++c)mic=input[c];
        if(!mic)return;
        juce::ScopedNoDenormals noDenormals;
        for(int offset=0;offset<n;){
            const int count=std::min(256,n-offset);
            // Capacity allocated before callback registration; never grow.
            scratch.setSize(1,count,false,false,true);
            float* x=scratch.getWritePointer(0);
            for(int i=0;i<count;++i)x[i]=std::isfinite(mic[offset+i])?std::clamp(mic[offset+i],-1.f,1.f):0.f;
            p.processBlock(scratch,midi);
            for(int i=0;i<count;++i){
                gain=std::min(.35f,gain+rampStep);
                const float sample=std::isfinite(x[i])?std::clamp(x[i]*gain,-.35f,.35f):0.f;
                for(int c=0;c<outChannels;++c)if(output[c])output[c][offset+i]=sample;
            }
            offset+=count;
        }
    }
private:
    Processor& p;
    juce::AudioBuffer<float> scratch{1,256};
    juce::MidiBuffer midi;
    std::atomic<bool> ready{false},armed{false};
    float gain=0,rampStep=.001f;
};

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
        start.onClick=[this]{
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
        };
        addAndMakeVisible(stopButton);stopButton.setButtonText("Stop / mute");
        stopButton.onClick=[this]{stop();};
        addAndMakeVisible(status);status.setJustificationType(juce::Justification::topLeft);
        status.setText("MUTED. No audio device opened.",juce::dontSendNotification);
        updateButtons();setSize(880,600);startTimerHz(4);
    }
    ~Panel() override{stopTimer();monitor.disarm();if(listening)devices.removeAudioCallback(&monitor);devices.closeAudioDevice();}
    void paint(juce::Graphics& g) override{g.fillAll(juce::Colour::fromRGB(5,11,19));}
    void resized() override{
        auto b=getLocalBounds().reduced(12);
        auto left=b.removeFromLeft(420);
        editor->setBounds(left.withHeight(std::min(560,left.getHeight())));
        b.removeFromLeft(12);
        warning.setBounds(b.removeFromTop(64));
        configure.setBounds(b.removeFromTop(34));
        headphones.setBounds(b.removeFromTop(34));
        auto controls=b.removeFromTop(38);
        start.setBounds(controls.removeFromLeft(controls.getWidth()/2).reduced(2));
        stopButton.setBounds(controls.reduced(2));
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
    juce::TextButton configure,start,stopButton;
    juce::ToggleButton headphones;
    bool configured=false,listening=false;
    void updateButtons(){
        start.setEnabled(configured&&!listening&&headphones.getToggleState());
        stopButton.setEnabled(listening);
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
            const bool ok=!monitor.arm()&&std::all_of(output.begin(),output.end(),[](float x){return x==0.f;});
            setApplicationReturnValue(ok?0:2);quit();return;
        }
        window=std::make_unique<Window>();
    }
    void shutdown() override{window.reset();}
};
}
START_JUCE_APPLICATION(App)
