#pragma once
#include "EvoArithmetic.h"
// Research source reconstruction of supplied Evo x86 function 0x10035000.
// The recurrence and state offsets were checked against its x87 instructions.
// This is one filter primitive, not the complete pitch-correction engine.
// It is deliberately outside APEX shipping source/registration.

namespace Apex::EvoResearch {
struct BiquadCoefficients {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
};
struct BiquadHistory {
    double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
};
class BiquadPort final {
public:
    BiquadCoefficients coefficients;
    BiquadHistory history;

    // Original 0x10024400: normalize five coefficients by a0. Preserve the
    // original extended division then binary64 store; caller owns validity.
    void setNormalizedCoefficients(double b0, double b1, double b2,
                                   double a0, double a1, double a2) noexcept {
        const Accumulator denominator = a0;
        coefficients = {static_cast<double>(static_cast<Accumulator>(b0) / denominator),
                        static_cast<double>(static_cast<Accumulator>(b1) / denominator),
                        static_cast<double>(static_cast<Accumulator>(b2) / denominator),
                        static_cast<double>(static_cast<Accumulator>(a1) / denominator),
                        static_cast<double>(static_cast<Accumulator>(a2) / denominator)};
    }

    // Original 0x10024450: initialize histories to the filter's DC response.
    void prime(double input) noexcept {
        const Accumulator numerator = (static_cast<Accumulator>(coefficients.b1)
                                       + coefficients.b0) + coefficients.b2;
        const Accumulator denominator = (static_cast<Accumulator>(coefficients.a1)
                                         + Accumulator{1.0}) + coefficients.a2;
        const double output = static_cast<double>((numerator / denominator) * input);
        history = {input, input, output, output};
    }

    // Original: ECX points to state; a double argument is on the x86 stack.
    // x1/x2/y1/y2 are binary64 at +0x10/+0x18/+0x20/+0x28.
    // b0/b1/b2/a1/a2 are at +0x30/+0x38/+0x40/+0x50/+0x58.
    // x87 retains its result in ST0 after storing rounded binary64 y1.
    // The default extended scalar is platform-specific; bit equivalence
    // requires an independent oracle on that architecture.
    Accumulator process(double input) noexcept {
        const Accumulator previousInput = static_cast<Accumulator>(coefficients.b1) * history.x1;
        const Accumulator currentInput = static_cast<Accumulator>(coefficients.b0) * input;
        const Accumulator olderInput = static_cast<Accumulator>(coefficients.b2) * history.x2;
        const Accumulator previousOutput = static_cast<Accumulator>(coefficients.a1) * history.y1;
        const Accumulator olderOutput = static_cast<Accumulator>(coefficients.a2) * history.y2;
        const Accumulator output = (((currentInput + previousInput) + olderInput)
                                    - previousOutput) - olderOutput;
        history.x2 = history.x1;
        history.x1 = input;
        history.y2 = history.y1;
        history.y1 = static_cast<double>(output);
        return output;
    }
    void reset() noexcept { history = {}; } // Original 0x10024440.
};
}
