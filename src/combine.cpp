#include "gzip.hpp"
#include <zlib.h>

namespace gz {
namespace {
// Reflected IEEE polynomial. Bit 31 represents the coefficient of x^0.
uint32_t multiply(uint32_t a, uint32_t b) {
    uint32_t product = 0;
    while (a) {
        if (a >> 31) product ^= b;
        a <<= 1;
        b = (b >> 1) ^ ((b & 1u) ? 0xedb88320u : 0u);
    }
    return product;
}
}

uint32_t combine(uint32_t prefix, Result suffix) {
    if (prefix == 0) return suffix.crc;
#ifdef HAVE_COMBINE64
    if (suffix.size <= INT64_MAX)
        return uint32_t(crc32_combine64(prefix, suffix.crc, z_off64_t(suffix.size)));
#elif defined(HAVE_WIDE_COMBINE)
    if (suffix.size <= INT64_MAX)
        return uint32_t(crc32_combine(prefix, suffix.crc, z_off_t(suffix.size)));
#endif
    // Advance the prefix by x^(8 * suffix.size), without forming 8 * size.
    uint32_t power = 1u << 23;
    for (auto n = suffix.size; n; n >>= 1) {
        if (n & 1) prefix = multiply(prefix, power);
        power = multiply(power, power);
    }
    return prefix ^ suffix.crc;
}
} // namespace gz
