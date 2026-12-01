#pragma once
#include "EvoArithmetic.h"
// Research reconstruction of four supplied Evo LPC coefficient routines.
// This is not the analysis-window builder or the complete pitch detector.
#include <cmath>
#include <cstdint>

namespace Apex::EvoResearch {
struct LpcAnalysisPort final {
    // Original 0x10035060. Buffers must cover order entries, correlation
    // order+1; valid nonnegative orders are bounded by the caller to 110.
    static std::uint8_t solveAutocorrelation(int order, const double* correlation,
                                            double* coefficients, double* reflection,
                                            double* scratch) noexcept {
        std::uint8_t errorCode = order < 1 ? 1 : 0;
        if (correlation[0] <= 0.0) errorCode = static_cast<std::uint8_t>(errorCode + 2);
        if (errorCode != 0) return errorCode;
        Accumulator error = correlation[0];
        for (int i = 0; i < order; ++i) {
            Accumulator sum = Accumulator{0.0};
            for (int j = 0; j < i; ++j)
                sum += static_cast<Accumulator>(coefficients[j]) * correlation[i-j];
            const Accumulator next = (static_cast<Accumulator>(correlation[i+1]) - sum) / error;
            reflection[i] = static_cast<double>(next);
            if (std::abs(next) >= Accumulator{1.0}) return 4;
            scratch[i] = static_cast<double>(next);
            for (int j = 0; j < i; ++j)
                scratch[j] = static_cast<double>(static_cast<Accumulator>(coefficients[j])
                    - static_cast<Accumulator>(coefficients[i-j-1]) * reflection[i]);
            for (int j = 0; j <= i; ++j) coefficients[j] = scratch[j];
            const Accumulator stored = reflection[i];
            error = (Accumulator{1.0} - stored * stored) * error;
        }
        return 0;
    }

    // Original 0x10035300: cumulative reflection-to-gain transform.
    static void reflectionToGain(int order, const double* reflection, double* gain) noexcept {
        Accumulator product = Accumulator{1.0};
        for (int i = 0; i < order; ++i) {
            const Accumulator value = reflection[i];
            product = ((Accumulator{1.0} - value) / (value + Accumulator{1.0})) * product;
            gain[i] = static_cast<double>(product);
        }
    }

    // Original 0x100353c0.
    static void gainToReflection(int order, double* reflection, const double* gain) noexcept {
        Accumulator previous = Accumulator{1.0};
        for (int i = 0; i < order; ++i) {
            const Accumulator current = gain[i];
            reflection[i] = static_cast<double>((previous - current) / (current + previous));
            previous = current;
        }
    }

    // Original 0x10035480. Preserve binary64 writes after each recursion.
    static void reflectionToCoefficients(int order, const double* reflection,
                                         double* coefficients, double* scratch) noexcept {
        for (int i = 0; i < order; ++i) {
            scratch[i] = reflection[i];
            for (int j = 0; j < i; ++j)
                scratch[j] = static_cast<double>(static_cast<Accumulator>(coefficients[j])
                    - static_cast<Accumulator>(coefficients[i-j-1]) * reflection[i]);
            for (int j = 0; j <= i; ++j) coefficients[j] = scratch[j];
        }
    }
};
}
