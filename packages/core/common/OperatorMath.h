#ifndef APEX3_COMMON_OPERATORMATH_H
#define APEX3_COMMON_OPERATORMATH_H

#include <climits>

namespace apex3 {
namespace opmath {

// Integer exponentiation with overflow detection. Returns false when the
// exponent is negative or the exact result does not fit in a signed 64-bit
// integer; callers then fall back to floating-point arithmetic. Kept in one
// shared header so the tree interpreter and the VM produce identical values.
inline bool integerPower(long long base, long long exponent, long long& out) {
    if (exponent < 0) return false;
    // These bases never grow, so a huge exponent must not turn into a huge
    // loop. 0^0 follows the usual programming convention of 1.
    if (base == 0) {
        out = exponent == 0 ? 1 : 0;
        return true;
    }
    if (base == 1) {
        out = 1;
        return true;
    }
    if (base == -1) {
        out = (exponent & 1LL) ? -1 : 1;
        return true;
    }
    // For |base| >= 2 anything above 2^63 overflows a signed 64-bit result,
    // so the loop is bounded to at most 63 multiplications.
    if (exponent > 63) return false;
    const unsigned long long magnitudeBase = base < 0
        ? 0ULL - static_cast<unsigned long long>(base)
        : static_cast<unsigned long long>(base);
    const bool negative = base < 0 && ((exponent & 1LL) != 0);
    const unsigned long long limit = negative
        ? (1ULL << 63)
        : static_cast<unsigned long long>(LLONG_MAX);
    unsigned long long magnitude = 1;
    for (long long i = 0; i < exponent; ++i) {
        if (magnitude > limit / magnitudeBase) return false;
        magnitude *= magnitudeBase;
    }
    out = negative ? static_cast<long long>(0ULL - magnitude)
                   : static_cast<long long>(magnitude);
    return true;
}

// Deterministic 64-bit shifts. Shift counts are masked to 0..63 (matching
// hardware behaviour on the supported x86 builds) so no undefined or
// platform-dependent code path is taken. Right shifts of negative values are
// arithmetic, implemented without relying on implementation-defined behaviour.
inline long long shiftBits(long long value, long long count, bool left) {
    const unsigned int n = static_cast<unsigned int>(
        static_cast<unsigned long long>(count) & 63ULL);
    const unsigned long long bits = static_cast<unsigned long long>(value);
    unsigned long long result = 0;
    if (left) {
        result = bits << n;
    } else if (value < 0 && n != 0) {
        result = ~((~bits) >> n);
    } else {
        result = bits >> n;
    }
    return static_cast<long long>(result);
}

} // namespace opmath
} // namespace apex3

#endif // APEX3_COMMON_OPERATORMATH_H
