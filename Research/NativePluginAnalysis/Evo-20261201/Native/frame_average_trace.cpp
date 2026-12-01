#include "EvoFrameAveragerPort.h"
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
    std::array<std::uint32_t, 4> header{};
    if (!read(in, header) || header[0] != 0x41564731 || header[1] > 100
        || header[2] > 10000 || (header[3] != 53 && header[3] != 64)) return 4;
#if defined(APEX_EVO_BINARY64) && APEX_EVO_BINARY64
    if (!(header[3] == 53)) return 14;
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    const std::uint16_t control = header[3] == 53 ? 0x027f : 0x037f;
    __asm__ volatile("fldcw %0" : : "m"(control));
#else
    return 14;
#endif
    for (std::uint32_t c = 0; c < header[1]; ++c) {
        int window;
        if (!read(in, window) || window < 1 || window > 10) return 5;
        Apex::EvoResearch::FrameAveragerPort owner(window);
        for (std::uint32_t step = 0; step < header[2]; ++step) {
            std::array<int, 2> command{};
            Apex::EvoResearch::FrameAveragerPort::Frame input{};
            if (!read(in, command) || command[0] < 0 || command[0] > 111 || !read(in, input)) return 6;
            if (command[1]) owner.resetRequested = true;
            owner.process(input.data(), command[0]);
            const std::array<int, 4> status{{owner.dimensions, owner.position, owner.filled,
                owner.resetRequested ? 1 : 0}};
            if (!write(out, status) || !write(out, input) || !write(out, owner.sum)
                || !write(out, owner.history)) return 7;
        }
    }
    if (std::fgetc(in) != EOF) return 8;
    const int a = std::fclose(in), b = std::fclose(out);
    return a || b ? 9 : 0;
}
