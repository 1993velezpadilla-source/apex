#pragma once
#include "../My DAW/DAW_Core/Source/PluginHostCore/PluginInstanceCore.h"
#include "../My DAW/DAW_Core/Source/VocalTuneUI/ApexTuneEditorComponent.h"
#include "../My DAW/DAW_Core/Source/PluginHostCore/ApexNativePluginFormat.h"

// Simulator only. Use the mounted DAW peer, not a standalone geometry mock.
// Hit-test in parent and screen coordinates before and after changing size.
static juce::String checkVocalTuneHost(juce::Component& root)
{
    using Window = DAW::PluginInstanceCore::PluginEditorWindow;
    auto content = std::make_unique<apex::vocaltune::ApexTuneEditorComponent>();
    juce::Component::SafePointer<juce::Component> view(content.get());
    DAW::PluginInstanceCore slot(DAW::ApexNativePluginFormat::createVocalTuneRegion(std::move(content)));
    slot.openRegionEditor(&root);
    auto* window = dynamic_cast<Window*>(slot.getEditorWindowComponent());
    if (!window || !view || window->getPeer() != root.getPeer() || !window->isShowing())
        return "missing mounted editor";
    for (int pass = 0; pass < 3; ++pass)
    {
        if (pass) window->maximiseButtonPressed();
        const auto safe = window->embeddedArea();
        if (!safe.contains(window->getBounds()) || (pass != 1 && safe != window->getBounds()))
            return "unsafe editor bounds";
        int count = 0;
        for (auto* child : view->getChildren())
        {
            auto* b = dynamic_cast<juce::Button*>(child);
            if (!b || !b->isVisible()) continue;
            const auto label = b->getButtonText();
            if (label != "Play" && label != "Controls" && label != "Loop" && label != "Done") continue;
            const auto point = root.getLocalPoint(nullptr, b->getScreenBounds().getCentre());
            if (root.getComponentAt(point) != b) return "misdirected " + label;
            ++count;
        }
        if (count != 4) return "incomplete controls";
    }
    slot.closeEditor();
    if (view || slot.isEditorCreated()) return "session did not close";
    return {};
}
