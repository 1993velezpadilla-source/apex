#pragma once
#include "PlaylistCallbackSafetyCore.h"
#include "../AudioEngineCore/AudioEngine.h"
#include "../MasterCore/MasterBusEngine.h"
#include "../ClickCore/ClickEngineCore.h"
#include "../MonitorCore/ControlRoomEngine.h"

namespace DAW {

// QA-only composition of the actual engine, master, click and monitor stages.
// Caller owns all objects and a stable transport/graph for the whole callback.
// Active recording/input and count-in are not supported by this proof.
// False means no certified output: DSP already run on a partial dispatch
// cannot be rolled back; caller must discard it, never replay the callback.
class PlaylistSegmentedMonitorProof
{
public:
    using Outcome = PlaylistCallbackSafetyCore::Outcome;

    static bool process(AudioEngine& engine, MasterBusEngine& master,
                        ClickEngineCore& click, ControlRoomEngine& controlRoom,
                        const juce::AudioSourceChannelInfo& output, int segmentBudget)
    {
        return processWithOutcome(engine,master,click,controlRoom,output,segmentBudget)
            == Outcome::Completed;
    }

    static Outcome processWithOutcome(AudioEngine& engine, MasterBusEngine& master,
                        ClickEngineCore& click, ControlRoomEngine& controlRoom,
                        const juce::AudioSourceChannelInfo& output, int segmentBudget)
    {
        if (click.isCountInActive() || !output.buffer ||
            output.buffer->getNumChannels()!=2 || output.startSample<0 ||
            output.numSamples<=0 || output.startSample>output.buffer->getNumSamples() ||
            output.numSamples>output.buffer->getNumSamples()-output.startSample ||
            segmentBudget<=0 || !click.canProcessBlock(output.numSamples) ||
            !controlRoom.canProcessBlock(output.numSamples)) return Outcome::RejectedBeforeDispatch;
        if (!master.beginSegmentedMeterBlock(output.numSamples)) return Outcome::RejectedBeforeDispatch;

        // Even a failed graph preflight must release the meter transaction.
        struct CancelOnExit
        {
            MasterBusEngine& bus;
            ~CancelOnExit() { bus.cancelSegmentedMeterBlock(); }
        } cancel{master};
        PlaylistCallbackSafetyCore::DispatchAudit audit;
        bool unexpectedCountIn=false;
        const auto before=[&](int64_t position,int count)
        {
            audit.markStarted();
            if (click.isCountInActive()) { unexpectedCountIn=true; return; }
            if (click.processBlock(position,count)) unexpectedCountIn=true;
        };
        const auto after=[&](const juce::AudioSourceChannelInfo& slice,int relative)
        {
            if (unexpectedCountIn) return;
            auto* left=slice.buffer->getWritePointer(0,slice.startSample);
            auto* right=slice.buffer->getWritePointer(1,slice.startSample);
            master.processBlock(left,right,slice.numSamples,relative);
            click.sumIntoOutput(left,right,slice.numSamples,
                                engine.getTransportFadeRamp(slice.numSamples));
        };
        if (!engine.processPlaylistLoopWithStagesForTests(output,segmentBudget,before,after)
            || unexpectedCountIn || click.isCountInActive()) return audit.failure();
        if (!master.finishSegmentedMeterBlock()) return audit.failure();

        // The render tap excludes click and monitor DSP. Phase, stereo width,
        // mono-check, dim, mute, trim and monitor peaks consume the completed
        // hardware block once, preserving the existing callback granularity.
        controlRoom.processBlock(output);
        return Outcome::Completed;
    }
};

} // namespace DAW
