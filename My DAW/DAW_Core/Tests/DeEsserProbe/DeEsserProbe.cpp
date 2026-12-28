#include "../../Source/DeEsserCore/ApexDeEsserProcessor.h"
#include <iostream>
#include <stdexcept>

using APEX::DeEsser::Processor;
using APEX::DeEsser::Editor;
namespace {
int checks = 0;
void require(bool pass, const char* message)
{
    ++checks;
    if (!pass) throw std::runtime_error(message);
}
void set(Processor& p, const char* id, float value)
{
    auto* param = p.parameters().getParameter(id);
    param->setValueNotifyingHost(param->convertTo0to1(value));
}
float raw(Processor& p, const char* id) { return p.parameters().getRawParameterValue(id)->load(); }
void tone(juce::AudioBuffer<float>& audio, double rate, double hz, float amplitude, int64_t offset)
{
    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        for (int i = 0; i < audio.getNumSamples(); ++i)
            audio.setSample(ch, i, amplitude * float(std::sin(juce::MathConstants<double>::twoPi * hz * (i + offset) / rate)));
}
#if defined(APEX_LITE) && APEX_LITE
struct Attenuation { float meterDb; double rmsDb; };
Attenuation measureTone(int rate, int program, double hz, float peakDb, int channels, float leftScale = 1.f)
{
    const int block = rate / 100; // 10 ms, whole cycles for these tones.
    Processor p;
    p.setCurrentProgram(program);
    p.prepareToPlay(rate, block);
    juce::AudioBuffer<float> audio(channels, block);
    juce::MidiBuffer midi;
    const auto amplitude = juce::Decibels::decibelsToGain(peakDb);
    const int reference = channels - 1;
    double dryPower = 0, wetPower = 0;
    for (int n = 0; n < 20; ++n)
    {
        tone(audio, rate, hz, amplitude, n * block);
        if (channels == 2) audio.applyGain(0, 0, block, leftScale);
        const double dry = audio.getRMSLevel(reference, 0, block);
        p.processBlock(audio, midi);
        if (channels == 2)
            for (int i = 0; i < block; ++i)
                require(std::abs(audio.getSample(0, i) - leftScale * audio.getSample(1, i)) < 1.e-6f,
                        "Stereo gain unlinked or signal leaked into silent channel");
        if (n < 10) continue; // Let the envelope settle before measuring the output.
        const double wet = audio.getRMSLevel(reference, 0, block);
        dryPower += dry * dry;
        wetPower += wet * wet;
    }
    return {p.consumeMeter().reductionDb, 10. * std::log10(dryPower / wetPower)};
}
void liteDsp()
{
    for (int rate : {44100, 48000, 96000})
    {
        const auto mono = measureTone(rate, 0, 7000, -20, 1);
        require(mono.meterDb > 2 && mono.meterDb < 3.5f, "Default detector missed moderate sibilance");
        require(mono.rmsDb > 1.3 && mono.rmsDb < 2., "Default output missed moderate sibilance");
        // Right only, equal antiphase, then a quiet opposite channel below threshold on its own.
        for (float left : {0.f, -1.f, -.5f})
        {
            const auto stereo = measureTone(rate, 0, 7000, -20, 2, left);
            require(std::abs(stereo.meterDb - mono.meterDb) < .01f &&
                    std::abs(stereo.rmsDb - mono.rmsDb) < .01, "Stereo detection changed with phase or balance");
        }
        const auto bus = measureTone(rate, 9, 9000, -14, 2);
        require(std::abs(bus.meterDb - 2.f) < .01f, "Gentle Bus did not reach its high-band cap");
        // Close to the crossover, the low band still contributes to output RMS.
        require(bus.rmsDb > .8 && bus.rmsDb < 1.1, "Gentle Bus attenuation missing or broadband");
        const auto quietBus = measureTone(rate, 10, 7000, -33, 2);
        require(quietBus.meterDb > 3 && quietBus.meterDb <= 4.001f
                && quietBus.rmsDb > 1.6, "Quiet vocal bus failed to reduce low-level sibilance");
        const auto bass = measureTone(rate, 0, 200, -1, 2);
        require(bass.meterDb == 0 && bass.rmsDb == 0, "Bass triggered sibilance reduction");
        std::cout << "Lite " << rate << " Hz, meter / RMS attenuation (dB): default "
                  << mono.meterDb << " / " << mono.rmsDb << ", Gentle Bus "
                  << bus.meterDb << " / " << bus.rmsDb << '\n';
    }
}
void litePresentation()
{
    auto& clock = DAW::ApexPresentationClock::instance();
    const int baseline = clock.getActiveReceiverCountForTesting();
    Processor p; p.prepareToPlay(48000, 800);
    juce::Component desktop, window, surface;
    desktop.setSize(760, 460);
    desktop.addToDesktop(juce::ComponentPeer::windowIsTemporary);
    desktop.setVisible(true);
    require(desktop.getPeer() != nullptr && desktop.isShowing(), "JUCE desktop peer is not showing");

    // PluginInstanceCore installs the editor on a visible surface before
    // showing its embedded window. Only the lightweight ancestor changes.
    desktop.addChildComponent(window);
    window.setBounds(desktop.getLocalBounds());
    window.addAndMakeVisible(surface);
    surface.setBounds(window.getLocalBounds());
    std::unique_ptr<juce::AudioProcessorEditor> base(p.createEditor());
    auto* editor = dynamic_cast<Editor*>(base.get());
    require(editor != nullptr, "Missing Lite De-Esser editor");
    surface.addAndMakeVisible(*editor);
    require(editor->isVisible() && !editor->isShowing() && clock.getActiveReceiverCountForTesting() == baseline,
            "Hidden host activated editor updates");
    window.setVisible(true);
    require(editor->isShowing() && clock.getActiveReceiverCountForTesting() == baseline + 1,
            "Showing embedded host did not start editor updates");
    window.setVisible(false);
    require(!editor->isShowing() && clock.getActiveReceiverCountForTesting() == baseline,
            "Hiding embedded host did not stop editor updates");
    window.setVisible(true);
    require(editor->isShowing() && clock.getActiveReceiverCountForTesting() == baseline + 1,
            "Restoring embedded host did not restart editor updates");

    // 800 samples at 48 kHz per 60 Hz presentation tick. Leave meter
    // consumption to the editor until its display has settled.
    juce::AudioBuffer<float> audio(2, 800);
    juce::MidiBuffer midi;
    require(editor->visual().displayedDetectorDb() <= -72.f, "Detector did not start at its floor");
    for (int frame = 0; frame < 30; ++frame)
    {
        tone(audio, 48000, 7000, .01f, frame * 800);
        p.processBlock(audio, midi);
        clock.executePresentationTickForTesting();
    }
    const float shown = editor->visual().displayedDetectorDb();
    tone(audio, 48000, 7000, .01f, 30 * 800);
    p.processBlock(audio, midi);
    const auto meter = p.consumeMeter();
    const float detected = juce::Decibels::gainToDecibels(meter.detectorGain);
    require(detected > -46.f && detected < -39.f, "Detector missed the quiet high band");
    require(std::abs(shown - detected) < 1.f, "Presentation ticks did not display below-threshold signal");
    require(meter.reductionDb == 0 && editor->visual().displayedReduction() == 0,
            "Below-threshold signal produced false reduction");
    base.reset();
    require(clock.getActiveReceiverCountForTesting() == baseline, "Closing visible editor leaked updates");
    std::cout << "Lite embedded show / hide / restore, detector " << shown << " dBFS, zero reduction: PASS\n";
}
#endif
void dsp()
{
#if defined(APEX_LITE) && APEX_LITE
    liteDsp();
#endif
    for (double rate : {44100., 48000., 96000.})
        for (int channels : {1, 2})
            for (int block : {64, 128, 512, 2048})
            {
                Processor p; p.prepareToPlay(rate, block);
                juce::AudioBuffer<float> audio(channels, block);
                juce::MidiBuffer midi;
                // A strong high-frequency burst must show real, capped attenuation.
                float maximum = 0;
                for (int n = 0; n < 32; ++n)
                {
                    tone(audio, rate, 8500, .8f, int64_t(n) * block);
                    p.processBlock(audio, midi);
                    maximum = std::max(maximum, p.consumeMeter().reductionDb);
                    for (int ch = 0; ch < channels; ++ch)
                        for (int i = 0; i < block; ++i)
                            require(std::isfinite(audio.getSample(ch, i)), "Nonfinite audio");
                }
                require(maximum > 1 && maximum <= 8.001f, "Real reduction must respect the range cap");
                // Very quiet audio must remain below threshold.
                p.reset(); tone(audio, rate, 500, .0001f, 0);
                p.processBlock(audio, midi);
                require(p.consumeMeter().reductionDb < .001f, "False reduction on quiet audio");
                // Range zero must preserve every input sample, including stereo.
                p.reset(); set(p, "range", 0);
                tone(audio, rate, 8500, .8f, 0); auto original = audio;
                p.processBlock(audio, midi);
                require(p.consumeMeter().reductionDb == 0, "Range zero reported reduction");
                for (int ch = 0; ch < channels; ++ch)
                    for (int i = 0; i < block; ++i)
                        require(audio.getSample(ch, i) == original.getSample(ch, i), "Range zero changed audio");
            }
    Processor p; p.prepareToPlay(48000, 512);
    juce::AudioBuffer<float> b(2, 512); juce::MidiBuffer midi;
    for (int n = 0; n < 32; ++n) { tone(b, 48000, 8500, .8f, n * 512); p.processBlock(b, midi); }
    // Do not consume the transient until after a long run of silence.
    for (int n = 0; n < 150; ++n) { b.clear(); p.processBlock(b, midi); }
    require(p.consumeMeter().reductionDb > 1, "Meter lost a transient between UI frames");
    require(p.consumeMeter().reductionDb == 0, "Meter peak did not reset on consumption");
    std::cout << "DSP / measured reduction / 44.1, 48, 96 kHz / mono, stereo / 64-2048: PASS\n";
}
void persistence()
{
    Processor p;
    require(p.getParameters().size() == 3, "Changed legacy parameter count");
    require(raw(p,"frequency") == 5200 && raw(p,"threshold") == -25 && raw(p,"range") == 8, "Changed original defaults");
   #if defined(APEX_LITE) && APEX_LITE
    require(p.getNumPrograms()==11 && p.getProgramName(9)=="Gentle Bus"
            && p.getProgramName(10)=="Quiet Vocal Bus", "De-esser preset order changed");
   #else
    require(p.getNumPrograms()==10, "De-esser bank incomplete");
   #endif
    for (int i = 0; i < p.getNumPrograms(); ++i)
    {
        p.setCurrentProgram(i);
        require(!p.modified(), "Preset incorrectly marked modified");
        set(p, "threshold", -31.7f);
        juce::MemoryBlock saved; p.getStateInformation(saved);
        Processor restored; restored.setStateInformation(saved.getData(), int(saved.getSize()));
        require(restored.getCurrentProgram() == i, "Lost selected preset on restore");
        require(std::abs(raw(restored,"threshold") + 31.7f) < .001f, "Lost edited preset value");
        require(restored.modified(), "Lost modified preset indicator");
    }
    // Original projects have no program property. Recall their exact parameter values.
    auto old = p.parameters().copyState(); old.removeProperty("program", nullptr);
    auto xml = old.createXml(); juce::MemoryBlock legacy;
    juce::AudioProcessor::copyXmlToBinary(*xml, legacy);
    Processor restored; restored.setStateInformation(legacy.getData(), int(legacy.getSize()));
    require(restored.getCurrentProgram() == 0 && std::abs(raw(restored,"threshold") + 31.7f) < .001f, "Legacy state recall failed");
    p.setCurrentProgram(-1); p.setCurrentProgram(99);
    require(p.getCurrentProgram() == p.getNumPrograms()-1, "Invalid program changed state");
    std::cout << p.getNumPrograms() << " presets / edited state / legacy recall: PASS\n";
}
void gui(const juce::File& output)
{
    Processor p; p.prepareToPlay(48000, 512);
    std::unique_ptr<juce::AudioProcessorEditor> base(p.createEditor());
    auto* editor = dynamic_cast<Editor*>(base.get()); require(editor != nullptr, "Generic editor still active");
    const std::array<juce::Point<int>, 7> sizes = {{{360,640},{390,480},{760,360},{1280,720},{300,320},{600,320},{480,360}}};
    for (auto size : sizes)
    {
        editor->setSize(size.x, size.y);
        const auto bounds = editor->getLocalBounds();
        require(bounds.contains(editor->visual().getBounds()), "Visual clipped outside editor");
        require(bounds.contains(editor->presetButton().getBounds()), "Preset clipped");
        for (int i = 0; i < 3; ++i)
        {
            auto r = editor->control(i).getBounds();
            require(bounds.contains(r) && r.getWidth() >= 44 && r.getHeight() >= 44, "Control clipped or too small for touch");
            require(!r.intersects(editor->visual().getBounds()), "Control overlaps visual");
            require(r.getBottom() + 18 <= editor->getHeight() - 28, "Hint overlaps footer");
            for (int j = i + 1; j < 3; ++j)
                require(!r.intersects(editor->control(j).getBounds()), "Controls overlap");
        }
        p.setCurrentProgram(0); p.reset();
        juce::AudioBuffer<float> b(2, 512); juce::MidiBuffer midi;
        for (int frame = 0; frame < 480; ++frame)
        {
            const float amplitude = frame % 95 < 27 ? .7f : .003f;
            tone(b, 48000, 8500, amplitude, int64_t(frame) * 512);
            p.processBlock(b,midi); editor->advance(1.0/60);
        }
        auto image = editor->createComponentSnapshot(bounds, true);
        const auto file = output.getChildFile("deesser-" + juce::String(size.x) + "x" + juce::String(size.y) + ".png");
        require(!file.existsAsFile() || file.deleteFile(), "Cannot replace screenshot");
        juce::FileOutputStream stream(file); require(stream.openedOk(), "Cannot create screenshot");
        require(juce::PNGImageFormat().writeImageToStream(image,stream), "Screenshot failed");
        std::cout << "Actual JUCE pixels / controls " << size.x << "x" << size.y << ": PASS\n";
    }
    editor->control(1).setValue(-36, juce::sendNotificationSync);
    require(std::abs(raw(p,"threshold") + 36) < .001f, "Dial did not reach processor");
    for (int i=0; i<p.getNumPrograms(); ++i) { editor->choosePreset(i); require(p.getCurrentProgram()==i && !p.modified(), "Preset selection failed"); }
    // Sparse callbacks: the readout holds between audio blocks instead of blinking to zero.
    p.setCurrentProgram(0); p.reset();
    juce::AudioBuffer<float> audio(2,2048); juce::MidiBuffer midi;
    for (int frame=0;frame<120;++frame) {
        if (frame%3==0) {tone(audio,48000,8500,.8f,frame*2048);p.processBlock(audio,midi);}
        editor->advance(1./60);
    }
    require(editor->visual().displayedReduction()>7, "Readout flickers with large audio buffers");
    for (int i=0;i<180;++i)editor->advance(1./60);
    require(editor->visual().displayedReduction()<.01f, "Stale reduction after playback stopped");
    std::cout << "Parameter binding / preset selection / sparse callbacks / stopped transport: PASS\n";
}
}
#if defined(APEX_LITE) && APEX_LITE
void runLiteDeEsserBusTests();
#endif
int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    try {
        auto output=argc>1?juce::File(argv[1]):juce::File::getCurrentWorkingDirectory().getChildFile("deesser-captures");
        output.createDirectory(); dsp(); persistence();
       #if defined(APEX_LITE) && APEX_LITE
        runLiteDeEsserBusTests();
        litePresentation();
       #endif
        gui(output);
        std::cout << checks << " assertions; zero failures\n"; return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
}
