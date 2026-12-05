#pragma once
#include "AudioStreamingCacheCore.h"
#include "AudioWindowReaderCore.h"

namespace DAW {
// Single worker owns this adapter. One immutable file per cache lifetime;
// source changes require quiescence and a fresh cache/worker. Epoch is for
// seek/transport invalidation only. All disk reads stay on worker side.
class AudioStreamingWorkerCore final
{
public:
    bool openWav(const juce::File& file)
    {
        if(!reader_.openWav(file))return false;
        scratch_=juce::AudioBuffer<float>(int(reader_.channels()),AudioStreamingCacheCore::maxFrames);
        return true;
    }
    // External PCM must belong exclusively to this session and outlive the
    // reader. Attach on the worker/control thread before any service calls.
    bool openWavPooled(const juce::File& file,float* left,float* right,int capacity,
                       std::int64_t expectedFrames,unsigned expectedChannels,double expectedRate=0.0)
    {
        reader_.close();
        if(!left||!right||left==right||capacity<AudioStreamingCacheCore::maxFrames||
           expectedFrames<=0||(expectedChannels!=1&&expectedChannels!=2))return false;
        if(!reader_.openWav(file))return false;
        if(reader_.length()!=expectedFrames||reader_.channels()!=expectedChannels||
           (expectedRate!=0.0&&reader_.sampleRate()!=expectedRate))
        {reader_.close();return false;}
        float* planes[]{left,right};
        scratch_.setDataToReferTo(planes,int(expectedChannels),AudioStreamingCacheCore::maxFrames);
        return true;
    }
    // Worker-owned diagnostic, only inspect while quiescent on that owner.
    bool usesScratch(const float* left,const float* right)const noexcept
    {
        return reader_.channels()!=0&&scratch_.getNumChannels()==int(reader_.channels())&&
            scratch_.getReadPointer(0)==left&&
            (reader_.channels()==1||scratch_.getReadPointer(1)==right);
    }
    bool serviceOne(AudioStreamingCacheCore& cache)noexcept
    {
        return cache.serviceOne([this](const AudioStreamingCacheCore::Key& key,float* l,float* r)
        {
            const auto result=reader_.read(key.start,key.count,scratch_);
            using Status=AudioWindowReaderCore::Status;
            if(result.status!=Status::complete&&result.status!=Status::padded)return -1;
            std::copy_n(scratch_.getReadPointer(0),result.decodedFrames,l);
            std::copy_n(scratch_.getReadPointer(scratch_.getNumChannels()-1),result.decodedFrames,r);
            return result.decodedFrames;
        });
    }
private:
    AudioWindowReaderCore reader_;
    juce::AudioBuffer<float> scratch_;
};
}
