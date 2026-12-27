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
    if ("for (const int size : apex_oboe::processingSizes)" not in source
            or "stream->getFramesPerBurst(), captureClock, sampleRate" not in callback
            or "nativeLate.fetch_add" not in callback or "nativeCalls.fetch_add" not in callback):
        raise RuntimeError("Live 32/64 request, capture priming or device-deadline counter missing")
    if "startupInput.delivered (received)" not in callback:
        raise RuntimeError("Startup trim must stop after first delivered sample")
    if "&& ! builder.willUseAAudio())" not in source:
        raise RuntimeError("AAudio microphone capacity must be negotiated by the endpoint")
    if "const bool probe = ! captureConfigured && owner.autoMic" not in source:
        raise RuntimeError("Capture fallback must not change channels after allocation or on USB")
    startup = source.split("void start() override", 1)[1].split("void stop() override", 1)[0]
    if any(token in startup for token in ("owner.autoMic", "getName()", "endsWith", "USB", "pairedWithUsb")):
        raise RuntimeError("Capture protection must be independent of product and connector names")
    if ("apex_oboe::canTrackDuplex" not in startup or "if (outputAAudio &&" not in startup
            or "loadGuard.observe (bufferSize" not in source or "sessionRef.requestedBlock.load()" not in source):
        raise RuntimeError("Missing duplex capabilities or independent output protection")
    # A driver is allowed to downgrade LowLatency to the standard mixer.
    # Check both setup paths and the off-callback retry in the generated code.
    queue_edit = source.split("bool changeQueue (int frames) override", 1)[1].split("void start() override", 1)[0]
    poll = source.split("struct LatencyProbe final", 1)[1].split("LatencyProbe latencyProbe", 1)[0]
    for phase in (startup, queue_edit):
        if ("apex_oboe::OutputGuard::standardTarget (" not in phase
                or "out->getPerformanceMode() == oboe::PerformanceMode::None" not in phase):
            raise RuntimeError("Missing standard mixer guard at startup or live buffer change")
    if ("sink->getPerformanceMode() == oboe::PerformanceMode::None" not in poll
            or "requested, standard);" not in poll or "standardTarget" in callback):
        raise RuntimeError("Standard output retry must run on the latency probe only")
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

    # A selected maximum is neither the queue grant nor a fixed packet.
    getter = source.split("int getOutputCallbackSize() const", 1)[1].split("int getOutputQueueSizeSamples()", 1)[0]
    if "return bufferSize;" not in getter or "getFramesPerCallback()" in getter or "getBufferSizeInFrames()" in getter:
        raise RuntimeError("Processing maximum must survive a smaller Android grant")
    if "setFramesPerDataCallback" in source or "setFramesPerCallback" in source or "getFramesPerCallback() != bufferSize" in source:
        raise RuntimeError("Live and mix requests must both accept native Android deliveries")
    if "apex_oboe::liveCaptureBlock (bufferSize) && outputStream->openedOk()" not in source:
        raise RuntimeError("Native mix callbacks must not change the input channel policy")
    if "return apex_oboe::defaultLiveBlock;" not in source or "lastCallbackFrames.store (numFrames" not in callback:
        raise RuntimeError("Missing live default or observed callback telemetry")
    if "AndroidHighPerformanceAudioHelpers::getDefaultBufferSize" in source:
        raise RuntimeError("Oboe fell back to the 40/100 ms playback default")
    manager = (devices / "audio_io/juce_AudioDeviceManager.cpp").read_text()
    if ("AndroidHighPerformanceAudioHelpers::getAvailableBufferSizes" in source
            or "actualBufferSize = apex_oboe::processingPreference (bufferSize);" not in source
            or "return jmax (32, bufferSize);" not in manager
            or "apexLiveDevice = device;" not in manager):
        raise RuntimeError("Oboe must use the seven processing sizes for the menu and legacy settings")
    setup = manager.split("String AudioDeviceManager::setAudioDeviceSetup (", 1)[1].split("stopDevice();", 1)[0]
    if ("timingOnly == newSetup && currentAudioDevice->tryApexBufferChange" not in setup
            or "acceptBlockChange();" not in callback or "queueChangeLock" in callback):
        raise RuntimeError("Only a timing edit may resize the output in place, outside the audio thread")
    if ("if (bufferSize == 0) return 0;" not in manager
            or "session->resolveInitialLimit (bufferSize);" not in source
            or source.index("session->resolveInitialLimit (bufferSize);") > source.index("const auto negotiated =")
            or "! running || ! session->changeQueue (frames)" not in source
            or any(k in callback for k in ("APEX_AUDIO_STATS", "resolveInitialLimit", "getMemorySizeInMegabytes"))):
        raise RuntimeError("Automatic sizing and stream control must stay outside the audio callback")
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
    if ("OutputGuard::recoveryCapacity" in callback or "setBufferCapacityInFrames" in callback
            or "OutputGuard::recoveryCapacity" not in source
            or "direction == oboe::Direction::Output && newCallback != nullptr && builder.willUseAAudio()" not in source
            or "builder.setBufferCapacityInFrames (oboe::kUnspecified)" not in source):
        raise RuntimeError("Output recovery must be reserved at AAudio output open only, with a fallback")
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
        first = source.index("        void acceptBlockChange() noexcept")
        last = source.index("\n        }", first) + len("\n        }")
        (Path(directory) / "ApexAcceptBlockChange.inc").write_text(source[first:last])
        # Compile the actual auto/manual handshake for both Android variants.
        if "apexContext.apexStandardGroup = bufferSize == 256" not in callback:
            raise RuntimeError("Automatic standard dispatch must identify itself to the client")
        begin = source.index("        apex_oboe::StandardMixer standardMixer;")
        end = source.index("        int getOutputCallbackSize() const", begin)
        (Path(directory) / "ApexResolveGroup.inc").write_text(source[begin:end])
        (Path(directory) / "ApexChangeQueue.inc").write_text("bool changeQueue (int frames)" + queue_edit)
        begin = startup.index("                const int group = standardMixer.group (")
        end = startup.index("\n            }", begin)
        (Path(directory) / "ApexStartStandard.inc").write_text(startup[begin:end])
        for lite in (0, 1):
            binary = Path(directory) / "oboe-lite-playback"
            subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                            f"-DAPEX_LITE={lite}", "-I", directory,
                            str(root / "Android/Tests/OboeLitePlaybackTests.cpp"),
                            "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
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
