#pragma once
#include "EvoArithmetic.h"
// Typed source reconstruction of supplied Evo LPC state/math. Research only.
// No APEX registration, pitch detector, coefficient estimator or GUI here.
#include <algorithm>
#include <array>
#include <cstddef>

namespace Apex::EvoResearch {
class LpcPort final {
public:
    static constexpr int ringSize = 0x1640;
    static constexpr int bankCount = 15;
    static constexpr int maxOrder = 110;
    static constexpr int historyOffset = 0x500; // Original 0x100318c0, not plugin PDC.
    static constexpr double emphasis = 0.95;
    using Ring = std::array<double, ringSize>;
    using Coefficients = std::array<double, maxOrder>;
    struct Selection { int current = 0, previous = 0; double blend = 1.0; };

    std::array<Ring, 2> input{}, analysisHistory{}, synthesisHistory{};
    std::array<Coefficients, bankCount> synthesisBanks{}, analysisBanks{};
    std::array<int, bankCount> orders{};
    Coefficients scratch{};
    std::array<double, 2> outputHistory{};
    Selection analysisSelection;
    int analysisOrder = 0;

    // Original 0x100318d0. Caller supplies valid ring position/channel.
    void preEmphasize(int position, int channel) noexcept {
        const auto c = static_cast<std::size_t>(channel);
        const auto previous = static_cast<std::size_t>(wrap(position - 1));
        const Accumulator weighted = static_cast<Accumulator>(input[c][previous]) * emphasis;
        analysisHistory[c][static_cast<std::size_t>(position)] =
            static_cast<double>(static_cast<Accumulator>(input[c][static_cast<std::size_t>(position)]) - weighted);
    }

    // Original 0x10031ac0. Assembly keeps one extended accumulator across
    // every tap; the decompiler's reordered/unrolled expression is not used.
    Accumulator synthesize(double excitation, int position, Selection selection, int channel) noexcept {
        const auto current = static_cast<std::size_t>(selection.current);
        const auto previous = static_cast<std::size_t>(selection.previous);
        int count = orders[current];
        const double* coefficients = synthesisBanks[current].data();
        if (selection.blend < 1.0 && orders[previous] != 0) {
            count = std::max(count, orders[previous]);
            for (int i = 0; i < count; ++i) {
                const auto tap = static_cast<std::size_t>(i);
                const Accumulator oldWeight = Accumulator{1.0} - selection.blend;
                scratch[tap] = static_cast<double>(
                    static_cast<Accumulator>(synthesisBanks[current][tap]) * selection.blend
                    + static_cast<Accumulator>(synthesisBanks[previous][tap]) * oldWeight);
            }
            coefficients = scratch.data();
        }
        Accumulator sum = excitation;
        int index = position - 1;
        for (int tap = 0; tap < count; ++tap) {
            index = wrap(index);
            const Accumulator product = static_cast<Accumulator>(coefficients[tap])
                * synthesisHistory[static_cast<std::size_t>(channel)][static_cast<std::size_t>(index)];
            sum += product;
            --index;
        }
        synthesisHistory[static_cast<std::size_t>(channel)][static_cast<std::size_t>(position)] =
            static_cast<double>(sum);
        return sum;
    }

    // Original 0x10031910 and its 0x100318c0 latency leaf.
    Accumulator restore(int position, int channel) noexcept {
        const auto current = static_cast<std::size_t>(analysisSelection.current);
        const auto previous = static_cast<std::size_t>(analysisSelection.previous);
        const double* coefficients = analysisBanks[current].data();
        if (analysisSelection.blend < 1.0) {
            for (int i = 0; i < analysisOrder; ++i) {
                const auto tap = static_cast<std::size_t>(i);
                scratch[tap] = static_cast<double>(
                    static_cast<Accumulator>(analysisBanks[current][tap]) * analysisSelection.blend
                    + (Accumulator{1.0} - analysisSelection.blend) * analysisBanks[previous][tap]);
            }
            coefficients = scratch.data();
        }
        const auto c = static_cast<std::size_t>(channel);
        int index = wrap(position - historyOffset);
        Accumulator sum = analysisHistory[c][static_cast<std::size_t>(index)];
        --index;
        for (int tap = 0; tap < analysisOrder; ++tap) {
            index = wrap(index);
            const Accumulator product = static_cast<Accumulator>(coefficients[tap])
                * analysisHistory[c][static_cast<std::size_t>(index)];
            sum -= product;
            --index;
        }
        sum += static_cast<Accumulator>(outputHistory[c]) * emphasis;
        outputHistory[c] = static_cast<double>(sum);
        return sum;
    }

    // Original 0x10031d30. No ring reset or heap/lifecycle work occurs here.
    void rotateBank() noexcept {
        analysisSelection.previous = analysisSelection.current;
        if (++analysisSelection.current == bankCount) analysisSelection.current = 0;
        analysisSelection.blend = 0.0;
        const auto selected = static_cast<std::size_t>(analysisSelection.current);
        synthesisBanks[selected].fill(0.0);
        analysisBanks[selected].fill(0.0);
        orders[selected] = 0;
    }
private:
    static int wrap(int index) noexcept { return index < 0 ? index + ringSize : index; }
};
}
