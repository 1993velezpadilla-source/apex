#pragma once

namespace apex {
// Opt-in for native effects that need input history while the host passes
// dry audio through. No output, analysis, allocation or third-party DSP.
struct BypassInputHistory {
    virtual void ingestDryInput(const float* left, const float* right, int frames) noexcept = 0;
protected:
    ~BypassInputHistory() = default;
};
}
