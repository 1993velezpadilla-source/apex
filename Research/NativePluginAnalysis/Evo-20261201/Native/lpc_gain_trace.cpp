#include "EvoLpcGainMapperPort.h"
#include <array>
#include <cstdint>
#include <cstdio>

template<class T> bool read(FILE* f, T& value) { return std::fread(&value, sizeof(value), 1, f) == 1; }
template<class T> bool write(FILE* f, const T& value) { return std::fwrite(&value, sizeof(value), 1, f) == 1; }
int main(int argc, char** argv) {
    if (argc != 3) return 2;
    FILE* in = std::fopen(argv[1], "rb");
    FILE* out = std::fopen(argv[2], "wb");
    if (!in || !out) return 3;
    std::array<std::uint32_t, 3> header{};
    if (!read(in, header) || header[0] != 0x47414931 || header[1] > 10000
        || (header[2] != 53 && header[2] != 64)) return 4;
#if defined(APEX_EVO_BINARY64) && APEX_EVO_BINARY64
    if (header[2] != 53) return 14;
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    const std::uint16_t control = header[2] == 53 ? 0x027f : 0x037f;
    __asm__ volatile("fldcw %0" : : "m"(control));
#else
    return 14;
#endif
    for (std::uint32_t c = 0; c < header[1]; ++c) {
        std::array<int, 5> config{};
        Apex::EvoResearch::LpcGainMapperPort core;
        if (!read(in, config) || config[0] < 2 || config[0] > 110
            || config[1] < 0 || config[1] > 110 || !read(in, core.gains)
            || !read(in, core.positions) || !read(in, core.mapped)) return 5;
        core.analysisOrder = config[0]; core.requestedOrder = config[1];
        core.cachedOrder = config[2]; core.useCached = config[3] != 0;
        const int result = core.update();
        if (!write(out, result) || !write(out, core.cachedOrder)
            || !write(out, core.gains) || !write(out, core.positions) || !write(out, core.mapped)) return 6;
    }
    return std::fclose(in) || std::fclose(out) ? 7 : 0;
}
