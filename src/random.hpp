#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <cerrno>
#include <unistd.h>
#endif

namespace gz {
// All cursors refer to the same open file, even if its path is replaced.
class Source {
    FILE* file;
#ifdef _WIN32
    std::mutex access;
#endif
public:
    std::uint64_t size = 0;
    explicit Source(FILE* f) : file(f) {
#ifdef _WIN32
        struct _stat64 s{};
        if (_fstat64(_fileno(f), &s) || (s.st_mode & _S_IFMT) != _S_IFREG) return;
#else
        struct stat s{};
        if (fstat(fileno(f), &s) || !S_ISREG(s.st_mode)) return;
#endif
        if (s.st_size > 0 && std::uint64_t(s.st_size) <= UINT64_MAX / 8)
            size = std::uint64_t(s.st_size);
    }

    size_t read(std::uint64_t offset, void* dest, size_t length) {
        if (offset >= size) return 0;
        length = size_t(std::min<std::uint64_t>(length, size - offset));
#ifdef _WIN32
        std::lock_guard<std::mutex> guard(access);
        if (_fseeki64(file, static_cast<__int64>(offset), SEEK_SET))
            throw std::runtime_error("input seek error");
        auto n = std::fread(dest, 1, length, file);
        if (std::ferror(file)) throw std::runtime_error("input read error");
#else
        ssize_t n;
        do {
            n = pread(fileno(file), dest, length, static_cast<off_t>(offset));
        } while (n < 0 && errno == EINTR);
        if (n < 0) throw std::runtime_error("input read error");
#endif
        if (!n && length) throw std::runtime_error("input shortened during query");
        return size_t(n);
    }
};
} // namespace gz
