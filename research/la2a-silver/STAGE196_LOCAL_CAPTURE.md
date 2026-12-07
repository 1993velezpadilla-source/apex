# Stage196 local vocal capture kit

Stage195 passed 34,746,924 checks total. This kit adds file input to the existing research VST3 host; Windows fixture checks generated PCM16 mono/stereo input against a known half-gain VST3, including silent tail. No Silver binary or private audio is uploaded. Native renderer compares Stage157, Stage184, Stage194 with latency already trimmed.

On an authorized Windows Lenovo, choose a dry vocal WAV you own or have permission to process (mono/stereo, 44.1/48/96 kHz, 0.5–299 seconds). From a local non-synced working folder, with a licensed Silver installed:

```powershell
.\ApexVst3Lab.exe --capture "C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3" "$PWD\capture" --input "$PWD\vocal.wav" --block 512 --set "Peak Reduct=0.25" --set "Gain=0.5" --set "Comp/Limit=0" --set "Emphasis=1" --set "Mix=1" --set "Power=1" --set "Master Bypass=0"
.\opto-audition.exe "$PWD\capture\wav\dry_48000Hz_file_512blk.wav" "$PWD\apex" 25 14.5
```

Replace 48000 in the filename with the actual source rate. The host makes the original mono input dual mono for the stereo plug-in and appends 0.5 seconds silence. Align Silver wet by the host-reported latency before comparing to the APEX output; trim to common length. Verify Silver parameter readbacks, authorization and active processing locally. Do not upload raw vocal audio. Same normalized PR and approximately calibrated gain are not identical physical knob readbacks. Human listening, quantitative vocal comparison, and full plugin qualification remain pending. Fixture does not simulate Silver. No production changes.
