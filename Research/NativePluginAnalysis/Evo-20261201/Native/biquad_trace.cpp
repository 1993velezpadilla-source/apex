// Binary trace adapter for independent original-x86 vs native-C++ comparison.
#include "EvoBiquadPort.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
    if (argc != 4 || (std::strcmp(argv[3], "53") && std::strcmp(argv[3], "64"))) return 2;
#if defined(APEX_EVO_BINARY64) && APEX_EVO_BINARY64
    if (!(!std::strcmp(argv[3], "53"))) return 14;
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    // Test process only: reproduce the oracle's caller-selected x87 precision.
    // The portable filter class itself never changes a host floating environment.
    const std::uint16_t control = !std::strcmp(argv[3], "53") ? 0x027f : 0x037f;
    __asm__ volatile("fldcw %0" : : "m"(control));
#else
    return 14; // This trace harness has no host-control adapter on this target.
#endif
    auto* input = std::fopen(argv[1], "rb");
    auto* output = std::fopen(argv[2], "wb");
    if (!input || !output) return 3;
    std::array<std::uint32_t, 3> header{};
    if (std::fread(header.data(), sizeof(header[0]), header.size(), input) != header.size()
        || header[0] != 0x45564f31 || header[1] > 1024 || header[2] > 1000000) return 4;
    for (std::uint32_t c = 0; c < header[1]; ++c) {
        std::array<double, 10> state{};
        if (std::fread(state.data(), sizeof(double), state.size(), input) != state.size()) return 5;
        Apex::EvoResearch::BiquadPort filter;
        filter.history = {state[0], state[1], state[2], state[3]};
        filter.setNormalizedCoefficients(state[4], state[5], state[6], state[7], state[8], state[9]);
        const std::array<double, 5> coefficients{{filter.coefficients.b0, filter.coefficients.b1,
            filter.coefficients.b2, filter.coefficients.a1, filter.coefficients.a2}};
        if (std::fwrite(coefficients.data(), sizeof(double), coefficients.size(), output)
            != coefficients.size()) return 10;
        const auto writeHistory = [&]() {
            const std::array<double, 4> values{{filter.history.x1, filter.history.x2,
                filter.history.y1, filter.history.y2}};
            return std::fwrite(values.data(), sizeof(double), values.size(), output) == values.size();
        };
        if (!writeHistory()) return 11;
        if (c % 3 == 0) filter.reset();
        if (!writeHistory()) return 12;
        if (c % 4 == 0) filter.prime(.17);
        if (!writeHistory()) return 13;
        for (std::uint32_t i = 0; i < header[2]; ++i) {
            double sample;
            if (std::fread(&sample, sizeof(sample), 1, input) != 1) return 6;
            const float audio = static_cast<float>(filter.process(sample));
            const std::array<double, 4> result{{filter.history.x1, filter.history.x2,
                filter.history.y1, filter.history.y2}};
            if (std::fwrite(result.data(), sizeof(double), result.size(), output) != result.size()
                || std::fwrite(&audio, sizeof(audio), 1, output) != 1) return 7;
        }
    }
    if (std::fgetc(input) != EOF) return 8;
    if (std::fclose(input) || std::fclose(output)) return 9;
    return 0;
}
