#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace gz {
using std::uint8_t;
using std::uint16_t;
using std::uint32_t;
using std::uint64_t;

inline void add(uint64_t& value, uint64_t delta) {
    if (delta > UINT64_MAX - value)
        throw std::overflow_error("64-bit counter overflow");
    value += delta;
}

// At most seven bytes of lookahead survive a refill. A successful read
// reserves the offset range for all subsequent consumes of that buffer.
class Reader {
    FILE* file;
    std::vector<uint8_t> buf;
    size_t pos = 0, end = 0;
    uint64_t fetched = 0;

    bool refill(size_t need) {
        end -= pos;
        std::memmove(buf.data(), data(), end);
        pos = 0;
        while (end < need) {
            size_t n = std::fread(buf.data() + end, 1, READ_CHUNK, file);
            if (std::ferror(file)) throw std::runtime_error("input read error");
            if (!n) return false;
            add(fetched, n);
            end += n;
        }
        return true;
    }
public:
    explicit Reader(FILE* f) : file(f), buf(READ_CHUNK + 7) {}
    uint64_t offset() const { return fetched - available(); }
    size_t available() const { return end - pos; }
    uint8_t* data() { return buf.data() + pos; }
    bool more() { return available() || refill(1); }
    void require(size_t need) {
        if (available() < need && !refill(need))
            throw std::runtime_error("unexpected end of input");
    }
    void consume(size_t n) { pos += n; } // n <= available()
    uint8_t byte() {
        require(1);
        return buf[pos++];
    }
    uint32_t little(unsigned bytes) {
        uint32_t value = 0;
        for (unsigned i = 0; i < bytes; ++i)
            value |= uint32_t(byte()) << (8 * i);
        return value;
    }
    void skip(size_t n) {
        while (n) {
            require(1);
            size_t step = std::min(n, available());
            consume(step);
            n -= step;
        }
    }
};
} // namespace gz
