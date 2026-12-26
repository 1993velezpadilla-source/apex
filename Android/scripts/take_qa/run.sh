#!/usr/bin/env bash
# Fresh, single-use GitHub-hosted runner only.
set -euo pipefail
umask 077
cd "$GITHUB_WORKSPACE/Android/scripts/take_qa"
private="$RUNNER_TEMP/qa"
export ANDROID_AVD_HOME="$private/avds"
export PATH="$ANDROID_HOME/emulator:$ANDROID_HOME/platform-tools:$ANDROID_HOME/cmdline-tools/latest/bin:$PATH"
mkdir -p "$ANDROID_AVD_HOME" "$private/tmp"
export TMPDIR="$private/tmp"
export XDG_RUNTIME_DIR="$private/runtime"
mkdir -m 700 -p "$XDG_RUNTIME_DIR"
# Use a dedicated server with just two virtual sinks and no physical devices.
# The emulator reads only the synthetic source. Its speaker has a different sink.
test "$GITHUB_ACTIONS" = true && test "$RUNNER_ENVIRONMENT" = github-hosted
export PULSE_RUNTIME_PATH="$private/pulse"
mkdir -m 700 "$PULSE_RUNTIME_PATH"
pulseaudio -n --daemonize=yes --exit-idle-time=-1 --log-target="file:$private/pulse.log" \
    -L "module-native-protocol-unix" \
    -L "module-null-sink sink_name=testtone rate=48000 channels=2" \
    -L "module-null-sink sink_name=speaker rate=48000 channels=2"
export PULSE_SERVER="unix:$PULSE_RUNTIME_PATH/native"
pactl set-default-source testtone.monitor
pactl set-default-sink speaker
export PULSE_SOURCE=testtone.monitor PULSE_SINK=speaker
test "$(pactl get-default-source)" = testtone.monitor
test "$(pactl list short sources | wc -l)" = 2
pactl list short sources | awk '$2 !~ /^(testtone|speaker)\.monitor$/ {exit 1}'
ffmpeg -nostdin -loglevel error -f lavfi -i "sine=frequency=1000:sample_rate=48000" -ac 2 -f s16le - \
    | pacat --playback --raw --format=s16le --channels=2 --rate=48000 --device=testtone --latency-msec=250 &
audio_pid=$!

export ANDROID_SERIAL=emulator-5554
test -r /dev/kvm && test -w /dev/kvm
echo no | avdmanager create avd --force -n apex_take_ci -k 'system-images;android-33;google_apis;x86_64' --device pixel_6 >"$private/setup.log" 2>&1
avd="$ANDROID_AVD_HOME/apex_take_ci.avd/config.ini"
sed -i '/^hw.ramSize=/d; /^hw.cpu.ncore=/d; /^hw.audioInput=/d' "$avd"
export QA_CORES="${QA_CORES:-2}"
[[ "$QA_CORES" == 2 || "$QA_CORES" == 4 ]]
printf '\nhw.audioInput=yes\nhw.ramSize=4096\nhw.cpu.ncore=%s\n' "$QA_CORES" >> "$avd"
adb start-server
export QEMU_AUDIO_DRV=pa SDL_AUDIODRIVER=pulseaudio
xvfb-run -a -s "-screen 0 1600x1800x24" emulator -verbose -allow-host-audio -avd apex_take_ci -port 5554 -grpc 8554 -grpc-use-token -accel on -gpu swiftshader_indirect -cores "$QA_CORES" -memory 4096 -no-boot-anim -no-snapshot -no-metrics -camera-back none -camera-front none > "$private/avd.log" 2>&1 &
qpid=$!
trap 'adb emu kill >/dev/null 2>&1 || true; wait "$qpid" || true; kill "$audio_pid" 2>/dev/null || true; pulseaudio -k || true' EXIT
echo "Starting the 4 GiB $QA_CORES-core emulator"
for i in {1..200}; do
    if ! kill -0 "$qpid" 2>/dev/null; then
        echo 'Android emulator exited during boot'
        grep -Ei '^FATAL|^ERROR' "$private/avd.log" | cut -c1-140 | head -5 || true
        exit 1
    fi
    if [[ "$(timeout 5 adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" == 1 ]]; then
        echo 'Android completed boot'
        break
    fi
    sleep 3
done
test "$(adb shell getprop sys.boot_completed | tr -d '\r')" = 1
for key in window_animation_scale transition_animation_scale animator_duration_scale; do
    adb shell settings put global "$key" 0
done
adb shell am force-stop com.google.android.apps.nexuslauncher || true
adb shell pm disable-user --user 0 com.google.android.apps.nexuslauncher || true
kill -0 "$audio_pid"
adb emu avd hostmicon || true
grep -iE "pa:|audio (backend|driver)|audio(in|out)put|pulse(audio)? |^alsa:" "$private/avd.log" | cut -c1-140 | head -24 || true
/usr/bin/python3 -B record.py
