// Included inside AndroidComponentPeer in the Android JUCE checkout.
// Android sends both screen coordinates and time in the same units as
// JUCE's existing touch callbacks. Only contact owns the primary button.
inline static WeakReference<AndroidComponentPeer> apexPenPeer;
bool apexPenDown = false;
Point<float> apexLastContact;

static bool apexHasPenContact() noexcept
{
    return apexPenPeer != nullptr && apexPenPeer->apexPenDown;
}

void apexForgetPen()
{
    if (apexPenPeer.get() != this) return;
    apexPenPeer = nullptr;
    if (apexPenDown && touchesDown == 0)
        ModifierKeys::currentModifiers = ModifierKeys::currentModifiers.withoutMouseButtons();
    apexPenDown = false;
}

static Component* apexPenCancellationTarget()
{
    for (const auto& source : Desktop::getInstance().getMouseSources())
        if (source.isPen())
        {
            // While dragging JUCE keeps the component that received the
            // down, even when the pen leaves that component's bounds.
            auto* target = source.getComponentUnderMouse();
            for (auto* c = target; c != nullptr; c = c->getParentComponent())
                if (dynamic_cast<Button*> (c) != nullptr || bool (c->getProperties()["apexPencilAutomation"]))
                    return c;
            return target;
        }
    return nullptr;
}

void handleApexPenCallback (int action, Point<float> sysPos, int64 time)
{
    const auto send = [this, time] (Point<float> pos, ModifierKeys mods)
    {
        handleMouseEvent (MouseInputSource::InputSourceType::pen, pos, mods,
                          MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
                          time, {});
    };
    const auto released = ModifierKeys::currentModifiers.withoutMouseButtons();
    WeakReference self { this };

    if (action == AMOTION_EVENT_ACTION_HOVER_EXIT)
    {
        // Another peer may already be displaying the same stylus.
        if (apexPenPeer.get() != this || apexPenDown) return;
        apexForgetPen();
        send (MouseInputSource::offscreenMousePos, released);
        return;
    }

    if (action == AMOTION_EVENT_ACTION_HOVER_ENTER || action == AMOTION_EVENT_ACTION_HOVER_MOVE)
    {
        if (touchesDown != 0 || apexHasPenContact()) return;
        apexPenPeer = this;
        lastMousePos = Desktop::getInstance().getDisplays().physicalToLogical (sysPos);
        send (globalToLocal (lastMousePos), released);
        return;
    }

    if (action == AMOTION_EVENT_ACTION_DOWN)
    {
        if (apexHasPenContact()) return;
        apexPenPeer = this;
    }
    else if (apexPenPeer.get() != this || ! apexPenDown)
        return;

    // A cancelled event has no trustworthy coordinates. Do not jump the
    // control to (0,0) on focus loss or when a palm interrupts the stroke.
    if (action != AMOTION_EVENT_ACTION_CANCEL)
        apexLastContact = Desktop::getInstance().getDisplays().physicalToLogical (sysPos);
    lastMousePos = apexLastContact;
    const auto pos = globalToLocal (lastMousePos);

    if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
    {
        Component::SafePointer<Component> cancelled;
        if (action == AMOTION_EVENT_ACTION_CANCEL)
        {
            cancelled = apexPenCancellationTarget();
            if (cancelled != nullptr) cancelled->getProperties().set ("apexPencilCancelled", true);
        }
        apexForgetPen();
        send (pos, released);
        if (cancelled != nullptr) cancelled->getProperties().remove ("apexPencilCancelled");
        if (self != nullptr && apexPenPeer == nullptr)
            send (MouseInputSource::offscreenMousePos, released);
        return;
    }

    if (action == AMOTION_EVENT_ACTION_DOWN)
    {
        // Match JUCE's initial mouse-enter before mouse-down. Callbacks can
        // destroy the peer, e.g. dismissing a popup underneath the pen.
        send (pos, released);
        if (self == nullptr || apexPenPeer.get() != this) return;
        apexPenDown = true;
    }
    ModifierKeys::currentModifiers = released.withFlags (ModifierKeys::leftButtonModifier);
    send (pos, ModifierKeys::currentModifiers);
}
