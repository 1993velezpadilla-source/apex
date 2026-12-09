# Precision C V3.0.32 — Real audio reference evidence

Private REA Windows reference run 47464432322 completed successfully. Artifact 15909275607 SHA-256 1159e8aa67a183afa714868e5fb781aae234b8ea108406b57ce85b2e9cdc77b0; 14,840,445 bytes; ZIP CRC verified. Exact owner-supplied VST3 hash verified by runner; license activation not independently verified. No commercial binary or source included.

All three CC0 sources downloaded successfully on their first attempt, original source SHA-1 and lengths passed, prepared dry PCM hashes verified independently from the actual artifact. All three outputs are finite stereo float32 at 48 kHz, with exact input/output frame count.

Nominal Clean settings: threshold -18 dB, ratio 4:1, attack 7 ms, release 200 ms, buffer 256. Input peak -3 dBFS; one second padding at each end.

| Source | Frames | RMS output/input gain dB | Output peak dBFS |
|---|---:|---:|---:|
| Vocal | 672000 | -2.2998835 | -8.684766 |
| Djembe | 621581 | -4.1302761 | -4.645323 |
| Bongo | 327205 | -3.1915291 | -3.644453 |

Prepared dry interleaved float32 little-endian SHA-256:
- vocal: a95653548ce5be478b7d4db34d59353000a174efaa249c52207408726ca3d6fd
- djembe: 838ae7d283283dc0b3372326fa4782d9483ca1f31bd422a184863084cb72e120
- bongo: 309d6c2af282e046eb1b4be79c3a93451f3b412d78817a9ba37b4ffe9e7d520b

Sources: [Cactus Ronin](https://commons.wikimedia.org/wiki/File:Tuvan_Internationale_Vocal,_Self_Recorded.wav), [RutgerMuller](https://commons.wikimedia.org/wiki/File:Ceramic_Djembe.wav), [MarleneAyni](https://commons.wikimedia.org/wiki/File:Bongo_sound.wav); CC0 as recorded in fixture manifest. Prepared fixture hashes must match native dry PCM before any comparison. Native run 47464447152 pending at recording time. Objective envelope comparison and blind listening remain separate gates; no production DSP changes.
