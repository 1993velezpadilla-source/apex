// Offline adapter for original-instruction / typed LPC component comparison.
#include "EvoLpcPort.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>

template<class T> bool read(FILE* f, T& value) { return std::fread(&value, sizeof(value), 1, f) == 1; }
template<class T> bool write(FILE* f, const T& value) { return std::fwrite(&value, sizeof(value), 1, f) == 1; }

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    FILE* in = std::fopen(argv[1], "rb");
    FILE* out = std::fopen(argv[2], "wb");
    if (!in || !out) return 3;
    std::array<std::uint32_t, 5> header{};
    if (!read(in, header) || header[0] != 0x4c504331 || header[1] > 64
        || header[2] > 100000 || (header[3] != 53 && header[3] != 64) || header[4] > 100) return 4;
#if defined(APEX_EVO_BINARY64) && APEX_EVO_BINARY64
    if (!(header[3] == 53)) return 14;
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    const std::uint16_t control = header[3] == 53 ? 0x027f : 0x037f;
    __asm__ volatile("fldcw %0" : : "m"(control));
#else
    return 14; // No host precision adapter for this offline harness yet.
#endif
    for (std::uint32_t c = 0; c < header[1]; ++c) {
        auto core = std::make_unique<Apex::EvoResearch::LpcPort>();
        std::array<int, 3> configuration{};
        if (!read(in, core->orders) || !read(in, core->synthesisBanks)
            || !read(in, core->analysisBanks) || !read(in, core->input)
            || !read(in, core->analysisHistory) || !read(in, core->synthesisHistory)
            || !read(in, core->outputHistory) || !read(in, configuration)
            || !read(in, core->analysisSelection.blend)) return 5;
        core->analysisSelection.current = configuration[0];
        core->analysisSelection.previous = configuration[1];
        core->analysisOrder = configuration[2];
        const auto originalOrders = core->orders;
        const auto originalSynthesis = core->synthesisBanks;
        const auto originalAnalysis = core->analysisBanks;
        const auto originalSelection = core->analysisSelection;
        for (std::uint32_t r = 0; r < header[4]; ++r) {
            core->rotateBank();
            if (!write(out, core->analysisSelection.current) || !write(out, core->analysisSelection.previous)
                || !write(out, core->analysisSelection.blend) || !write(out, core->orders)
                || !write(out, core->synthesisBanks) || !write(out, core->analysisBanks)) return 6;
        }
        core->orders = originalOrders;
        core->synthesisBanks = originalSynthesis;
        core->analysisBanks = originalAnalysis;
        core->analysisSelection = originalSelection;
        for (std::uint32_t i = 0; i < header[2]; ++i) {
            std::array<int, 7> command{};
            std::array<double, 4> values{};
            if (!read(in, command) || !read(in, values)) return 7;
            const int position = command[0], channel = command[1];
            core->analysisSelection = {command[5], command[6], values[1]};
            core->input[static_cast<std::size_t>(channel)][static_cast<std::size_t>(position)] = values[2];
            core->preEmphasize(position, channel);
            const double pre = core->analysisHistory[static_cast<std::size_t>(channel)][static_cast<std::size_t>(position)];
            const float synthesizedAudio = static_cast<float>(
                core->synthesize(values[3], position, {command[3], command[4], values[0]}, channel));
            const double synthesizedState = core->synthesisHistory[static_cast<std::size_t>(channel)][static_cast<std::size_t>(position)];
            const float restoredAudio = static_cast<float>(core->restore(position, channel));
            const double restoredState = core->outputHistory[static_cast<std::size_t>(channel)];
            if (!write(out, pre) || !write(out, synthesizedState) || !write(out, synthesizedAudio)
                || !write(out, restoredState) || !write(out, restoredAudio)) return 8;
        }
    }
    if (std::fgetc(in) != EOF) return 9;
    const int inputStatus = std::fclose(in), outputStatus = std::fclose(out);
    return inputStatus || outputStatus ? 10 : 0;
}
