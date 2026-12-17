#!/usr/bin/env python3
"""Verify the patched SDK contract and run its real Oboe block adapter on host.

This checks block adaptation, not physical device latency or Android scheduling.
"""
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    root = Path(__file__).resolve().parents[2]
    sdk = Path(sys.argv[1]).resolve()
    devices = sdk / "modules/juce_audio_devices"
    native = devices / "native/juce_Oboe_android.cpp"
    source = native.read_text()
    spec = importlib.util.spec_from_file_location("oboe_patch", root / "Android/scripts/enable_oboe_low_buffer_requests.py")
    patch = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(patch)

    # Every pinned edit must be applied, including the Android-only queue getter.
    for relative, edits in (("native/juce_Oboe_android.cpp", patch.OBOE_EDITS),
                            ("audio_io/juce_AudioDeviceManager.cpp", patch.MANAGER_EDITS),
                            ("audio_io/juce_AudioIODevice.h", patch.DEVICE_EDITS),
                            ("audio_io/juce_AudioDeviceManager.h", patch.MANAGER_HEADER_EDITS)):
        text = (devices / relative).read_text()
        if not all(after in text for _, after in edits):
            raise RuntimeError(f"Missing Oboe buffer patch in {relative}")

    callback = source.split("oboe::DataCallbackResult onAudioReady (oboe::AudioStream* stream,", 1)[1]
    callback = callback.split("return oboe::DataCallbackResult::Continue;\n        }", 1)[0]
    if any(token in callback for token in ("getTimestamp", "calculateLatencyMillis", "getLatencyFor", "latencyProbe.",
                                            "getXRunCount", "setBufferSizeInFrames", "openCapture", "openStream")):
        raise RuntimeError("Timing probes must stay off the callback thread")
    if "liveShortReads.fetch_add" not in callback or "stream->getFramesPerBurst()" not in callback:
        raise RuntimeError("Missing live input diagnostics or hardware burst information")
    if ("for (const int trial : { 32, 48, 64," not in source
            or "stream->getFramesPerBurst(), captureClock, sampleRate" not in callback
            or "nativeLate.fetch_add" not in callback or "nativeCalls.fetch_add" not in callback):
        raise RuntimeError("Live 32/64 request, capture priming or device-deadline counter missing")
    if "startupInput.delivered (received)" not in callback:
        raise RuntimeError("Startup trim must stop after first delivered sample")
    if "&& ! (apex_oboe::nativeCadence (newBufferSize) && builder.willUseAAudio())" not in source:
        raise RuntimeError("Live AAudio microphone capacity must be negotiated by the endpoint")
    if "const bool probe = ! captureConfigured && owner.autoMic" not in source:
        raise RuntimeError("Capture fallback must not change channels after allocation or on USB")
    startup = source.split("void start() override", 1)[1].split("void stop() override", 1)[0]
    if any(token in startup for token in ("owner.autoMic", "getName()", "endsWith", "USB", "pairedWithUsb")):
        raise RuntimeError("Capture protection must be independent of product and connector names")
    if ("apex_oboe::canTrackDuplex" not in startup or "if (outputAAudio &&" not in startup
            or "loadGuard.observe (bufferSize" not in source or "sessionRef.bufferSize);" not in source):
        raise RuntimeError("Missing duplex capabilities or independent output protection")
    if (callback.count("apex_oboe::autoLiveBlock (bufferSize)") != 2
            or "idleFrames == numFrames" not in callback
            or not callback.index("owner.process (") < callback.index("idleRecovery.request (")
            < callback.index("trim > 0 && idle") < callback.index("trim, 0);")
            < callback.index("idleRecovery.smoothMonitor (") < callback.index("convertToOboe (")):
        raise RuntimeError("Missing small-block protection or unsafe idle recovery ordering")
    writer = sdk / "modules/juce_audio_formats/format/juce_AudioFormatWriter.cpp"
    writer_text = writer.read_text()
    if writer_text.count("apexWriterWake.shouldNotify") != 1 or writer_text.index("fifo.finishedWrite") >= writer_text.index("apexWriterWake.shouldNotify"):
        raise RuntimeError("Writer must publish each PCM block immediately before wake throttling")
    teardown = source.split("void destroyStreams()", 1)[1]
    if teardown.index("latencyProbe.shutdown()") >= teardown.index("inputStream = nullptr"):
        raise RuntimeError("Timing probe outlives its streams")

    # Keep the microphone path identical on clean and previously patched SDKs.
    base = (devices / "native/oboe/include/oboe/AudioStreamBase.h").read_text()
    if "mInputPreset = InputPreset::VoiceRecognition;" not in base:
        raise RuntimeError("Pinned Oboe default capture preset changed")
    if "setInputPreset" in source or source.count(patch.STANDARD_OPEN) != 1:
        raise RuntimeError("Unexpected capture preset override or second stream open")
    previous = source.replace(patch.STANDARD_OPEN, patch.LEGACY_LIVE_OPEN)
    if patch.patch(previous, patch.OBOE_EDITS) != source:
        raise RuntimeError("94301 capture override survived reapplying SDK patch")

    # Never regress to reporting queue size as the processing buffer; fixed
    # callback configuration must take effect before the stream is opened.
    getter = source.split("int getOutputCallbackSize() const", 1)[1].split("int getOutputQueueSizeSamples()", 1)[0]
    if "getFramesPerCallback()" not in getter or "getBufferSizeInFrames()" in getter:
        raise RuntimeError("Processing-size readback is using the hardware queue")
    if source.index("builder.setFramesPerDataCallback (newBufferSize)") > source.index("openResult = builder.openStream (stream)"):
        raise RuntimeError("Fixed callback size was set after open")
    if "&& ! apex_oboe::nativeCadence (newBufferSize)" not in source or "apex_oboe::nativeCadence (bufferSize)" not in getter:
        raise RuntimeError("Live requests must not pin Android to fixed packets")
    if "return apex_oboe::defaultLiveBlock;" not in source or "lastCallbackFrames.store (numFrames" not in callback:
        raise RuntimeError("Missing live default or observed callback telemetry")
    if "AndroidHighPerformanceAudioHelpers::getDefaultBufferSize" in source:
        raise RuntimeError("Oboe fell back to the 40/100 ms playback default")
    manager = (devices / "audio_io/juce_AudioDeviceManager.cpp").read_text()
    if ("if (sizes[i] < 32)" not in source
            or "getDefaultBufferSize() : jmax (32, bufferSize)" not in source
            or "return jmax (32, bufferSize);" not in manager
            or "maximumSize == 32 || maximumSize == 64" not in manager):
        raise RuntimeError("An Oboe preference or additional route can bypass the 32-frame floor")
    start = manager.split("void AudioDeviceManager::audioDeviceAboutToStartInt", 1)[1].split("sendChangeMessage();", 1)[0]
    if "tempBuffer.setSize" not in start:
        raise RuntimeError("Android mix scratch must be reserved before first callback")
    # A microphone can produce in bursts larger than one selected callback.
    # Its queue must hold the next complete read plus producer headroom.
    if "direction == oboe::Direction::Output && newBufferSize != 0" not in source:
        raise RuntimeError("Output queue size is also being imposed on input")
    if source.index("builder.setBufferCapacityInFrames") > source.index("openResult = builder.openStream (stream)"):
        raise RuntimeError("Input capacity requested after open")
    capacity = source.split("builder.setBufferCapacityInFrames (", 1)[1].split(");", 1)[0]
    snapshot = native.read_bytes()
    subprocess.run([sys.executable, str(root / "Android/scripts/enable_oboe_low_buffer_requests.py"), str(sdk)], check=True)
    if native.read_bytes() != snapshot or writer.read_text() != writer_text:
        raise RuntimeError("Repeated SDK patch changed the backend")

    common = devices / "native/oboe/src/common"
    with tempfile.TemporaryDirectory(prefix="apex-oboe-buffers-") as directory:
        queue_request = source.split("// APEX OUTPUT QUEUE BEGIN\n", 1)[1].split("// APEX OUTPUT QUEUE END", 1)[0]
        (Path(directory) / "ApexOboeQueueRequest.inc").write_text(queue_request)
        (Path(directory) / "ApexOboeInputCapacity.inc").write_text(capacity)
        # Compile the exact size enforcer shipped on the device against
        # simulated variable bursts, without substituting a second splitter.
        first = manager.index("class CallbackMaxSizeEnforcer ")
        last = manager.index("\n};", first) + 3
        (Path(directory) / "ApexPinnedSizeEnforcer.inc").write_text(manager[first:last])
        for probe in ("Live16CaptureTests", "WriterWakeTests", "PlaybackReadAheadTests", "IdleMicRecoveryTests"):
            binary = Path(directory) / probe
            subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-I", directory, str(root / ("Android/Tests/" + probe + ".cpp")),
                            "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
        take_binary = Path(directory) / "take-diagnostics"
        subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        str(root / "Android/Tests/TakeDiagnosticsTests.cpp"),
                        "-o", str(take_binary)], check=True)
        subprocess.run([str(take_binary)], check=True)
        live = Path(directory) / "live-small-blocks"
        subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        str(root / "Android/Tests/SmallBlockLiveTests.cpp"), "-o", str(live)], check=True)
        subprocess.run([str(live)], check=True)
        queue_binary = Path(directory) / "oboe-output-queue"
        subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-I", directory, str(root / "Android/Tests/OboeOutputQueueTests.cpp"),
                        "-o", str(queue_binary)], check=True)
        subprocess.run([str(queue_binary)], check=True)
        binary = Path(directory) / "oboe-processing-buffers"
        subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-I", str(common), str(root / "Android/Tests/OboeProcessingBufferTests.cpp"),
                        str(common / "FixedBlockAdapter.cpp"), str(common / "FixedBlockReader.cpp"),
                        "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
