#include "segment.hpp"

namespace gz {
namespace {
// Peek from the current byte, keeping the trailer in the same reader.
// Even the last bit of a valid block has eight trailer bytes behind it.
// A length/distance pair needs at most 15 + 5 + 15 + 13 = 48 bits.
class Bits {
    Reader& in;
    unsigned bit = 0;
public:
    explicit Bits(Reader& r, unsigned low = 0) : in(r), bit(low) {}
    unsigned low() const { return bit; }
    uint64_t peek() {
        in.require(8);
        uint64_t v;
#if defined(_WIN32) || (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
        std::memcpy(&v, in.data(), 8);
#else
        v = 0;
        for (unsigned i = 0; i < 8; ++i) v |= uint64_t(in.data()[i]) << (8 * i);
#endif
        return v >> bit;
    }
    void drop(unsigned n) {
        bit += n;
        in.consume(bit >> 3);
        bit &= 7;
    }
    unsigned take(unsigned n) {
        unsigned value = unsigned(peek()) & ((1u << n) - 1);
        drop(n);
        return value;
    }
    void align() {
        if (bit) in.consume(1);
        bit = 0;
    }
};

struct Entry {
    uint16_t code;
    uint8_t bits; // zero marks an invalid code or a link to a subtable
};

enum class Kind { lengths, literals, distances };

template<unsigned Root>
class Tree {
    static constexpr unsigned width = 1u << Root;
    static constexpr unsigned tail = 1u << (15 - Root);
    Entry first[width];
    // Each prefix can own one full suffix table. Only touched prefixes
    // cost initialization, and a complete tree fills every used slot.
    Entry second[1u << 15];

public:
    void build(const uint8_t* lens, unsigned count, Kind kind) {
        unsigned hist[16]{};
        for (unsigned i = 0; i < count; ++i) ++hist[lens[i]];
        unsigned used = count - hist[0];
        int free = 1;
        unsigned next[16]{};
        for (unsigned n = 1; n <= 15; ++n) {
            next[n] = (1u << n) - 2u * unsigned(free);
            free = 2 * free - int(hist[n]);
            if (free < 0) throw std::runtime_error("oversubscribed Huffman tree");
        }
        bool singleton = hist[1] == 1 && used == 1;
        bool empty_distance = kind == Kind::distances && !used;
        if (free && (kind == Kind::lengths || !(singleton || empty_distance)))
            throw std::runtime_error("incomplete Huffman tree");

        std::fill_n(first, width, Entry{0, 0});
        unsigned tables = 0;
        for (unsigned sym = 0; sym < count; ++sym) {
            unsigned n = lens[sym];
            if (!n) continue;
            unsigned canonical = next[n]++;
            unsigned index = 0;
            for (unsigned j = 0; j < n; ++j) {
                index = 2 * index + (canonical & 1);
                canonical >>= 1;
            }
            Entry leaf{uint16_t(sym), uint8_t(n)};
            if (n <= Root) {
                for (unsigned i = index; i < width; i += 1u << n) first[i] = leaf;
            } else {
                Entry& link = first[index & (width - 1)];
                if (!link.code) link.code = uint16_t(++tables);
                auto* row = second + (link.code - 1u) * tail;
                for (unsigned i = index >> Root; i < tail; i += 1u << (n - Root))
                    row[i] = leaf;
            }
        }
    }

    Entry decode(uint64_t word) const {
        Entry e = first[word & (width - 1)];
        if (e.bits) return e;
        if (!e.code) throw std::runtime_error("invalid Huffman symbol");
        return second[(e.code - 1u) * tail + ((word >> Root) & (tail - 1))];
    }
};

struct Codes {
    Tree<10> lit;
    Tree<8> dist;

    void fixed() {
        uint8_t lengths[288];
        std::fill_n(lengths, 144, 8);
        std::fill_n(lengths + 144, 112, 9);
        std::fill_n(lengths + 256, 24, 7);
        std::fill_n(lengths + 280, 8, 8);
        lit.build(lengths, 288, Kind::literals);
        std::fill_n(lengths, 32, 5);
        dist.build(lengths, 32, Kind::distances);
    }

    void dynamic(Bits& bits) {
        unsigned nl = 257 + bits.take(5);
        unsigned nd = 1 + bits.take(5);
        unsigned nc = 4 + bits.take(4);
        if (nl > 286 || nd > 30) throw std::runtime_error("too many Huffman symbols");
        constexpr unsigned order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        uint8_t meta[19]{};
        for (unsigned i = 0; i < nc; ++i) meta[order[i]] = uint8_t(bits.take(3));
        Tree<7> alphabet;
        alphabet.build(meta, 19, Kind::lengths);
        uint8_t lengths[286 + 30];
        for (unsigned i = 0; i < nl + nd;) {
            Entry e = alphabet.decode(bits.peek());
            bits.drop(e.bits);
            unsigned repeat = 1;
            uint8_t value = 0;
            if (e.code < 16) value = uint8_t(e.code);
            else if (e.code == 16) {
                if (!i) throw std::runtime_error("no previous code length");
                value = lengths[i - 1];
                repeat = 3 + bits.take(2);
            } else if (e.code == 17) repeat = 3 + bits.take(3);
            else repeat = 11 + bits.take(7);
            if (repeat > nl + nd - i) throw std::runtime_error("code length repeat overflow");
            std::fill_n(lengths + i, repeat, value);
            i += repeat;
        }
        if (!lengths[256]) throw std::runtime_error("missing end-of-block code");
        lit.build(lengths, nl, Kind::literals);
        dist.build(lengths + nl, nd, Kind::distances);
    }
};

const Codes& fixed_codes() {
    struct Fixed : Codes { Fixed() { fixed(); } };
    static const Fixed codes;
    return codes;
}

template<bool Partial, bool Expand>
void compressed(Bits& bits, const Codes& codes, Segment& result) {
    auto& size = result.size;
    constexpr unsigned base[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
                                 35,43,51,59,67,83,99,115,131,163,195,227,258};
    constexpr unsigned extra[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,
                                  4,4,4,4,5,5,5,5,0};
    for (;;) {
        uint64_t word = bits.peek();
        Entry lit = codes.lit.decode(word);
        if (lit.code < 256) {
            // Reuse the window for a run of literals. There are at least
            // 57 bits available, and each lookup may need up to 15.
            if constexpr (Expand) result.output->literal(lit.code);
            unsigned consumed = lit.bits;
            unsigned literals = 1;
            while (consumed <= 42) {
                word >>= lit.bits;
                lit = codes.lit.decode(word);
                if (lit.code >= 256) break;
                if constexpr (Expand) result.output->literal(lit.code);
                consumed += lit.bits;
                ++literals;
            }
            bits.drop(consumed);
            add(size, literals);
            continue;
        }
        if (lit.code == 256) {
            bits.drop(lit.bits);
            return;
        }
        if (lit.code > 285) throw std::runtime_error("reserved length symbol");
        unsigned idx = lit.code - 257;
        unsigned n = lit.bits + extra[idx];
        unsigned length = base[idx] + (unsigned(word >> lit.bits) & ((1u << extra[idx]) - 1));
        Entry d = codes.dist.decode(word >> n);
        n += d.bits;
        if (d.code > 29) throw std::runtime_error("reserved distance symbol");
        unsigned k = d.code < 4 ? 0 : d.code / 2u - 1;
        unsigned start = d.code < 4 ? d.code : (2u + (d.code & 1u)) << k;
        unsigned distance = 1 + start + (unsigned(word >> n) & ((1u << k) - 1));
        if (distance > size) {
            if constexpr (Partial)
                result.required = std::max(result.required, distance - unsigned(size));
            else throw std::runtime_error("distance exceeds member history");
        }
        if constexpr (Expand) result.output->match(distance, length);
        bits.drop(n + k);
        add(size, length);
    }
}
}

template<bool Partial, bool Expand>
static Segment blocks(Reader& in, uint64_t start, uint64_t stop) {
    Bits bits(in, unsigned(start & 7));
    Codes dynamic;
    Segment result;
    result.start = start;
    if constexpr (Expand) result.output = std::make_unique<Expansion>();
    do {
        const auto block = bits.take(3);
        switch (block >> 1) {
        case 0: {
            bits.align();
            unsigned len = in.little(2);
            if ((len ^ in.little(2)) != 65535) throw std::runtime_error("bad LEN/NLEN");
            if constexpr (Expand) result.output->stored(in, len);
            else in.skip(len);
            add(result.size, len);
            break;
        }
        case 1: compressed<Partial, Expand>(bits, fixed_codes(), result); break;
        case 2:
            dynamic.dynamic(bits);
            compressed<Partial, Expand>(bits, dynamic, result);
            break;
        default: throw std::runtime_error("reserved DEFLATE block type");
        }
        result.final = (block & 1) != 0;
        if constexpr (Partial) {
            result.end = in.offset() * 8 + bits.low();
            if (result.end >= stop) break;
            if constexpr (Expand) {
                if (result.size >= Expansion::cap / 2) break;
            }
        }
    } while (!result.final);
    if constexpr (!Partial) bits.align();
    if constexpr (Expand) result.output->finish();
    return result;
}

uint64_t scan(Reader& in) {
    return blocks<false, false>(in, 0, 0).size;
}

Segment decode(Reader& in, uint64_t start, uint64_t stop, bool verify) {
    in.position(start / 8);
    if (verify) return blocks<true, true>(in, start, stop);
    return blocks<true, false>(in, start, stop);
}
} // namespace gz
