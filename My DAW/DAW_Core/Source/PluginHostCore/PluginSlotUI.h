#pragma once
#include <JuceHeader.h>
#include "../ApexHoldRipple.h"
#include "../ThemeCore/Theme.h"
#include "../PluginHostCore/PluginChainCore.h"
#include "../PluginHostCore/PluginInstanceCore.h"
#include "../PluginHostCore/PluginHostingProductPolicyCore.h"
#include "../PluginHostCore/PluginScannerCore.h"
#include "../UICore/ApexRadialContextMenu.h"
#include "PluginPickerSheet.h"

namespace DAW {

/**
 * PluginSlotUI
 *
 * Nucleus: a single insert slot widget for the mixer strip.
 * - Empty slot: click → browse and load a plugin
 * - Loaded slot: click → open editor, right-click → bypass / remove
 *
 * Lives inside MixerStrip. One per chain slot (up to PluginChainCore::kMaxSlots).
 */
class PluginSlotUI : public juce::Component
{
public:
    static constexpr int kSlotH = 18;

    PluginSlotUI(int slotIndex, PluginChainCore& chain, PluginScannerCore& scanner)
        : slotIndex_(slotIndex), chain_(chain), scanner_(scanner) {}

    void paint(juce::Graphics& g) override
    {
        auto& t = Theme::getInstance();
        auto  b = getLocalBounds().toFloat().reduced(1.f, 1.f);
        bool  hasPlugin = chain_.hasPlugin(slotIndex_);

        // Slot background
        g.setColour(hasPlugin
            ? (hovered_ ? t.colors.surface.brighter(0.15f) : t.colors.surface)
            : (hovered_ ? t.colors.backgroundDark.brighter(0.08f) : t.colors.backgroundDark));
        g.fillRoundedRectangle(b, 3.f);

        g.setColour(hasPlugin ? t.colors.accent.withAlpha(0.4f) : t.colors.border.withAlpha(0.25f));
        g.drawRoundedRectangle(b, 3.f, 1.f);

        if (hasPlugin)
        {
            auto* slot = chain_.getSlot(slotIndex_);
            bool  bypassed = slot && slot->isEffectBypassed();

            // Bypass indicator stripe
            if (bypassed)
            {
                g.setColour(juce::Colour(0xFFFF9500).withAlpha(0.7f));
                g.fillRect(b.getX(), b.getY(), 3.f, b.getHeight());
            }
            else
            {
                g.setColour(t.colors.accent.withAlpha(0.8f));
                g.fillRect(b.getX(), b.getY(), 3.f, b.getHeight());
            }

            // Plugin name
            juce::String name = slot ? slot->getName() : "Plugin";
            g.setColour(bypassed ? t.colors.textDisabled : t.colors.text);
            g.setFont(juce::Font(9.5f));
            auto nameArea = b.withTrimmedLeft(6.f);
            const bool sandboxed = slot != nullptr && slot->isSandboxed();
            if (sandboxed)
            {
                auto badge = nameArea.removeFromRight(30.f).reduced(1.f, 3.f);
                g.setColour(t.colors.accent.withAlpha(0.25f));
                g.fillRoundedRectangle(badge, 3.f);
                g.setColour(t.colors.accent);
                g.setFont(juce::Font(7.5f, juce::Font::bold));
                g.drawText("SBX", badge, juce::Justification::centred);
                g.setFont(juce::Font(9.5f));
            }
            g.drawText(name, nameArea, juce::Justification::centredLeft, true);
        }
        else
        {
            // Empty slot: "+" hint
            g.setColour(t.colors.textSecondary.withAlpha(0.4f));
            g.setFont(juce::Font(9.f));
            g.drawText("+ insert", b.withTrimmedLeft(4.f), juce::Justification::centredLeft);
        }
    }

    void mouseEnter(const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

    void mouseDown(const juce::MouseEvent& e) override
    {
        cancelPress();
        if (!isEnabled() || juce::Desktop::getInstance().getNumDraggingMouseSources() > 1) return;
        if (e.mods.isPopupMenu() && chain_.hasPlugin(slotIndex_))
        {
            showContextMenu(e.getScreenPosition());
            return;
        }

        // Apple Pencil and touch both use stable pointer routing; a finger
        // down is NOT a click until released within slop. Press and hold
        // exposes the same actions as a mouse right-click.
        const auto input = e.source.getType();
        if (input == juce::MouseInputSource::InputSourceType::touch
            || input == juce::MouseInputSource::InputSourceType::pen)
        {
            directSource_ = e.source.getIndex();
            directDownScreen_ = e.getScreenPosition();
            // An empty slot only browses. It has no secondary action to signal.
            if (chain_.hasPlugin(slotIndex_)) ripple_.begin(e,holdMs,dragSlop);
            return;
        }
        activateSlot();
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!withinPress(e)) cancelPress();
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        const bool activate = withinPress(e) && isShowing() && isEnabled();
        cancelPress();
        if (!activate) return;
        if (e.getLengthOfMousePress() >= holdMs && chain_.hasPlugin(slotIndex_))
            showContextMenu(directDownScreen_);
        else
            activateSlot();
    }

    void visibilityChanged() override
    {
        if (!isShowing()) cancelPress();
    }

private:
    bool withinPress(const juce::MouseEvent& e) const
    {
        return directSource_ == e.source.getIndex()
            && juce::Desktop::getInstance().getNumDraggingMouseSources() <= 1
            && e.getScreenPosition().getDistanceFrom(directDownScreen_) <= dragSlop;
    }
    void cancelPress()
    {
        directSource_ = -1;
        ripple_.cancel();
    }

    void activateSlot()
    {
        if (chain_.hasPlugin(slotIndex_))
        {
            if (auto* slot = chain_.getSlot(slotIndex_))
                slot->openEditor(getTopLevelComponent());
        }
        else showPluginBrowser();
    }

    static constexpr int holdMs = 550, dragSlop = 9;
    int directSource_ = -1;
    ::apex::HoldRipple ripple_;
    juce::Point<int> directDownScreen_;

    int               slotIndex_;
    PluginChainCore&  chain_;
    PluginScannerCore& scanner_;
    bool              hovered_ = false;

    void showPluginBrowser(
        PluginExecutionMode requestedMode = PluginExecutionMode::InProcess,
        bool preserveCurrentMode = false)
    {
        if (requestedMode == PluginExecutionMode::Sandboxed
            && ! PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
        {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::WarningIcon,
                "Plugin Hosting Unavailable",
                PluginHostingProductPolicyCore::kSandboxDisabledMessage);
            return;
        }

        auto finalVisibleCount = scanner_.ensureBrowserVisibleDataReady("PluginSlotUI::showPluginBrowser");
        auto& known = scanner_.getKnownPlugins();
        const auto& list = known.getTypes();
        if (list.isEmpty())
        {
            PluginScanAuditLogCore::appendLine(
                "plugin_ui_flow.log",
                "PluginSlotUI::showPluginBrowser noPluginsPopup"
                    " scannerId=0x" + juce::String::toHexString((juce::int64) reinterpret_cast<uintptr_t>(&scanner_))
                    + " cacheCount=" + juce::String(scanner_.getCache().getCount())
                    + " knownCount=" + juce::String(scanner_.getKnownPlugins().getNumTypes())
                    + " browserFeedCount=" + juce::String(finalVisibleCount)
                    + " panelItemCount=unavailable"
                    + " scanRunning=" + juce::String(scanner_.isScanning() ? 1 : 0));
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::InfoIcon,
                "No Plugins Found",
                "No VST3 plugins have been scanned.\nGo to Settings -> Scan Plugins to find installed plugins.");
            return;
        }

        auto* chainPtr   = &chain_;
         auto* scannerPtr = &scanner_;
         int capturedSlot = slotIndex_;

        juce::Component::SafePointer<PluginSlotUI> safeThis(this);
        PluginPickerSheet::show(*this,list,
             [safeThis, chainPtr, scannerPtr, capturedSlot,
              original=chain_.getSlot(capturedSlot) ? chain_.getSlot(capturedSlot)->getPluginInstanceId() : juce::String(),
             #if JUCE_IOS && JUCE_PLUGINHOST_AU
              weakChain=chain_.weak_from_this(),
             #endif
              requestedMode, preserveCurrentMode](const juce::PluginDescription& desc)
             {
                if (!safeThis) return;
               #if JUCE_IOS && JUCE_PLUGINHOST_AU
                auto chain = weakChain.lock();
                if (!chain) return;
               #endif
                auto* current = chainPtr->getSlot(capturedSlot);
                if (current ? current->getPluginInstanceId() != original : original.isNotEmpty()) return;
               #if JUCE_IOS && JUCE_PLUGINHOST_AU
                if (PluginChainCore::isAudioUnit(desc))
                {
                    chain->loadAudioUnitAsync(current ? capturedSlot : -1, desc, scannerPtr->getFormatManager(),
                        [safeThis, weakChain](int index, juce::String error)
                        {
                            auto destination = weakChain.lock();
                            if (!destination || !safeThis) return;
                            safeThis->repaint();
                            if (index < 0)
                                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                                     "AUv3 Load Failed", error);
                            else if (auto* slot = destination->getSlot(index))
                                slot->openEditor(safeThis->getTopLevelComponent());
                        });
                    return;
                }
               #endif
                 juce::String err;
                 PluginInsertOptions insertOptions;
                 insertOptions.executionMode = requestedMode;
                 if (preserveCurrentMode && current)
                     insertOptions.executionMode = current->getExecutionMode();
                   if (insertOptions.executionMode == PluginExecutionMode::Sandboxed
                       && ! PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
                   {
                       juce::AlertWindow::showMessageBoxAsync(
                           juce::MessageBoxIconType::WarningIcon,
                           "Plugin Hosting Unavailable",
                           PluginHostingProductPolicyCore::kSandboxDisabledMessage);
                       return;
                   }
                  const bool loaded = chainPtr->loadPlugin(
                     capturedSlot, desc, insertOptions,
                     scannerPtr->getFormatManager(), err);
                if (!loaded)
                {
                    juce::AlertWindow::showMessageBoxAsync(
                        juce::MessageBoxIconType::WarningIcon,
                        "Plugin Load Error", err);
                }
                else if (safeThis)
                {
                    if (auto* slot = chainPtr->getSlot(capturedSlot))
                        slot->openEditor(safeThis->getTopLevelComponent());
                }
                if (safeThis) safeThis->repaint();
            }, {}, PluginPickerSheet::trackReload(*this, scanner_));
    }

    void showContextMenu(juce::Point<int> screenPos = {})
    {
        if (screenPos.isOrigin()) screenPos = getScreenBounds().getCentre();
        auto* slot = chain_.getSlot(slotIndex_);
        if (!slot) return;

        juce::PopupMenu menu;
        bool bypassed = slot->isEffectBypassed();

        juce::Component::SafePointer<PluginSlotUI> safeThis(this);
        {
            juce::PopupMenu::Item b("Bypass");
            b.isTicked = bypassed;
            b.action = [safeThis, expectedId = slot->getPluginInstanceId()]
            {
                if (!safeThis) return;
                auto* current = safeThis->chain_.getSlot(safeThis->slotIndex_);
                if (!current || current->getPluginInstanceId() != expectedId) return;
                safeThis->chain_.editSlotBypassed(safeThis->slotIndex_, !current->isEffectBypassed());
                if (safeThis) safeThis->repaint();
            };
            menu.addItem(b);
        }
        if (slot->hasEditor())
        {
            menu.addItem(10, "Open Editor");
        }
        menu.addSeparator();
         const bool keepModeAllowed =
             PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled
             || slot->getExecutionMode() != PluginExecutionMode::Sandboxed;
        menu.addItem(30, "Replace (Keep Mode)", keepModeAllowed);
        menu.addItem(31, "Replace In Process");
        if (PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
            menu.addItem(32, "Replace Sandboxed");
        menu.addSeparator();
        menu.addItem(20, "Remove Plugin");

        ApexRadialContextMenu::show(std::move(menu), this,
            screenPos, [safeThis, expectedId = slot->getPluginInstanceId()](int result)
             {
                 if (!safeThis) return;
                 auto* current = safeThis->chain_.getSlot(safeThis->slotIndex_);
                 if (!current || current->getPluginInstanceId() != expectedId) return;
                 if (result == 30)
                 {
                     safeThis->showPluginBrowser(PluginExecutionMode::InProcess, true);
                     return;
                 }
                 if (result == 31)
                 {
                     safeThis->showPluginBrowser(PluginExecutionMode::InProcess, false);
                     return;
                 }
                  if (result == 32
                      && PluginHostingProductPolicyCore::kSandboxUserFeatureEnabled)
                  {
                      safeThis->showPluginBrowser(PluginExecutionMode::Sandboxed, false);
                      return;
                  }
                if (result == 10) current->openEditor(safeThis->getTopLevelComponent());
                else if (result == 20) { safeThis->chain_.removePlugin(safeThis->slotIndex_); if (safeThis) safeThis->repaint(); }
            });
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginSlotUI)
};

} // namespace DAW
