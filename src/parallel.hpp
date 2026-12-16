#pragma once
#include "gzip.hpp"

namespace gz {
struct Stats {
    unsigned threads = 1;
    uint64_t workers = 0, member_workers = 0, pieces = 0, indexed = 0, independent = 0;
    uint64_t missed = 0, serial = 0, resolved = 0;
    void print() const;
};

Result parallel(Source& source, bool verify, unsigned threads, const char* index,
                uint64_t& member, uint64_t& offset, Stats& stats);
} // namespace gz
