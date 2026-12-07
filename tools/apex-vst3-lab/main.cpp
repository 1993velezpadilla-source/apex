#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <memory>

static std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }

struct Options
{
    std::string mode = "probe";
    std::string pluginPath;
    std::string outDir;
    std::string inputWav;
    double seconds = 2.0;
    double sampleRate = 48000.0;
    int blockSize = 512;
    std::string signal = "sine";
    double freq = 1000.0;
    double amplitude = 0.1;
    double toneSeconds = 1.0;
    double toneFreq = 1100.0;
    std::map<std::string, std::string> setParams;
    bool fixture = false;
};

static void usage()
{
    std::cout <<
        "Usage:\n"
        "  ApexVst3Lab --probe <plugin.vst3>\n"
        "  ApexVst3Lab --capture <plugin.vst3> <outdir> [--rate N] [--block N] [--seconds N]\n"
        "              [--input local.wav | --signal sine|dualtone|impulse|step|burst|recprobe|recgate] [--freq N] [--tonefreq N] [--amp N] [--set name=value ...]\n"
        "  ApexVst3Lab --fixture <plugin.vst3>\n";
}

static void writeSummary(const juce::File& f, const juce::String& text)
{
    f.replaceWithText(text);
}

int main(int argc, char** argv)
{
    if (argc < 2) { usage(); return 2; }
    Options opt;
    std::string first = argv[1];
    if (first == "--fixture") { opt.mode = "fixture"; opt.fixture = true; }
    else if (first == "--probe") opt.mode = "probe";
    else if (first == "--capture") opt.mode = "capture";
    else { usage(); return 2; }
    if (argc < 3) { usage(); return 2; }
    opt.pluginPath = argv[2];
    int i = 3;
    if (opt.mode == "capture")
    {
        if (argc < 4) { usage(); return 2; }
        opt.outDir = argv[3];
        i = 4;
    }
    for (; i < argc; ++i)
    {
        std::string a = argv[i];
        auto next = [&](double& dst) { if (i + 1 < argc) dst = std::atof(argv[++i]); };
        if (a == "--rate") next(opt.sampleRate);
        else if (a == "--block") { if (i + 1 < argc) opt.blockSize = std::atoi(argv[++i]); }
        else if (a == "--seconds") next(opt.seconds);
        else if (a == "--signal") { if (i + 1 < argc) opt.signal = argv[++i]; }
        else if (a == "--input" && i + 1 < argc) opt.inputWav = argv[++i];
        else if (a == "--freq") next(opt.freq);
        else if (a == "--tonefreq") next(opt.toneFreq);
        else if (a == "--amp") next(opt.amplitude);
        else if (a == "--tone") next(opt.toneSeconds);
        else if (a == "--set")
        {
            if (i + 1 < argc)
            {
                std::string kv = argv[++i];
                auto eq = kv.find('=');
                if (eq != std::string::npos) opt.setParams[kv.substr(0, eq)] = kv.substr(eq + 1);
            }
        }
        else { std::cerr << "Unknown option: " << a << "\n"; return 2; }
    }

    std::unique_ptr<juce::AudioFormatReader> inputReader;
    if (!opt.inputWav.empty())
    {
        if (opt.mode != "capture") return 2;
        juce::WavAudioFormat wav;
        auto file = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(opt.inputWav.c_str()));
        auto stream = file.createInputStream();
        if (!stream) { std::cerr << "INPUT_OPEN_FAILED\n"; return 2; }
        inputReader.reset(wav.createReaderFor(stream.release(), true));
        if (!inputReader || inputReader->numChannels < 1 || inputReader->numChannels > 2
            || (inputReader->sampleRate != 44100 && inputReader->sampleRate != 48000 && inputReader->sampleRate != 96000)
            || inputReader->lengthInSamples < inputReader->sampleRate * .5
            || inputReader->lengthInSamples > inputReader->sampleRate * 299.)
        { std::cerr << "INPUT_UNSUPPORTED: mono/stereo WAV, 44.1/48/96 kHz, .5 to 299 seconds\n"; return 2; }
        opt.sampleRate = inputReader->sampleRate;
        opt.seconds = double(inputReader->lengthInSamples) / opt.sampleRate;
        opt.signal = "file";
    }
    if (opt.blockSize < 1 || opt.blockSize > 8192) return 2;
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::File pluginFile = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(opt.pluginPath.c_str()));
    if (!pluginFile.exists())
    {
        juce::File direct(juce::String::fromUTF8(opt.pluginPath.c_str()));
        if (direct.exists()) pluginFile = direct;
    }
    if (!pluginFile.exists()) { std::cerr << "BLOCKED: plugin path missing: " << opt.pluginPath << "\n"; return 3; }

    juce::AudioPluginFormatManager manager;
    auto* format = new juce::VST3PluginFormat();
    manager.addFormat(format);
    juce::OwnedArray<juce::PluginDescription> types;
    const auto started = juce::Time::getMillisecondCounterHiRes();
    std::cout << "SCANNING=" << pluginFile.getFullPathName() << std::endl;
    format->findAllTypesForFile(types, pluginFile.getFullPathName());
    std::cout << "DISCOVERED=" << types.size()
              << " scan_ms=" << (juce::Time::getMillisecondCounterHiRes() - started) << std::endl;
    if (types.isEmpty()) { std::cerr << "NO_PLUGIN_CLASS_FOUND\n"; return 4; }
    for (int t = 0; t < types.size(); ++t)
        std::cout << "CLASS[" << t << "]=" << types[t]->name << " | manufacturer=" << types[t]->manufacturerName
                  << " | version=" << types[t]->version << " | uid=" << types[t]->createIdentifierString() << std::endl;

    if (opt.mode == "fixture" && types[0]->name != "Apex Lab Gain") return 5;

    juce::String error;
    auto instance = manager.createPluginInstance(*types[0], opt.sampleRate, opt.blockSize, error);
    if (instance == nullptr) { std::cerr << "LOAD_FAILED: " << error << "\n"; return 6; }
    std::cout << "INSTANCE_CREATED; parameters=" << instance->getParameters().size()
              << " inputs=" << instance->getTotalNumInputChannels()
              << " outputs=" << instance->getTotalNumOutputChannels() << std::endl;

    if (opt.mode == "probe" || opt.mode == "fixture")
    {
        if (!opt.outDir.empty())
        {
            juce::File out(opt.outDir); out.createDirectory();
            juce::String txt;
            txt << "plugin=" << pluginFile.getFullPathName() << "\n";
            txt << "class=" << types[0]->name << "\nmanufacturer=" << types[0]->manufacturerName << "\n";
            txt << "version=" << types[0]->version << "\nuid=" << types[0]->createIdentifierString() << "\n";
            txt << "inputs=" << instance->getTotalNumInputChannels() << " outputs=" << instance->getTotalNumOutputChannels() << "\n";
            for (auto* p : instance->getParameters())
                txt << "param name=\"" << p->getName(128) << "\" label=\"" << p->getLabel()
                    << "\" text=\"" << p->getCurrentValueAsText() << "\" value=" << p->getValue() << "\n";
            writeSummary(out.getChildFile("probe.txt"), txt);
        }
        std::cout << "PROBE_DONE\n";
        return 0;
    }

    juce::File out(opt.outDir);
    out.createDirectory();
    juce::File wavDir = out.getChildFile("wav"); wavDir.createDirectory();

    for (auto& kv : opt.setParams)
    {
        bool found = false;
        for (auto* p : instance->getParameters())
        {
            if (lower(p->getName(128).toStdString()) == lower(kv.first))
            {
                double v = std::atof(kv.second.c_str());
                if (v > 1.0) v = 1.0;
                if (v < 0.0) v = 0.0;
                p->setValueNotifyingHost((float)v);
                found = true;
                std::cout << "SET_PARAM \"" << p->getName(128) << "\" normalized=" << v << " text=" << p->getCurrentValueAsText() << std::endl;
            }
        }
        if (!found) { std::cout << "SET_PARAM_NOT_FOUND \"" << kv.first << "\"" << std::endl; if (inputReader) return 7; }
    }

    juce::String paramsTxt;
    paramsTxt << "plugin=" << pluginFile.getFullPathName() << "\n";
    paramsTxt << "class=" << types[0]->name << " | version=" << types[0]->version << "\n";
    paramsTxt << "inputs=" << instance->getTotalNumInputChannels() << " outputs=" << instance->getTotalNumOutputChannels() << "\n";
    for (auto* p : instance->getParameters())
        paramsTxt << "param name=\"" << p->getName(128) << "\" label=\"" << p->getLabel()
                  << "\" text=\"" << p->getCurrentValueAsText() << "\" value=" << p->getValue() << "\n";
    writeSummary(out.getChildFile("parameters.txt"), paramsTxt);

    auto layout = instance->getBusesLayout();
    if (layout.inputBuses.size() > 0) layout.inputBuses.set(0, juce::AudioChannelSet::stereo());
    if (layout.outputBuses.size() > 0) layout.outputBuses.set(0, juce::AudioChannelSet::stereo());
    if (!instance->setBusesLayout(layout))
        std::cout << "WARN setBusesLayout(stereo) returned false" << std::endl;

    const int total = inputReader ? static_cast<int>(inputReader->lengthInSamples) : (int)std::lround(opt.seconds * opt.sampleRate);
    const int tail = (int)std::lround(0.5 * opt.sampleRate);
    juce::AudioBuffer<float> dry(2, total + tail);
    dry.clear();
    juce::Random rng(0xC0FFEE);
    if (inputReader)
    {
        if (!inputReader->read(&dry, 0, total, 0, true, true)) return 8;
        if (inputReader->numChannels == 1) dry.copyFrom(1, 0, dry, 0, 0, total);
        for (int ch=0; ch<2; ++ch) for(int n=0; n<total; ++n)
            if (!std::isfinite(dry.getSample(ch,n))) return 8;
    }
    else for (int n = 0; n < total + tail; ++n)
    {
        double t = n / opt.sampleRate;
        double s = 0.0;
        if (opt.signal == "sine") s = opt.amplitude * std::sin(2.0 * juce::MathConstants<double>::pi * opt.freq * t);
        else if (opt.signal == "dualtone")
            s = 0.5 * opt.amplitude * (std::sin(2.0 * juce::MathConstants<double>::pi * opt.freq * t)
                                     + std::sin(2.0 * juce::MathConstants<double>::pi * opt.toneFreq * t));
        else if (opt.signal == "impulse") s = (n == (int)std::lround(0.1 * opt.sampleRate)) ? opt.amplitude : 0.0;
        else if (opt.signal == "step") s = (n >= (int)std::lround(0.5 * opt.sampleRate) && t < opt.seconds) ? opt.amplitude : 0.0;
        else if (opt.signal == "burst") s = (t < juce::jmin(opt.toneSeconds, opt.seconds)) ? opt.amplitude * std::sin(2.0 * juce::MathConstants<double>::pi * opt.freq * t) : 0.0;
        else if (opt.signal == "recprobe") s = (t < juce::jmin(opt.toneSeconds, opt.seconds)) ? opt.amplitude * std::sin(2.0 * juce::MathConstants<double>::pi * opt.freq * t) : (opt.amplitude * 0.01) * std::sin(2.0 * juce::MathConstants<double>::pi * opt.freq * t);
        else if (opt.signal == "recgate")
        {
            const double gateOn = 0.5;
            const double gateOff = gateOn + juce::jmin(opt.toneSeconds, juce::jmax(0.0, opt.seconds - gateOn));
            const double level = (t >= gateOn && t < gateOff) ? opt.amplitude : opt.amplitude * 0.01;
            s = level * std::sin(2.0 * juce::MathConstants<double>::pi * opt.freq * t);
        }
        else s = opt.amplitude * std::sin(2.0 * juce::MathConstants<double>::pi * opt.freq * t);
        dry.setSample(0, n, (float)s);
        dry.setSample(1, n, (float)s);
    }

    instance->setNonRealtime(true);
    instance->setRateAndBufferSizeDetails(opt.sampleRate, opt.blockSize);
    instance->prepareToPlay(opt.sampleRate, opt.blockSize);
    const int reportedLatencySamples = instance->getLatencySamples();
    std::cout << "HOST_REPORTED_LATENCY_SAMPLES=" << reportedLatencySamples << std::endl;
    juce::AudioBuffer<float> wet(2, total + tail);
    wet.clear();
    juce::AudioBuffer<float> blockBuf(2, opt.blockSize);
    juce::MidiBuffer midi;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    for (int pos = 0; pos < total + tail; pos += opt.blockSize)
    {
        const int n = juce::jmin(opt.blockSize, (total + tail) - pos);
        blockBuf.clear();
        for (int ch = 0; ch < 2; ++ch)
            blockBuf.copyFrom(ch, 0, dry, ch, pos, n);
        juce::AudioBuffer<float> sub(blockBuf.getArrayOfWritePointers(), 2, n);
        instance->processBlock(sub, midi);
        for (int ch = 0; ch < 2; ++ch)
            wet.copyFrom(ch, pos, sub, ch, 0, n);
    }
    const double elapsedMs = juce::Time::getMillisecondCounterHiRes() - t0;
    instance->releaseResources();

    auto writeWav = [&](const juce::File& file, juce::AudioBuffer<float>& buf)
    {
        file.deleteFile();
        juce::FileOutputStream os(file);
        if (!os.openedOk()) { std::cerr << "WAV_OPEN_FAILED " << file.getFullPathName() << "\n"; return; }
        const juce::uint32 frames = (juce::uint32) buf.getNumSamples();
        const juce::uint32 dataBytes = frames * 2u * 4u;
        auto put16 = [&](juce::uint16 v) { const char b[2] { (char)(v & 0xff), (char)((v >> 8) & 0xff) }; os.write(b,2); };
        auto put32 = [&](juce::uint32 v) { const char b[4] { (char)(v & 0xff), (char)((v >> 8) & 0xff), (char)((v >> 16) & 0xff), (char)((v >> 24) & 0xff) }; os.write(b,4); };
        auto tag = [&](const char* s) { os.write(s,4); };
        tag("RIFF"); put32(36u + dataBytes); tag("WAVE"); tag("fmt "); put32(16u);
        put16(3u); put16(2u); put32((juce::uint32) opt.sampleRate);
        put32((juce::uint32) opt.sampleRate * 8u); put16(8u); put16(32u);
        tag("data"); put32(dataBytes);
        for (juce::uint32 i = 0; i < frames; ++i)
            for (int ch = 0; ch < 2; ++ch)
            {
                const float v = buf.getSample(ch, (int) i);
                const char b[4] { (char)(((const unsigned char*)&v)[0]), (char)(((const unsigned char*)&v)[1]),
                                  (char)(((const unsigned char*)&v)[2]), (char)(((const unsigned char*)&v)[3]) };
                os.write(b,4);
            }
    };
    juce::String stem = juce::String((int)std::lround(opt.sampleRate)) + "Hz_" + juce::String(opt.signal) + "_" + juce::String(opt.blockSize) + "blk";
    juce::File dryFile = wavDir.getChildFile("dry_" + stem + ".wav");
    juce::File wetFile = wavDir.getChildFile("wet_" + stem + ".wav");
    writeWav(dryFile, dry);
    writeWav(wetFile, wet);

    auto goertzel = [&](juce::AudioBuffer<float>& b, int ch, int start, int len, double freq)
    {
        const double w = 2.0 * juce::MathConstants<double>::pi * freq / opt.sampleRate;
        const double c = 2.0 * std::cos(w);
        double s0 = 0.0, s1 = 0.0, s2 = 0.0;
        for (int i = 0; i < len; ++i)
        {
            const double x = b.getSample(ch, start + i);
            s0 = x + c * s1 - s2; s2 = s1; s1 = s0;
        }
        const double re = s1 - s2 * std::cos(w);
        const double im = s2 * std::sin(w);
        return std::sqrt(re * re + im * im) * 2.0 / juce::jmax(1, len);
    };
    auto rmsOf = [&](juce::AudioBuffer<float>& b, int start, int len)
    {
        int s = juce::jlimit(0, b.getNumSamples() - 1, start);
        len = juce::jlimit(1, b.getNumSamples() - s, len);
        double ss = 0.0;
        for (int n = s; n < s + len; ++n) { double v = b.getSample(0, n); ss += v * v; }
        return std::sqrt(ss / len);
    };
    juce::String analysis;
    int ssStart, ssLen;
    if (opt.signal == "burst" || opt.signal == "recprobe")
    {
        ssStart = (int)std::lround(juce::jmin(opt.toneSeconds * 0.7, opt.seconds * 0.7) * opt.sampleRate);
        ssLen = (int)std::lround(0.2 * opt.sampleRate);
    }
    else { ssStart = (int)std::lround(0.5 * opt.sampleRate); ssLen = (int)std::lround(0.3 * opt.sampleRate); }
    ssStart = juce::jlimit(0, dry.getNumSamples() - 1, ssStart);
    ssLen = juce::jlimit(1, dry.getNumSamples() - ssStart, ssLen);
    std::vector<double> h(11, 0.0);
    for (int k = 1; k <= 10; ++k) h[k] = goertzel(wet, 0, ssStart, ssLen, opt.freq * k);
    double harmSq = 0.0;
    for (int k = 2; k <= 10; ++k) harmSq += h[k] * h[k];
    double thd = h[1] > 0 ? std::sqrt(harmSq) / h[1] : 0.0;
    double thdDb = thd > 0 ? 20.0 * std::log10(thd) : -999.0;
    analysis << "steady_window_start=" << ssStart << " len=" << ssLen << "\n";
    analysis << "h1=" << h[1];
    for (int k = 2; k <= 10; ++k) analysis << " h" << k << "=" << h[k];
    analysis << "\n";
    analysis << "thd=" << thd << " thd_dB=" << thdDb << "\n";
    if (opt.signal == "burst" || opt.signal == "recprobe")
    {
        const int toneEnd = (int)std::lround(juce::jmin(opt.toneSeconds, opt.seconds) * opt.sampleRate);
        const double toneRms = rmsOf(wet, ssStart, ssLen);
        const double baseline = rmsOf(wet, wet.getNumSamples() - (int)std::lround(0.4 * opt.sampleRate), (int)std::lround(0.4 * opt.sampleRate));
        analysis << "tone_rms=" << toneRms << " baseline_rms=" << baseline << "\n";
        const double offs[] = { 0.0, 0.05, 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0 };
        for (double o : offs)
        {
            const int idx = toneEnd + (int)std::lround(o * opt.sampleRate);
            if (idx + (int)std::lround(0.02 * opt.sampleRate) > wet.getNumSamples()) continue;
            const double r = rmsOf(wet, idx, (int)std::lround(0.02 * opt.sampleRate));
            const double rel = toneRms > 0 ? 20.0 * std::log10(juce::jmax(1e-12, r / toneRms)) : -999.0;
            const double gr = baseline > 0 ? 20.0 * std::log10(juce::jmax(1e-12, r / baseline)) : -999.0;
            analysis << "recovery_t=" << o << "s rms=" << r << " rel_to_tone_dB=" << rel << " probe_rel_dB=" << gr << "\n";
        }
    }


    auto stats = [&](juce::AudioBuffer<float>& b, int start, int len)
    {
        double sum = 0.0; float peak = 0.0f; double sumsq = 0.0; int cnt = 0;
        for (int ch = 0; ch < 2; ++ch)
            for (int n = start; n < start + len; ++n)
            {
                float v = b.getSample(ch, n);
                sum += v; sumsq += (double)v * v; cnt++;
                peak = juce::jmax(peak, std::abs(v));
            }
        return std::make_tuple(sum / juce::jmax(1, cnt), std::sqrt(sumsq / juce::jmax(1, cnt)), peak);
    };
    int statStart = (int)std::lround(0.2 * opt.sampleRate);
    int statLen = juce::jmax(1, (int)std::lround(0.3 * opt.sampleRate));
    auto [dryMean, dryRms, dryPeak] = stats(dry, statStart, statLen);
    auto [wetMean, wetRms, wetPeak] = stats(wet, statStart, statLen);
    double corr = 0.0; double dsum = 0.0, wsum = 0.0;
    for (int n = statStart; n < statStart + statLen; ++n)
    {
        double d = dry.getSample(0, n), w = wet.getSample(0, n);
        dsum += d * d; wsum += w * w; corr += d * w;
    }
    double corrCoef = (dsum > 0 && wsum > 0) ? corr / std::sqrt(dsum * wsum) : 0.0;
    juce::String summary;
    summary << "plugin=" << pluginFile.getFullPathName() << "\n";
    summary << "class=" << types[0]->name << " version=" << types[0]->version << "\n";
    summary << "sampleRate=" << opt.sampleRate << " blockSize=" << opt.blockSize << " seconds=" << opt.seconds
            << " signal=" << opt.signal << " freq=" << opt.freq << " amp=" << opt.amplitude << " tone=" << opt.toneSeconds << "\n";
    if (opt.signal == "dualtone") summary << "toneFreq=" << opt.toneFreq << "\n";
    summary << "host_reported_latency_samples=" << reportedLatencySamples << "\n";
    summary << "render_ms=" << elapsedMs << "\n";
    summary << "dry_rms=" << dryRms << " dry_peak=" << dryPeak << "\n";
    summary << "wet_rms=" << wetRms << " wet_peak=" << wetPeak << "\n";
    summary << "rms_ratio_wet_over_dry=" << (dryRms > 0 ? wetRms / dryRms : 0.0) << "\n";
    summary << "correlation_dry_wet=" << corrCoef << "\n";
    summary << analysis;
    summary << "dry_wav=" << dryFile.getFullPathName() << "\n";
    summary << "wet_wav=" << wetFile.getFullPathName() << "\n";
    writeSummary(out.getChildFile("summary_" + stem + ".txt"), summary);
    std::cout << summary << std::endl;
    std::cout << "CAPTURE_DONE\n";
    return 0;
}
