#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

inline int create_static_engine_file() {
    // Linux vm.memfd_noexec=1 requires an explicit request to execute this file.
    // Older libc headers can be paired with a kernel that supports MFD_EXEC.
#ifdef MFD_EXEC
    constexpr unsigned executable = MFD_EXEC;
#else
    constexpr unsigned executable = 0x0010U;  // Linux UAPI MFD_EXEC
#endif
    constexpr unsigned flags = MFD_CLOEXEC | MFD_ALLOW_SEALING;
    const int fd = memfd_create("turbohap-engine", flags | executable);
    // Kernels predating MFD_EXEC reject the unknown flag. Respect policy denials.
    if (fd < 0 && errno == EINVAL) return memfd_create("turbohap-engine", flags);
    return fd;
}

template<class Engine>
int launch_static_engine(const Engine& engine, char* argv[], char* envp[]) {
    const int fd = create_static_engine_file();
    if (fd < 0) {
        const int error = errno;
        std::perror("TurboHap: creating the executable memory file");
        if (error == EPERM || error == EACCES)
            std::fputs("TurboHap: Linux denied executable memory files. Use a native source build.\n", stderr);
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
    const int error = errno;
    std::perror("TurboHap: executing the embedded engine");
    if (error == EPERM || error == EACCES)
        std::fputs("TurboHap: Linux denied execution of the embedded engine. Use a native source build.\n", stderr);
    close(fd);
    return 126;
}
