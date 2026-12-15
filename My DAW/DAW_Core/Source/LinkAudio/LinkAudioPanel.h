#pragma once
#include <JuceHeader.h>
#include "../ProjectCore/ProjectDocumentIO.h"

namespace DAW {
class LinkAudioPanel final : public juce::Component {
public:
    LinkAudioPanel() : progress(progressValue) {
        addAndMakeVisible(input);
        input.setTextToShowWhenEmpty("Paste a media link",juce::Colours::grey);
        for (auto* b:{&generate,&download,&add,&close}) addAndMakeVisible(b);
        addAndMakeVisible(status); addChildComponent(progress);
        status.setJustificationType(juce::Justification::centredLeft);
        close.onClick=[this]{ setVisible(false); };
        generate.onClick=[this]{ begin(); };
        download.onClick=[this]{ save(); };
        add.onClick=[this]{ if(onAdd && !saved.isEmpty()) onAdd(saved); };
        input.onTextChange=[this]{ source.reset();saved={};status.setText({},juce::dontSendNotification);refresh(false); };
        refresh(false);
    }
    std::function<juce::String(const juce::String&, const juce::File&)> converter;
    std::function<void(juce::URL)> onAdd;
    void paint(juce::Graphics& g) override {
        g.setColour(juce::Colour(0xff191820));g.fillRoundedRectangle(getLocalBounds().toFloat(),10.f);
        g.setColour(juce::Colour(0xffeda7cc));g.setFont(20);
        g.drawText("Link to MP3",16,6,getWidth()-65,34,juce::Justification::centredLeft);
    }
    void resized() override {
        auto r=getLocalBounds().reduced(12);
        close.setBounds(r.removeFromTop(28).removeFromRight(42));
        r.removeFromTop(10);input.setBounds(r.removeFromTop(38));
        auto buttons=r.removeFromBottom(42);
        const auto width=buttons.getWidth()/3;
        generate.setBounds(buttons.removeFromLeft(width).reduced(1,0));
        download.setBounds(buttons.removeFromLeft(width).reduced(1,0));add.setBounds(buttons.reduced(1,0));
        progress.setBounds(r.removeFromBottom(8));status.setBounds(r);
    }
private:
    struct Workspace {
        juce::File folder=juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("apex-mp3-"+juce::Uuid().toString());
        juce::File file() const {return folder.getChildFile("APEX Audio.mp3");}
        ~Workspace(){folder.deleteRecursively();}
    };
    void refresh(bool busy) {
        input.setEnabled(!busy);
        generate.setEnabled(!busy && input.getText().trim().isNotEmpty());
        download.setEnabled(!busy && source!=nullptr); add.setEnabled(!busy && !saved.isEmpty());
        progress.setVisible(busy);
    }
    void begin() {
        const auto link=input.getText().trim();
        const juce::URL url(link);
        if (!(url.getScheme().equalsIgnoreCase("https") || url.getScheme().equalsIgnoreCase("http")) || url.getDomain().isEmpty()) {
            status.setText("Enter a complete http or https link.",juce::dontSendNotification);return;
        }
        if (!converter) return;
        saved={};source.reset();refresh(true);
        status.setText("Downloading and converting on this device…",juce::dontSendNotification);
        SafePointer<LinkAudioPanel> safe(this);
        auto task=std::make_shared<Workspace>();
        workers.addJob([safe,task,link,convert=converter] {
            auto error=convert(link,task->folder);
            if (error.isEmpty() && task->file().getSize()<=0) error="The media did not produce an MP3.";
            juce::MessageManager::callAsync([safe,task,error] {
                if (!safe) return;
                if (error.isEmpty()) safe->source=task;
                safe->status.setText(error.isEmpty()?"MP3 ready to save.":error,juce::dontSendNotification);
                safe->refresh(false);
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
        auto chooser=std::make_shared<juce::FileChooser>("Save MP3",initial,"*.mp3");
        SafePointer<LinkAudioPanel> safe(this);
        refresh(true);
        chooser->launchAsync(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles
                |juce::FileBrowserComponent::warnAboutOverwriting,[safe,chooser,task](const juce::FileChooser& dialog) {
            if (!safe) return;
            auto destination=dialog.getURLResult();
            if (destination.isEmpty()) {safe->refresh(false);return;}
            safe->status.setText("Saving MP3…",juce::dontSendNotification);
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
                    safe->status.setText(ok?"MP3 saved.":error,juce::dontSendNotification);
                    safe->refresh(false);
                });
            });
        });
    }
    juce::TextEditor input;juce::Label status;
    juce::TextButton generate{"Generate"},download{"Download"},add{"Add to project"},close{"X"};
    double progressValue=-1;juce::ProgressBar progress;
    juce::URL saved;
    std::shared_ptr<Workspace> source;
    juce::ThreadPool workers{1};
};
}
