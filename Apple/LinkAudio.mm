// Embedded extraction on iPhone and iPad. Called only on the conversion worker.
#include <Python/Python.h>
#import <Foundation/Foundation.h>
#include <JuceHeader.h>
#include <lame.h>
#include <opusenc.h>
#import <AudioToolbox/AudioToolbox.h>
#include "LinkAudio/ConversionProgress.h"
#include "AudioEngineCore/AudioImportFormatsCore.h"
#include <mutex>

namespace DAW::LinkAudio {
static bool startPython() {
    static std::once_flag once;
    static bool ready=false;
    std::call_once(once,[] {
        NSString* root=NSBundle.mainBundle.resourcePath;
        NSString* home=[root stringByAppendingPathComponent:@"python"];
        NSString* packages=[root stringByAppendingPathComponent:@"LinkPackages"];
        setenv("PYTHONHOME",home.fileSystemRepresentation,1);
        setenv("PYTHONPATH",packages.fileSystemRepresentation,1);
        setenv("SSL_CERT_FILE",[[packages stringByAppendingPathComponent:@"certifi/cacert.pem"] fileSystemRepresentation],1);
        PyConfig config;
        PyConfig_InitPythonConfig(&config);
        config.install_signal_handlers=0;
        config.write_bytecode=0;
        config.parse_argv=0;
        auto status=Py_InitializeFromConfig(&config);
        PyConfig_Clear(&config);
        if (!PyStatus_Exception(status)) {ready=true;PyEval_SaveThread();}
    });
    return ready;
}
static bool extract(const juce::String& url,const juce::File& folder) {
    if (!startPython()) return false;
    auto lock=PyGILState_Ensure();
    auto* module=PyImport_ImportModule("apex_link_audio");
    auto* result=module?PyObject_CallMethod(module,"download","ss",url.toRawUTF8(),folder.getFullPathName().toRawUTF8()):nullptr;
    const bool ok=result!=nullptr;
    if (!ok) PyErr_Clear();
    Py_XDECREF(result);Py_XDECREF(module);
    PyGILState_Release(lock);
    return ok;
}
class EncodeProgress {
public:
    explicit EncodeProgress(const juce::File& output)
        : file(output.getParentDirectory().getChildFile("encode.progress")) { update(0,1); }
    void update(juce::int64 frames,juce::int64 total) {
        int pct=int(100.0*frames/total);
        if (pct==previous) return;
        previous=pct;
        file.replaceWithText("fraction="+juce::String(pct/100.,2));
    }
private:
    juce::File file;
    int previous=-1;
};
static juce::String writeWithJuce(juce::AudioFormatReader& reader, const juce::File& file, Format format) {
    std::unique_ptr<juce::AudioFormat> codec;
    switch (format) {
        case Format::wav:  codec=std::make_unique<juce::WavAudioFormat>(); break;
        case Format::aiff: codec=std::make_unique<juce::AiffAudioFormat>(); break;
        case Format::flac: codec=std::make_unique<juce::FlacAudioFormat>(); break;
        case Format::ogg:  codec=std::make_unique<juce::OggVorbisAudioFormat>(); break;
        default: return "Unknown output format.";
    }
    std::unique_ptr<juce::OutputStream> output=file.createOutputStream();
    if (!output) return "Could not create the audio file.";
    auto options=juce::AudioFormatWriterOptions().withSampleRate(reader.sampleRate)
        .withNumChannels(juce::jmin(2,int(reader.numChannels))).withBitsPerSample(format==Format::ogg?16:24)
        .withQualityOptionIndex(format==Format::ogg?6:0);
    auto writer=codec->createWriterFor(output,options);
    if (!writer) return "Could not create the audio writer.";
    EncodeProgress progress(file);
    for (juce::int64 pos=0;pos<reader.lengthInSamples;pos+=8192) {
        const auto frames=juce::jmin<juce::int64>(8192,reader.lengthInSamples-pos);
        if (!writer->writeFromAudioReader(reader,pos,frames)) return "Could not encode the audio file.";
        progress.update(pos+frames,reader.lengthInSamples);
    }
    return {};
}

// Stream PCM in small blocks so conversion memory is independent of song length.
template<class Write>
static bool interleavedBlocks(juce::AudioFormatReader& reader,int channels,EncodeProgress& progress,Write write) {
    juce::AudioBuffer<float> pcm(channels,8192);
    std::vector<float> interleaved(size_t(channels)*8192);
    for (juce::int64 pos=0;pos<reader.lengthInSamples;pos+=8192) {
        const int frames=int(juce::jmin<juce::int64>(8192,reader.lengthInSamples-pos));
        if (!reader.read(&pcm,0,frames,pos,true,true)) return false;
        for (int ch=0;ch<channels;++ch)
            for (int i=0;i<frames;++i) interleaved[size_t(i)*channels+ch]=pcm.getSample(ch,i);
        if (!write(interleaved.data(),frames)) return false;
        progress.update(pos+frames,reader.lengthInSamples);
    }
    return true;
}
static juce::String writeOpus(juce::AudioFormatReader& reader,const juce::File& file,int channels) {
    std::unique_ptr<OggOpusComments,decltype(&ope_comments_destroy)> tags(ope_comments_create(),ope_comments_destroy);
    if (!tags) return "Could not initialize Opus.";
    int error=0;
    std::unique_ptr<OggOpusEnc,decltype(&ope_encoder_destroy)> encoder(
        ope_encoder_create_file(file.getFullPathName().toRawUTF8(),tags.get(),int(reader.sampleRate),channels,0,&error),ope_encoder_destroy);
    if (!encoder || error) return "Could not create the Opus file.";
    EncodeProgress progress(file);
    const bool ok=interleavedBlocks(reader,channels,progress,[&](float* data,int frames) {
        return ope_encoder_write_float(encoder.get(),data,frames)==OPE_OK;
    });
    return ok && ope_encoder_drain(encoder.get())==OPE_OK ? juce::String{} : juce::String("Opus encoding failed.");
}
static juce::String writeAAC(juce::AudioFormatReader& reader,const juce::File& file,int channels,Format format) {
    AudioStreamBasicDescription encoded{};
    encoded.mFormatID=kAudioFormatMPEG4AAC;
    encoded.mSampleRate=reader.sampleRate<=44100?44100:48000;
    encoded.mChannelsPerFrame=UInt32(channels);
    UInt32 size=sizeof(encoded);
    if (AudioFormatGetProperty(kAudioFormatProperty_FormatInfo,0,nullptr,&size,&encoded)!=noErr)
        return "Could not initialize the AAC encoder.";
    NSURL* target=[NSURL fileURLWithPath:[NSString stringWithUTF8String:file.getFullPathName().toRawUTF8()]];
    ExtAudioFileRef output=nullptr;
    if (ExtAudioFileCreateWithURL((__bridge CFURLRef)target,format==Format::aac?kAudioFileAAC_ADTSType:kAudioFileM4AType,
        &encoded,nullptr,kAudioFileFlags_EraseFile,&output)!=noErr) return "Could not create the AAC file.";
    AudioStreamBasicDescription pcm{};
    pcm.mSampleRate=reader.sampleRate; pcm.mFormatID=kAudioFormatLinearPCM;
    pcm.mFormatFlags=kAudioFormatFlagsNativeFloatPacked; pcm.mChannelsPerFrame=UInt32(channels);
    pcm.mFramesPerPacket=1;pcm.mBitsPerChannel=32;pcm.mBytesPerFrame=pcm.mBytesPerPacket=sizeof(float)*channels;
    bool ok=ExtAudioFileSetProperty(output,kExtAudioFileProperty_ClientDataFormat,sizeof(pcm),&pcm)==noErr;
    EncodeProgress progress(file);
    if (ok) ok=interleavedBlocks(reader,channels,progress,[&](float* data,int frames) {
        AudioBufferList list{};
        list.mNumberBuffers=1;list.mBuffers[0]={UInt32(channels),UInt32(sizeof(float)*channels*frames),data};
        return ExtAudioFileWrite(output,UInt32(frames),&list)==noErr;
    });
    const auto closed=ExtAudioFileDispose(output);
    return ok && closed==noErr ? juce::String{} : juce::String("AAC encoding failed.");
}
juce::String convertOnAppleMobile(const juce::String& url,const juce::File& folder,Format format) {
    @autoreleasepool {
        if (!extract(url,folder)) return "Could not read the media link on this device.";
        const auto files=folder.findChildFiles(juce::File::findFiles,false,"source.*");
        const auto meta=readMetadata(folder);
        const auto extension=juce::String(info(format).extension);
        const auto codec=meta.getProperty("acodec","").toString();
        const bool sameCodec=(format==Format::mp3 && codec=="mp3") || (format==Format::m4a && codec.startsWith("mp4a"))
            || (format==Format::flac && codec=="flac") || (format==Format::opus && codec=="opus") || (format==Format::ogg && codec=="vorbis");
        if (sameCodec && meta.getProperty("vcodec","").toString()=="none")
            for (const auto& f:files)
                if (f.hasFileExtension(extension) && f.moveFileTo(outputFile(folder,format))) return {};
        juce::AudioFormatManager formats;
        DAW::AudioImport::registerFormats(formats);
        std::unique_ptr<juce::AudioFormatReader> reader;
        for (const auto& file:files) {
            reader.reset(formats.createReaderFor(file));
            if (reader) break;
        }
        if (!reader || reader->lengthInSamples<=0 || reader->numChannels==0) return "The downloaded audio format could not be decoded.";
        const auto destination=outputFile(folder,format);
        const int channels=juce::jmin(2,int(reader->numChannels));
        if (format==Format::opus) return writeOpus(*reader,destination,channels);
        if (format==Format::m4a || format==Format::aac) return writeAAC(*reader,destination,channels,format);
        if (format!=Format::mp3) return writeWithJuce(*reader,destination,format);
        auto mp3=std::unique_ptr<lame_global_flags,decltype(&lame_close)>(lame_init(),lame_close);
        auto output=destination.createOutputStream();
        if (!mp3 || !output || !output->openedOk()) return "Could not create the MP3.";
        lame_set_in_samplerate(mp3.get(),int(reader->sampleRate));
        lame_set_num_channels(mp3.get(),reader->numChannels>1?2:1);
        lame_set_VBR(mp3.get(),vbr_default);
        lame_set_VBR_quality(mp3.get(),2);
        if (lame_init_params(mp3.get())<0) return "Unsupported source sample rate.";
        juce::AudioBuffer<float> pcm(2,8192);
        std::array<unsigned char,18000> bytes;
        EncodeProgress progress(destination);
        for (juce::int64 pos=0;pos<reader->lengthInSamples;pos+=pcm.getNumSamples()) {
            int frames=int(juce::jmin<juce::int64>(pcm.getNumSamples(),reader->lengthInSamples-pos));
            if (!reader->read(&pcm,0,frames,pos,true,true)) return "Could not read the downloaded audio.";
            int size=lame_encode_buffer_ieee_float(mp3.get(),pcm.getReadPointer(0),pcm.getReadPointer(1),frames,bytes.data(),int(bytes.size()));
            if (size<0 || !output->write(bytes.data(),size)) return "Could not write the MP3.";
            progress.update(pos+frames,reader->lengthInSamples);
        }
        const int remaining=lame_encode_flush(mp3.get(),bytes.data(),int(bytes.size()));
        if (remaining<0 || !output->write(bytes.data(),remaining)) return "Could not finish the MP3.";
        output->flush();return output->getStatus().getErrorMessage();
    }
}
}
