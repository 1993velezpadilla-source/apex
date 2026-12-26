#pragma once
#include <JuceHeader.h>
#include "../ProjectCore/ProjectDocumentIO.h"
#include "../UICore/ApexSelectionSheet.h"
#include "ConversionProgress.h"

namespace DAW {
class LinkAudioPanel final : public juce::Component, private juce::Timer {
public:
    LinkAudioPanel() {
        addAndMakeVisible(input);
        input.setPopupMenuEnabled(true);
        addAndMakeVisible(pasteButton);
        pasteButton.onClick = [this] { pasteLink(); };
        addAndMakeVisible(formatChoice);
        formatChoice.setName("Output format");
        for (const auto& item:LinkAudio::formats) formatChoice.addItem(item.label,int(item.format)+1);
        formatChoice.setSelectedId(1,juce::dontSendNotification);
        input.setTextToShowWhenEmpty("Paste a media link",juce::Colours::grey);
        for (auto* b:{&generate,&download,&add,&close}) addAndMakeVisible(b);
        addAndMakeVisible(status); addChildComponent(progress);
        status.setJustificationType(juce::Justification::centredLeft);
        close.onClick=[this]{ setVisible(false); };
        generate.onClick=[this]{ begin(); };
        download.onClick=[this]{ save(); };
        add.onClick=[this]{ if(onAdd && !saved.isEmpty()) onAdd(saved); };
        input.onTextChange=[this]{ stopTimer();source.reset();active.reset();saved={};status.setText({},juce::dontSendNotification);refresh(false); };
        formatChoice.onChange=input.onTextChange;
        refresh(false);
    }
    std::function<juce::String(const juce::String&, const juce::File&, LinkAudio::Format)> converter;
    std::function<void(juce::URL)> onAdd;
    void paint(juce::Graphics& g) override {
        g.setColour(juce::Colour(0xff191820));g.fillRoundedRectangle(getLocalBounds().toFloat(),10.f);
        g.setColour(juce::Colour(0xffeda7cc));g.setFont(20);
        g.drawText("Link Converter",16,6,getWidth()-65,34,juce::Justification::centredLeft);
    }
    void resized() override {
        auto r=getLocalBounds().reduced(12);
        close.setBounds(r.removeFromTop(28).removeFromRight(42));
        r.removeFromTop(10);
        auto link = r.removeFromTop(38);
        pasteButton.setBounds(link.removeFromRight(juce::jmin(72,link.getWidth()/3)));
        input.setBounds(link.withTrimmedRight(4));
        r.removeFromTop(4);
        formatChoice.setBounds(r.removeFromTop(38));
        auto buttons=r.removeFromBottom(42);
        const auto width=buttons.getWidth()/3;
        generate.setBounds(buttons.removeFromLeft(width).reduced(1,0));
        download.setBounds(buttons.removeFromLeft(width).reduced(1,0));add.setBounds(buttons.reduced(1,0));
        progress.setBounds(r.removeFromBottom(8));status.setBounds(r);
    }
private:
    struct Workspace {
        juce::File folder=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("apex-link-audio-"+juce::Uuid().toString());
        explicit Workspace(LinkAudio::Format selected):format(selected) {}
        LinkAudio::Format format;
        juce::File named;
        juce::File file() const {return named.existsAsFile()?named:LinkAudio::outputFile(folder,format);}
        bool nameOutput() {
            auto original=LinkAudio::outputFile(folder,format);
            if (!original.existsAsFile() || original.getSize()<=0) return false;
            auto title=LinkAudio::readMetadata(folder).getProperty("title","").toString();
            auto target=folder.getChildFile("export").getChildFile(LinkAudio::suggestedName(title,format));
            if (target.getParentDirectory().createDirectory().failed() || !original.moveFileTo(target)) return false;
            named=target;
            return true;
        }
        ~Workspace(){folder.deleteRecursively();}
    };
    void refresh(bool busy) {
        pasteButton.setEnabled(!busy);input.setEnabled(!busy);formatChoice.setEnabled(!busy);
        generate.setEnabled(!busy && input.getText().trim().isNotEmpty());
        download.setEnabled(!busy && source!=nullptr); add.setEnabled(!busy && !saved.isEmpty());
        progress.setVisible(busy || source!=nullptr);
    }
    void begin() {
        const auto link=input.getText().trim();
        const juce::URL url(link);
        if (!(url.getScheme().equalsIgnoreCase("https") || url.getScheme().equalsIgnoreCase("http")) || url.getDomain().isEmpty()) {
            status.setText("Enter a complete http or https link.",juce::dontSendNotification);return;
        }
        if (!converter) return;
        saved={};source.reset();refresh(true);
        status.setText(LinkAudio::readingLabel(0),juce::dontSendNotification);
        SafePointer<LinkAudioPanel> safe(this);
        auto task=std::make_shared<Workspace>(LinkAudio::Format(formatChoice.getSelectedId()-1));
        active=task; telemetry={}; readingCompleteUntil=0; readingStarted=juce::Time::getMillisecondCounterHiRes();
        nextTelemetry=0; progress.update(0,true,0); startTimerHz(30);
        workers.addJob([safe,task,link,convert=converter] {
            auto error=convert(link,task->folder,task->format);
            if (error.isEmpty() && !task->nameOutput()) error="The media did not produce an audio file.";
            juce::MessageManager::callAsync([safe,task,error] {
                if (!safe || safe->active!=task) return;
                if (error.isNotEmpty()) {
                    safe->stopTimer();
                    safe->active.reset();
                    safe->status.setText(error,juce::dontSendNotification);
                    safe->refresh(false);
                    return;
                }
                safe->source=task;
                safe->timerCallback();
            });
        });
    }
    void save() {
        if (!source) return;
        auto task=source;
       #if JUCE_IOS
        const auto initial=task->file();
       #else
        const auto initial=juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile(task->file().getFileName());
       #endif
        auto chooser=std::make_shared<juce::FileChooser>("Save audio file",initial,"*"+task->file().getFileExtension());
        SafePointer<LinkAudioPanel> safe(this);
        refresh(true);
        chooser->launchAsync(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles
                |juce::FileBrowserComponent::warnAboutOverwriting,[safe,chooser,task](const juce::FileChooser& dialog) {
            if (!safe) return;
            auto destination=dialog.getURLResult();
            if (destination.isEmpty()) {safe->refresh(false);return;}
            safe->status.setText("Saving audio...",juce::dontSendNotification);
            safe->workers.addJob([safe,task,destination] {
                juce::String error;
               #if JUCE_IOS
                // UIDocumentPicker exports the selected source before returning the destination.
                const bool ok=true;
               #else
                const bool ok=ProjectDocumentIO::publish(task->file(),destination,error);
               #endif
                juce::MessageManager::callAsync([safe,destination,error,ok]{
                    if (!safe) return;
                    if(ok) safe->saved=destination;
                    safe->status.setText(ok?"Audio file saved.":error,juce::dontSendNotification);
                    safe->refresh(false);
                });
            });
        });
    }
    UI::ApexChoiceBox formatChoice;
    void pasteLink()
    {
        if (!input.isEnabled()) return;
        auto text = juce::SystemClipboard::getTextFromClipboard().trim();
        if (text.isEmpty()) { status.setText("No link available to paste",juce::dontSendNotification); return; }
        input.setText(text,true);
        input.setCaretPosition(text.length());
    }
    juce::TextButton pasteButton{"Paste"};
    struct LinkField final : juce::TextEditor, private juce::Timer
    {
        void mouseDown(const juce::MouseEvent& e) override
        {
            juce::TextEditor::mouseDown(e);
            if (e.source.isTouch() && !e.mods.isPopupMenu()) startTimer(510);
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (e.getDistanceFromDragStart()>7) stopTimer();
            juce::TextEditor::mouseDrag(e);
        }
        void mouseUp(const juce::MouseEvent& e) override
        {
            stopTimer();
            juce::TextEditor::mouseUp(e);
        }
        void timerCallback() override
        {
            stopTimer();
            if (!isShowing() || !isEnabled()) return;
            juce::PopupMenu options;
            options.addItem(1,"Paste");
            juce::Component::SafePointer<LinkField> safe(this);
            options.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe](int choice)
            {
                if (safe && choice==1)
                    if (auto* panel=safe->findParentComponentOfClass<LinkAudioPanel>()) panel->pasteLink();
            });
        }
    };
    LinkField input;juce::Label status;
    juce::TextButton generate{"Generate"},download{"Download"},add{"Add to project"},close{"X"};
    void timerCallback() override {
        if (!active) return;
        // Animation and file telemetry have independent refresh rates.
        const auto elapsed=(juce::Time::getMillisecondCounterHiRes()-readingStarted)/1000.;
        if (!source && elapsed>=nextTelemetry) {
            telemetry.update(active->folder);
            nextTelemetry=elapsed+(telemetry.reading ? 0.12 : 0.25);
        }
        if (!source && telemetry.reading) {
            progress.update(0,true,elapsed);
            status.setText(telemetry.status,juce::dontSendNotification);
            return;
        }
        // Let the completed reading stage be visible even on fast links.
        // This only changes the label and bar. The worker never waits.
        if (readingCompleteUntil==0) {
            readingCompleteUntil=elapsed+0.4;
            progress.update(1,false,0);
            status.setText(LinkAudio::readingLabel(100),juce::dontSendNotification);
        }
        if (elapsed<readingCompleteUntil) return;
        if (source) {
            stopTimer();
            active.reset();
            progress.update(1,false,0);
            status.setText(juce::String(LinkAudio::info(source->format).label)+" ready to save.",juce::dontSendNotification);
            refresh(false);
            return;
        }
        progress.update(telemetry.value,false,elapsed);
        status.setText(telemetry.status+"  "+juce::String(int(100*telemetry.value))+"%",juce::dontSendNotification);
    }
    LinkAudio::ConversionProgress telemetry;
    std::shared_ptr<Workspace> active;
    class ActivityBar final : public juce::Component {
    public:
        void update(double value,bool reading,double seconds) {
            fill=value; waiting=reading; phase=0.5-0.5*std::cos(seconds*4.2); repaint();
        }
        void paint(juce::Graphics& g) override {
            const auto track=getLocalBounds().toFloat();
            g.setColour(juce::Colour(0xff29323e));g.fillRoundedRectangle(track,4);
            if (waiting) {
                // The extractor does not expose a total while resolving a URL.
                const float w=track.getWidth()*0.32f;
                const float x=float(phase)*(track.getWidth()-w);
                g.setGradientFill(juce::ColourGradient(juce::Colour(0xffed399d),x,0.f,
                                                        juce::Colour(0xff65ddff),x+w,0.f,false));
                g.fillRoundedRectangle(track.withX(x).withWidth(w),4);
            } else {
                g.setColour(juce::Colour(0xffed399d));
                g.fillRoundedRectangle(track.withWidth(track.getWidth()*float(fill)),4);
            }
        }
    private:
        bool waiting=false;
        double phase=0,fill=0;
    } progress;
    double readingCompleteUntil=0,readingStarted=0,nextTelemetry=0;
    juce::URL saved;
    std::shared_ptr<Workspace> source;
    juce::ThreadPool workers{1};
};
}
