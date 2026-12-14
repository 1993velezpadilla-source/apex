// Offline clip renderer. The Evo pitch shifter follows the graphical note
// curve. Formant shaping and note gain operate on its sample-aligned output.
// Playback and export read the resulting mono buffer.
#pragma once

#include "ApexTuneTypes.h"
#include "ApexSibilantDetectorCore.h"

namespace apex { namespace vocaltune {

class ApexTuneRenderCore
{
public:
    struct Params
    {
        int   processingBlockSize = 512;    // samples per SignalSmith call
        bool  preserveFormants    = true;   // drive SignalSmith formant control
    };

    struct Result
    {
        std::vector<float> audio;           // mono, length == numSourceSamples
        double             sampleRate = 0.0;
        bool               success    = false;
        juce::String       errorMessage;
    };

    // Full offline render of a mono clip.
    //   source        Mono input buffer (-1..+1 float).
    //   numSamples    Source length in samples.
    //   sampleRate    Source sample rate.
    //   analysis      YIN analysis (frames + hop + sample rate).
    //   notes         Edited notes (targetMidi, knobs, etc.).
    //   sibilants     Candidate unpitched regions used to identify articulation between edits.
    //   params        Tunables.
    //
    // Returns Result with audio buffer + success flag.
    static Result renderClipMono (const float*                            source,
                                  int                                     numSamples,
                                  double                                  sampleRate,
                                  const ApexTuneAnalysis&                 analysis,
                                  const std::vector<ApexTuneNote>&        notes,
                                  const std::vector<ApexSibilantRegion>&  sibilants,
                                  const Params&                           params);
    static Result renderClipMono (const float*                           source,
                                  int                                    numSamples,
                                  double                                 sampleRate,
                                  const ApexTuneAnalysis&                analysis,
                                  const std::vector<ApexTuneNote>&       notes,
                                  const std::vector<ApexSibilantRegion>& sibilants)
    {
        return renderClipMono(source, numSamples, sampleRate, analysis, notes,
                              sibilants, Params{});
    }
};

}} // namespace apex::vocaltune
