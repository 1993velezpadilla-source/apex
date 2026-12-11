# Windows native import reader selection

Run 48861339725 / Windows build #7708 compiled the codec/probe successfully,
then reported 16 assertion failures across 30 real fixtures. Opus/WhatsApp,
WAV, AIFF, FLAC, Vorbis, M4A/AAC and ALAC checks passed. Failures were confined
to MP3/WMA random access and one MP3 duration check. The full DAW build was
correctly not started after the focused regression failed.

The shared registry still called JUCE's registerBasicFormats() first, allowing
the legacy WindowsMediaAudioFormat/WMVCore reader to claim MP3/WMA before the
new Media Foundation reader. Thus the new reader was not used for those files.
Whole-file PCM differed from the same reader after reopening/seeking; one
six-second stereo MP3 reported 291,552 samples instead of its 288,000-sample
source plus at most three MPEG frames permitted by the regression.

On Windows, retain JUCE's WAV/AIFF/FLAC/Vorbis readers and send other media to
the existing extended reader. Media Foundation decodes that stream once;
subsequent reads and seeks address its decoded PCM directly. The test's seek
and duration limits are unchanged. No assertion is disabled or relaxed.

This change is Windows-only. Android's signed APK from run 48861339545,
artifact 16564740908, remains the current buffer/import preview. Publish the
Windows correction on a fix/windows-* branch to avoid rebuilding that APK
for a registry change excluded by the Android preprocessor.

Verification pending: the same 30-fixture native Windows regression, then
the Windows application build and repository checks.
