#include <JuceHeader.h>
#include "../../../Source/DeviceCore/DeviceCapabilityCore.h"
#include "../../../Source/MonitorCore/MonitorEngine.h"
#include "../../../Source/MasterCore/MasterGainRampCore.h"
#include <array>

/**
    Device-authoritative capability enumeration (2026-07-25 sample-rate /
    32-sample-buffer expansion).

    The UI may only offer what the device/driver actually reports,
    intersected with the professional rate set and the supported buffer
    ladder. 32 samples is EXPERIMENTAL_ULTRA_LOW_LATENCY and must be
    labeled as such. These suites cover the pure selection/labeling logic
    (DeviceCapabilityCore.h is deliberately free of juce_audio_devices so
    it is testable here); the device-facing probe is exercised on hardware.
*/
class DeviceCapabilityTests final : public juce::UnitTest
{
public:
    DeviceCapabilityTests() : juce::UnitTest ("device.capabilities.v1", "APEX.Device") {}

    void runTest() override
    {
        beginTest ("Changing the device block preserves master, monitor, dim, mute and speaker trim from sample zero");
        {
            DAW::MonitorEngine monitor;
            DAW::MonitorStateModel state;
            DAW::SpeakerSetManager speakers;
            DAW::MasterGainRampCore master;
            state.monitorGain.store(0.5f);
            state.activeSpeakerSet.store(1);
            speakers.getSet(1).trimDb = -6.0f;
            master.setTargetGain(0.75f);
            std::array<float, 2048> l {}, r {};
            for (double rate : {44100.0, 48000.0, 96000.0})
                for (int mode : {0, 1, 2, 0})
                    for (int n : {32, 2048, 64, 512, 128, 1024, 256, 256, 32})
                    {
                        state.dimActive.store(mode == 1);
                        state.muteActive.store(mode == 2);
                        const auto expected = mode == 2 ? 0.0f : 0.25f * 0.75f * 0.5f
                            * std::pow(10.0f, (mode == 1 ? -24.0f : -6.0f) / 20.0f);
                        monitor.releaseResources();
                        monitor.prepare(rate, n, &state, &speakers);
                        master.prepare(rate, n);
                        l.fill(0.25f);
                        r.fill(-0.125f);
                        master.applyToStereoBuffer(l.data(), r.data(), n);
                        monitor.processMonitorPath(l.data(), r.data(), n, state, speakers);
                        bool exact = true;
                        for (int i = 0; i < n; ++i)
                            exact = exact && std::abs(l[(size_t)i] - expected) < 1.0e-6f
                                          && std::abs(r[(size_t)i] + expected * 0.5f) < 1.0e-6f;
                        expect(exact, "Output changed at " + juce::String(n) + " samples");
                        l.fill(0.25f * 0.75f);
                        monitor.processMonitorPath(l.data(), l.data(), n, state, speakers);
                        expectWithinAbsoluteError(l[0], expected, 1.0e-6f);
                    }
        }

        beginTest ("professional rate set is exact and ascending");
        {
            const auto rates = DAW::DeviceCapability::professionalSampleRates();
            const double expected[] = { 32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
            expectEquals (rates.size(), 7);
            for (int i = 0; i < rates.size() && i < 7; ++i)
                expectWithinAbsoluteError (rates[i], expected[i], 0.001);
        }

        beginTest ("buffer ladder is exact and ascending");
        {
            const auto sizes = DAW::DeviceCapability::supportedBufferSizeLadder();
            const int expected[] = { 32, 64, 128, 256, 512, 1024, 2048 };
            expectEquals (sizes.size(), 7);
            for (int i = 0; i < sizes.size() && i < 7; ++i)
                expectEquals (sizes[i], expected[i]);
        }

        beginTest ("Switching routes keeps valid timing or chooses the nearest reported alternative");
        {
            using DAW::DeviceCapability::timingForRouteChange;
            const auto sizes = DAW::DeviceCapability::supportedBufferSizeLadder();
            const juce::Array<double> rates { 44100.0, 48000.0 };
            for (const auto size : sizes)
                expectEquals (timingForRouteChange (size, sizes), size);
            for (const auto rate : rates)
                expectEquals (timingForRouteChange (rate, rates), rate);

            expectEquals (timingForRouteChange (96000.0, rates), 48000.0);
            expectEquals (timingForRouteChange (48000.0, { 44100.0 }), 44100.0);
            expectEquals (timingForRouteChange (2048, { 128, 256 }), 256);
            expectEquals (timingForRouteChange (32, { 128, 256 }), 128);
            expectEquals (timingForRouteChange (96, { 64, 128 }), 64);
            expectEquals (timingForRouteChange (44100.0, {}), 44100.0);
            expectEquals (timingForRouteChange (192, {}), 192);
        }

        beginTest ("ASIO recovery respects the application floor and the driver's reported sizes");
        {
            using DAW::DeviceCapability::chooseAsioBufferSize;
            expectEquals (chooseAsioBufferSize ({ 128, 16, 32, 64 }, 16, 16), 32);
            expectEquals (chooseAsioBufferSize ({ 128, 16, 64 }, 16, 16), 64);
            expectEquals (chooseAsioBufferSize ({ 16, 64, 128 }, 64, 32), 64);
            expectEquals (chooseAsioBufferSize ({ 16, 48, 96 }, 16, 48), 48);
            expectEquals (chooseAsioBufferSize ({ 16, 31, 0 }, 16, 16), 0);
            expectEquals (chooseAsioBufferSize ({}, 16, 16), 512);
            expectEquals (chooseAsioBufferSize ({}, 128, 16), 128);
            expectEquals (chooseAsioBufferSize ({}, 16, 64), 64);
            expectEquals (chooseAsioBufferSize ({ 16, 32, 64, 512 }, 512, 512), 512);
        }

        beginTest ("rate intersection keeps only device-supported professional rates");
        {
            juce::Array<double> deviceRates { 96000.0, 44100.0, 22050.0, 192000.0, 44100.0, 48000.5 };
            const auto out = DAW::DeviceCapability::intersectProfessionalRates (deviceRates);
            // 48000.5 is NOT 48000; 22050 is not professional; duplicate 44100 deduped.
            expectEquals (out.size(), 3);
            expectWithinAbsoluteError (out[0], 44100.0, 0.001);
            expectWithinAbsoluteError (out[1], 96000.0, 0.001);
            expectWithinAbsoluteError (out[2], 192000.0, 0.001);

            expect (DAW::DeviceCapability::intersectProfessionalRates ({}).isEmpty());
            expect (DAW::DeviceCapability::intersectProfessionalRates ({ 12345.0 }).isEmpty());
        }

        beginTest ("buffer intersection keeps only device-supported ladder sizes incl. 32");
        {
            juce::Array<int> deviceSizes { 4096, 16, 32, 96, 64, 128, 2048, 64 };
            const auto out = DAW::DeviceCapability::filterSupportedBufferSizes (deviceSizes);
            // 4096/16/96 are not in the ladder; duplicate 64 deduped; ladder order kept.
            expectEquals (out.size(), 4);
            expectEquals (out[0], 32);
            expectEquals (out[1], 64);
            expectEquals (out[2], 128);
            expectEquals (out[3], 2048);
            expectEquals (out.getLast(), 2048);

            expect (DAW::DeviceCapability::filterSupportedBufferSizes ({}).isEmpty());
            expect (DAW::DeviceCapability::filterSupportedBufferSizes ({ 24, 8192 }).isEmpty());
        }

        beginTest ("Oboe offers 32 or higher only when reported by the route");
        {
            const auto sizes = DAW::DeviceCapability::androidReportedBufferSizes (
                { 96, 16, 8, 64, 32, 24, 31, 32, 48 });
            expect (sizes == juce::Array<int> { 32, 48, 64, 96 });
            expect (!DAW::DeviceCapability::checkAgainstSupportedConfig (44100.0, 16, {}, sizes).ok);
            expect (DAW::DeviceCapability::checkAgainstSupportedConfig (44100.0, 32, {}, sizes).ok);
            expect (DAW::DeviceCapability::checkAgainstSupportedConfig (44100.0, 64, {}, sizes).ok);
            expect (DAW::DeviceCapability::androidReportedBufferSizes ({ 16, 64 }) == juce::Array<int> { 64 });
            expect (DAW::DeviceCapability::androidReportedBufferSizes ({ 16, 24 }).isEmpty());
        }

        beginTest ("Oboe preserves native burst-aligned sizes and non-desktop rates");
        {
            const auto sizes = DAW::DeviceCapability::androidReportedBufferSizes (
                { 1920, 384, 192, 768, 576, 384, 0, -1, 1536 });
            const int expected[] = { 192, 384, 576, 768, 1536, 1920 };
            expectEquals (sizes.size(), 6);
            for (int i = 0; i < sizes.size() && i < 6; ++i)
                expectEquals (sizes[i], expected[i]);

            const auto rates = DAW::DeviceCapability::androidReportedSampleRates (
                { 96000.0, 48000.0, 24000.0, 44100.0, 48000.0, 0.0, -1.0, 48000.5 });
            const double expectedRates[] = { 24000.0, 44100.0, 48000.0, 96000.0 };
            expectEquals (rates.size(), 4);
            for (int i = 0; i < rates.size() && i < 4; ++i)
                expectWithinAbsoluteError (rates[i], expectedRates[i], 0.001);
            expect (DAW::DeviceCapability::androidReportedSampleRates ({}).isEmpty());
            expect (DAW::DeviceCapability::androidReportedBufferSizes ({}).isEmpty());

            const auto fixedRate = DAW::DeviceCapability::androidReportedSampleRates ({ 48000.0 });
            expectEquals (fixedRate.size(), 1);
            expect (DAW::DeviceCapability::checkAgainstSupportedConfig (48000.0, 192, fixedRate, sizes).ok);
            expect (!DAW::DeviceCapability::checkAgainstSupportedConfig (44100.0, 192, fixedRate, sizes).ok);
            expect (!DAW::DeviceCapability::checkAgainstSupportedConfig (48000.0, 128, fixedRate, sizes).ok);
        }

        beginTest ("32 is the only experimental ultra-low-latency size and is labeled");
        {
            expect (DAW::DeviceCapability::isExperimentalUltraLowLatency (32));
            expect (! DAW::DeviceCapability::isExperimentalUltraLowLatency (64));
            expect (! DAW::DeviceCapability::isExperimentalUltraLowLatency (0));
            expectEquals (DAW::DeviceCapability::formatBufferSizeLabel (32),
                          juce::String ("32 (experimental)"));
            expectEquals (DAW::DeviceCapability::formatBufferSizeLabel (256),
                          juce::String ("256"));
        }

        beginTest ("32 label parses back to 32 for the commit path");
        {
            // AudioDevicePanelUI parses combo text with getIntValue(); the
            // label must keep the leading integer intact.
            expectEquals (DAW::DeviceCapability::formatBufferSizeLabel (32).getIntValue(), 32);
            expectEquals (DAW::DeviceCapability::formatBufferSizeLabel (64).getIntValue(), 64);
        }

        beginTest ("resume does not restart a device for fewer granted inputs than the request capacity");
        {
            // Windows Audio commonly grants a stereo microphone while Apex
            // requests capacity for up to 64 channels. That is already a valid
            // device setup and must not cause a second restart after Apply.
            expect (! DAW::DeviceCapability::shouldRepairMissingInputChannels (true, 64, 2));
            expect (! DAW::DeviceCapability::shouldRepairMissingInputChannels (true, 64, 1));
            expect (DAW::DeviceCapability::shouldRepairMissingInputChannels (true, 64, 0));
            expect (! DAW::DeviceCapability::shouldRepairMissingInputChannels (false, 64, 0));
            expect (! DAW::DeviceCapability::shouldRepairMissingInputChannels (true, 0, 0));
        }
    }
};

class DeviceConfigValidationTests final : public juce::UnitTest
{
public:
    DeviceConfigValidationTests() : juce::UnitTest ("device.config-validation.v1", "APEX.Device") {}

    void runTest() override
    {
        beginTest ("buffer minimum applies with and without enumerated capabilities");
        {
            for (const int n : { 1, 8, 16, 24, 31 })
            {
                expect (!DAW::DeviceCapability::checkAgainstSupportedConfig (48000.0, n, {}, {}).ok);
                expect (!DAW::DeviceCapability::checkAgainstSupportedConfig (48000.0, n, {}, { n }).ok);
            }
            expect (DAW::DeviceCapability::checkAgainstSupportedConfig (48000.0, 32, {}, {}).ok);
            expect (DAW::DeviceCapability::checkAgainstSupportedConfig (48000.0, 64, {}, { 16, 64 }).ok);
        }

        beginTest ("empty capability lists disable membership checks (advisory mode)");
        {
            const auto report = DAW::DeviceCapability::checkAgainstSupportedConfig (12345.0, 47, {}, {});
            expect (report.ok);
        }

        beginTest ("supported values pass");
        {
            const auto report = DAW::DeviceCapability::checkAgainstSupportedConfig (
                96000.0, 32, { 44100.0, 48000.0, 96000.0 }, { 32, 64, 256 });
            expect (report.ok);
        }

        beginTest ("unsupported rate rejected with explicit reason");
        {
            const auto report = DAW::DeviceCapability::checkAgainstSupportedConfig (
                192000.0, 64, { 44100.0, 48000.0 }, { 32, 64 });
            expect (! report.ok);
            expect (juce::String (report.reason).containsIgnoreCase ("sample rate"));
            expect (juce::String (report.reason).containsIgnoreCase ("not supported"));
        }

        beginTest ("32-sample buffer rejected when the device did not report it");
        {
            const auto report = DAW::DeviceCapability::checkAgainstSupportedConfig (
                48000.0, 32, { 44100.0, 48000.0 }, { 64, 128, 256 });
            expect (! report.ok);
            expect (juce::String (report.reason).containsIgnoreCase ("buffer"));
        }

        beginTest ("32-sample buffer accepted when the device reported it");
        {
            const auto report = DAW::DeviceCapability::checkAgainstSupportedConfig (
                48000.0, 32, { 44100.0, 48000.0 }, { 32, 64 });
            expect (report.ok);
        }

        beginTest ("a request slightly off an offered rate is rejected honestly");
        {
            // 48000.5 is not 48000 — no silent aliasing of unsupported rates.
            const auto report = DAW::DeviceCapability::checkAgainstSupportedConfig (
                48000.5, 64, { 44100.0, 48000.0 }, { 32, 64 });
            expect (! report.ok);
        }
    }
};

static DeviceConfigValidationTests deviceConfigValidationTests;

static DeviceCapabilityTests deviceCapabilityTests;
