#pragma once
#include "reader.hpp"

namespace gz {
struct Result {
    uint32_t crc = 0;
    uint64_t size = 0;
};
uint64_t scan(Reader& input);
uint32_t combine(uint32_t prefix, Result suffix);
Result query(Reader& input, bool verify, uint64_t& member);
} // namespace gz
