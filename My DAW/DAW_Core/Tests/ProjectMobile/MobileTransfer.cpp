#include "TransferSession.h"

class MobileTransfer final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Apex Transfer Probe"; }
    const juce::String getApplicationVersion() override { return "1"; }

    void initialise(const juce::String&) override
    {
        window = std::make_unique<juce::DocumentWindow>(getApplicationName(), juce::Colours::black, 0);
        window->setContentOwned(new juce::Component(), true);
        window->setFullScreen(true);
        window->setVisible(true);
        juce::Timer::callAfterDelay(500, [this] { start(); });
    }
    void shutdown() override { chooser.reset(); window.reset(); }

private:
    void start()
    {
       #if JUCE_ANDROID
        folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
       #else
        folder = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
       #endif
        try
        {
            const auto prepared = folder.getChildFile("Voice.apexzip");
            TransferSession::receive(folder.getChildFile("incoming.apexzip"), prepared);
           #if JUCE_ANDROID
            chooser = std::make_unique<juce::FileChooser>("Save test project", prepared, "*.apexzip");
            chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [this, prepared](const juce::FileChooser& fc)
                {
                    try
                    {
                        const auto url = fc.getURLResult();
                        TransferSession::check(url.getScheme() == "content", "System picker did not grant a document URI");
                        verifyDocument(prepared, url);
                        finish("PASS");
                    }
                    catch (const std::exception& e) { finish(e.what()); }
                });
           #else
            const auto destination = folder.getChildFile("Files.apexzip");
            TransferSession::check(destination.create().wasOk(), "Could not create destination");
            verifyDocument(prepared, juce::URL(destination));
            finish("PASS");
           #endif
        }
        catch (const std::exception& e) { finish(e.what()); }
    }

    void verifyDocument(const juce::File& prepared, const juce::URL& url)
    {
        juce::String error;
        TransferSession::check(DAW::ProjectDocumentIO::publish(prepared, url, error), error);
        const auto small = folder.getChildFile("short.dawproj");
        TransferSession::check(small.replaceWithText("<DAWProject/>"), "Could not write short project");
        TransferSession::check(DAW::ProjectDocumentIO::publish(small, url, error), error);
        const auto opened = folder.getChildFile("opened.dawproj");
        TransferSession::check(DAW::ProjectDocumentIO::importDocument(url, opened, error), error);
        TransferSession::check(opened.loadFileAsString() == "<DAWProject/>", "Shorter save left stale data");
        TransferSession::check(DAW::ProjectDocumentIO::publish(prepared, url, error), error);
        TransferSession::check(DAW::ProjectDocumentIO::importDocument(url, folder.getChildFile("returned.apexzip"), error), error);
    }

    void finish(const juce::String& result) { folder.getChildFile("result.txt").replaceWithText(result); }
    juce::File folder;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<juce::DocumentWindow> window;
};
START_JUCE_APPLICATION(MobileTransfer)
