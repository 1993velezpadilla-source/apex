#include "CrashRecoveryDialogComponent.h"

namespace DAW {

CrashRecoveryDialogComponent::CrashRecoveryDialogComponent(const RecoveryInfo& info)
    : info_(info)
{
    auto setupLabel = [](juce::Label& l, const juce::String& text, float fontSize,
                          bool bold, juce::Colour colour)
    {
        l.setText(text, juce::dontSendNotification);
        l.setFont(juce::Font(fontSize, bold ? juce::Font::bold : juce::Font::plain));
        l.setColour(juce::Label::textColourId, colour);
        l.setJustificationType(juce::Justification::centredLeft);
    };

    setupLabel(titleLabel_,
               "APEX found an autosaved recovery project from your last session.",
               15.0f, true, juce::Colours::white);

    auto projName = info_.wasUnsavedProject
                      ? juce::String("(Unsaved project session)")
                      : info_.originalProjectFile.getFileNameWithoutExtension();
    setupLabel(projectLabel_, "Project:  " + projName, 13.0f, false, juce::Colour(0xFFCCCCCC));

    auto origPath = info_.wasUnsavedProject
                      ? juce::String("Unsaved project")
                      : info_.originalProjectFile.getFullPathName();
    setupLabel(pathLabel_, "Original: " + origPath, 12.0f, false, juce::Colour(0xFF999999));

    auto timeStr = info_.autosaveTime.toString(true, true, false, true);
    setupLabel(timestampLabel_, "Autosave: " + timeStr, 12.0f, false, juce::Colour(0xFF999999));

    auto elapsed  = juce::Time::getCurrentTime() - info_.autosaveTime;
    auto elapsedStr = (elapsed.inMinutes() < 60)
                        ? juce::String((int)elapsed.inMinutes()) + " minutes ago"
                        : juce::String((int)elapsed.inHours())   + " hours ago";
    setupLabel(ageLabel_, "Age:      " + elapsedStr, 12.0f, false, juce::Colour(0xFF999999));

    auto sizeKb = (int)(info_.autosaveFile.getSize() / 1024);
    setupLabel(sizeLabel_, "Size:     " + juce::String(sizeKb) + " KB", 12.0f, false, juce::Colour(0xFF999999));

    // Buttons
    recoverBtn_.setColour(juce::TextButton::buttonColourId,   juce::Colour(0xFF2D6A4F));
    recoverBtn_.setColour(juce::TextButton::textColourOffId,  juce::Colours::white);
    origBtn_.setColour(juce::TextButton::buttonColourId,      juce::Colour(0xFF1B4F72));
    origBtn_.setColour(juce::TextButton::textColourOffId,     juce::Colours::white);
    showFolderBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF444444));
    showFolderBtn_.setColour(juce::TextButton::textColourOffId,juce::Colours::white);
    discardBtn_.setColour(juce::TextButton::buttonColourId,   juce::Colour(0xFF6B2737));
    discardBtn_.setColour(juce::TextButton::textColourOffId,  juce::Colours::white);

    if (!info_.originalProjectFile.existsAsFile())
        origBtn_.setEnabled(false);

    recoverBtn_.onClick = [this]
    {
        if (onRecoverAutosave) onRecoverAutosave(info_.autosaveFile);
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState(1);
    };

    origBtn_.onClick = [this]
    {
        if (onOpenOriginal) onOpenOriginal(info_.originalProjectFile);
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState(2);
    };

    showFolderBtn_.onClick = [this]
    {
        info_.autosaveFile.getParentDirectory().revealToUser();
        // Don't close — user may still want to act
    };

    discardBtn_.onClick = [this]
    {
        if (onDiscardRecovery) onDiscardRecovery();
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState(0);
    };

    body_.addAndMakeVisible(titleLabel_);
    body_.addAndMakeVisible(projectLabel_);
    body_.addAndMakeVisible(pathLabel_);
    body_.addAndMakeVisible(timestampLabel_);
    body_.addAndMakeVisible(ageLabel_);
    body_.addAndMakeVisible(sizeLabel_);
    body_.addAndMakeVisible(recoverBtn_);
    body_.addAndMakeVisible(origBtn_);
    body_.addAndMakeVisible(showFolderBtn_);
    body_.addAndMakeVisible(discardBtn_);

    addAndMakeVisible(viewport_);
    viewport_.setViewedComponent(&body_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const auto available = display ? display->userArea : juce::Rectangle<int>(0,0,760,600);
    setSize(juce::jmax(1,juce::jmin(720, available.getWidth()-24)), juce::jmax(1,juce::jmin(430, available.getHeight()-72)));
    startTimer(250);
}

void CrashRecoveryDialogComponent::timerCallback()
{
    auto* window=findParentComponentOfClass<juce::DialogWindow>();
    if (!window) return;
    const auto* display=juce::Desktop::getInstance().getDisplays().getDisplayForRect(window->getScreenBounds());
    if (!display) return;
    const int width=juce::jmax(1,juce::jmin(720,display->userArea.getWidth()-24));
    const int height=juce::jmax(1,juce::jmin(430,display->userArea.getHeight()-72));
    if (getWidth()!=width || getHeight()!=height)
    {
        window->setContentComponentSize(width,height);
        window->setBounds(window->getBounds().withCentre(display->userArea.getCentre()));
    }
}

void CrashRecoveryDialogComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xFF1A1A1A));

    g.setColour(juce::Colour(0xFFE07B39));
    g.fillRect(0, 0, getWidth(), 4);

    g.setColour(juce::Colour(0xFF333333));
    g.drawRect(getLocalBounds().reduced(1), 1);
}

void CrashRecoveryDialogComponent::resized()
{
    viewport_.setBounds(getLocalBounds().reduced(8));
    const int width = juce::jmax(1, viewport_.getWidth()-viewport_.getScrollBarThickness());
    const bool narrow = width < 600;
    body_.setSize(width, narrow ? 380 : 300);
    auto a = body_.getLocalBounds().reduced(10);
    titleLabel_.setBounds(a.removeFromTop(narrow ? 62 : 42));
    titleLabel_.setMinimumHorizontalScale(1.0f);
    for (auto* label : { &projectLabel_, &pathLabel_ })
    {
        label->setMinimumHorizontalScale(1.0f);
        label->setBounds(a.removeFromTop(narrow ? 40 : 26));
    }
    for (auto* label : { &timestampLabel_, &ageLabel_, &sizeLabel_ })
        label->setBounds(a.removeFromTop(24));
    a.removeFromTop(12);
    if (narrow)
    {
        const int half = a.getWidth()/2;
        auto row=a.removeFromTop(48);
        recoverBtn_.setBounds(row.removeFromLeft(half).reduced(3,0));
        origBtn_.setBounds(row.reduced(3,0));
        a.removeFromTop(8); row=a.removeFromTop(48);
        showFolderBtn_.setBounds(row.removeFromLeft(half).reduced(3,0));
        discardBtn_.setBounds(row.reduced(3,0));
    }
    else
    {
        const int quarter=a.getWidth()/4;
        auto row=a.removeFromTop(44);
        for (auto* button : { &recoverBtn_, &origBtn_, &showFolderBtn_, &discardBtn_ })
            button->setBounds(row.removeFromLeft(quarter).reduced(3,0));
    }
}

juce::DialogWindow* CrashRecoveryDialogComponent::showAsync(
    const RecoveryInfo& info,
    std::function<void(const juce::File&)> onRecover,
    std::function<void(const juce::File&)> onOpenOrig,
    std::function<void()>                  onDiscard)
{
    auto* content = new CrashRecoveryDialogComponent(info);
    content->onRecoverAutosave = std::move(onRecover);
    content->onOpenOriginal    = std::move(onOpenOrig);
    content->onDiscardRecovery = std::move(onDiscard);

    juce::DialogWindow::LaunchOptions opts;
    opts.content.setOwned(content);
    opts.dialogTitle              = "APEX - Recover Previous Session";
    opts.dialogBackgroundColour   = juce::Colour(0xFF1A1A1A);
    opts.escapeKeyTriggersCloseButton = true;
    opts.useNativeTitleBar        = false;
    opts.resizable                = false;

    // launchAsync registers the window with ModalComponentManager which
    // deletes it automatically on exitModalState — do NOT wrap in unique_ptr.
    return opts.launchAsync();
}

} // namespace DAW
