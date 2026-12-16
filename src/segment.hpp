#pragma once
#include "gzip.hpp"
#include <array>
#include <memory>

namespace gz {
struct ExpansionLimit {};

// Entries 0..255 map literals to themselves. Higher indices select a
// resolved byte from the preceding 32 KiB (oldest to newest).
struct Dictionary {
    std::array<uint8_t, 256 + 32768> data{};
    Dictionary() {
        for (unsigned i = 0; i < 256; ++i) data[i] = uint8_t(i);
    }
};

// Only the parallel verifier materializes symbols. A match can propagate
// a reference to an earlier segment across arbitrary overlapping copies.
class Expansion {
    static constexpr size_t initial = 16384;
    std::unique_ptr<uint16_t[]> symbols{new uint16_t[initial]};
    size_t used = 0, capacity = initial;
    bool linked = false;
    uint32_t local_crc = 0;
    void grow(size_t n);
    uint32_t checksum(const uint8_t* lookup) const;
public:
    static constexpr size_t cap = 4u << 20;
    void literal(unsigned value) {
        if (used == capacity) grow(1);
        symbols[used++] = uint16_t(value);
    }
    void stored(Reader& in, size_t n);
    void match(unsigned distance, unsigned length);
    void finish();
    uint32_t resolve(Dictionary& history) const;
};

struct Segment {
    uint64_t start = 0, end = 0; // absolute bit offsets, before final padding
    uint64_t size = 0;
    unsigned required = 0;
    bool final = false;
    std::unique_ptr<Expansion> output;
};

Segment decode(Reader& in, uint64_t start, uint64_t stop, bool verify);
} // namespace gz
