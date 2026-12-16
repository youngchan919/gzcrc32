#pragma once
#include "reader.hpp"
#include <fstream>

namespace gz {
// Stream the fixed-size records twice (validation, then scheduling).
// Never allocate based on the declared count or load checkpoint dictionaries.
class Index {
    std::ifstream file;
    bool gzi = false;
    unsigned version = 0;
    uint64_t left = 0, limit = 0;
    uint64_t read(unsigned bytes);
    uint64_t record(uint64_t& raw, uint64_t& windows);
public:
    Index(const char* name, uint64_t compressed);
    bool members() const { return gzi; }
    bool blocks() const { return file.is_open() && !gzi; }
    uint64_t next(); // absolute bit position, or EOF
};
} // namespace gz
