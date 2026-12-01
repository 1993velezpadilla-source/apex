#include <JuceHeader.h>
#include "ResearchMonitorCore.h"
#include <memory>

namespace {
using apex::v3::native::Processor;
using apex::v3::native::Monitor;

class Panel final : public juce::Component, private juce::Timer {
public:
    Panel():processor(std::make_unique<Processor>()),monitor(*processor),
        selector(devices,1,1,1,2,false,false,true,false),
        editor(processor->createEditor()){
        editor->setResizable(false,false);
        addAndMakeVisible(tuneTab);tuneTab.setButtonText("LIVE TUNE");
        addAndMakeVisible(audioTab);audioTab.setButtonText("AUDIO");
        tuneTab.onClick=[this]{showAudio=false;resized();};
        audioTab.onClick=[this]{showAudio=true;resized();};
        addAndMakeVisible(stopButton);stopButton.setButtonText("STOP / MUTE");
        stopButton.onClick=[this]{stop();};
        addAndMakeVisible(status);status.setJustificationType(juce::Justification::centredLeft);
        status.setText("MUTED — configure audio first.",juce::dontSendNotification);
        addAndMakeVisible(view);
        view.setScrollBarsShown(true,true);
        addAndMakeVisible(audioPage);
        audioPage.addAndMakeVisible(warning);
        warning.setText("Research only. Use wired headphones at low volume. Disable hardware direct monitoring. No recording or saving.",juce::dontSendNotification);
        warning.setJustificationType(juce::Justification::topLeft);
        warning.setColour(juce::Label::textColourId,juce::Colour::fromRGB(255,187,103));
        audioPage.addAndMakeVisible(configure);
        configure.setButtonText("Enable microphone / configure");
        configure.onClick=[this]{requestAudio();};
        audioPage.addAndMakeVisible(headphones);
        headphones.setButtonText("Headphones on; direct monitor off");
        headphones.onClick=[this]{if(!headphones.getToggleState())stop();updateButtons();};
        audioPage.addAndMakeVisible(start);
        start.setButtonText("START WET MONITOR");
        start.onClick=[this]{startListening();};
        audioPage.addAndMakeVisible(selector);
        selector.setEnabled(false);
        updateButtons();setSize(360,700);startTimerHz(5);
    }
    ~Panel() override{
        stopTimer();foreground=false;monitor.disarm();
        if(listening)devices.removeAudioCallback(&monitor);
        devices.closeAudioDevice();
        view.setViewedComponent(nullptr,false);
    }
    void suspend(){
        foreground=false;stop();
        configured=false;devices.closeAudioDevice();
        headphones.setToggleState(false,juce::dontSendNotification);
        updateButtons();
        status.setText("MUTED — app suspended. Configure again.",juce::dontSendNotification);
    }
    void resume(){foreground=true;updateButtons();}
    void paint(juce::Graphics& g) override{g.fillAll(juce::Colour::fromRGB(5,11,19));}
    void resized() override{
        auto b=getLocalBounds().reduced(6);
        auto top=b.removeFromTop(44);
        const int third=top.getWidth()/3;
        tuneTab.setBounds(top.removeFromLeft(third).reduced(2));
        audioTab.setBounds(top.removeFromLeft(third).reduced(2));
        stopButton.setBounds(top.reduced(2));
        status.setBounds(b.removeFromBottom(34));
        view.setBounds(b);
        const int width=std::max(320,b.getWidth()-view.getScrollBarThickness());
        if(showAudio){
            if(view.getViewedComponent()!=&audioPage)view.setViewedComponent(&audioPage,false);
            audioPage.setSize(width,std::max(580,b.getHeight()));
            auto a=audioPage.getLocalBounds().reduced(8);
            warning.setBounds(a.removeFromTop(76));
            configure.setBounds(a.removeFromTop(44).reduced(1,2));
            headphones.setBounds(a.removeFromTop(44));
            start.setBounds(a.removeFromTop(44).reduced(1,2));
            selector.setBounds(a.reduced(1));
        }else{
            if(view.getViewedComponent()!=editor.get())view.setViewedComponent(editor.get(),false);
            editor->setSize(width,std::max(460,b.getHeight()-2));
        }
        tuneTab.setToggleState(!showAudio,juce::dontSendNotification);
        audioTab.setToggleState(showAudio,juce::dontSendNotification);
    }
private:
    std::unique_ptr<Processor> processor;
    juce::AudioDeviceManager devices;
    Monitor monitor;
    juce::AudioDeviceSelectorComponent selector;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    juce::Component audioPage;
    juce::Viewport view;
    juce::Label warning,status;
    juce::TextButton tuneTab,audioTab,configure,start,stopButton;
    juce::ToggleButton headphones;
    bool showAudio=true,foreground=true,configured=false,listening=false,permissionPending=false;
    void updateButtons(){
        configure.setEnabled(foreground&&!configured&&!permissionPending);
        start.setEnabled(foreground&&configured&&!listening&&headphones.getToggleState());
        stopButton.setEnabled(listening);
        selector.setEnabled(foreground&&configured&&!listening);
    }
    void requestAudio(){
        if(!foreground||configured||permissionPending)return;
        using Permission=juce::RuntimePermissions;
        if(Permission::isRequired(Permission::recordAudio)&&!Permission::isGranted(Permission::recordAudio)){
            permissionPending=true;updateButtons();
            juce::Component::SafePointer<Panel> self(this);
            Permission::request(Permission::recordAudio,[self](bool granted){
                if(self==nullptr)return;
                self->permissionPending=false;
                if(granted&&self->foreground)self->openDevice();
                else self->status.setText(granted?"Permission granted. Configure again.":"Microphone permission denied.",juce::dontSendNotification);
                self->updateButtons();
            });
        }else openDevice();
    }
    void openDevice(){
        if(!foreground)return;
        const auto error=devices.initialise(1,2,nullptr,true);
        if(error.isNotEmpty()){
            devices.closeAudioDevice();
            status.setText(error,juce::dontSendNotification);
            configured=false;updateButtons();return;
        }
        configured=true;updateButtons();
        status.setText("Confirm headphones; select rate / buffer.",juce::dontSendNotification);
    }
    void startListening(){
        if(!foreground||!configured||listening||!headphones.getToggleState())return;
        auto* d=devices.getCurrentAudioDevice();
        if(!d||d->getActiveInputChannels().countNumberOfSetBits()<1||
               d->getActiveOutputChannels().countNumberOfSetBits()<1){
            status.setText("No duplex audio device.",juce::dontSendNotification);return;
        }
        devices.addAudioCallback(&monitor);
        if(!monitor.arm()){
            devices.removeAudioCallback(&monitor);
            status.setText("Cannot arm. Use 8–96 kHz.",juce::dontSendNotification);return;
        }
        listening=true;updateButtons();
        status.setText("LIVE • 100% wet • "+juce::String(d->getCurrentSampleRate(),0)+" Hz / "+juce::String(d->getCurrentBufferSizeSamples()),juce::dontSendNotification);
        showAudio=false;resized();
    }
    void stop(){
        monitor.disarm();
        if(listening){devices.removeAudioCallback(&monitor);listening=false;}
        status.setText("MUTED — monitoring stopped.",juce::dontSendNotification);
        updateButtons();
    }
    void timerCallback() override{
        if(listening&&!monitor.isArmed()){
            stop();headphones.setToggleState(false,juce::dontSendNotification);
            updateButtons();
            status.setText("Device interrupted. Restart manually.",juce::dontSendNotification);
        }
    }
};

class App final : public juce::JUCEApplication {
    class Window final : public juce::DocumentWindow {
    public:
        Window():juce::DocumentWindow("APEX Live Tune V3 Research",juce::Colour::fromRGB(5,11,19),0){
            setContentOwned(new Panel(),true);
            setFullScreen(true);setVisible(true);
        }
        void closeButtonPressed() override{juce::JUCEApplication::getInstance()->systemRequestedQuit();}
        Panel* panel() const noexcept{return dynamic_cast<Panel*>(getContentComponent());}
    };
    std::unique_ptr<Window> window;
public:
    const juce::String getApplicationName() override{return "APEX Live Tune V3 Research";}
    const juce::String getApplicationVersion() override{return "0.3.0";}
    bool moreThanOneInstanceAllowed() override{return false;}
    void initialise(const juce::String&) override{window=std::make_unique<Window>();}
    void shutdown() override{window.reset();}
    void suspended() override{if(window&&window->panel())window->panel()->suspend();}
    void resumed() override{if(window&&window->panel())window->panel()->resume();}
};
}
START_JUCE_APPLICATION(App)
