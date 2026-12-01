#include "EvoLpcAnalysisPort.h"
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
    if (!read(in, header) || header[0] != 0x414e4131 || header[1] > 10000
        || (header[2] != 53 && header[2] != 64)) return 4;
#if defined(APEX_EVO_BINARY64) && APEX_EVO_BINARY64
    if (!(header[2] == 53)) return 14;
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    const std::uint16_t control = header[2] == 53 ? 0x027f : 0x037f;
    __asm__ volatile("fldcw %0" : : "m"(control));
#else
    return 14;
#endif
    using Buffer = std::array<double, 111>;
    for (std::uint32_t c = 0; c < header[1]; ++c) {
        int order;
        Buffer correlation{}, reflectionInput{}, coefficients{}, reflection{}, scratch{}, gains{}, restored{}, direct{}, directScratch{};
        if (!read(in, order) || order > 110 || !read(in, correlation)
            || !read(in, reflectionInput)) return 5;
        for (int i = 0; i < 111; ++i) {
            coefficients[static_cast<std::size_t>(i)] = (i+1)*0.000017;
            reflection[static_cast<std::size_t>(i)] = (i+1)*-0.000023;
            scratch[static_cast<std::size_t>(i)] = (i+1)*0.000031;
        }
        direct = coefficients;
        directScratch = scratch;
        gains = scratch;
        restored = reflection;
        const std::uint32_t status = Apex::EvoResearch::LpcAnalysisPort::solveAutocorrelation(
            order, correlation.data(), coefficients.data(), reflection.data(), scratch.data());
        Apex::EvoResearch::LpcAnalysisPort::reflectionToGain(order, reflectionInput.data(), gains.data());
        Apex::EvoResearch::LpcAnalysisPort::gainToReflection(order, restored.data(), gains.data());
        Apex::EvoResearch::LpcAnalysisPort::reflectionToCoefficients(order, reflectionInput.data(),
            direct.data(), directScratch.data());
        if (!write(out, status) || !write(out, coefficients) || !write(out, reflection)
            || !write(out, scratch) || !write(out, gains) || !write(out, restored)
            || !write(out, direct) || !write(out, directScratch)) return 6;
    }
    if (std::fgetc(in) != EOF) return 7;
    const int a = std::fclose(in), b = std::fclose(out);
    return a || b ? 8 : 0;
}
