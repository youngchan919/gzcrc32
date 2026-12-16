#include "parallel.hpp"
#include "index.hpp"
#include "members.hpp"
#include "pool.hpp"
#include "segment.hpp"
#include <cinttypes>
#include <chrono>
#include <deque>
#include <optional>

namespace gz {
namespace {
constexpr uint64_t spacing = 512 * 1024 * 8; // bits
constexpr size_t search_bytes = 96 * 1024;

// Test the small code-length alphabet's Kraft sum before constructing
// any decode table. Seven is its maximum code length.
bool plausible(const uint8_t* p, unsigned shift) {
    unsigned header = unsigned(p[0]) | unsigned(p[1]) << 8 | unsigned(p[2]) << 16;
    header >>= shift;
    if ((header & 6) != 4 || ((header & 1) && shift) ||
        ((header >> 3) & 31) > 29 || ((header >> 8) & 31) > 29)
        return false;
    const unsigned count = 4 + ((header >> 13) & 15);
    unsigned sum = 0;
    for (unsigned j = 0, pos = shift + 17; j < count; ++j, pos += 3) {
        const auto* b = p + pos / 8;
        unsigned len = ((unsigned(b[0]) | unsigned(b[1]) << 8) >> (pos & 7)) & 7;
        if (len) sum += 128u >> len;
        if (sum > 128) return false;
    }
    return sum == 128;
}

struct Guess {
    Segment piece;
    unsigned worker = 0;
    bool indexed = false;
};

// Guesses are disposable. The caller must reach exactly the same bit
// position through a continuous sequence of blocks before using a result.
Guess speculate(Source& src, uint64_t lo, uint64_t hi, bool indexed, bool verify, unsigned id) {
    // Bound work on a false candidate, including a missing end-of-block.
    const auto limit = std::min(src.size, std::min(hi / 8 + 131072, lo / 8 + 2097152));
    Reader reader(src, lo / 8, limit);
    auto attempt = [&](uint64_t bit) -> Guess {
        try {
            return {decode(reader, bit, hi, verify), id, indexed};
        } catch (const std::runtime_error&) {
            return {};
        } catch (const ExpansionLimit&) {
            return {};
        }
    };
    if (indexed) return attempt(lo);
    const auto count = size_t(std::min<uint64_t>(search_bytes, (hi - lo) / 8));
    std::vector<uint8_t> bytes(count + 11);
    auto got = src.read(lo / 8, bytes.data(), bytes.size());
    unsigned trials = 0;
    for (size_t i = 0; i < count && i + 11 <= got; ++i) {
        const auto* p = bytes.data() + i;
        // Stored blocks following other stored blocks start byte-aligned.
        // Ambiguous padding and fixed trees are left to the connected parser.
        bool stored = p[0] == 0 && (p[1] ^ p[3]) == 255 && (p[2] ^ p[4]) == 255;
        for (unsigned bit = 0; bit < 8; ++bit) {
            if (!(stored && !bit) && !plausible(p, bit)) continue;
            auto candidate = attempt(lo + i * 8 + bit);
            if (candidate.piece.end) return candidate;
            if (++trials == 256) return {};
        }
    }
    return {};
}

struct Job {
    uint64_t target;
    std::future<Guess> future;
};

void append(Result& total, Result part) {
    add(total.size, part.size);
    total.crc = combine(total.crc, part);
}

class Segments {
    Source& src;
    Pool& pool;
    Index& index;
    Stats& stats;
    const bool verify;
    const uint64_t eof;
    uint64_t checkpoint, next;
    std::deque<Job> jobs;
    std::optional<Guess> ready;
    // The required-history check prevents references into a prior member.
    Dictionary history;

    void fill(uint64_t cursor) {
        const auto depth = verify ? std::min(16u, stats.threads) : stats.threads;
        while (jobs.size() < depth && next < eof) {
            const auto target = next;
            const bool indexed = target == checkpoint;
            if (indexed) checkpoint = index.next();
            // Sparse external indexes may have much wider spacing than
            // the speculation budget. Fill long gaps with ordinary probes.
            next = checkpoint;
            if (checkpoint == eof || checkpoint - target > 3 * spacing)
                next = eof - target <= spacing ? checkpoint : target - target % 8 + spacing;
            if (target < cursor) continue;
            jobs.push_back({target, pool.submit(
                [&s = src, target, stop = next, indexed, v = verify](unsigned id) {
                    return speculate(s, target, stop, indexed, v, id);
                })});
        }
    }

    Segment step(Reader& in, uint64_t cursor) {
        for (;;) {
            if (ready) {
                const auto start = ready->piece.start;
                if (start == cursor) {
                    auto guess = std::move(*ready);
                    ready.reset();
                    stats.workers |= uint64_t(1) << guess.worker;
                    ++stats.pieces;
                    if (guess.indexed) ++stats.indexed;
                    return std::move(guess.piece);
                }
                if (start > cursor) return decode(in, cursor, start, verify);
                ready.reset();
                ++stats.missed;
            }
            // Advancing past a cut is legal only by decoding a complete
            // block. A false start behind that cursor was never a boundary.
            fill(cursor);
            if (jobs.empty() || cursor < jobs.front().target)
                return decode(in, cursor, jobs.empty() ? eof : jobs.front().target, verify);
            if (jobs.front().future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                pool.help();
            auto guess = jobs.front().future.get();
            jobs.pop_front();
            if (guess.piece.end) ready.emplace(std::move(guess));
            else ++stats.missed;
        }
    }
public:
    Segments(Source& file, Pool& p, Index& idx, Stats& st, bool v)
        : src(file), pool(p), index(idx), stats(st), verify(v), eof(src.size * 8),
          checkpoint(idx.blocks() ? idx.next() : eof),
          next(std::min(checkpoint, spacing)) {}

    Result body(Reader& in) {
        const auto begin = in.offset();
        auto cursor = begin * 8;
        Result result;

        try {
            for (;;) {
                auto piece = step(in, cursor);
                if (piece.required > result.size)
                    throw std::runtime_error("distance exceeds member history");
                if (verify) {
                    if (piece.required) add(stats.resolved, piece.size);
                    append(result, {piece.output->resolve(history), piece.size});
                } else add(result.size, piece.size);
                cursor = piece.end;
                in.position((cursor + (piece.final ? 7 : 0)) / 8);
                if (piece.final) return result;
            }
        } catch (const ExpansionLimit&) {
            // An unusually large indivisible block must not grow the output buffer.
            ++stats.serial;
            in.position(begin);
            return full_body(in);
        }
    }
};

struct Independent {
    uint64_t number;
    uint64_t start;
    std::future<std::pair<Result, unsigned>> result;
};
} // namespace

Result parallel(Source& source, bool verify, unsigned threads, const char* name,
                uint64_t& member, uint64_t& offset, Stats& stats) {
    stats.threads = threads;
    Index index(name, source.size);
    uint64_t boundary = index.members() ? index.next() / 8 : source.size;
    Pool pool(threads);
    Segments segments(source, pool, index, stats, verify);
    Result total;
    Reader in(source, 0);
    std::deque<Independent> pending;
    auto collect = [&] {
        auto& job = pending.front();
        try {
            auto part = job.result.get();
            stats.member_workers |= uint64_t(1) << part.second;
            append(total, part.first);
            ++stats.independent;
        } catch (...) {
            member = job.number;
            offset = job.start;
            throw;
        }
        pending.pop_front();
    };

    while (in.offset() < source.size) {
        add(member, 1);
        offset = in.offset();
        if (index.members() && boundary == offset) boundary = index.next() / 8;
        if (boundary < offset) throw std::runtime_error("stale member index");
        const auto start = offset;
        in.probe_header();
        auto meta = inspect(in);
        uint64_t end = 0;
        if (index.members() && boundary < source.size) end = boundary;
        else if (meta.span) end = meta.body + meta.span + 8;
        if (end) {
            if (end > source.size || end < meta.body + 10)
                throw std::runtime_error("invalid member boundary");
            const auto run = [&source, meta, end, verify](unsigned id) {
                Reader input(source, meta.body, end);
                Result part;
                if (verify) part = full_body(input);
                else if (meta.skippable()) {
                    input.probe_header();
                    input.skip_payload(meta.span);
                } else part.size = scan(input);
                auto result = meta.finish(input, part, verify);
                if (input.offset() != end) throw std::runtime_error("member index disagrees with stream");
                return std::make_pair(result, id);
            };
            auto task = member % threads == 0 ? std::async(std::launch::deferred, run, 0u)
                                              : pool.submit(run);
            pending.push_back({member, start, std::move(task)});
            in.position(end);
            if (pending.size() >= 2 * threads) collect();
        } else {
            while (!pending.empty()) collect();
            try {
                in.stream_body();
                auto result = segments.body(in);
                append(total, meta.finish(in, result, verify));
            } catch (...) {
                offset = in.offset();
                throw;
            }
        }
    }
    while (!pending.empty()) collect();
    return total;
}

void Stats::print() const {
    auto count = [](uint64_t ids) {
        unsigned n = 0;
        for (auto mask = ids >> 1; mask; mask >>= 1) n += unsigned(mask & 1);
        return n;
    };
    std::fprintf(stderr, "threads=%u segment_workers=%u member_workers=%u accepted_segments=%" PRIu64
                 " indexed_segments=%" PRIu64 " independent_members=%" PRIu64
                 " discarded=%" PRIu64 " serial_restarts=%" PRIu64 " linked_bytes=%" PRIu64 "\n",
                 threads, count(workers), count(member_workers), pieces, indexed, independent, missed, serial, resolved);
}
} // namespace gz
