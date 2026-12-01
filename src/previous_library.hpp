#pragma once
#include "packed_genotypes.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__AVX2__) || (defined(__AVX512F__) && defined(__AVX512BW__))
#include "previous_library_x86.hpp"
#endif

namespace previous_library {
inline size_t row_bytes(int longest_segment) {
    return (size_t(longest_segment) + 3) / 4;
}

// The published library alphabet is 0, 1 (unknown) and 2. Later informative
// overlaps replace earlier ones for ancestors. Typed rows fill only missing calls.
template<bool only_missing>
inline void merge(int8_t* dest, const int8_t* first_row, const int8_t* second_row,
                  size_t start, size_t length, int missing) {
    const auto* first = reinterpret_cast<const uint8_t*>(first_row);
    const auto* second = reinterpret_cast<const uint8_t*>(second_row);
    const size_t end = start + length;
    const auto scalar = [&](size_t locus, int8_t& output) {
        if constexpr (only_missing) {
            if (output != missing) return;
        }
        const int shift = 2 * int(locus % 4);
        const int a = (first[locus / 4] >> shift) & 3;
        const int b = (second[locus / 4] >> shift) & 3;
        if (a != 1 && b != 1) output = int8_t((a + b) / 2);
    };
    size_t locus = start;
    for (; locus < end && locus % 4 != 0; ++locus, ++dest) scalar(locus, *dest);
#if defined(__ARM_NEON) && defined(__aarch64__) && !defined(__AARCH64EB__)
    static constexpr uint8_t repeat_each[16] = {0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3};
    static constexpr int8_t shifts[16] = {0,-2,-4,-6,0,-2,-4,-6,0,-2,-4,-6,0,-2,-4,-6};
    auto unpack16 = [](const uint8_t* src) {
        uint32_t word;
        std::memcpy(&word,src,sizeof(word));
        const auto groups = vqtbl1q_u8(vreinterpretq_u8_u32(vdupq_n_u32(word)),vld1q_u8(repeat_each));
        return vandq_u8(vshlq_u8(groups,vld1q_s8(shifts)),vdupq_n_u8(3));
    };
    for (; end-locus >= 16; locus+=16, dest+=16) {
        auto old = vld1q_u8(reinterpret_cast<const uint8_t*>(dest));
        uint8x16_t allowed = vdupq_n_u8(255);
        if constexpr (only_missing) {
            allowed = vceqq_u8(old, vdupq_n_u8(static_cast<uint8_t>(missing)));
            if (vmaxvq_u8(allowed)==0) continue;
        }
        const auto a = unpack16(first+locus/4), b = unpack16(second+locus/4);
        const auto unknown = vorrq_u8(vceqq_u8(a,vdupq_n_u8(1)),vceqq_u8(b,vdupq_n_u8(1)));
        const auto merged = vbslq_u8(vbicq_u8(allowed,unknown),vhaddq_u8(a,b),old);
        vst1q_u8(reinterpret_cast<uint8_t*>(dest),merged);
    }
#elif defined(__AVX512F__) && defined(__AVX512BW__)
    for (; end-locus >= 64; locus+=64, dest+=64)
        merge_block<only_missing, true>(dest, first+locus/4, second+locus/4, 64, missing);
    if (end-locus >= 16) {
        merge_block<only_missing, false>(dest, first+locus/4, second+locus/4,
                                        static_cast<unsigned>(end-locus), missing);
        return;
    }
#elif defined(__AVX2__)
    for (; end-locus >= 32; locus+=32, dest+=32)
        merge_block<only_missing, false>(dest, first+locus/4, second+locus/4, missing);
    if (end-locus >= 16) {
        merge_block<only_missing, true>(dest, first+locus/4, second+locus/4, missing);
        locus+=16;
        dest+=16;
    }
#endif
    for (; locus < end; ++locus, ++dest) scalar(locus,*dest);
}
} // namespace previous_library
