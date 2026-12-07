#include "ParametricEQTestUtils.h"
#include "../../../Source/ParametricEQCore/ParametricEQProcessor.h"
#include "../../../Source/ParametricEQCore/ParametricEQLinearPhase.h"
#include "../../../Source/ParametricEQCore/ParametricEQDenseLinearPhase.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace
{

using namespace APEX::ParametricEQ;

constexpr std::array<double, 4> kRates { 44100.0, 48000.0, 96000.0, 192000.0 };

void setUnits (Processor& processor, int index, float units)
{
    auto* parameter = processor.getParametricEQParameter (index);
    parameter->setValue (parameter->toNormalised (units));
}

void enableBell (Processor& processor, int band, float frequency, float gain, float q)
{
    setUnits (processor, parameterIndex (band, BandParameterOffset::Enabled), 1.0f);
    setUnits (processor, parameterIndex (band, BandParameterOffset::Shape),
              static_cast<float> (FilterShape::Bell));
    setUnits (processor, parameterIndex (band, BandParameterOffset::Frequency),
              frequency);
    setUnits (processor, parameterIndex (band, BandParameterOffset::Gain), gain);
    setUnits (processor, parameterIndex (band, BandParameterOffset::Q), q);
}

void processSilence (Processor& processor, int blocks, int blockSize = 512)
{
    juce::AudioBuffer<float> buffer (2, blockSize);
    buffer.clear();
    juce::MidiBuffer midi;
    for (int block = 0; block < blocks; ++block)
        processor.processBlock (buffer, midi);
}

// Measure the processor's output amplitude at a bin-exact frequency for a
// settled steady-state sine, in dB relative to the input amplitude. The sine
// advances by frequency/rate per sample at the ACTUAL sample rate so the
// excitation lands exactly on a 512-sample FFT bin at every rate.
double measuredLevelDb (Processor& processor, double rate, double frequency,
                        double amplitude, int blocks = 16,
                        int blockSize = 512)
{
    juce::AudioBuffer<float> buffer (2, blockSize);
    buffer.clear();
    juce::MidiBuffer midi;
    int position = 0;
    double lastSum = 0.0;
    for (int block = 0; block < blocks; ++block)
    {
        for (int sample = 0; sample < blockSize; ++sample)
        {
            const auto value = static_cast<float> (amplitude * std::sin (
                2.0 * juce::MathConstants<double>::pi * frequency
                * (position + sample) / rate));
            buffer.setSample (0, sample, value);
            buffer.setSample (1, sample, value);
        }
        processor.processBlock (buffer, midi);
        position += blockSize;
        double sum = 0.0;
        for (int sample = 0; sample < blockSize; ++sample)
            sum += static_cast<double> (buffer.getSample (0, sample))
                 * buffer.getSample (0, sample);
        lastSum = sum;
    }
    return 20.0 * std::log10 (std::sqrt (lastSum / blockSize)
                              / (amplitude / std::sqrt (2.0)));
}

} // namespace

class ParametricEQLinearPhaseTests final : public juce::UnitTest
{
public:
    ParametricEQLinearPhaseTests()
        : UnitTest ("ParametricEQ.LinearPhase", "APEX.ParametricEQ") {}

    void runTest() override
    {
        testCompactDuplicatePublication();
        testCompactProcessorBackend();
        testKernelSymmetryAndCentre();
        testNeutralKernelIsPureDelay();
        testMagnitudeMatchesCanonicalResponse();
        testImpulsePeakAndReportedLatency();
        testMonoLinearPhasePdcMatchesAudibleImpulse();
        testLinearPhaseMidSideCrossfeedPolarity();
        testLiveKernelTransitionPreservesOneDelay();
        testGroupDelayAndPhaseSlope();
        testModeSwitchingIsBlockInvariantAndClickBounded();
        testDynamicEqAndAuditionLimitations();
        testLifecycleAndSampleRates();
        testRealtimeAllocation();
        testCpuCharacterizationEvidenceOnly();
        testWholeProcessorPairedTiming();
        testCompactAutomationLifecycleStress();
        testCompactAudibleAutomationAdoption();
        testCompetitiveNarrowResponse();
        testDenseKernelIntegration();
        testDenseAutomationAdoption();
        testDensePrepareFallback();
        testDenseDefaultActivation();
        testDenseDefaultSideResponse();
        testDenseRealtimeAdoptionTiming();
    }

private:
    void testDenseRealtimeAdoptionTiming()
    {
        beginTest("Audit 016.3 paced realtime adoption benchmark");
        for(const double rate : {44100.,48000.,96000.,192000.})
        for(const int size : {64,128,512})
        for(const bool dense : {false,true})
        {
            auto p=std::make_unique<Processor>();
            p->setDenseKernelForTesting(dense);
            const double frequency=rate*12./512.;
            enableBell(*p,0,static_cast<float>(frequency),0.f,2.f);
            p->prepareToPlay(rate,size);
            expect(ParametricEQTest::requestLinearPhaseAndSettle(*p));
            juce::AudioBuffer<float> buffer(2,size);
            juce::MidiBuffer midi;
            const double budgetMs=1000.*size/rate;
            std::vector<double> callbackUs,adoptionMs;
            int misses=0;
            auto drain=[&](bool record){
                const auto start=juce::Time::getMillisecondCounterHiRes();
                double next=start;
                do {
                    buffer.clear();
                    const auto t=juce::Time::getMillisecondCounterHiRes();
                    p->processBlock(buffer,midi);
                    const auto elapsed=juce::Time::getMillisecondCounterHiRes()-t;
                    if(record){
                        callbackUs.push_back(elapsed*1000.);
                        if(elapsed>budgetMs) ++misses;
                    }
                    if(p->isDenseKernelIdleForTesting()){
                        if(record) adoptionMs.push_back(juce::Time::getMillisecondCounterHiRes()-start);
                        return true;
                    }
                    next+=budgetMs;
                    while(juce::Time::getMillisecondCounterHiRes()<next)
                        juce::Thread::yield();
                }while(juce::Time::getMillisecondCounterHiRes()-start<10000.);
                return false;
            };
            expect(drain(false),"initial adoption");
            expect(p->isDenseKernelActiveForTesting()==dense);
            for(float gain : {6.f,-6.f,3.f,-3.f,0.f,8.f,-8.f,2.f})
            {
                const auto gen=p->linearKernelGenerationForTesting();
                setUnits(*p,parameterIndex(0,BandParameterOffset::Gain),gain);
                expect(drain(true),"paced edit adoption");
                expect(p->linearKernelGenerationForTesting()!=gen);
                expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
            }
            processSilence(*p,64,size);
            expectWithinAbsoluteError(measuredLevelDb(*p,rate,frequency,.03,32,512),2.0,.1);
            auto percentile=[](std::vector<double>& v,double q){
                if(v.empty()) return -1.;
                std::sort(v.begin(),v.end());
                return v[static_cast<std::size_t>(std::ceil(q*v.size()))-1];
            };
            logMessage("AUDIT0163 rate="+juce::String(rate,0)+" buffer="+juce::String(size)
                +" dense="+juce::String(int(dense))+" edits="+juce::String(int(adoptionMs.size()))
                +" adoption_p50_ms="+juce::String(percentile(adoptionMs,.5),3)
                +" adoption_max_ms="+juce::String(percentile(adoptionMs,1.),3)
                +" callback_p99_us="+juce::String(percentile(callbackUs,.99),3)
                +" callback_max_us="+juce::String(percentile(callbackUs,1.),3)
                +" budget_us="+juce::String(budgetMs*1000.,3)+" misses="+juce::String(misses));
            p->releaseResources();
        }
    }

    void testDenseDefaultSideResponse()
    {
        beginTest("Audit 016.1 default dense SIDE response against audible gain target");
        constexpr int size=512;
        for (const auto rate : {44100.,48000.})
        {
            auto p=std::make_unique<Processor>();
            const double frequency=rate*12./size;
            enableBell(*p,0,static_cast<float>(frequency),6.f,2.f);
            setUnits(*p,placementParameterIndex(0),static_cast<float>(ChannelPlacement::Side));
            p->prepareToPlay(rate,size);
            expect(p->isDenseKernelActiveForTesting());
            expect(ParametricEQTest::requestLinearPhaseAndSettle(*p));
            juce::AudioBuffer<float> buffer(2,size);
            juce::MidiBuffer midi;
            const auto start=juce::Time::getMillisecondCounterHiRes();
            do {
                buffer.clear(); p->processBlock(buffer,midi);
                if(p->isDenseKernelIdleForTesting()) break;
                juce::Thread::sleep(1);
            }while(juce::Time::getMillisecondCounterHiRes()-start<10000.);
            expect(p->isDenseKernelIdleForTesting());
            for (const int polarity : {-1,1})
            {
                processSilence(*p,64,size);
                double inputEnergy=0.,outputEnergy=0.,symmetryError=0.;
                for(int block=0;block<64;++block)
                {
                    for(int i=0;i<size;++i)
                    {
                        const auto v=static_cast<float>(.03*std::sin(2*kPi*frequency*(block*size+i)/rate));
                        buffer.setSample(0,i,v);
                        buffer.setSample(1,i,polarity*v);
                        if(block>=48) inputEnergy+=double(v)*v;
                    }
                    p->processBlock(buffer,midi);
                    expect(ParametricEQTest::allFinite(buffer));
                    if(block>=48) for(int i=0;i<size;++i)
                    {
                        const double l=buffer.getSample(0,i),r=buffer.getSample(1,i);
                        outputEnergy+=l*l;
                        symmetryError=std::max(symmetryError,std::abs(l-polarity*r));
                    }
                }
                const auto gain=10.*std::log10(outputEnergy/inputEnergy);
                expectWithinAbsoluteError(gain,polarity==-1?6.0:0.0,.1);
                expect(symmetryError<2e-5);
                expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
                logMessage("AUDIT0161 rate="+juce::String(rate,0)+" polarity="+juce::String(polarity)
                    +" gain_db="+juce::String(gain,8)+" symmetry_error="+juce::String(symmetryError,9));
            }
            p->releaseResources();
        }
    }

    void testDenseDefaultActivation()
    {
        beginTest("Audit 016 default dense activation and paired preparation/callback timing");
        constexpr int size=128, count=256;
        for (const auto rate : {44100.,48000.,96000.,192000.})
        for (const int bands : {1,6})
        {
            auto dense=std::make_unique<Processor>();
            auto conventional=std::make_unique<Processor>();
            conventional->setDenseKernelForTesting(false);
            std::array<double,2> prepMs{};
            std::array<Processor*,2> processors{dense.get(),conventional.get()};
            for (int i=0;i<2;++i)
            {
                auto& p=*processors[i];
                for(int j=0;j<bands;++j)
                    enableBell(p,j,static_cast<float>(rate*(12.+j*4.)/512.),
                               j%2==0?3.f:-3.f,2.f);
                const auto start=juce::Time::getMillisecondCounterHiRes();
                p.prepareToPlay(rate,size);
                prepMs[i]=juce::Time::getMillisecondCounterHiRes()-start;
                expect(ParametricEQTest::requestLinearPhaseAndSettle(p));
                juce::AudioBuffer<float> scratch(2,size);
                juce::MidiBuffer midi;
                const auto drainStart=juce::Time::getMillisecondCounterHiRes();
                do {
                    scratch.clear(); p.processBlock(scratch,midi);
                    if(p.isDenseKernelIdleForTesting()) break;
                    juce::Thread::sleep(1);
                }while(juce::Time::getMillisecondCounterHiRes()-drainStart<10000.);
                expect(p.isDenseKernelIdleForTesting());
                expectEquals(p.getLatencySamples(),kLinearPhaseLatencySamples);
                processSilence(p,64,size);
            }
            expect(dense->isDenseKernelActiveForTesting(),"default constructor selects dense");
            expect(!conventional->isDenseKernelActiveForTesting(),"explicit rollback selects conventional");
            juce::AudioBuffer<float> input(2,size),output(2,size);
            ParametricEQTest::fillDeterministic(input,0xC0FFEEu);
            juce::MidiBuffer midi;
            std::array<std::array<double,count>,2> times{};
            for(int iteration=-32;iteration<count;++iteration)
                for(int order=0;order<2;++order)
                {
                    const int i=(order+(iteration&1))%2;
                    for(int ch=0;ch<2;++ch) output.copyFrom(ch,0,input,ch,0,size);
                    const auto start=juce::Time::getHighResolutionTicks();
                    processors[i]->processBlock(output,midi);
                    const auto elapsed=(juce::Time::getHighResolutionTicks()-start)*1.0e6
                        /juce::Time::getHighResolutionTicksPerSecond();
                    expect(ParametricEQTest::allFinite(output));
                    if(iteration>=0) times[i][iteration]=elapsed;
                }
            for(auto& t:times) std::sort(t.begin(),t.end());
            logMessage("AUDIT016 rate="+juce::String(rate,0)+" bands="+juce::String(bands)
                +" dense_prepare_ms="+juce::String(prepMs[0],3)
                +" conventional_prepare_ms="+juce::String(prepMs[1],3)
                +" dense_p50_us="+juce::String(times[0][128],3)
                +" conventional_p50_us="+juce::String(times[1][128],3)
                +" dense_p99_us="+juce::String(times[0][253],3)
                +" conventional_p99_us="+juce::String(times[1][253],3));
            for(auto* p:processors) p->releaseResources();
        }
    }

    void testDensePrepareFallback()
    {
        beginTest("Audit 015.5 dense startup failure retains conventional FIR and fixed PDC");
        constexpr double rate=48000.;
        constexpr int size=512;
        constexpr double frequency=rate*12./size;
        auto p=std::make_unique<Processor>();
        p->setCompactFirForTesting(true);
        p->setDenseKernelForTesting(true);
        p->failDenseKernelPrepareForTesting();
        enableBell(*p,0,static_cast<float>(frequency),3.f,2.f);
        p->prepareToPlay(rate,size);
        expect(p->isCompactFirActiveForTesting());
        expect(!p->isDenseKernelActiveForTesting(),"startup failure latches conventional builder");
        expect(ParametricEQTest::requestLinearPhaseAndSettle(*p));
        juce::AudioBuffer<float> buffer(2,size);
        juce::MidiBuffer midi;
        auto drain=[&](){
            const auto start=juce::Time::getMillisecondCounterHiRes();
            do {
                buffer.clear(); p->processBlock(buffer,midi);
                if(p->isDenseKernelIdleForTesting()) return true;
                juce::Thread::sleep(1);
            }while(juce::Time::getMillisecondCounterHiRes()-start<10000.);
            return false;
        };
        expect(drain(),"fallback initial adoption");
        processSilence(*p,64,size);
        expectWithinAbsoluteError(measuredLevelDb(*p,rate,frequency,.03,32,size),3.0,.1);
        expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
        const auto beforeEdit=p->linearKernelGenerationForTesting();
        setUnits(*p,parameterIndex(0,BandParameterOffset::Gain),-3.f);
        expect(drain(),"fallback live edit adoption");
        expect(p->linearKernelGenerationForTesting()!=beforeEdit);
        expect(!p->isDenseKernelActiveForTesting());
        processSilence(*p,64,size);
        expectWithinAbsoluteError(measuredLevelDb(*p,rate,frequency,.03,32,size),-3.0,.1);
        expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
        p->releaseResources();
        p->prepareToPlay(rate,size);
        expect(p->isDenseKernelActiveForTesting(),"next prepare may retry dense");
        p->releaseResources();
    }

    void testDenseAutomationAdoption()
    {
        beginTest ("Audit 015 optimized dense live edits and audible adoption");
        constexpr int size=512;
        for (double rate : {44100.,48000.,96000.,192000.})
        {
            auto p=std::make_unique<Processor>();
            p->setCompactFirForTesting(true);
            p->setDenseKernelForTesting(true);
            const auto frequency=rate*10./size;
            enableBell(*p,0,static_cast<float>(frequency),0.f,2.f);
            p->prepareToPlay(rate,size);
            expect(ParametricEQTest::requestLinearPhaseAndSettle(*p));
            processSilence(*p,64,size);
            juce::AudioBuffer<float> buffer(2,size);
            juce::MidiBuffer midi;
            auto drain=[&](){
                const auto start=juce::Time::getMillisecondCounterHiRes();
                do {
                    buffer.clear();p->processBlock(buffer,midi);
                    if(p->isDenseKernelIdleForTesting())return true;
                    juce::Thread::sleep(1);
                }while(juce::Time::getMillisecondCounterHiRes()-start<10000.);
                return false;
            };
            expect(drain(),"initial generation fully adopted");
            for(float gain:{6.f,-6.f,3.f,0.f})
            {
                const auto gen=p->linearKernelGenerationForTesting();
                const auto start=juce::Time::getMillisecondCounterHiRes();
                setUnits(*p,parameterIndex(0,BandParameterOffset::Gain),gain);
                int callbacks=0;
                do {
                    buffer.clear();
                    p->processBlock(buffer,midi);
                    ++callbacks;
                    expect(ParametricEQTest::allFinite(buffer));
                    expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
                    if(p->linearKernelGenerationForTesting()!=gen && p->isDenseKernelIdleForTesting())break;
                    juce::Thread::sleep(1);
                } while(juce::Time::getMillisecondCounterHiRes()-start<10000.);
                const auto publishMs=juce::Time::getMillisecondCounterHiRes()-start;
                expect(p->linearKernelGenerationForTesting()!=gen);
                expect(p->isDenseKernelIdleForTesting(),"edited generation fully adopted");
                processSilence(*p,64,size);
                const auto db=measuredLevelDb(*p,rate,frequency,.03,32,size);
                expect(std::isfinite(db));
                expectWithinAbsoluteError(db,double(gain),.1);
                expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
                logMessage("AUDIT015 rate="+juce::String(rate,0)+" gain="+juce::String(gain,2)
                    +" measured_db="+juce::String(db,8)+" adoption_ms="+juce::String(publishMs,3)
                    +" polling_callbacks="+juce::String(callbacks));
            }
            // Rapid edits deliberately overlap the asynchronous kernel worker.
            // The final audible response, rather than the logical counter alone,
            // must converge to the last requested settings.
            const auto finalFrequency=rate*12./size;
            const auto beforeBurst=p->linearKernelGenerationForTesting();
            for (int edit=0;edit<24;++edit)
            {
                const float gain=(edit%2==0)?8.f:-8.f;
                setUnits(*p,parameterIndex(0,BandParameterOffset::Frequency),
                         static_cast<float>(rate*(8.+edit%5)/size));
                setUnits(*p,parameterIndex(0,BandParameterOffset::Gain),gain);
                buffer.clear();
                p->processBlock(buffer,midi);
                expect(ParametricEQTest::allFinite(buffer));
                expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
            }
            setUnits(*p,parameterIndex(0,BandParameterOffset::Frequency),
                     static_cast<float>(finalFrequency));
            setUnits(*p,parameterIndex(0,BandParameterOffset::Gain),-4.f);
            expect(drain(),"rapid edit burst settles");
            expect(p->linearKernelGenerationForTesting()!=beforeBurst);
            processSilence(*p,64,size);
            const auto finalDb=measuredLevelDb(*p,rate,finalFrequency,.03,32,size);
            expect(std::isfinite(finalDb));
            expectWithinAbsoluteError(finalDb,-4.0,.1);
            expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
            logMessage("AUDIT0153 burst rate="+juce::String(rate,0)
                +" final_db="+juce::String(finalDb,8));
            // Exercise the real exception handler after a known audible state.
            // Keep the previous plan, reject false idle, recover on a new edit.
            if (rate==48000.)
            {
                const auto beforeFailure=p->linearKernelGenerationForTesting();
                p->failNextLinearKernelBuildForTesting();
                setUnits(*p,parameterIndex(0,BandParameterOffset::Gain),7.f);
                const auto faultStart=juce::Time::getMillisecondCounterHiRes();
                do {
                    buffer.clear(); p->processBlock(buffer,midi);
                    expect(ParametricEQTest::allFinite(buffer));
                    if(p->hasLinearKernelBuildFailedForTesting()) break;
                    juce::Thread::sleep(1);
                } while(juce::Time::getMillisecondCounterHiRes()-faultStart<10000.);
                expect(p->hasLinearKernelBuildFailedForTesting(),"worker failure observed");
                expect(!p->isDenseKernelIdleForTesting(),"failed edit is not adopted");
                expectEquals(p->linearKernelGenerationForTesting(),beforeFailure);
                processSilence(*p,64,size);
                const auto retainedDb=measuredLevelDb(*p,rate,finalFrequency,.03,32,size);
                expectWithinAbsoluteError(retainedDb,-4.0,.1);
                expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
                setUnits(*p,parameterIndex(0,BandParameterOffset::Gain),2.f);
                expect(drain(),"new edit recovers after worker failure");
                expect(!p->hasLinearKernelBuildFailedForTesting());
                expect(p->linearKernelGenerationForTesting()!=beforeFailure);
                processSilence(*p,64,size);
                const auto recoveredDb=measuredLevelDb(*p,rate,finalFrequency,.03,32,size);
                expectWithinAbsoluteError(recoveredDb,2.0,.1);
                expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
                logMessage("AUDIT0154 retained_db="+juce::String(retainedDb,8)
                    +" recovered_db="+juce::String(recoveredDb,8));
            }
            p->releaseResources();
        }
    }

    void testDenseKernelIntegration()
    {
        beginTest ("Audit 010 opt-in dense kernel processor and stereo placement");
        constexpr double rate=48000.0;
        for (auto placement : {ChannelPlacement::Stereo, ChannelPlacement::Mid, ChannelPlacement::Side})
        {
            auto p=std::make_unique<Processor>();
            p->setCompactFirForTesting(true);
            p->setDenseKernelForTesting(true);
            enableBell(*p,0,1000.f,6.f,10.f);
            setUnits(*p,placementParameterIndex(0),static_cast<float>(placement));
            const auto start=juce::Time::getMillisecondCounterHiRes();
            p->prepareToPlay(rate,128);
            logMessage("AUDIT010 prepare_ms="+juce::String(juce::Time::getMillisecondCounterHiRes()-start,3));
            expect(p->isCompactFirActiveForTesting());
            expect(ParametricEQTest::requestLinearPhaseAndSettle(*p));
            expectEquals(p->getLatencySamples(),kLinearPhaseLatencySamples);
            processSilence(*p,64,128);
            juce::AudioBuffer<float> buffer(2,128);
            juce::MidiBuffer midi;
            double inEnergy=0,outEnergy=0,crossError=0;
            for(int block=0;block<384;++block)
            {
                for(int i=0;i<128;++i)
                {
                    float v=static_cast<float>(.03*std::sin(2*kPi*1000*(block*128+i)/rate));
                    buffer.setSample(0,i,v);
                    buffer.setSample(1,i,placement==ChannelPlacement::Side?-v:v);
                    if(block>=256)inEnergy+=v*v;
                }
                p->processBlock(buffer,midi);
                for(int i=0;i<128;++i)
                {
                    const double l=buffer.getSample(0,i),r=buffer.getSample(1,i);
                    expect(std::isfinite(l)&&std::isfinite(r));
                    if(block>=256){outEnergy+=l*l;crossError=std::max(crossError,std::abs(l-(placement==ChannelPlacement::Side?-r:r)));}
                }
            }
            const auto gain=10*std::log10(outEnergy/inEnergy);
            logMessage("AUDIT010 placement="+juce::String(static_cast<int>(placement))+" gain_db="+juce::String(gain,6)+" symmetry_error="+juce::String(crossError,9));
            expectWithinAbsoluteError(gain,6.0,.1);
            expect(crossError<2e-5);
            p->releaseResources();
        }
    }

    void testCompetitiveNarrowResponse()
    {
        beginTest ("Competitive Audit 006 fixed kernel narrow response characterization");
        auto builder = std::make_unique<LinearPhaseKernelBuilder>();
        auto kernels = std::make_unique<LinearPhaseKernels>();
        constexpr double rate = 48000.0;
        const auto measure = [&] (double hz)
        {
            std::complex<double> result {};
            for (int i=0; i<kLinearPhaseKernelLength; ++i)
                result += kernels->ll[static_cast<std::size_t>(i)]
                    * std::polar (1.0, -2.0*kPi*hz*(i-kLinearPhaseLatencySamples)/rate);
            return 20.0*std::log10 (std::max (1.0e-20, std::abs(result)));
        };
        for (const auto q : {1.0, 10.0})
            for (const auto hz : {20.0,40.0,80.0,1000.0})
            {
                if (q==1.0 && hz==1000.0) continue;
                const auto actualHz = hz==20.0 ? 20.068 : hz==80.0 ? 80.177 : hz;
                std::array<BandSettings,kMaxBands> settings {};
                settings[0]=ParametricEQTest::band(FilterShape::Bell,actualHz,6.0,q);
                builder->build(settings,DesignMode::Realtime,rate,*kernels);
                const auto gain=measure(hz);
                expect (std::isfinite(gain));
                logMessage("AUDIT006 center_hz="+juce::String(hz,3)
                    +" actual_hz="+juce::String(actualHz,3)+" q="+juce::String(q,1)
                    +" gain_db="+juce::String(gain,9)
                    +" pdc="+juce::String(kLinearPhaseLatencySamples));
                for (int i=0;i<129;++i)
                {
                    const auto f=hz*std::pow(4.0,(i-64)/64.0);
                    const auto db=measure(f);
                    expect(std::isfinite(db));
                    logMessage("AUDIT006 point hz="+juce::String(hz,3)
                        +" q="+juce::String(q,1)+" f="+juce::String(f,9)
                        +" db="+juce::String(db,9));
                }
            }
    }

    void testCompactDuplicatePublication()
    {
        beginTest ("compact FIR duplicate publication preserves exact history");
        auto a = std::make_unique<CompactFirRenderer<64>> (480);
        auto b = std::make_unique<CompactFirRenderer<64>> (480);
        auto k = std::make_unique<LinearPhaseKernels>();
        k->ll[kLinearPhaseLatencySamples] = 1.0;
        k->rr[kLinearPhaseLatencySamples] = 1.0;
        expect (a->publish (*k, 1));
        expect (b->publish (*k, 1));
        for (int block=0; block<80; ++block)
        {
            if (block == 8 || block == 16 || block == 24)
                expect (b->publish (*k, static_cast<std::uint64_t> (block)));
            std::array<float,128> x {}, y {};
            for (int i=0; i<128; ++i)
                x[i] = y[i] = static_cast<float> (0.3 * std::sin (0.071 * (block*128+i)));
            expect (a->process (x.data(), nullptr, 128));
            expect (b->process (y.data(), nullptr, 128));
            for (int i=0; i<128; ++i)
                expectEquals (x[i], y[i], "duplicate must preserve PCM exactly");
        }
        expectEquals (static_cast<int> (b->transitions()), 0);
        k->ll[kLinearPhaseLatencySamples] = 0.5;
        expect (b->publish (*k, 100));
        std::array<float,512> silence {};
        expect (b->process (silence.data(), nullptr, 512));
        expectEquals (static_cast<int> (b->transitions()), 1);
    }

    void testCompactProcessorBackend()
    {
        beginTest ("opt-in compact FIR processor: PCM, PDC, reset and reprepare");
        auto compact = std::make_unique<Processor>();
        compact->setCompactFirForTesting (true);
        // This regression isolates the renderer: both paths must use the same kernel design.
        compact->setDenseKernelForTesting (false);
        for (const auto rate : { 44100.0, 48000.0 })
        {
            // Fresh reference per rate; do not rely on legacy worker generation
            // surviving reprepare. The experimental processor is reused.
            auto direct = std::make_unique<Processor>();
            direct->setCompactFirForTesting (false);
            for (auto* p : { direct.get(), compact.get() })
            {
                enableBell (*p, 0, 1000.0f, 6.0f, 2.0f);
                setUnits (*p, placementParameterIndex (0),
                          static_cast<float> (ChannelPlacement::Side));
                p->prepareToPlay (rate, 128);
                expect (ParametricEQTest::requestLinearPhaseAndSettle (*p));
                expectEquals (p->getLatencySamples(), kLinearPhaseLatencySamples);
                processSilence (*p, 40, 128);
            }
            expect (compact->isCompactFirActiveForTesting());
            expect (! direct->isCompactFirActiveForTesting());
            juce::AudioBuffer<float> a (2,128), b (2,128);
            juce::MidiBuffer midi;
            double worst = 0.0;
            for (int block=0; block<80; ++block)
            {
                for (int i=0;i<128;++i)
                {
                    const auto l = static_cast<float> (0.2 * std::sin (0.071 * (block*128+i)));
                    const auto r = static_cast<float> (0.1 * std::cos (0.113 * (block*128+i)));
                    a.setSample (0,i,l); a.setSample (1,i,r);
                }
                b.makeCopyOf (a, true);
                direct->processBlock (a,midi);
                compact->processBlock (b,midi);
                for (int ch=0;ch<2;++ch)
                    for (int i=0;i<128;++i)
                    {
                        expect (std::isfinite (b.getSample (ch,i)));
                        worst = std::max (worst, std::abs (double(a.getSample(ch,i))-b.getSample(ch,i)));
                    }
            }
            expect (worst <= 2e-5, "settled backend PCM delta: " + juce::String(worst,9));
            compact->reset();
            processSilence (*compact,40,128);
            expectEquals (compact->getLatencySamples(), kLinearPhaseLatencySamples);
            direct->releaseResources();
            compact->releaseResources();
            expect (! compact->isCompactFirActiveForTesting());
        }
    }

    void testKernelSymmetryAndCentre()
    {
        beginTest ("the FIR is exactly symmetric around the expected centre");
        std::array<BandSettings, kMaxBands> settings {};
        settings[0] = ParametricEQTest::band (FilterShape::Bell, 1000.0, 6.0, 2.0);
        settings[1] = ParametricEQTest::band (FilterShape::HighShelf, 6000.0, -4.0, 0.8);
        settings[0].placement = ChannelPlacement::Mid;
        settings[1].placement = ChannelPlacement::Side;

        LinearPhaseKernels kernels;
        LinearPhaseKernelBuilder builder;
        builder.build (settings, DesignMode::Realtime, 48000.0, kernels);

        constexpr int centre = kLinearPhaseLatencySamples;
        for (int offset = 1; offset <= centre; ++offset)
        {
            const auto left = kernels.ll[static_cast<std::size_t> (centre - offset)];
            const auto right = kernels.ll[static_cast<std::size_t> (centre + offset)];
            expectWithinAbsoluteError (left, right, 1.0e-9,
                                       "LL symmetry at offset " + juce::String (offset));
            const auto leftRr = kernels.rr[static_cast<std::size_t> (centre - offset)];
            const auto rightRr = kernels.rr[static_cast<std::size_t> (centre + offset)];
            expectWithinAbsoluteError (leftRr, rightRr, 1.0e-9,
                                       "RR symmetry at offset " + juce::String (offset));
        }
        for (int offset = 0; offset < kLinearPhaseKernelLength; ++offset)
        {
            const auto lr = kernels.lr[static_cast<std::size_t> (offset)];
            const auto rl = kernels.rl[static_cast<std::size_t> (kLinearPhaseKernelLength
                                                                 - 1 - offset)];
            expectWithinAbsoluteError (lr, rl, 1.0e-9,
                                       "crossfeed mirror symmetry at tap " + juce::String (offset));
        }
        expect (std::abs (kernels.ll[static_cast<std::size_t> (centre)]) > 0.0,
                "the centre tap carries the main lobe");
    }

    void testNeutralKernelIsPureDelay()
    {
        beginTest ("a flat configuration produces the exact centred delta");
        std::array<BandSettings, kMaxBands> settings {};
        LinearPhaseKernels kernels;
        LinearPhaseKernelBuilder builder;
        builder.build (settings, DesignMode::Realtime, 48000.0, kernels);
        expect (kernels.isNeutral(), "neutral kernels are a pure delay");
        for (int tap = 0; tap < kLinearPhaseKernelLength; ++tap)
        {
            const double expected = tap == kLinearPhaseLatencySamples ? 1.0 : 0.0;
            expectWithinAbsoluteError (
                kernels.ll[static_cast<std::size_t> (tap)], expected, 1.0e-9,
                "neutral tap " + juce::String (tap));
        }
    }

    void testMagnitudeMatchesCanonicalResponse()
    {
        beginTest ("linear-phase magnitude tracks the canonical 2x2 response");
        const double frequency = 937.5; // bin-exact for 512-sample blocks
        for (const auto rate : kRates)
        {
            auto processorStorage = std::make_unique<Processor>();
            auto& processor = *processorStorage;
            enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
            processor.prepareToPlay (rate, 512);
            expect (ParametricEQTest::requestLinearPhaseAndSettle (processor),
                    "linear phase settles @ " + juce::String (rate, 0));

            const auto measured = measuredLevelDb (processor, rate, frequency, 0.2);
            BandSettings reference;
            reference.enabled = true;
            reference.shape = FilterShape::Bell;
            reference.placement = ChannelPlacement::Stereo;
            reference.frequencyHz = 1000.0;
            reference.gainDb = 6.0;
            reference.q = 2.0;
            const auto target = 20.0 * std::log10 (std::abs (
                ResponseCore::bandResponse (reference, DesignMode::Realtime,
                                            rate, frequency)));
            // Tolerance from windowed frequency sampling: the Hann window
            // smooths the target between FFT bins; for Q=2 the band is far
            // smoother than the ~fs/4096 bin spacing, bounding the
            // interpolation error well below 0.1 dB.
            expectWithinAbsoluteError (measured, target, 0.1,
                                       "magnitude @ " + juce::String (rate, 0));
        }
    }

    void testImpulsePeakAndReportedLatency()
    {
        beginTest ("the impulse peak and reported latency are both 2047");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
        processor.prepareToPlay (48000.0, 512);
        expect (ParametricEQTest::requestLinearPhaseAndSettle (processor),
                "the kernel is published and linear phase settled before the impulse");
        expectEquals (processor.getLatencySamples(), kLinearPhaseLatencySamples);

        juce::AudioBuffer<float> impulse (2, 512);
        impulse.clear();
        juce::MidiBuffer midi;
        std::vector<float> captured;
        for (int block = 0; block < 8; ++block)
        {
            if (block == 0)
                impulse.setSample (0, 0, 1.0f);
            else
                impulse.clear();
            processor.processBlock (impulse, midi);
            for (int sample = 0; sample < 512; ++sample)
                captured.push_back (impulse.getSample (0, sample));
        }

        int peak = 0;
        float peakValue = 0.0f;
        for (std::size_t sample = 0; sample < captured.size(); ++sample)
            if (std::abs (captured[sample]) > peakValue)
            {
                peakValue = std::abs (captured[sample]);
                peak = static_cast<int> (sample);
            }
        expectEquals (peak, kLinearPhaseLatencySamples,
                      "impulse peak lands exactly at the latency sample");
        expect (peakValue > 0.05f, "the main lobe is present");
    }

    void testMonoLinearPhasePdcMatchesAudibleImpulse()
    {
        beginTest ("mono linear-phase FIR must run ONCE and land at reported 2047-sample PDC");
        auto holder = std::make_unique<Processor>();
        auto& processor = *holder;
        juce::AudioProcessor::BusesLayout mono;
        mono.inputBuses.add (juce::AudioChannelSet::mono());
        mono.outputBuses.add (juce::AudioChannelSet::mono());
        if (! processor.setBusesLayout (mono))
        {
            expect (false, "mono bus must be accepted for this regression");
            return;
        }
        processor.prepareToPlay (48000.0, 256);
        if (! ParametricEQTest::requestLinearPhaseAndSettle (processor))
        {
            expect (false, "neutral mono linear-phase kernel failed to settle");
            return;
        }
        expectEquals (processor.getLatencySamples(), kLinearPhaseLatencySamples);

        // A neutral linear-phase EQ acts as a unit impulse delayed by 2047
        // samples, not 4094. The old mono branch ran the L and R FIRs
        // sequentially on the SAME pointer, doubling the actual delay
        // while the host was still compensated for just 2047 samples.
        constexpr int total = 6144;
        constexpr int hostBlock = 256;
        juce::AudioBuffer<float> block (1, hostBlock);
        juce::MidiBuffer midi;
        double worstError = 0.0;
        int peakIndex = -1;
        double peak = 0.0;
        for (int start = 0; start < total; start += hostBlock)
        {
            block.clear();
            if (start == 0)
                block.setSample (0, 0, 0.8f);
            processor.processBlock (block, midi);
            for (int i = 0; i < hostBlock; ++i)
            {
                const int sample = start + i;
                const double actual = block.getSample (0, i);
                const double expected = sample == kLinearPhaseLatencySamples
                    ? 0.8 : 0.0;
                worstError = std::max (worstError, std::abs (actual - expected));
                if (std::abs (actual) > peak)
                {
                    peak = std::abs (actual);
                    peakIndex = sample;
                }
            }
        }
        expectEquals (peakIndex, kLinearPhaseLatencySamples,
                      "audible mono impulse peak must align with host PDC");
        expect (worstError < 1.0e-4,
                "neutral mono LP must retain unity gain, not shift or double "
                "the FIR latency; maximum sample error "
                + juce::String (worstError, 9));
    }

    void testLiveKernelTransitionPreservesOneDelay()
    {
        beginTest ("live linear-phase kernel edit must not cascade FIR delays");
        auto holder = std::make_unique<Processor>();
        auto& processor = *holder;
        processor.prepareToPlay (48000.0, 128);
        if (! ParametricEQTest::requestLinearPhaseAndSettle (processor))
        {
            expect (false, "initial neutral linear-phase kernel must settle");
            return;
        }

        const auto oldGeneration = processor.linearKernelGenerationForTesting();
        enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
        juce::AudioBuffer<float> block (2, 128);
        juce::MidiBuffer midi;
        block.clear();
        processor.processBlock (block, midi); // publish new kernel request

        // The worker is allowed to build off-thread. Crucially, do not
        // consume audio while waiting: our next impulse must hit precisely
        // as the audio thread adopts the fresh kernel and begins its fade.
        const auto deadline = juce::Time::getMillisecondCounter() + 10000u;
        while (processor.linearKernelGenerationForTesting() == oldGeneration
               && juce::Time::getMillisecondCounter() < deadline)
            juce::Thread::sleep (1);
        if (processor.linearKernelGenerationForTesting() == oldGeneration)
        {
            expect (false, "edited FIR was not published in bounded time");
            return;
        }
        expectEquals (processor.getLatencySamples(), kLinearPhaseLatencySamples);

        constexpr int total = 6144;
        constexpr int blockSize = 128;
        std::array<float, total> observed {};
        for (int start = 0; start < total; start += blockSize)
        {
            block.clear();
            if (start == 0)
                block.setSample (0, 0, 0.8f);
            processor.processBlock (block, midi);
            for (int i = 0; i < blockSize; ++i)
                observed[static_cast<std::size_t> (start + i)]
                    = block.getSample (0, i);
        }
        const auto direct = std::abs (observed[
            static_cast<std::size_t> (kLinearPhaseLatencySamples)]);
        const auto ghost = std::abs (observed[
            static_cast<std::size_t> (2 * kLinearPhaseLatencySamples)]);
        expect (direct > 0.5f,
                "new FIR path must preserve transient at reported 2047 PDC");
        expect (ghost < 0.10f,
                "no cascaded 4094-sample echo during kernel transition");
    }

    void testGroupDelayAndPhaseSlope()
    {
        beginTest ("group delay is constant and the phase slope is linear");
        std::array<BandSettings, kMaxBands> settings {};
        settings[0] = ParametricEQTest::band (FilterShape::Bell, 1000.0, 6.0, 2.0);
        LinearPhaseKernels kernels;
        LinearPhaseKernelBuilder builder;
        builder.build (settings, DesignMode::Realtime, 48000.0, kernels);

        constexpr double rate = 48000.0;
        auto kernelResponse = [&] (double frequencyHz)
        {
            std::complex<double> response {};
            for (int tap = 0; tap < kLinearPhaseKernelLength; ++tap)
            {
                const double phase = -2.0 * kPi * frequencyHz * tap / rate;
                response += kernels.ll[static_cast<std::size_t> (tap)]
                          * std::polar (1.0, phase);
            }
            return response;
        };

        // Every analysis point must align with the linear slope -2 pi f tau
        // (modulo 2 pi): this is the direct, wrap-safe linear-phase proof.
        constexpr double tau = static_cast<double> (kLinearPhaseLatencySamples);
        for (double frequency = 200.0; frequency <= 20000.0; frequency += 200.0)
        {
            const auto response = kernelResponse (frequency);
            if (std::abs (response) < 1.0e-6)
                continue;
            const double expectedPhase = std::arg (std::polar (
                1.0, -2.0 * kPi * frequency * tau / rate));
            const double phaseDifference = std::abs (
                std::arg (response * std::conj (std::polar (1.0, expectedPhase))));
            expect (phaseDifference < 0.01,
                    "phase follows the linear slope @ "
                        + juce::String (frequency, 0) + " Hz");
        }

        // Group delay between two widely separated analysis points,
        // unwrapped against the expected delay so the 2 pi ambiguity of the
        // raw phase difference (far larger than pi at these separations)
        // cannot corrupt the measurement.
        const double f1 = 1000.0;
        const double f2 = 1400.0;
        const double phase1 = std::arg (kernelResponse (f1));
        const double phase2 = std::arg (kernelResponse (f2));
        double delta = phase2 - phase1;
        const double expectedDelta
            = -2.0 * kPi * (f2 - f1) * tau / rate;
        delta += 2.0 * kPi
                 * std::round ((expectedDelta - delta) / (2.0 * kPi));
        const double deltaOmega = 2.0 * kPi * (f2 - f1) / rate;
        const double groupDelay = -delta / deltaOmega;
        expectWithinAbsoluteError (groupDelay, tau, 0.5,
                                   "group delay between 1.0 and 1.4 kHz");
    }


    void testLinearPhaseMidSideCrossfeedPolarity()
    {
        beginTest ("linear-phase stereo matrix sends signed Mid/Side crossfeed");
        constexpr double rate = 48000.0;
        constexpr double frequency = 1000.0;
        constexpr int size = 128;
        constexpr int total = 16384;
        constexpr int scanStart = 8192;

        // With only a LEFT input, the canonical 2x2 response must produce:
        // MID boost -> positive correlated output in RIGHT;
        // SIDE boost -> negative correlated output in RIGHT;
        // L/R/Stereo -> no crossfeed (right stays mathematically silent).
        for (const auto placement : {
            ChannelPlacement::Stereo, ChannelPlacement::Left,
            ChannelPlacement::Right, ChannelPlacement::Mid,
            ChannelPlacement::Side
        })
        {
            auto holder = std::make_unique<Processor>();
            auto& processor = *holder;
            enableBell (processor, 0, static_cast<float> (frequency),
                        9.0f, 2.0f);
            setUnits (processor, placementParameterIndex (0),
                      static_cast<float> (placement));
            processor.prepareToPlay (rate, size);
            if (! ParametricEQTest::requestLinearPhaseAndSettle (processor))
            {
                expect (false, "kernel failed to settle for placement "
                        + juce::String (static_cast<int> (placement)));
                continue;
            }
            expectEquals (processor.getLatencySamples(),
                          kLinearPhaseLatencySamples);
            juce::AudioBuffer<float> block (2, size);
            juce::MidiBuffer midi;
            double dot = 0.0, referencePower = 0.0;
            for (int offset = 0; offset < total; offset += size)
            {
                for (int i = 0; i < size; ++i)
                {
                    const int n = offset + i;
                    block.setSample (0, i, static_cast<float> (
                        0.2 * std::sin (2.0 * kPi * frequency * n / rate)));
                    block.setSample (1, i, 0.0f);
                }
                processor.processBlock (block, midi);
                if (offset < scanStart)
                    continue;
                for (int i = 0; i < size; ++i)
                {
                    const int n = offset + i;
                    const double reference = 0.2 * std::sin (
                        2.0 * kPi * frequency
                        * (n - kLinearPhaseLatencySamples) / rate);
                    dot += block.getSample (1, i) * reference;
                    referencePower += reference * reference;
                }
            }
            const double signedTransfer = dot / std::max (1.0e-12, referencePower);
            const auto detail = juce::String (" placement ")
                + juce::String (static_cast<int> (placement))
                + " signed R<-L " + juce::String (signedTransfer, 6);
            if (placement == ChannelPlacement::Mid)
                expect (signedTransfer > 0.15,
                        "MID must generate positive R<-L energy" + detail);
            else if (placement == ChannelPlacement::Side)
                expect (signedTransfer < -0.15,
                        "SIDE must generate negative R<-L energy" + detail);
            else
                expect (std::abs (signedTransfer) < 0.005,
                        "L/R/Stereo must not crossfeed" + detail);
        }
    }

    void testModeSwitchingIsBlockInvariantAndClickBounded()
    {
        for (const bool compact : { false, true })
        {
        beginTest (compact ? "compact mode switching is click-bounded and deterministic"
                           : "mode switching is click-bounded and deterministic");
        constexpr int total = 16384;
        auto render = [&] (int blockSize)
        {
            auto processorStorage = std::make_unique<Processor>();
            auto& processor = *processorStorage;
            processor.setCompactFirForTesting (compact);
            enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
            processor.prepareToPlay (48000.0, blockSize);
            expect (processor.isCompactFirActiveForTesting() == compact);
            // Prime both renders identically: the kernel must be published
            // and the LP path fully settled BEFORE the measurement interval,
            // so the mid-stream toggle measures processor behavior, not
            // worker scheduling variance.
            expect (ParametricEQTest::requestLinearPhaseAndSettle (processor),
                    "linear phase is settled before the invariance measurement");

            std::vector<float> result;
            result.reserve (static_cast<std::size_t> (total));
            juce::AudioBuffer<float> block (2, blockSize);
            block.clear();
            juce::MidiBuffer midi;
            int position = 0;
            bool toggled = false;
            while (position < total)
            {
                if (! toggled && position >= 8192)
                {
                    setUnits (processor, kPhaseModeParameter, 0.0f);
                    toggled = true;
                }
                const int count = std::min (blockSize, total - position);
                for (int sample = 0; sample < count; ++sample)
                {
                    const auto value = static_cast<float> (0.3 * std::sin (
                        2.0 * juce::MathConstants<double>::pi * 937.5
                        * (position + sample) / 48000.0));
                    block.setSample (0, sample, value);
                    block.setSample (1, sample, value);
                }
                juce::AudioBuffer<float> view (block.getArrayOfWritePointers(),
                                               2, 0, count);
                processor.processBlock (view, midi);
                for (int sample = 0; sample < count; ++sample)
                    result.push_back (block.getSample (0, sample));
                position += count;
            }
            return result;
        };

        const auto one = render (1);
        const auto fiveTwelve = render (512);
        for (std::size_t sample = 0; sample < one.size(); ++sample)
            expectEquals (one[sample], fiveTwelve[sample],
                          "mode switch is block-size invariant @ "
                              + juce::String (static_cast<int> (sample)));
        double maximumJump = 0.0;
        for (std::size_t sample = 1; sample < one.size(); ++sample)
            maximumJump = std::max (maximumJump,
                                    std::abs (static_cast<double> (one[sample])
                                            - one[sample - 1]));
        expect (maximumJump < 0.3,
                "mode switch stays click-bounded; max "
                    + juce::String (maximumJump, 6));
        }
    }

    void testDynamicEqAndAuditionLimitations()
    {
        beginTest ("linear phase suppresses dynamics and audition deterministically");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
        processor.prepareToPlay (48000.0, 512);
        setUnits (processor, dynamicParameterIndex (0, DynamicBandOffset::Enable), 1.0f);
        setUnits (processor, dynamicParameterIndex (0, DynamicBandOffset::Range), 9.0f);
        expect (ParametricEQTest::requestLinearPhaseAndSettle (processor),
                "linear phase is settled before the limitation checks");
        expectWithinAbsoluteError (processor.getDynamicGainDbForTesting (0),
                                   0.0, 1.0e-6,
                                   "dynamic gain publishes zero in linear phase");
        expect (! processor.beginAudition (0, 91),
                "audition is rejected in settled linear phase");

        setUnits (processor, kPhaseModeParameter, 0.0f);
        processSilence (processor, 8);
        expectEquals (processor.getLatencySamples(), 0,
                      "returning to minimum phase restores zero latency");
        expect (processor.beginAudition (0, 92),
                "audition returns with minimum phase");
        processor.endAudition (92);
    }

    void testLifecycleAndSampleRates()
    {
        beginTest ("reset/reprepare and sample rates keep linear phase valid");
        for (const auto rate : kRates)
        {
            auto processorStorage = std::make_unique<Processor>();
            auto& processor = *processorStorage;
            enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
            processor.prepareToPlay (rate, 512);
            expect (ParametricEQTest::requestLinearPhaseAndSettle (processor),
                    "linear phase settles @ " + juce::String (rate, 0));
            expectEquals (processor.getLatencySamples(), kLinearPhaseLatencySamples,
                          "latency @ " + juce::String (rate, 0));

            juce::AudioBuffer<float> buffer (2, 8193);
            ParametricEQTest::fillDeterministic (buffer, 0x1F4Cu);
            juce::MidiBuffer midi;
            processor.processBlock (buffer, midi);
            expect (ParametricEQTest::allFinite (buffer),
                    "finite @ " + juce::String (rate, 0));

            processor.reset();
            processor.prepareToPlay (rate, 256);
            processSilence (processor, 64, 256);
            juce::AudioBuffer<float> rebound (2, 8193);
            ParametricEQTest::fillDeterministic (rebound, 0x1F4Cu);
            processor.processBlock (rebound, midi);
            expect (ParametricEQTest::allFinite (rebound),
                    "reprepare stays finite @ " + juce::String (rate, 0));
        }
    }

    void testRealtimeAllocation()
    {
        beginTest ("linear phase steady state and mode transitions allocate nothing");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
        processor.prepareToPlay (48000.0, 128);
        expect (ParametricEQTest::requestLinearPhaseAndSettle (processor),
                "linear phase is settled before the allocation sweep");

        juce::AudioBuffer<float> buffer (2, 128);
        ParametricEQTest::fillDeterministic (buffer);
        juce::MidiBuffer midi;
        {
            juce::UnitTestAllocationChecker checker (*this);
            for (int iteration = 0; iteration < 128; ++iteration)
            {
                if (iteration == 64)
                    setUnits (processor, kPhaseModeParameter, 0.0f);
                processor.processBlock (buffer, midi);
            }
        }
        expect (ParametricEQTest::allFinite (buffer));
    }

    void testCompactAudibleAutomationAdoption()
    {
        beginTest ("Audit 150 audible adoption of live FIR gain edits");
        for (const auto rate : {44100.0, 48000.0, 96000.0, 192000.0})
        {
            auto p = std::make_unique<Processor>();
            p->setCompactFirForTesting (true);
            const auto frequency = rate * 10.0 / 512.0;
            enableBell (*p, 0, static_cast<float> (frequency), 0.0f, 2.0f);
            p->prepareToPlay (rate, 512);
            expect (ParametricEQTest::requestLinearPhaseAndSettle (*p));
            expect (p->isCompactFirActiveForTesting());
            juce::AudioBuffer<float> scratch(2,512);
            juce::MidiBuffer midi;
            auto drain = [&](){
                const auto start = juce::Time::getMillisecondCounter();
                do {
                    scratch.clear();
                    p->processBlock(scratch,midi);
                    if (p->isDenseKernelIdleForTesting()) return true;
                    juce::Thread::sleep(1);
                } while (juce::Time::getMillisecondCounter()-start<10000u);
                return false;
            };
            expect(drain(),"initial FIR adoption before edits");
            for (const float gain : {0.0f, 6.0f, -6.0f, 3.0f})
            {
                if (gain != 0.0f)
                {
                    const auto generation = p->linearKernelGenerationForTesting();
                    setUnits (*p, parameterIndex (0, BandParameterOffset::Gain), gain);
                    expect(drain(),"edited FIR fully adopted before audible measurement");
                    expect (p->linearKernelGenerationForTesting() != generation);
                }
                processSilence (*p, 64);
                const auto measured = measuredLevelDb (*p, rate, frequency, 0.1, 32);
                expect (std::isfinite (measured));
                expectWithinAbsoluteError (measured, static_cast<double> (gain), 0.5,
                                           "audible edited gain at " + juce::String (rate, 0));
                expectEquals (p->getLatencySamples(), kLinearPhaseLatencySamples);
                logMessage ("AUDIT150 rate=" + juce::String (rate, 0)
                            + " requested_db=" + juce::String (gain, 2)
                            + " measured_db=" + juce::String (measured, 6));
            }
            p->releaseResources();
        }
    }

    void testCompactAutomationLifecycleStress()
    {
        beginTest ("Audit 149 compact automation and reused processor lifecycle");
        auto p = std::make_unique<Processor>();
        p->setCompactFirForTesting (true);
        int callbacks = 0;
        for (const auto rate : {44100.0, 96000.0, 48000.0, 192000.0, 44100.0})
        {
            constexpr int size = 128;
            enableBell (*p, 0, 1000.0f, 3.0f, 1.0f);
            p->prepareToPlay (rate, size);
            expect (ParametricEQTest::requestLinearPhaseAndSettle (*p));
            expect (p->isCompactFirActiveForTesting());
            juce::AudioBuffer<float> buffer (2, size);
            juce::MidiBuffer midi;
            for (int i = 0; i < 256; ++i)
            {
                if (i % 4 == 0)
                {
                    setUnits (*p, parameterIndex (0, BandParameterOffset::Frequency),
                              200.0f + static_cast<float> ((i * 137) % 7000));
                    setUnits (*p, parameterIndex (0, BandParameterOffset::Gain),
                              static_cast<float> ((i % 17) - 8));
                    setUnits (*p, parameterIndex (0, BandParameterOffset::Q),
                              0.7f + static_cast<float> (i % 7) * 0.3f);
                    setUnits (*p, placementParameterIndex (0),
                              static_cast<float> (i % 8 == 0 ? ChannelPlacement::Mid : ChannelPlacement::Side));
                }
                ParametricEQTest::fillDeterministic (buffer, 0xC0FFEEu + static_cast<unsigned> (i));
                p->processBlock (buffer, midi);
                ++callbacks;
                expect (ParametricEQTest::allFinite (buffer));
                expectEquals (p->getLatencySamples(), kLinearPhaseLatencySamples);
                if (i == 127)
                    p->reset();
            }
            // Require a final edited kernel to be published, rather than
            // treating finite audio during coalescing as proof of adoption.
            const auto generation = p->linearKernelGenerationForTesting();
            setUnits (*p, parameterIndex (0, BandParameterOffset::Gain), 11.0f);
            buffer.clear();
            p->processBlock (buffer, midi);
            const auto start = juce::Time::getMillisecondCounter();
            while (p->linearKernelGenerationForTesting() == generation
                   && juce::Time::getMillisecondCounter() - start < 10000u)
            {
                // Keep the consumer running while the worker publishes.
                // A full mailbox cannot make progress if callbacks stop.
                buffer.clear();
                p->processBlock (buffer, midi);
                juce::Thread::sleep (1);
            }
            expect (p->linearKernelGenerationForTesting() != generation,
                    "Final kernel publication at rate " + juce::String (rate));
            processSilence (*p, 64, size);
            expectEquals (p->getLatencySamples(), kLinearPhaseLatencySamples);
            p->releaseResources();
            expect (! p->isCompactFirActiveForTesting());
        }
        logMessage ("AUDIT149 stress callbacks=" + juce::String (callbacks));
    }

    void testWholeProcessorPairedTiming()
    {
        beginTest ("Audit 148 paired whole processor timing (evidence only)");
        for (const auto rate : {44100.0, 48000.0, 96000.0})
        for (const int size : {64, 128, 512})
        for (const int bands : {6, kMaxBands})
        {
            auto direct = std::make_unique<Processor>();
            auto compact = std::make_unique<Processor>();
            direct->setCompactFirForTesting (false);
            compact->setCompactFirForTesting (true);
            compact->setDenseKernelForTesting (false); // retain Audit 148 like-for-like comparison
            for (auto* p : {direct.get(), compact.get()})
            {
                for (int b = 0; b < bands; ++b)
                    enableBell (*p, b, static_cast<float> (100.0 * std::pow (2.0, b / 3.0)),
                                b % 2 == 0 ? 6.0f : -4.0f, 1.0f);
                p->prepareToPlay (rate, size);
                expect (ParametricEQTest::requestLinearPhaseAndSettle (*p));
                processSilence (*p, 64, size);
                expectEquals (p->getLatencySamples(), kLinearPhaseLatencySamples);
            }
            expect (! direct->isCompactFirActiveForTesting());
            expect (compact->isCompactFirActiveForTesting());
            juce::AudioBuffer<float> input (2, size), a (2, size), b (2, size);
            ParametricEQTest::fillDeterministic (input, 0xC0FFEEu);
            juce::MidiBuffer midi;
            constexpr int count = 256;
            std::array<double, count> dt {}, ct {};
            auto run = [&] (Processor& p, juce::AudioBuffer<float>& out)
            {
                for (int ch = 0; ch < 2; ++ch)
                    out.copyFrom (ch, 0, input, ch, 0, size);
                const auto start = juce::Time::getHighResolutionTicks();
                p.processBlock (out, midi);
                return (juce::Time::getHighResolutionTicks() - start) * 1.0e6
                       / juce::Time::getHighResolutionTicksPerSecond();
            };
            double peakError = 0.0;
            for (int i = -32; i < count; ++i)
            {
                double d, c;
                if (i % 2 == 0) { d = run (*direct, a); c = run (*compact, b); }
                else { c = run (*compact, b); d = run (*direct, a); }
                expect (ParametricEQTest::allFinite (a));
                expect (ParametricEQTest::allFinite (b));
                for (int ch = 0; ch < 2; ++ch)
                    for (int j = 0; j < size; ++j)
                        peakError = std::max (peakError, std::abs (static_cast<double> (a.getSample (ch,j)) - b.getSample (ch,j)));
                if (i >= 0) { dt[static_cast<std::size_t> (i)] = d; ct[static_cast<std::size_t> (i)] = c; }
            }
            std::sort (dt.begin(), dt.end());
            std::sort (ct.begin(), ct.end());
            const double budget = size * 1.0e6 / rate;
            logMessage ("AUDIT148 rate=" + juce::String (rate, 0)
                        + " buffer=" + juce::String (size) + " bands=" + juce::String (bands)
                        + " direct_p50_us=" + juce::String (dt[128], 3)
                        + " compact_p50_us=" + juce::String (ct[128], 3)
                        + " direct_p99_us=" + juce::String (dt[253], 3)
                        + " compact_p99_us=" + juce::String (ct[253], 3)
                        + " direct_max_us=" + juce::String (dt.back(), 3)
                        + " compact_max_us=" + juce::String (ct.back(), 3)
                        + " budget_us=" + juce::String (budget, 3)
                        + " peak_pcm_error=" + juce::String (peakError, 9));
        }
    }

    void testCpuCharacterizationEvidenceOnly()
    {
        // Evidence-only: environment-dependent measurements, never pass/fail
        // gates. Logged via logMessage for the Phase 6 evidence record.
        beginTest ("CPU characterization (evidence only, no pass/fail)");
        constexpr int blockSize = 512;
        constexpr int iterations = 64;

        auto measure = [&] (Processor& processor, const char* label)
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            ParametricEQTest::fillDeterministic (buffer, 0xC0FFEEu);
            juce::MidiBuffer midi;
            const auto start = juce::Time::getHighResolutionTicks();
            for (int iteration = 0; iteration < iterations; ++iteration)
                processor.processBlock (buffer, midi);
            const auto elapsed = juce::Time::getHighResolutionTicks() - start;
            const double microsecondsPerBlock = elapsed * 1.0e6
                / juce::Time::getHighResolutionTicksPerSecond() / iterations;
            logMessage (juce::String (label) + ": "
                        + juce::String (microsecondsPerBlock, 1) + " us/block");
        };

        auto enableRepresentativeCurve = [] (Processor& processor, int bands)
        {
            for (int band = 0; band < bands; ++band)
                enableBell (processor, band,
                            static_cast<float> (100.0 * std::pow (2.0, band / 3.0)),
                            (band % 2 == 0) ? 6.0f : -4.0f,
                            1.0f + 0.3f * band);
        };

        for (const auto rate : kRates)
        {
            {
                auto processorStorage = std::make_unique<Processor>();
                auto& processor = *processorStorage;
                enableRepresentativeCurve (processor, 6);
                processor.prepareToPlay (rate, blockSize);
                processSilence (processor, 16, blockSize);
                measure (processor,
                         (juce::String ("CPU MP 6-band ") + juce::String (rate, 0)
                          + " Hz").toRawUTF8());
            }
            {
                auto processorStorage = std::make_unique<Processor>();
                auto& processor = *processorStorage;
                enableRepresentativeCurve (processor, 6);
                processor.prepareToPlay (rate, blockSize);
                expect (ParametricEQTest::requestLinearPhaseAndSettle (processor),
                        "linear phase settles before CPU measurement");
                measure (processor,
                         (juce::String ("CPU LP 6-band ") + juce::String (rate, 0)
                          + " Hz").toRawUTF8());
            }
            {
                auto processorStorage = std::make_unique<Processor>();
                auto& processor = *processorStorage;
                enableRepresentativeCurve (processor, kMaxBands);
                processor.prepareToPlay (rate, blockSize);
                expect (ParametricEQTest::requestLinearPhaseAndSettle (processor),
                        "linear phase settles before 24-band CPU measurement");
                measure (processor,
                         (juce::String ("CPU LP 24-band ") + juce::String (rate, 0)
                          + " Hz").toRawUTF8());
            }
        }

        // Kernel generation cost: the full worker-side build (24 active
        // bands, both rates), averaged over several builds.
        for (const auto rate : { 48000.0, 96000.0 })
        {
            std::array<BandSettings, kMaxBands> settings {};
            for (int band = 0; band < kMaxBands; ++band)
            {
                settings[static_cast<std::size_t> (band)] = ParametricEQTest::band (
                    FilterShape::Bell, 100.0 * std::pow (2.0, band / 3.0),
                    (band % 2 == 0) ? 6.0 : -4.0, 1.0 + 0.3 * band);
            }
            LinearPhaseKernelBuilder builder;
            LinearPhaseKernels kernels;
            constexpr int builds = 8;
            const auto start = juce::Time::getHighResolutionTicks();
            for (int build = 0; build < builds; ++build)
                builder.build (settings, DesignMode::Realtime, rate, kernels);
            const auto elapsed = juce::Time::getHighResolutionTicks() - start;
            const double microsecondsPerBuild = elapsed * 1.0e6
                / juce::Time::getHighResolutionTicksPerSecond() / builds;
            logMessage (juce::String ("kernel generation 24-band ")
                        + juce::String (rate, 0) + " Hz: "
                        + juce::String (microsecondsPerBuild, 1) + " us/build");
        }
    }
};

static ParametricEQLinearPhaseTests parametricEQLinearPhaseTests;
