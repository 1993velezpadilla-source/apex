#pragma once
#include <JuceHeader.h>
#include "../UICore/ApexSelectionSheet.h"
#include "../UICore/ApexMessageDialog.h"

namespace DAW::presets
{
using Sheet = UI::ApexSelectionSheet;
using Safe = juce::Component::SafePointer<juce::Component>;
using Action = std::function<void(juce::Component&, bool)>;
using Apply = std::function<void(juce::ValueTree)>;

class Buttons final : public juce::Component
{
public:
    Action invoke;
    Buttons()
    {
        addAndMakeVisible(save);
        addAndMakeVisible(load);
        save.onClick = [this]
        {
            if (load.isVisible()) { run(true); return; }
            Safe self(this);
            Sheet::show(*this, "PRESETS", {{1,"Save Preset",{}},{2,"Load Preset",{}}},
                [self](int id)
                {
                    if (self && (id == 1 || id == 2))
                        static_cast<Buttons*>(self.getComponent())->run(id == 1);
                }, 0, false, true);
        };
        load.onClick = [this] { run(false); };
        save.setTooltip("Save Preset");
        load.setTooltip("Load Preset");
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(1, 2);
        const bool pair = getWidth() >= 92;
        load.setVisible(pair);
        save.setButtonText(pair ? (getWidth() >= 184 ? "Save Preset" : "Save") : "Presets");
        load.setButtonText(getWidth() >= 184 ? "Load Preset" : "Load");
        save.setBounds(r.removeFromLeft(pair ? r.getWidth()/2 : r.getWidth()).reduced(1,0));
        load.setBounds(r.reduced(1,0));
    }
private:
    juce::TextButton save, load;
    void run(bool store) { if (invoke) invoke(*this,store); }
};

inline void error(juce::Component& anchor, juce::String message)
{
    UI::ApexMessageDialog::show(anchor,"APEX Presets",std::move(message));
}

inline juce::String key(const juce::PluginDescription& d)
{
    return d.pluginFormatName + "/" + d.manufacturerName + "/" + d.name + "/"
         + juce::String(d.uniqueId) + "/" + juce::String(d.deprecatedUid);
}

struct Library
{
    juce::File dir;
    juce::String scope;
    explicit Library(const juce::String& id, juce::File root = juce::File::getSpecialLocation(
        juce::File::userApplicationDataDirectory).getChildFile("DAW_Core").getChildFile("Presets"))
      : dir(root.getChildFile(id == "FX" ? "FX" : "Plugin-" + juce::String::toHexString(id.hashCode64()))), scope(id) {}

    static bool validName(const juce::String& name)
    {
        return name.isNotEmpty() && name.length() <= 64 && name == name.trim()
            && name == juce::File::createLegalFileName(name) && !name.endsWithChar('.')
            && !name.containsAnyOf("/\\:<>|?*\"") && !name.containsAnyOf("\r\n\t");
    }
    juce::File path(const juce::String& name) const { return dir.getChildFile("p-" + name + ".apexpreset"); }

    bool store(const juce::String& name, const juce::ValueTree& data) const
    {
        if (!validName(name) || !data.isValid() || dir.createDirectory().failed()) return false;
        juce::ValueTree document("ApexPreset");
        document.setProperty("version",1,nullptr);
        document.setProperty("scope",scope,nullptr);
        document.addChild(data.createCopy(),-1,nullptr);
        juce::TemporaryFile pending(path(name));
        {
            auto stream = pending.getFile().createOutputStream();
            if (!stream || stream->failedToOpen()) return false;
            document.writeToStream(*stream);
            stream->flush();
            if (stream->getStatus().failed()) return false;
        }
        return pending.overwriteTargetFileWithTemporary();
    }

    juce::ValueTree read(const juce::File& file) const
    {
        if (file.getParentDirectory() != dir || !file.existsAsFile()) return {};
        auto stream = file.createInputStream();
        if (!stream) return {};
        const auto doc = juce::ValueTree::readFromStream(*stream);
        if (!doc.hasType("ApexPreset") || int(doc["version"]) != 1 || doc["scope"].toString() != scope
            || doc.getNumChildren() != 1) return {};
        auto data = doc.getChild(0);
        return data.hasType(scope == "FX" ? "PluginChain" : "Plugin") ? data.createCopy() : juce::ValueTree();
    }
};

inline void save(juce::Component& anchor, const juce::String& scope, const juce::ValueTree& state)
{
    auto* dialog = new juce::AlertWindow("Save Preset", scope == "FX" ? "Entire FX chain" : "Current plugin",
                                         juce::MessageBoxIconType::NoIcon,&anchor);
    dialog->addTextEditor("name","","Preset name");
    dialog->getTextEditor("name")->setInputRestrictions(64);
    dialog->addButton("Save",1,juce::KeyPress(juce::KeyPress::returnKey));
    dialog->addButton("Cancel",0,juce::KeyPress(juce::KeyPress::escapeKey));
    Safe owner(&anchor);
    const Library library(scope);
    dialog->enterModalState(true,juce::ModalCallbackFunction::create([owner,dialog,library,state](int result)
    {
        if (!owner || result != 1) return;
        const auto name = dialog->getTextEditorContents("name").trim();
        if (!Library::validName(name)) { error(*owner,"Enter a valid preset name without file path characters."); return; }
        auto write = [owner,library,name,state](int choice)
        {
            if (owner && choice == 1 && !library.store(name,state)) error(*owner,"Could not save the preset.");
        };
        if (library.path(name).existsAsFile())
            UI::ApexMessageDialog::show(*owner,"Replace preset?",name,"Replace","Cancel",write);
        else write(1);
    }),true);
}

inline void load(juce::Component& anchor, const juce::String& scope, Apply apply)
{
    const Library library(scope);
    auto files = library.dir.findChildFiles(juce::File::findFiles,false,"p-*.apexpreset");
    files.sort();
    if (files.isEmpty()) { error(anchor,"No saved presets yet."); return; }
    std::vector<Sheet::Choice> choices;
    for (const auto& file : files)
        choices.push_back({int(choices.size())+1,file.getFileNameWithoutExtension().substring(2),
                          scope == "FX" ? "Replace the current FX chain" : "Current plugin"});
    Safe owner(&anchor);
    Sheet::show(anchor,"LOAD PRESET",std::move(choices),[owner,library,files,apply](int id)
    {
        if (!owner || id <= 0 || id > files.size()) return;
        auto data = library.read(files[id-1]);
        if (!data.isValid()) { error(*owner,"Preset is damaged or incompatible."); return; }
        apply(data);
    });
}

inline void savePlugin(juce::Component& anchor, const juce::String& scope, const juce::MemoryBlock& block)
{
    if (!block.getSize()) { error(anchor,"This plugin did not return a restorable preset."); return; }
    juce::ValueTree state("Plugin");
    state.setProperty("data",juce::var(block),nullptr);
    save(anchor,scope,state);
}
}
