#pragma once
#include <cstdint>
#include <immintrin.h>

namespace previous_library {

// Each source byte contains four 2-bit calls, least significant first. Spread
// the two nibbles 16 bits apart, then spread their calls into adjacent bytes.
#if defined(__AVX512F__) && defined(__AVX512BW__)
inline __m512i unpack_calls(__m128i packed) {
    const auto words = _mm512_cvtepu8_epi32(packed);
    const auto nibbles = _mm512_and_si512(
        _mm512_or_si512(words, _mm512_slli_epi32(words, 12)), _mm512_set1_epi32(0x000f000f));
    return _mm512_and_si512(
        _mm512_or_si512(nibbles, _mm512_slli_epi32(nibbles, 6)), _mm512_set1_epi8(3));
}

template<bool full>
inline __m512i load_calls(const uint8_t* row, unsigned count) {
    if constexpr (full)
        return unpack_calls(_mm_loadu_si128(reinterpret_cast<const __m128i*>(row)));
    const unsigned bytes = (count + 3) / 4;
    const auto loaded = _mm512_maskz_loadu_epi8((1u << bytes) - 1, row);
    return unpack_calls(_mm512_castsi512_si128(loaded));
}

template<bool only_missing, bool full>
inline void merge_block(int8_t* dest, const uint8_t* first, const uint8_t* second,
                        unsigned count, int missing) {
    __mmask64 allowed = UINT64_MAX;
    if constexpr (!full) allowed >>= 64 - count;
    if constexpr (only_missing) {
        const auto old = _mm512_maskz_loadu_epi8(allowed, dest);
        allowed = _mm512_mask_cmpeq_epi8_mask(allowed, old, _mm512_set1_epi8(missing));
        if (!allowed) return;
    }
    const auto a = load_calls<full>(first, count);
    const auto b = load_calls<full>(second, count);
    const auto unknown = _mm512_set1_epi8(1);
    allowed &= _mm512_cmpneq_epi8_mask(a, unknown) & _mm512_cmpneq_epi8_mask(b, unknown);
    // The low two bits of each shifted byte give floor((a+b)/2).
    const auto average = _mm512_and_si512(_mm512_srli_epi16(_mm512_add_epi8(a, b), 1), _mm512_set1_epi8(3));
    _mm512_mask_storeu_epi8(dest, allowed, average);
}
#elif defined(__AVX2__)
template<bool half>
inline __m256i load_calls(const uint8_t* row) {
    __m128i packed;
    if constexpr (half) packed = _mm_loadu_si32(row);
    else packed = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(row));
    const auto words = _mm256_cvtepu8_epi32(packed);
    const auto nibbles = _mm256_and_si256(
        _mm256_or_si256(words, _mm256_slli_epi32(words, 12)), _mm256_set1_epi32(0x000f000f));
    return _mm256_and_si256(
        _mm256_or_si256(nibbles, _mm256_slli_epi32(nibbles, 6)), _mm256_set1_epi8(3));
}

template<bool only_missing, bool half>
inline void merge_block(int8_t* dest, const uint8_t* first, const uint8_t* second, int missing) {
    __m256i old;
    if constexpr (half) old = _mm256_zextsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i*>(dest)));
    else old = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dest));
    auto allowed = _mm256_set1_epi8(-1);
    if constexpr (only_missing) {
        allowed = _mm256_cmpeq_epi8(old, _mm256_set1_epi8(missing));
        const int mask = _mm256_movemask_epi8(allowed);
        if ((half ? (mask & 0xffff) : mask) == 0) return;
    }
    const auto a = load_calls<half>(first);
    const auto b = load_calls<half>(second);
    const auto one = _mm256_set1_epi8(1);
    const auto unknown = _mm256_or_si256(_mm256_cmpeq_epi8(a, one), _mm256_cmpeq_epi8(b, one));
    const auto average = _mm256_and_si256(_mm256_srli_epi16(_mm256_add_epi8(a, b), 1), _mm256_set1_epi8(3));
    const auto merged = _mm256_blendv_epi8(old, average, _mm256_andnot_si256(unknown, allowed));
    if constexpr (half) _mm_storeu_si128(reinterpret_cast<__m128i*>(dest), _mm256_castsi256_si128(merged));
    else _mm256_storeu_si256(reinterpret_cast<__m256i*>(dest), merged);
}
#endif
} // namespace previous_library
