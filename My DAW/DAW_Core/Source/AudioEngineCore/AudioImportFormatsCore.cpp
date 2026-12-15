#include "AudioImportFormatsCore.h"
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#if defined(APEX_LINKED_OPUSFILE)
 #include <opusfile.h>
#endif

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <wrl/client.h>
 #pragma comment(lib, "mfplat.lib")
 #pragma comment(lib, "mfreadwrite.lib")
 #pragma comment(lib, "mfuuid.lib")
 #pragma comment(lib, "ole32.lib")
#elif JUCE_ANDROID
 #include <media/NdkMediaCodec.h>
 #include <media/NdkMediaExtractor.h>
 #include <media/NdkMediaFormat.h>
 #include <fcntl.h>
 #include <unistd.h>
#endif

namespace DAW::AudioImport
{
namespace
{
thread_local juce::String error;

struct Decoded
{
    int channels = 0;
    int rate = 0;
    std::vector<float> samples;

    bool append(const float* source, size_t count)
    {
        if (count > static_cast<size_t>(std::numeric_limits<int>::max()) - samples.size())
            return false;
        samples.insert(samples.end(), source, source + count);
        return true;
    }

    bool valid() const
    {
        return channels > 0 && channels <= 32 && rate > 0 && rate <= 768000
            && !samples.empty() && samples.size() % static_cast<size_t>(channels) == 0
            && std::all_of(samples.begin(), samples.end(), [](float value) { return std::isfinite(value); });
    }
};

// The public libopusfile C ABI. The packaged DLL/.so contains the pinned
// libopusfile, libopus and libogg implementations; no shell process is used.
#if defined(APEX_LINKED_OPUSFILE)
using OpusCallbacks = OpusFileCallbacks;
#else
struct OpusCallbacks
{
    int (*read)(void*, unsigned char*, int);
    int (*seek)(void*, int64_t, int);
    int64_t (*tell)(void*);
    int (*close)(void*);
};
#endif

bool decodeOpus(juce::InputStream& input, Decoded& audio)
{
    char signature[4] {};
    input.setPosition(0);
    input.read(signature, sizeof(signature));
    input.setPosition(0);
    if (std::memcmp(signature, "OggS", 4) != 0)
        return false;

   #if defined(APEX_LINKED_OPUSFILE)
    const auto open = &op_open_callbacks;
    const auto free = &op_free;
    const auto channels = &op_channel_count;
    const auto total = &op_pcm_total;
    const auto read = &op_read_float;
   #else
    juce::DynamicLibrary library;
   #if JUCE_WINDOWS
    const auto path = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
        .getSiblingFile("ApexImportOpus.dll").getFullPathName();
   #elif JUCE_ANDROID
    const juce::String path = "libApexImportOpus.so";
   #else
    const auto path = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
        .getSiblingFile("libApexImportOpus.so").getFullPathName();
   #endif
    if (!library.open(path))
    {
        error = "The Opus audio decoder is missing from this installation.";
        return false;
    }
    const auto open = reinterpret_cast<void* (*)(void*, const OpusCallbacks*, const unsigned char*, size_t, int*)>(library.getFunction("op_open_callbacks"));
    const auto free = reinterpret_cast<void (*)(void*)>(library.getFunction("op_free"));
    const auto channels = reinterpret_cast<int (*)(const void*, int)>(library.getFunction("op_channel_count"));
    const auto total = reinterpret_cast<int64_t (*)(const void*, int)>(library.getFunction("op_pcm_total"));
    const auto read = reinterpret_cast<int (*)(void*, float*, int, int*)>(library.getFunction("op_read_float"));
    if (!open || !free || !channels || !total || !read)
        return false;
   #endif
    const OpusCallbacks callbacks {
        [](void* stream, unsigned char* destination, int bytes) { return static_cast<juce::InputStream*>(stream)->read(destination, bytes); },
        [](void* stream, int64_t offset, int origin)
        {
            auto& source = *static_cast<juce::InputStream*>(stream);
            const auto base = origin == 0 ? int64_t{} : origin == 1 ? source.getPosition() : source.getTotalLength();
            if (base < 0 || (offset > 0 && base > std::numeric_limits<int64_t>::max() - offset)
                || (offset < 0 && offset < -base))
                return -1;
            return source.setPosition(base + offset) ? 0 : -1;
        },
        [](void* stream) -> int64_t { return static_cast<juce::InputStream*>(stream)->getPosition(); },
        nullptr
    };
    int status = 0;
    auto* decoder = open(&input, &callbacks, nullptr, 0, &status);
    if (!decoder)
        return false;
    const auto cleanup = juce::ScopeGuard { [&] { free(decoder); } };
    audio.channels = channels(decoder, 0);
    audio.rate = 48000;
    const auto frames = total(decoder, -1);
    if (audio.channels <= 0 || audio.channels > 8 || frames <= 0
        || frames > std::numeric_limits<int>::max() / audio.channels)
        return false;
    audio.samples.reserve(static_cast<size_t>(frames) * static_cast<size_t>(audio.channels));
    std::array<float, 5760 * 8> block {};
    for (;;)
    {
        int link = 0;
        const int count = read(decoder, block.data(), static_cast<int>(block.size()), &link);
        if (count < 0 || (count > 0 && channels(decoder, link) != audio.channels))
            return false;
        if (count == 0)
            break;
        if (!audio.append(block.data(), static_cast<size_t>(count) * static_cast<size_t>(audio.channels)))
            return false;
    }
    return static_cast<int64_t>(audio.samples.size() / static_cast<size_t>(audio.channels)) == frames && audio.valid();
}

#if JUCE_WINDOWS
bool decodeNative(const juce::File& file, Decoded& audio)
{
    const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com) && com != RPC_E_CHANGED_MODE)
        return false;
    const auto closeCom = juce::ScopeGuard { [&] { if (SUCCEEDED(com)) CoUninitialize(); } };
    if (FAILED(MFStartup(MF_VERSION)))
        return false;
    const auto shutdown = juce::ScopeGuard { [] { MFShutdown(); } };
    using Microsoft::WRL::ComPtr;
    ComPtr<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromURL(file.getFullPathName().toWideCharPointer(), nullptr, &reader)))
        return false;
    if (FAILED(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE))
        || FAILED(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE)))
        return false;
    ComPtr<IMFMediaType> requested;
    if (FAILED(MFCreateMediaType(&requested))
        || FAILED(requested->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio))
        || FAILED(requested->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float))
        || FAILED(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, requested.Get())))
        return false;
    ComPtr<IMFMediaType> format;
    if (FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &format)))
        return false;
    audio.channels = static_cast<int>(MFGetAttributeUINT32(format.Get(), MF_MT_AUDIO_NUM_CHANNELS, 0));
    audio.rate = static_cast<int>(MFGetAttributeUINT32(format.Get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0));
    if (audio.channels <= 0 || audio.channels > 32 || audio.rate <= 0)
        return false;
    int idle = 0;
    for (;;)
    {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample))
            || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)) != 0)
            return false;
        if (sample)
        {
            idle = 0;
            ComPtr<IMFMediaBuffer> buffer;
            if (FAILED(sample->ConvertToContiguousBuffer(&buffer)))
                return false;
            BYTE* data = nullptr;
            DWORD bytes = 0;
            if (FAILED(buffer->Lock(&data, nullptr, &bytes)))
                return false;
            const auto unlock = juce::ScopeGuard { [&] { buffer->Unlock(); } };
            if (bytes % (sizeof(float) * static_cast<size_t>(audio.channels)) != 0
                || !audio.append(reinterpret_cast<const float*>(data), bytes / sizeof(float)))
                return false;
        }
        else if (++idle > 10000)
            return false;
        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            break;
    }
    return audio.valid();
}
#elif JUCE_ANDROID
bool decodeNative(const juce::File& file, Decoded& audio)
{
    const int fd = ::open(file.getFullPathName().toRawUTF8(), O_RDONLY);
    if (fd < 0)
        return false;
    const auto closeFile = juce::ScopeGuard { [&] { ::close(fd); } };
    auto* extractor = AMediaExtractor_new();
    if (!extractor)
        return false;
    const auto deleteExtractor = juce::ScopeGuard { [&] { AMediaExtractor_delete(extractor); } };
    if (AMediaExtractor_setDataSourceFd(extractor, fd, 0, file.getSize()) != AMEDIA_OK)
        return false;
    for (size_t track = 0; track < AMediaExtractor_getTrackCount(extractor); ++track)
    {
        auto* format = AMediaExtractor_getTrackFormat(extractor, track);
        if (!format)
            continue;
        const auto deleteFormat = juce::ScopeGuard { [&] { AMediaFormat_delete(format); } };
        const char* mime = nullptr;
        if (!AMediaFormat_getString(format, AMEDIAFORMAT_KEY_MIME, &mime)
            || !juce::String(mime).startsWith("audio/"))
            continue;
        auto* codec = AMediaCodec_createDecoderByType(mime);
        if (!codec)
            return false;
        const auto deleteCodec = juce::ScopeGuard { [&] { AMediaCodec_delete(codec); } };
        if (AMediaExtractor_selectTrack(extractor, track) != AMEDIA_OK
            || AMediaCodec_configure(codec, format, nullptr, nullptr, 0) != AMEDIA_OK
            || AMediaCodec_start(codec) != AMEDIA_OK)
            return false;
        const auto stop = juce::ScopeGuard { [&] { AMediaCodec_stop(codec); } };
        AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &audio.channels);
        AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_SAMPLE_RATE, &audio.rate);
        int encoding = 2; // Android PCM_16BIT default.
        bool sentEnd = false, receivedEnd = false;
        int idle = 0;
        while (!receivedEnd)
        {
            bool progressed = false;
            if (!sentEnd)
            {
                const auto index = AMediaCodec_dequeueInputBuffer(codec, 10000);
                if (index >= 0)
                {
                    size_t capacity = 0;
                    auto* data = AMediaCodec_getInputBuffer(codec, static_cast<size_t>(index), &capacity);
                    if (!data || capacity == 0)
                        return false;
                    const auto bytes = AMediaExtractor_readSampleData(extractor, data, capacity);
                    sentEnd = bytes < 0;
                    const auto time = sentEnd ? int64_t{} : AMediaExtractor_getSampleTime(extractor);
                    if (AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0,
                        sentEnd ? 0 : static_cast<size_t>(bytes), static_cast<uint64_t>(juce::jmax(int64_t{}, time)),
                        sentEnd ? AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM : 0) != AMEDIA_OK)
                        return false;
                    if (!sentEnd)
                        AMediaExtractor_advance(extractor);
                    progressed = true;
                }
            }
            AMediaCodecBufferInfo info {};
            const auto index = AMediaCodec_dequeueOutputBuffer(codec, &info, 10000);
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED)
            {
                auto* output = AMediaCodec_getOutputFormat(codec);
                if (!output)
                    return false;
                const auto deleteOutput = juce::ScopeGuard { [&] { AMediaFormat_delete(output); } };
                int channels = 0, rate = 0;
                AMediaFormat_getInt32(output, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &channels);
                AMediaFormat_getInt32(output, AMEDIAFORMAT_KEY_SAMPLE_RATE, &rate);
                AMediaFormat_getInt32(output, "pcm-encoding", &encoding);
                if (!audio.samples.empty() && (channels != audio.channels || rate != audio.rate))
                    return false;
                audio.channels = channels;
                audio.rate = rate;
                progressed = true;
            }
            else if (index >= 0)
            {
                const auto release = juce::ScopeGuard { [&] { AMediaCodec_releaseOutputBuffer(codec, static_cast<size_t>(index), false); } };
                size_t capacity = 0;
                auto* data = AMediaCodec_getOutputBuffer(codec, static_cast<size_t>(index), &capacity);
                if (info.offset < 0 || info.size < 0 || static_cast<size_t>(info.offset) > capacity
                    || static_cast<size_t>(info.size) > capacity - static_cast<size_t>(info.offset)
                    || (info.size > 0 && data == nullptr) || audio.channels <= 0 || audio.channels > 32
                    || (encoding != 2 && encoding != 4))
                    return false;
                const auto bytesPerSample = encoding == 4 ? sizeof(float) : sizeof(int16_t);
                if (static_cast<size_t>(info.size) % (bytesPerSample * static_cast<size_t>(audio.channels)) != 0)
                    return false;
                const auto count = static_cast<size_t>(info.size) / bytesPerSample;
                if (count > static_cast<size_t>(std::numeric_limits<int>::max()) - audio.samples.size())
                    return false;
                for (size_t i = 0; i < count; ++i)
                {
                    float value = 0;
                    if (encoding == 4)
                        std::memcpy(&value, data + info.offset + i * sizeof(float), sizeof(float));
                    else
                    {
                        int16_t pcm = 0;
                        std::memcpy(&pcm, data + info.offset + i * sizeof(int16_t), sizeof(int16_t));
                        value = static_cast<float>(pcm) / 32768.0f;
                    }
                    audio.samples.push_back(value);
                }
                receivedEnd = (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
                progressed = true;
            }
            if (progressed) idle = 0;
            else if (++idle > 1000) return false;
        }
        return audio.valid();
    }
    return false;
}
#else
bool decodeNative(const juce::File&, Decoded&) { return false; }
#endif

class Reader final : public juce::AudioFormatReader
{
public:
    Reader(juce::InputStream* source, Decoded audio)
        : juce::AudioFormatReader(source, "APEX audio import"), audio_(std::move(audio))
    {
        sampleRate = audio_.rate;
        numChannels = static_cast<unsigned int>(audio_.channels);
        bitsPerSample = 32;
        usesFloatingPointData = true;
        lengthInSamples = static_cast<juce::int64>(audio_.samples.size() / numChannels);
    }

    bool readSamples(int* const* destinations, int destinationChannels, int offset,
                     juce::int64 start, int count) override
    {
        clearSamplesBeyondAvailableLength(destinations, destinationChannels, offset, start, count, lengthInSamples);
        for (int ch = 0; ch < destinationChannels; ++ch)
            if (auto* output = reinterpret_cast<float*>(destinations[ch]))
                for (int i = 0; i < count; ++i)
                    output[offset + i] = ch < audio_.channels
                        ? audio_.samples[static_cast<size_t>(start + i) * numChannels + static_cast<size_t>(ch)] : 0.0f;
        return true;
    }
private:
    Decoded audio_;
};

class StreamOwnerReader final : public juce::AudioFormatReader
{
public:
    StreamOwnerReader(juce::InputStream* source, std::unique_ptr<juce::AudioFormatReader> reader)
        : juce::AudioFormatReader(source, reader->getFormatName()), reader_(std::move(reader))
    {
        sampleRate = reader_->sampleRate;
        numChannels = reader_->numChannels;
        bitsPerSample = reader_->bitsPerSample;
        lengthInSamples = reader_->lengthInSamples;
        usesFloatingPointData = reader_->usesFloatingPointData;
        metadataValues = reader_->metadataValues;
    }
    bool readSamples(int* const* output, int channels, int offset, juce::int64 start, int count) override
    {
        return reader_->readSamples(output, channels, offset, start, count);
    }
private:
    // Destroy this subregion reader before AudioFormatReader deletes source.
    std::unique_ptr<juce::AudioFormatReader> reader_;
};

class ExtendedFormat final : public juce::AudioFormat
{
public:
    explicit ExtendedFormat(bool opusOnly = false)
        : juce::AudioFormat(opusOnly ? "APEX Opus" : "APEX extended audio",
                            opusOnly ? ".opus" : ".wave .opus .ogg .oga .m4a .aac .adts .mp4 .3gp .3gpp .amr .wma .webm"),
          opusOnly_(opusOnly) {}

    bool canHandleFile(const juce::File& file) override
    {
        return !opusOnly_ || file.hasFileExtension("opus;ogg;oga") || file.getFileExtension().isEmpty();
    }
    juce::Array<int> getPossibleSampleRates() override { return {}; }
    juce::Array<int> getPossibleBitDepths() override { return {16, 24, 32}; }
    bool canDoStereo() override { return true; }
    bool canDoMono() override { return true; }
    bool isCompressed() override { return true; }
    std::unique_ptr<juce::AudioFormatWriter> createWriterFor(std::unique_ptr<juce::OutputStream>&, const juce::AudioFormatWriterOptions&) override { return {}; }

    juce::AudioFormatReader* createReaderFor(juce::InputStream* input, bool deleteOnFailure) override
    {
        error.clear();
        if (input)
        {
            Decoded audio;
            if (decodeOpus(*input, audio))
                return new Reader(input, std::move(audio));
            if (opusOnly_)
            {
                if (deleteOnFailure) delete input;
                return nullptr;
            }
            // Sniff known containers explicitly. Blindly trying an MP3 parser
            // on Ogg/Opus bytes can find a false MPEG sync word in a packet.
            std::array<char, 512> signature {};
            input->setPosition(0);
            const auto bytes = input->read(signature.data(), signature.size());
            input->setPosition(0);
            std::unique_ptr<juce::AudioFormat> sniffed;
            if (bytes >= 12 && (std::memcmp(signature.data(), "RIFF", 4) == 0
                    || std::memcmp(signature.data(), "RF64", 4) == 0)
                && std::memcmp(signature.data() + 8, "WAVE", 4) == 0)
                sniffed = std::make_unique<juce::WavAudioFormat>();
            else if (bytes >= 12 && std::memcmp(signature.data(), "FORM", 4) == 0)
                sniffed = std::make_unique<juce::AiffAudioFormat>();
           #if JUCE_USE_FLAC
            else if (bytes >= 4 && std::memcmp(signature.data(), "fLaC", 4) == 0)
                sniffed = std::make_unique<juce::FlacAudioFormat>();
           #endif
           #if JUCE_USE_OGGVORBIS
            else if (bytes >= 4 && std::memcmp(signature.data(), "OggS", 4) == 0)
                sniffed = std::make_unique<juce::OggVorbisAudioFormat>();
           #endif
           #if JUCE_USE_MP3AUDIOFORMAT && !JUCE_WINDOWS && !JUCE_ANDROID
            else if (bytes >= 3 && (std::memcmp(signature.data(), "ID3", 3) == 0
                || (static_cast<unsigned char>(signature[0]) == 0xff
                    && (static_cast<unsigned char>(signature[1]) & 0xe0) == 0xe0)))
                sniffed = std::make_unique<juce::MP3AudioFormat>();
           #endif
            if (sniffed)
            {
                auto region = std::make_unique<juce::SubregionStream>(input, 0, -1, false);
                if (auto reader = std::unique_ptr<juce::AudioFormatReader>(sniffed->createReaderFor(region.release(), true)))
                    return new StreamOwnerReader(input, std::move(reader));
            }
            if (auto* file = dynamic_cast<juce::FileInputStream*>(input))
            {
                audio = {};
                if (decodeNative(file->getFile(), audio))
                    return new Reader(input, std::move(audio));
            }
        }
        if (error.isEmpty())
            error = "This audio file is damaged or its codec is not supported on this device.";
        if (deleteOnFailure)
            delete input;
        return nullptr;
    }

private:
    const bool opusOnly_;
};
}

void registerFormats(juce::AudioFormatManager& formats)
{
    formats.clearFormats();
   #if JUCE_WINDOWS || JUCE_ANDROID
    // Preserve the standard lossless/Vorbis readers. Compressed Windows media
    // uses Media Foundation (Windows) or MediaCodec (Android), then seeks
    // by decoded PCM frame. The legacy WMVCore reader returns different PCM after a
    // seek and overestimates some MP3 lengths (native regression #7708).
    // Android portable MP3 also rejected a real instrumental after opening
    // it successfully; use its platform decoder instead of that reader.
    formats.registerFormat(new juce::WavAudioFormat(), true);
    formats.registerFormat(new juce::AiffAudioFormat(), false);
    #if JUCE_USE_FLAC
     formats.registerFormat(new juce::FlacAudioFormat(), false);
    #endif
    #if JUCE_USE_OGGVORBIS
     formats.registerFormat(new juce::OggVorbisAudioFormat(), false);
    #endif
   #else
    #if JUCE_MAC || JUCE_IOS
     // Core Audio can open Opus, but its seek output can differ from sequential PCM.
     // Try the pinned decoder first for Opus, while keeping the native AAC/MP3 readers.
     formats.registerFormat(new ExtendedFormat(true), false);
    #endif
    formats.registerBasicFormats();
   #endif
    formats.registerFormat(new ExtendedFormat(), false);
}

juce::String wildcard()
{
    return "*.wav;*.wave;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.oga;*.opus;*.m4a;*.aac;*.adts;*.mp4;*.3gp;*.3gpp;*.amr;*.wma;*.webm";
}

juce::String lastError() { return error; }
}
