#pragma once
#include <JuceHeader.h>
#include "AudioReadWindowCore.h"
#include <cmath>
#include <memory>

namespace DAW {
// Single control/worker owner only. File I/O and JUCE decoder work may block
// or allocate. NEVER call open/read/close on a real-time audio callback.
// No playback-cache publication or source mutation.
class AudioWindowReaderCore final
{
public:
    static constexpr int maxWindowFrames=16384;
    enum class Status { invalid, complete, padded, ioFailure };
    struct Result { Status status=Status::invalid; int decodedFrames=0; };

    bool openWav(const juce::File& file)
    {
        close();
        juce::WavAudioFormat format;
        auto stream=file.createInputStream();
        if(!stream)return false;
        auto candidate=std::unique_ptr<juce::AudioFormatReader>(
            format.createReaderFor(stream.release(),true));
        if(!candidate||candidate->lengthInSamples<=0||
           (candidate->numChannels!=1&&candidate->numChannels!=2)||
           !std::isfinite(candidate->sampleRate)||candidate->sampleRate<=0)
            return false;
        reader_=std::move(candidate);
        return true;
    }
    void close() noexcept {reader_.reset();}
    std::int64_t length()const noexcept{return reader_?reader_->lengthInSamples:0;}
    unsigned channels()const noexcept{return reader_?reader_->numChannels:0;}
    double sampleRate()const noexcept{return reader_?reader_->sampleRate:0.0;}

    // Destination must be preallocated with exactly the source channel count.
    // An invalid request leaves destination unchanged. Valid requests clear
    // only the requested region; EOF and read failure cannot expose old PCM.
    Result read(std::int64_t start,int count,juce::AudioBuffer<float>& dest,int offset=0)
    {
        if(!reader_||offset<0||offset>dest.getNumSamples()||
           dest.getNumChannels()!=int(channels()))
            return {};
        const auto window=AudioReadWindowCore::plan(length(),start,count,
            std::min(maxWindowFrames,dest.getNumSamples()-offset));
        if(!window.valid)return {};
        dest.clear(offset,count);
        if(window.readable>0 && !reader_->read(&dest,offset,window.readable,
                static_cast<juce::int64>(start),true,channels()==2))
        {
            dest.clear(offset,count);
            return {Status::ioFailure,0};
        }
        return {window.readable==count?Status::complete:Status::padded,window.readable};
    }

private:
    std::unique_ptr<juce::AudioFormatReader> reader_;
};
}
