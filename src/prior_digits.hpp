#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace prior_hot {
inline bool decode_digits(const char* source, int8_t* target, size_t length) {
    size_t i = 0;
    unsigned char worst = 0;
#if defined(__ARM_NEON)
    uint8x16_t largest = vdupq_n_u8(0);
    const auto zero = vdupq_n_u8('0');
    for (; i + 16 <= length; i += 16) {
        const auto digits = vsubq_u8(vld1q_u8(reinterpret_cast<const uint8_t*>(source + i)), zero);
        vst1q_s8(target + i, vreinterpretq_s8_u8(digits));
        largest = vmaxq_u8(largest, digits);
    }
    worst = vmaxvq_u8(largest);
#endif
    for (; i < length; ++i) {
        const auto digit = static_cast<unsigned char>(source[i] - '0');
        target[i] = static_cast<int8_t>(digit);
        worst = std::max(worst, digit);
    }
    return worst <= 2;
}
}
