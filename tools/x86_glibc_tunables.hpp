#pragma once

#include <string>
#include <string_view>

namespace turbohap_x86 {
// glibc keeps the last occurrence of a tunable. Extend that list so user
// settings for other features and other tunables survive the engine handoff.
inline std::string safe_string_tunables(std::string value) {
    constexpr std::string_view key = "glibc.cpu.hwcaps=";
    constexpr std::string_view disable = "-AVX_Fast_Unaligned_Load";
    auto pos = value.rfind(":glibc.cpu.hwcaps=");
    if (pos != std::string::npos) {
        ++pos;
    } else if (value.compare(0, key.size(), key) == 0) {
        pos = 0;
    } else {
        if (!value.empty() && value.back() != ':') value += ':';
        value += key;
        value += disable;
        return value;
    }
    const auto first = pos + key.size();
    const auto next = value.find(':', first);
    const auto end = next == std::string::npos ? value.size() : next;
    std::string suffix;
    if (end != first && value[end - 1] != ',') suffix += ',';
    suffix += disable;
    value.insert(end, suffix);
    return value;
}
} // namespace turbohap_x86
