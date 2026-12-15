#pragma once
#include <JuceHeader.h>
#include <array>

namespace DAW::LinkAudio {
enum class Format { mp3, wav, flac, m4a, aac, ogg, opus, aiff };
struct FormatInfo {
    Format format;
    const char* label;
    const char* extension;
    const char* encoder;
    const char* option;
    const char* value;
};

inline constexpr std::array<FormatInfo,8> formats{{
    {Format::mp3,  "MP3",        "mp3", "libmp3lame",  "-q:a","2"},
    {Format::wav,  "WAV",        "wav", "pcm_s24le",   "",    ""},
    {Format::flac, "FLAC",       "flac","flac",        "",    ""},
    {Format::m4a,  "M4A (AAC)",  "m4a", "aac",         "-b:a","192k"},
    {Format::aac,  "AAC (ADTS)", "aac", "aac",         "-b:a","192k"},
    {Format::ogg,  "Ogg Vorbis", "ogg", "libvorbis",   "-q:a","6"},
    {Format::opus, "Opus",       "opus","libopus",     "-b:a","128k"},
    {Format::aiff, "AIFF",       "aiff","pcm_s24be",   "",    ""}
}};
inline const FormatInfo& info(Format format) { return formats.at(static_cast<size_t>(format)); }
inline juce::File outputFile(const juce::File& folder,Format format) {
    return folder.getChildFile(juce::String("APEX Audio.")+info(format).extension);
}
inline juce::StringArray encoderArguments(const juce::File& folder, Format format) {
    const auto& spec=info(format);
    juce::StringArray args{"-nostdin","-hide_banner","-loglevel","info","-i",folder.getChildFile("source.media").getFullPathName(),
                           "-progress",folder.getChildFile("encode.progress").getFullPathName(),"-nostats","-map","0:a:0","-vn","-codec:a",spec.encoder};
    if (*spec.option) args.addArray({spec.option,spec.value});
    args.add(outputFile(folder,format).getFullPathName());
    return args;
}
}
