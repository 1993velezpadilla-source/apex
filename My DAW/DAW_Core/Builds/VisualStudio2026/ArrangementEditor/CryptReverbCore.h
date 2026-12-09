// ===========================================================================
// CryptReverbCore.h
// Dark stereo algorithmic reverb return for DemonAtmosphereCore.
// ===========================================================================
#pragma once
#include "PitchScaleMathCore.h"
#include <JuceHeader.h>
#include <array>

namespace ArrangementEditor
{

class CryptReverbCore
{
public:
    void prepare(double sampleRate, int maxBlockSize)
    {
        sampleRate_ = std::max(1.0, PitchScaleMathCore::sanitizeNaN(sampleRate, 44100.0));
        juce::ignoreUnused(maxBlockSize);
        const int maxDelay = static_cast<int>(sampleRate_ * 0.25);
        for (auto& line : lines_)
            line.setSize(maxDelay);
        reset();
    }

    void reset() noexcept
    {
        for (auto& line : lines_) line.reset();
        for (auto& s : dampState_) s = 0.0f;
        smoothedAmount_ = 0.0;
        modPhase_ = 0.0;
    }

    void process(const float* input, float* outL, float* outR, int numSamples, double cryptAmount) noexcept
    {
        juce::ScopedNoDenormals noDenormals;
        if (input == nullptr || outL == nullptr || outR == nullptr || numSamples <= 0)
            return;

        cryptAmount = std::clamp(PitchScaleMathCore::sanitizeNaN(cryptAmount), 0.0, 1.0);
        const double amountCoeff = PitchScaleMathCore::onePoleCoefficient(sampleRate_, 0.015);

        const double targetRT = 0.8 + 4.85 * cryptAmount;
        const float damp = lowpassCoeff(6500.0);
        const float gains[8] = {
            decayGain(0,targetRT),decayGain(1,targetRT),decayGain(2,targetRT),decayGain(3,targetRT),
            decayGain(4,targetRT),decayGain(5,targetRT),decayGain(6,targetRT),decayGain(7,targetRT)};
        int delays[8]; for(int l=0;l<8;++l) delays[l]=delaySamplesForLine(l);
        constexpr float invSqrt2=0.70710678118f;
        for (int i=0;i<numSamples;++i)
        {
            smoothedAmount_=PitchScaleMathCore::onePoleNext(smoothedAmount_,cryptAmount,amountCoeff);
            float v[8], sum=0.0f, left=0.0f,right=0.0f;
            const float s=static_cast<float>(std::sin(modPhase_)), c=static_cast<float>(std::cos(modPhase_));
            const float modulation[8]={s,(s+c)*invSqrt2,c,(c-s)*invSqrt2,-s,-(s+c)*invSqrt2,-c,(s-c)*invSqrt2};
            for(int l=0;l<8;++l){
                const float delay=static_cast<float>(delays[l]+sampleRate_*0.00035*modulation[l]);
                v[l]=lines_[l].readFractional(delay);
                dampState_[l]+=damp*(v[l]-dampState_[l]);
                v[l]=PitchScaleMathCore::flushDenormal(dampState_[l]);
                sum+=v[l];
                left+=v[l]*((l&1)?-1.0f:1.0f);
                right+=v[l]*((l&2)?-1.0f:1.0f);
            }
            for(int l=0;l<8;++l){
                const float mixed=v[l]-0.25f*sum;
                const float excitation=input[i]*0.22f*((l&4)?-1.0f:1.0f);
                lines_[l].write(excitation+gains[l]*mixed);
            }
            // Wet output calibration: +9 dB relative to V3.1, outside feedback loop.
            const float wet=static_cast<float>(smoothedAmount_)*0.7045957f;
            outL[i]+=PitchScaleMathCore::flushDenormal(left*wet);
            outR[i]+=PitchScaleMathCore::flushDenormal(right*wet);
            modPhase_+=2.0*juce::MathConstants<double>::pi*0.37/sampleRate_;
            if(modPhase_>=2.0*juce::MathConstants<double>::pi)modPhase_-=2.0*juce::MathConstants<double>::pi;
        }
    }

    int getCurrentLatencySamples() const noexcept { return 0; }

private:
    struct DelayLine
    {
        void setSize(int size)
        {
            buffer.setSize(1, std::max(1, size), false, true, true);
            buffer.clear();
            writePos = 0;
        }

        void reset() noexcept
        {
            buffer.clear();
            writePos = 0;
        }

        float read(int delay) const noexcept
        {
            const int n = buffer.getNumSamples();
            if (n <= 0) return 0.0f;
            int pos = writePos - std::clamp(delay, 1, n - 1);
            while (pos < 0) pos += n;
            return buffer.getReadPointer(0)[pos % n];
        }

        float readFractional(float delay) const noexcept
        {
            const int d=static_cast<int>(delay);
            const float f=delay-d;
            const int n=buffer.getNumSamples();
            int p=writePos-std::clamp(d,1,n-2); if(p<0)p+=n;
            const int q=p==0?n-1:p-1;
            const auto* data=buffer.getReadPointer(0);
            const float a=data[p], b=data[q];
            return a+f*(b-a);
        }

        void write(float v) noexcept
        {
            const int n = buffer.getNumSamples();
            if (n <= 0) return;
            buffer.getWritePointer(0)[writePos] = PitchScaleMathCore::flushDenormal(v);
            if (++writePos == n) writePos=0;
        }

        juce::AudioBuffer<float> buffer;
        int writePos = 0;
    };

    int delaySamplesForLine(int line) const noexcept
    {
        static constexpr double ms[8] { 29.0, 37.0, 43.0, 53.0, 61.0, 71.0, 83.0, 97.0 };
        return static_cast<int>(sampleRate_ * ms[line & 7] / 1000.0);
    }

    float decayGain(int line,double rt) const noexcept
    {
        return static_cast<float>(std::pow(10.0,-3.0*delaySamplesForLine(line)/(sampleRate_*rt)));
    }

    float lowpassCoeff(double hz) const noexcept
    {
        const double c = 1.0 - std::exp(-2.0 * juce::MathConstants<double>::pi * hz / sampleRate_);
        return static_cast<float>(std::clamp(c, 0.0001, 1.0));
    }

    static float dbToGain(double db) noexcept
    {
        return static_cast<float>(std::pow(10.0, db / 20.0));
    }

    double sampleRate_ = 44100.0;
    static constexpr double baseDelayMs_ = 61.0;
    std::array<DelayLine, 8> lines_;
    float dampState_[8] {};
    double smoothedAmount_ = 0.0;
    double modPhase_ = 0.0;
};

} // namespace ArrangementEditor
