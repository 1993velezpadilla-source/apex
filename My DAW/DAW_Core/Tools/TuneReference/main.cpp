// Independent measurement tool. Not a new APEX insert or a vendor clone.
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_cryptography/juce_cryptography.h>
#include "../../Source/TuneLiveCore/ApexTuneLiveRealtimeCore.h"
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <unordered_map>

using juce::String;
using juce::var;
using juce::File;
using Object = juce::DynamicObject;
using Settings = APEX::TuneLive::DspSettings;

static void require(bool ok, const String& message)
{
    if (!ok) throw std::runtime_error(message.toStdString());
}
static var object() { return var(new Object); }
static void put(var& value, const char* name, var field)
{
    value.getDynamicObject()->setProperty(name, std::move(field));
}
static var get(const var& value, const char* name, var fallback = {})
{
    const auto* obj = value.getDynamicObject();
    require(obj != nullptr, "Expected a JSON object");
    return obj->hasProperty(name) ? obj->getProperty(name) : fallback;
}
static double number(const var& value, const char* name, double fallback,
                     double lo, double hi, bool integral = false)
{
    const auto v = get(value, name, fallback);
    require(v.isInt() || v.isInt64() || v.isDouble(), String(name) + " must be numeric");
    const double n = static_cast<double>(v);
    require(std::isfinite(n) && n >= lo && n <= hi && (!integral || std::floor(n) == n),
            String(name) + " is out of range");
    return n;
}
static bool boolean(const var& value, const char* name, bool fallback)
{
    const auto v = get(value, name, fallback);
    require(v.isBool(), String(name) + " must be boolean");
    return static_cast<bool>(v);
}
static String hash(const File& file)
{
    auto stream = file.createInputStream();
    require(stream != nullptr, "Cannot hash input file");
    return juce::SHA256(*stream).toHexString();
}
static void writeJson(const File& file, const var& data)
{
    require(!file.exists(), "Refusing to overwrite " + file.getFullPathName());
    require(file.replaceWithText(juce::JSON::toString(data, true)), "JSON write failed");
}
static var parse(const File& file)
{
    require(file.existsAsFile(), "Missing configuration " + file.getFullPathName());
    var result;
    const auto status = juce::JSON::parse(file.loadFileAsString(), result);
    require(status.wasOk() && result.isObject(), "Invalid configuration JSON");
    return result;
}
static void knownKeys(const var& value, std::initializer_list<const char*> allowed)
{
    require(value.isObject(), "Expected settings object");
    for (const auto& property : value.getDynamicObject()->getProperties())
    {
        bool found = false;
        for (const auto* key : allowed) found = found || property.name.toString() == key;
        require(found, "Unknown configuration field: " + property.name.toString());
    }
}
static Settings nativeSettings(const var& config)
{
    knownKeys(config, {"correction", "referenceHz", "retune", "key", "scale", "wet",
        "bypass", "humanize", "flexTune", "stability", "preserveFormants",
        "vocalRange", "vibratoPreserve"});
    Settings s;
    s.correction = static_cast<float>(number(config,"correction",s.correction,0,1));
    s.referenceHz = static_cast<float>(number(config,"referenceHz",s.referenceHz,430,450));
    s.retune = static_cast<float>(number(config,"retune",s.retune,0,1));
    s.key = static_cast<int>(number(config,"key",s.key,0,11,true));
    s.scale = static_cast<int>(number(config,"scale",s.scale,0,2,true));
    s.wet = static_cast<float>(number(config,"wet",s.wet,0,1));
    s.bypass = boolean(config,"bypass",s.bypass);
    s.humanize = static_cast<float>(number(config,"humanize",s.humanize,0,1));
    s.flexTune = static_cast<float>(number(config,"flexTune",s.flexTune,0,1));
    s.stability = static_cast<float>(number(config,"stability",s.stability,0,1));
    s.preserveFormants = boolean(config,"preserveFormants",s.preserveFormants);
    s.vocalRange = static_cast<APEX::TuneLive::VocalRange>(
        static_cast<int>(number(config,"vocalRange",0,0,3,true)));
    s.vibratoPreserve = static_cast<float>(number(config,"vibratoPreserve",s.vibratoPreserve,0,1));
    return s;
}
static var serialize(const Settings& s)
{
    auto v = object();
    put(v,"correction",s.correction); put(v,"referenceHz",s.referenceHz);
    put(v,"retune",s.retune); put(v,"key",s.key); put(v,"scale",s.scale);
    put(v,"wet",s.wet); put(v,"bypass",s.bypass); put(v,"humanize",s.humanize);
    put(v,"flexTune",s.flexTune); put(v,"stability",s.stability);
    put(v,"preserveFormants",s.preserveFormants);
    put(v,"vocalRange",static_cast<int>(s.vocalRange));
    put(v,"vibratoPreserve",s.vibratoPreserve);
    return v;
}
class Clock final : public juce::AudioPlayHead
{
public:
    juce::int64 sample = 0;
    double rate = 48000;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setTimeInSamples(sample); p.setTimeInSeconds(sample/rate);
        p.setBpm(120.0); p.setPpqPosition(sample/rate*2.0);
        p.setTimeSignature(TimeSignature{4,4}); p.setIsPlaying(true);
        p.setIsRecording(false); p.setIsLooping(false);
        return p;
    }
};
struct ReleasePlugin
{
    juce::AudioPluginInstance* instance = nullptr;
    ~ReleasePlugin()
    {
        if(instance != nullptr)
        {
            try { instance->releaseResources(); instance->setPlayHead(nullptr); }
            catch(...) {} // The process still exits unsuccessfully if capture threw.
        }
    }
};
static String parameterId(const juce::AudioProcessorParameter& parameter)
{
    if (auto* hosted = dynamic_cast<const juce::HostedAudioProcessorParameter*>(&parameter))
        return hosted->getParameterID();
    return {};
}
static var parameters(juce::AudioPluginInstance& plugin)
{
    juce::Array<var> rows;
    for (const auto* p : plugin.getParameters())
    {
        auto row = object();
        put(row,"id",parameterId(*p)); put(row,"index",p->getParameterIndex());
        put(row,"name",p->getName(256)); put(row,"unit",p->getLabel());
        put(row,"normalized",p->getValue()); put(row,"default",p->getDefaultValue());
        put(row,"display",p->getCurrentValueAsText()); put(row,"steps",p->getNumSteps());
        put(row,"automatable",p->isAutomatable()); put(row,"discrete",p->isDiscrete());
        juce::Array<var> display;
        for (float v : {0.0f,0.25f,0.5f,0.75f,1.0f})
        {
            auto point = object(); put(point,"normalized",v);
            put(point,"display",p->getText(v,256)); display.add(point);
        }
        put(row,"display_samples",display); rows.add(row);
    }
    return rows;
}
static void apply(juce::AudioPluginInstance& plugin, const var& params)
{
    require(params.isObject(), "parameters must be an object keyed by native parameter ID");
    std::unordered_map<std::string, juce::AudioProcessorParameter*> ids;
    for (auto* p : plugin.getParameters())
    {
        const auto id = parameterId(*p);
        if (id.isNotEmpty())
            require(ids.emplace(id.toStdString(),p).second, "Duplicate parameter ID " + id);
    }
    for (const auto& item : params.getDynamicObject()->getProperties())
    {
        const auto id = item.name.toString();
        auto it = ids.find(id.toStdString());
        require(it != ids.end(), "Unknown parameter ID " + id);
        const auto v = number(params,id.toRawUTF8(),0,0,1);
        auto* p = it->second;
        require(p->isAutomatable(), "Parameter is not host-writable: " + id);
        p->beginChangeGesture(); p->setValueNotifyingHost(static_cast<float>(v));
        p->endChangeGesture();
    }
}

int main(int argc, char** argv)
{
    // Control/render work belongs to this independent process, never a DAW callback.
    juce::ScopedJuceInitialiser_GUI initialiser;
    File destination;
    try
    {
        require(argc == 2, "Usage: ApexTuneReference config.json");
        const File configFile = File::getCurrentWorkingDirectory().getChildFile(argv[1]);
        const var config = parse(configFile);
        knownKeys(config,{"schema","engine","plugin","component_uid","input","output",
            "inspect_only","block_size","tail_seconds","offline","parameters",
            "native_settings","fixture_gain","state_input"});
        require(number(config,"schema",1,1,1,true)==1,"Unsupported schema");
        const auto engine = get(config,"engine").toString();
        require(engine=="vst3" || engine=="tracking" || engine=="gain-fixture","Invalid engine");
        const auto output = get(config,"output").toString();
        require(output.isNotEmpty(),"output directory required");
        destination = configFile.getParentDirectory().getChildFile(output);
        require(!destination.exists(),"Output already exists; use a new directory");
        const int block = static_cast<int>(number(config,"block_size",128,1,2048,true));
        const bool inspectOnly = boolean(config,"inspect_only",false);
        const bool offline = boolean(config,"offline",false);
        const double tail = number(config,"tail_seconds",0.5,0,10);
        Settings settings = nativeSettings(get(config,"native_settings",object()));
        const float gain = static_cast<float>(number(config,"fixture_gain",1,0,2));
        require(engine=="tracking" || !config.hasProperty("native_settings"),
                "native_settings only apply to tracking");
        require(engine=="gain-fixture" || !config.hasProperty("fixture_gain"),
                "fixture_gain only applies to gain-fixture");
        require(engine=="vst3" || !config.hasProperty("parameters"),
                "parameters only apply to vst3");
        require(engine=="vst3" || (!config.hasProperty("plugin")
                && !config.hasProperty("component_uid") && !config.hasProperty("state_input")),
                "plugin/component_uid/state_input only apply to vst3");
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader;
        double rate = 48000;
        int channels = 2;
        File input;
        if (!inspectOnly)
        {
            const auto name = get(config,"input").toString();
            require(name.isNotEmpty(),"input audio required");
            input = configFile.getParentDirectory().getChildFile(name);
            reader.reset(formats.createReaderFor(input));
            require(reader != nullptr,"Cannot read audio input");
            rate = reader->sampleRate;
            channels = static_cast<int>(reader->numChannels);
            require(rate>=8000 && rate<=192000 && (channels==1 || channels==2),
                    "Requires mono/stereo input at 8..192 kHz; no implicit conversion");
            require(reader->lengthInSamples>0 && reader->lengthInSamples<=rate*600,
                    "Input must contain 0..600 seconds of audio");
        }
        auto report = object();
        put(report,"schema",1); put(report,"capture_complete",false);
        put(report,"engine",engine); put(report,"offline",offline);
        put(report,"sample_rate",rate); put(report,"channels",channels);
        put(report,"block_size",block); put(report,"config_sha256",hash(configFile));
        put(report,"hardware_loopback_measured",false);
        put(report,"os",juce::SystemStats::getOperatingSystemName());
        put(report,"juce",juce::SystemStats::getJUCEVersion());
        put(report,"tool_bitness",static_cast<int>(sizeof(void*)*8));
        juce::VST3PluginFormatHeadless format;
        Clock clock;
        // Clock outlives the plugin, including exception unwinding.
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        ReleasePlugin release;
        clock.rate = rate;
        int latency = 0;
        if (engine=="vst3")
        {
            const auto name = get(config,"plugin").toString();
            require(name.isNotEmpty(),"plugin path required");
            const auto module = configFile.getParentDirectory().getChildFile(name);
            require(module.exists(),"Plugin module not found");
            put(report,"module",module.getFullPathName());
            juce::Array<var> files;
            const auto moduleFiles = module.isDirectory()
                ? module.findChildFiles(File::findFiles,true) : juce::Array<File>{module};
            for (const auto& f : moduleFiles)
            {
                auto row = object(); put(row,"path",module.isDirectory()
                    ? f.getRelativePathFrom(module) : f.getFileName());
                put(row,"sha256",hash(f)); files.add(row);
            }
            put(report,"module_files",files);
            juce::OwnedArray<juce::PluginDescription> types;
            format.findAllTypesForFile(types,module.getFullPathName());
            require(!types.isEmpty(),"VST3 enumeration failed; check installation/activation/dependencies");
            const auto uid = get(config,"component_uid").toString();
            juce::PluginDescription* selected = nullptr;
            for (auto* type : types)
                if ((uid.isEmpty() && types.size()==1) || uid==String(type->uniqueId))
                    selected = type;
            require(selected != nullptr,"Ambiguous component; set component_uid from vendor descriptor");
            String error;
            plugin = format.createInstanceFromDescription(*selected,rate,block,error);
            require(plugin != nullptr,"Instantiation failed: " + error);
            put(report,"plugin_name",selected->name); put(report,"vendor",selected->manufacturerName);
            put(report,"version",selected->version); put(report,"component_uid",String(selected->uniqueId));
            plugin->disableNonMainBuses();
            require(plugin->setBusesLayout([&] {
                auto layout=plugin->getBusesLayout();
                require(!layout.inputBuses.isEmpty() && !layout.outputBuses.isEmpty(),
                        "Requires a main input/output bus");
                for(int i=1;i<layout.inputBuses.size();++i)
                    layout.inputBuses.set(i,juce::AudioChannelSet::disabled());
                for(int i=1;i<layout.outputBuses.size();++i)
                    layout.outputBuses.set(i,juce::AudioChannelSet::disabled());
                layout.inputBuses.set(0,channels==1?juce::AudioChannelSet::mono():juce::AudioChannelSet::stereo());
                layout.outputBuses.set(0,layout.inputBuses[0]); return layout;
            }()),"Plugin rejected exact input/output layout");
            plugin->setPlayHead(&clock); plugin->setNonRealtime(offline);
            release.instance=plugin.get();
            const auto stateName=get(config,"state_input").toString();
            if(stateName.isNotEmpty())
            {
                const auto stateFile=configFile.getParentDirectory().getChildFile(stateName);
                require(stateFile.existsAsFile() && stateFile.getSize()>0 && stateFile.getSize()<=16777216,
                        "state_input must contain an opaque JUCE host chunk of at most 16 MiB");
                juce::MemoryBlock state;
                require(stateFile.loadFileAsData(state),"Cannot read state_input");
                plugin->setStateInformation(state.getData(),static_cast<int>(state.getSize()));
                put(report,"state_input_sha256",hash(stateFile));
            }
            apply(*plugin,get(config,"parameters",object()));
            plugin->setRateAndBufferSizeDetails(rate,block); plugin->prepareToPlay(rate,block);
            latency=plugin->getLatencySamples();
            require(latency>=0 && latency<=rate*10,"Invalid or unsupported plugin latency");
            put(report,"parameters_before",parameters(*plugin));
        }
        else if (engine=="tracking") put(report,"native_settings",serialize(settings));
        put(report,"latency_samples_reported",latency);
        require(destination.createDirectory().wasOk(),"Cannot create output directory");
        writeJson(destination.getChildFile("started.json"),report);
        if (inspectOnly)
        {
            put(report,"inspection_complete",true);
            writeJson(destination.getChildFile("manifest.json"),report);
            std::cout<<"INSPECT_COMPLETE "<<destination.getFullPathName()<<"\n";
            return 0;
        }
        put(report,"input_sha256",hash(input)); put(report,"input",input.getFullPathName());
        put(report,"input_samples",reader->lengthInSamples);
        const juce::int64 total=reader->lengthInSamples+static_cast<juce::int64>(std::ceil(rate*tail));
        put(report,"output_samples",total); put(report,"tail_seconds",tail);
        juce::WavAudioFormat wav;
        auto stream=destination.getChildFile("output.wav").createOutputStream();
        require(stream != nullptr,"Cannot open PCM output");
        std::unique_ptr<juce::OutputStream> outputStream(std::move(stream));
        auto writer=wav.createWriterFor(outputStream,juce::AudioFormatWriterOptions{}
            .withSampleRate(rate).withNumChannels(channels).withBitsPerSample(32)
            .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        require(writer != nullptr,"Cannot create float32 WAV writer");
        juce::AudioBuffer<float> buffer(channels,block);
        juce::MidiBuffer midi;
        APEX::TuneLive::RealtimeCore tracking;
        if(engine=="tracking")tracking.prepare(rate,channels);
        double peak=0, energy=0;
        for(juce::int64 position=0;position<total;position+=block)
        {
            const int n=static_cast<int>(std::min<juce::int64>(block,total-position));
            buffer.clear();
            const int read=static_cast<int>(std::max<juce::int64>(0,
                std::min<juce::int64>(n,reader->lengthInSamples-position)));
            if(read>0)require(reader->read(&buffer,0,read,position,true,channels==2),"PCM read failed");
            juce::AudioBuffer<float> view(buffer.getArrayOfWritePointers(),channels,n);
            clock.sample=position; midi.clear();
            if(plugin)plugin->processBlock(view,midi);
            else if(engine=="tracking")tracking.process(view.getArrayOfWritePointers(),channels,n,settings);
            else view.applyGain(gain);
            for(int c=0;c<channels;++c)for(int i=0;i<n;++i)
            {
                const double sample=view.getSample(c,i);
                require(std::isfinite(sample),"Nonfinite rendered PCM");
                peak=std::max(peak,std::abs(sample)); energy+=sample*sample;
            }
            require(writer->writeFromAudioSampleBuffer(view,0,n),"PCM write failed");
        }
        writer.reset();
        if(plugin)
        {
            put(report,"parameters_after",parameters(*plugin));
            require(plugin->getLatencySamples()==latency,"Plugin changed latency during capture; comparison invalid");
        }
        put(report,"peak",peak); put(report,"rms",std::sqrt(energy/(total*channels)));
        put(report,"output_sha256",hash(destination.getChildFile("output.wav")));
        put(report,"capture_complete",true);
        writeJson(destination.getChildFile("manifest.json"),report);
        std::cout<<"CAPTURE_COMPLETE "<<destination.getFullPathName()<<"\n";
        return 0;
    }
    catch(const std::exception& e)
    {
        std::cerr<<"REFERENCE_CAPTURE_FAILED: "<<e.what()<<"\n";
        // A started/partial directory has no complete manifest; consumers must refuse it.
        return 1;
    }
}
