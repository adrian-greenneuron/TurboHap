#pragma once
#include "runtime_x86_policy.hpp"
#include "../cmake/LinuxX86Features.hpp"
#include <utility>

namespace turbohap_x86 {
inline Host detect() {
    auto caps = turbohap_probe::linux_x86_features();
    const auto tier = caps.v4 ? Tier::v4 : caps.v3 ? Tier::v3 :
        caps.generic_avx2 ? Tier::avx2 : Tier::baseline;
    return {std::move(caps.model), tier, caps.vbmi, caps.vp2intersect,
            caps.detected && (!caps.avx2 || caps.generic_avx2)};
}

inline const char* tier_name(Tier tier) {
    switch (tier) {
        case Tier::v4: return "x86-64-v4";
        case Tier::v3: return "x86-64-v3";
        case Tier::avx2: return "avx2";
        default: return "x86-64";
    }
}
}
