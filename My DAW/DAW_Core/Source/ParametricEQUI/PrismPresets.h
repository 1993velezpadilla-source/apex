#pragma once
#include "../ParametricEQCore/ParametricEQTypes.h"
#include <array>

namespace APEX::ParametricEQ::PrismPresets
{
struct Band
{
    FilterShape shape = FilterShape::Bell;
    float hz = 0, db = 0, q = 1, rangeDb = 0;
};
struct Recipe
{
    const char* name;
    const char* category;
    std::array<Band, 4> bands;
};

constexpr Band lowCut (float hz) { return { FilterShape::LowCut, hz, 0, 0.71f }; }
constexpr Band highCut (float hz) { return { FilterShape::HighCut, hz, 0, 0.71f }; }
constexpr Band low (float hz, float db) { return { FilterShape::LowShelf, hz, db, 0.65f }; }
constexpr Band high (float hz, float db) { return { FilterShape::HighShelf, hz, db, 0.65f }; }
constexpr Band bell (float hz, float db, float q) { return { FilterShape::Bell, hz, db, q }; }
constexpr Band dynamicBell (float hz, float rangeDb, float q)
{
    return { FilterShape::Bell, hz, 0, q, rangeDb };
}

// The first six recipes retain the original Prism factory order and curves.
// Dynamic ranges are expressed in the same signed dB shown by the inspector.
inline constexpr Recipe bank[] {
    { "Flat", "Reset", {} },
    { "Phone Effect", "FX / Telephone", { lowCut (340), highCut (3400), bell (1400, 1.8f, .95f) } },
    { "Vocal Air", "Vocals", { lowCut (85), bell (320, -1.7f, 1.1f), high (10500, 2) } },
    { "Bass Tighten", "Bass", { lowCut (28), bell (78, 2.3f, .9f), bell (280, -2, 1.25f) } },
    { "Mix Cleanup", "Mix bus", { lowCut (32), bell (310, -1.6f, 1.2f), bell (2800, -.8f, 1) } },
    { "Master Shine", "Mastering", { low (105, 1.2f), bell (290, -.7f, .9f), high (12000, 1.6f) } },
    { "Lead Focus", "Vocals / Rap", { lowCut (74), bell (240, -1.5f, 1), bell (2600, 1.6f, .9f), high (12500, 1) } },
    { "Silk", "Vocals / R&B", { lowCut (65), low (165, .9f), dynamicBell (3400, -2.5f, 1.7f), high (13200, 2) } },
    { "De-ess Low", "Vocals / Dynamic", { dynamicBell (5400, -4, 3) } },
    { "De-ess High", "Vocals / Dynamic", { dynamicBell (7950, -5, 3.5f) } },
    { "Proximity", "Vocals / Dynamic", { lowCut (55), dynamicBell (145, -4, 1.1f) } },
    { "Nasal Control", "Vocals / Dynamic", { dynamicBell (980, -3, 2.5f), dynamicBell (1700, -2, 3) } },
    { "Soft Presence", "Vocals / Dynamic", { bell (400, -1, .8f), dynamicBell (2450, 1.5f, 1.2f) } },
    { "Doubles", "Vocals / Layers", { lowCut (155), bell (2600, -2, 1), high (9500, -1.5f) } },
    { "Ad-libs", "Vocals / FX", { lowCut (220), highCut (8700), bell (1500, 2, 1.2f) } },
    { "Spoken Word", "Vocals / Dialogue", { lowCut (78), bell (410, -2, 1.2f), bell (3200, 1.2f, 1) } },
    { "808 Weight", "Bass / 808", { lowCut (23), bell (55, 1.8f, .95f), bell (210, -1.4f, 1.4f) } },
    { "808 Translation", "Bass / 808", { bell (105, 1.3f, 1), bell (720, 1.8f, .8f) } },
    { "Sub Control", "Bass / Dynamic", { dynamicBell (53, -3, 1.5f), dynamicBell (115, -2, 1.3f) } },
    { "Picked Bass", "Bass / Electric", { lowCut (35), bell (280, -1.8f, 1), bell (1150, 2, 1.4f) } },
    { "Kick Punch", "Drums", { bell (68, 2.1f, 1.1f), bell (330, -2.3f, 1), bell (3200, 1.6f, 1) } },
    { "Kick Space", "Drums / Dynamic", { lowCut (30), dynamicBell (176, -3, 1.8f), high (8000, -1) } },
    { "Snare Snap", "Drums", { lowCut (105), bell (195, 1.4f, 1.3f), bell (4100, 2, 1) } },
    { "Clap Tone", "Drums / Tone", { lowCut (240), bell (850, -2, 1), high (6400, 1.4f) } },
    { "Hat Tamer", "Drums / Dynamic", { lowCut (470), dynamicBell (9300, -3, 2) } },
    { "Drum Bus", "Drums / Bus", { low (85, 1), bell (440, -1.3f, 1), high (9800, 1) } },
    { "Acoustic", "Guitar", { lowCut (92), bell (205, -1.8f, 1.3f), high (8800, 1.5f) } },
    { "Electric Edge", "Guitar", { lowCut (90), bell (1600, 1.5f, 1), highCut (9800) } },
    { "Piano Clarity", "Keys", { lowCut (38), bell (260, -1.4f, .85f), high (6600, 1.2f) } },
    { "Warm Rhodes", "Keys", { low (160, 1.7f), bell (610, -1.4f, 1.1f), high (8000, -1) } },
    { "Pad Space", "Synth", { lowCut (180), bell (2300, -2, .7f), high (9400, 1.3f) } },
    { "Lead Cut", "Synth", { lowCut (130), bell (1530, 2, 1.1f), dynamicBell (4500, -2, 2) } },
    { "Vocal Pocket", "Mix bus / Instrumental", { bell (420, -1, .8f), bell (2400, -1.8f, .85f) } },
    { "Low Mid Guard", "Mix bus / Dynamic", { dynamicBell (248, -1.6f, 1), dynamicBell (500, -1, 1.3f) } },
    { "Master Warmth", "Mastering", { low (135, .65f), high (9500, -.55f) } },
    { "Master Balance", "Mastering / Dynamic", { dynamicBell (82, -1, 1), dynamicBell (3150, -.9f, 1.4f) } },
    { "Reverb Return", "FX / Space", { lowCut (230), bell (2100, -1.8f, 1), highCut (9400) } },
    { "Tape Echo", "FX / Delay", { lowCut (165), highCut (4800), bell (930, 1.6f, 1.1f) } },
    { "Underwater", "FX", { highCut (760), low (110, 1.2f) } },
    { "Tiny Speaker", "FX", { lowCut (540), highCut (5100), bell (2100, 3, 2) } }
};
}
