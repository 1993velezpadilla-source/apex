#include <JuceHeader.h>
#include "ResearchMonitorCore.h"
#include <memory>

namespace {
using apex::v3::native::Processor;
using apex::v3::native::Monitor;

class Panel final : public juce::Component, private juce::Timer {
public:
    Panel(){
        addAndMakeVisible(audioTab);audioTab.setButtonText("SET");audioTab.setTitle("Audio settings");audioTab.setTooltip("Audio settings");
        audioTab.onClick=[this]{if(showAudio&&!ensureEditor())return;showAudio=!showAudio;resized();};
        addAndMakeVisible(stopButton);stopButton.setButtonText("MUTE");stopButton.setTitle("Stop / mute monitor");
        for(auto* button:{&audioTab,&stopButton}){
            button->setColour(juce::TextButton::buttonColourId,juce::Colour(0xff111522));
            button->setColour(juce::TextButton::textColourOffId,juce::Colour(0xffa6adbc));
        }
        stopButton.onClick=[this]{
            // Power is effect bypass only. Never navigate, request permission,
            // stop the callback, or open a device from this control.
            if(!listening||!monitor||!monitor->isArmed())return;
            monitor->setEffectEnabled(!monitor->isEffectEnabled());
            updateButtons();
        };
        addAndMakeVisible(status);status.setJustificationType(juce::Justification::centredLeft);
        status.setText("Muted - configure audio.",juce::dontSendNotification);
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
        start.onClick=[this]{if(listening)stop();else startListening();};

        showAudio=!ensureEditor();updateButtons();setSize(360,700);startTimerHz(5);
    }
    ~Panel() override{
        stopTimer();foreground=false;
        if(monitor)monitor->disarm();
        if(listening&&devices&&monitor)devices->removeAudioCallback(monitor.get());
        if(devices)devices->closeAudioDevice();
        view.setViewedComponent(nullptr,false);
    }
    void suspend(){
        foreground=false;stop();
        configured=false;selector.reset();
        if(devices)devices->closeAudioDevice();
        headphones.setToggleState(false,juce::dontSendNotification);
        updateButtons();
        status.setText("Muted - app suspended. Configure again.",juce::dontSendNotification);
    }
    void resume(){foreground=true;updateButtons();}
    void paint(juce::Graphics& g) override{g.fillAll(juce::Colour(0xff05070c));}
    void resized() override{
        auto b=safeBounds().reduced(4);
        lastSafe=safeBounds();
        // No permanent footer on the tuning surface. Emergency mute remains
        // The power switch stays visible whether monitoring is on or off.
        if(auto* ui=dynamic_cast<apex::v3::native::ResearchEditor*>(editor.get()))
            if(showAudio)ui->dismissChoiceMenu();
        status.setVisible(showAudio);
        if(showAudio){
            auto toolbar=b.removeFromTop(44);
            audioTab.setBounds(toolbar.removeFromRight(60));
            stopButton.setBounds(toolbar.removeFromLeft(70));
            status.setBounds(b.removeFromBottom(36));
        }else{
            const int contentW=std::min(b.getWidth(),std::max(300,b.getHeight()*19/10));
            b=b.withSizeKeepingCentre(contentW,b.getHeight());
            // Position the actions after the editor computes its actual frame.
        }
        view.setBounds(b);
        view.setScrollBarsShown(showAudio,false);
        const int width=std::max(1,b.getWidth()-(showAudio?view.getScrollBarThickness():0));
        if(showAudio){
            if(view.getViewedComponent()!=&audioPage)view.setViewedComponent(&audioPage,false);
            audioPage.setSize(width,std::max(580,b.getHeight()));
            auto a=audioPage.getLocalBounds().reduced(8);
            warning.setBounds(a.removeFromTop(76));
            configure.setBounds(a.removeFromTop(44).reduced(1,2));
            headphones.setBounds(a.removeFromTop(44));
            start.setBounds(a.removeFromTop(44).reduced(1,2));
            if(selector)selector->setBounds(a.reduced(1));
        }else if(editor){
            if(view.getViewedComponent()!=editor.get())view.setViewedComponent(editor.get(),false);
            editor->setSize(width,std::max(1,b.getHeight()));
            view.setViewPosition(0,0);
            if(auto* ui=dynamic_cast<apex::v3::native::ResearchEditor*>(editor.get())){
                const auto frame=getLocalArea(ui,ui->panelBounds());
                audioTab.setBounds(ui->monitorHeaderBounds(frame,true));
                stopButton.setBounds(ui->monitorHeaderBounds(frame,false));
            }
        }
        audioTab.setButtonText(showAudio?"BACK":juce::String::fromUTF8("\xe2\x9a\x99"));
        audioTab.setTitle(showAudio?"Back to Live Tune":"Audio settings");
        audioTab.setTooltip(showAudio?"Back to Live Tune":"Audio settings");
        audioTab.toFront(false);stopButton.toFront(false);
    }
private:
    std::unique_ptr<Processor> processor;
    std::unique_ptr<juce::AudioDeviceManager> devices;
    std::unique_ptr<Monitor> monitor;
    std::unique_ptr<juce::AudioDeviceSelectorComponent> selector;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    juce::Component audioPage;
    juce::Viewport view;
    juce::Label warning,status;
    apex::v3::native::MonitorHeaderButton audioTab{true},stopButton{false};
    juce::TextButton configure,start;
    juce::ToggleButton headphones;
    bool showAudio=true,foreground=true,configured=false,listening=false,permissionPending=false;
    juce::Rectangle<int> lastSafe;
    juce::Rectangle<int> safeBounds() const {
        auto local=getLocalBounds();
        if(getPeer())if(auto* display=juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds())){
            // Insets are relative to totalArea, not the already reduced userArea.
            auto safe=display->userArea.getIntersection(display->safeAreaInsets.subtractedFrom(display->totalArea));
            const auto origin=getScreenBounds().getPosition();
            local=local.getIntersection(safe.translated(-origin.x,-origin.y));
        }
        return local;
    }
    void updateButtons(){
        configure.setEnabled(foreground&&!configured&&!permissionPending);
        start.setButtonText(listening?"STOP MONITOR":"START WET MONITOR");
        start.setEnabled(listening||(foreground&&configured&&headphones.getToggleState()));
        stopButton.setVisible(true);stopButton.setEnabled(foreground&&listening&&monitor&&monitor->isArmed());
        stopButton.setMonitorPowerState(listening&&monitor&&monitor->isArmed()&&monitor->isEffectEnabled());
        if(selector)selector->setEnabled(foreground&&configured&&!listening);
    }
    // First visible screen is UI-only; no device enumeration at startup.
    bool ensureEditor(){
        if(editor)return true;
        processor=std::make_unique<Processor>();
        monitor=std::make_unique<Monitor>(*processor);
        editor.reset(processor->createEditor());
        if(!editor){monitor.reset();processor.reset();return false;}
        editor->setResizable(false,false);
        return true;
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
        if(!devices)devices=std::make_unique<juce::AudioDeviceManager>();
        const auto error=devices->initialise(1,2,nullptr,true);
        if(error.isNotEmpty()){
            devices->closeAudioDevice();
            status.setText(error,juce::dontSendNotification);
            configured=false;updateButtons();return;
        }
        selector=std::make_unique<juce::AudioDeviceSelectorComponent>(*devices,1,1,1,2,false,false,true,false);
        audioPage.addAndMakeVisible(*selector);
        configured=true;updateButtons();resized();
        status.setText("Confirm headphones; select rate / buffer.",juce::dontSendNotification);
    }
    void startListening(){
        if(!foreground||!configured||listening||!headphones.getToggleState())return;
        if(!devices||!ensureEditor())return;
        auto* d=devices->getCurrentAudioDevice();
        if(!d||d->getActiveInputChannels().countNumberOfSetBits()<1||
               d->getActiveOutputChannels().countNumberOfSetBits()<1){
            status.setText("No duplex audio device.",juce::dontSendNotification);return;
        }
        devices->addAudioCallback(monitor.get());
        if(!monitor->arm()){
            devices->removeAudioCallback(monitor.get());
            status.setText("Cannot arm. Use 8–96 kHz.",juce::dontSendNotification);return;
        }
        listening=true;updateButtons();
        status.setText("Live | 100% wet | "+juce::String(d->getCurrentSampleRate(),0)+" Hz / "+juce::String(d->getCurrentBufferSizeSamples()),juce::dontSendNotification);
        showAudio=false;resized();
    }
    void stop(){
        if(monitor)monitor->disarm();
        if(listening){devices->removeAudioCallback(monitor.get());listening=false;}
        status.setText("Muted - monitoring stopped.",juce::dontSendNotification);
        updateButtons();
    }
    void timerCallback() override{
        if(safeBounds()!=lastSafe)resized();
        if(listening&&(!monitor||!monitor->isArmed())){
            stop();headphones.setToggleState(false,juce::dontSendNotification);
            updateButtons();
            status.setText("Device interrupted. Restart manually.",juce::dontSendNotification);
        }
    }
};

class App final : public juce::JUCEApplication {
    class Window final : public juce::DocumentWindow {
    public:
        Window():juce::DocumentWindow("APEX Live Tune V3 Research",juce::Colour(0xff05070c),0){
            setContentOwned(new Panel(),true);
            setUsingNativeTitleBar(true);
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
    void systemRequestedQuit() override{quit();}
    void shutdown() override{window.reset();}
    void suspended() override{if(window&&window->panel())window->panel()->suspend();}
    void resumed() override{if(window&&window->panel())window->panel()->resume();}
};
}
START_JUCE_APPLICATION(App)
