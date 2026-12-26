#pragma once
#include "PluginEditScope.h"
#include "CommandManager.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace DAW
{
// Only changed values enter history. Never keep an editor, processor or
// snapshot alive, and never rebuild a chain to reverse a knob movement.
class PluginEdit final : public Command
{
public:
    enum class Kind { Parameter, Wet, Bypass, ChainWet, Preset };
    struct Delta
    {
        juce::String instance, parameter;
        int index=-1;
        float before=0, after=0;
        bool sameTarget(const Delta& b) const
        { return instance==b.instance && parameter==b.parameter && index==b.index; }
    };
    using Route=std::function<bool(const PluginEdit&,bool)>;
    using Target=std::weak_ptr<Route>;

    PluginEdit(Target target, juce::String trackId, Kind type, juce::String label,
               std::vector<Delta> values, std::uint64_t gesture)
        : track(std::move(trackId)), kind(type), changes(std::move(values)),
          target_(std::move(target)), description_(std::move(label)), gesture_(gesture) {}

    // Resolve by persistent instance identity on undo, including after a
    // chain reload. One preset is a single history step, even for opaque state.
    static bool loadPreset(const Target& target, const juce::String& trackId, const juce::String& id,
                           const juce::MemoryBlock& before, const juce::MemoryBlock& after)
    {
        if (target.expired() || !before.getSize() || !after.getSize()) return false;
        if (before == after) return true;
        auto cmd = std::make_unique<PluginEdit>(target,trackId,Kind::Preset,"Load Plugin Preset",
            std::vector<Delta>{{id,{},-1,0.f,1.f}},PluginEditScope::next());
        cmd->first_ = false;
        cmd->oldPreset = before;
        cmd->newPreset = after;
        return CommandManager::getInstance().executeChecked(std::move(cmd));
    }
    const juce::MemoryBlock& preset(bool forward) const { return forward ? newPreset : oldPreset; }

    static std::uint64_t gestureId()
    {
        if (auto batch=PluginEditScope::current()) return batch;
        auto& desktop=juce::Desktop::getInstance();
        if (desktop.getNumDraggingMouseSources()>0)
            return (std::uint64_t{1}<<63) | static_cast<std::uint32_t>(desktop.getMouseButtonClickCounter());
        return PluginEditScope::next();
    }

    static void record(const Target& target, const juce::String& trackId, Kind type,
                       const juce::String& label, std::vector<Delta> changes, std::uint64_t gesture)
    {
        if (PluginEditScope::replaying || target.expired()) return;
        changes.erase(std::remove_if(changes.begin(),changes.end(),[](const Delta& d) {
            return !std::isfinite(d.before) || !std::isfinite(d.after) || std::abs(d.before-d.after)<1.e-7f;
        }),changes.end());
        if (!changes.empty())
            CommandManager::getInstance().execute(std::make_unique<PluginEdit>(
                target,trackId,type,label,std::move(changes),gesture));
    }

    juce::String getDescription() const override { return description_; }
    juce::String getCategory() const override { return "Plugin"; }
    bool tryExecute() override
    {
        if (first_) { first_=false; return true; } // the editor already applied it
        return apply(true);
    }
    bool tryUndo() override { return apply(false); }
    void execute() override { (void)tryExecute(); }
    void undo() override { (void)tryUndo(); }
    bool continuesGesture(const Command& next) const override
    {
        const auto* b=dynamic_cast<const PluginEdit*>(&next);
        return b && gesture_==b->gesture_ && track==b->track && kind==b->kind
            && !target_.owner_before(b->target_) && !b->target_.owner_before(target_)
            && !changes.empty() && !b->changes.empty()
            && changes.front().instance==b->changes.front().instance;
    }
    bool mergeWith(const Command& next) override
    {
        if (!continuesGesture(next)) return false;
        for (const auto& d : static_cast<const PluginEdit&>(next).changes)
        {
            auto found=std::find_if(changes.begin(),changes.end(),[&](const auto& old){return old.sameTarget(d);});
            if (found==changes.end()) changes.push_back(d);
            else found->after=d.after;
        }
        if (kind==Kind::Parameter && changes.size()>1) description_="Edit Plugin Parameters";
        return true;
    }
    bool hasNoEffect() const override
    {
        return std::all_of(changes.begin(),changes.end(),[](const Delta& d){return std::abs(d.before-d.after)<1.e-7f;});
    }

    const juce::String track;
    const Kind kind;
    std::vector<Delta> changes;
private:
    bool apply(bool forward)
    {
        auto receiver=target_.lock();
        if (!receiver || !*receiver) return false;
        juce::ScopedValueSetter<bool> guard(PluginEditScope::replaying,true);
        return (*receiver)(*this,forward);
    }
    juce::MemoryBlock oldPreset, newPreset;
    Target target_;
    juce::String description_;
    std::uint64_t gesture_;
    bool first_=true;
};

// The callback that updates the DSP is also used during playback. Only
// explicit control gestures and editor notifications on the UI thread reach
// this recorder. The before value is the live value at the start of a drag.
class PluginParameterHistory final
{
public:
    static bool onMessageThread() noexcept
    {
        const auto* mm=juce::MessageManager::getInstanceWithoutCreating();
        return mm!=nullptr && mm->isThisTheMessageThread();
    }
    static juce::String parameterId(juce::AudioProcessorParameter& parameter)
    {
        if (auto* hosted=dynamic_cast<juce::HostedAudioProcessorParameter*>(&parameter))
            if (auto id=hosted->getParameterID();id.isNotEmpty()) return id;
        if (auto* identified=dynamic_cast<juce::AudioProcessorParameterWithID*>(&parameter))
            return identified->paramID;
        return parameter.getName(256);
    }

    static juce::AudioProcessorParameter* resolve(juce::AudioProcessor& processor,const PluginEdit::Delta& d)
    {
        const auto& params=processor.getParameters();
        if (d.index>=0 && d.index<params.size())
            if (auto* p=params[d.index];p && parameterId(*p)==d.parameter) return p;
        juce::AudioProcessorParameter* match=nullptr;
        for (auto* p:params)
            if (p && parameterId(*p)==d.parameter)
            {
                if (match) return nullptr; // Ambiguous legacy name
                match=p;
            }
        return match;
    }

    void bind(PluginEdit::Target target, juce::AudioProcessor* processor,
              const juce::String& track,const juce::String& instance)
    {
        if (!target.owner_before(target_) && !target_.owner_before(target)
            && instance_==instance && track_==track) return;
        target_=std::move(target); track_=track; instance_=instance;
        refresh(processor);
    }
    void refresh(juce::AudioProcessor* processor)
    {
        states_.clear(); pending_.clear(); depth_=0;
        if (!processor || target_.expired()) return;
        for (auto* p:processor->getParameters())
            states_.push_back({p?p->getValue():0.0f,false});
    }

    // Some plug-ins disappear mid-drag without sending the matching end.
    // Flush only while the owner is still listening, never during teardown.
    void finish(juce::AudioProcessor& processor)
    {
        if (depth_==0 || !onMessageThread()) return;
        const auto& parameters=processor.getParameters();
        for (int i=0;i<parameters.size() && (size_t)i<states_.size();++i)
            if (auto* p=parameters[i];p && states_[(size_t)i].held) gesture(*p,i,false);
        if (depth_!=0) refresh(&processor);
    }

    void gesture(juce::AudioProcessorParameter& param,int index,bool start)
    {
        if (!valid(index) || PluginEditScope::replaying) return;
        auto& state=states_[(size_t)index];
        if (start==state.held) return;
        state.held=start;
        if (start)
        {
            if (depth_++==0) gesture_=PluginEdit::gestureId();
            state.value=param.getValue();
            return;
        }
        add(param,index,state.value,param.getValue());
        state.value=param.getValue();
        if (--depth_==0) commit();
    }
    void value(juce::AudioProcessorParameter& param,int index,float current,bool fromEditor)
    {
        if (!valid(index) || !std::isfinite(current)) return;
        auto& state=states_[(size_t)index];
        if (state.held) return;
        const float before=state.value;
        state.value=current;
        // Some controls (including presets and keyboard resets) notify
        // without an explicit gesture. Never infer edits from silent DSP writes.
        if (PluginEditScope::replaying || (!fromEditor && !depth_ && !PluginEditScope::current())) return;
        if (depth_==0) gesture_=PluginEdit::gestureId();
        add(param,index,before,current);
        if (depth_==0) commit();
    }

private:
    struct State { float value; bool held; };
    std::vector<State> states_;
    std::vector<PluginEdit::Delta> pending_;
    juce::String track_,instance_,label_;
    PluginEdit::Target target_;
    int depth_=0;
    std::uint64_t gesture_=0;
    bool valid(int index) const noexcept
    { return index>=0 && (size_t)index<states_.size() && !target_.expired(); }
    void add(juce::AudioProcessorParameter& p,int index,float before,float after)
    {
        if (!std::isfinite(before) || !std::isfinite(after) || std::abs(before-after)<1.e-7f) return;
        for (auto& delta:pending_)
            if (delta.index==index) { delta.after=after; return; }
        if (pending_.empty()) label_="Edit "+p.getName(80);
        pending_.push_back({instance_,parameterId(p),index,before,after});
    }
    void commit()
    {
        if (pending_.empty()) return;
        if (pending_.size()>1) label_="Edit Plugin Parameters";
        auto changes=std::move(pending_);
        pending_.clear();
        PluginEdit::record(target_,track_,PluginEdit::Kind::Parameter,label_,std::move(changes),gesture_);
    }
};
}
