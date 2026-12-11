#include "src/runtime_x86_host.hpp"
#include "launch_static_engine.hpp"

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

int main(int argc, char* argv[], char* envp[]) {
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
    std::cerr << "TurboHap x86 static engine: " << engine->profile.name << '\n'
              << "TurboHap warning: A native build may run faster. "
              << "For maximum performance, compile TurboHap on the processor you will run it on.\n";
    for (;;) {
        const int result = launch_static_engine(*engine, argv, envp);
        if (requested != "auto" || engine->profile.tier == Tier::baseline) return result;
        engine = automatic(embedded_engines, host, &engine->profile);
        if (!engine || engine->profile.tier == Tier::baseline) {
            std::fputs("TurboHap: accelerated engines could not start. Check executable-memory support or build natively.\n", stderr);
            return result;
        }
    }
}
