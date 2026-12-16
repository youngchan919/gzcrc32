#pragma once
#include "gzip.hpp"

namespace gz {
struct Member {
    uint64_t body;
    uint32_t span;
    bool bgzf;

    bool skippable() const {
        // Each match takes at least two bits and produces <= 258 bytes.
        return span && uint64_t(span) * 1032 <= UINT32_MAX;
    }
    Result finish(Reader& in, Result result, bool verify) const;
};
Member inspect(Reader& in);
Result full_body(Reader& in);
} // namespace gz
