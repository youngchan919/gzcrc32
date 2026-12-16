#include "segment.hpp"
#include <zlib.h>

namespace gz {
void Expansion::grow(size_t n) {
    if (n > cap - used) throw ExpansionLimit{};
    capacity = std::max(capacity * 2, used + n);
    capacity = std::min(cap, capacity);
    std::unique_ptr<uint16_t[]> larger(new uint16_t[capacity]);
    std::copy_n(symbols.get(), used, larger.get());
    symbols.swap(larger);
}

void Expansion::stored(Reader& in, size_t n) {
    if (n > capacity - used) grow(n);
    while (n) {
        in.require(1);
        size_t take = std::min(n, in.available());
        std::copy_n(in.data(), take, symbols.get() + used);
        in.consume(take);
        used += take;
        n -= take;
    }
}

void Expansion::match(unsigned d, unsigned len) {
    if (len > capacity - used) grow(len);
    const size_t end = used + len;
    if (used < d) {
        linked = true;
        while (used < end && used < d) {
            symbols[used] = uint16_t(256 + 32768 - d + used);
            ++used;
        }
    }
    // Forward order is essential when the destination overlaps the source.
    auto* p = symbols.get();
    for (size_t i = used; i < end; ++i) p[i] = p[i - d];
    used = end;
}

uint32_t Expansion::checksum(const uint8_t* lookup) const {
    uint8_t buf[32768];
    uLong crc = 0;
    for (size_t off = 0; off < used; off += sizeof(buf)) {
        const auto n = std::min(used - off, sizeof(buf));
        auto* p = symbols.get() + off;
        if (lookup) {
            for (size_t i = 0; i < n; ++i) buf[i] = lookup[p[i]];
        } else {
            for (size_t i = 0; i < n; ++i) buf[i] = uint8_t(p[i]);
        }
        crc = crc32(crc, buf, uInt(n));
    }
    return uint32_t(crc);
}

void Expansion::finish() {
    if (!linked) local_crc = checksum(nullptr);
}

uint32_t Expansion::resolve(Dictionary& history) const {
    auto& dict = history.data;
    const auto crc = linked ? checksum(dict.data()) : local_crc;
    // Resolve the entire tail before changing any history entry.
    uint8_t tail[32768];
    const auto n = std::min(used, sizeof(tail));
    for (size_t i = 0; i < n; ++i) tail[i] = dict[symbols[used - n + i]];
    if (n < sizeof(tail)) std::memmove(dict.data() + 256, dict.data() + 256 + n, sizeof(tail) - n);
    std::copy_n(tail, n, dict.end() - n);
    return crc;
}
} // namespace gz
