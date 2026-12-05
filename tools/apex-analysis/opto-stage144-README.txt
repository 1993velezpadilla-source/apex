APEX Opto 2A — Stage 144 listening lab (offline core, NOT an installed plugin)

Windows: extract the ZIP, open PowerShell in this folder and run:
  .\opto-audition.exe "C:\path\dry-vocal.wav" "vocal-AB"
Optional settings:
  .\opto-audition.exe "C:\path\dry-vocal.wav" "vocal-PR0" 0 14.5
Default PR25, Gain +14.5 dB, Compress, Color on. Mono/stereo 44.1/48/96 kHz, standard non-extensible PCM16/24/32 or float32 WAV, max 5 min.
Import 05 and 06 into your DAW for level-matched A/B. Raw 02 and 04 retain actual level; they may peak above 0 dBFS, so turn the playback volume down or attenuate both. 03 is Stage139 for comparison. Files are aligned to the reported core latency. Demo signals are synthetic vowel-like tones, not a real vocal recording. No Silver binaries or reference renders are included. To compare Silver, render your own legally installed Silver with identical dry input and settings. This is experimental and does not modify your APEX installation.
