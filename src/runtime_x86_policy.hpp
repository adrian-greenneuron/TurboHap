#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace turbohap_x86 {
enum class Tier { baseline, avx2, v3, v4 };

struct Host {
    std::string model;
    Tier tier;
    bool vbmi;
    bool vp2intersect = false;
    bool detected = true;
};

struct Profile {
    std::string_view name;
    std::string_view model;
    Tier tier;
    bool vbmi;
    bool vp2intersect = false;
};

inline bool usable(const Profile& profile, const Host& host) {
    return host.detected && (profile.model.empty() || profile.model == host.model) &&
        host.tier >= profile.tier && (!profile.vbmi || host.vbmi) &&
        (!profile.vp2intersect || host.vp2intersect);
}

template<class Engine, std::size_t N>
inline const Engine* automatic(const Engine (&engines)[N], const Host& host, const Profile* previous = nullptr) {
    const Engine* generic = nullptr;
    for (const auto& engine : engines) {
        const auto& profile = engine.profile;
        if (!usable(profile, host)) continue;
        if (profile.tier == Tier::baseline && host.tier != Tier::baseline) continue;
        if (!profile.model.empty()) {
            if (!previous) return &engine;
            continue;
        }
        if (previous && previous->model.empty() && profile.tier >= previous->tier) continue;
        if (!generic || profile.tier > generic->profile.tier) generic = &engine;
    }
    return generic;
}
}
