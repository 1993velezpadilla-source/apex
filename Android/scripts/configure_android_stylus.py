"""Enable one independent JUCE pen source in the pinned Android exporter."""
from pathlib import Path


def replace(text: str, before: str, after: str) -> str:
    if text.count(before) != 1:
        raise ValueError("Unexpected JUCE stylus integration point: " + before.splitlines()[0])
    return text.replace(before, after, 1)


def configure_stylus(gui: Path) -> None:
    native = gui / "native"
    sources = Path(__file__).resolve().parents[1] / "Source"

    # Projucer includes javaopt/app with JuceActivity. JNIClassBase checks
    # that class loader before falling back to the embedded stock DEX.
    view = "app/com/rmsl/juce/ComponentPeerView.java"
    java = (native / "java" / view).read_text(encoding="utf-8")
    java = replace(java, "import android.view.MotionEvent;",
                   "import android.view.MotionEvent;\nimport android.view.PointerIcon;")
    start = java.index("    @FunctionalInterface\n    private interface MouseHandler")
    end = java.index("    //====", java.index("    public boolean onHoverEvent", start))
    java = java[:start] + (sources / "ApexAndroidStylus.java.inc").read_text(encoding="utf-8") + "\n" + java[end:]
    java = replace(java, "        handleAppPaused (host);",
                   "        apexCancelPen(android.os.SystemClock.uptimeMillis());\n"
                   "        if (host != 0) handleAppPaused (host);")
    java = replace(java, "        setVisibility (b ? VISIBLE : INVISIBLE);",
                   "        if (!b) apexCancelPen(android.os.SystemClock.uptimeMillis());\n"
                   "        setVisibility (b ? VISIBLE : INVISIBLE);")
    output = native / "javaopt" / view
    if not (output.parent / "JuceActivity.java").is_file():
        raise ValueError("Missing JUCE app Java source set")
    output.write_text(java, encoding="utf-8")
    (native / "ApexAndroidStylus.h").write_bytes((sources / "ApexAndroidStylus.h").read_bytes())

    def patch(path: str, marker: str, substitutions: list[tuple[str, str]]) -> None:
        file = gui / path
        code = file.read_text(encoding="utf-8")
        if marker in code:
            return
        for before, after in substitutions:
            code = replace(code, before, after)
        file.write_text(code, encoding="utf-8")

    # JUCE's lazy path creates a pen at index 0 and drops its first event.
    # Match iOS: keep real finger IDs and let the pen retain its own position.
    patch("detail/juce_MouseInputSourceList.h", "addSource (100,", [
        ("        addSource (0, mainMouseInputType);", """\
        addSource (0, mainMouseInputType);
       #if JUCE_ANDROID
        addSource (100, MouseInputSource::InputSourceType::pen);
       #endif""")])
    patch("detail/juce_MouseInputSourceImpl.h", "return lastPointerState.position;", [
        ("        return unboundedMouseOffset + (inputType", """\
       #if JUCE_ANDROID
        if (inputType == MouseInputSource::InputSourceType::pen)
            return lastPointerState.position;
       #endif
        return unboundedMouseOffset + (inputType"""),
        ("        enable = enable && isDragging();", """\
       #if JUCE_ANDROID
        if (inputType == MouseInputSource::InputSourceType::pen) return;
       #endif
        enable = enable && isDragging();""")])
    patch("mouse/juce_MouseInputSource.cpp", "#if JUCE_ANDROID\n    return isMouse();", [
        ("bool MouseInputSource::canDoUnboundedMovement() const noexcept                  { return ! isTouch(); }",
         """\
bool MouseInputSource::canDoUnboundedMovement() const noexcept
{
   #if JUCE_ANDROID
    return isMouse();
   #else
    return ! isTouch();
   #endif
}""")])
    # JUCE tests the *previous* button state on mouseUp. A pen cancelled
    # over a pressed control must reset its state without firing onClick.
    patch("buttons/juce_Button.cpp", "apexPencilCancelled", [
        ("    if (wasDown && wasOver && ! triggerOnMouseDown)", """\
   #if JUCE_ANDROID
    if (e.source.isPen() && bool (getProperties()["apexPencilCancelled"])) return;
   #endif
    if (wasDown && wasOver && ! triggerOnMouseDown)""")])

    peer = "native/juce_Windowing_android.cpp"
    hover = '    CALLBACK (generatedCallback<&AndroidComponentPeer::mouseCallbackWrapper<&AndroidComponentPeer::handleAccessibilityHoverCallback>>'
    mouse_down = "    void handleMouseDownCallback (int index, Point<float> sysPos, int64 time)"
    patch(peer, '#include "ApexAndroidStylus.h"', [
        ("namespace juce\n{", "#include <android/input.h>\n\nnamespace juce\n{"),
        (mouse_down, '#include "ApexAndroidStylus.h"\n\n' + mouse_down),
        ("        env->CallVoidMethod (view, ComponentPeerView.clear);",
         "        apexForgetPen();\n        env->CallVoidMethod (view, ComponentPeerView.clear);"),
        ("        if (touchesDown == 0)", "        if (touchesDown == 0 && ! apexHasPenContact())"),
        (hover, hover.replace("handleAccessibilityHoverCallback", "handleApexPenCallback")
         + ', "handleApexPen", "(JIFFJ)V") ' + '\\' + '\n' + hover)])
