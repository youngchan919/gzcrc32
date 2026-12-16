#include "gzip.hpp"
#include <cstdio>

int main() {
    gz::uint64_t value = UINT64_MAX - 1;
    gz::add(value, 1);
    if (value != UINT64_MAX) return 1;
    try {
        gz::add(value, 1);
        return 1;
    } catch (const std::overflow_error&) {
        if (value != UINT64_MAX) return 1;
    }

    // Reference values from zlib 1.3.1 crc32_combine64. Lengths above
    // INT64_MAX were split into signed chunks with an intermediate CRC of 0.
    struct Case { gz::uint64_t size; gz::uint32_t crc; };
    constexpr Case cases[] = {
        {1, 0xf5012259}, {1ULL << 31, 0x47562946},
        {1ULL << 32, 0xf5012259}, {(1ULL << 32) + 1, 0xce23fa0a},
        {INT64_MAX, 0x53f98ec0}, {1ULL << 63, 0x47562946},
        {UINT64_MAX, 0xb9f9b979}
    };
    for (auto test : cases) {
        if (gz::combine(0x12345678, {0xabcdef01, test.size}) != test.crc) {
            std::fputs("portable CRC combination failed\n", stderr);
            return 1;
        }
    }
}
