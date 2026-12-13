#pragma once
#include <JuceHeader.h>
#include <map>

namespace DAW {
// Listen to channel descendants too, including the same strips reparented into portrait rows.
class MixerWidthGesture final : public juce::MouseListener
{
public:
    std::function<bool(juce::Component*)> isChannel;
    std::function<void(float)> resizeChannels;
    float scale = 1.f;
    bool suppressControl(const juce::MouseEvent& e) const
    {
        return e.source.isTouch() && (pinching || (touches.size() == 1
            && touches.count(e.source.getIndex()) == 0 && juce::Desktop::getInstance().getNumDraggingMouseSources() > 1));
    }
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch() || !isChannel || !isChannel(e.originalComponent)) return;
        touches[e.source.getIndex()] = e.getScreenPosition().toFloat();
        if (touches.size() == 2)
        {
            pinching = true;
            startDistance = distance();
            startScale = scale;
        }
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        auto it = touches.find(e.source.getIndex());
        if (!e.source.isTouch() || it == touches.end()) return;
        it->second = e.getScreenPosition().toFloat();
        if (pinching && touches.size() == 2 && startDistance > 4.f)
        {
            const float next = juce::jlimit(0.70f, 1.8f, startScale * distance() / startDistance);
            if (std::abs(next - scale) < 0.008f) return;
            scale = next;
            if (resizeChannels) resizeChannels(scale);
        }
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!e.source.isTouch()) return;
        touches.erase(e.source.getIndex());
        if (touches.empty()) pinching = false;
    }
private:
    float distance() const { return touches.begin()->second.getDistanceFrom(touches.rbegin()->second); }
    std::map<int, juce::Point<float>> touches;
    bool pinching = false;
    float startDistance = 0.f, startScale = 1.f;
};
}
