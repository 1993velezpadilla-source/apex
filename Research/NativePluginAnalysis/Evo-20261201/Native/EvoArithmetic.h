#pragma once
#include <limits>

namespace Apex::EvoResearch {
// Explicit experimental scalar for reproducing the original x87 PC53 path
// on targets whose long double is not x87 extended. No FP control mutation.
#if defined(APEX_EVO_BINARY64) && APEX_EVO_BINARY64
using Accumulator = double;
static_assert(std::numeric_limits<Accumulator>::is_iec559
              && std::numeric_limits<Accumulator>::digits == 53);
#else
using Accumulator = long double;
#endif
}
