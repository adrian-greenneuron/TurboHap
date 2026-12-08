#pragma once
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <sys/stat.h>
#include <system_error>
#include <thread>
#include <unistd.h>

namespace prior_study {
// The reader owns its FILE streams. Positional reads warm the kernel page
// cache without advancing either stream or changing parser error handling.
class NextStepReadAhead {
    struct Stream {
        int fd = -1;
        off_t pos = 0, end = 0;
        size_t read = 0;
    };
    std::thread background_;
    static Stream window(FILE* f) {
        if (!f) return {};
        const int fd = fileno(f);
        struct stat st {};
        const off_t pos = ftello(f);
        if (pos < 0 || fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || pos >= st.st_size)
            return {};
        constexpr off_t limit = off_t{1} << 30;
        return {fd, pos, pos + std::min(st.st_size - pos, limit), 0};
    }
public:
    ~NextStepReadAhead() { finish(); }
    void finish() {
        if (background_.joinable()) background_.join();
    }
    void start(FILE* library, FILE* assignments, int step) {
        finish();
        std::array<Stream, 2> streams{window(library), window(assignments)};
        if (streams[0].fd < 0 && streams[1].fd < 0) return;
        try {
            background_ = std::thread([streams, step]() mutable {
                std::array<char, 256 * 1024> buffer;
                bool pending;
                do {
                    pending = false;
                    for (Stream& file : streams) {
                        if (file.pos >= file.end) continue;
                        const size_t ask = std::min<off_t>(file.end - file.pos, buffer.size());
                        const ssize_t n = pread(file.fd, buffer.data(), ask, file.pos);
                        if (n > 0) {
                            file.pos += n;
                            file.read += size_t(n);
                        } else if (n == 0 || errno != EINTR) {
                            file.end = file.pos;
                        }
                        pending |= file.pos < file.end;
                    }
                } while (pending);
                std::fprintf(stderr, "NEXT_PRIOR step=%d library=%zu assignments=%zu\n",
                             step, streams[0].read, streams[1].read);
            });
        } catch (const std::system_error&) {
            // A scheduling refusal only loses a speculative read opportunity.
        }
    }
};
}
