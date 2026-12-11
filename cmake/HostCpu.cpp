// Configure-time probe only. Keep this executable independent of the inference engines.
#include <iostream>
#include <string>
#include "CpuIdentity.hpp"
#if defined(__linux__) && defined(__x86_64__)
#include "LinuxX86Features.hpp"
#elif defined(__linux__) && defined(__aarch64__)
#include <sys/auxv.h>
#include <asm/hwcap.h>
#include "LinuxArmIdentity.hpp"
#include "LinuxArmFeatures.hpp"
#elif defined(__APPLE__) && defined(__aarch64__)
#include <sys/sysctl.h>
#endif

int main() {
    std::string model = "unknown", identity = "unknown", features;
#if defined(__linux__) && defined(__x86_64__)
    const auto host = turbohap_probe::linux_x86_features();
    if (!host.detected) return 1;
    model = host.model;
    identity = host.identity;
    features = host.tokens;
#elif defined(__linux__) && defined(__aarch64__)
    const auto caps = turbohap_probe::linux_arm_features();
    if (!caps.neon()) return 1;
    features = caps.tokens();
    const auto arm = turbohap_probe::linux_arm_identity();
    model = arm.model;
    identity = arm.description;
#elif defined(__APPLE__) && defined(__aarch64__)
    char brand[256]{};
    size_t length = sizeof brand;
    if (!sysctlbyname("machdep.cpu.brand_string", brand, &length, nullptr, 0)) identity = brand;
    if (identity == "Apple M4 Pro") model = "m4pro";
    else if (identity.compare(0, 7, "Apple M") == 0) model = "apple-silicon";
    int neon = 0;
    length = sizeof neon;
    if (!sysctlbyname("hw.optional.neon", &neon, &length, nullptr, 0) && neon) features += " neon";
#endif
    std::cout << model << '\n' << identity << '\n' << (features.empty() ? "none" : features.substr(1)) << '\n';
}
