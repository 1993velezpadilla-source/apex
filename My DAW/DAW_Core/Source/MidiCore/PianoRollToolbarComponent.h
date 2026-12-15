#pragma once

#include "../UICore/ApexSelectionSheet.h"
#include <JuceHeader.h>
#include "PianoRollComponent.h"

namespace DAW {

class PianoRollToolbarComponent : public juce::Component
{
public:
    PianoRollToolbarComponent();

    void bind(PianoRollComponent* pianoRoll);
    void resized() override;

private:
    void refreshFromBoundComponent();

    PianoRollComponent* pianoRoll_ = nullptr;
    juce::Label gridLabel_;
    ::DAW::UI::ApexChoiceBox gridCombo_;
    juce::ToggleButton snapToggle_;
    juce::ToggleButton scaleSnapToggle_;
    juce::Label colorLabel_;
    ::DAW::UI::ApexChoiceBox colorCombo_;
    juce::Label scaleRootLabel_;
    ::DAW::UI::ApexChoiceBox scaleRootCombo_;
    juce::Label scaleNameLabel_;
    ::DAW::UI::ApexChoiceBox scaleNameCombo_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PianoRollToolbarComponent)
};

} // namespace DAW
