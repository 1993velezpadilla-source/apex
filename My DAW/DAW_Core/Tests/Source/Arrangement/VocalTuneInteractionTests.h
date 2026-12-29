#pragma once
#include "VocalTuneReplacementTests.h"
#include "../../../Source/VocalTuneCore/ApexTuneAudition.h"
#include "../../../Source/VocalTuneCore/ApexTuneProcessor.h"
#include "../../../Source/AutomationCore/AutomationPencilGesture.h"
#include "../../../Source/StateCore/ProjectKeyName.h"
#include "../../../Source/VocalTuneUI/ApexTuneColors.h"
#include "../../../Source/VocalTuneCore/ApexTuneIntegrationCore.h"
#include "../../../Source/VocalTuneUI/ApexTuneTrackView.h"
#include "../../../Source/UICore/SongwriterNotepad.h"
#include "../../../Source/VocalTuneCore/ApexScaleSnapCore.h"
#include "../../../Source/VocalTuneCore/ApexPitchCurveCore.h"
#include "../../../Source/VocalTuneCore/ApexTuneRenderCore.h"
#include "../../../Source/VocalTuneCore/ApexNoteSegmentationCore.h"
#include "../../../Source/VocalTuneCore/ApexPitchDetectionCore.h"
#include "../../../Source/VocalTuneCore/ApexTuneProjectStateCore.h"
#include "../../../Source/VocalTuneUI/ApexTuneEditorComponent.h"

namespace apex { namespace vocaltune {

class VocalTuneInteractionTests final : public juce::UnitTest
{
public:
    VocalTuneInteractionTests() : UnitTest("vocaltune.clip.interaction", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Dragging and nudging a recorded note respect C minor and audition the edited note");
        ApexTunePitchTraceComponent trace;
        ApexTuneClipState state;
        auto audio = std::make_shared<std::vector<float>>(44100, 0.f);
        ApexTuneNote note;
        note.startSample = 4410;
        note.endSample = 22050;
        note.detectedMidi = note.targetMidi = 60;
        note.voiced = true;
        state.notes.push_back(note);
        const int ruler = ApexTunePitchTraceComponent::rulerHeight;
        trace.setSize(500, 250 + ruler);
        trace.setClipState(&state);
        trace.setScaleInfo("C", "Minor");
        trace.setMidiRange(48, 72);
        trace.setSourceAudio(audio->data(), (int)audio->size(), 44100);
        std::vector<float> heard;
        trace.onAudition = [&](const ApexTuneNote& n, bool) { heard.push_back(n.targetMidi); };
        const juce::Point<float> down{150.f, 125.f + ruler};
        auto event = [&](float y)
        {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {down.x, y+ruler},
                juce::ModifierKeys::leftButtonModifier, 1.f, 0, 0, 0, 0, &trace, &trace,
                juce::Time(), down, juce::Time(), 1, y+ruler != down.y);
        };
        trace.mouseDown(event(125));
        trace.mouseDrag(event(87)); // E natural lies between Eb and F.
        trace.mouseUp(event(87));
        expectEquals(state.notes.front().targetMidi, 63.f);
        expect(heard == std::vector<float>({60.f, 63.f}));
        expect(trace.nudgeSelectedNotes(1.f, false));
        expectEquals(state.notes.front().targetMidi, 65.f);
        expect(trace.nudgeSelectedNotes(-1.f, false));
        expectEquals(state.notes.front().targetMidi, 63.f);

        beginTest("Power OFF greys all notes of that take alone and restores their scale colours on re-enable");
        {
            ApexTuneClipState take, neighbour;
            auto inKey = note;
            inKey.detectedMidi = inKey.targetMidi = 60.f;
            inKey.startSample = 0;
            inKey.endSample = 22050;
            auto outOfKey = inKey;
            outOfKey.detectedMidi = outOfKey.targetMidi = 61.f;
            outOfKey.startSample = 22050;
            outOfKey.endSample = 44100;
            take.notes = neighbour.notes = {inKey, outOfKey};
            take.bypassed = neighbour.bypassed = false;
            ApexTunePitchTraceComponent first, other;
            for (auto* t : { &first, &other })
            {
                t->setSize(500,250+ruler);
                t->setClipState(t==&first ? &take : &neighbour);
                t->setSourceAudio(audio->data(),(int)audio->size(),44100);
                t->setScaleInfo("C","Minor");
                t->setMidiRange(48,72);
            }
            first.selectSingleNote(0);
            auto sampleFills = [](ApexTunePitchTraceComponent& t)
            {
                juce::Image image(juce::Image::ARGB,t.getWidth(),t.getHeight(),true);
                // End the native drawing pass before sampling pixels on Direct2D.
                { juce::Graphics g(image); t.paintNotes(g); }
                return std::make_pair(image.getPixelAt(125,juce::roundToInt(t.midiToY(60.f))),
                                      image.getPixelAt(375,juce::roundToInt(t.midiToY(61.f))));
            };
            const auto enabled=sampleFills(first);
            expect(enabled.first!=enabled.second);
            take.bypassed=true;
            const auto off=sampleFills(first);
            expect(off.first.isOpaque() && off.first.getSaturation()<.2f);
            expect(off.first==off.second && sampleFills(other)==enabled);
            take.bypassed=false;
            expect(sampleFills(first)==enabled);
        }

        beginTest("At two visible rows, vertical motion can centre a note without changing time or pitch");
        {
            ApexTunePitchTraceComponent t;
            ApexTunePianoGridComponent keys;
            keys.setSize(48,240);
            t.setSize(500,240+ruler);
            t.setClipState(&state);
            t.setSourceAudio(audio->data(),(int)audio->size(),44100);
            t.setScaleInfo("C", "Minor");
            t.onMidiRangeChanged=[&](int lo,int hi,float offset){ keys.setMidiRange(lo,hi,offset); };
            t.setTimeWindow(.25,.5);
            t.setMidiRange(63,64);
            t.beginPan({300.f,180.f+ruler});
            for (int dy : {-1,-17,-60,-89,0,-60})
            {
                t.panTo({300.f,180.f+ruler+dy});
                expectWithinAbsoluteError(t.midiToY(63.f),180.f+ruler+dy,.002f);
                expectWithinAbsoluteError(keys.midiToY(63.f),180.f+dy,.002f);
                expectWithinAbsoluteError(t.yToMidi(180.f+ruler+dy),63.f,.0001f);
                expect(t.viewStartFrac_==.25 && t.viewEndFrac_==.75);
            }
            t.dragMode_=ApexTunePitchTraceComponent::DragMode::None;
            t.zoomPitchAt(1.5f,63.f);
            t.zoomPitchAt(.66f,63.f);
            expectWithinAbsoluteError(t.midiToY(63.f),ruler+120.f,.002f);
            t.touchDown(1,{180.f,ruler+100.f});
            t.touchDown(2,{320.f,ruler+140.f});
            t.touchDrag(1,{180.f,ruler+107.f});
            t.touchDrag(2,{320.f,ruler+147.f});
            t.touchUp(1);
            t.touchUp(2);
            expectWithinAbsoluteError(t.midiToY(63.f),ruler+127.f,.002f);
            expectWithinAbsoluteError(keys.yToMidi(127.f),63.f,.0001f);
            expectEquals(state.notes.front().targetMidi,63.f);
            t.setPitchWindow(-2.f,2);
            expect(t.lowMidi_==0 && t.rowOffset_==0.f);
            t.setPitchWindow(127.f,2);
            expect(t.highMidi_==127 && t.rowOffset_==0.f);
        }

        beginTest("Detail zoom follows the selected syllable, remains reversible and preserves the scrollbar at the end");
        {
            ApexTunePitchTraceComponent t;
            t.setSize(500,250+ruler);
            t.setClipState(&state);
            t.setSourceAudio(audio->data(),(int)audio->size(),44100);
            t.selectSingleNote(0);
            t.fitZoom(true);
            expectWithinAbsoluteError(t.sampleToX(13230),250.f,.01f);
            expect(t.lowMidi_==62 && t.highMidi_==64);
            for (int i=0;i<25;++i) { t.zoomTime(.65f); t.zoomPitch(.75f); }
            expectWithinAbsoluteError(t.viewEndFrac_-t.viewStartFrac_,.012,1.e-9);
            expectWithinAbsoluteError(t.sampleToX(13230),250.f,.01f);
            expect(t.highMidi_-t.lowMidi_==1);
            t.zoomPitch(1.f/.75f);
            expect(t.highMidi_-t.lowMidi_==2);
            t.fitZoom(false);
            expect(t.viewStartFrac_==0. && t.viewEndFrac_==1.);
            t.setProjectTime({44100LL*3599,44100,0,44100,1.,true},3599.,1.);
            t.trackSeconds_=3600.;
            t.fitZoom(true);
            expectWithinAbsoluteError(t.sampleToX(13230),250.f,.01f);
            t.setTimeWindow(1.,t.minimumSpan());
            const auto thumb=t.getScrollbarThumbBounds();
            expect(thumb.getWidth()>=36.f && std::abs(thumb.getRight()-500.f)<.01f);
            expectWithinAbsoluteError((double)(t.rulerSampleAt(500)-t.rulerSampleAt(0)),529.,1.);
            expect(std::abs(t.xToSample(t.sampleToX(260))-260)<=1);
            expect(t.sampleToX(260)>t.sampleToX(261));
        }

        beginTest("Two fingers zoom one axis or both and remaining finger cannot edit a note");
        for (auto spread : {juce::Point<float>{80,0}, juce::Point<float>{0,40}, juce::Point<float>{80,40}})
        {
            trace.setMidiRange(48, 72);
            trace.zoomTime(50);
            const juce::Point<float> centre{250, 125.f+ruler}, initial{60, 30};
            expect(!trace.touchDown(1, centre - initial));
            expect(trace.touchDown(4, centre + initial));
            expect(trace.touchDrag(1, centre - initial - spread));
            expect(trace.touchDrag(4, centre + initial + spread));
            expect((trace.viewEndFrac_ - trace.viewStartFrac_ < .99f) == (spread.x > 0));
            expect((trace.highMidi_ - trace.lowMidi_ < 24) == (spread.y > 0));
            expectWithinAbsoluteError(trace.yToMidi(centre.y), 60.f, .51f);
            expect(trace.touchUp(4));
            expect(trace.touchDrag(1, centre));
            expect(trace.touchUp(1));
            expect(!trace.pinchActive_);
            expectEquals(state.notes.front().targetMidi, 63.f);
        }

        beginTest("Pitch curve edits move one part of the syllable, survive project reload and affect the DSP curve");
        using Tool = ApexTunePitchTraceComponent::Tool;
        trace.zoomTime(80);
        trace.setMidiRange(48, 72);
        trace.setTool(Tool::contour);
        trace.mouseDown(event(95));
        trace.mouseDrag(event(75));
        trace.mouseUp(event(75));
        const auto anchor = trace.xToSample(150);
        auto& edited = state.notes.front();
        expectWithinAbsoluteError(edited.contourOffsetAt(anchor), 2.f, .001f);
        expectEquals(edited.targetMidi, 63.f);
        expectEquals(edited.contourOffsetAt(edited.startSample), 0.f);
        ApexTuneClipState loaded;
        expect(ApexTuneProjectStateCore::fromXmlString(ApexTuneProjectStateCore::toXmlString(state), loaded));
        expect(loaded.notes.size() == 1 && loaded.notes.front().pitchAnchors == edited.pitchAnchors);
        ApexTuneAnalysis analysis;
        analysis.sampleRate = 44100;
        analysis.hopSamples = 256;
        analysis.numSourceSamples = 44100;
        analysis.frames.resize(173);
        for (auto& frame : analysis.frames) { frame.voiced = true; frame.f0Hz = midiToHz(60); }
        trace.setAnalysis(&analysis);
        const auto curve = ApexPitchCurveCore::buildCurve(analysis, state.notes);
        const auto frameIndex = (size_t)(anchor / 256);
        expectWithinAbsoluteError(curve[frameIndex].targetMidi, 65.f, .08f);
        expectWithinAbsoluteError(curve[frameIndex].ratio, std::exp2(5.f/12.f), .012f);

        beginTest("An overlapping consonant leaves the voiced part of a syllable editable");
        auto syllable = edited;
        syllable.sibilantProtected = true; // Old project had marked the whole note.
        auto consonant = edited;
        consonant.startSample = syllable.endSample - 1024;
        std::vector<ApexTuneNote> syllables{syllable, consonant};
        ApexSibilantDetectorCore::markOverlappingNotes(syllables, {{consonant.startSample, consonant.endSample, -18.f}});
        expect(!syllables[0].sibilantProtected);
        expect(syllables[1].sibilantProtected);
        const auto withConsonant = ApexPitchCurveCore::buildCurve(analysis, {syllables[0]});
        expectWithinAbsoluteError(withConsonant[frameIndex].targetMidi, 65.f, .08f);
        ApexSibilantDetectorCore::markOverlappingNotes(syllables, {});
        expect(!syllables[1].sibilantProtected);

        beginTest("A return to unity keeps pitch and formant audio continuous");
        for (const int rate : {44100, 48000, 96000})
        {
            constexpr int hop = 256, size = 140 * hop + 21;
            constexpr float frequency = 181.f;
            ApexTuneAnalysis a;
            a.numSourceSamples = size;
            a.sampleRate = rate;
            a.hopSamples = hop;
            a.frames.assign((size_t)((size + hop - 1) / hop), {frequency, 1.f, true, -12.f});
            std::vector<float> input(size);
            for (int i = 0; i < size; ++i)
                input[(size_t)i] = (float)(.4 * std::sin(juce::MathConstants<double>::twoPi * frequency * i / rate));
            ApexTuneNote left, right;
            left.detectedMidi = right.detectedMidi = hzToMidi(frequency);
            left.targetMidi = left.detectedMidi + .76f;
            right.targetMidi = right.detectedMidi - .6f;
            left.startSample = 12 * hop;
            left.endSample = 62 * hop;
            right.endSample = 126 * hop;
            for (int gap : {1, 16})
            {
                right.startSample = left.endSample + gap * hop;
                for (bool preserve : {false, true})
                {
                    ApexTuneRenderCore::Params params;
                    params.preserveFormants = preserve;
                    const auto out = ApexTuneRenderCore::renderClipMono(input.data(), size, rate, a,
                                                                        {left, right}, {}, params);
                    expect(out.success && out.audio.size() == input.size());
                    if (!out.success || out.audio.size() != input.size()) continue;
                    if (gap == 16)
                        expect(std::equal(input.begin() + 63 * hop, input.begin() + 76 * hop,
                                          out.audio.begin() + 63 * hop));
                    double difference = 0.;
                    for (int i = 20 * hop; i < 50 * hop; ++i)
                        difference += std::abs(out.audio[(size_t)i] - input[(size_t)i]);
                    expect(difference > 100.);
                    for (int boundary : {gap == 1 ? 11 : 61 + gap, 62, 126})
                    {
                        float peakDelta = 0.f;
                        for (int i = (boundary - 1) * hop; i <= (boundary + 1) * hop; ++i)
                            peakDelta = std::max(peakDelta, std::abs(out.audio[(size_t)i] - out.audio[(size_t)i - 1]));
                        expect(peakDelta < .03f, "Unexpected jump at a tuning boundary");
                    }
                }
            }
        }

        beginTest("A false consonant label on a sustained vowel cannot restore the original voice");
        auto sung = note;
        sung.startSample = 0;
        sung.endSample = 44100;
        sung.targetMidi = 72;
        std::vector<float> source(44100);
        for (int i = 0; i < (int)source.size(); ++i)
            source[(size_t)i] = .4f * std::sin(juce::MathConstants<double>::twoPi * midiToHz(60) * i / 44100.);
        std::vector<ApexTuneNote> sungNotes{sung};
        std::vector<ApexSibilantRegion> protectedTail{{36000, 44100, -12.f}};
        ApexSibilantDetectorCore::markOverlappingNotes(sungNotes, protectedTail);
        const auto render = ApexTuneRenderCore::renderClipMono(source.data(), (int)source.size(), 44100.,
                                                                analysis, sungNotes, protectedTail);
        expect(render.success && render.audio.size() == source.size());
        if (render.success && render.audio.size() == source.size())
        {
            int crossings = 0;
            for (int i = 9001; i < 26640; ++i)
                if (render.audio[(size_t)i-1] <= 0.f && render.audio[(size_t)i] > 0.f) ++crossings;
            expect(std::abs(crossings / .4 - midiToHz(72)) < 8.);
            int tailCrossings = 0;
            for (int i = 38001; i <= 42410; ++i)
                if (render.audio[(size_t)i-1] <= 0.f && render.audio[(size_t)i] > 0.f) ++tailCrossings;
            expect(std::abs(tailCrossings * 10. - midiToHz(72)) < 12.);
        }

        beginTest("A pitch-tracker dropout in one sustained note cannot reintroduce its original pitch");
        for (const int rate : {44100, 48000})
        {
            ApexTuneAnalysis take;
            take.sampleRate = rate;
            take.numSourceSamples = rate;
            take.hopSamples = 256;
            constexpr float sourceHz = 240.f;
            take.frames.assign((size_t)((rate + 255) / 256), {sourceHz, 1.f, true, -12.f});
            const int gap = (int)take.frames.size() / 2;
            auto interrupted = take;
            for (int i = gap - 2; i <= gap + 2; ++i) interrupted.frames[(size_t)i] = {};
            std::vector<float> vowel((size_t)rate);
            for (int i = 0; i < rate; ++i)
            {
                const double phase = juce::MathConstants<double>::twoPi * sourceHz * i / rate;
                vowel[(size_t)i] = (float)(.4 * std::sin(phase) + .14 * std::sin(2. * phase));
            }
            ApexTuneNote held;
            held.detectedMidi = hzToMidi(sourceHz);
            held.endSample = rate;
            ApexTuneRenderCore::Params params;
            params.preserveFormants = false;
            for (float shift : {-17.f, 17.f})
            {
                held.targetMidi = held.detectedMidi + shift;
                const auto intact = ApexTuneRenderCore::renderClipMono(vowel.data(), rate, rate, take, {held}, {}, params);
                const auto dropout = ApexTuneRenderCore::renderClipMono(vowel.data(), rate, rate, interrupted, {held}, {}, params);
                expect(intact.success && dropout.success && intact.audio.size() == vowel.size() && dropout.audio.size() == vowel.size());
                if (intact.audio.size() != vowel.size() || dropout.audio.size() != vowel.size()) continue;
                double error = 0., power = 0.;
                for (int i = gap * 256 - rate / 10; i < gap * 256 + rate / 10; ++i)
                {
                    const double delta = dropout.audio[(size_t)i] - intact.audio[(size_t)i];
                    error += delta * delta;
                    power += (double)intact.audio[(size_t)i] * intact.audio[(size_t)i];
                }
                expect(power > 1. && error < 1.e-6 * power);
            }
        }

        beginTest("A voiced glide belongs to its adjacent notes, and a pause stays outside both notes");
        {
            ApexTuneAnalysis glide;
            glide.sampleRate = 48000;
            glide.hopSamples = 256;
            glide.numSourceSamples = 80 * glide.hopSamples;
            for (int i = 0; i < 80; ++i)
            {
                const float midi = i < 30 ? 60.f : i < 38 ? 60.f + (i - 29) * .75f : 67.f;
                glide.frames.push_back({midiToHz(midi), 1.f, true, -12.f});
            }
            const auto joined = ApexNoteSegmentationCore::segment(glide);
            expect(joined.size() == 2);
            if (joined.size() == 2) expect(joined[0].endSample == joined[1].startSample);
            for (int i = 29; i < 40; ++i) glide.frames[(size_t)i] = {};
            const auto separated = ApexNoteSegmentationCore::segment(glide);
            expect(separated.size() == 2);
            if (separated.size() == 2)
            {
                expect(separated[0].endSample <= 29 * glide.hopSamples);
                expect(separated[1].startSample >= 40 * glide.hopSamples);
            }
        }

        beginTest("Dragging a sustained note edits both sides of a rounded pitch boundary");
        {
            ApexTuneAnalysis phrase;
            phrase.sampleRate = 48000;
            phrase.hopSamples = 256;
            phrase.numSourceSamples = 80 * phrase.hopSamples;
            for (int i = 0; i < 80; ++i)
                phrase.frames.push_back({midiToHz(i < 40 ? 49.44f : 49.68f), 1.f, true, -16.f});
            const auto held = ApexNoteSegmentationCore::segment(phrase);
            expect(held.size() == 1);
            if (held.size() == 1)
            {
                auto edited = held;
                edited.front().targetMidi += 17.f;
                const auto control = ApexPitchCurveCore::buildCurve(phrase, edited);
                const float ratio = std::exp2(17.f / 12.f);
                expectWithinAbsoluteError(control[20].ratio, ratio, 1.e-4f);
                expectWithinAbsoluteError(control[60].ratio, ratio, 1.e-4f);
            }
            for (int i = 40; i < 80; ++i) phrase.frames[(size_t)i].energyDb = -28.f;
            expect(ApexNoteSegmentationCore::segment(phrase).size() == 2);
            for (int i = 40; i < 80; ++i) phrase.frames[(size_t)i] = {midiToHz(50.44f), 1.f, true, -16.f};
            expect(ApexNoteSegmentationCore::segment(phrase).size() == 2);
        }

        beginTest("Detected vowel stays transposed before a consonant and through the last partial hop");
        for (const int rate : {44100, 48000})
        {
            constexpr double originalHz = 310.;
            std::vector<float> clip(rate + 13);
            juce::Random noise(17);
            for (int i = 0; i < (int)clip.size(); ++i)
            {
                const double phase = juce::MathConstants<double>::twoPi * originalHz * i / rate;
                clip[(size_t)i] = (i >= rate * .4 && i < rate * .55)
                    ? .2f * (2.f * noise.nextFloat() - 1.f)
                    : (float)(.32 * std::sin(phase) + .12 * std::sin(2. * phase) + .1 * std::sin(3. * phase));
            }
            const auto detected = ApexPitchDetectionCore::analyzeOffline(clip.data(), (int)clip.size(), rate);
            auto segments = ApexNoteSegmentationCore::segment(detected);
            const auto regions = ApexSibilantDetectorCore::detect(detected);
            expectEquals((int)segments.size(), 2);
            expectEquals((int)regions.size(), 1);
            if (segments.size() != 2 || regions.size() != 1) continue;
            expectEquals(segments.back().endSample, (int64_t)clip.size());
            ApexSibilantDetectorCore::markOverlappingNotes(segments, regions);
            for (const float semitones : {7.f, -7.f})
            {
                const double editedHz = originalHz * std::exp2(semitones / 12.);
                for (auto& segment : segments) segment.targetMidi = segment.detectedMidi + semitones;
                const auto result = ApexTuneRenderCore::renderClipMono(clip.data(), (int)clip.size(), rate,
                                                                        detected, segments, regions);
                expect(result.success && result.audio.size() == clip.size());
                if (!result.success || result.audio.size() != clip.size()) continue;
                const int middle = (int)(.47 * rate);
                expect(std::equal(clip.begin() + middle, clip.begin() + middle + 256, result.audio.begin() + middle));
                for (const double startSeconds : {.355, .378, .565, .965})
                {
                    const int start = (int)(startSeconds * rate);
                    const int count = (int)(.021 * rate);
                    const auto amplitude = [&](double hz)
                    {
                        double re = 0., im = 0.;
                        for (int i = 0; i < count; ++i)
                        {
                            const double w = .5 - .5 * std::cos(juce::MathConstants<double>::twoPi * i / (count - 1));
                            const double angle = juce::MathConstants<double>::twoPi * hz * i / rate;
                            const double sample = w * result.audio[(size_t)(start + i)];
                            re += sample * std::cos(angle);
                            im += sample * std::sin(angle);
                        }
                        return 4. * std::hypot(re, im) / count;
                    };
                    const double target = amplitude(editedHz);
                    expect(target > .07);
                    expect(amplitude(originalHz) < .20 * target);
                }
            }
        }

        beginTest("Extreme transposition rejects the original voiced fundamental");
        sungNotes[0].targetMidi = 84;
        const auto raised = ApexTuneRenderCore::renderClipMono(source.data(),(int)source.size(),44100.,
                                                                analysis,sungNotes,protectedTail);
        expect(raised.success && raised.audio.size() == source.size());
        if (raised.success && raised.audio.size() == source.size())
        {
            auto amplitude = [&](double hz)
            {
                double real=0., imag=0.;
                for (int i=0; i<16384; ++i)
                {
                    const double phase=juce::MathConstants<double>::twoPi*i/44100.;
                    const double sample=raised.audio[(size_t)i+10000] * (.5-.5*std::cos(phase*44100./16384));
                    real+=sample*std::cos(phase*hz); imag+=sample*std::sin(phase*hz);
                }
                return std::hypot(real,imag);
            };
            const auto dry = amplitude(midiToHz(60));
            const auto target = amplitude(midiToHz(84));
            expect(target > 1. && dry < .01*target,"Original fundamental must be at least 40 dB below the tuned note.");
        }

        beginTest("Full-wet nearby correction rejects the original voice frequency");
        constexpr int voiceSamples = 88200;
        constexpr double sourceHz = 252.0;
        const double targetHz = midiToHz(60);
        std::vector<float> nearbySource(voiceSamples);
        for (int i = 0; i < voiceSamples; ++i)
            nearbySource[(size_t)i] = .3f * std::sin(juce::MathConstants<double>::twoPi * sourceHz * i / 44100.);
        ApexTuneAnalysis nearbyAnalysis;
        nearbyAnalysis.sampleRate = 44100;
        nearbyAnalysis.hopSamples = 256;
        nearbyAnalysis.numSourceSamples = voiceSamples;
        nearbyAnalysis.frames.resize((voiceSamples + 255) / 256);
        for (auto& frame : nearbyAnalysis.frames) { frame.voiced = true; frame.f0Hz = (float)sourceHz; }
        ApexTuneNote nearbyNote;
        nearbyNote.startSample = 0;
        nearbyNote.endSample = voiceSamples;
        nearbyNote.detectedMidi = hzToMidi((float)sourceHz);
        nearbyNote.targetMidi = 60;
        const auto nearby = ApexTuneRenderCore::renderClipMono(nearbySource.data(), voiceSamples, 44100.,
                                                                nearbyAnalysis, {nearbyNote}, {});
        expect(nearby.success && nearby.audio.size() == nearbySource.size());
        if (nearby.success && nearby.audio.size() == nearbySource.size())
        {
            auto tone = [&](double hz)
            {
                double real = 0., imag = 0., weight = 0.;
                const int start = 22050, count = voiceSamples - start;
                for (int i = 0; i < count; ++i)
                {
                    const double window = .5 - .5 * std::cos(juce::MathConstants<double>::twoPi * i / (count - 1));
                    const double phase = juce::MathConstants<double>::twoPi * hz * (start + i) / 44100.;
                    const double sample = nearby.audio[(size_t)(start + i)] * window;
                    real += sample * std::cos(phase);
                    imag += sample * std::sin(phase);
                    weight += window;
                }
                return 2. * std::hypot(real, imag) / weight;
            };
            const double sourceLevel = tone(sourceHz), targetLevel = tone(targetHz);
            expect(targetLevel > .1 && sourceLevel < .25 * targetLevel,
                "Nearby correction must retain the tuned voice without an audible original fundamental");
        }

        beginTest("Whole-phrase edits retain one pitch through three missing note regions");
        for (const int rate : {44100, 48000, 192000})
        {
            constexpr float hz = 219.f;
            ApexTuneAnalysis phrase;
            phrase.sampleRate = rate;
            phrase.hopSamples = 256;
            phrase.numSourceSamples = rate;
            phrase.frames.assign((size_t)((rate + 255) / 256), {hz, 1.f, true, -12.f});
            std::vector<float> recording((size_t)rate);
            for (int i = 0; i < rate; ++i)
                recording[(size_t)i] = .35f * (float)std::sin(juce::MathConstants<double>::twoPi * hz * i / rate);

            std::vector<ApexTuneNote> notes(4);
            std::vector<ApexSibilantRegion> falseConsonants;
            for (int i = 0; i < 4; ++i)
            {
                auto& n = notes[(size_t)i];
                n.detectedMidi = n.targetMidi = hzToMidi(hz);
                n.startSample = i * rate / 4;
                n.endSample = (i + 1) * rate / 4 - (i < 3 ? rate / 12 : 0);
                if (i == 3) continue;
                const int end = (i + 1) * rate / 4;
                falseConsonants.push_back({n.endSample, end, -12.f});
                for (int j = (int)n.endSample / 256; j < end / 256; ++j)
                    phrase.frames[(size_t)j] = {};
            }
            const auto identity = ApexTuneRenderCore::renderClipMono(recording.data(), rate, rate, phrase, notes, falseConsonants);
            expect(identity.success && identity.audio == recording);
            for (float shift : {-17.f, 17.f})
            {
                for (auto& n : notes) n.targetMidi = n.detectedMidi + shift;
                const auto edited = ApexTuneRenderCore::renderClipMono(recording.data(), rate, rate, phrase, notes, falseConsonants);
                expect(edited.success && edited.audio.size() == recording.size());
                if (!edited.success || edited.audio.size() != recording.size()) continue;
                for (const auto& gap : falseConsonants)
                {
                    const int start = (int)gap.startSample + rate / 60;
                    const int length = rate / 20;
                    const auto level = [&](double frequency) {
                        double re = 0, im = 0;
                        for (int i = 0; i < length; ++i)
                        {
                            const double angle = juce::MathConstants<double>::twoPi * i;
                            const double sample = edited.audio[(size_t)(start+i)] * (.5 - .5 * std::cos(angle / length));
                            re += sample * std::cos(angle * frequency / rate);
                            im += sample * std::sin(angle * frequency / rate);
                        }
                        return 4. * std::hypot(re, im) / length;
                    };
                    const auto wet = level(hz * std::exp2(shift / 12.f));
                    expect(wet > .07 && level(hz) < .035 * wet);
                }
            }
        }

        beginTest("Paint places the edited contour on its new pitch row");
        juce::Image canvas(juce::Image::ARGB, 500, 250+ruler, true);
        { juce::Graphics g(canvas); trace.paint(g); }
        auto traceNear = [&](int y)
        {
            for (int row = y-2; row <= y+2; ++row)
            {
                const auto pixel = canvas.getPixelAt(150,row);
                if (pixel.getGreen() > 180 && pixel.getBlue() > 165 && pixel.getGreen() > pixel.getRed()+25) return true;
            }
            return false;
        };
        expect(traceNear(juce::roundToInt(trace.midiToY(65))));
        expect(!traceNear(juce::roundToInt(trace.midiToY(60))));

        beginTest("Box select and two-axis pan preserve the edited pitch");
        trace.setTool(Tool::select);
        trace.mouseDown(event(110));
        auto corner = event(80).withNewPosition(juce::Point<float>{200,80.f+ruler});
        trace.mouseDrag(corner);
        trace.mouseUp(corner);
        expect(trace.isNoteSelected(0));
        trace.zoomTime(.5f);
        const auto beforePan = trace.viewStartFrac_;
        trace.setTool(Tool::pan);
        trace.mouseDown(event(125));
        trace.mouseDrag(event(175).withNewPosition(juce::Point<float>{100,175.f+ruler}));
        trace.mouseUp(event(175));
        expect(trace.lowMidi_ > 48 && trace.viewStartFrac_ > beforePan);
        expectEquals(edited.targetMidi, 63.f);
        trace.setAnalysis(nullptr);

        beginTest("Ruler taps seek, ruler drags loop and box selection preserves the editing tool");
        trace.setTool(Tool::drift);
        trace.setBoxSelection(true);
        trace.selectAllNotes();
        trace.setBoxSelection(false);
        expect(trace.tool_ == Tool::drift && trace.hasSelectedNotes());
        int64_t sought = -1;
        std::pair<int64_t,int64_t> loop;
        trace.onSeek = [&](int64_t at) { sought = at; };
        trace.onLoop = [&](auto range) { loop = range; trace.setTransportLoop(range); };
        auto rulerEvent = [&](float x, float start)
        {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {x,12},
                juce::ModifierKeys::leftButtonModifier, 1,0,0,0,0,&trace,&trace,
                juce::Time(),{start,12},juce::Time(),1,x!=start);
        };
        trace.mouseDown(rulerEvent(200,200)); trace.mouseUp(rulerEvent(200,200));
        expectEquals(sought,trace.xToSample(200));
        trace.mouseDown(rulerEvent(310,310)); trace.mouseDrag(rulerEvent(70,310)); trace.mouseUp(rulerEvent(70,310));
        expectEquals(loop.first,trace.xToSample(70)); expectEquals(loop.second,trace.xToSample(310));
        expectEquals(sought,trace.xToSample(200));
        trace.toggleLoop(); expect(loop.first == loop.second);
        expect(trace.tool_ == Tool::drift && trace.hasSelectedNotes());
        TuneTimeline map{88200, 96000, 3000, 51000, .5, false};
        for (bool reversed : {false,true})
        {
            map.reverse = reversed;
            for (int64_t offset : {0,12000,40000,95998})
                expectEquals(map.toProject(map.toSource(map.projectStart+offset)),map.projectStart+offset);
            expectEquals(map.toProject(map.toSource(map.projectStart+map.length,true),true),map.projectStart+map.length);
        }

        beginTest("Notes bubble keeps its default then remembers a drag and clamps to phone bounds");
        DAW::ProjectManager project;
        DAW::SongwriterNotepad notes(project);
        // The same Notes editor writes into the real project on desktop too.
        juce::TextEditor* notesEditor = nullptr;
        for (auto* child : notes.getChildren())
            if (child->getName() == "NotesText") notesEditor = dynamic_cast<juce::TextEditor*>(child);
        expect(notesEditor != nullptr);
        if (notesEditor != nullptr)
        {
            notesEditor->setText("Desktop lyrics and session notes", false);
            notesEditor->onTextChange();
            expectEquals(project.getLyrics(), juce::String("Desktop lyrics and session notes"));
            expect(project.isDirty());
        }
        juce::Component phone;
        phone.setSize(390, 720);
        phone.addAndMakeVisible(notes);
        notes.setPhonePresentation(true);
        juce::TextButton *minimise = nullptr, *bubble = nullptr;
        for (auto* child : notes.getChildren())
            if (auto* button = dynamic_cast<juce::TextButton*>(child))
            {
                if (button->getName() == "NotesMinimize") minimise = button;
                if (button->getButtonText() == "Notes") bubble = button;
            }
        expect(minimise && bubble);
        if (minimise && bubble)
        {
            minimise->onClick();
            expect(notes.isPhoneBubble() && phone.getLocalBounds().contains(notes.getBounds()));
            expect(notes.getWidth() >= 44 && notes.getHeight() >= 44);
            expect(notes.getY() > phone.getHeight() / 2, "default Notes bubble leaves the header clear");
            auto pointer = [&](juce::Point<float> at)
            {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at,
                    juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, bubble, bubble,
                    juce::Time(), {20,20}, juce::Time(), 1, at.x != 20);
            };
            juce::Component& bubbleSurface = *bubble;
            bubbleSurface.mouseDown(pointer({20,20}));
            bubbleSurface.mouseDrag(pointer({640,890}));
            bubbleSurface.mouseUp(pointer({20,20}));
            const auto moved = notes.getBounds();
            expect(notes.isPhoneBubble() && phone.getLocalBounds().contains(moved));
            expect(moved.getBottomRight() == phone.getLocalBounds().getBottomRight());
            bubble->onClick();
            expect(!notes.isPhoneBubble() && notes.getBounds() == phone.getLocalBounds());
            minimise->onClick();
            expect(notes.getBounds() == moved);
        }

        beginTest("Project scale and current note colours agree with Snap in all 24 project keys");
        {
            juce::String root,mode;
            for (int k=0;k<24;++k)
            {
                expect(ApexScaleSnapCore::parseProjectKey(DAW::projectKeyName(k),root,mode));
                expectEquals(ApexScaleSnapCore::pitchClassFromRoot(root),k%12);
                expectEquals(mode,juce::String(k<12?"Major":"Minor"));
                const auto mask=ApexScaleSnapCore::scaleMask(root,mode);
                for (int midi=0;midi<128;++midi)
                    expect(ApexScaleSnapCore::contains(mask,midi)==
                           (ApexScaleSnapCore::snapToScale((float)midi,root,mode)==(float)midi));
            }
            expect(ApexScaleSnapCore::parseProjectKey("Ab Minor",root,mode));
            expect(ApexScaleSnapCore::scaleMask(root,mode)==ApexScaleSnapCore::scaleMask("G#","Minor"));
            expect(!ApexScaleSnapCore::parseProjectKey("Scale",root,mode));
            expectEquals(mode,juce::String("Chromatic"));
            expect(ApexScaleSnapCore::scaleMask(root,mode)==0xfffu);
            expect(Col::VocalTune::noteFill(true)!=Col::VocalTune::noteFill(false));
        }
        beginTest("Scale override, relink and save preserve targets, audio and version");
        {
            ApexTuneClipState take;
            take.notes={note}; take.useOriginalAudio=true; take.renderVersion=12;
            ApexTuneEditorComponent edit;
            edit.setClipState(&take);
            edit.setProjectKey("G# Min");
            ApexTuneToolBarComponent* bar=nullptr;
            ApexTunePitchTraceComponent* grid=nullptr;
            for (auto* child:edit.getChildren())
            {
                if (auto* b=dynamic_cast<ApexTuneToolBarComponent*>(child)) bar=b;
                if (auto* g=dynamic_cast<ApexTunePitchTraceComponent*>(child)) grid=g;
            }
            expect(bar && grid);
            if (bar && grid)
            {
                expect(take.followProjectScale && take.scaleRoot=="G#" && take.scaleType=="Minor");
                expect(grid->isInScale(68) && !grid->isInScale(69));
                auto pitch=note;
                pitch.detectedMidi=68.3f; pitch.targetMidi=68.f;
                pitch.correctionAmount=0.f;
                expect(grid->readingFor(pitch).offset() && grid->readingFor(pitch).cents==30);
                pitch.correctionAmount=.5f;
                expect(grid->readingFor(pitch).offset() && grid->readingFor(pitch).cents==15);
                pitch.correctionAmount=1.f;
                expect(!grid->readingFor(pitch).offset() && grid->readingFor(pitch).inScale);
                pitch.targetMidi=67.86f;
                expect(!grid->readingFor(pitch).offset());
                pitch.targetMidi=67.85f;
                expect(grid->readingFor(pitch).offset() && grid->readingFor(pitch).cents==-15);
                pitch.targetMidi=69.25f;
                expect(!grid->readingFor(pitch).offset() && !grid->readingFor(pitch).inScale);
                expect(Col::VocalTune::noteFill(true,true)!=Col::VocalTune::noteFill(true));
                expect(Col::VocalTune::noteFill(true,true)!=Col::VocalTune::noteFill(false));
                bar->onScaleChanged("D","Dorian");
                edit.setProjectKey("F Maj");
                expect(!take.followProjectScale && take.scaleRoot=="D" && take.scaleType=="Dorian");
                ApexTuneClipState restored;
                expect(ApexTuneProjectStateCore::fromXmlString(ApexTuneProjectStateCore::toXmlString(take),restored));
                expect(!restored.followProjectScale && restored.scaleType=="Dorian");
                bar->onFollowProject();
                expect(take.followProjectScale && take.scaleRoot=="F" && take.scaleType=="Major");
                expect(take.notes[0].targetMidi==note.targetMidi && take.renderVersion==12 && take.useOriginalAudio);
                const auto command=juce::ModifierKeys::ctrlModifier;
                expect(edit.keyPressed(juce::KeyPress('Z',command,'z')));
                expect(!take.followProjectScale && take.scaleType=="Dorian" && take.renderVersion==12);
                expect(edit.keyPressed(juce::KeyPress('Z',command,'z')));
                expect(take.followProjectScale && take.scaleRoot=="F" && take.scaleType=="Major");
                expect(edit.keyPressed(juce::KeyPress('Y',command,'y')));
                expect(!take.followProjectScale && take.scaleType=="Dorian");
                expect(edit.keyPressed(juce::KeyPress('Y',command,'y')));
                expect(take.followProjectScale && take.scaleRoot=="F" && take.renderVersion==12);
                auto old=ApexTuneProjectStateCore::toValueTree(take);
                old.removeProperty("followProjectScale",nullptr);
                expect(ApexTuneProjectStateCore::fromValueTree(old,restored) && !restored.followProjectScale);
                old.setProperty("scaleRoot","C",nullptr); old.setProperty("scaleType","Chromatic",nullptr);
                expect(ApexTuneProjectStateCore::fromValueTree(old,restored) && restored.followProjectScale);
            }
        }

        beginTest("Transposed scales keep MIDI edge notes inside the valid range");
        for (auto root : {"C", "F#", "Bb"})
            for (auto scale : {"Minor", "MajorPentatonic", "Blues", "Locrian"})
                for (float pitch : {0.f, 1.f, 126.f, 127.f})
                {
                    const auto target = (int)ApexScaleSnapCore::snapToScale(pitch, root, scale);
                    const auto degrees = ApexScaleSnapCore::degreesForScale(scale);
                    const auto pc = (target + 12 - ApexScaleSnapCore::pitchClassFromRoot(root)) % 12;
                    expect(target >= 0 && target <= 127 && std::find(degrees.begin(), degrees.end(), pc) != degrees.end());
                }

        beginTest("Preview plays only the recorded segment at the destination pitch and device rate");
        for (int i = (int)note.startSample; i < note.endSample; ++i)
            (*audio)[(size_t)i] = .3f * (float)std::sin(juce::MathConstants<double>::twoPi * 220 * i / 44100.);
        note.targetMidi = note.detectedMidi + 12;
        for (int rate : {44100, 48000})
        {
            ApexTuneAudition audition;
            juce::AudioBuffer<float> output(2, rate + 4);
            output.clear();
            audition.play(audio, 44100, note, true);
            audition.mix({&output, 2, rate}, rate);
            int crossings = 0;
            for (int i = 3; i < rate; ++i)
                if (output.getSample(0, i - 1) < 0 && output.getSample(0, i) >= 0) ++crossings;
            // 400 ms at 220 Hz played an octave up lasts 200 ms at 440 Hz.
            expect(std::abs(crossings - 88) <= 1);
            expect(output.getMagnitude(1, rate / 10, rate / 20) > .25f);
            expectEquals(output.getMagnitude(0, rate / 4, rate / 2), 0.f);
            expectEquals(output.getSample(0, 1), 0.f);
            audition.play(audio, 44100, note, true);
            for (int i=0; i<rate; ++i) output.setSample(0,i,.4f);
            audition.mix({&output,0,64}, rate);
            expectEquals(output.getSample(0,0),0.f); // isolated preview replaces the monitored signal
            output.setSample(0,0,.4f);
            audition.mix({&output,0,64},rate,true);
            expectEquals(output.getSample(0,0),.4f); // live transport owns its original mix
            audition.mix({&output,0,64},rate,false);
            expectEquals(output.getSample(0,0),.4f); // stopping cannot revive an old preview
            audition.stop(audio);
            output.clear();
            audition.mix({&output, 0, rate}, rate);
            expectEquals(output.getMagnitude(0, 0, rate), 0.f);
        }
        beginTest("Reopen a track with a later take and keep the edited intro and its project position");
        {
            struct Adapter final : IApexTuneEngineAdapter
            {
                std::unique_ptr<juce::Component> host;
                std::vector<std::function<void()>> workers,messages;
                int errors=0, loads=0;
                std::function<void(bool)> confirm;
                void confirmClipReplacement(juce::Component&, const juce::String&,
                                            std::function<void(bool)> done) override
                {
                    confirm = std::move(done);
                }
                double introHz=220.;
                ApexTuneAudioPayload loadClipMonoAudio(const juce::String& id) override
                {
                    ++loads;
                    ApexTuneAudioPayload p;
                    p.sampleRate=48000;
                    p.samples.resize(24000);
                    for (size_t i=0;i<p.samples.size();++i)
                        p.samples[i]=.25f*(float)std::sin(i*(id=="intro" ? introHz : 330.)*juce::MathConstants<double>::twoPi/48000.);
                    return p;
                }
                TuneTimeline timeline(const juce::String& id,double,int64_t n) const override
                { return {id=="intro" ? 0 : 1440000,n,0,n,1.,false}; }
                void scheduleBackgroundJob(std::function<void()> j) override { workers.push_back(std::move(j)); }
                void postToMessageThread(std::function<void()> j) override { messages.push_back(std::move(j)); }
                void showEditorWindow(std::unique_ptr<juce::Component> c,const juce::String&) override { host=std::move(c); }
                void closeProjectEditors() override { host.reset(); }
                void markProjectDirty() override {}
                void showError(const juce::String&,const juce::String&) override { ++errors; }
                void drain() { for(auto& j:workers) j(); workers.clear(); for(auto& j:messages) j(); messages.clear(); }
            } adapter;
            ApexTuneIntegrationCore engine(adapter);
            ApexTuneIntegrationCore::EditSnapshot replacement;
            engine.onReplaceClip = [&](auto snapshot, auto&) { replacement = std::move(snapshot); };
            const TuneTrackClip intro{"intro","Intro",0,.5}, outro{"outro","Outro",30,.5};
            ApexTuneClipState prior;
            prior.analyzed=true; prior.notes={note}; prior.notes[0].targetMidi=74;
            engine.setProjectKey("G# Min");
            engine.restoreClipState("intro",prior);
            engine.openEditorForTrack("track",{intro},"intro"); adapter.drain();
            auto* firstView=dynamic_cast<ApexTuneTrackView*>(adapter.host.get());
            std::shared_ptr<const ApexTuneAnalysis> originalAnalysis;
            std::shared_ptr<const std::vector<ApexSibilantRegion>> originalConsonants;
            if (firstView && !firstView->slots.empty() && firstView->slots[0].session)
            {
                originalAnalysis=firstView->slots[0].session->getAnalysisPtr();
                originalConsonants=firstView->slots[0].session->getSibilantsPtr();
            }
            expect(originalAnalysis && originalConsonants);
            expect(engine.getClipState("intro") && engine.getClipState("intro")->scaleRoot=="G#");
            engine.setProjectKey("Eb Maj");
            expect(engine.getClipState("intro") && engine.getClipState("intro")->scaleType=="Major"
                   && engine.getClipState("intro")->scaleRoot=="Eb" && adapter.workers.empty());
            adapter.host.reset();
            engine.openEditorForTrack("track",{outro,intro},"intro");
            // Close during scanning, immediately reopen, then deliver both batches.
            adapter.host.reset();
            engine.openEditorForTrack("track",{outro,intro},"intro"); adapter.drain();
            auto* view=dynamic_cast<ApexTuneTrackView*>(adapter.host.get());
            expect(view!=nullptr && engine.installedClips().size()==2 && adapter.errors==0);
            expectEquals(adapter.loads,3); // First intro, then two live requests. Discard the retired pair.
            expect(engine.getClipState("intro") && engine.getClipState("intro")->notes[0].targetMidi==74.f);
            expect(engine.getClipState("outro") && !engine.getClipState("outro")->notes.empty());
            if (view)
            {
                view->setSize(640,320);
                view->focusClip("outro");
                expect(view->viewport.getViewPositionX()>0 && view->active==1);
                expectEquals(view->slots[1].sourceMap.projectStart,(int64_t)1440000);
                expect(view->slots[1].session && view->slots[1].session->getEditor().isVisible());
                view->focusClip("intro");
                expectEquals(view->viewport.getViewPositionX(),0);
            }
            beginTest("Per-take power isolates Track, Clip Properties, original audio and cached edits");
            if (view && view->slots.size()==2 && view->slots[1].session)
            {
                auto& s=*view->slots[1].session;
                view->togglePower(1);
                expect(view->active==0 && s.getState().bypassed && !engine.isBypassedForClip("intro"));
                view->focusClip("outro");
                view->power.onClick();
                expect(s.getState().trackPower());
                ApexTuneToolBarComponent* controls=nullptr;
                for (auto* c:s.getEditor().getChildren())
                    if (auto* b=dynamic_cast<ApexTuneToolBarComponent*>(c)) controls=b;
                expect(controls!=nullptr);
                if (controls && !s.getState().notes.empty())
                {
                    controls->onScaleChanged("C","Minor");
                    const float original=s.getState().notes.front().targetMidi;
                    engine.openClipPropertiesTune("outro");
                    expect(engine.localTuneStatus("outro")==1 && !s.getState().trackPower());
                    expect(engine.trackTuneClips(true).contains("outro") && !engine.trackTuneClips(false).contains("outro"));
                    expect(s.getState().followProjectScale && s.getState().scaleRoot=="Eb");
                    controls->onScaleChanged("D","Major");
                    auto& local=s.getMutableState();
                    local.notes.front().targetMidi=original+1;
                    local.useOriginalAudio=false;
                    ++local.renderVersion;
                    s.onStateModified(s);
                    beginTest("Cancel is inert and Replace waits for the latest edit on the active take");
                    juce::TextButton* replace = nullptr;
                    for (auto size : {juce::Point<int>{336,136}, {390,136}, {540,88}, {960,102}})
                    {
                        controls->setSize(size.x, size.y);
                        for (auto* item : controls->getChildren())
                        {
                            auto* button = dynamic_cast<juce::TextButton*>(item);
                            if (button && button->getButtonText().startsWith("Replace")) replace = button;
                        }
                        expect(replace && replace->isVisible() && replace->getWidth() >= 44);
                        if (!replace) break;
                        expect(controls->getLocalBounds().contains(replace->getBounds()));
                        expect(!controls->zoomArea().intersects(replace->getBounds()));
                        for (auto* item : controls->getChildren())
                            if (item != replace && item->isVisible())
                                expect(!item->getBounds().intersects(replace->getBounds()));
                    }
                    if (replace && replace->onClick)
                    {
                        replace->onClick();
                        expect(bool(adapter.confirm));
                        if (adapter.confirm) adapter.confirm(false);
                        expect(!replacement.render.valid() && adapter.workers.empty());
                        replace->onClick();
                        if (adapter.confirm) adapter.confirm(true);
                        expect(!replacement.render.valid() && !adapter.workers.empty());
                    }
                    adapter.drain();
                    auto pcm=engine.getTunedAudioForClip("outro");
                    expect(pcm && !pcm->empty());
                    expect(replacement.render.audio == pcm && replacement.state.clipId == "outro"
                        && replacement.state.clipLocal && replacement.cachedRenderVersion == local.renderVersion);
                    ApexTuneClipState restored;
                    expect(ApexTuneProjectStateCore::fromXmlString(ApexTuneProjectStateCore::toXmlString(s.getState()),restored));
                    expect(restored.clipLocal && restored.scaleRoot=="D" && restored.alternate
                           && restored.alternate->scaleRoot=="C" && !restored.alternate->alternate);
                    view->power.onClick();
                    expect(s.getState().trackPower() && s.getState().scaleRoot=="C" && engine.localTuneStatus("outro")==0);
                    expect(!engine.getTunedAudioForClip("outro") && s.getState().notes.front().targetMidi==original);
                    view->power.onClick();
                    expect(s.getState().clipLocal && s.getState().scaleRoot=="D" && s.getState().notes.front().targetMidi==original+1);
                    expect(engine.getTunedAudioForClip("outro")==pcm && adapter.workers.empty());
                    engine.removeTuneSource("outro",true);
                    expect(engine.localTuneStatus("outro")==-1 && s.getState().trackPower() && s.getState().scaleRoot=="C");
                    expect(!s.getState().alternate && !engine.getTunedAudioForClip("outro"));
                }
                view->focusClip("intro");
            }
            else expect(false);
            const TuneTrackClip overdub{"overdub","Overdub",60,.5};
            engine.openEditorForTrack("track",{overdub,intro,outro},"overdub"); adapter.drain();
            view=dynamic_cast<ApexTuneTrackView*>(adapter.host.get());
            expect(view && view->slots.size()==3 && view->active==2);
            expect(engine.getClipState("overdub") && engine.getClipState("intro")->notes[0].targetMidi==74.f);
            if (view && !view->slots.empty() && view->slots[0].session)
            {
                expect(view->slots[0].session->getAnalysisPtr()==originalAnalysis);
                expect(view->slots[0].session->getSibilantsPtr()==originalConsonants);
            }
            else expect(false);
            adapter.host.reset();

            // An in-memory source can change without changing its file, rate or size.
            adapter.introHz=440.;
            engine.openEditorForTrack("track",{intro},"intro"); adapter.drain();
            view=dynamic_cast<ApexTuneTrackView*>(adapter.host.get());
            if (view && !view->slots.empty() && view->slots[0].session)
            {
                auto& session=*view->slots[0].session;
                expect(session.getAnalysisPtr()!=originalAnalysis);
                const auto& frames=session.getAnalysis().frames;
                expect(!frames.empty() && frames[frames.size()/2].f0Hz>400.f);
                expect(!session.getState().notes.empty() && session.getState().notes[0].targetMidi==74.f);
            }
            else expect(false);
            adapter.host.reset();
            engine.openEditorForClip("outro"); adapter.drain();
            expect(adapter.host && dynamic_cast<ApexTuneTrackView*>(adapter.host.get())==nullptr);
            engine.clearProject();
            expect(!adapter.host && !engine.hasEditingState("intro") && !engine.hasEditingState("outro"));
            engine.openEditorForTrack("track",{intro},"intro");
            engine.clearProject();
            adapter.drain();
            expect(!adapter.host && !engine.hasEditingState("intro"));
            engine.openEditorForTrack("track",{intro},"intro");
            adapter.drain();
            expect(adapter.host && engine.hasEditingState("intro"));
            engine.clearProject();
        }

        beginTest("One track piano roll spans intro, silence and reversed trimmed outro, with independent edits");
        {
            constexpr int rate=8000;
            const TuneTrackClip intro{"intro","Intro",0,8}, outro{"outro","Outro",108.4,9.5};
            ApexTuneTrackView view({intro,outro},"intro");
            view.setSize(1000,480); view.setVisible(true);
            auto makeTake=[&](const TuneTrackClip& take, float midi,int64_t start,int64_t end) {
                ApexTuneClipState clip; ApexTuneNote n;
                n.startSample=start; n.endSample=end; n.voiced=true; n.detectedMidi=n.targetMidi=midi;
                clip.notes={n};
                return std::make_unique<ApexTuneSessionCore>(take.id,juce::File{},std::vector<float>(rate*14),rate,
                    ApexTuneAnalysis{},std::vector<ApexSibilantRegion>{},clip);
            };
            view.received(1,makeTake(outro,65,rate*4,rate*8),
                          {867200,76000,rate*2,rate*11+rate/2,1.,true});
            view.received(0,makeTake(intro,60,rate,rate*6),{0,64000,0,64000,1.,false});
            auto* a=view.current(); auto* b=view.traceAt(1);
            beginTest("Clips disclosure gives all overview height to the roll without changing the editor or power");
            auto& editorA=view.slots[0].session->getEditor();
            juce::TextButton* panelButton=nullptr;
            for (auto* child:editorA.getChildren())
                if (auto* btt=dynamic_cast<juce::TextButton*>(child))
                    if (btt->getButtonText()=="Controls") panelButton=btt;
            expect(panelButton!=nullptr);
            if (panelButton) panelButton->onClick();
            a->selectSingleNote(0);
            a->zoomTime(.8f);
            const auto leftBefore=a->viewStartFrac_,rightBefore=a->viewEndFrac_;
            const int lowBefore=a->lowMidi_,highBefore=a->highMidi_;
            for (const auto size : {juce::Point<int>{360,740},{580,300},{800,414},{1366,768}})
            {
                view.setSize(size.x,size.y);
                const auto full=a->getBounds();
                const int headerHeight=editorA.getY();
                expect(view.fold.isEnabled() && view.fold.isVisible() && view.power.isVisible());
                expect(!view.fold.getBounds().intersects(view.power.getBounds()));
                expect(view.fold.getWidth()>=42 && view.fold.getHeight()>=42);
                view.viewport.setViewPosition(95,0);
                const auto scroll=view.viewport.getViewPosition();
                view.fold.onClick();
                expect(view.collapsed && view.fold.getToggleState() && !view.viewport.isVisible() && !view.power.isVisible());
                expect(view.getComponentAt(view.fold.getBounds().getCentre())==&view.fold);
                expect(editorA.getY()==0 && a->getHeight()==full.getHeight()+headerHeight && a->getWidth()==full.getWidth());
                expect(a->getSelectedNoteIndex()==0 && a->lowMidi_==lowBefore && a->highMidi_==highBefore);
                expect(a->viewStartFrac_==leftBefore && a->viewEndFrac_==rightBefore && view.active==0);
                for (auto* c:editorA.getChildren())
                {
                    if (!c->isVisible()) continue;
                    if (auto* bar=dynamic_cast<ApexTuneToolBarComponent*>(c))
                    {
                        expect(bar->getHeight()==(size.x<540?136:size.x<880?88:94));
                        int sliders=0;
                        for (auto* part:bar->getChildren())
                            if (auto* f=dynamic_cast<juce::Slider*>(part))
                            {
                                ++sliders;
                                expect(f->getHeight()>=44 && f->getSliderStyle()==juce::Slider::LinearHorizontal);
                                expect(bar->getLocalBounds().contains(f->getBounds()));
                            }
                        expectEquals(sliders,5);
                    }
                    if (dynamic_cast<juce::Button*>(c))
                        expect(!view.fold.getBounds().intersects(c->getBounds()) && editorA.getLocalBounds().contains(c->getBounds()));
                }
                expect(!editorA.isBypassed() && panelButton && panelButton->getToggleState());
                view.fold.onClick();
                expect(!view.collapsed && view.viewport.isVisible() && view.power.isVisible());
                expect(view.viewport.getViewPosition()==scroll && a->getBounds()==full);
            }
            view.fold.onClick();
            view.focusClip("outro");
            expect(view.active==1 && view.collapsed && !view.viewport.isVisible());
            view.focusClip("intro");
            view.fold.onClick();
            if (panelButton) panelButton->onClick();
            a->clearSelectedNotes();
            a->viewStartFrac_=0; a->viewEndFrac_=1;
            view.setSize(1000,480);
            view.fitTrackPitch();
            beginTest("Combined roll supports take gestures after restoring the overview");
            const auto bitmap=a->createComponentSnapshot(a->getLocalBounds());
            const auto introPoint=juce::Point<float>{a->sampleToX(rate*3),a->midiToY(60)};
            const auto outroPoint=juce::Point<float>{b->sampleToX(rate*6),b->midiToY(65)};
            expectWithinAbsoluteError(outroPoint.x,(float)((108.4+5.5)/117.9*a->getWidth()),.1f);
            expectEquals((int)b->xToSample(outroPoint.x),rate*6);
            const auto gap=bitmap.getPixelAt(a->getWidth()/2,(int)outroPoint.y);
            expect(bitmap.getPixelAt((int)introPoint.x,(int)introPoint.y)!=gap);
            expect(bitmap.getPixelAt((int)outroPoint.x,(int)outroPoint.y)!=gap);
            expect(!a->insideTake(a->getWidth()/2.f) && !b->insideTake(a->getWidth()/2.f));
            const auto start=view.getLocalPoint(a,outroPoint);
            expect(view.getComponentAt(start.toInt())==&view);
            auto eventAt=[&](juce::Point<float> at,juce::Point<float> down) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),at,
                    juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&view,&view,
                    juce::Time(),down,juce::Time(),1,at!=down);
            };
            int toggles=0;
            view.onTrackPower=[&](const juce::String& id){ if(id=="outro") ++toggles; };
            const auto icon=view.powerArea(view.slots[1]).getCentre().toFloat();
            view.strip.mouseUp(eventAt(icon,icon));
            view.strip.mouseUp(eventAt(icon.translated(12,0),icon));
            expect(toggles==1 && view.active==0);
            view.mouseDown(eventAt(start,start)); view.mouseDrag(eventAt(start.translated(0,-24),start));
            view.mouseUp(eventAt(start.translated(0,-24),start));
            expect(view.active==1 && b->viewStartFrac_==0 && b->viewEndFrac_==1);
            expect(view.slots[1].session->getState().notes[0].targetMidi>65);
            expectEquals(view.slots[0].session->getState().notes[0].targetMidi,60.f);
            view.focusClip("outro");
            expect(b->viewStartFrac_>.90f && b->insideTake(b->getWidth()*.5f));
            const auto thumb=view.getLocalPoint(b,b->getScrollbarThumbBounds().getCentre());
            const auto middle=thumb.translated(-b->getWidth()*.46f,0);
            view.mouseDown(eventAt(thumb,thumb)); view.mouseDrag(eventAt(middle,thumb)); view.mouseUp(eventAt(middle,thumb));
            const auto gapTime=b->rulerSampleAt(b->getWidth()*.5f);
            expect(gapTime>rate*45 && gapTime<rate*85 && !b->insideTake(b->getWidth()*.5f));
            int64_t seek=-1; b->onSeek=[&](int64_t t){ seek=t; };
            const auto rulerPoint=view.getLocalPoint(b,juce::Point<float>(b->getWidth()*.5f,5.f));
            view.mouseDown(eventAt(rulerPoint,rulerPoint)); view.mouseUp(eventAt(rulerPoint,rulerPoint));
            expectEquals(seek,gapTime);
            view.focusClip("intro"); expect(a->insideTake(a->getWidth()*.5f));
            expectEquals(view.slots[1].session->getState().notes[0].startSample,(int64_t)rate*4);
        }

        beginTest("A note held at each piano-roll edge keeps moving and stays within the source");
        for (const auto edge : {juce::Point<float>{0,130},{500,130},{250,(float)ruler},{250,273}})
        {
            ApexTunePitchTraceComponent t; ApexTuneClipState take;
            auto n=note; n.startSample=18000; n.endSample=24000; n.targetMidi=60; take.notes={n};
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72); t.viewStartFrac_=.25f; t.viewEndFrac_=.75f; t.setTool(Tool::pitch);
            const juce::Point<float> start{t.sampleToX(21000),t.midiToY(60)};
            auto at=[&](juce::Point<float> p) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),p,
                    juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&t,&t,juce::Time(),start,juce::Time(),1,p!=start);
            };
            t.beginPointerEdit(at(start),true);
            for (int tick=0;tick<3;++tick) { t.lastEdgeStep_=0; t.dragPointerEdit(at(edge),true); }
            if (edge.x==0) expect(t.viewStartFrac_<.22f && take.notes[0].startSample<n.startSample);
            if (edge.x==500) expect(t.viewStartFrac_>.28f && take.notes[0].startSample>n.startSample);
            if (edge.y==ruler) expect(t.lowMidi_>49 && take.notes[0].targetMidi>72);
            if (edge.y==273) expect(t.lowMidi_<47 && take.notes[0].targetMidi<48);
            t.endPointerEdit(at(edge),true);
        }

        beginTest("Touch can acquire short notes and exact hits win over the neighbouring touch margin");
        {
            ApexTuneClipState take;
            ApexTuneNote a, b;
            a.startSample=10000; a.endSample=10400;
            b.startSample=10600; b.endSample=11100;
            a.targetMidi=b.targetMidi=60;
            take.notes={a,b};
            ApexTunePitchTraceComponent t;
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72);
            const float y=t.midiToY(60);
            expectEquals(t.findNoteAt({t.sampleToX(9920),y+7},true),0);
            expectEquals(t.findNoteAt({t.sampleToX(10800),y},true),1);
            expectEquals(t.findNoteAt({t.sampleToX(9920),y+7},false),-1);
            expectEquals(t.findNoteAt({t.sampleToX(9920),y+40},true),-1);
        }

        beginTest("The same short-note touch target supports vertical pitch and horizontal edge trim");
        {
            ApexTunePitchTraceComponent t; ApexTuneClipState take;
            ApexTuneNote n; n.startSample=9000; n.endSample=10000; take.notes={n};
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72); t.setTool(Tool::pitch);
            for (const bool trim : {false,true})
            {
                const juce::Point<float> start{t.sampleToX(n.startSample)+1.f,t.midiToY(take.notes[0].targetMidi)};
                auto eventAt=[&](juce::Point<float> at) {
                    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),at,
                        juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&t,&t,juce::Time(),start,juce::Time(),1,at!=start);
                };
                const auto pitch=take.notes[0].targetMidi;
                t.beginPointerEdit(eventAt(start),true);
                t.dragPointerEdit(eventAt(start.translated(1,-1)),true);
                expectEquals(take.notes[0].targetMidi,pitch);
                auto end=trim ? start.translated(-8,1) : start.translated(1,-20);
                t.dragPointerEdit(eventAt(end),true); t.mouseUp(eventAt(end));
                expectEquals(take.notes[0].endSample,n.endSample);
                if (trim) { expect(take.notes[0].startSample<n.startSample); expectEquals(take.notes[0].targetMidi,pitch); }
                else { expectEquals(take.notes[0].startSample,n.startSample); expectWithinAbsoluteError(take.notes[0].targetMidi,pitch+2.f,.02f); }
            }
        }

        beginTest("Touch distinguishes a short tap, a stationary long hold and a moved release");
        {
            ApexTunePitchTraceComponent t; ApexTuneClipState take;
            ApexTuneNote n; n.endSample=44100; take.notes={n};
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72); t.setTool(Tool::pitch);
            int menus=0;
            t.onNoteOptions=[&](juce::Point<int>){++menus;};
            const juce::Point<float> start{250.f,t.midiToY(n.targetMidi)};
            auto eventAt=[&](int duration, int movement, bool longOrDragged) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),start.translated((float)movement,0),
                    juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&t,&t,juce::Time(1000+duration),start,juce::Time(1000),1,longOrDragged);
            };
            t.beginPointerEdit(eventAt(0,0,false),true); t.endPointerEdit(eventAt(60,0,false),true);
            expectEquals(menus,0);
            t.beginPointerEdit(eventAt(0,0,false),true); t.endPointerEdit(eventAt(600,0,true),true);
            expectEquals(menus,1);
            t.beginPointerEdit(eventAt(0,0,false),true); t.endPointerEdit(eventAt(600,12,true),true);
            expectEquals(menus,1);
        }

        beginTest("Curve guides are virtual until dragged and point actions use one undo each");
        {
            ApexTunePitchTraceComponent t; ApexTuneClipState take;
            ApexTuneNote n; n.endSample=44100; take.notes={n};
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72); t.setTool(Tool::contour);
            int history=0, changes=0, noteMenus=0;
            t.onNoteEditStarted=[&]{++history;};
            t.onNoteEdited=[&]{++changes;};
            t.onNoteOptions=[&](juce::Point<int>){++noteMenus;};
            int64_t point=-1;
            expectEquals(t.nearestCurvePoint({250.f,t.midiToY(60)},true,point),0);
            expect(point==22050 && take.notes[0].pitchAnchors.empty());
            auto& points=take.notes[0].pitchAnchors;
            points={{10000,0.f},{22050,2.f},{36000,0.f}};
            const juce::Point<float> start{250.f,t.midiToY(62)};
            expectEquals(t.nearestCurvePoint(start.translated(0,-21.f),true,point),0);
            expectEquals(t.nearestCurvePoint(start.translated(0,-21.f),false,point),-1);
            auto eventAt=[&](juce::Point<float> at,int ms) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),at,
                    juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&t,&t,juce::Time(1000+ms),start,juce::Time(1000),1,at!=start);
            };
            t.beginPointerEdit(eventAt(start,0),true);
            t.dragPointerEdit(eventAt(start.translated(3,4),380),true);
            expect(t.holdCandidate_ && t.anchorExists_ && history==0);
            t.endPointerEdit(eventAt(start,400),true);
            expect(!t.holdCandidate_ && history==0 && noteMenus==0);
            t.touchDown(1,start); t.beginPointerEdit(eventAt(start,0),true);
            expect(t.touchDown(2,start.translated(80,50)));
            expect(!t.holdCandidate_ && t.touchUp(2) && t.touchUp(1));
            expect(history==0 && changes==0 && points.at(22050)==2.f);
            t.editCurvePoint(0,22050,false);
            expect(history==1 && changes==1 && points.at(22050)==0.f);
            t.editCurvePoint(0,22050,true);
            t.editCurvePoint(0,22050,true);
            expect(history==2 && changes==2 && points.size()==2 && points.count(22050)==0);
        }

        beginTest("A local curve handle moves in time and pitch and leaves distant points intact");
        {
            ApexTunePitchTraceComponent t; ApexTuneClipState take;
            ApexTuneNote n; n.endSample=44100; take.notes={n};
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72); t.setTool(Tool::contour);
            const juce::Point<float> start{250.f,t.midiToY(60)};
            auto eventAt=[&](juce::Point<float> at) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),at,
                    juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&t,&t,juce::Time(),start,juce::Time(),1,at!=start);
            };
            int history=0; t.onNoteEditStarted=[&]{++history;};
            t.beginPointerEdit(eventAt(start),true);
            t.dragPointerEdit(eventAt(start.translated(0,-16)),true);
            const auto first=t.anchorSample_;
            t.dragPointerEdit(eventAt(start.translated(18,-20)),true);
            const auto last=t.anchorSample_;
            t.mouseUp(eventAt(start.translated(18,-20)));
            expect(last>first && take.notes[0].pitchAnchors.count(first)==0);
            expectWithinAbsoluteError(take.notes[0].contourOffsetAt(last),2.f,.02f);
            expectEquals(take.notes[0].contourOffsetAt(1000),0.f);
            expectEquals(take.notes[0].contourOffsetAt(43000),0.f);
            expectEquals(history,1);
        }

        beginTest("Graphical vibrato and drift can strengthen or flatten a note with one undo gesture");
        for (auto tool : {Tool::modulation,Tool::drift})
        {
            ApexTunePitchTraceComponent t; ApexTuneClipState take; take.notes={note};
            take.notes.front().targetMidi = take.notes.front().detectedMidi = 60;
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72); t.setTool(tool);
            const juce::Point<float> start{150.f,t.midiToY(60)};
            auto gesture=[&](juce::Point<float> pos) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),pos,
                    juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&t,&t,juce::Time(),start,juce::Time(),1,pos!=start);
            };
            int undoCount=0; t.onNoteEditStarted=[&]{++undoCount;};
            t.mouseDown(gesture(start)); t.mouseDrag(gesture(start.translated(0,-45)));
            auto& amount=tool==Tool::modulation ? take.notes[0].modulationAmount : take.notes[0].driftAmount;
            expectWithinAbsoluteError(amount,1.5f,.02f);
            t.mouseDrag(gesture(start.translated(0,45))); t.mouseUp(gesture(start.translated(0,45)));
            expectWithinAbsoluteError(amount,.5f,.02f);
            expectEquals(undoCount,1);
        }

        beginTest("A pinch or a brake over a note cannot select, audition, cut or commit an edit");
        {
            using Trace = ApexTunePitchTraceComponent;
            Trace t; ApexTuneClipState take; take.notes={note};
            take.notes.front().targetMidi = take.notes.front().detectedMidi = 60.f;
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72);
            const juce::Point<float> start{150.f,t.midiToY(60)};
            auto eventAt=[&](juce::Point<float> at,int ms=0) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),at,
                    juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&t,&t,juce::Time(1000+ms),
                    start,juce::Time(1000),1,at!=start);
            };
            int edited=0,selected=0,auditions=0,menus=0,history=0;
            t.onAudition=[&](const ApexTuneNote&,bool){++auditions;};
            t.onNoteEdited=[&]{++edited;};
            t.onNoteEditStarted=[&]{++history;};
            t.onNoteSelected=[&](int){++selected;};
            t.onNoteOptions=[&](juce::Point<int>){++menus;};
            auto press=[&] {
                expect(!t.touchDown(1,start));
                t.beginTouchPress(eventAt(start));
            };
            auto release=[&](juce::Point<float> p,int ms) {
                expect(!t.touchUp(1));
                t.endPointerEdit(eventAt(p,ms),true);
            };
            for (auto tool : {Tool::pitch, Tool::cut, Tool::contour, Tool::drift, Tool::select})
            {
                t.setTool(tool);
                press();
                expect(t.pendingTouch_);
                t.dragPointerEdit(eventAt(start.translated(2,2)),true);
                expect(t.touchDown(3,start.translated(80,25)));
                expect(!t.pendingTouch_ && t.touchUp(3) && t.touchUp(1));
                expect(t.touchUp(3) && t.touchDrag(1,start));
                expect(t.getSelectedNoteIndex()==-1 && !t.allowTouchDoubleClick_);
            }
            t.setTool(Tool::pitch);
            press();
            t.setSize(420,240);
            expect(t.touchUp(1) && t.touches_.empty() && !t.pendingTouch_);
            t.setSize(500,250+ruler);
            t.panGlide_.y.begin(0.,0.);
            t.panGlide_.y.sample(44.,20.);
            t.panGlide_.y.release(20.);
            expect(t.isGliding());
            press();
            expect(!t.isGliding() && t.dragMode_==Trace::DragMode::Pan);
            t.dragPointerEdit(eventAt(start.translated(2,1)),true);
            expect(t.lowMidi_==48 && t.rowOffset_==0.f);
            release(start,40);
            expect(!t.allowTouchDoubleClick_);
            expectEquals(edited+selected+auditions+history+menus,0);
            press(); release(start,60);
            expect(t.allowTouchDoubleClick_ && t.getSelectedNoteIndex()==0);
            expectEquals(auditions,1);
            press(); release(start,580);
            expect(!t.allowTouchDoubleClick_ && menus==1);
            press();
            const auto moved=start.translated(0,-20);
            t.dragPointerEdit(eventAt(moved,100),true);
            release(moved,140);
            expectEquals(take.notes[0].targetMidi,62.f);
            expectEquals(history,1);
            expectEquals(edited,1);
        }

        beginTest("Cut drags pan on touch and never change pitch, but a tap still splits");
        {
            ApexTunePitchTraceComponent t; ApexTuneClipState take; take.notes={note};
            take.notes.front().targetMidi = take.notes.front().detectedMidi = 60.f;
            t.setSize(500,250+ruler); t.setClipState(&take); t.setSourceAudio(audio->data(),44100,44100);
            t.setMidiRange(48,72); t.setTool(Tool::cut);
            const juce::Point<float> start{150.f,t.midiToY(60)};
            auto eventAt=[&](juce::Point<float> at) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),at,
                    juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,&t,&t,juce::Time(),start,juce::Time(),1,at!=start);
            };
            int edits=0; t.onNoteEdited=[&]{++edits;};
            const auto moved = start.translated(0,-32);
            t.mouseDown(eventAt(start)); t.mouseDrag(eventAt(moved)); t.mouseUp(eventAt(moved));
            t.beginTouchPress(eventAt(start)); t.dragPointerEdit(eventAt(moved),true);
            t.endPointerEdit(eventAt(moved),true);
            expect(t.lowMidi_<48 && take.notes.size()==1 && edits==0 && take.notes.front().targetMidi==60.f);
            t.cancelEditGesture(); t.setMidiRange(48,72);
            t.beginTouchPress(eventAt(start)); t.endPointerEdit(eventAt(start),true);
            expect(take.notes.size()==2 && edits==1);
        }

        beginTest("Piano key flicks stay aligned at fractional rows, stop at zoom and respect the first finger");
        {
            ApexTunePianoGridComponent keys;
            keys.setSize(54,240);
            keys.setMidiRange(61,62,.25f);
            keys.onPan=[&](float bottom,int rows) {
                const int lo=(int)std::floor(bottom);
                keys.setMidiRange(lo,lo+rows-1,bottom-lo);
            };
            keys.beginPan(4,true);
            keys.dragPan(4,true,-3);
            expectEquals(keys.midiToY(62),90.f);
            keys.beginPan(7,true);
            keys.dragPan(7,true,-120);
            keys.endPan(7,true);
            expectEquals(keys.midiToY(62),90.f);
            keys.dragPan(4,true,60);
            keys.endPan(4,true);
            expectEquals(keys.midiToY(62),150.f);
            expect(keys.glide_.y.active());
            keys.continuePan(DAW::TouchGlide::now()+16.);
            expect(keys.midiToY(62)>150.f);
            keys.setMidiRange(55,70);
            expect(!keys.glide_.y.active());
            keys.beginPan(1,false);
            keys.dragPan(1,false,-50);
            keys.endPan(1,false);
            expect(!keys.glide_.y.active());
            keys.beginPan(1,true);
            keys.dragPan(1,true,-5000);
            keys.endPan(1,true);
            keys.continuePan(DAW::TouchGlide::now()+16.);
            expect(keys.getLowMidi()==0 && !keys.glide_.y.active());
        }

        beginTest("Box, All and Controls reflect their own state and the current selection");
        {
            ApexTuneClipState take; take.notes={note,note};
            ApexTuneEditorComponent ed; ed.setClipState(&take);
            juce::TextButton *box=nullptr,*all=nullptr,*panel=nullptr;
            ApexTunePitchTraceComponent* t=nullptr;
            for (auto* child:ed.getChildren())
            {
                if (auto* traceChild=dynamic_cast<ApexTunePitchTraceComponent*>(child)) t=traceChild;
                if (auto* button=dynamic_cast<juce::TextButton*>(child))
                {
                    if(button->getButtonText()=="Box") box=button;
                    if(button->getButtonText()=="All") all=button;
                    if(button->getButtonText()=="Controls") panel=button;
                }
            }
            expect(box && all && panel && t);
            if (box && all && panel && t)
            {
                box->onClick(); all->onClick(); panel->onClick();
                expect(box->getToggleState() && all->getToggleState() && panel->getToggleState());
                t->selectSingleNote(1); t->onNoteSelected(1);
                expect(box->getToggleState() && !all->getToggleState());
                all->onClick(); all->onClick(); panel->onClick(); box->onClick();
                expect(!t->hasSelectedNotes() && !all->getToggleState() && !box->getToggleState() && !panel->getToggleState());
            }
        }

        beginTest("Tools and Note wheel deselect each editing mode into navigation, even on reopen");
        {
            ApexTuneEditorComponent ed;
            const auto previous = ed.tools_.active;
            ed.setTool(Tool::pan);
            for (int id : {2, 12, 3, 4, 5})
            {
                ed.applyAction(id);
                const auto chosen = ed.tools_.active;
                expect(chosen != Tool::pan && ed.pitchTrace_->tool_ == chosen);
                ed.applyAction(0);
                expect(ed.tools_.active == chosen);
                ed.applyAction(id);
                expect(ed.tools_.active == Tool::pan && ed.pitchTrace_->tool_ == Tool::pan);
                expect(ed.tools_.getButtonText() == "Tools");
            }
            ApexTuneEditorComponent reopened;
            expect(reopened.tools_.active == Tool::pan && reopened.pitchTrace_->tool_ == Tool::pan);
            ed.setTool(previous);
        }

        beginTest("Transport, pitch and time zoom controls fit compact landscape and desktop");
        ApexTuneEditorComponent editor;
        int play = 0, stop = 0, rewind = 0, done = 0;
        editor.onPlay = [&]{ ++play; };
        editor.onStop = [&]{ ++stop; };
        editor.onReturnToStart = [&]{ ++rewind; };
        editor.onCloseEditor = [&]{ ++done; };
        for (auto* child : editor.getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*>(child); b && b->getButtonText() == "Controls")
                b->onClick();
        for (auto size : {juce::Point<int>{580, 280}, juce::Point<int>{740, 380}, juce::Point<int>{960, 480}})
        {
            editor.setSize(size.x, size.y);
            int controls = 0;
            for (auto* child : editor.getChildren())
                if (auto* button = dynamic_cast<juce::TextButton*>(child))
                {
                    if (!button->isVisible()) continue;
                    expect(editor.getLocalBounds().contains(button->getBounds()) && button->getWidth() >= 36);
                    auto label = button->getButtonText();
                    if (label == "Play" || label == "Stop" || label == "|<" || label == "Done") button->onClick();
                    if (label == "T+" || label == "T-" || label == "P+" || label == "P-") ++controls;
                }
            expectEquals(controls, 4);
            for (auto* child:editor.getChildren())
                if (auto* bar=dynamic_cast<ApexTuneToolBarComponent*>(child))
                {
                    std::vector<juce::Rectangle<int>> hits;
                    for (auto* item:bar->getChildren())
                    {
                        if (!item->isVisible() || dynamic_cast<juce::Label*>(item)) continue;
                        auto r=item->getBounds();
                        expect(bar->getLocalBounds().contains(r) && r.getWidth()>=36 && r.getHeight()>=32);
                        expect(!bar->zoomArea().intersects(r));
                        for (auto other:hits) expect(!other.intersects(r));
                        hits.push_back(r);
                    }
                    expectEquals((int)hits.size(),12);
                }
        }
        expect(play == 3 && stop == 3 && rewind == 3 && done == 3);

        beginTest("Vocal Tune native editor refits paint and actual input together after rotation and resize");
        {
            auto view = std::make_unique<ApexTuneEditorComponent>();
            auto* content = view.get();
            const auto old = content->tools_.active;
            auto processor = ApexTuneProcessor::create(std::move(view));
            juce::PluginDescription identity;
            processor->fillInPluginDescription(identity);
            expect(identity.pluginFormatName == "APEX Native" && identity.fileOrIdentifier == "APEX::VocalTune");
            std::unique_ptr<juce::AudioProcessorEditor> host(processor->createEditor());
            expect(host && host->isResizable());
            if (!host) return;
            host->setVisible(true);
            int plays = 0, closes = 0;
            content->onPlay = [&] { ++plays; };
            content->onCloseEditor = [&] { ++closes; };
            for (auto size : {juce::Point<int>{834,1152}, {1194,745}, {320,526}, {667,244},
                              {390,760}, {940,470}, {512,353}, {1366,952}, {834,1152}})
            {
                host->setBounds(47,23,size.x,size.y);
                expect(content->getBounds() == host->getLocalBounds() && content->getTransform().isIdentity());
                for (juce::Button* target : std::array<juce::Button*, 5>{
                         &content->play_, &content->stop_, &content->loop_, &content->controls_, &content->done_})
                {
                    auto point = host->getLocalPoint(target,target->getLocalBounds().getCentre());
                    auto* hit = host->getComponentAt(point);
                    expect(hit == target, "Misdirected " + target->getButtonText() + " at " + point.toString());
                    if (hit == target && (target == &content->play_ || target == &content->done_))
                        target->onClick();
                }
                content->controls_.onClick();
            }
            expect(plays == 9 && closes == 9);
            using Pen = DAW::AutomationPencilGesture;
            content->setTool(Tool::pitch);
            content->setTool(Tool::drift);
            content->handleCommandMessage(Pen::togglePrevious);
            expect(content->tools_.active == Tool::pitch);
            content->handleCommandMessage(Pen::toggleEraser);
            expect(content->pitchTrace_->erasingPoints() && content->tools_.active == Tool::contour);
            content->handleCommandMessage(Pen::toggleEraser);
            expect(!content->pitchTrace_->erasingPoints() && content->tools_.active == Tool::pitch);
            content->setHostTransportOnly(true);
            expect(!content->play_.isVisible() && !content->done_.isVisible() && content->tools_.isVisible());
            content->setTool(old);
            juce::Component::SafePointer<ApexTuneEditorComponent> life(content);
            host.reset();
            expect(!life);
        }
    }
};
static VocalTuneInteractionTests vocalTuneInteractionTests;
}}
