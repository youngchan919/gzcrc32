#include "gzip.hpp"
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
constexpr char help[] = R"(Usage: gzcrc32 [--verify] FILE.gz | -
Quick mode trusts stored CRCs. For eligible BGZF, pgzip and mgzip members
it also trusts sizes and skips DEFLATE. Corruption may go undetected.
--verify decompresses all members and checks their CRCs and lengths.
Print the decimal CRC-32 and uncompressed byte count for the entire stream.
Use - for stdin. Trailing bytes (including zero padding) are errors.

Examples:
  gzcrc32 reads.gz
  gzcrc32 --verify reads.gz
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
    bool verify = i < argc && std::string_view(argv[i]) == "--verify";
    if (verify) ++i;
    bool literal = i < argc && std::string_view(argv[i]) == "--";
    if (literal) ++i;
    if (argc != i + 1 || (!literal && argv[i][0] == '-' && argv[i][1])) {
        std::fputs("Usage: gzcrc32 [--verify] [--] FILE.gz | -\n", stderr);
        return 2;
    }
    bool pipe = std::string_view(argv[i]) == "-";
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
        gz::Reader reader(pipe ? stdin : file.get());
        gz::uint64_t member = 0;
        gz::Result result;
        try {
            result = gz::query(reader, verify, member);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "gzcrc32: member %" PRIu64 ", offset %" PRIu64 ": %s\n",
                         member, reader.offset(), e.what());
            return 1;
        }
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
