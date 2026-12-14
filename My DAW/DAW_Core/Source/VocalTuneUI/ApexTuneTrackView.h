#pragma once
#include "../VocalTuneCore/ApexTuneSessionCore.h"
#include "../VocalTuneCore/IApexTuneEngineAdapter.h"

namespace apex::vocaltune
{
// The arrangement strip uses project time. Each detail editor owns the source
// coordinates, undo history and render for exactly one clip.
class ApexTuneTrackView final : public juce::Component
{
public:
    ApexTuneTrackView(const std::vector<TuneTrackClip>& takes, const juce::String& selected)
        : strip(*this)
    {
        std::vector<double> laneEnds;
        for (const auto& take : takes)
        {
            size_t lane = 0;
            while (lane < laneEnds.size() && laneEnds[lane] > take.startSeconds) ++lane;
            if (lane == laneEnds.size()) laneEnds.emplace_back();
            laneEnds[lane] = take.startSeconds + take.durationSeconds;
            endSeconds = std::max(endSeconds, laneEnds[lane]);
            if (take.id == selected) active = slots.size();
            slots.push_back({take,(int)lane,false,{}});
        }
        lanes = (int)laneEnds.size();
        viewport.setViewedComponent(&strip,false);
        viewport.setScrollBarsShown(true,true);
        viewport.setScrollBarThickness(8);
        viewport.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::all);
        addAndMakeVisible(viewport);
        close.setButtonText("Done");
        close.onClick = [this] { if (dismiss) dismiss(); };
        addAndMakeVisible(close);
        status.setJustificationType(juce::Justification::centred);
        status.setColour(juce::Label::textColourId,juce::Colour(0xffffb5dc));
        addAndMakeVisible(status);
        setSize(960,480);
        revealActive();
    }

    bool matches(const std::vector<TuneTrackClip>& takes) const
    {
        if (slots.size()!=takes.size()) return false;
        for (size_t i=0;i<takes.size();++i)
        {
            const auto& a=slots[i].take;
            const auto& b=takes[i];
            if (a.id!=b.id || a.name!=b.name || a.startSeconds!=b.startSeconds || a.durationSeconds!=b.durationSeconds)
                return false;
        }
        return true;
    }
    bool acceptsSessions() const { return !retired; }
    void releaseSessions() { retired=true; slots.clear(); }
    void focusClip(const juce::String& id)
    {
        for (size_t i=0; i<slots.size(); ++i)
            if (slots[i].take.id == id) { active=i; updateEditor(); revealActive(); return; }
    }
    std::function<void()> dismiss;
    void setNewCount(int count)
    {
        status.setText(count>0 ? "Scanning "+juce::String(count)+(count==1 ? " new clip" : " new clips")
                               : "Loading clips", juce::dontSendNotification);
    }


    void received(size_t index, std::unique_ptr<ApexTuneSessionCore> session, const TuneTimeline& map)
    {
        auto& slot = slots.at(index);
        slot.finished = true;
        slot.sourceMap = map;
        slot.session = std::move(session);
        ++finished;
        if (slot.session) addChildComponent(slot.session->getEditor());
        updateEditor();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto bar = area.removeFromTop(std::min(94,28 + 28*lanes));
        if (close.isVisible()) close.setBounds(bar.removeFromRight(56).reduced(2,4));
        if (finished<(int)slots.size()) status.setBounds(bar.removeFromRight(118));
        viewport.setBounds(bar);
        pixelsPerSecond = std::min(36., 8000000. / std::max(1.,endSeconds));
        strip.setSize(std::max(bar.getWidth()-8,(int)std::ceil(endSeconds*pixelsPerSecond)+14),
                      17+28*lanes);
        if (active < slots.size() && slots[active].session)
            slots[active].session->getEditor().setBounds(area);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff15101e));
        if (slots.empty() || slots[active].session) return;
        auto& slot=slots[active];
        auto info = slot.finished ? "Clip unavailable: " : "Scanning vocal clip: ";
        g.setColour(juce::Colour(0xffe7d9ee));
        g.drawFittedText(info + slot.take.name,getLocalBounds().reduced(12),juce::Justification::centred,2);
    }

private:
    friend class VocalTuneInteractionTests;
    struct Slot
    {
        TuneTrackClip take;
        int lane;
        bool finished;
        std::unique_ptr<ApexTuneSessionCore> session;
        TuneTimeline sourceMap;
    };
    class Strip final : public juce::Component
    {
    public:
        explicit Strip(ApexTuneTrackView& v) : owner(v) {}
        void paint(juce::Graphics& g) override
        {
            const auto clip=g.getClipBounds();
            g.fillAll(juce::Colour(0xff21182b));
            const int tick = std::max(1,(int)std::ceil(70./owner.pixelsPerSecond));
            const double interval = tick*owner.pixelsPerSecond;
            g.setColour(juce::Colour(0xffbfb1c9));
            g.setFont(juce::Font(juce::FontOptions(11.f)));
            for (int i=(int)(clip.getX()/interval); i*interval<clip.getRight(); ++i)
                g.drawText(juce::String(i*tick)+"s",(int)(i*interval)+3,0,65,16,juce::Justification::centredLeft);
            for (size_t i=0;i<owner.slots.size();++i)
            {
                const auto& s=owner.slots[i];
                auto b=owner.boundsFor(s);
                if (!b.intersects(clip)) continue;
                g.setColour(juce::Colour(i==owner.active ? 0xff854e78 : 0xff453650));
                g.fillRoundedRectangle(b.toFloat(),4);
                g.setColour(juce::Colour(i==owner.active ? 0xffffb5dc : 0xffc7b9d1));
                const auto label = s.finished ? (s.session ? s.take.name : "Unavailable") : "Scanning: "+s.take.name;
                g.drawText(label,b.reduced(4,0).withTrimmedBottom(4),juce::Justification::centredLeft,true);
                if (s.session && s.sourceMap.length > 0)
                {
                    const auto& map=s.sourceMap;
                    for (const auto& note : s.session->getState().notes)
                    {
                        if (!note.voiced || note.endSample<=map.sourceBegin || note.startSample>=map.sourceEnd) continue;
                        const auto x=[&](int64_t at) {
                            return b.getX()+b.getWidth()*((map.toProject(at,true)-map.projectStart)/(double)map.length);
                        };
                        const float y=b.getBottom()-2.f-juce::jlimit(0.f,5.f,(note.targetMidi-48.f)*.2f);
                        g.drawLine((float)x(note.startSample),y,(float)x(note.endSample),y,1.f);
                    }
                }
            }
        }
        void mouseUp(const juce::MouseEvent& e) override
        {
            if (e.mouseWasDraggedSinceMouseDown() || e.getDistanceFromDragStart()>5) return;
            int nearest=-1;
            int distance=9;
            for (size_t i=0;i<owner.slots.size();++i)
            {
                const auto b=owner.boundsFor(owner.slots[i]);
                if (e.y<b.getY() || e.y>=b.getBottom()) continue;
                const int d=std::max({0,b.getX()-e.x,e.x-b.getRight()});
                if (d<distance) { nearest=(int)i; distance=d; }
            }
            if (nearest>=0) { owner.active=(size_t)nearest; owner.updateEditor(); }
        }
    private:
        ApexTuneTrackView& owner;
    };
    juce::Rectangle<int> boundsFor(const Slot& s) const
    {
        return {juce::roundToInt(s.take.startSeconds*pixelsPerSecond),17+28*s.lane,
                std::max(2,juce::roundToInt(s.take.durationSeconds*pixelsPerSecond)),26};
    }
    void revealActive()
    {
        if (active < slots.size())
            viewport.setViewPosition(std::max(0,boundsFor(slots[active]).getX()-32),28*slots[active].lane);
    }
    void updateEditor()
    {
        for (size_t i=0;i<slots.size();++i)
            if (slots[i].session) slots[i].session->getEditor().setVisible(i==active);
        status.setVisible(finished<(int)slots.size());
        close.setVisible(active>=slots.size() || !slots[active].session);
        resized();
        strip.repaint();
        repaint();
    }
    std::vector<Slot> slots;
    bool retired=false;
    size_t active=0;
    int lanes=1, finished=0;
    double endSeconds=0, pixelsPerSecond=36;
    Strip strip;
    juce::Viewport viewport;
    juce::TextButton close;
    juce::Label status;
};
}
