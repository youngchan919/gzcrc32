#include "gzip.hpp"
#include <zlib.h>

namespace gz {
namespace {
void header(Reader& in) {
    in.require(8);
    const auto* p = in.data();
    if (p[0] != 31 || p[1] != 139) throw std::runtime_error("expected gzip magic");
    if (p[2] != 8) throw std::runtime_error("unsupported compression method");
    unsigned flags = p[3];
    if (flags & 224) throw std::runtime_error("reserved gzip flags");
    uLong crc = (flags & 2) ? crc32(0, p, 8) : 0;
    in.consume(8);
    auto field = [&]() {
        uint8_t b = in.byte();
        if (flags & 2) crc = crc32(crc, &b, 1);
        return b;
    };
    field(); // XFL
    field(); // OS
    if (flags & 4) {
        unsigned length = field();
        length |= unsigned(field()) << 8;
        for (unsigned i = 0; i < length; ++i) field();
    }
    for (unsigned mask : {8u, 16u}) {
        if (flags & mask) while (field() != 0) {}
    }
    if ((flags & 2) && in.little(2) != (crc & 0xffff))
        throw std::runtime_error("header CRC mismatch");
}

Result quick(Reader& in) {
    header(in);
    uint64_t size = scan(in);
    uint32_t crc = in.little(4);
    if (in.little(4) != uint32_t(size)) throw std::runtime_error("ISIZE mismatch");
    if (!size && crc) throw std::runtime_error("nonzero CRC for empty member");
    return {crc, size};
}

// zlib validates the gzip header, payload CRC and ISIZE. Its total_out
// can wrap on LLP64, so account for each output buffer independently.
class Verifier {
    z_stream stream{};
    std::vector<uint8_t> output;
public:
    explicit Verifier(bool active) : output(active ? 131072 : 0) {
        if (active && inflateInit2(&stream, 31) != Z_OK)
            throw std::runtime_error("cannot initialize zlib");
    }
    ~Verifier() { if (stream.state) inflateEnd(&stream); }
    Verifier(const Verifier&) = delete;
    Verifier& operator=(const Verifier&) = delete;

    Result read(Reader& in) {
        if (inflateReset(&stream) != Z_OK) throw std::runtime_error("zlib reset failed");
        uint64_t size = 0;
        for (;;) {
            in.require(1);
            auto count = static_cast<uInt>(in.available());
            stream.next_in = in.data();
            stream.avail_in = count;
            stream.next_out = output.data();
            stream.avail_out = static_cast<uInt>(output.size());
            int ret = inflate(&stream, Z_NO_FLUSH);
            in.consume(count - stream.avail_in);
            add(size, output.size() - stream.avail_out);
            if (ret == Z_STREAM_END) return {uint32_t(stream.adler), size};
            if (ret != Z_OK)
                throw std::runtime_error(stream.msg ? stream.msg : "inflate failed");
        }
    }
};
}

Result query(Reader& in, bool verify, uint64_t& member) {
    Verifier verifier(verify);
    Result total;
    do {
        add(member, 1);
        Result part = verify ? verifier.read(in) : quick(in);
        add(total.size, part.size);
        total.crc = combine(total.crc, part);
    } while (in.more());
    return total;
}
} // namespace gz
