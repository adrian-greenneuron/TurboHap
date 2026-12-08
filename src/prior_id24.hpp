#pragma once
#include <cstdint>
#include <type_traits>

namespace prior_study {
// These internal IDs are nonnegative and bounded by the validated maxhap.
// No on-disk field or external record uses this representation.
struct Id24 {
    static constexpr int max_value = 0x00ffffff;
    uint8_t bytes[3];
    Id24() = default;
    explicit Id24(int n) noexcept { *this = n; }
    Id24& operator=(int n) noexcept {
        const auto u = static_cast<unsigned>(n);
        bytes[0] = uint8_t(u);
        bytes[1] = uint8_t(u >> 8);
        bytes[2] = uint8_t(u >> 16);
        return *this;
    }
    operator int() const noexcept {
        return int(bytes[0]) | (int(bytes[1]) << 8) | (int(bytes[2]) << 16);
    }
};
static_assert(sizeof(Id24) == 3 && alignof(Id24) == 1);
static_assert(std::is_trivial_v<Id24> && std::is_standard_layout_v<Id24>);
}
