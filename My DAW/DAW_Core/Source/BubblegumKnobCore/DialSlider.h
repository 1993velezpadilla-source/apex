#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

namespace DAW
{
// JUCE normally substitutes the horizontal wheel delta for the vertical one
// on sideways trackpad swipes, even for a RotaryVerticalDrag slider.
class DialSlider : public juce::Slider
{
public:
    using juce::Slider::Slider;

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (!isHorizontal() && std::abs(wheel.deltaX) > std::abs(wheel.deltaY))
            return juce::Component::mouseWheelMove(e, wheel);
        juce::Slider::mouseWheelMove(e, wheel);
    }
};
}
