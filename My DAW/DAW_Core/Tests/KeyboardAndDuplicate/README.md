# Keyboard profiles and track duplication

Open **Settings → Keyboard Shortcuts**. Pick a profile to activate it, filter by key or action, or use **Copy all** to share its full reference. The active profile ID is a device preference. Switching projects keeps it. Text entry, the reference page and modal sheets take priority over global shortcuts.

In the APEX profile, Ctrl+Shift+D duplicates the selected track and Ctrl+D duplicates clips. Use Cmd on Apple keyboards. The track wheel always targets the track that opened it. A track without loaded inserts duplicates immediately. Otherwise **With Plugins** copies the chain, including bypassed inserts, parameters, stored preset state and mix. **Without Plugins** makes an empty rack. Closing the chooser cancels the command. A track duplicate keeps the existing blank-lane behavior, including fresh recording and monitoring states. It never copies clips, sends or automation lanes.

## Scope and reference

The factory maps in `Source/KeyBindingCore/KeyBindingProfile.h` cover actions available in APEX. `ShortcutProfileData::reference` supplies the labels for these same bindings. Shared editing and mixer navigation remain available across the profiles. External DAWs can depend on different windows, tools, custom configurations and keyboard layouts. These maps cover common equivalents in APEX. Key combinations intercepted by the OS cannot reach the application. JUCE treats keypad digits as ordinary digits on mobile, so Pro Tools keypad 3 is omitted on mobile to avoid recording on a text-row 3. Insert is unavailable in JUCE on Apple platforms.

| Profile | Source checked for equivalents |
| --- | --- |
| FL Studio | [Image-Line keyboard and mouse shortcuts](https://www.image-line.com/fl-studio-learning/fl-studio-online-manual/html/basics_shortcuts.htm) |
| Ableton Live | [Live keyboard shortcuts](https://www.ableton.com/en/manual/live-keyboard-shortcuts/) |
| Pro Tools | [Avid shortcuts guide](https://resources.avid.com/SupportFiles/PT/Pro_Tools_Shortcuts_2025.10.pdf) |
| Logic Pro | [Apple key commands](https://support.apple.com/en-az/guide/logicpro/lgcpe8314fe2/mac) |
| REAPER | [REAPER user guide](https://dlx.reaper.fm/userguide/html/) |
| Studio One | [PreSonus key commands](https://pae-web.presonusmusic.com/downloads/products/pdf/Studio_One_6_Key_Command_Sheet.pdf) |
| Cubase | [Steinberg key commands](https://www.steinberg.help/r/cubase-pro/15.0/en/cubase_nuendo/topics/key_commands/key_commands_transport_category_c.html) |
| Cakewalk | [Sonar keyboard shortcuts](https://help.cakewalk.com/hc/en-us/articles/360036997613-Cakewalk-Sonar-Keyboard-Shortcuts) |

## Focused Linux regression

From the repository root, use JUCE 8.0.12, the checked-out Signalsmith submodules and the usual JUCE Linux development packages. Use a temporary home so tests cannot change a real profile preference.

```sh
testroot="$(mktemp -d)"
cmake -S 'My DAW/DAW_Core/Tests/KeyboardAndDuplicate' -B "$testroot/build" -G Ninja \
  -DJUCE_ROOT="$PWD/third_party/JUCE" -DCMAKE_BUILD_TYPE=Release
cmake --build "$testroot/build" --parallel 3
exe="$testroot/build/ApexKeyboardAndDuplicate_artefacts/Release/ApexKeyboardAndDuplicate"
HOME="$testroot" APEX_KEYBOARD_FRAMES="$testroot/frames" "$exe"
HOME="$testroot" "$exe" --print-apex
```

The test exercises profile selection, key dispatch with listeners, conflicts, search, clipboard text, modal choice and cancellation, two independent real Prism EQ instances, bypass, mix, order, saved parameters, missing plugins, Undo and Redo. The session fixture mirrors the chain ownership in ApplicationCore. Optional component snapshots cover portrait, landscape and desktop widths.

Use a physical keyboard on each target to check delivery and system-reserved shortcuts. Test a mouse or touch tap on both options and cancellation. Also check project reopen and a third-party AUv3 or VST3 that implements state persistence on the corresponding device.
