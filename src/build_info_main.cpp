#include "build_information.hpp"
#include "TurboHapExecutableIdentity.hpp"
#include <cstring>
#if defined(__linux__) || defined(__APPLE__)
#include <dlfcn.h>
#include <omp.h>
#endif

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--version") == 0) {
        std::cout << "TurboHap " << turbohap_build::version << '\n';
        return 0;
    }
    if (argc == 1 || (argc == 2 && std::strcmp(argv[1], "--build-info") == 0)) {
        const char* loaded_openmp = "";
#if defined(__linux__) || defined(__APPLE__)
        Dl_info runtime{};
        if (dladdr(reinterpret_cast<const void*>(&omp_get_max_threads), &runtime) && runtime.dli_fname)
            loaded_openmp = runtime.dli_fname;
#endif
        turbohap_build::information(std::cout, turbohap_build::executable_sha256, loaded_openmp);
        return 0;
    }
    std::cerr << "Usage: turbohap-build-info [--version|--build-info]\n";
    return 2;
}
