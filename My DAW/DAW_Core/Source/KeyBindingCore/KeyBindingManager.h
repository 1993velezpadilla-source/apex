#pragma once
#include "KeyBindingProfile.h"
#include "../ActionCore/ActionManager.h"
#include "../ShortcutCore/ShortcutProfileManager.h"
#include "../ShortcutCore/PlatformStyleManager.h"

namespace DAW {

class KeyBindingManager
{
public:
    static KeyBindingManager& getInstance()
    {
        static KeyBindingManager instance;
        return instance;
    }

    bool loadProfile(const juce::String& name)
    {
        return profiles().setActiveByName(name.equalsIgnoreCase("DAW Core") ? "APEX" : name);
    }

    void setProfile(const KeyBindingProfile& profile) { profiles().setCustom(profile); }
    const KeyBindingProfile& getActiveProfile() const { return profiles().activeBindings(); }
    juce::StringArray getProfileNames() const { return profiles().getProfileNames(); }

    static bool focusAcceptsShortcuts(const juce::KeyPress& key = {})
    {
        if (juce::Component::getCurrentlyModalComponent() != nullptr) return false;
        for (auto* c = juce::Component::getCurrentlyFocusedComponent(); c; c = c->getParentComponent())
        {
            if (dynamic_cast<juce::TextInputTarget*>(c) || c->getProperties().contains("apexKeyboardReference"))
                return false;
           #if JUCE_MODULE_AVAILABLE_juce_audio_processors
            // Preserve the global transport space bar in floating plugins.
            if (dynamic_cast<juce::AudioProcessorEditor*>(c)
                && !(key.getKeyCode() == juce::KeyPress::spaceKey && !key.getModifiers().isAnyModifierKeyDown()))
                return false;
           #endif
        }
        return true;
    }

    ActionID resolve(const juce::KeyPress& key, const juce::String& context = "global") const
    {
        ActionID fallback = ActionID::None;
        for (const auto& b : getActiveProfile().bindings)
        {
            if (!b.matches(key)) continue;
            if (b.context == context) return b.action;
            if (b.context == "global") fallback = b.action;
        }
        return fallback;
    }

    bool handleKeyPress(const juce::KeyPress& key, const juce::String& context = "global")
    {
        if (!focusAcceptsShortcuts(key)) return false;
        const auto action = resolve(key, context);
        if (action == ActionID::None) return false;
        ActionManager::getInstance().dispatch(action);
        return true;
    }

    std::vector<std::pair<KeyBinding, KeyBinding>> detectConflicts() const
    {
        std::vector<std::pair<KeyBinding, KeyBinding>> conflicts;
        const auto& bindings = getActiveProfile().bindings;
        for (size_t i = 0; i < bindings.size(); ++i)
            for (size_t j = i + 1; j < bindings.size(); ++j)
                if (bindings[i].context == bindings[j].context && bindings[i].matches(bindings[j].key))
                    conflicts.emplace_back(bindings[i], bindings[j]);
        return conflicts;
    }

    juce::String getKeyDescription(ActionID action) const
    {
        for (const auto& b : getActiveProfile().bindings)
            if (b.action == action)
                return PlatformStyleManager::getInstance().translateShortcut(b.description());
        return {};
    }

private:
    static ShortcutProfileManager& profiles() { return ShortcutProfileManager::getInstance(); }
    KeyBindingManager() = default;
    JUCE_DECLARE_NON_COPYABLE(KeyBindingManager)
};

} // namespace DAW
