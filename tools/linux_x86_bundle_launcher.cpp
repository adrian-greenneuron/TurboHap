#include "src/runtime_x86_host.hpp"
#include "launch_static_engine.hpp"
#include "x86_glibc_tunables.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

using namespace turbohap_x86;

struct EmbeddedEngine {
    Profile profile;
    const char* entry;
    const unsigned char* begin;
    const unsigned char* end;
};

#include "RuntimeX86Embedded.hpp"

int main(int argc, char* argv[]) {
    const auto host = detect();
    const auto* setting = std::getenv("TURBOHAP_X86_ENGINE");
    const std::string_view requested = setting ? setting : "auto";
    const EmbeddedEngine* engine = nullptr;
    if (requested == "auto") {
        engine = automatic(embedded_engines, host);

    } else {
        for (const auto& candidate : embedded_engines)
            if (candidate.profile.name == requested && usable(candidate.profile, host)) engine = &candidate;
    }
    if (!engine) {
        std::cerr << "TurboHap: " << (host.detected ? "no usable engine" : "incomplete x86 capability detection")
                  << " for " << host.model << " (" << tier_name(host.tier) << "), request=" << requested
                  << ". Reinstall the bundle or build natively.\n";
        return 126;
    }
    if (argc == 2 && std::strcmp(argv[1], "--runtime-info") == 0) {
        const char* tier = tier_name(host.tier);
        std::cout << "{\"engine\":\"" << engine->profile.name << "\",\"model\":\"" << host.model
                  << "\",\"isa_tier\":\"" << tier << "\",\"packaging\":\"static\",\"reason\":\""
                  << (requested != "auto" ? "explicit request" : engine->profile.tier == Tier::baseline
                      ? "baseline host" : engine->profile.model.empty() ? "feature match" : "model and feature match")
                  << "\"}\n";
        return 0;
    }
#if defined(__GLIBC__)
    // glibc 2.39 can select string copies containing SHRX on AVX2 hosts
    // without BMI2. OpenMP diagnostics can reach them at startup.
    // Restrict the child libc selector while keeping the AVX2 engine and ISA.
    if (host.tier == Tier::avx2 && !__builtin_cpu_supports("bmi2")) {
        const char* current = std::getenv("GLIBC_TUNABLES");
        const auto value = safe_string_tunables(current ? current : "");
        if (setenv("GLIBC_TUNABLES", value.c_str(), 1) != 0) {
            std::perror("TurboHap: preparing x86 string routines");
            return 126;
        }
    }
#endif
    std::cerr << "TurboHap x86 static engine: " << engine->profile.name << '\n';
    for (;;) {
        const int result = launch_static_engine(*engine, argv, environ);
        if (requested != "auto" || engine->profile.tier == Tier::baseline) return result;
        engine = automatic(embedded_engines, host, &engine->profile);
        if (!engine || engine->profile.tier == Tier::baseline) {
            std::fputs("TurboHap: accelerated engines could not start. Check executable-memory support or build natively.\n", stderr);
            return result;
        }
        std::cerr << "TurboHap: trying compatible engine " << engine->profile.name << '\n';
    }
}
