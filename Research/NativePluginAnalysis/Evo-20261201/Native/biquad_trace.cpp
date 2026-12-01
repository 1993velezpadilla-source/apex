// Binary trace adapter for independent original-x86 vs native-C++ comparison.
#include "EvoBiquadPort.h"
#include <array>
#include <cstdint>
#include <cstdio>

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    auto* input = std::fopen(argv[1], "rb");
    auto* output = std::fopen(argv[2], "wb");
    if (!input || !output) return 3;
    std::array<std::uint32_t, 3> header{};
    if (std::fread(header.data(), sizeof(header[0]), header.size(), input) != header.size()
        || header[0] != 0x45564f31 || header[1] > 1024 || header[2] > 1000000) return 4;
    for (std::uint32_t c = 0; c < header[1]; ++c) {
        std::array<double, 9> state{};
        if (std::fread(state.data(), sizeof(double), state.size(), input) != state.size()) return 5;
        Apex::EvoResearch::BiquadPort filter;
        filter.history = {state[0], state[1], state[2], state[3]};
        filter.coefficients = {state[4], state[5], state[6], state[7], state[8]};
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
