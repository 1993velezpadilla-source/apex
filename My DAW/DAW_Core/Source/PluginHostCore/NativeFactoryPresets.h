#pragma once
#include "../CommandCore/PluginEditScope.h"
#include <JuceHeader.h>
#include <array>

// Message thread only. Recipes address existing controls by stable ID in
// display units. They never replace plugin state, routing or bypass.
namespace DAW::NativeFactoryPresets
{
struct Recipe
{
    const char* name;
    std::array<float, 14> values;
};
struct Bank
{
    const char* const* keys = nullptr;
    const Recipe* rows = nullptr;
    int columns = 0, count = 0;
};

template<size_t N, size_t M>
constexpr Bank bank(const char* const (&keys)[N], const Recipe (&rows)[M])
{
    static_assert(N <= 14);
    return { keys, rows, (int)N, (int)M };
}

inline Bank find(const juce::PluginDescription& d)
{
    if (d.pluginFormatName != "APEX Native" || d.manufacturerName != "APEX") return {};
    const auto& id = d.fileOrIdentifier;
    if (id == "APEX::Genesis")
    {
        // Keep the user's sidechain, oversampling and bypass when recalling tone.
        static constexpr const char* keys[] = {
            "input","low","mid","high","amount","drive","output","character","limiter"
        };
        static constexpr Recipe rows[] = {
            {"Genesis",       {0, 0, 0, 0, 100, 1.5f, 0, 1, 1}},
            {"Clean Start",   {0, 0, 0, 0,  35,    0, 0, 1, 1}},
            {"Vocal Glue",    {0,-1,.8f,.6f,85,    0,-1, 1, 0}},
            {"Open Chorus",   {0,-.4f,0,1,  62,    1, 0, 1, 1}},
            {"Warm Lead",     {0,.7f,1,-.6f,90,    0,-1, 1, 0}},
            {"808 Control",   {1,-1.5f,0,0,130, 1.2f,-1, 1, 1}},
            {"Drum Weight",   {0,1.2f,0,.4f,110,  2, 0, 1, 1}},
            {"Soft Top",      {0,0,.3f,-1.5f,78,  1, 0, 1, 1}},
            {"Bus Only",      {0,0,0,0,     100,  0,-1, 1, 0}},
            {"Peak Control",  {0,0,0,0,       0,  0, 0, 0, 1}},
        };
        return bank(keys,rows);
    }
    if (id == "APEX::ReverieReverb")
    {
        static constexpr const char* keys[] = {
            "reverie.mode", "reverie.era", "reverie.predelay", "reverie.decay", "reverie.size",
            "reverie.damping", "reverie.lowcut", "reverie.highcut", "reverie.mod", "reverie.width",
            "reverie.mix", "reverie.duck",
        };
        static constexpr Recipe rows[] = {
            {"Pure Plate", {0, 2, 35, 2.4f, 60, 8500, 180, 14000, 30, 100, 25, 0}},
            {"Close Rap", {4, 2, 22, .53f, 24, 7200, 200, 9500, 7, 80, 12, 32}},
            {"Lead Velvet", {0, 2, 62, 1.85f, 58, 7400, 210, 11500, 24, 106, 19, 48}},
            {"Reggaeton Hook", {3, 2, 48, 1.32f, 45, 8300, 250, 13000, 18, 115, 18, 42}},
            {"R&B Afterglow", {1, 1, 74, 3.25f, 74, 6500, 190, 10000, 37, 125, 24, 55}},
            {"Airy Pop", {0, 2, 45, 2.15f, 64, 11200, 220, 15800, 16, 116, 21, 36}},
            {"Ducked Ad-libs", {2, 2, 90, 3.7f, 82, 5800, 310, 9000, 42, 137, 34, 78}},
            {"Background Stack", {3, 1, 19, 2.35f, 62, 6200, 260, 10500, 26, 132, 28, 22}},
            {"Small Booth", {4, 2, 4, .32f, 14, 6000, 140, 8500, 2, 70, 13, 0}},
            {"Live Room", {4, 2, 11, .86f, 44, 8700, 100, 13500, 6, 102, 18, 0}},
            {"Warm Wood", {4, 0, 16, 1.24f, 52, 4200, 125, 7300, 10, 94, 21, 12}},
            {"Snare Chrome", {0, 1, 8, .95f, 45, 10200, 280, 14000, 10, 109, 23, 0}},
            {"Drum Chamber", {3, 0, 12, 1.12f, 52, 6800, 190, 9700, 9, 110, 17, 0}},
            {"Vintage Ballad", {1, 0, 55, 2.8f, 64, 4700, 185, 8200, 31, 102, 24, 28}},
            {"Guitar Plate", {1, 1, 16, 1.62f, 40, 5700, 300, 8100, 46, 84, 22, 0}},
            {"Piano Stage", {2, 2, 26, 2.65f, 72, 7800, 120, 12300, 17, 112, 19, 10}},
            {"String Hall", {2, 2, 32, 3.45f, 86, 7200, 115, 12600, 21, 120, 26, 0}},
            {"Midnight Hall", {2, 0, 48, 4.5f, 92, 3600, 170, 6300, 30, 123, 30, 23}},
            {"Floating Keys", {5, 2, 37, 5.6f, 87, 7400, 205, 11000, 52, 135, 34, 12}},
            {"Deep Orbit", {5, 1, 105, 8.8f, 98, 4500, 260, 8500, 68, 142, 38, 34}},
            {"Send / Vocal Plate", {0, 2, 54, 2.1f, 62, 8800, 220, 13000, 25, 110, 100, 32}},
            {"Send / Short Room", {4, 2, 9, .74f, 36, 7000, 145, 11000, 7, 100, 100, 0}},
            {"Send / Silk Hall", {2, 2, 65, 3.9f, 85, 6400, 210, 10500, 34, 126, 100, 45}},
            {"Send / Space Wash", {5, 1, 120, 7.5f, 96, 5200, 310, 8800, 60, 138, 100, 35}},
        };
        return bank(keys, rows);
    }
    if (id == "APEX::BubblegumDelay")
    {
        static constexpr const char* keys[] = {
            "delay.time", "delay.sync", "delay.note", "delay.feedback", "delay.mix",
            "delay.output", "delay.hp", "delay.lp", "delay.depth", "delay.rate",
            "delay.analog", "delay.lofi", "delay.pingpong",
        };
        static constexpr Recipe rows[] = {
            {"Dotted Classic", {375, 1, 5, 45, 35, 0, 20, 20000, 0, .4f, 0, 0, 0}},
            {"Rap Slap", {88, 0, 3, 9, 13, 0, 210, 6400, 2, .5f, 1, 0, 0}},
            {"Thick Double", {32, 0, 1, 0, 16, 0, 145, 10000, 5, .6f, 0, 0, 0}},
            {"Tape Slap", {126, 0, 3, 18, 21, 0, 160, 4900, 9, .32f, 2, 0, 0}},
            {"Vintage Bounce", {172, 0, 3, 25, 18, 0, 280, 3800, 12, .45f, 3, 0, 1}},
            {"Tight Sixteenth", {125, 1, 3, 18, 14, 0, 270, 8100, 0, .4f, 0, 0, 0}},
            {"Triplet Skips", {167, 1, 4, 29, 19, 0, 245, 7000, 3, .35f, 1, 0, 1}},
            {"Clean Eighth", {250, 1, 6, 26, 17, 0, 180, 11500, 0, .4f, 0, 0, 0}},
            {"Dotted Hook", {375, 1, 5, 33, 23, 0, 280, 7100, 6, .31f, 1, 0, 1}},
            {"Soft Quarter", {500, 1, 8, 24, 16, 0, 200, 5600, 3, .28f, 2, 0, 0}},
            {"Triplet Swirl", {333, 1, 7, 34, 20, 0, 220, 6000, 10, .63f, 2, 0, 1}},
            {"Reggaeton Throw", {500, 1, 8, 43, 24, 0, 350, 4700, 4, .28f, 1, 0, 1}},
            {"R&B Echo", {750, 1, 9, 39, 22, 0, 180, 5700, 13, .18f, 2, 0, 1}},
            {"Ad-lib Answer", {1000, 1, 10, 19, 28, 0, 265, 8200, 4, .52f, 0, 0, 1}},
            {"Dub Tape", {375, 1, 5, 54, 24, -1, 310, 3450, 14, .42f, 3, 0, 0}},
            {"Lo-Fi Radio", {285, 0, 6, 28, 22, 0, 520, 3200, 8, .68f, 2, 1, 0}},
            {"Broken Cassette", {435, 0, 5, 40, 20, -1, 275, 5100, 24, .27f, 4, 1, 1}},
            {"Guitar Trails", {375, 1, 5, 38, 26, 0, 115, 8000, 8, .54f, 1, 0, 1}},
            {"Keys in Motion", {500, 1, 8, 44, 23, 0, 170, 9000, 18, .22f, 1, 0, 1}},
            {"Deep Space", {1000, 1, 10, 57, 29, -2, 300, 4400, 16, .13f, 2, 0, 1}},
            {"Send / Slap", {98, 0, 3, 12, 100, 0, 200, 6200, 3, .45f, 1, 0, 0}},
            {"Send / Eighth", {250, 1, 6, 32, 100, 0, 240, 7800, 3, .4f, 0, 0, 0}},
            {"Send / Dotted", {375, 1, 5, 36, 100, 0, 270, 7000, 6, .36f, 1, 0, 1}},
            {"Send / Quarter", {500, 1, 8, 42, 100, 0, 220, 6400, 8, .29f, 2, 0, 1}},
        };
        return bank(keys, rows);
    }
    if (id == "APEX::LiveTuneV3")
    {
        static constexpr const char* keys[] = {
            "retune", "humanize", "flex", "tracking",
        };
        static constexpr Recipe rows[] = {
            {"Classic", {20, 0, 0, 50}},
            {"Hard Lock", {0, 0, 0, 50}},
            {"Fast Trap", {4, .05f, .03f, 55}},
            {"Tight Rap", {9, .1f, .06f, 57}},
            {"Reggaeton Lead", {13, .17f, .09f, 53}},
            {"Pop Hook", {18, .24f, .14f, 52}},
            {"Smooth R&B", {35, .46f, .26f, 48}},
            {"Long Notes", {24, .72f, .19f, 50}},
            {"Natural Lead", {52, .55f, .4f, 50}},
            {"Soft Harmony", {42, .35f, .28f, 53}},
            {"Tight Stack", {12, .12f, .08f, 60}},
            {"Light Touch", {85, .7f, .6f, 50}},
        };
        return bank(keys, rows);
    }
    if (id == "APEX::Opto2A")
    {
        static constexpr const char* keys[] = {
            "opto.peak", "opto.gain", "opto.mix", "opto.emphasis", "opto.drive",
            "opto.limit", "opto.color", "opto.voice",
        };
        static constexpr Recipe rows[] = {
            {"Classic", {25, 5.58f, 100, 100, 1, 0, 1, 1}},
            {"Soft Lead", {18, 3, 100, 75, .85f, 0, 1, 1}},
            {"Forward Rap", {37, 5, 90, 90, 1.25f, 0, 1, 0}},
            {"Velvet R&B", {31, 4, 92, 70, 1.12f, 0, 1, 2}},
            {"Hook Control", {42, 6, 80, 85, 1.15f, 0, 1, 1}},
            {"Vocal Peaks", {34, 4, 100, 92, 1, 1, 0, 0}},
            {"Parallel Body", {56, 7, 38, 80, 1.5f, 0, 1, 1}},
            {"Bass Ride", {39, 5, 100, 45, 1.3f, 0, 1, 2}},
            {"Acoustic Level", {22, 3, 82, 68, .9f, 0, 1, 1}},
            {"Transparent Bus", {14, 1.5f, 75, 80, 1, 0, 0, 2}},
            {"Backing Glue", {32, 4, 86, 72, 1, 0, 1, 1}},
            {"Drum Crush", {62, 7, 32, 58, 1.65f, 1, 1, 0}},
        };
        return bank(keys, rows);
    }
    if (id == "APEX::G10")
    {
        static constexpr const char* keys[] = {
            "g10.band31", "g10.band63", "g10.band125", "g10.band250", "g10.band500",
            "g10.band1k", "g10.band2k", "g10.band4k", "g10.band8k", "g10.band16k",
        };
        static constexpr Recipe rows[] = {
            {"Flat Bands", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
            {"Lead Definition", {-6, -4, -1, -2, -1, 0, 1, 2, 1, 1}},
            {"Warm Voice", {-5, -2, 1, 1, 0, 0, 0, -1, -1, 0}},
            {"Rap Presence", {-8, -4, -1, -1, -2, 1, 2, 1, 0, 1}},
            {"Soft Air", {-3, -2, 0, -1, 0, 0, 0, 0, 1, 2}},
            {"Boxy Room", {-4, -2, -1, -3, -2, 0, 1, 1, 0, 0}},
            {"Thin Doubles", {-9, -7, -5, -3, -1, 0, 1, 0, -1, -2}},
            {"Phone Band", {-12, -12, -10, -6, 1, 3, 2, -3, -10, -12}},
            {"Kick Shape", {1, 3, 0, -3, -2, 0, 1, 2, 0, -2}},
            {"Bass Readability", {-2, 1, 2, -1, 0, 2, 1, 0, -1, -2}},
            {"Beat Vocal Pocket", {0, 0, 0, -1, 0, -1, -2, -1, 0, 0}},
            {"Gentle Smile", {0, 1, 1, 0, -.5f, -.5f, 0, .5f, 1, 1}},
        };
        return bank(keys, rows);
    }
    if (id == "APEX::CrestRepair")
    {
        static constexpr const char* keys[] = {
            "amount", "trim",
        };
        static constexpr Recipe rows[] = {
            {"Soft Peaks", {10, 0}},
            {"Light Overs", {20, 0}},
            {"Drum Tips", {30, 0}},
            {"Bass Peaks", {40, 0}},
            {"Lead Rescue", {50, 0}},
            {"Hook Peaks", {60, 0}},
            {"Hot Print", {70, 0}},
            {"Clipped Take", {80, 0}},
            {"Heavy Repair", {90, 0}},
            {"Full Reconstruction", {100, 0}},
        };
        return bank(keys, rows);
    }
    if (id == "APEX::StillVoice")
    {
        static constexpr const char* keys[] = {
            "amount", "trim",
        };
        static constexpr Recipe rows[] = {
            {"Room Tone", {10, 0}},
            {"Soft Breath", {20, 0}},
            {"Light Hiss", {30, 0}},
            {"Quiet Booth", {40, 0}},
            {"Air Conditioner", {50, 0}},
            {"Office Voice", {60, 0}},
            {"Steady Fan", {70, 0}},
            {"Noisy Take", {80, 0}},
            {"Deep Cleanup", {90, 0}},
            {"Maximum Reduction", {100, 0}},
        };
        return bank(keys, rows);
    }
    if (id == "APEX::RoomLift")
    {
        static constexpr const char* keys[] = {
            "amount", "trim",
        };
        static constexpr Recipe rows[] = {
            {"Room Touch", {10, 0}},
            {"Soft Reflections", {20, 0}},
            {"Small Booth", {30, 0}},
            {"Bedroom Lead", {40, 0}},
            {"Tight Doubles", {50, 0}},
            {"Dry Dialogue", {60, 0}},
            {"Close Voice", {70, 0}},
            {"Long Reflections", {80, 0}},
            {"Heavy Room", {90, 0}},
            {"Maximum Dry", {100, 0}},
        };
        return bank(keys, rows);
    }
    return {};
}

// Resolve the complete recipe before sending any gesture. A missing control
// after a version change must never result in a partial recall.
inline bool recall(juce::AudioProcessor& processor, Bank b, int index, bool compareOnly = false)
{
    ::DAW::PluginEditScope editBatch;
    if (index < 0 || index >= b.count) return false;
    std::array<juce::AudioProcessorParameterWithID*, 14> targets{};
    std::array<float, 14> normal{};
    for (int i = 0; i < b.columns; ++i)
    {
        for (auto* p : processor.getParameters())
            if (auto* param = dynamic_cast<juce::AudioProcessorParameterWithID*>(p))
                if (param->paramID == b.keys[i]) { targets[i] = param; break; }
        auto* p = targets[i];
        if (!p) return false;
        const float v = b.rows[index].values[i];
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p))
            normal[i] = ranged->convertTo0to1(v);
        else
            normal[i] = p->isBoolean() ? v : p->getValueForText(juce::String(v, 4));
        if (!(normal[i] >= 0 && normal[i] <= 1)) return false;
        if (compareOnly && std::abs(normal[i] - p->getValue()) > 1.e-6f) return false;
    }
    if (!compareOnly)
        for (int i = 0; i < b.columns; ++i)
        {
            auto* p = targets[i];
            if (std::abs(normal[i] - p->getValue()) <= 1.e-7f) continue;
            p->beginChangeGesture();
            p->setValueNotifyingHost(normal[i]);
            p->endChangeGesture();
        }
    return true;
}
}
