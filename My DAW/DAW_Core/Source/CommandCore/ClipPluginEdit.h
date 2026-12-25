#pragma once
#include "Command.h"
#include "../PluginHostCore/ClipRegionPluginCore.h"

namespace DAW
{
// Structural clip edits keep a single detached state only while the insert
// is absent. Adjacent effects and any open editors on them stay live.
class ClipPluginEdit final : public Command
{
public:
    enum class Operation { Added, Remove, Move };
    struct Host
    {
        ClipRegionPluginCore* fx=nullptr;
        juce::AudioPluginFormatManager* formats=nullptr;
    };
    using Lookup=std::function<Host(const ClipID&)>;
    using Close=std::function<void(const juce::String&)>;

    ClipPluginEdit(Lookup lookup,Close close,Operation op,ClipID clip,juce::String id,int slot,int to=-1)
        : lookup_(std::move(lookup)), close_(std::move(close)), op_(op), clip_(std::move(clip)),
          id_(std::move(id)), slot_(slot), to_(to), alreadyAdded_(op==Operation::Added) {}

    juce::String getDescription() const override
    {
        return op_==Operation::Added ? "Add Clip FX" : op_==Operation::Remove ? "Remove Clip FX" : "Move Clip FX";
    }
    juce::String getCategory() const override { return "Plugin"; }
    void execute() override { (void)tryExecute(); }
    void undo() override { (void)tryUndo(); }
    bool tryExecute() override { return apply(true); }
    bool tryUndo() override { return apply(false); }
private:
    bool apply(bool forward)
    {
        auto host=lookup_(clip_);
        if (!host.fx || !host.formats || id_.isEmpty()) return false;
        auto& fx=*host.fx;
        const auto slots=fx.getEntriesForClip(clip_);
        const int count=static_cast<int>(slots.size());
        const auto matches=[&](int i){return i>=0 && i<count && slots[(size_t)i].instanceId==id_;};
        if (op_==Operation::Move)
        {
            const int from=forward?slot_:to_;
            return matches(from) && fx.moveEntry(clip_,from,forward?to_:slot_);
        }
        if (alreadyAdded_)
        {
            alreadyAdded_=false;
            return matches(slot_);
        }
        if ((op_==Operation::Added)==forward)
        {
            if (!fx.insertSavedEntry(clip_,saved_,slot_,*host.formats)) return false;
            saved_={};
            return true;
        }

        if (!matches(slot_)) return false;
        auto* entry=fx.findEntryById(clip_,id_);
        if (!entry) return false;
        ClipRegionPluginCore::EntryStateSnapshot state;
        state.instanceId=id_;
        state.description=entry->description;
        state.bypassed=entry->bypassed.load();
        state.unresolved=!entry->instance;
        try
        {
            if (entry->instance) entry->instance->getStateInformation(state.state);
            else state.state=entry->unresolvedState;
        }
        catch (...) { return false; }
        // Close the window before removing the processor referenced by its editor.
        juce::ScopedValueSetter<bool> closing(PluginEditScope::replaying,true);
        if (close_) close_(id_);
        fx.removeEntry(clip_,id_);
        saved_=std::move(state);
        return true;
    }
    Lookup lookup_;
    Close close_;
    Operation op_;
    ClipID clip_;
    juce::String id_;
    int slot_,to_;
    bool alreadyAdded_;
    ClipRegionPluginCore::EntryStateSnapshot saved_;
};
}
