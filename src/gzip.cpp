#include "members.hpp"
#include <zlib.h>

namespace gz {
namespace {
enum class Layout { ordinary, bgzf, pgzip, mgzip };

struct Hint {
    Layout layout = Layout::ordinary;
    uint32_t length = 0;

    uint32_t payload(uint64_t header_bytes) const {
        if (layout == Layout::ordinary) return 0;
        if (layout == Layout::mgzip) {
            if (length < 2) throw std::runtime_error("invalid MZ payload length");
            return length;
        }
        // BC and IG include the full variable-sized header and trailer.
        if (length < 10 || header_bytes > length - 10)
            throw std::runtime_error("member too small for header, body and trailer");
        return length - uint32_t(header_bytes) - 8;
    }
};

// Walk bounded RFC 1952 subfields. Opaque extras are legal in the wild.
// Neither an embedded signature nor a partial match authorizes skipping.
template<class Field>
Hint extra(Field& byte) {
    auto little = [&](unsigned n) {
        uint32_t value = 0;
        for (unsigned i = 0; i < n; ++i) value |= uint32_t(byte()) << (8 * i);
        return value;
    };
    const unsigned xlen = little(2);
    unsigned left = xlen;
    Hint hint;
    while (left >= 4) {
        const auto a = byte();
        const auto b = byte();
        const unsigned n = little(2);
        left -= 4;
        if (n > left) {
            for (unsigned i = 0; i < left; ++i) byte();
            return {};
        }
        if (a == 'B' && b == 'C' && n == 2) {
            if (hint.layout != Layout::ordinary)
                throw std::runtime_error("duplicate BGZF size field");
            hint = {Layout::bgzf, little(2) + 1};
        } else if (xlen == 8 && n == 4 && a == 'I' && b == 'G') {
            hint = {Layout::pgzip, little(4)};
        } else if (xlen == 8 && n == 4 && a == 'M' && b == 'Z') {
            hint = {Layout::mgzip, little(4)};
        } else {
            for (unsigned i = 0; i < n; ++i) byte();
        }
        left -= n;
    }
    if (left) {
        for (unsigned i = 0; i < left; ++i) byte();
        return {};
    }
    return hint;
}

Hint header(Reader& in) {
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
    Hint hint;
    if (flags & 4) hint = extra(field);
    for (unsigned mask : {8u, 16u}) {
        if (flags & mask) while (field() != 0) {}
    }
    if ((flags & 2) && in.little(2) != (crc & 0xffff))
        throw std::runtime_error("header CRC mismatch");
    return hint;
}

// Inflate raw DEFLATE after parsing the common header. Count each output
// buffer independently of zlib's platform-dependent total_out.
class Verifier {
    z_stream stream{};
    std::vector<uint8_t> output;
public:
    explicit Verifier(bool active) : output(active ? 131072 : 0) {
        if (active && inflateInit2(&stream, -15) != Z_OK)
            throw std::runtime_error("cannot initialize zlib");
    }
    ~Verifier() { if (stream.state) inflateEnd(&stream); }
    Verifier(const Verifier&) = delete;
    Verifier& operator=(const Verifier&) = delete;

    Result read(Reader& in) {
        if (inflateReset(&stream) != Z_OK) throw std::runtime_error("zlib reset failed");
        Result result;
        for (;;) {
            in.require(1);
            auto count = static_cast<uInt>(in.available());
            stream.next_in = in.data();
            stream.avail_in = count;
            stream.next_out = output.data();
            stream.avail_out = static_cast<uInt>(output.size());
            int ret = inflate(&stream, Z_NO_FLUSH);
            in.consume(count - stream.avail_in);
            auto produced = static_cast<uInt>(output.size()) - stream.avail_out;
            add(result.size, produced);
            result.crc = uint32_t(crc32(result.crc, output.data(), produced));
            if (ret == Z_STREAM_END) return result;
            if (ret != Z_OK)
                throw std::runtime_error(stream.msg ? stream.msg : "inflate failed");
        }
    }
};

Result read_member(Reader& in, Verifier* verify) {
    auto meta = inspect(in);
    Result result;
    if (!verify && meta.skippable()) {
        in.skip_payload(meta.span);
    } else {
        in.stream_body();
        if (verify) result = verify->read(in);
        else result.size = scan(in);
    }
    return meta.finish(in, result, verify != nullptr);
}
}

Member inspect(Reader& in) {
    const auto start = in.offset();
    const auto hint = header(in);
    return {in.offset(), hint.payload(in.offset() - start), hint.layout == Layout::bgzf};
}

Result full_body(Reader& in) {
    Verifier verifier(true);
    return verifier.read(in);
}

Result Member::finish(Reader& in, Result result, bool verify) const {
    if (span && in.offset() - body != span)
        throw std::runtime_error("compressed size disagrees with extra field");
    const bool skip = !verify && skippable();
    const auto crc = in.little(4);
    const auto isize = in.little(4);
    if (skip) {
        if (isize > uint64_t(span) * 1032) throw std::runtime_error("impossible expansion size");
        result.size = isize;
    } else if (isize != uint32_t(result.size)) {
        throw std::runtime_error("ISIZE mismatch");
    }
    if (bgzf && result.size > 65536)
        throw std::runtime_error("BGZF block exceeds 64 KiB");
    if (!result.size && crc) throw std::runtime_error("nonzero CRC for empty member");
    if (verify && result.crc != crc) throw std::runtime_error("payload CRC mismatch");
    return {crc, result.size};
}

Result query(Reader& in, bool verify, uint64_t& member) {
    Verifier verifier(verify);
    Result total;
    do {
        add(member, 1);
        Result part = read_member(in, verify ? &verifier : nullptr);
        add(total.size, part.size);
        total.crc = combine(total.crc, part);
    } while (in.more());
    return total;
}
} // namespace gz
