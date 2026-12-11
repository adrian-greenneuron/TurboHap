#pragma once
#include <asm/hwcap.h>
#include <sys/auxv.h>
#include <elf.h>
#include <cerrno>
#include <cstdio>
#include <string>
#include <string_view>
#include <cstddef>

namespace turbohap_probe {
enum class ArmIsa { neon, lse, sve2, sve2_lse };

struct ArmFeatures {
    unsigned long hwcap, hwcap2;
    bool neon() const { return (hwcap & (HWCAP_FP | HWCAP_ASIMD)) == (HWCAP_FP | HWCAP_ASIMD); }
    bool lse() const { return hwcap & HWCAP_ATOMICS; }
    bool sve2() const {
        // Both compilers enable full FP16 and SVE with our SVE2 target.
        constexpr unsigned long needed = HWCAP_SVE | HWCAP_FPHP | HWCAP_ASIMDHP;
        return (hwcap & needed) == needed && (hwcap2 & HWCAP2_SVE2);
    }
    bool supports(ArmIsa isa) const {
        if (!neon()) return false;
        switch (isa) {
            case ArmIsa::neon: return true;
            case ArmIsa::lse: return lse();
            case ArmIsa::sve2: return sve2();
            case ArmIsa::sve2_lse: return sve2() && lse();
        }
        return false;
    }
    std::string tokens() const {
        std::string result;
        if (neon()) result += " neon";
        if (lse()) result += " lse";
        if (sve2()) result += " sve2";
        return result;
    }
};

// Named engines precede generic engines in decreasing order of preference.
template<class Engine, std::size_t N>
const Engine* select_arm_engine(const Engine (&engines)[N], std::string_view model,
                                ArmFeatures caps, const Engine* previous = nullptr) {
    for (const auto& engine : engines) {
        if (previous) {
            if (&engine == previous) previous = nullptr;
            continue;
        }
        if (!engine.model.empty() && engine.model != model) continue;
        if (engine.isa == ArmIsa::neon && (caps.lse() || caps.sve2())) continue;
        if (caps.supports(engine.isa)) return &engine;
    }
    return nullptr;
}

inline ArmFeatures linux_arm_features() {
    errno = 0;
    const auto primary = getauxval(AT_HWCAP);
    if (primary || errno == 0) return {primary, getauxval(AT_HWCAP2)};
    ArmFeatures result{};
    if (auto* file = std::fopen("/proc/self/auxv", "rb")) {
        Elf64_auxv_t entry;
        while (std::fread(&entry, sizeof entry, 1, file) == 1 && entry.a_type != AT_NULL) {
            if (entry.a_type == AT_HWCAP) result.hwcap = entry.a_un.a_val;
            if (entry.a_type == AT_HWCAP2) result.hwcap2 = entry.a_un.a_val;
        }
        std::fclose(file);
    }
    return result;
}
}
