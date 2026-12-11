#include "TonalTarget.h"

int main() {
    using apex::v3::selectTarget;
    unsigned checks = 0, failures = 0;
    auto check = [&](bool pass) { ++checks; if (!pass) ++failures; };
    constexpr unsigned masks[] = {0xfff, 0xab5, 0x5ad, 0x001};
    for (double a4 : {432.0, 440.0, 442.0}) {
        for (unsigned root = 0; root < 12; ++root) {
            for (unsigned mask : masks) {
                for (int midi = 0; midi < 128; ++midi) {
                    const double hz = a4 * std::exp2((midi - 69) / 12.0);
                    auto t = selectTarget(hz, a4, root, mask);
                    check(t.valid && t.midi >= 0 && t.midi <= 127);
                    if (!t.valid || t.midi < 0 || t.midi > 127) continue;
                    check((mask & (1U << ((static_cast<unsigned>(t.midi) + 12U - root) % 12U))) != 0);
                    int expected = -1;
                    int distance = 1000;
                    for (int n = 0; n < 128; ++n) {
                        if ((mask & (1U << ((static_cast<unsigned>(n) + 12U - root) % 12U))) && std::abs(n-midi) < distance) {
                            expected = n; distance = std::abs(n-midi);
                        }
                    }
                    check(t.midi == expected);
                    check(std::abs(t.hz / hz - t.ratio) < 1e-12);
                }
            }
        }
    }
    check(selectTarget(440,440,0,0xfff).midi == 69);
    check(selectTarget(442,442,0,0xfff).midi == 69);
    check(selectTarget(440 * std::exp2(0.5/12),440,0,0xfff).midi == 69);
    check(!selectTarget(0,440,0,0xfff).valid);
    check(!selectTarget(440,0,0,0xfff).valid);
    check(!selectTarget(440,440,12,0xfff).valid);
    check(!selectTarget(440,440,0,0).valid);
    check(!selectTarget(std::numeric_limits<double>::quiet_NaN(),440,0,0xfff).valid);
    check(!selectTarget(440,std::numeric_limits<double>::infinity(),0,0xfff).valid);
    check(!selectTarget(1e9,440,0,0xfff).valid);
    std::printf("%u checks; %u failures\n", checks, failures);
    return failures != 0;
}
