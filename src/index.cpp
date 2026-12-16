#include "index.hpp"

namespace gz {
uint64_t Index::read(unsigned bytes) {
    unsigned char buf[8];
    if (!file.read(reinterpret_cast<char*>(buf), bytes))
        throw std::runtime_error("truncated index");
    uint64_t value = 0;
    for (unsigned i = 0; i < bytes; ++i) value |= uint64_t(buf[i]) << (8 * i);
    return value;
}

uint64_t Index::record(uint64_t& raw, uint64_t& windows) {
    const auto offset = read(8);
    raw = read(8);
    const auto back = gzi ? 0 : read(1);
    if (offset > limit / 8 || back > 7 || back > offset * 8)
        throw std::runtime_error("invalid index position");
    if (!gzi && version) {
        auto flag = read(1);
        if (flag > 1) throw std::runtime_error("invalid index dictionary flag");
        add(windows, flag);
    }
    return offset * 8 - back;
}

Index::Index(const char* name, uint64_t compressed) : limit(compressed * 8) {
    if (!name) return;
    file.open(name, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("cannot open index");
    const auto length = file.tellg();
    if (length < 8) throw std::runtime_error("index too short");
    file.seekg(0);
    char magic[5];
    if (!file.read(magic, 5)) throw std::runtime_error("cannot read index");
    gzi = std::memcmp(magic, "GZIDX", 5) != 0;
    uint64_t max_raw = UINT64_MAX;
    if (gzi) {
        file.seekg(0);
        left = read(8);
    } else {
        version = unsigned(read(1));
        if (version > 1 || read(1) != 0 || read(8) != compressed)
            throw std::runtime_error("incompatible GZIDX version, flags or file size");
        max_raw = read(8);
        read(4); // spacing
        if (read(4) != 32768) throw std::runtime_error("unsupported GZIDX window");
        left = read(4);
    }
    const auto begin = file.tellg();
    const auto bytes = uint64_t(length - begin);
    const unsigned width = gzi ? 16 : 17 + version;
    if (left > bytes / width) throw std::runtime_error("invalid index record count");
    uint64_t prev = 0, prev_raw = 0;
    uint64_t windows = !gzi && !version && left ? left - 1 : 0;
    for (uint64_t i = 0; i < left; ++i) {
        uint64_t raw;
        auto bit = record(raw, windows);
        if ((i && bit <= prev) || raw < prev_raw || raw > max_raw)
            throw std::runtime_error("invalid index ordering or size");
        prev = bit;
        prev_raw = raw;
    }
    if (bytes - left * width != windows * 32768)
        throw std::runtime_error("incorrect index size");
    file.seekg(begin);
}

uint64_t Index::next() {
    if (!left) return limit;
    --left;
    uint64_t raw, windows = 0;
    return record(raw, windows);
}
} // namespace gz
