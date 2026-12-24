#pragma once

#include <cstdlib>
#include <stdexcept>
#include <cstring>
#include <vector>

#include "platform_policy.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>

#if (defined(__i386__) || defined(__x86_64__)) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#define TURBOHAP_X86_SCAN_DISPATCH 1
#else
#define TURBOHAP_X86_SCAN_DISPATCH 0
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#endif

namespace findhap_ordered_scan {
constexpr size_t batch_words = 8;
constexpr size_t batch_candidates = 64 * batch_words;

// The caller has already exchanged two order slots. An append can leave
// the prepared prefix shorter than the library. Never update just one side
// of a swap across that boundary. Force the next prepare to rebuild instead.
template<class Words>
inline bool prepare_swap(int& first, int& second, const int* order, int& count,
                         int& capacity, Words& active) {
    if (first <= 0 || second <= 0) return false;
    if (first > count || second > count) {
        if (first <= count || second <= count) count = capacity = 0;
        return false;
    }
    if (order[first] && order[second]) return true;
    // Update the newly empty leaf first. LM compares winners through
    // order[slot] and must never use an empty slot as a haplotype ID.
    if (order[first]) std::swap(first, second);
    active[size_t(first - 1) / 64] &= ~(uint64_t(1) << ((first - 1) % 64));
    if (order[second])
        active[size_t(second - 1) / 64] |= uint64_t(1) << ((second - 1) % 64);
    return true;
}

#if TURBOHAP_RUNTIME_SCAN_LAYOUT
inline bool runtime_blocked_layout() { return __builtin_cpu_supports("avx512f"); }
#endif

// In the blocked layout, an eight-word block owns its adjacent loci. The last
// incomplete block is compact, so this still uses exactly words * width.
inline size_t plane_index(size_t site, size_t word, size_t words, size_t width) {
#if TURBOHAP_TILED_SCAN || TURBOHAP_RUNTIME_SCAN_LAYOUT
#if TURBOHAP_RUNTIME_SCAN_LAYOUT
    if (!runtime_blocked_layout()) return word * width + site;
#endif
    const size_t base = word / batch_words * batch_words;
    const size_t stride = std::min(batch_words, words - base);
    return base * width + site * stride + word - base;
#elif FINDHAP_ORDERED_LAYOUT
    (void)words;
    return word * width + site;
#else
    (void)width;
    return site * words + word;
#endif
}

// The two masks describe opposite known alleles. Intersecting the planes in
// either order gives the same survivors. The pointers start at this block.
struct Query {
    const uint64_t* planes[2];
    uint64_t masks[2];
    size_t word_stride;
    size_t site_stride;
};

inline void scalar(const uint64_t* active, const Query& query, uint64_t* out, size_t words) {
    for (size_t w = 0; w < words; ++w) {
        uint64_t live = active[w];
        for (int side = 0; side < 2; ++side) {
            for (uint64_t sites = query.masks[side]; sites && live; sites &= sites - 1) {
                const size_t site = __builtin_ctzll(sites);
                live &= ~query.planes[side][site * query.site_stride + w * query.word_stride];
            }
        }
        out[w] = live;
    }
}

#if TURBOHAP_X86_SCAN_DISPATCH
// Keep these instructions local to their target functions. A portable x86
// executable can select either kernel after checking CPU and OS support.
__attribute__((target("avx512f")))
inline void avx512(const uint64_t* active, const Query& q, uint64_t* out) {
#if !TURBOHAP_TILED_SCAN && !TURBOHAP_RUNTIME_SCAN_LAYOUT
    const int w = static_cast<int>(q.word_stride);  // 1 or the signature width (at most 64).
    const __m256i offsets = _mm256_setr_epi32(0, w, 2*w, 3*w, 4*w, 5*w, 6*w, 7*w);
#endif
    __m512i live = _mm512_loadu_si512(active);
    for (int side = 0; side < 2; ++side) {
        for (uint64_t sites = q.masks[side]; sites && _mm512_test_epi64_mask(live, live); sites &= sites - 1) {
            const auto* plane = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
#if TURBOHAP_TILED_SCAN || TURBOHAP_RUNTIME_SCAN_LAYOUT
            live = _mm512_andnot_si512(_mm512_loadu_si512(plane), live);
#else
            live = _mm512_andnot_si512(_mm512_i32gather_epi64(offsets, plane, 8), live);
#endif
        }
    }
    _mm512_storeu_si512(out, live);
}

__attribute__((target("avx2")))
inline void avx2(const uint64_t* active, const Query& q, uint64_t* out) {
#if !TURBOHAP_FIXED_TILE_STRIDE
    const int w = static_cast<int>(q.word_stride);
#endif
#if !TURBOHAP_FIXED_TILE_STRIDE && !TURBOHAP_NATIVE_MILAN
    const __m128i offsets = _mm_setr_epi32(0, w, 2*w, 3*w);
#endif
    __m256i lo = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active));
    __m256i hi = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active + 4));
    for (int side = 0; side < 2; ++side) {
        for (uint64_t sites = q.masks[side]; sites; sites &= sites - 1) {
            const __m256i both = _mm256_or_si256(lo, hi);
            if (_mm256_testz_si256(both, both)) break;
            const auto* plane = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
#if TURBOHAP_FIXED_TILE_STRIDE
            lo = _mm256_andnot_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(plane)), lo);
            hi = _mm256_andnot_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(plane + 4)), hi);
#elif TURBOHAP_NATIVE_MILAN
            // Zen 3 loads these regularly strided words faster with ordinary loads.
            lo = _mm256_andnot_si256(_mm256_setr_epi64x(plane[0*w], plane[1*w], plane[2*w], plane[3*w]), lo);
            hi = _mm256_andnot_si256(_mm256_setr_epi64x(plane[4*w], plane[5*w], plane[6*w], plane[7*w]), hi);
#else
            lo = _mm256_andnot_si256(_mm256_i32gather_epi64(reinterpret_cast<const long long*>(plane), offsets, 8), lo);
            hi = _mm256_andnot_si256(_mm256_i32gather_epi64(reinterpret_cast<const long long*>(plane + 4*w), offsets, 8), hi);
#endif
        }
    }
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), lo);
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + 4), hi);
}

inline void scalar_full(const uint64_t* active, const Query& q, uint64_t* out) {
    scalar(active, q, out, batch_words);
}
using Kernel = void (*)(const uint64_t*, const Query&, uint64_t*);
inline Kernel selected_kernel() {
    // The compiler's feature probe includes the OS vector-register state.
    static const Kernel kernel = __builtin_cpu_supports("avx512f") ? avx512 :
                                 __builtin_cpu_supports("avx2") ? avx2 : scalar_full;
    return kernel;
}
#elif defined(__ARM_NEON)
inline void neon(const uint64_t* active, const Query& q, uint64_t* out) {
    uint64x2_t live[4];
    for (size_t v = 0; v < 4; ++v) live[v] = vld1q_u64(active + 2*v);
    for (int side = 0; side < 2; ++side) {
        for (uint64_t sites = q.masks[side]; sites; sites &= sites - 1) {
            const auto either = vorrq_u64(vorrq_u64(live[0], live[1]), vorrq_u64(live[2], live[3]));
#if defined(__aarch64__) || defined(__arm64__)
            if (!vmaxvq_u32(vreinterpretq_u32_u64(either))) break;
#else
            if (!(vgetq_lane_u64(either, 0) | vgetq_lane_u64(either, 1))) break;
#endif
            const auto* plane = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
            for (size_t v = 0; v < 4; ++v) {
#if TURBOHAP_FIXED_TILE_STRIDE
                const auto conflicts = vld1q_u64(plane + 2*v);
#else
                const auto* p = plane + 2*v*q.word_stride;
#if TURBOHAP_APPLE_ARM_NEON || TURBOHAP_BLOCKED_LOADS
                // Each adjacent word pair is valid in a full block. The
                // 128-bit load requires no alignment beyond the uint64_t array.
                const auto conflicts = q.word_stride == 1 ? vld1q_u64(p) :
                    vcombine_u64(vld1_u64(p), vld1_u64(p + q.word_stride));
#else
                const auto conflicts = vcombine_u64(vld1_u64(p), vld1_u64(p + q.word_stride));
#endif
#endif
                live[v] = vbicq_u64(live[v], conflicts);
            }
        }
    }
    for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2*v, live[v]);
}
#endif

inline const char* backend() {
#if TURBOHAP_X86_SCAN_DISPATCH
    const Kernel kernel = selected_kernel();
    if (kernel == avx512) return "AVX-512F";
    if (kernel == avx2) return "AVX2";
#elif defined(__ARM_NEON)
    return "NEON";
#endif
    return "scalar";
}

#if TURBOHAP_X86_SCAN_DISPATCH
// The 64 sites in the first long-segment panel need a separate allowance
// counter for every candidate. Use full 512-candidate blocks only here.
// Portable AVX2 may use a word-major bitmap. The model-specific tiled
// layouts keep all eight words adjacent and need no gathers.
template<unsigned Limit>
__attribute__((target("avx2")))
inline void bounded_avx2(const uint64_t* active, const Query& q, uint64_t* out) {
    __m256i seen[2]{}, twice[2]{}, thrice[2]{};
    __m256i live[2] = {
        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active)),
        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active + 4))};
    const int stride = int(q.word_stride);
    const __m128i indices = _mm_setr_epi32(0, stride, 2*stride, 3*stride);
    for (int side = 0; side < 2; ++side) {
        for (uint64_t sites = q.masks[side]; sites; sites &= sites - 1) {
            const auto any = _mm256_or_si256(live[0], live[1]);
            if (_mm256_testz_si256(any, any)) break;
            const auto* p = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
            for (int v = 0; v < 2; ++v) {
                const auto* start = p + 4*v*stride;
                const auto mismatch = stride == 1
                    ? _mm256_loadu_si256(reinterpret_cast<const __m256i*>(start))
                    : _mm256_i32gather_epi64(reinterpret_cast<const long long*>(start), indices, 8);
                const auto last = Limit == 3 ? thrice[v] : Limit == 2 ? twice[v] : seen[v];
                live[v] = _mm256_andnot_si256(_mm256_and_si256(last, mismatch), live[v]);
                if constexpr (Limit == 3)
                    thrice[v] = _mm256_or_si256(thrice[v], _mm256_and_si256(twice[v], mismatch));
                if constexpr (Limit >= 2)
                    twice[v] = _mm256_or_si256(twice[v], _mm256_and_si256(seen[v], mismatch));
                seen[v] = _mm256_or_si256(seen[v], mismatch);
            }
        }
    }
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), live[0]);
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + 4), live[1]);
}

template<unsigned Limit>
__attribute__((target("avx512f")))
inline void bounded_avx512(const uint64_t* active, const Query& q, uint64_t* out) {
    __m512i seen{}, twice{}, thrice{};
    __m512i live = _mm512_loadu_si512(active);
    const int s = int(q.word_stride);
    const auto indices = _mm256_setr_epi32(0, s, 2*s, 3*s, 4*s, 5*s, 6*s, 7*s);
    for (int side = 0; side < 2; ++side) {
        for (uint64_t sites = q.masks[side]; sites; sites &= sites - 1) {
            if (!_mm512_test_epi64_mask(live, live)) break;
            const auto* p = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
            const auto mismatch = s == 1 ? _mm512_loadu_si512(p)
                                         : _mm512_i32gather_epi64(indices, p, 8);
            const auto last = Limit == 3 ? thrice : Limit == 2 ? twice : seen;
            live = _mm512_andnot_si512(_mm512_and_si512(last, mismatch), live);
            if constexpr (Limit == 3)
                thrice = _mm512_or_si512(thrice, _mm512_and_si512(twice, mismatch));
            if constexpr (Limit >= 2)
                twice = _mm512_or_si512(twice, _mm512_and_si512(seen, mismatch));
            seen = _mm512_or_si512(seen, mismatch);
        }
    }
    _mm512_storeu_si512(out, live);
}

template<unsigned Limit>
inline Kernel selected_bounded_kernel() {
    static const Kernel kernel = __builtin_cpu_supports("avx512f") ? bounded_avx512<Limit> :
                                 __builtin_cpu_supports("avx2") ? bounded_avx2<Limit> : nullptr;
    return kernel;
}
#endif

// A marked bit reaches its third conflict only if it had two before this site.
// Move from high counts downwards so each known, opposing site counts once.
// Empty sites set no bits. A survivor still requires the original full check.
template<unsigned Limit>
inline void at_most(const uint64_t* active, const Query& q, uint64_t* out, size_t used) {
    static_assert(Limit == 1 || Limit == 2 || Limit == 3);
#if TURBOHAP_X86_SCAN_DISPATCH
    if (used == batch_words) {
        if (const auto kernel = selected_bounded_kernel<Limit>()) {
            kernel(active, q, out);
            return;
        }
    }
#elif defined(__aarch64__) && defined(__ARM_NEON)
    if (used == batch_words && q.word_stride == 1) {
        uint64x2_t seen[4]{}, twice[4]{}, thrice[4]{}, live[4];
        for (int v = 0; v < 4; ++v) live[v] = vld1q_u64(active + 2 * v);
        for (int side = 0; side < 2; ++side) {
            for (uint64_t sites = q.masks[side]; sites; sites &= sites - 1) {
                const auto any = vorrq_u64(vorrq_u64(live[0], live[1]), vorrq_u64(live[2], live[3]));
                if (!vmaxvq_u32(vreinterpretq_u32_u64(any))) break;
                const auto* p = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
                for (int v = 0; v < 4; ++v) {
                    const auto mismatch = vld1q_u64(p + 2 * v);
                    const auto repeat = vandq_u64(seen[v], mismatch);
                    if constexpr (Limit == 3) {
                        // Read the preceding count planes before adding this site.
                        live[v] = vbicq_u64(live[v], vandq_u64(thrice[v], mismatch));
                        thrice[v] = vorrq_u64(thrice[v], vandq_u64(twice[v], mismatch));
                        twice[v] = vorrq_u64(twice[v], repeat);
                    } else if constexpr (Limit == 2) {
                        live[v] = vbicq_u64(live[v], vandq_u64(twice[v], mismatch));
                        twice[v] = vorrq_u64(twice[v], repeat);
                    } else {
                        live[v] = vbicq_u64(live[v], repeat);
                    }
                    seen[v] = vorrq_u64(seen[v], mismatch);
                }
            }
        }
        for (int v = 0; v < 4; ++v) vst1q_u64(out + 2 * v, live[v]);
        return;
    }
#endif
    for (size_t w = 0; w < used; ++w) {
        uint64_t seen = 0, twice = 0, thrice = 0, live = active[w];
        for (int side = 0; side < 2; ++side) {
            for (uint64_t sites = q.masks[side]; live && sites; sites &= sites - 1) {
                const uint64_t mismatch = q.planes[side][__builtin_ctzll(sites) * q.site_stride
                                                        + w * q.word_stride];
                if constexpr (Limit == 3) {
                    live &= ~(thrice & mismatch);
                    thrice |= twice & mismatch;
                    twice |= seen & mismatch;
                } else if constexpr (Limit == 2) {
                    live &= ~(twice & mismatch);
                    twice |= seen & mismatch;
                } else {
                    live &= ~(seen & mismatch);
                }
                seen |= mismatch;
            }
        }
        out[w] = live;
    }
}

// Only a matching query, allowance and block can reuse the last survivor set.
// Changes to the live slots, allele planes or order invalidate the cache.
class Cache {
    unsigned allowance_ = 0;
    size_t base_ = SIZE_MAX;
    uint64_t query_zero_ = 0, query_two_ = 0;
    uint64_t survivors_[batch_words]{};
public:
    void invalidate() { base_ = SIZE_MAX; }
    bool reusable(int first, uint64_t q0, uint64_t q2) const {
        return size_t(first-1) / batch_candidates * batch_words == base_ &&
               allowance_ == 0 && q0 == query_zero_ && q2 == query_two_;
    }

    int next(int first, int last, size_t words, size_t width, const uint64_t* active,
             const uint64_t* zero, const uint64_t* two, uint64_t q0, uint64_t q2, unsigned allowance = 0) {
        if (first > last) return last + 1;
        const size_t first_word = size_t(first - 1) / 64, last_word = size_t(last - 1) / 64;
#if TURBOHAP_RUNTIME_SCAN_LAYOUT
        const bool blocked = runtime_blocked_layout();
        const size_t word_stride = blocked ? 1 : width;
#elif TURBOHAP_FIXED_TILE_STRIDE
        constexpr size_t word_stride = 1;
#elif !TURBOHAP_TILED_SCAN
        const size_t word_stride = FINDHAP_ORDERED_LAYOUT ? width : 1;
        const size_t site_stride = FINDHAP_ORDERED_LAYOUT ? 1 : words;
#endif
        for (size_t base = first_word / batch_words * batch_words; base <= last_word; base += batch_words) {
            if (allowance != allowance_ || base != base_ || q0 != query_zero_ || q2 != query_two_) {
                // Keep the expression order of each timed kernel.
#if TURBOHAP_APPLE_ARM_NEON || TURBOHAP_BLOCKED_LOADS || TURBOHAP_RUNTIME_SCAN_LAYOUT
                const size_t used = std::min(batch_words, words - base);
#elif TURBOHAP_FIXED_TILE_STRIDE
                const size_t site_stride = std::min(batch_words, words - base);
#endif
#if TURBOHAP_TILED_SCAN || TURBOHAP_RUNTIME_SCAN_LAYOUT
                const size_t offset = base * width;
#else
                const size_t offset = base * word_stride;
#endif
#if TURBOHAP_RUNTIME_SCAN_LAYOUT
                Query q{{two + offset, zero + offset}, {q0, q2}, word_stride, blocked ? used : 1};
#elif (TURBOHAP_APPLE_ARM_NEON && TURBOHAP_TILED_SCAN) || TURBOHAP_BLOCKED_LOADS
                Query q{{two + offset, zero + offset}, {q0, q2}, 1, used};
#else
                Query q{{two + offset, zero + offset}, {q0, q2}, word_stride, site_stride};
#endif
#if FINDHAP_ORDERED_SCAN_ORDER == 1
                const bool swap = true;
#elif FINDHAP_ORDERED_SCAN_ORDER == 2
                const bool swap = q2 && (!q0 || __builtin_popcountll(q2) < __builtin_popcountll(q0));
#else
                const bool swap = false;
#endif
                if (swap) {
                    std::swap(q.planes[0], q.planes[1]);
                    std::swap(q.masks[0], q.masks[1]);
                }
#if !TURBOHAP_APPLE_ARM_NEON && !TURBOHAP_BLOCKED_LOADS && !TURBOHAP_RUNTIME_SCAN_LAYOUT
                const size_t used = std::min(batch_words, words - base);
#endif
                if (allowance == 2) {
                    at_most<2>(active + base, q, survivors_, used);
                } else if (allowance == 1) {
                    at_most<1>(active + base, q, survivors_, used);
                } else if (allowance == 3) {
                    at_most<3>(active + base, q, survivors_, used);
                } else if (used < batch_words) {
                    scalar(active + base, q, survivors_, used);
                } else {
#if TURBOHAP_X86_SCAN_DISPATCH
                    selected_kernel()(active + base, q, survivors_);
#elif defined(__ARM_NEON)
                    neon(active + base, q, survivors_);
#else
                    scalar(active + base, q, survivors_, batch_words);
#endif
                }
                base_ = base;
                allowance_ = allowance;
                query_zero_ = q0;
                query_two_ = q2;
            }
            const size_t end = std::min(base + batch_words, last_word + 1);
            for (size_t w = std::max(first_word, base); w < end; ++w) {
                uint64_t live = survivors_[w - base];
                if (w == first_word) live &= UINT64_MAX << ((first - 1) % 64);
                if (live) return std::min(last + 1, int(w * 64 + __builtin_ctzll(live) + 1));
            }
        }
        return last + 1;
    }
};
}


// Complete masks for short segments only.
namespace short18_findhap_ordered_scan {
inline constexpr bool bulk19() { return true; }
constexpr size_t batch_words = 8;
constexpr size_t batch_candidates = 64 * batch_words;

struct Bits64 {
    uint64_t z0 = 0, t0 = 0;
};

struct alignas(32) Bits128 {
    uint64_t z0 = 0, t0 = 0, z1 = 0, t1 = 0;
};

struct EntryView {
    const std::vector<Bits64>* v64 = nullptr;
    const std::vector<Bits128>* v128 = nullptr;
    bool wide = false;
    Bits128 get(int hap) const {
        if (!wide) {
            const Bits64& e = (*v64)[size_t(hap - 1)];
            return {e.z0, e.t0, 0, 0};
        }
        return (*v128)[size_t(hap - 1)];
    }
};

#if TURBOHAP_RUNTIME_SCAN_LAYOUT
inline bool runtime_blocked_layout() { return __builtin_cpu_supports("avx512f"); }
#endif

// Legacy plane indexing retained when 1 == 0.
inline size_t plane_index(size_t site, size_t word, size_t words, size_t width) {
#if TURBOHAP_TILED_SCAN || TURBOHAP_RUNTIME_SCAN_LAYOUT
#if TURBOHAP_RUNTIME_SCAN_LAYOUT
    if (!runtime_blocked_layout()) return word * width + site;
#endif
    const size_t base = word / batch_words * batch_words;
    const size_t stride = std::min(batch_words, words - base);
    return base * width + site * stride + word - base;
#elif FINDHAP_ORDERED_LAYOUT
    (void)words;
    return word * width + site;
#else
    (void)width;
    return site * words + word;
#endif
}

// Padded 512-candidate (8-word) tile layout:
// Each tile owns [two_0 .. two_{width-1}, zero_0 .. zero_{width-1}] at unit
// 64-byte cache-line spacing (eliminating power-of-2 L1D cache-set aliasing),
// and existing tiles never change offset when capacity doubles.
inline constexpr size_t tile_words(size_t width) {
    return 2 * width * batch_words;
}

// In-register 64x64 bit-matrix transpose (Warren, Hacker's Delight 7-3).
inline void transpose64x64(uint64_t a[64]) {
    static constexpr uint64_t masks[6] = {
        0x5555555555555555ULL,
        0x3333333333333333ULL,
        0x0F0F0F0F0F0F0F0FULL,
        0x00FF00FF00FF00FFULL,
        0x0000FFFF0000FFFFULL,
        0x00000000FFFFFFFFULL
    };
    for (int stage = 0; stage < 6; ++stage) {
        const int step = 1 << stage;
        const uint64_t mask = masks[stage];
        for (int block = 0; block < 64; block += (step << 1)) {
            for (int j = 0; j < step; ++j) {
                uint64_t& x = a[block + j];
                uint64_t& y = a[block + j + step];
                const uint64_t t = ((x >> step) ^ y) & mask;
                y ^= t;
                x ^= (t << step);
            }
        }
    }
}

struct Query {
    const uint64_t* planes[2];
    uint64_t masks[2];
    size_t word_stride;
    size_t site_stride;
};

inline void scalar(const uint64_t* active, const Query& query, uint64_t* out, size_t words) {
    for (size_t w = 0; w < words; ++w) {
        uint64_t live = active[w];
        for (int side = 0; side < 2; ++side) {
            for (uint64_t sites = query.masks[side]; sites && live; sites &= sites - 1) {
                const size_t site = __builtin_ctzll(sites);
                live &= ~query.planes[side][site * query.site_stride + w * query.word_stride];
            }
        }
        out[w] = live;
    }
}

// ExactCache may still reuse another tile's survivors after a miss. Like
// the vector kernels, publish all eight words on a hit and none on a miss.
inline bool exact_scalar_tile(const uint64_t* active, const uint64_t* tile,
                              const uint16_t* offsets, int m, int max_conflicts,
                              uint64_t* out) {
    uint64_t result[batch_words];
    auto publish = [&](uint64_t any) {
        if (!any) return false;
        std::memcpy(out, result, sizeof(result));
        return true;
    };
    if (max_conflicts >= m) {
        uint64_t any = 0;
        for (size_t w = 0; w < batch_words; ++w) { result[w] = active[w]; any |= active[w]; }
        return publish(any);
    }
    if (max_conflicts == 0) {
        uint64_t any_out = 0;
        for (size_t w = 0; w < batch_words; ++w) {
            uint64_t live = active[w];
            for (int idx = 0; idx < m && live; ++idx)
                live &= ~tile[offsets[idx] + w];
            result[w] = live;
            any_out |= live;
        }
        return publish(any_out);
    }
    const unsigned init = (max_conflicts <= 3) ? unsigned(3 - max_conflicts)
                        : (max_conflicts <= 7) ? unsigned(7 - max_conflicts)
                        : unsigned(127 - max_conflicts);
    const int bits = (max_conflicts <= 3) ? 2 : (max_conflicts <= 7) ? 3 : 7;
    uint64_t any_out = 0;
    for (size_t w = 0; w < batch_words; ++w) {
        uint64_t live = active[w];
        if (!live) { result[w] = 0; continue; }
        uint64_t b[7];
        for (int k = 0; k < bits; ++k) b[k] = ((init >> k) & 1u) ? ~uint64_t(0) : 0;
        for (int idx = 0; idx < m && live; ++idx) {
            uint64_t carry = tile[offsets[idx] + w];
            for (int k = 0; k < bits; ++k) {
                const uint64_t next_carry = b[k] & carry;
                b[k] ^= carry;
                carry = next_carry;
            }
            live &= ~carry;
        }
        result[w] = live;
        any_out |= live;
    }
    return publish(any_out);
}

// Direct zero-conflict scans consume sites only until all candidates die.
// Clamp unused high-half pointers even when their masks are empty.
struct DirectStreams {
    struct Stream {
        const uint64_t* base;
        uint64_t bits;
        const uint64_t* next() {
            auto* p = base + size_t(__builtin_ctzll(bits)) * batch_words;
            bits &= bits - 1;
            return p;
        }
    };
    Stream s[4];
    int remaining = 0;

    // Visit both polarities and both halves before draining any one stream.
#if TURBOHAP_X86_SCAN_DISPATCH && FINDHAP_X86_SHORT_INLINE
    // Keep the live vector across groups in the direct K=0 scanner.
    __attribute__((always_inline))
#endif
    int group(const uint64_t** planes) {
        if (s[0].bits && s[3].bits) {
            planes[0] = s[0].next();
            planes[1] = s[3].next();
            if (s[1].bits && s[2].bits) {
                planes[2] = s[1].next();
                planes[3] = s[2].next();
                return 4;
            }
            if (s[0].bits && s[3].bits) {
                planes[2] = s[0].next();
                planes[3] = s[3].next();
                return 4;
            }
            return 2;
        }
        int n = 0;
        while (remaining < 4 && n < 4) {
            auto& stream = s[remaining];
            if (stream.bits) planes[n++] = stream.next();
            else ++remaining;
        }
        return n;
    }
};

inline DirectStreams direct_streams(const uint64_t* tile, size_t width,
                                    uint64_t q0_0, uint64_t q2_0, uint64_t q0_1, uint64_t q2_1) {
    const uint64_t* two_lo = tile;
    const uint64_t* two_hi = tile + std::min(width, size_t(64)) * batch_words;
    const uint64_t* zero_lo = tile + width * batch_words;
    const uint64_t* zero_hi = tile + (width + std::min(width, size_t(64))) * batch_words;

    // Pair (low 0, high 2) and (low 2, high 0) to sample both ends & polarities early.
    const int n0 = __builtin_popcountll(q0_0) + __builtin_popcountll(q0_1);
    const int n2 = __builtin_popcountll(q2_0) + __builtin_popcountll(q2_1);
    DirectStreams streams;
    auto& s = streams.s;
    if (n2 && (!n0 || n2 < n0)) {
        s[0] = {zero_lo, q2_0}; s[1] = {two_hi, q0_1};
        s[2] = {zero_hi, q2_1}; s[3] = {two_lo, q0_0};
    } else {
        s[0] = {two_lo, q0_0};  s[1] = {zero_hi, q2_1};
        s[2] = {two_hi, q0_1};  s[3] = {zero_lo, q2_0};
    }

    return streams;
}

#if defined(__ARM_NEON) && !TURBOHAP_X86_SCAN_DISPATCH
inline bool neon_any_live(const uint64x2_t live[4]) {
    const uint64x2_t either = vorrq_u64(vorrq_u64(live[0], live[1]), vorrq_u64(live[2], live[3]));
#if defined(__aarch64__) || defined(__arm64__)
    return vmaxvq_u32(vreinterpretq_u32_u64(either)) != 0;
#else
    return (vgetq_lane_u64(either, 0) | vgetq_lane_u64(either, 1)) != 0;
#endif
}

// Direct zero-plan-overhead 512-candidate tile kernel for shallow tiles (Tiles 0..7):
// Interleaves 2 sites from one allele polarity/half and 2 sites from the other
// per 4-plane SIMD step so clustered decoys differing at either end or either
// polarity die within 1-3 iterations.
inline bool exact_neon_direct_k0(const uint64_t* active, const uint64_t* tile, size_t width,
                                 uint64_t q0_0, uint64_t q2_0, uint64_t q0_1, uint64_t q2_1,
                                 uint64_t* out) {
    uint64x2_t live[4] = {
        vld1q_u64(active + 0), vld1q_u64(active + 2),
        vld1q_u64(active + 4), vld1q_u64(active + 6)
    };
    auto streams = direct_streams(tile, width, q0_0, q2_0, q0_1, q2_1);
    auto& s = streams.s;

    // Interleaved fast drain while both primary streams have sites, then linear drain.
    while (s[0].bits && s[3].bits) {
        const uint64_t* p0 = s[0].base + size_t(__builtin_ctzll(s[0].bits)) * batch_words;
        s[0].bits &= s[0].bits - 1;
        const uint64_t* p1 = s[3].base + size_t(__builtin_ctzll(s[3].bits)) * batch_words;
        s[3].bits &= s[3].bits - 1;
        if (s[1].bits && s[2].bits) {
            const uint64_t* p2 = s[1].base + size_t(__builtin_ctzll(s[1].bits)) * batch_words;
            s[1].bits &= s[1].bits - 1;
            const uint64_t* p3 = s[2].base + size_t(__builtin_ctzll(s[2].bits)) * batch_words;
            s[2].bits &= s[2].bits - 1;
            for (size_t v = 0; v < 4; ++v) {
                const uint64x2_t u01 = vorrq_u64(vld1q_u64(p0 + 2 * v), vld1q_u64(p1 + 2 * v));
                const uint64x2_t u23 = vorrq_u64(vld1q_u64(p2 + 2 * v), vld1q_u64(p3 + 2 * v));
                live[v] = vbicq_u64(live[v], vorrq_u64(u01, u23));
            }
        } else if (s[0].bits && s[3].bits) {
            const uint64_t* p2 = s[0].base + size_t(__builtin_ctzll(s[0].bits)) * batch_words;
            s[0].bits &= s[0].bits - 1;
            const uint64_t* p3 = s[3].base + size_t(__builtin_ctzll(s[3].bits)) * batch_words;
            s[3].bits &= s[3].bits - 1;
            for (size_t v = 0; v < 4; ++v) {
                const uint64x2_t u01 = vorrq_u64(vld1q_u64(p0 + 2 * v), vld1q_u64(p1 + 2 * v));
                const uint64x2_t u23 = vorrq_u64(vld1q_u64(p2 + 2 * v), vld1q_u64(p3 + 2 * v));
                live[v] = vbicq_u64(live[v], vorrq_u64(u01, u23));
            }
        } else {
            for (size_t v = 0; v < 4; ++v)
                live[v] = vbicq_u64(live[v], vorrq_u64(vld1q_u64(p0 + 2 * v), vld1q_u64(p1 + 2 * v)));
        }
        if (!neon_any_live(live)) return false;
    }

    for (int g = 0; g < 4; ++g) {
        uint64_t sites = s[g].bits;
        const uint64_t* base = s[g].base;
        while (sites) {
            const uint64_t* p0 = base + size_t(__builtin_ctzll(sites)) * batch_words;
            sites &= sites - 1;
            if (!sites) {
                for (size_t v = 0; v < 4; ++v) live[v] = vbicq_u64(live[v], vld1q_u64(p0 + 2 * v));
                if (!neon_any_live(live)) return false;
                break;
            }
            const uint64_t* p1 = base + size_t(__builtin_ctzll(sites)) * batch_words;
            sites &= sites - 1;
            if (!sites) {
                for (size_t v = 0; v < 4; ++v)
                    live[v] = vbicq_u64(live[v], vorrq_u64(vld1q_u64(p0 + 2 * v), vld1q_u64(p1 + 2 * v)));
                if (!neon_any_live(live)) return false;
                break;
            }
            const uint64_t* p2 = base + size_t(__builtin_ctzll(sites)) * batch_words;
            sites &= sites - 1;
            if (!sites) {
                for (size_t v = 0; v < 4; ++v) {
                    const uint64x2_t u = vorrq_u64(vld1q_u64(p0 + 2 * v),
                                                   vorrq_u64(vld1q_u64(p1 + 2 * v), vld1q_u64(p2 + 2 * v)));
                    live[v] = vbicq_u64(live[v], u);
                }
                if (!neon_any_live(live)) return false;
                break;
            }
            const uint64_t* p3 = base + size_t(__builtin_ctzll(sites)) * batch_words;
            sites &= sites - 1;
            for (size_t v = 0; v < 4; ++v) {
                const uint64x2_t u01 = vorrq_u64(vld1q_u64(p0 + 2 * v), vld1q_u64(p1 + 2 * v));
                const uint64x2_t u23 = vorrq_u64(vld1q_u64(p2 + 2 * v), vld1q_u64(p3 + 2 * v));
                live[v] = vbicq_u64(live[v], vorrq_u64(u01, u23));
            }
            if (!neon_any_live(live)) return false;
        }
    }
    if (!neon_any_live(live)) return false;
    for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2 * v, live[v]);
    return true;
}

inline bool exact_neon_tile(const uint64_t* active, const uint64_t* tile,
                            const uint16_t* offsets, int m, int max_conflicts,
                            uint64_t* out) {
    uint64x2_t live[4] = {
        vld1q_u64(active + 0), vld1q_u64(active + 2),
        vld1q_u64(active + 4), vld1q_u64(active + 6)
    };
    if (max_conflicts >= m) {
        if (!neon_any_live(live)) return false;
        for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2 * v, live[v]);
        return true;
    }
    int idx = 0;
    if (max_conflicts == 0) {
        for (; idx + 4 <= m; idx += 4) {
            const uint64_t* p0 = tile + offsets[idx + 0];
            const uint64_t* p1 = tile + offsets[idx + 1];
            const uint64_t* p2 = tile + offsets[idx + 2];
            const uint64_t* p3 = tile + offsets[idx + 3];
            for (size_t v = 0; v < 4; ++v) {
                const uint64x2_t u01 = vorrq_u64(vld1q_u64(p0 + 2 * v), vld1q_u64(p1 + 2 * v));
                const uint64x2_t u23 = vorrq_u64(vld1q_u64(p2 + 2 * v), vld1q_u64(p3 + 2 * v));
                live[v] = vbicq_u64(live[v], vorrq_u64(u01, u23));
            }
            if (!neon_any_live(live)) return false;
        }
        for (; idx < m; ++idx) {
            const uint64_t* p = tile + offsets[idx];
            for (size_t v = 0; v < 4; ++v)
                live[v] = vbicq_u64(live[v], vld1q_u64(p + 2 * v));
        }
        if (!neon_any_live(live)) return false;
        for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2 * v, live[v]);
        return true;
    }
    if (max_conflicts == 1) {
        uint64x2_t ge1[4] = {vdupq_n_u64(0), vdupq_n_u64(0), vdupq_n_u64(0), vdupq_n_u64(0)};
        while (idx < m) {
            const int stop = std::min(m, idx + 4);
            for (; idx < stop; ++idx) {
                const uint64_t* p = tile + offsets[idx];
                for (size_t v = 0; v < 4; ++v) {
                    const uint64x2_t x = vld1q_u64(p + 2 * v);
                    live[v] = vbicq_u64(live[v], vandq_u64(ge1[v], x));
                    ge1[v] = vorrq_u64(ge1[v], x);
                }
            }
            if (!neon_any_live(live)) return false;
        }
        for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2 * v, live[v]);
        return true;
    }
    if (max_conflicts <= 3) {
        const unsigned init = unsigned(3 - max_conflicts);
        const uint64x2_t i0 = vdupq_n_u64((init & 1u) ? ~uint64_t(0) : 0);
        const uint64x2_t i1 = vdupq_n_u64((init & 2u) ? ~uint64_t(0) : 0);
        uint64x2_t b0[4] = {i0, i0, i0, i0}, b1[4] = {i1, i1, i1, i1};
        while (idx < m) {
            const int stop = std::min(m, idx + 4);
            for (; idx < stop; ++idx) {
                const uint64_t* p = tile + offsets[idx];
                for (size_t v = 0; v < 4; ++v) {
                    const uint64x2_t x = vld1q_u64(p + 2 * v);
                    const uint64x2_t c0 = vandq_u64(b0[v], x);
                    b0[v] = veorq_u64(b0[v], x);
                    live[v] = vbicq_u64(live[v], vandq_u64(b1[v], c0));
                    b1[v] = veorq_u64(b1[v], c0);
                }
            }
            if (!neon_any_live(live)) return false;
        }
        for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2 * v, live[v]);
        return true;
    }
    if (max_conflicts <= 7) {
        const unsigned init = unsigned(7 - max_conflicts);
        const uint64x2_t i0 = vdupq_n_u64((init & 1u) ? ~uint64_t(0) : 0);
        const uint64x2_t i1 = vdupq_n_u64((init & 2u) ? ~uint64_t(0) : 0);
        const uint64x2_t i2 = vdupq_n_u64((init & 4u) ? ~uint64_t(0) : 0);
        uint64x2_t b0[4] = {i0, i0, i0, i0}, b1[4] = {i1, i1, i1, i1}, b2[4] = {i2, i2, i2, i2};
        while (idx < m) {
            const int stop = std::min(m, idx + 4);
            for (; idx < stop; ++idx) {
                const uint64_t* p = tile + offsets[idx];
                for (size_t v = 0; v < 4; ++v) {
                    const uint64x2_t x = vld1q_u64(p + 2 * v);
                    const uint64x2_t c0 = vandq_u64(b0[v], x);
                    b0[v] = veorq_u64(b0[v], x);
                    const uint64x2_t c1 = vandq_u64(b1[v], c0);
                    b1[v] = veorq_u64(b1[v], c0);
                    live[v] = vbicq_u64(live[v], vandq_u64(b2[v], c1));
                    b2[v] = veorq_u64(b2[v], c1);
                }
            }
            if (!neon_any_live(live)) return false;
        }
        for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2 * v, live[v]);
        return true;
    }
    const unsigned init = unsigned(127 - max_conflicts);
    uint64x2_t b[7][4];
    for (int k = 0; k < 7; ++k) {
        const uint64x2_t ik = vdupq_n_u64(((init >> k) & 1u) ? ~uint64_t(0) : 0);
        for (size_t v = 0; v < 4; ++v) b[k][v] = ik;
    }
    while (idx < m) {
        const int stop = std::min(m, idx + 4);
        for (; idx < stop; ++idx) {
            const uint64_t* p = tile + offsets[idx];
            for (size_t v = 0; v < 4; ++v) {
                uint64x2_t carry = vld1q_u64(p + 2 * v);
                for (int k = 0; k < 7; ++k) {
                    const uint64x2_t next_carry = vandq_u64(b[k][v], carry);
                    b[k][v] = veorq_u64(b[k][v], carry);
                    carry = next_carry;
                }
                live[v] = vbicq_u64(live[v], carry);
            }
        }
        if (!neon_any_live(live)) return false;
    }
    for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2 * v, live[v]);
    return true;
}
#endif

#if TURBOHAP_X86_SCAN_DISPATCH
__attribute__((target("avx2")))
inline bool direct_avx2(const uint64_t* active, DirectStreams& streams, uint64_t* out) {
    auto lo = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active));
    auto hi = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active + 4));
    const uint64_t* planes[4];
    for (;;) {
        const auto any = _mm256_or_si256(lo, hi);
        if (_mm256_testz_si256(any, any)) return false;
        const int n = streams.group(planes);
        if (!n) break;
#if FINDHAP_X86_SHORT_BOUNDED
        // group() returns at most four pointers. Never read a tail entry.
        auto low = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(planes[0]));
        auto high = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(planes[0] + 4));
        for (int i = 1; i < 4; ++i) {
            if (i == n) break;
#else
        __m256i low{}, high{};
        for (int i = 0; i < n; ++i) {
#endif
            low = _mm256_or_si256(low, _mm256_loadu_si256(reinterpret_cast<const __m256i*>(planes[i])));
            high = _mm256_or_si256(high, _mm256_loadu_si256(reinterpret_cast<const __m256i*>(planes[i] + 4)));
        }
        lo = _mm256_andnot_si256(low, lo);
        hi = _mm256_andnot_si256(high, hi);
    }
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), lo);
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + 4), hi);
    return true;
}

__attribute__((target("avx512f")))
inline bool direct_avx512(const uint64_t* active, DirectStreams& streams, uint64_t* out) {
    auto live = _mm512_loadu_si512(active);
    const uint64_t* planes[4];
    for (;;) {
        if (!_mm512_test_epi64_mask(live, live)) return false;
        const int n = streams.group(planes);
        if (!n) break;
#if FINDHAP_X86_SHORT_BOUNDED
        auto conflicts = _mm512_loadu_si512(planes[0]);
        if (n > 1) conflicts = _mm512_or_si512(conflicts, _mm512_loadu_si512(planes[1]));
        if (n > 2) conflicts = _mm512_or_si512(conflicts, _mm512_loadu_si512(planes[2]));
        if (n > 3) conflicts = _mm512_or_si512(conflicts, _mm512_loadu_si512(planes[3]));
#else
        __m512i conflicts{};
        for (int i = 0; i < n; ++i)
            conflicts = _mm512_or_si512(conflicts, _mm512_loadu_si512(planes[i]));
#endif
        live = _mm512_andnot_si512(conflicts, live);
    }
    _mm512_storeu_si512(out, live);
    return true;
}

using DirectKernel = bool (*)(const uint64_t*, DirectStreams&, uint64_t*);
inline DirectKernel selected_direct_kernel() {
    static const DirectKernel kernel = __builtin_cpu_supports("avx512f") ? direct_avx512 :
                                       __builtin_cpu_supports("avx2") ? direct_avx2 : nullptr;
    return kernel;
}

__attribute__((target("avx512f")))
inline bool exact_avx512_tile(const uint64_t* active, const uint64_t* tile,
                              const uint16_t* offsets, int m, int max_conflicts,
                              uint64_t* out) {
    __m512i live = _mm512_loadu_si512(active);
    if (max_conflicts >= m) {
        if (!_mm512_test_epi64_mask(live, live)) return false;
        _mm512_storeu_si512(out, live);
        return true;
    }
    int idx = 0;
    if (max_conflicts == 0) {
        for (; idx + 4 <= m; idx += 4) {
            const __m512i u01 = _mm512_or_si512(_mm512_loadu_si512(tile + offsets[idx + 0]),
                                                _mm512_loadu_si512(tile + offsets[idx + 1]));
            const __m512i u23 = _mm512_or_si512(_mm512_loadu_si512(tile + offsets[idx + 2]),
                                                _mm512_loadu_si512(tile + offsets[idx + 3]));
            live = _mm512_andnot_si512(_mm512_or_si512(u01, u23), live);
            if (!_mm512_test_epi64_mask(live, live)) return false;
        }
        for (; idx < m; ++idx)
            live = _mm512_andnot_si512(_mm512_loadu_si512(tile + offsets[idx]), live);
        if (!_mm512_test_epi64_mask(live, live)) return false;
        _mm512_storeu_si512(out, live);
        return true;
    }
    const unsigned init = (max_conflicts <= 3) ? unsigned(3 - max_conflicts)
                        : (max_conflicts <= 7) ? unsigned(7 - max_conflicts)
                        : unsigned(127 - max_conflicts);
    const int bits = (max_conflicts <= 3) ? 2 : (max_conflicts <= 7) ? 3 : 7;
    __m512i b[7];
    for (int k = 0; k < bits; ++k)
        b[k] = ((init >> k) & 1u) ? _mm512_set1_epi64(-1LL) : _mm512_setzero_si512();
    while (idx < m) {
        const int stop = std::min(m, idx + 4);
        for (; idx < stop; ++idx) {
            __m512i carry = _mm512_loadu_si512(tile + offsets[idx]);
            for (int k = 0; k < bits; ++k) {
                const __m512i next_carry = _mm512_and_si512(b[k], carry);
                b[k] = _mm512_xor_si512(b[k], carry);
                carry = next_carry;
            }
            live = _mm512_andnot_si512(carry, live);
        }
        if (!_mm512_test_epi64_mask(live, live)) return false;
    }
    _mm512_storeu_si512(out, live);
    return true;
}

__attribute__((target("avx2")))
inline bool any19(__m256i lo, __m256i hi) {
    const __m256i both = _mm256_or_si256(lo, hi);
    return !_mm256_testz_si256(both, both);
}
__attribute__((target("avx2")))
inline bool exact_avx2_tile(const uint64_t* active, const uint64_t* tile,
                            const uint16_t* offsets, int m, int max_conflicts,
                            uint64_t* out) {
    __m256i lo = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active));
    __m256i hi = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active + 4));
    if (max_conflicts >= m) {
        if (!any19(lo,hi)) return false;
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), lo);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + 4), hi);
        return true;
    }
    int idx = 0;
    if (max_conflicts == 0) {
        for (; idx + 4 <= m; idx += 4) {
            const uint64_t* p0 = tile + offsets[idx + 0];
            const uint64_t* p1 = tile + offsets[idx + 1];
            const uint64_t* p2 = tile + offsets[idx + 2];
            const uint64_t* p3 = tile + offsets[idx + 3];
            const __m256i l01 = _mm256_or_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p0)),
                                                _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p1)));
            const __m256i l23 = _mm256_or_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p2)),
                                                _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p3)));
            const __m256i h01 = _mm256_or_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p0 + 4)),
                                                _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p1 + 4)));
            const __m256i h23 = _mm256_or_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p2 + 4)),
                                                _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p3 + 4)));
            lo = _mm256_andnot_si256(_mm256_or_si256(l01, l23), lo);
            hi = _mm256_andnot_si256(_mm256_or_si256(h01, h23), hi);
            if (!any19(lo,hi)) return false;
        }
        for (; idx < m; ++idx) {
            const uint64_t* p = tile + offsets[idx];
            lo = _mm256_andnot_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)), lo);
            hi = _mm256_andnot_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p + 4)), hi);
        }
        if (!any19(lo,hi)) return false;
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), lo);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + 4), hi);
        return true;
    }
    const unsigned init = (max_conflicts <= 3) ? unsigned(3 - max_conflicts)
                        : (max_conflicts <= 7) ? unsigned(7 - max_conflicts)
                        : unsigned(127 - max_conflicts);
    const int bits = (max_conflicts <= 3) ? 2 : (max_conflicts <= 7) ? 3 : 7;
    __m256i blo[7], bhi[7];
    for (int k = 0; k < bits; ++k) {
        const __m256i ik = ((init >> k) & 1u) ? _mm256_set1_epi64x(-1LL) : _mm256_setzero_si256();
        blo[k] = bhi[k] = ik;
    }
    while (idx < m) {
        const int stop = std::min(m, idx + 4);
        for (; idx < stop; ++idx) {
            const uint64_t* p = tile + offsets[idx];
            __m256i clo = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p));
            __m256i chi = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p + 4));
            for (int k = 0; k < bits; ++k) {
                const __m256i nlo = _mm256_and_si256(blo[k], clo);
                const __m256i nhi = _mm256_and_si256(bhi[k], chi);
                blo[k] = _mm256_xor_si256(blo[k], clo);
                bhi[k] = _mm256_xor_si256(bhi[k], chi);
                clo = nlo; chi = nhi;
            }
            lo = _mm256_andnot_si256(clo, lo);
            hi = _mm256_andnot_si256(chi, hi);
        }
        if (!any19(lo,hi)) return false;
    }
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), lo);
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + 4), hi);
    return true;
}

using ExactKernel = bool (*)(const uint64_t*, const uint64_t*, const uint16_t*, int, int, uint64_t*);
inline ExactKernel selected_exact_kernel() {
    static const ExactKernel kernel = __builtin_cpu_supports("avx512f") ? exact_avx512_tile :
                                      __builtin_cpu_supports("avx2") ? exact_avx2_tile : exact_scalar_tile;
    return kernel;
}

// Legacy kernels retained when 1 == 0
__attribute__((target("avx512f")))
inline void avx512(const uint64_t* active, const Query& q, uint64_t* out) {
#if !TURBOHAP_TILED_SCAN && !TURBOHAP_RUNTIME_SCAN_LAYOUT
    const int w = static_cast<int>(q.word_stride);
    const __m256i offsets = _mm256_setr_epi32(0, w, 2*w, 3*w, 4*w, 5*w, 6*w, 7*w);
#endif
    __m512i live = _mm512_loadu_si512(active);
    for (int side = 0; side < 2; ++side) {
        for (uint64_t sites = q.masks[side]; sites && _mm512_test_epi64_mask(live, live); sites &= sites - 1) {
            const auto* plane = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
#if TURBOHAP_TILED_SCAN || TURBOHAP_RUNTIME_SCAN_LAYOUT
            live = _mm512_andnot_si512(_mm512_loadu_si512(plane), live);
#else
            live = _mm512_andnot_si512(_mm512_i32gather_epi64(offsets, plane, 8), live);
#endif
        }
    }
    _mm512_storeu_si512(out, live);
}

__attribute__((target("avx2")))
inline void avx2(const uint64_t* active, const Query& q, uint64_t* out) {
#if !TURBOHAP_FIXED_TILE_STRIDE
    const int w = static_cast<int>(q.word_stride);
#endif
#if !TURBOHAP_FIXED_TILE_STRIDE && !TURBOHAP_NATIVE_MILAN
    const __m128i offsets = _mm_setr_epi32(0, w, 2*w, 3*w);
#endif
    __m256i lo = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active));
    __m256i hi = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(active + 4));
    for (int side = 0; side < 2; ++side) {
        for (uint64_t sites = q.masks[side]; sites; sites &= sites - 1) {
            const __m256i both = _mm256_or_si256(lo, hi);
            if (_mm256_testz_si256(both, both)) break;
            const auto* plane = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
#if TURBOHAP_FIXED_TILE_STRIDE
            lo = _mm256_andnot_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(plane)), lo);
            hi = _mm256_andnot_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(plane + 4)), hi);
#elif TURBOHAP_NATIVE_MILAN
            lo = _mm256_andnot_si256(_mm256_setr_epi64x(plane[0*w], plane[1*w], plane[2*w], plane[3*w]), lo);
            hi = _mm256_andnot_si256(_mm256_setr_epi64x(plane[4*w], plane[5*w], plane[6*w], plane[7*w]), hi);
#else
            lo = _mm256_andnot_si256(_mm256_i32gather_epi64(reinterpret_cast<const long long*>(plane), offsets, 8), lo);
            hi = _mm256_andnot_si256(_mm256_i32gather_epi64(reinterpret_cast<const long long*>(plane + 4*w), offsets, 8), hi);
#endif
        }
    }
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), lo);
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + 4), hi);
}

inline void scalar_full(const uint64_t* active, const Query& q, uint64_t* out) {
    scalar(active, q, out, batch_words);
}
using Kernel = void (*)(const uint64_t*, const Query&, uint64_t*);
inline Kernel selected_kernel() {
    static const Kernel kernel = __builtin_cpu_supports("avx512f") ? avx512 :
                                 __builtin_cpu_supports("avx2") ? avx2 : scalar_full;
    return kernel;
}
#elif defined(__ARM_NEON)
inline void neon(const uint64_t* active, const Query& q, uint64_t* out) {
    uint64x2_t live[4];
    for (size_t v = 0; v < 4; ++v) live[v] = vld1q_u64(active + 2*v);
    for (int side = 0; side < 2; ++side) {
        for (uint64_t sites = q.masks[side]; sites; sites &= sites - 1) {
            const auto either = vorrq_u64(vorrq_u64(live[0], live[1]), vorrq_u64(live[2], live[3]));
#if defined(__aarch64__) || defined(__arm64__)
            if (!vmaxvq_u32(vreinterpretq_u32_u64(either))) break;
#else
            if (!(vgetq_lane_u64(either, 0) | vgetq_lane_u64(either, 1))) break;
#endif
            const auto* plane = q.planes[side] + __builtin_ctzll(sites) * q.site_stride;
            for (size_t v = 0; v < 4; ++v) {
#if TURBOHAP_FIXED_TILE_STRIDE
                const auto conflicts = vld1q_u64(plane + 2*v);
#else
                const auto* p = plane + 2*v*q.word_stride;
#if TURBOHAP_APPLE_ARM_NEON || TURBOHAP_BLOCKED_LOADS
                const auto conflicts = q.word_stride == 1 ? vld1q_u64(p) :
                    vcombine_u64(vld1_u64(p), vld1_u64(p + q.word_stride));
#else
                const auto conflicts = vcombine_u64(vld1_u64(p), vld1_u64(p + q.word_stride));
#endif
#endif
                live[v] = vbicq_u64(live[v], conflicts);
            }
        }
    }
    for (size_t v = 0; v < 4; ++v) vst1q_u64(out + 2*v, live[v]);
}
#endif

inline const char* backend() {
#if TURBOHAP_X86_SCAN_DISPATCH
    const Kernel kernel = selected_kernel();
    if (kernel == avx512) return "AVX-512F";
    if (kernel == avx2) return "AVX2";
#elif defined(__ARM_NEON)
    return "NEON";
#endif
    return "scalar";
}

// ============================================================================
// ExactCache: padded 8-word (512-candidate) tile scanner with zero-overhead
// direct interleaved scanning on the first 8 tiles (4,096 candidates) and
// lazy branchless selectivity-ordered plan construction on deeper/error scans.
// ============================================================================
class ExactCache {
    size_t base_ = SIZE_MAX;
    uint64_t q0_0_ = 0, q2_0_ = 0, q0_1_ = 0, q2_1_ = 0;
    int max_conflicts_ = -1;
    bool plan_valid_ = false;
    int direct_tiles_ = 0;
    uint64_t plan_q0_0_ = 0, plan_q2_0_ = 0, plan_q0_1_ = 0, plan_q2_1_ = 0;
    int num_offsets_ = 0;
    uint16_t offsets_[128]{};
    uint64_t survivors_[batch_words]{};

    void build_plan(size_t width, int active_count,
                    uint64_t q0_0, uint64_t q2_0, uint64_t q0_1, uint64_t q2_1,
                    const uint32_t* count_zero, const uint32_t* count_two) {
        const uint32_t n = uint32_t(std::max(active_count, 1));
        const uint32_t t3 = (n * 5u) >> 3;
        const uint32_t t2 = (n * 3u) >> 3;
        const uint32_t t1 = n >> 3;
        uint16_t buckets[4][128];
        int counts[4] = {0, 0, 0, 0};
        auto push = [&](uint32_t kc, uint16_t off) {
            if (kc == 0) return;
            const int b = int(kc >= t1) + int(kc >= t2) + int(kc >= t3);
            buckets[b][counts[b]++] = off;
        };
        for (uint64_t m = q0_0; m; m &= m - 1) {
            const size_t l = size_t(__builtin_ctzll(m));
            push(count_two[l], uint16_t(l * batch_words));
        }
        for (uint64_t m = q0_1; m; m &= m - 1) {
            const size_t l = 64 + size_t(__builtin_ctzll(m));
            push(count_two[l], uint16_t(l * batch_words));
        }
        for (uint64_t m = q2_0; m; m &= m - 1) {
            const size_t l = size_t(__builtin_ctzll(m));
            push(count_zero[l], uint16_t((width + l) * batch_words));
        }
        for (uint64_t m = q2_1; m; m &= m - 1) {
            const size_t l = 64 + size_t(__builtin_ctzll(m));
            push(count_zero[l], uint16_t((width + l) * batch_words));
        }
        int pos = 0;
        for (int b = 3; b >= 0; --b) {
            if (counts[b]) {
                std::memcpy(offsets_ + pos, buckets[b], size_t(counts[b]) * sizeof(uint16_t));
                pos += counts[b];
            }
        }
        num_offsets_ = pos;
        plan_q0_0_ = q0_0; plan_q2_0_ = q2_0; plan_q0_1_ = q0_1; plan_q2_1_ = q2_1;
        plan_valid_ = true;
    }

public:
    void invalidate() {
        base_ = SIZE_MAX;
        plan_valid_ = false;
        direct_tiles_ = 0;
    }

    int next_single_locus(int first, int last, size_t width,
                          const uint64_t* active, const uint64_t* planes,
                          const uint32_t* count_zero, const uint32_t* count_two,
                          uint64_t q0_0, uint64_t q2_0, uint64_t q0_1, uint64_t q2_1) const {
        if (first > last) return last + 1;
        size_t same_offset = 0;
        uint32_t available = 0;
        if (q0_0) {
            const size_t l = size_t(__builtin_ctzll(q0_0));
            available = count_zero[l]; same_offset = (width + l) * batch_words;
        } else if (q2_0) {
            const size_t l = size_t(__builtin_ctzll(q2_0));
            available = count_two[l]; same_offset = l * batch_words;
        } else if (q0_1) {
            const size_t l = 64 + size_t(__builtin_ctzll(q0_1));
            available = count_zero[l]; same_offset = (width + l) * batch_words;
        } else {
            const size_t l = 64 + size_t(__builtin_ctzll(q2_1));
            available = count_two[l]; same_offset = l * batch_words;
        }
        if (!available) return last + 1;
        const size_t first_word = size_t(first - 1) / 64, last_word = size_t(last - 1) / 64;
        const size_t t_words = tile_words(width);
        for (size_t w = first_word; w <= last_word; ++w) {
            uint64_t live = planes[(w / batch_words) * t_words + same_offset + (w % batch_words)] & active[w];
            if (w == first_word) live &= UINT64_MAX << ((first - 1) % 64);
            if (live) return std::min(last + 1, int(w * 64 + __builtin_ctzll(live) + 1));
        }
        return last + 1;
    }

    int next(int first, int last, size_t width, int active_count,
             const uint64_t* active, const uint64_t* planes,
             const uint32_t* count_zero, const uint32_t* count_two,
             uint64_t q0_0, uint64_t q2_0, uint64_t q0_1, uint64_t q2_1,
             int max_conflicts) {
        if (first > last) return last + 1;
        const size_t first_word = size_t(first - 1) / 64, last_word = size_t(last - 1) / 64;
        const size_t t_words = tile_words(width);

        const bool same_plan_query = (q0_0 == plan_q0_0_ && q2_0 == plan_q2_0_ &&
                                      q0_1 == plan_q0_1_ && q2_1 == plan_q2_1_);
        if (!same_plan_query) {
            plan_valid_ = false;
            direct_tiles_ = 0;
            plan_q0_0_ = q0_0; plan_q2_0_ = q2_0; plan_q0_1_ = q0_1; plan_q2_1_ = q2_1;
        }

        for (size_t base = first_word / batch_words * batch_words; base <= last_word; base += batch_words) {
            if (base != base_ || max_conflicts != max_conflicts_ ||
                q0_0 != q0_0_ || q2_0 != q2_0_ || q0_1 != q0_1_ || q2_1 != q2_1_) {
                const uint64_t* tile = planes + (base / batch_words) * t_words;
                bool any_survivor;
#if TURBOHAP_X86_SCAN_DISPATCH
                if (max_conflicts == 0 && !plan_valid_ && direct_tiles_ < 8 && selected_direct_kernel()) {
                    ++direct_tiles_;
                    auto streams = direct_streams(tile, width, q0_0, q2_0, q0_1, q2_1);
                    any_survivor = selected_direct_kernel()(active + base, streams, survivors_);
                } else
#elif defined(__ARM_NEON)
                if (max_conflicts == 0 && !plan_valid_ && direct_tiles_ < 8) {
                    ++direct_tiles_;
                    any_survivor = exact_neon_direct_k0(
                        active + base, tile, width, q0_0, q2_0, q0_1, q2_1, survivors_);
                } else
#endif
                {
                    if (!plan_valid_) {
                        build_plan(width, active_count, q0_0, q2_0, q0_1, q2_1, count_zero, count_two);
                    }
#if TURBOHAP_X86_SCAN_DISPATCH
                    any_survivor = selected_exact_kernel()(active + base, tile, offsets_, num_offsets_, max_conflicts, survivors_);
#elif defined(__ARM_NEON)
                    any_survivor = exact_neon_tile(active + base, tile, offsets_, num_offsets_, max_conflicts, survivors_);
#else
                    any_survivor = exact_scalar_tile(active + base, tile, offsets_, num_offsets_, max_conflicts, survivors_);
#endif
                }
                if (!any_survivor) {
                    if (base == base_) base_ = SIZE_MAX;
                    continue;
                }
                base_ = base;
                q0_0_ = q0_0; q2_0_ = q2_0; q0_1_ = q0_1; q2_1_ = q2_1;
                max_conflicts_ = max_conflicts;
            }
            const size_t end = std::min(base + batch_words, last_word + 1);
            for (size_t w = std::max(first_word, base); w < end; ++w) {
                uint64_t live = survivors_[w - base];
                if (w == first_word) live &= UINT64_MAX << ((first - 1) % 64);
                if (live) return std::min(last + 1, int(w * 64 + __builtin_ctzll(live) + 1));
            }
        }
        return last + 1;
    }
};

// Legacy Cache retained when 1 == 0
class Cache {
    size_t base_ = SIZE_MAX;
    uint64_t query_zero_ = 0, query_two_ = 0;
    uint64_t survivors_[batch_words]{};
public:
    void invalidate() { base_ = SIZE_MAX; }

    int next(int first, int last, size_t words, size_t width, const uint64_t* active,
             const uint64_t* zero, const uint64_t* two, uint64_t q0, uint64_t q2) {
        if (first > last) return last + 1;
        const size_t first_word = size_t(first - 1) / 64, last_word = size_t(last - 1) / 64;
#if TURBOHAP_RUNTIME_SCAN_LAYOUT
        const bool blocked = runtime_blocked_layout();
        const size_t word_stride = blocked ? 1 : width;
#elif TURBOHAP_FIXED_TILE_STRIDE
        constexpr size_t word_stride = 1;
#elif !TURBOHAP_TILED_SCAN
        const size_t word_stride = FINDHAP_ORDERED_LAYOUT ? width : 1;
        const size_t site_stride = FINDHAP_ORDERED_LAYOUT ? 1 : words;
#endif
        for (size_t base = first_word / batch_words * batch_words; base <= last_word; base += batch_words) {
            if (base != base_ || q0 != query_zero_ || q2 != query_two_) {
#if TURBOHAP_APPLE_ARM_NEON || TURBOHAP_BLOCKED_LOADS || TURBOHAP_RUNTIME_SCAN_LAYOUT
                const size_t used = std::min(batch_words, words - base);
#elif TURBOHAP_FIXED_TILE_STRIDE
                const size_t site_stride = std::min(batch_words, words - base);
#endif
#if TURBOHAP_TILED_SCAN || TURBOHAP_RUNTIME_SCAN_LAYOUT
                const size_t offset = base * width;
#else
                const size_t offset = base * word_stride;
#endif
#if TURBOHAP_RUNTIME_SCAN_LAYOUT
                Query q{{two + offset, zero + offset}, {q0, q2}, word_stride, blocked ? used : 1};
#elif (TURBOHAP_APPLE_ARM_NEON && TURBOHAP_TILED_SCAN) || TURBOHAP_BLOCKED_LOADS
                Query q{{two + offset, zero + offset}, {q0, q2}, 1, used};
#else
                Query q{{two + offset, zero + offset}, {q0, q2}, word_stride, site_stride};
#endif
#if FINDHAP_ORDERED_SCAN_ORDER == 1
                const bool swap = true;
#elif FINDHAP_ORDERED_SCAN_ORDER == 2
                const bool swap = q2 && (!q0 || __builtin_popcountll(q2) < __builtin_popcountll(q0));
#else
                const bool swap = false;
#endif
                if (swap) {
                    std::swap(q.planes[0], q.planes[1]);
                    std::swap(q.masks[0], q.masks[1]);
                }
#if !TURBOHAP_APPLE_ARM_NEON && !TURBOHAP_BLOCKED_LOADS && !TURBOHAP_RUNTIME_SCAN_LAYOUT
                const size_t used = std::min(batch_words, words - base);
#endif
                if (used < batch_words) {
                    scalar(active + base, q, survivors_, used);
                } else {
#if TURBOHAP_X86_SCAN_DISPATCH
                    selected_kernel()(active + base, q, survivors_);
#elif defined(__ARM_NEON)
                    neon(active + base, q, survivors_);
#else
                    scalar(active + base, q, survivors_, batch_words);
#endif
                }
                base_ = base;
                query_zero_ = q0;
                query_two_ = q2;
            }
            const size_t end = std::min(base + batch_words, last_word + 1);
            for (size_t w = std::max(first_word, base); w < end; ++w) {
                uint64_t live = survivors_[w - base];
                if (w == first_word) live &= UINT64_MAX << ((first - 1) % 64);
                if (live) return std::min(last + 1, int(w * 64 + __builtin_ctzll(live) + 1));
            }
        }
        return last + 1;
    }
};
}
