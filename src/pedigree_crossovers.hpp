#pragma once
#include <algorithm>
#include "conflict_scan.hpp"
#include "neon_bits.hpp"

namespace findhap_pedigree {
struct CrossoverScan {
    int count[2] = {0, 0};
    int first[2] = {0, 0};
    int last[2];
};

// Fill one block using the same backend for both public contracts.
template<int Backend>
inline void crossover_masks(const int8_t* child,const int8_t* a,const int8_t* b,
                            int n,uint64_t (&masks)[2]) {
    [[maybe_unused]] constexpr int width = Backend == 3 ? 64 : 32;
#if defined(__x86_64__) || defined(__i386__)
        if (n == width && Backend != 0) {
            if constexpr (Backend == 3) {
                masks[0] = findhap_simd::mask64(child, a);
                masks[1] = findhap_simd::mask64(child, b);
            } else {
                masks[0] = findhap_simd::mask32(child, a);
                masks[1] = findhap_simd::mask32(child, b);
            }
        } else
#endif
        {
            int q = 0;
#if defined(__ARM_NEON)
            if constexpr (Backend == 4) {
                // Signed byte differences can have magnitude 255. SABD retains
                // that magnitude in eight bits; compare its unsigned bit pattern.
                for (; q + 16 <= n; q += 16) {
                    const auto c = vld1q_s8(child + q);
                    const auto da = vreinterpretq_u8_s8(vabdq_s8(c, vld1q_s8(a + q)));
                    const auto db = vreinterpretq_u8_s8(vabdq_s8(c, vld1q_s8(b + q)));
                    masks[0] |= uint64_t(findhap_neon::lane_mask(vcgtq_u8(da, vdupq_n_u8(1)))) << q;
                    masks[1] |= uint64_t(findhap_neon::lane_mask(vcgtq_u8(db, vdupq_n_u8(1)))) << q;
                }
            }
#endif
            for (; q < n; ++q) {
                masks[0] |= uint64_t(std::abs(int(child[q])-int(a[q])) > 1) << q;
                masks[1] |= uint64_t(std::abs(int(child[q])-int(b[q])) > 1) << q;
            }
        }
}

// Both starting parental haplotypes see the same conflict masks. Only loci
// conflicting with at least one parent can change the original state machine.
// Keep all such loci in ascending order, including two conflicts at one locus.
template<int Backend>
inline CrossoverScan scan_crossovers(const int8_t* child, const int8_t* a,
                                    const int8_t* b, int length) {
    CrossoverScan out;
    out.last[0] = out.last[1] = length + 1;
    int current[2] = {0, 1};
    constexpr int width = Backend == 3 ? 64 : 32;
    for (int base = 0; base < length; base += width) {
        uint64_t masks[2] = {0, 0};
        const int n = std::min(width, length - base);
        crossover_masks<Backend>(child + base, a + base, b + base, n, masks);
        uint64_t positions = masks[0] | masks[1];
        while (positions) {
            const int q = __builtin_ctzll(positions);
            const uint64_t bit = uint64_t(1) << q;
            positions &= positions - 1;
            for (int start = 0; start < 2; ++start) {
                int& k = current[start];
                if (masks[k] & bit) {
                    ++out.count[start];
                    out.last[start] = base + q + 1;
                    k = 1 - k;
                    if (masks[k] & bit) ++out.count[start];
                } else if (out.count[start] == 0) {
                    out.first[start] = base + q + 1;
                }
            }
        }
    }
    return out;
}
// The caller needs a breakpoint only for one conflict from one start and
// more than one from the other. Full counts for other patterns are immaterial.
template<int Backend>
inline CrossoverScan single_crossover(const int8_t* child, const int8_t* a,
                                      const int8_t* b, int length) {
    CrossoverScan result{};
    result.last[0] = result.last[1] = length + 1;
    int first[2] = {-1, -1};
    int last[2] = {-1, -1};
    constexpr int width = Backend == 3 ? 64 : 32;
    for (int base = 0; base < length; base += width) {
        uint64_t masks[2]{};
        const int n = std::min(width, length - base);
        crossover_masks<Backend>(child + base, a + base, b + base, n, masks);
        for (int parent = 0; parent < 2; ++parent) {
            const auto mask = masks[parent];
            if (mask) {
                if (first[parent] < 0) first[parent] = base + __builtin_ctzll(mask);
                last[parent] = base + 63 - __builtin_clzll(mask);
            }
        }
        if (first[0] >= 0 && first[1] >= 0 &&
            last[0] >= first[1] && last[1] >= first[0]) return result;
    }
    if (first[0] < 0 || first[1] < 0) return result;
    const int earlier = first[0] < first[1] ? 0 : 1;
    const int winner = 1 - earlier;
    result.count[earlier] = 2;
    result.count[winner] = 1;
    result.first[winner] = last[earlier] + 1;
    result.last[winner] = first[winner] + 1;
    return result;
}

} // namespace findhap_pedigree
