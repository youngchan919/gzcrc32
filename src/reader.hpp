#pragma once

#include "random.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <memory>
#include <vector>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#endif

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

// At most seven bytes of lookahead survive a refill. A successful read or seek
// reserves the offset range for all subsequent consumes of that buffer.
class Reader {
    FILE* file;
    Source* source = nullptr;
    uint64_t limit = UINT64_MAX;
    std::unique_ptr<uint8_t[]> buf{new uint8_t[READ_CHUNK + 7]};
    size_t pos = 0, end = 0;
    uint64_t fetched = 0; // logical end of the buffer, including seeks
    const bool regular;
    static constexpr size_t probe = READ_CHUNK < 64 ? READ_CHUNK : 64;
    size_t chunk;

    static bool is_regular(FILE* f) {
#ifdef _WIN32
        struct _stat64 s{};
        return _fstat64(_fileno(f), &s) == 0 && (s.st_mode & _S_IFMT) == _S_IFREG;
#else
        struct stat s{};
        return fstat(fileno(f), &s) == 0 && S_ISREG(s.st_mode);
#endif
    }

    bool refill(size_t need) {
        end -= pos;
        std::memmove(buf.get(), data(), end);
        pos = 0;
        while (end < need) {
            size_t n;
            if (source) {
                if (fetched >= limit) return false;
                n = source->read(fetched, buf.get() + end,
                                 size_t(std::min<uint64_t>(chunk, limit - fetched)));
            } else {
                n = std::fread(buf.get() + end, 1, chunk, file);
                if (std::ferror(file)) throw std::runtime_error("input read error");
            }
            if (!n) return false;
            add(fetched, n);
            end += n;
        }
        return true;
    }
public:
    explicit Reader(FILE* f) : file(f),
        regular(is_regular(f)), chunk(regular ? probe : READ_CHUNK) {}
    Reader(Source& f, uint64_t offset, uint64_t stop = UINT64_MAX)
        : file(nullptr), source(&f), limit(stop),
          fetched(offset), regular(true), chunk(READ_CHUNK) {}
    void position(uint64_t offset) {
        if (!source || offset > source->size) throw std::runtime_error("invalid input position");
        if (offset <= fetched && fetched - offset <= end) {
            pos = end - size_t(fetched - offset);
        } else {
            fetched = offset;
            pos = end = 0;
        }
    }
    void probe_header() { chunk = probe; }
    void stream_body() { chunk = READ_CHUNK; }
    uint64_t offset() const { return fetched - available(); }
    size_t available() const { return end - pos; }
    uint8_t* data() { return buf.get() + pos; }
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
    // Only for members with an explicit payload span. The caller must
    // read the trailer afterwards, even when a seek beyond EOF succeeds.
    void skip_payload(uint32_t n) {
        if (n <= available()) {
            consume(n);
            return;
        }
        auto delta = n - uint32_t(available());
        if (source) {
            position(fetched + delta);
            return;
        }
        if (!regular || delta < 4096) {
            stream_body();
            skip(n);
            return;
        }
        // stdio's position already includes our unread buffer.
#ifdef _WIN32
        int rc = _fseeki64(file, delta, SEEK_CUR);
#else
        int rc = fseeko(file, static_cast<off_t>(delta), SEEK_CUR);
#endif
        if (rc != 0) throw std::runtime_error("input seek error");
        add(fetched, delta);
        pos = end = 0;
        chunk = probe; // trailer and next header, without pulling in another body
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
