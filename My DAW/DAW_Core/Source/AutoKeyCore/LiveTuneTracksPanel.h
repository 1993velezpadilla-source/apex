#pragma once
#include "../QuickTrackCore/QuickWorkflowPopup.h"

namespace APEX::AutoKey {
class LiveTuneTracksPanel final : public juce::Component {
public:
    struct Row { juce::String id, name; };
    using Requests = std::vector<DAW::QuickWorkflowRequest>;
    using Apply = std::function<bool(const juce::StringArray&, const Requests&)>;

    LiveTuneTracksPanel(const std::vector<Row>& rows, DAW::QuickWorkflowCore& core, Apply apply)
        : roles(core), applyTracks(std::move(apply))
    {
        for (auto* button : {&choose, &all, &create}) addAndMakeVisible(button);
        choose.onClick = [this] { showAll = false; showNew = false; refresh(); };
        all.onClick = [this] { showAll = true; showNew = false; refresh(); };
        create.onClick = [this] { showNew = true; refresh(); };
        for (const auto& row : rows) {
            auto* box = boxes.add(new DAW::UI::PickerControl<juce::ToggleButton>(row.name));
            box->setComponentID(row.id);
            box->onClick = [this,box] {
                if (box->getToggleState()) chosen.addIfNotAlreadyThere(box->getComponentID());
                else chosen.removeString(box->getComponentID());
                refresh();
            };
            list.addAndMakeVisible(box);
        }
        std::vector<const DAW::QuickTrackRole*> catalog;
        for (const auto& role : DAW::QuickWorkflowRoleCatalog::trackRoles()) catalog.push_back(&role);
        roles.setRoles(catalog, DAW::QuickWorkflowTab::QuickTrack);
        roles.onCreateVariant = [this](const auto& role, const auto& name, int count) {
            return applyTracks(selectedIds(), {{&role,count,name}});
        };
        roles.onCreate = [this](const auto& role, int count) { return roles.onCreateVariant(role,{},count); };
        roles.onColorRequest = [this,&core](const auto& role, auto screenBounds) {
            juce::CallOutBox::launchAsynchronously(std::make_unique<DAW::QuickTrackRoleColorPicker>(core.builder(),role),
                                                  getLocalArea(nullptr,screenBounds),this);
        };
        roles.onCountChanged = [this] { refresh(); };
        viewport.setScrollBarsShown(true,false);
        addAndMakeVisible(viewport);
        addAndMakeVisible(confirm);
        confirm.onClick = [this] {
            Requests requests;
            for (auto* card : roles.getCards())
                if (card->getCount()>0) requests.push_back({&card->getRole(),card->getCount(),card->variantName()});
            if (applyTracks(selectedIds(),requests))
                if (auto* popup=findParentComponentOfClass<juce::CallOutBox>()) popup->dismiss();
        };
        refresh();
    }
    ~LiveTuneTracksPanel() override { viewport.setViewedComponent(nullptr,false); }
    void resized() override {
        auto area=getLocalBounds().reduced(6);
        auto modes=area.removeFromTop(42);
        const int w=modes.getWidth()/3;
        choose.setBounds(modes.removeFromLeft(w)); all.setBounds(modes.removeFromLeft(w)); create.setBounds(modes);
        confirm.setBounds(area.removeFromBottom(44)); viewport.setBounds(area);
        int width=juce::jmax(1,area.getWidth()-viewport.getScrollBarThickness());
        list.setSize(width,boxes.size()*44);
        for (int i=0;i<boxes.size();++i) boxes[i]->setBounds(0,i*44,width,44);
        roles.setSize(width,roles.getHeight());
    }
private:
    juce::StringArray selectedIds() const {
        if (!showAll) return chosen;
        juce::StringArray ids;
        for (auto* box:boxes) ids.add(box->getComponentID());
        return ids;
    }
    void refresh() {
        auto* view = showNew ? static_cast<juce::Component*>(&roles) : &list;
        if (viewport.getViewedComponent()!=view) {
            viewport.touch.cancel();
            viewport.setViewedComponent(view,false);
            viewport.setViewPosition(0,0);
        }
        choose.setToggleState(!showNew && !showAll,juce::dontSendNotification);
        all.setToggleState(!showNew && showAll,juce::dontSendNotification);
        create.setToggleState(showNew,juce::dontSendNotification);
        for (auto* box:boxes) {
            box->setToggleState(showAll || chosen.contains(box->getComponentID()),juce::dontSendNotification);
            box->setEnabled(!showAll);
        }
        const int existing=selectedIds().size(), queued=roles.totalQueued();
        confirm.setEnabled(existing+queued>0);
        confirm.setButtonText(queued ? "Create "+juce::String(queued)+"  /  Tune "+juce::String(existing+queued)
                                    : "Apply Live Tune to "+juce::String(existing)+(existing==1?" track":" tracks"));
    }
    bool showAll=false, showNew=false;
    juce::StringArray chosen;
    juce::TextButton choose{"Choose"}, all{"All tracks"}, create{"Create new"}, confirm;
    juce::Component list;
    juce::OwnedArray<juce::ToggleButton> boxes;
    DAW::QuickWorkflowRoleList roles;
    DAW::UI::PickerViewport viewport;
    Apply applyTracks;
};
}
