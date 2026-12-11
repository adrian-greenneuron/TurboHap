#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

template<class Engine>
int launch_static_engine(const Engine& engine, char* argv[], char* envp[]) {
    const int fd = memfd_create("turbohap-engine", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) {
        std::perror("TurboHap: creating the executable memory file");
        return 126;
    }
    auto cursor = reinterpret_cast<std::uintptr_t>(engine.begin);
    const auto end = reinterpret_cast<std::uintptr_t>(engine.end);
    while (cursor < end) {
        const auto written = write(fd, reinterpret_cast<const void*>(cursor), end - cursor);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            if (written == 0) errno = EIO;
            std::perror("TurboHap: writing the embedded engine");
            close(fd);
            return 126;
        }
        cursor += written;
    }
    if (fcntl(fd, F_ADD_SEALS, F_SEAL_WRITE | F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL) < 0) {
        std::perror("TurboHap: sealing the embedded engine");
        close(fd);
        return 126;
    }
    execveat(fd, "", argv, envp, AT_EMPTY_PATH);
    std::perror("TurboHap: executing the embedded engine");
    close(fd);
    return 126;
}
