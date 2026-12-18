#pragma once
#include "OutputFormat.h"

namespace DAW::LinkAudio {
inline constexpr auto metadataTemplate = "before_dl:%(.{title,duration,filesize,filesize_approx,acodec})j";
inline juce::var readMetadata(const juce::File& folder) {
    return juce::JSON::parse(folder.getChildFile("media.json").loadFileAsString());
}
inline juce::String suggestedName(const juce::String& title,Format format) {
    auto name=juce::File::createLegalFileName(title).trim().trimCharactersAtEnd(". ");
    while (name.getNumBytesAsUTF8()>200) name=name.dropLastCharacters(1);
    if (name.isEmpty()) name="APEX Audio";
    const auto base=name.upToFirstOccurrenceOf(".",false,false).toUpperCase();
    if (base=="CON" || base=="PRN" || base=="AUX" || base=="NUL"
        || (base.length()==4 && (base.startsWith("COM") || base.startsWith("LPT")) && juce::CharacterFunctions::isDigit(base[3])))
        name="_"+name;
    return name+"."+info(format).extension;
}
// Progress within URL resolution, independent of the download/encode total.
// Only observable extractor milestones advance it. A slow request or retry
// leaves the last confirmed step visible while the activity bar keeps moving.
inline int readingStep(const juce::String& line) {
    if (!line.startsWithChar('[')) return 0;
    if (line.contains("Extracting URL:")) return 2;
    if (line.contains("Downloading webpage")) return 3;
    if (line.contains("client config")) return 4;
    if (line.contains("API JSON")) return 5;
    if (line.contains("Downloading player")) return 6;
    if (line.contains("Solving JS")) return 7;
    if (line.contains("manifest") || line.contains("m3u8 information")) return 8;
    if (line.startsWith("[info]") && line.contains("format(s):")) return 9;
    return 0;
}
inline juce::String readingLabel(int percent) {
    return "Reading media link... " + juce::String(juce::jlimit(0,100,percent)) + "%";
}
struct ConversionProgress {
    static constexpr double readingShare=0.12;
    double value=0;
    bool reading=true;
    int readingPercent=0;
    juce::var metadata;
    juce::String status;
    double measuredDuration=0;
    void update(const juce::File& folder) {
        if (!metadata.isObject()) metadata=readMetadata(folder);
        auto encoding=folder.getChildFile("encode.progress");
        const bool encodingStarted=encoding.existsAsFile();
        const auto partial=encodingStarted ? 0 : folder.getChildFile("source.media.part").getSize();
        const auto pct=encodingStarted ? juce::String{} : folder.getChildFile("download.pct").loadFileAsString().trim();
        if (reading && !encodingStarted && !metadata.isObject() && partial<=0 && pct.isEmpty()) {
            if (folder.isDirectory()) {
                const auto step=folder.getChildFile("reading.step").loadFileAsString().getIntValue();
                readingPercent=std::max(readingPercent,10*juce::jlimit(1,9,step));
            }
            status=readingLabel(readingPercent);
            return;
        }
        reading=false;
        readingPercent=100;
        if (encodingStarted) {
            double fraction=0;
            auto input=encoding.createInputStream();
            if (input) {
                input->setPosition(juce::jmax<juce::int64>(0,input->getTotalLength()-4096));
                auto tail=input->readEntireStreamAsString();
                double duration=double(metadata.getProperty("duration",0));
                if (duration<=0 && measuredDuration<=0) {
                    if (auto log=folder.getChildFile("encode.log").createInputStream()) {
                        char bytes[8192];
                        const int n=log->read(bytes,sizeof(bytes));
                        const auto text=juce::String::fromUTF8(bytes,n);
                        if (text.contains("Duration:")) {
                            const auto stamp=text.fromFirstOccurrenceOf("Duration:",false,false).upToFirstOccurrenceOf(",",false,false).trim();
                            auto parts=juce::StringArray::fromTokens(stamp,":","");
                            if (parts.size()==3) measuredDuration=parts[0].getIntValue()*3600+parts[1].getIntValue()*60+parts[2].getDoubleValue();
                        }
                    }
                }
                if (duration<=0) duration=measuredDuration;
                double seconds=tail.fromLastOccurrenceOf("out_time_us=",false,false).upToFirstOccurrenceOf("\n",false,false).getDoubleValue()/1.e6;
                if (tail.contains("fraction=")) fraction=tail.fromLastOccurrenceOf("fraction=",false,false).getDoubleValue();
                else if (duration>0 && tail.contains("out_time_us=")) fraction=seconds/duration;
                status="Converting audio";
                if (duration<=0 && seconds>0) status+=" ("+juce::String(seconds,0)+" s processed)";
            }
            value=std::max(value,0.72+0.27*juce::jlimit(0.,1.,fraction));
            return;
        }
        double total=double(metadata.getProperty("filesize",0));
        if (total<=0) total=double(metadata.getProperty("filesize_approx",0));
        double fraction=pct.isNotEmpty()?pct.getDoubleValue()/100.:(total>0?partial/total:0.);
        value=std::max(value,readingShare+(0.72-readingShare)*juce::jlimit(0.,1.,fraction));
        status="Downloading audio";
        if (partial>0 && fraction<=0) status+=" ("+juce::File::descriptionOfSizeInBytes(partial)+")";
    }
};
}
