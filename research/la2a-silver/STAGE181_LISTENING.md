# Stage181 private listening kit
Windows x64, Python 3.12. Extract kit and run:
```powershell
py -3.12 -m pip install numpy==2.3.5 soundfile==0.13.1
py -3.12 opto-stage181-listen.py
```
The script downloads and verifies the public Audiofanzine archive or accepts --archive PATH. It builds 12 randomized three-way comparisons, each with Silver (2013 UAD-2 example), Stage157 and Stage180, with matched RMS, common headroom and short identical edge fades. Use headphones at a fixed volume. Record closest pair and preference in scores.csv before opening the answer key. Raw RMS is recorded separately, not audible in level-matched trials. This is exploratory blind listening, not formal ABX, and unknown Silver settings and same-source excerpts limit generalization. No audio is distributed by CI. The bundled renderer is standalone, not the JUCE host; Stage180 uses the same Stage176 core. Keep generated audio private and respect source terms.
