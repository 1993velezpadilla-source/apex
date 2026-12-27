#!/usr/bin/env bash
# Fresh, single-use GitHub-hosted runner only.
set -euo pipefail
umask 077
cd "$GITHUB_WORKSPACE/Android/scripts/session_qa"
private="$RUNNER_TEMP/qa"
export ANDROID_AVD_HOME="$private/avds"
export PATH="$ANDROID_HOME/emulator:$ANDROID_HOME/platform-tools:$ANDROID_HOME/cmdline-tools/latest/bin:$PATH"
mkdir -p "$ANDROID_AVD_HOME" "$private/tmp"
export TMPDIR="$private/tmp"
export XDG_RUNTIME_DIR="$private/runtime"
mkdir -m 700 -p "$XDG_RUNTIME_DIR"
export PYTHONPATH="$private"
protoc -I"$ANDROID_HOME/emulator/lib" -I/usr/include --python_out="$private" emulator_controller.proto
# A static, looping AudioTrack has no app-side producer to run out of samples.
cat > "$private/SignalCheck.java" <<'EOF'
import android.media.*;
public final class SignalCheck {
    public static void main(String[] args) throws Exception {
        int rate = 48000;
        short[] tone = new short[2 * rate];
        for (int j = 0; j < rate; j++)
            tone[2*j] = tone[2*j+1] = (short) (6500 * Math.sin(2 * Math.PI * 440 * j / rate));
        AudioTrack t = new AudioTrack(AudioManager.STREAM_MUSIC, rate,
            AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT,
            2 * tone.length, AudioTrack.MODE_STATIC);
        if (t.write(tone, 0, tone.length) != tone.length || t.setLoopPoints(0, rate, -1) != 0)
            throw new IllegalStateException();
        t.play();
        Thread.sleep(18500);
        java.io.PrintStream report = new java.io.PrintStream(
            new java.io.FileOutputStream(java.io.FileDescriptor.out), true);
        report.println("control_frames=" + t.getPlaybackHeadPosition());
        try { report.println("control_underruns=" + t.getUnderrunCount()); }
        catch (UnsupportedOperationException ignored) { }
        report.flush();
        t.stop();
        t.release();
    }
}
EOF
api=$(find "$ANDROID_HOME/platforms" -name android.jar | sort -V | tail -1)
d8=$(find "$ANDROID_HOME/build-tools" -name d8 | sort -V | tail -1)
javac --release 8 -cp "$api" "$private/SignalCheck.java"
"$d8" --min-api 33 --lib "$api" --output "$private/control.jar" "$private/SignalCheck.class"
export ANDROID_SERIAL=emulator-5554
test -r /dev/kvm && test -w /dev/kvm
echo no | avdmanager create avd --force -n sessionqa -k 'system-images;android-33;google_apis;x86_64' --device pixel_6 >"$private/setup.log" 2>&1
avd="$ANDROID_AVD_HOME/sessionqa.avd/config.ini"
sed -i '/^hw.ramSize=/d; /^hw.cpu.ncore=/d' "$avd"
export QA_CORES="${QA_CORES:-2}"
[[ "$QA_CORES" == 2 || "$QA_CORES" == 4 ]]
printf '\nhw.ramSize=4096\nhw.cpu.ncore=%s\n' "$QA_CORES" >> "$avd"
adb start-server
emulator -avd sessionqa -port 5554 -grpc 8554 -grpc-use-token -accel on -no-window -gpu swiftshader_indirect -cores "$QA_CORES" -memory 4096 -no-boot-anim -no-snapshot -no-metrics -camera-back none -camera-front none > "$private/avd.log" 2>&1 &
qpid=$!
trap 'adb emu kill >/dev/null 2>&1 || true; wait "$qpid" || true' EXIT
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
adb push "$private/control.jar" /data/local/tmp/control.jar
adb shell chmod 444 /data/local/tmp/control.jar
compare=()
if [[ -n "${CANDIDATE_RUN_ID:-}" ]]; then
    compare=(--candidate "$private/new.apk")
fi
/usr/bin/python3 -B qa_replay.py --apk "$private/preview.apk" "${compare[@]}" --session "$private/input.apexzip" --seconds 14 --out "$RUNNER_TEMP/metrics.json"
