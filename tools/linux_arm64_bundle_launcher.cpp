#if !defined(__linux__) || !defined(__aarch64__) || !defined(__ARM_NEON) || \
    defined(__ARM_FEATURE_ATOMICS) || defined(__ARM_FEATURE_SVE)
#error The self-contained launcher must use the Linux Armv8-A baseline
#endif

#include "cmake/LinuxArmIdentity.hpp"
#include "cmake/LinuxArmFeatures.hpp"
#include "launch_static_engine.hpp"
#include <cstdio>
#include <cstdlib>
#include <string_view>

extern "C" {
extern const unsigned char baseline_begin[], baseline_end[];
extern const unsigned char lse_begin[], lse_end[], sve2_begin[], sve2_end[], sve2_lse_begin[], sve2_lse_end[];
extern const unsigned char gb10_begin[], gb10_end[];
extern const unsigned char axion_begin[], axion_end[];
extern const unsigned char axion_n3_begin[], axion_n3_end[];
extern const unsigned char orin_begin[], orin_end[];
}

namespace {
using turbohap_probe::ArmIsa;
struct Engine {
    const char* name;
    std::string_view model;
    ArmIsa isa;
    const unsigned char* begin;
    const unsigned char* end;
};
constexpr Engine baseline{"baseline", "", ArmIsa::neon, baseline_begin, baseline_end};
constexpr Engine engines[] = {
    {"gb10", "gb10", ArmIsa::sve2_lse, gb10_begin, gb10_end},
    {"axion", "axion", ArmIsa::sve2_lse, axion_begin, axion_end},
    {"axion-n3", "axion-n3", ArmIsa::sve2_lse, axion_n3_begin, axion_n3_end},
    {"orin", "orin", ArmIsa::lse, orin_begin, orin_end},
    {"sve2-lse", "", ArmIsa::sve2_lse, sve2_lse_begin, sve2_lse_end},
    {"sve2", "", ArmIsa::sve2, sve2_begin, sve2_end},
    {"lse", "", ArmIsa::lse, lse_begin, lse_end},
    baseline,
};

}

int main(int argc, char* argv[], char* envp[]) {
    const char* setting = std::getenv("TURBOHAP_ARM_ENGINE");
    const std::string_view request = setting ? setting : "auto";
    if (request != "auto" && request != "generic" && request != "baseline") {
        std::fputs("TurboHap: TURBOHAP_ARM_ENGINE must be auto, generic or baseline\n", stderr);
        return 2;
    }
    const auto caps = turbohap_probe::linux_arm_features();
    if (!caps.neon()) {
        std::fputs("TurboHap: Linux does not expose the required Arm64 FP and NEON capabilities\n", stderr);
        return 126;
    }
    const auto host = turbohap_probe::linux_arm_identity();
    // The diagnostic generic choice exercises the same feature ranking as an
    // unknown CPU while retaining the real CPU's OS capability checks.
    const std::string_view match_model = request == "generic" ? std::string_view{} : std::string_view{host.model};
    auto* engine = request == "baseline" ? &baseline : select_arm_engine(engines, match_model, caps);
    if (!engine) {
        std::fputs("TurboHap: missing accelerated Arm64 payload. Reinstall the bundle or build natively.\n", stderr);
        return 126;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--runtime-info") {
        const char* reason = request == "baseline" ? "explicit baseline" :
            request == "generic" ? "explicit feature selection" :
            !engine->model.empty() ? "model and feature match" :
            engine->isa == ArmIsa::neon ? "baseline host" : "feature match";
        std::printf("{\"engine\":\"%s\",\"model\":\"%s\",\"packaging\":\"static\","
                    "\"reason\":\"%s\",\"os_features\":\"%s\"}\n",
                    engine->name, host.model.c_str(), reason, caps.tokens().substr(1).c_str());
        return 0;
    }
    std::fprintf(stderr, "TurboHap Arm64 static engine: %s\n"
                 "TurboHap warning: For maximum performance, compile natively on the target system.\n",
                 engine->name);
    while (engine) {
        const int error = launch_static_engine(*engine, argv, envp);
        if (request == "baseline" || engine->isa == ArmIsa::neon) return error;
        engine = select_arm_engine(engines, match_model, caps, engine);
        if (engine) std::fprintf(stderr, "TurboHap: trying compatible engine %s\n", engine->name);
    }
    std::fputs("TurboHap: accelerated Arm64 engines could not start. Check executable-memory support or build natively.\n", stderr);
    return 126;
}
