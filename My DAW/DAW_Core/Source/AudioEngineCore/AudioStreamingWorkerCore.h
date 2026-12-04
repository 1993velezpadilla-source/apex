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
        scratch_.setSize(int(reader_.channels()),AudioStreamingCacheCore::maxFrames);
        return true;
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
