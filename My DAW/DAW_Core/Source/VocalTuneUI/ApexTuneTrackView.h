#pragma once
#include "ApexTuneHoldHint.h"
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
        getProperties().set("apexPencilAutomation", true);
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
        power.setName("Vocal Tune track power");
        power.setTooltip("Toggle track tuning on the selected take. CLIP uses Clip Properties. OFF plays the original.");
        power.setWantsKeyboardFocus(false);
        power.setMouseClickGrabsKeyboardFocus(false);
        power.onClick=[this] { togglePower(active); };
        addAndMakeVisible(power);
        fold.setMouseClickGrabsKeyboardFocus(false);
        fold.onClick=[this]
        {
            if (!current() || !current()->touches_.empty()) return;
            collapsed=!fold.getToggleState();
            manualFold_ = true;
            resized();
            repaint();
        };
        addAndMakeVisible(fold);
        refreshPower();
        close.setButtonText("Done");
        close.setTooltip("Return to the arrangement.");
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
            if (slots[i].take.id == id) { activate(i,true); return; }
    }
    std::function<void()> dismiss;
    std::function<void(const juce::String&)> onTrackPower;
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
        if (slot.session)
        {
            auto& editor=slot.session->getEditor();
            editor.onSourceStatus=[safe=juce::Component::SafePointer<ApexTuneTrackView>(this)]
            {
                if (safe) safe->refreshPower();
            };
            auto& trace=*editor.pitchTrace_;
            if (slot.sourceMap.length <= 0 && slot.take.durationSeconds > 0)
            {
                const int64_t n=(int64_t)slot.session->getMono().size();
                const double sr=slot.session->getSampleRate();
                const int64_t length=std::max<int64_t>(1,std::llround(slot.take.durationSeconds*sr));
                slot.sourceMap={std::llround(slot.take.startSeconds*sr),length,0,n,(double)n/length,false};
            }
            if (slot.sourceMap.length>0 && slot.take.durationSeconds>0)
            {
                trace.setProjectTime(slot.sourceMap,slot.take.startSeconds,slot.take.durationSeconds);
                trace.trackSeconds_=endSeconds;
            }
            trace.viewStartFrac_=0; trace.viewEndFrac_=1;
            trace.paintOtherTakes_=[this,index](juce::Graphics& g,bool wave) { paintNeighbours(index,g,wave); };
            // The track receives gestures in the plot, even when the first tap hands
            // editing to another clip. Buttons, handles in popovers and menus keep their input.
            trace.setInterceptsMouseClicks(false,false);
            editor.setInterceptsMouseClicks(false,true);
            addChildComponent(editor);
        }
        if (slots[active].finished && !current())
        {
            for (size_t i=0; i<slots.size(); ++i)
                if (traceAt(i)) { active=i; pendingJump=false; break; }
        }
        updateEditor();
        if (pendingJump && index==active && slot.session) jumpToActive();
        else if (!userNavigated && current()) fitTrackPitch();
        if (auto* trace=current()) trace->repaint();
    }

    void handleCommandMessage(int command) override
    {
        if (current()) slots[active].session->getEditor().handleCommandMessage(command);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        auto* trace=current();
        if (!trace) return;
        auto p=e.getEventRelativeTo(trace).position;
        if (!trace->getLocalBounds().contains(p.toInt())) return;
        userNavigated=true;
        if (trace->canSwitchPencilTool() && !(e.source.isTouch() && trace->isGliding())
            && p.y>=Trace::rulerHeight && p.y<trace->getHeight()-13)
        {
            const size_t owner=ownerAt(p,e.source.isTouch());
            if (owner!=active) activate(owner,false);
        }
        if (auto* target=current()) target->mouseDown(e.getEventRelativeTo(target));
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (auto* t=current()) t->mouseDrag(e.getEventRelativeTo(t));
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (auto* t=current()) t->mouseUp(e.getEventRelativeTo(t));
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (auto* t=current()) t->mouseDoubleClick(e.getEventRelativeTo(t));
    }
    void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& wheel) override
    {
        if (auto* t=current()) { userNavigated=true; t->mouseWheelMove(e.getEventRelativeTo(t),wheel); }
    }
    void mouseMove(const juce::MouseEvent& e) override
    {
        if (auto* t=current())
        {
            auto* under=traceAt(ownerAt(e.getEventRelativeTo(t).position,false));
            if (under) { under->mouseMove(e.getEventRelativeTo(t)); setMouseCursor(under->getMouseCursor()); }
        }
    }

    void resized() override
    {
        auto area = getLocalBounds();
        const bool ready=current()!=nullptr;
        const bool folded=ready && (manualFold_ ? collapsed : getHeight()<285);
        const int stripHeight=std::min(98,28 + laneHeight*lanes);
        viewport.setVisible(!folded);
        power.setVisible(!folded);
        status.setVisible(!folded && finished<(int)slots.size());
        fold.setEnabled(ready);
        fold.setToggleState(folded,juce::dontSendNotification);
        fold.setTitle(folded ? "Show clips" : "Hide clips");
        fold.setTooltip(folded ? "Show clip overview and track power" : "Hide clip overview for more note space");
        fold.setBounds(4,folded?2:(stripHeight-48)/2,44,folded?42:48);
        if (!folded)
        {
            auto bar=area.removeFromTop(stripHeight);
            bar.removeFromLeft(50);
            power.setBounds(bar.removeFromLeft(52).withSizeKeepingCentre(48,48));
            bar.removeFromLeft(4);
            if (close.isVisible()) close.setBounds(bar.removeFromRight(56).reduced(2,4));
            if (status.isVisible()) status.setBounds(bar.removeFromRight(juce::jmin(118,bar.getWidth()/3)));
            viewport.setBounds(bar);
            pixelsPerSecond = std::min(36., 8000000. / std::max(1.,endSeconds));
            strip.setSize(std::max(bar.getWidth()-8,(int)std::ceil(endSeconds*pixelsPerSecond)+14),
                          17+laneHeight*lanes);
        }
        if (ready)
        {
            auto& editor=slots[active].session->getEditor();
            editor.overviewInset_=folded ? 50 : 0;
            editor.setBounds(area);
            fold.toFront(false);
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff10111c));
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
    static constexpr int laneHeight=36;
    enum class Source { loading, track, local, dry };
    static Source sourceOf(const Slot& slot)
    {
        if (!slot.session) return Source::loading;
        const auto& state=slot.session->getState();
        return state.bypassed ? Source::dry : state.clipLocal ? Source::local : Source::track;
    }
    static juce::Colour sourceColour(Source mode)
    {
        return juce::Colour(mode==Source::track ? 0xff55e6c0 :
                            mode==Source::local ? 0xffff9fce : 0xffada9bf);
    }
    static void drawPower(juce::Graphics& g,juce::Rectangle<float> bounds,Source mode)
    {
        g.setColour(sourceColour(mode));
        const auto centre=bounds.getCentre();
        const float r=juce::jmin(8.f,bounds.getHeight()*.31f);
        juce::Path icon;
        icon.addCentredArc(centre.x,centre.y,r,r,0.f,.65f,juce::MathConstants<float>::twoPi-.65f,true);
        icon.startNewSubPath(centre.x,centre.y-r-1.f);
        icon.lineTo(centre.x,centre.y);
        g.strokePath(icon,juce::PathStrokeType(2.f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
    }
    // Keep the same target at the left edge, including while the overview
    // is hidden. It occupies the editor's reserved title space when folded.
    class FoldButton final : public TuneHintButton
    {
    public:
        FoldButton() : TuneHintButton("Clips") {}
        void paintButton(juce::Graphics& g,bool over,bool down) override
        {
            const bool closed=getToggleState();
            const auto ink=juce::Colour(closed ? 0xffff91bf : 0xffded7f8);
            const auto face=getLocalBounds().toFloat().reduced(1.f);
            g.setOpacity(isEnabled()?1.f:.45f);
            g.setColour(ink.withAlpha(down?.24f:over?.16f:.08f));
            g.fillRoundedRectangle(face,8);
            g.setColour(ink.withAlpha(hasKeyboardFocus(false)?.90f:.35f));
            g.drawRoundedRectangle(face,8,1);
            const float x=face.getCentreX(), y=face.getCentreY()-7;
            const float dir=closed?1.f:-1.f;
            juce::Path arrow;
            arrow.startNewSubPath(x-6,y-2*dir);
            arrow.lineTo(x,y+3*dir); arrow.lineTo(x+6,y-2*dir);
            g.setColour(ink);
            g.strokePath(arrow,juce::PathStrokeType(2.f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
            g.setFont(juce::FontOptions(10.5f,juce::Font::bold));
            g.drawText("CLIPS",face.withTrimmedTop(face.getHeight()*.49f),juce::Justification::centred);
        }
    } fold;
    bool collapsed=false;

    class Power final : public TuneHintButton
    {
    public:
        Power():TuneHintButton("Track tuning") {}
        Source mode=Source::loading;
        void paintButton(juce::Graphics& g,bool over,bool down) override
        {
            auto face=getLocalBounds().toFloat().reduced(.75f);
            g.setColour(sourceColour(mode).withAlpha(down?.26f:over?.19f:.10f));
            g.fillRoundedRectangle(face,9.f);
            g.setColour(sourceColour(mode).withAlpha(.5f));
            g.drawRoundedRectangle(face,9.f,1.f);
            const auto label=face.removeFromBottom(19.f);
            drawPower(g,face,mode);
            g.setFont(juce::FontOptions(11.f,juce::Font::bold));
            g.drawText(mode==Source::local?"CLIP":mode==Source::track?"TRACK":mode==Source::dry?"OFF":"...",
                       label,juce::Justification::centred);
        }
    } power;

    void refreshPower()
    {
        power.mode=active<slots.size()?sourceOf(slots[active]):Source::loading;
        power.setEnabled(power.mode!=Source::loading);
        power.repaint();
        strip.repaint();
        if (auto* trace=current()) trace->repaint();
    }
    void togglePower(size_t i)
    {
        if (i>=slots.size() || !slots[i].session || !onTrackPower) return;
        const auto id=slots[i].take.id;
        onTrackPower(id);
        refreshPower();
    }
    juce::Rectangle<int> powerArea(const Slot& s) const
    {
        auto cell=boundsFor(s);
        if (!s.session || cell.getWidth()<72) return {};
        return cell.removeFromLeft(36);
    }
    class Strip final : public juce::Component
    {
    public:
        explicit Strip(ApexTuneTrackView& v) : owner(v) {}
        void paint(juce::Graphics& g) override
        {
            const auto clip=g.getClipBounds();
            g.fillAll(juce::Colour(0xff12121f));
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
                const auto face=b.toFloat().reduced(.65f);
                const bool selected=i==owner.active;
                g.setColour(juce::Colour(selected ? 0xff38223c : 0xff222235));
                g.fillRoundedRectangle(face,6);
                g.setColour(juce::Colour(selected ? 0xffff77ae : 0xff49455e));
                g.drawRoundedRectangle(face,6,selected?1.3f:1.f);
                const auto label = s.finished ? (s.session ? s.take.name : "Unavailable") : "Scanning: "+s.take.name;
                auto content=b;
                const auto button=owner.powerArea(s);
                const auto mode=sourceOf(s);
                if (!button.isEmpty())
                {
                    content.removeFromLeft(button.getWidth());
                    g.setColour(sourceColour(mode).withAlpha(.13f));
                    g.fillRoundedRectangle(button.toFloat().reduced(2.f),5.f);
                    drawPower(g,button.toFloat(),mode);
                }
                else
                {
                    g.setColour(sourceColour(mode));
                    g.fillRect(content.removeFromLeft(juce::jmin(3,content.getWidth())));
                }
                g.setColour(juce::Colour(0xfff3eaf9));
                auto caption=content.reduced(4,0).withTrimmedBottom(7);
                if (caption.getWidth()>=158 && s.session)
                {
                    auto stats=caption.removeFromRight(caption.getWidth()>=252 ? 114 : 66).reduced(2,5);
                    const auto colour=sourceColour(mode);
                    g.setColour(colour.withAlpha(.13f));
                    g.fillRoundedRectangle(stats.toFloat(),4.f);
                    g.setColour(colour);
                    juce::String detail=juce::String(s.take.durationSeconds,2)+" s";
                    if (stats.getWidth()>88)
                        detail=juce::String(mode==Source::track ? "TRACK" : mode==Source::local ? "CLIP" : "OFF")+"   "+detail;
                    g.drawText(detail,stats,juce::Justification::centred,true);
                    g.setColour(juce::Colour(0xfff3eaf9));
                }
                if (caption.getWidth()>10) g.drawText(label,caption,juce::Justification::centredLeft,true);
                juce::Graphics::ScopedSaveState save(g);
                g.reduceClipRegion(content);
                g.setColour(juce::Colour(selected ? 0xffffb2d5 : 0xffb6aed3));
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
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (!e.source.isTouch()) return;
            for (const auto& s : owner.slots)
                if (owner.boundsFor(s).contains(e.getPosition()))
                {
                    juce::String message=s.take.name.substring(0,32)+"   "+juce::String(s.take.startSeconds,2)
                        +" s  /  "+juce::String(s.take.durationSeconds,2)+" s long";
                    if (owner.powerArea(s).contains(e.getPosition()))
                        message+="\nTap power to toggle tuning for this take.";
                    else if (s.session)
                        message+="\n"+juce::String((int)s.session->getState().notes.size())+" notes. Tap to focus this take.";
                    hint.begin(*this,e,message);
                    return;
                }
        }
        void mouseDrag(const juce::MouseEvent& e) override { hint.drag(e); }
        void mouseUp(const juce::MouseEvent& e) override
        {
            if (e.source.isTouch() && !hint.finish(e)) return;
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
            if (nearest<0) return;
            const auto idx=(size_t)nearest;
            const auto button=owner.powerArea(owner.slots[idx]);
            if (button.contains(e.getPosition()) && button.contains(e.getMouseDownPosition()))
                owner.togglePower(idx);
            else owner.activate(idx,true);
        }
    private:
        TuneHoldHint hint;
        ApexTuneTrackView& owner;
    };
    using Trace=ApexTunePitchTraceComponent;
    Trace* traceAt(size_t i) const
    {
        return i<slots.size() && slots[i].session ? slots[i].session->getEditor().pitchTrace_.get() : nullptr;
    }
    Trace* current() const { return traceAt(active); }

    // Adjacent takes project their own source through the same camera. No audio
    // or editable note state is concatenated across the silence between clips.
    static void matchCamera(Trace& target,const Trace& src)
    {
        target.setSize(src.getWidth(),src.getHeight());
        target.viewStartFrac_=src.viewStartFrac_;
        target.viewEndFrac_=src.viewEndFrac_;
        if (target.lowMidi_!=src.lowMidi_ || target.highMidi_!=src.highMidi_ || target.rowOffset_!=src.rowOffset_)
            target.setPitchWindow(src.lowMidi_+src.rowOffset_, src.highMidi_-src.lowMidi_+1);
    }
    void paintNeighbours(size_t index,juce::Graphics& g,bool wave)
    {
        auto* camera=traceAt(index);
        if (!camera || index!=active) return;
        const auto left=endSeconds*camera->viewStartFrac_, right=endSeconds*camera->viewEndFrac_;
        for (size_t i=0;i<slots.size();++i)
        {
            const auto& take=slots[i].take;
            if (i==index || take.startSeconds>right || take.startSeconds+take.durationSeconds<left) continue;
            if (auto* t=traceAt(i))
            {
                matchCamera(*t,*camera);
                if (wave) t->paintWave(g); else t->paintNotes(g);
            }
        }
    }
    size_t ownerAt(juce::Point<float> p,bool touch)
    {
        auto* camera=current();
        if (!camera) return active;
        if (camera->findNoteAt(p,touch)>=0) return active;
        size_t fallback=active;
        for (size_t i=0;i<slots.size();++i)
        {
            auto* t=traceAt(i);
            if (!t || i==active) continue;
            const double time=endSeconds*(camera->viewStartFrac_+(double)p.x/juce::jmax(1,camera->getWidth())*
                                          (camera->viewEndFrac_-camera->viewStartFrac_));
            if (time<slots[i].take.startSeconds || time>slots[i].take.startSeconds+slots[i].take.durationSeconds) continue;
            matchCamera(*t,*camera);
            if (t->findNoteAt(p,touch)>=0) return i;
            if (!camera->insideTake(p.x)) fallback=i;
        }
        return fallback;
    }
    void fitTrackPitch()
    {
        int low=127,high=0;
        for (const auto& slot:slots) if (slot.session)
            for (const auto& n:slot.session->getState().notes)
                if (n.voiced && n.endSample>slot.sourceMap.sourceBegin && n.startSample<slot.sourceMap.sourceEnd)
                {
                    low=std::min(low,(int)std::floor(n.targetMidi));
                    high=std::max(high,(int)std::ceil(n.targetMidi));
                }
        if (low<=high)
        {
            const int rows=juce::jlimit(12,127,high-low+6);
            low=juce::jlimit(0,127-rows,(low+high-rows)/2);
            current()->setMidiRange(low,low+rows);
        }
    }
    void jumpToActive()
    {
        auto* t=current();
        if (!t || endSeconds<=0) return;
        const auto& take=slots[active].take;
        const double span=juce::jlimit((double)t->minimumSpan(),1.,take.durationSeconds*1.05/endSeconds);
        const double centre=(take.startSeconds+take.durationSeconds*.5)/endSeconds;
        t->setTimeWindow(centre-span*.5,span);
        const auto& notes=slots[active].session->getState().notes;
        int low=127, high=0;
        for (const auto& n:notes)
            if (n.voiced && n.endSample>t->rulerMap_.sourceBegin && n.startSample<t->rulerMap_.sourceEnd)
            {
                low=std::min(low,(int)std::floor(n.targetMidi));
                high=std::max(high,(int)std::ceil(n.targetMidi));
            }
        if (low<=high && (low<t->lowMidi_ || high>t->highMidi_))
        {
            const int rows=juce::jlimit(12,127,high-low+6);
            low=juce::jlimit(0,127-rows,(high+low-rows)/2);
            t->setMidiRange(low,low+rows);
        }
        pendingJump=false;
        t->repaint();
    }
    void activate(size_t i,bool jump)
    {
        // A forwarded up event belongs to the original editor. Retire its
        // pending press and glide before another take can receive that event.
        if ((i!=active || jump) && current())
        {
            current()->cancelEditGesture();
            slots[active].session->getEditor().pianoGrid_->cancelPan();
        }
        if (i!=active && current() && traceAt(i))
        {
            auto& old=slots[active].session->getEditor();
            auto& next=slots[i].session->getEditor();
            next.controlsExpanded_=old.controlsExpanded_;
            next.resized();
            next.setTool(old.pitchTrace_->tool_);
            next.previousTool_ = old.previousTool_;
            if (old.pitchTrace_->erasingPoints())
            {
                next.pitchTrace_->setPointEraser(true);
                next.tools_.setButtonText("Erase");
                next.tools_.setTitle(old.tools_.getTitle());
                next.tools_.setTooltip(old.tools_.getTooltip());
            }
            if (next.pitchTrace_->boxSelection()!=old.pitchTrace_->boxSelection()) next.toggleBox();
            matchCamera(*next.pitchTrace_,*old.pitchTrace_);
        }
        active=i;
        userNavigated=true;
        pendingJump=jump;
        updateEditor();
        if (jump) jumpToActive();
        revealActive();
    }
    juce::Rectangle<int> boundsFor(const Slot& s) const
    {
        return {juce::roundToInt(s.take.startSeconds*pixelsPerSecond),17+laneHeight*s.lane,
                std::max(2,juce::roundToInt(s.take.durationSeconds*pixelsPerSecond)),laneHeight-2};
    }
    void revealActive()
    {
        if (active < slots.size())
            viewport.setViewPosition(std::max(0,boundsFor(slots[active]).getX()-32),laneHeight*slots[active].lane);
    }
    void updateEditor()
    {
        for (size_t i=0;i<slots.size();++i)
            if (slots[i].session) slots[i].session->getEditor().setVisible(i==active);
        status.setVisible(finished<(int)slots.size());
        close.setVisible(active>=slots.size() || !slots[active].session);
        resized();
        refreshPower();
        repaint();
    }
    std::vector<Slot> slots;
    bool manualFold_ = false;
    bool retired=false, userNavigated=false, pendingJump=false;
    size_t active=0;
    int lanes=1, finished=0;
    double endSeconds=0, pixelsPerSecond=36;
    Strip strip;
    juce::Viewport viewport;
    TuneHintButton close;
    juce::Label status;
};
}
