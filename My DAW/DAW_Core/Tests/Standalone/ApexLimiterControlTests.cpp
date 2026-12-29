// JUCE GUI regression. Link with ThemeCore/Theme.cpp and the app's JUCE modules.
// The peer dispatches real hit-tested events, including those landing on the
// editable value labels. No native window or audio device is required.
#include "LimiterCore/ApexLimiterProcessor.h"
#include <cstdio>
#include <cstdlib>

namespace {
using namespace APEX::Limiter;
using namespace juce;
using Source = MouseInputSource::InputSourceType;
using PointF = Point<float>;
int checks = 0;
#define CHECK(test) do { ++checks; if (!(test)) { std::fprintf(stderr, "Line %d: %s\n", __LINE__, #test); std::exit(1); } } while (false)

struct Peer final : ComponentPeer
{
    explicit Peer(Component& c) : ComponentPeer(c,0), root(c) {}
    Component& root;
    void* getNativeHandle() const override { return nullptr; }
    void setVisible(bool) override {}
    void setTitle(const String&) override {}
    void setBounds(const Rectangle<int>&,bool) override {}
    Rectangle<int> getBounds() const override { return root.getLocalBounds(); }
    PointF localToGlobal(PointF p) override { return p; }
    PointF globalToLocal(PointF p) override { return p; }
    void setMinimised(bool) override {}
    bool isMinimised() const override { return false; }
    bool isShowing() const override { return true; }
    void setFullScreen(bool) override {}
    bool isFullScreen() const override { return false; }
    void setIcon(const Image&) override {}
    bool contains(Point<int> p,bool) const override { return getBounds().contains(p); }
    OptionalBorderSize getFrameSizeIfPresent() const override { return {}; }
    BorderSize<int> getFrameSize() const override { return {}; }
    bool setAlwaysOnTop(bool) override { return false; }
    void toFront(bool) override {}
    void toBehind(ComponentPeer*) override {}
    bool isFocused() const override { return true; }
    void grabFocus() override {}
    void repaint(const Rectangle<int>&) override {}
    void performAnyPendingRepaintsNow() override {}
    void setAlpha(float) override {}
    StringArray getAvailableRenderingEngines() override { return {}; }
    void textInputRequired(Point<int>,TextInputTarget&) override {}

    int64 now = 10000;
    bool touchSupported = false;

    void probeTouch()
    {
        // JUCE only creates touch sources on supported backends.
        handleMouseEvent(Source::touch, {1.f,1.f}, {}, 0, 0, now);
        for (auto source : Desktop::getInstance().getMouseSources())
            if (source.isTouch()) touchSupported = true;
    }

    void drag(PointF p, PointF offset, Source source)
    {
        now += 1000;
        handleMouseEvent(source, p, {}, 0, 0, now);
        handleMouseEvent(source, p, ModifierKeys::leftButtonModifier, 1, 0, now + 1);
        handleMouseEvent(source, p + offset, ModifierKeys::leftButtonModifier, 1, 0, now + 20);
        handleMouseEvent(source, p + offset, {}, 0, 0, now + 30);
    }

    void scroll(PointF p,float x,float y)
    {
        MouseWheelDetails wheel {};
        wheel.deltaX = x;
        wheel.deltaY = y;
        handleMouseWheel(Source::mouse,p,now+=1000,wheel);
    }
};

struct Host final : Component
{
    ComponentPeer* createNewPeer(int,void*) override { return new Peer(*this); }
};

struct Gestures final : AudioProcessorParameter::Listener
{
    int begins=0, ends=0;
    void parameterValueChanged(int,float) override {}
    void parameterGestureChanged(int,bool starting) override { starting ? ++begins : ++ends; }
};

void checkControl(Peer& peer, Slider& slider, LimiterHostedParameter& param)
{
    CHECK(slider.getSliderStyle() == Slider::RotaryVerticalDrag
          || (slider.getName() == "GAIN" && slider.getSliderStyle() == Slider::LinearVertical));
    Label* value = nullptr;
    for (auto* child : slider.getChildren())
        if (auto* label = dynamic_cast<Label*>(child)) value = label;
    CHECK(value && value->isEditable() && value->getHeight() >= 13);
    CHECK(slider.getHeight() >= 36);
    auto centre = peer.root.getLocalPoint(value, value->getLocalBounds().getCentre());
    CHECK(peer.root.getComponentAt(centre) == value);
    const auto p = centre.toFloat();
    slider.setValue(slider.proportionOfLengthToValue(.5), sendNotificationSync);
    const auto initial = param.units();

    Gestures log;
    param.addListener(&log);
    peer.scroll(p,1.f,0.f);
    CHECK(param.units() == initial && log.begins == 0);
    peer.scroll(p,0.f,.1f);
    CHECK(param.units() > initial && log.begins == 1 && log.ends == 1);
    const auto raised = param.units();
    peer.scroll(p,0.f,-.1f);
    CHECK(param.units() < raised && log.begins == 2 && log.ends == 2);

    for (auto source : {Source::mouse, Source::pen, Source::touch})
    {
        if (source == Source::touch && !peer.touchSupported) continue;
        const int start = log.begins;
        const auto base = param.units();
        peer.drag(p,{36,0},source);
        CHECK(param.units() == base && log.begins == start);
        peer.drag(p,{0,-18},source);
        CHECK(param.units() > base && log.begins == start+1 && log.ends == log.begins);
        const auto up = param.units();
        peer.drag(p,{0,18},source);
        CHECK(param.units() < up && log.begins == start+2 && log.ends == log.begins);
        CHECK(!value->isBeingEdited());

        if (slider.isRotary())
        {
            // Also exercise the exposed face and caption, outside the label.
            const auto bounds = slider.getLookAndFeel().getSliderLayout(slider).sliderBounds;
            const auto face = peer.root.getLocalPoint(&slider, Point<int>{bounds.getCentreX(),bounds.getY()+5});
            const auto caption = peer.root.getLocalPoint(&slider, Point<int>{slider.getWidth()/2,3});
            CHECK(peer.root.getComponentAt(face) == &slider);
            CHECK(peer.root.getComponentAt(caption) == &slider);
            const auto old = param.units();
            peer.drag(face.toFloat(),{24,0},source);
            CHECK(param.units() == old);
            peer.drag(face.toFloat(),{0,-18},source);
            CHECK(param.units() > old && log.begins == log.ends);
            const auto high = param.units();
            peer.scroll(caption.toFloat(),0.f,-.1f);
            CHECK(param.units() < high && log.begins == log.ends);
        }
    }
    peer.drag(p,{},Source::mouse);
    CHECK(value->isBeingEdited());
    const auto typed = slider.getMinimum() + slider.getInterval()*5;
    value->getCurrentTextEditor()->setText(String(typed,2),false);
    slider.hideTextBox(false);
    CHECK(std::abs(param.units()-typed) < .001 && log.begins == log.ends);
    param.removeListener(&log);
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto processor = std::make_unique<Processor>();
    std::unique_ptr<AudioProcessorEditor> editor(processor->createEditor());
    Host host;
    host.setSize(1200,800);
    host.addAndMakeVisible(*editor);
    host.addToDesktop(0);
    host.setVisible(true);
    auto& peer = dynamic_cast<Peer&>(*host.getPeer());
    peer.probeTouch();
    using Quality = DAW::graphics::Quality;
    for (auto quality : {Quality::High, Quality::Lite})
    {
        DAW::graphics::setQuality(quality);
        for (auto size : {Point<int>{320,300}, {390,680}, {670,320}, {1060,640}})
        {
            editor->setSize(size.x,size.y);
            std::array<bool,Count> checked {};
            for (auto tab : {"SETUP", "DONE"})
            {
                TextButton* next = nullptr;
                for (auto* child : editor->getChildren())
                {
                    if (!child->isVisible()) continue;
                    if (auto* button = dynamic_cast<TextButton*>(child); button && button->getButtonText() == tab)
                        next = button;
                    auto* slider = dynamic_cast<Slider*>(child);
                    if (!slider) continue;
                    const auto name = slider->getName();
                    const auto id = name=="GAIN" ? Gain : name=="OUTPUT" ? Ceiling : name=="LOOKAHEAD" ? Lookahead
                        : name=="ATTACK" ? Attack : name=="RELEASE" ? Release : name=="LINK" ? ChannelLink : ChannelLinkRelease;
                    checkControl(peer,*slider,processor->getLimiterParameter(id));
                    checked[id] = true;
                }
                CHECK(next && next->onClick);
                next->onClick();
            }
            for (auto id : {Gain,Ceiling,Lookahead,Attack,Release,ChannelLink,ChannelLinkRelease})
                CHECK(checked[id]);
        }
    }
    // Rebuild the gain readout during a drag, as on rotation. This must
    // close the gesture and allow the next press to take ownership.
    editor->setSize(390,680);
    for (auto* child : editor->getChildren())
        if (auto* slider = dynamic_cast<Slider*>(child); slider && slider->getName()=="GAIN")
        {
            Gestures log;
            auto& param = processor->getLimiterParameter(Gain);
            param.addListener(&log);
            auto p = slider->getBounds().getCentre().toFloat();
            CHECK(dynamic_cast<Label*>(host.getComponentAt(p)) != nullptr);
            peer.handleMouseEvent(Source::mouse,p,{},0,0,peer.now+=1000);
            peer.handleMouseEvent(Source::mouse,p,ModifierKeys::leftButtonModifier,1,0,++peer.now);
            peer.handleMouseEvent(Source::mouse,p.translated(0,-15),ModifierKeys::leftButtonModifier,1,0,++peer.now);
            CHECK(log.begins == 1 && log.ends == 0);
            slider->lookAndFeelChanged();
            CHECK(log.ends == 1);
            peer.handleMouseEvent(Source::mouse,p,{},0,0,++peer.now);
            peer.scroll(slider->getBounds().getCentre().toFloat(),0.f,-.1f);
            CHECK(log.begins == 2 && log.ends == 2);
            param.removeListener(&log);
        }
    std::printf("Limiter controls passed %d checks with mouse, pen%s.\n",
                checks, peer.touchSupported ? " and touch" : "");
}
