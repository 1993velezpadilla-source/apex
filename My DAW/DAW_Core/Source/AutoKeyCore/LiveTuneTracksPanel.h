#pragma once
#include <JuceHeader.h>

namespace APEX::AutoKey {
class LiveTuneTracksPanel final : public juce::Component {
public:
    struct Row { juce::String id, name; };
    using Apply = std::function<void(juce::StringArray, int)>;

    LiveTuneTracksPanel(const std::vector<Row>& rows, Apply apply)
    {
        for (auto* button : {&selected, &all, &create}) {
            addAndMakeVisible(button);
            button->setRadioGroupId(1);
            button->setClickingTogglesState(true);
            button->onClick = [this] { refresh(); };
        }
        selected.setToggleState(true,juce::dontSendNotification);
        viewport.setViewedComponent(&list,false);
        viewport.setScrollBarsShown(true,false);
        addAndMakeVisible(viewport);
        for (const auto& row : rows) {
            auto* box = boxes.add(new juce::ToggleButton(row.name));
            box->setComponentID(row.id);
            box->onClick = [this] { refresh(); };
            list.addAndMakeVisible(box);
        }
        count.setInputRestrictions(3,"0123456789");
        count.setText("1");
        count.onTextChange = [this] { refresh(); };
        count.setSelectAllWhenFocused(true);
        count.setKeyboardType(juce::TextInputTarget::numericKeyboard);
        label.setText("Number of new vocal tracks",juce::dontSendNotification);
        addChildComponent(label); addChildComponent(count); addAndMakeVisible(confirm);
        confirm.onClick = [this,apply=std::move(apply)] {
            juce::StringArray ids;
            if (!create.getToggleState())
                for (auto* box : boxes)
                    if (all.getToggleState() || box->getToggleState()) ids.add(box->getComponentID());
            int n=create.getToggleState()?count.getText().getIntValue():0;
            if (auto* popup=findParentComponentOfClass<juce::CallOutBox>()) popup->dismiss();
            apply(std::move(ids),n);
        };
        refresh();
    }
    void resized() override {
        auto r=getLocalBounds().reduced(6);
        auto modes=r.removeFromTop(42);
        int w=modes.getWidth()/3;
        selected.setBounds(modes.removeFromLeft(w)); all.setBounds(modes.removeFromLeft(w)); create.setBounds(modes);
        confirm.setBounds(r.removeFromBottom(42));
        viewport.setBounds(r);
        int width=juce::jmax(1,r.getWidth()-viewport.getScrollBarThickness());
        list.setSize(width,boxes.size()*40);
        for (int i=0;i<boxes.size();++i) boxes[i]->setBounds(0,i*40,width,40);
        label.setBounds(r.removeFromTop(34)); count.setBounds(r.removeFromTop(42));
    }
private:
    void refresh() {
        const bool isNew=create.getToggleState();
        count.setVisible(isNew); label.setVisible(isNew); viewport.setVisible(!isNew);
        int num=0;
        for (auto* box:boxes) {
            const bool showAll=all.getToggleState();
            if (showAll && !showingAll && box->getToggleState()) remembered.add(box->getComponentID());
            if (showAll) box->setToggleState(true,juce::dontSendNotification);
            else if (showingAll) box->setToggleState(remembered.contains(box->getComponentID()),juce::dontSendNotification);
            box->setEnabled(selected.getToggleState());
            if (box->getToggleState()) ++num;
        }
        showingAll=all.getToggleState();
        if (!showingAll) remembered.clear();
        if (isNew) num=count.getText().getIntValue();
        else if (all.getToggleState()) num=boxes.size();
        confirm.setEnabled(num>0);
        confirm.setButtonText((isNew?"Create and tune ":"Apply Live Tune to ")+juce::String(num)+(num==1?" track":" tracks"));
    }
    bool showingAll=false;
    juce::StringArray remembered;
    juce::TextButton selected{"Choose"}, all{"All tracks"}, create{"Create new"}, confirm;
    juce::Label label;
    juce::TextEditor count;
    juce::Component list;
    juce::OwnedArray<juce::ToggleButton> boxes;
    juce::Viewport viewport;
};
}
