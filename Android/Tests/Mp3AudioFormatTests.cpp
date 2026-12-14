#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <iostream>

// Uses the actual JUCE portable MP3 reader enabled by the Android exporter.
// No GUI, mock decoder, or Android hardware is needed for this codec regression.
int main (int argc, char** argv)
{
    if (argc != 2)
        return 2;

    const juce::File root (argv[1]);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    int failures = 0, checks = 0, fixtures = 0;
    auto expect = [&] (bool ok, const juce::String& message)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            std::cerr << "FAIL: " << message << '\n';
        }
    };

    juce::StringArray rows;
    rows.addLines (root.getChildFile ("fixtures.tsv").loadFileAsString());
    for (const auto& row : rows)
    {
        if (row.isEmpty())
            continue;
        const auto fields = juce::StringArray::fromTokens (row, "\t", "");
        if (fields.size() != 5)
            return 2;
        ++fixtures;
        const auto file = root.getChildFile (fields[0]);
        const auto rate = fields[1].getIntValue();
        const auto channels = fields[2].getIntValue();
        const auto duration = fields[3].getDoubleValue();
        const auto frameSamples = fields[4].getIntValue();
        auto reader = std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
        const auto label = file.getFileName();
        expect (reader != nullptr, label + " opens");
        if (!reader)
            continue;
        expect (reader->sampleRate == rate, label + " sample rate");
        expect ((int) reader->numChannels == channels, label + " channel count");
        const auto expectedSamples = (juce::int64) std::llround (rate * duration);
        expect (reader->lengthInSamples >= expectedSamples
                    && reader->lengthInSamples <= expectedSamples + 3 * frameSamples,
                label + " duration matches source (" + juce::String (reader->lengthInSamples) + ")");

        // Exact call used by AudioFileManager::prepareAudioFile. Previously
        // valid LSF files returned false after writing only half the buffer.
        juce::AudioBuffer<float> full (channels, (int) reader->lengthInSamples);
        full.clear();
        expect (reader->read (&full, 0, full.getNumSamples(), 0, true, true),
                label + " whole-file PCM decode");
        const int start = (int) expectedSamples - rate / 2;
        for (int ch = 0; ch < channels; ++ch)
        {
            expect (full.getRMSLevel (ch, start, rate / 4) > 0.03f, label + " audible tail");
            bool finite = true;
            for (int s = 0; s < full.getNumSamples(); ++s)
                if (!std::isfinite (full.getSample (ch, s)))
                {
                    finite = false;
                    break;
                }
            expect (finite, label + " finite PCM");
        }

        // Reopen before each seek so no previous full read primes the reader.
        // Seek offsets deliberately cross MPEG-2 half-frame boundaries.
        for (int offset : { 4097, rate, (int) expectedSamples - rate / 2 })
        {
            auto seekReader = std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
            juce::AudioBuffer<float> part (channels, 2048);
            part.clear();
            const auto ok = seekReader && seekReader->read (&part, 0, part.getNumSamples(), offset, true, true);
            expect (ok, label + " seek at " + juce::String (offset));
            if (!ok)
                continue;
            float maxError = 0.0f;
            // Skip the decoder's synthesis/reservoir warm-up after a seek.
            for (int ch = 0; ch < channels; ++ch)
                for (int s = 1152; s < part.getNumSamples(); ++s)
                    maxError = juce::jmax (maxError, std::abs (part.getSample (ch, s) - full.getSample (ch, offset + s)));
            expect (maxError < 0.0001f, label + " seek matches sequential PCM: " + juce::String (maxError));
        }
        std::cout << label << ": " << reader->lengthInSamples << " samples, " << rate << " Hz\n";
    }
    for (const auto& name : { "empty.mp3", "invalid.mp3" })
    {
        const auto file = root.getChildFile (name);
        const auto reader = std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
        expect (reader == nullptr, juce::String (name) + " rejected");
    }
    expect (fixtures >= 36, "fixture matrix is complete");
    std::cout << "MP3 regression: fixtures=" << fixtures << " checks=" << checks << " failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
