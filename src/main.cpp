#include "parallel.hpp"
#include <charconv>
#include <cinttypes>
#include <csignal>
#include <memory>
#include <string_view>
#include <zlib.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
constexpr char help[] = R"(Usage: gzcrc32 [-t N] [--index PATH] [--verify] [--stats] FILE.gz | -
Print the decimal CRC-32 and uncompressed byte count for the entire stream.

Quick mode (default) trusts each member's trailer CRC-32. It normally scans
DEFLATE and checks the low 32 bits of the expanded length against ISIZE.
For eligible BGZF, pgzip and mgzip members it skips the body and trusts
BC/IG/MZ sizes and ISIZE. Corruption can yield a wrong result with exit 0.

--verify decompresses every member present, recomputes its CRC-32 and
length, and checks the trailer and recognized compressed sizes.

Neither mode can tell if whole members are missing, duplicated or reordered.
A file cut at a member boundary can still pass. CRC-32 collisions can occur
at equal lengths. A match cannot prove byte identity or authenticity.
Anyone changing the data can recompute the CRC. Keep input and index stable.
Cross-check critical results independently.

-t N uses 1 to 64 threads on regular files (default 1). Pipes are serial.
--index PATH supplies GZIDX block hints or a BGZF .gzi member index.
Index mode requires a regular file and defaults to 2 threads.
--stats writes scheduling counters to stderr.
Use - for stdin. Trailing bytes (including zero padding) are errors.

Examples:
  gzcrc32 reads.gz
  gzcrc32 -t 4 --verify reads.gz
  gzcrc32 -t 4 --index reads.idx reads.gz
  cat reads.gz | gzcrc32 -
  gzcrc32 --version

Exit codes: 0 success, 1 input/output or data error, 2 usage error.
)";

int finish(int written) {
    if (written < 0 || std::fflush(stdout) || std::ferror(stdout)) {
        std::fputs("gzcrc32: output write failed\n", stderr);
        return 1;
    }
    return 0;
}
}

int main(int argc, char** argv) {
#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);
#endif
#ifdef _WIN32
    if (_setmode(_fileno(stdout), _O_BINARY) == -1) {
        std::fputs("gzcrc32: cannot set binary stdout\n", stderr);
        return 1;
    }
#endif
    int i = 1;
    if (argc == 2 && std::string_view(argv[1]) == "--help")
        return finish(std::fputs(help, stdout));
    if (argc == 2 && std::string_view(argv[1]) == "--version")
        return finish(std::printf("gzcrc32 %s (zlib %s)\n", VERSION_STRING, zlibVersion()));
    bool verify = false, stats_requested = false, explicit_threads = false;
    unsigned threads = 1;
    const char* index_path = nullptr;
    auto usage = [] {
        std::fputs("Usage: gzcrc32 [-t N] [--index PATH] [--verify] [--stats] [--] FILE.gz | -\n", stderr);
        return 2;
    };
    while (i < argc) {
        std::string_view arg(argv[i]);
        if (arg == "--") { ++i; break; }
        if (arg == "--verify") verify = true;
        else if (arg == "--stats") stats_requested = true;
        else if (arg == "--index") {
            if (++i >= argc || index_path) return usage();
            index_path = argv[i];
        } else if (arg == "-t" || arg == "--threads") {
            if (++i >= argc || explicit_threads) return usage();
            std::string_view value(argv[i]);
            auto end = value.data() + value.size();
            auto parsed = std::from_chars(value.data(), end, threads);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !threads || threads > 64)
                return usage();
            explicit_threads = true;
        } else if (arg == "-" || arg.empty() || arg.front() != '-') break;
        else return usage();
        ++i;
    }
    if (argc != i + 1) return usage();
    bool pipe = std::string_view(argv[i]) == "-";
    if (index_path && !explicit_threads) threads = 2;
    if (pipe && index_path) return usage();
#ifdef _WIN32
    if (pipe && _setmode(_fileno(stdin), _O_BINARY) == -1) {
        std::fputs("gzcrc32: cannot set binary stdin\n", stderr);
        return 1;
    }
#endif
    auto close = [](FILE* f) { std::fclose(f); };
    std::unique_ptr<FILE, decltype(close)> file(
        pipe ? nullptr : std::fopen(argv[i], "rb"), close);
    if (!pipe && !file) {
        std::perror(argv[i]);
        return 1;
    }
    try {
        auto* input = pipe ? stdin : file.get();
        gz::Reader reader(input);
        gz::Source source(input);
        gz::uint64_t member = 0, offset = 0;
        gz::Result result;
        gz::Stats stats;
        const bool random = !pipe && source.size && (threads > 1 || index_path);
        if (index_path && !random) throw std::runtime_error("index requires a nonempty regular file");
        try {
            if (random)
                result = gz::parallel(source, verify, threads, index_path, member, offset, stats);
            else result = gz::query(reader, verify, member);
        } catch (const std::exception& e) {
            if (!member) throw;
            std::fprintf(stderr, "gzcrc32: member %" PRIu64 ", offset %" PRIu64 ": %s\n",
                         member, random ? offset : reader.offset(), e.what());
            return 1;
        }
        if (stats_requested) stats.print();
        if (file && std::fclose(file.release())) {
            std::perror("gzcrc32: input close");
            return 1;
        }
        return finish(std::printf("%" PRIu32 " %" PRIu64 "\n", result.crc, result.size));
    } catch (const std::exception& e) {
        std::fprintf(stderr, "gzcrc32: %s\n", e.what());
        return 1;
    }
}
