#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>
#include <new>
#include <sys/mman.h>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <cstddef>
#include "platform_policy.hpp"
#include "ordered_scan.hpp"
#include "neon_bits.hpp"
#include "bit_extract.hpp"
#if defined(FINDHAP_HIGH_MEMORY) || (defined(FINDHAP_LOW_MEMORY) && FINDHAP_LM_ORDERED_BYTES != 0)
#define FINDHAP_USE_ORDERED 1
#else
#define FINDHAP_USE_ORDERED 0
#endif
#if defined(__AVX2__)
#include <immintrin.h>
#endif
#if FINDHAP_USE_ORDERED
#include <memory>
#if defined(FINDHAP_LOW_MEMORY)
#include <atomic>
#include <cstdio>
#include "lm_ordered_index.hpp"
#else
#include "high_memory_index.hpp"
#include "report_events.hpp"
#endif
#endif

#ifdef FINDHAP_ENGINE_NAMESPACE
namespace FINDHAP_ENGINE_NAMESPACE {
#endif

#if FINDHAP_USE_ORDERED
#ifdef FINDHAP_LOW_MEMORY
using ActiveOrderedLookup = LowMemoryCandidateLookup;
#else
using ActiveOrderedLookup = OrderedCandidateLookup;
#endif
#endif

// An exact rejection filter keyed by haplotype ID. Opposite known alleles at
// sampled loci are a lower bound on full-segment conflicts. Unknown alleles
// never reject a candidate, and the caller retains its original search order.
// Inject inside the engine namespace, after including <sys/mman.h>.
// Each element has the same alignment within a slab. Row starts are 16-byte aligned.
// No address escapes a refresh and every growth preserves the previous rows.
namespace panel_storage {
template<class T>
struct Pool {
    using value_type=T;
    Pool() noexcept = default;
    template<class V> Pool(const Pool<V>&) noexcept {}
    template<class V> bool operator==(const Pool<V>&) const noexcept { return true; }
    template<class V> bool operator!=(const Pool<V>&) const noexcept { return false; }
    T* allocate(size_t n) {
        if (!n || n>SIZE_MAX/sizeof(T)) throw std::bad_alloc();
        const size_t bytes=n*sizeof(T);
        static_assert(alignof(T)<=64);
        void* p=::mmap(nullptr,bytes,PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_PRIVATE,-1,0);
        if (p==MAP_FAILED) throw std::bad_alloc();
        return static_cast<T*>(p);
    }
    void deallocate(T* p,size_t n) noexcept {
        if (::munmap(p,n*sizeof(T))!=0) std::terminate();
    }
};
class Rows {
    using Pair = std::array<uint64_t,2>;
    using All = std::array<Pair,4>;
    static_assert(sizeof(Pair)==16);
    std::vector<Pair,Pool<Pair>> v;
    size_t stride=0;
public:
    void configure(int active) {
        if (active<1 || active>4 || stride || !v.empty()) throw std::logic_error("invalid extension width");
        stride=size_t(active);
    }
    void resize(size_t rows) {
        if (!stride || rows>v.max_size()/stride) throw std::bad_alloc();
        v.resize(stride*rows);
    }
    const Pair& at(size_t id,int j)const {return v[id*stride+size_t(j)];}
    void store(size_t id,const All& masks) {
        std::copy_n(masks.begin(),stride,v.data()+id*stride);
    }
    void load(size_t id,All& out)const {
        std::copy_n(v.data()+id*stride,stride,out.begin());
    }

};
} // namespace panel_storage

class CandidateIndex {
public:
    static constexpr int later_max = 4;
    using LaterSites = std::array<int,64>;
    using LaterMasks = std::array<std::array<uint64_t,2>,later_max>;
    struct Signature {
        uint64_t extra_zero=0, extra_two=0;
        LaterMasks later{};
        uint64_t zero = 0;
        uint64_t two = 0;
#if FINDHAP_POP_FULL
        uint64_t full_zero[2] = {}, full_two[2] = {};
        bool full_valid = false;
#endif
#if FINDHAP_POP_COMPLETE
        uint64_t invalid = 0;
#endif
    };

private:
    int width_;
    std::array<int,64> second_{};
    bool extended_=false;
    int later_count_=0;
    std::array<LaterSites,later_max> later_sites_{};
    bool contiguous_;
#if FINDHAP_POP_ENCODE >= 2 || FINDHAP_POP_FULL
    int length_;
#endif
#if FINDHAP_POP_ENCODE == 2
    std::array<int, 64> gather_positions_{}, gather_shifts_{};
#endif
#if FINDHAP_POP_ENCODE == 3 || FINDHAP_POP_ENCODE == 5
    std::array<uint8_t, 64> byte_positions_{};
#endif
#if (TURBOHAP_NATIVE_MILAN && !defined(FINDHAP_LOW_MEMORY)) && defined(__BMI2__) && FINDHAP_POP_ENCODE == 2 && !FINDHAP_POP_FULL && !FINDHAP_POP_COMPLETE
    uint64_t low_sample_mask_ = 0, high_sample_mask_ = 0;
    unsigned low_sample_count_ = 0;
#endif
    std::array<int, 64> positions_{};
#if FINDHAP_POP_COMPRESS_SIGNATURE && FINDHAP_POP_FULL && !FINDHAP_POP_COMPLETE
    findhap_bit_extract::Selector selectors_[2];
#endif
#if FINDHAP_POP_X86_PEXT && FINDHAP_POP_FULL && !FINDHAP_POP_COMPLETE
    uint64_t selected_masks_[2] = {};
#endif
#if (FINDHAP_POP_COMPRESS_SIGNATURE || FINDHAP_POP_X86_PEXT) && FINDHAP_POP_FULL && !FINDHAP_POP_COMPLETE
    unsigned low_selected_ = 0;
#endif
#if FINDHAP_POP_COMPACT
    // The first two panels occupy one aligned 32-byte row per library ID.
    // Keep all four later masks eager in a different array, indexed by the same ID.
    struct alignas(32) StoredSignature {
        uint64_t extra_zero=0, extra_two=0;
        uint64_t zero=0, two=0;
#if FINDHAP_POP_COMPLETE
        uint64_t invalid=0;
#endif
    };
    // Compact storage is independent of the optional full-count encoder.
    static_assert(sizeof(StoredSignature)==(FINDHAP_POP_COMPLETE ? 64 : 32) && alignof(StoredSignature)==32);
    static_assert(sizeof(LaterMasks)==64);
    static_assert(offsetof(StoredSignature,zero)==16 && offsetof(StoredSignature,extra_zero)==0);
    std::vector<StoredSignature> entries_;
    panel_storage::Rows extensions_;
#if FINDHAP_POP_FULL
    struct FullData { uint64_t zero[2]={}, two[2]={}; };
    std::vector<FullData> full_;
    std::vector<uint8_t> valid_;
#endif
#else
    std::vector<Signature> entries_;
#endif
#if FINDHAP_USE_ORDERED
    std::unique_ptr<ActiveOrderedLookup> ordered_;
    bool ordered_disabled_ = false;
#if !defined(FINDHAP_LOW_MEMORY)
    turbohap_reporting::StandardIndexTrace* index_trace_ = nullptr;
#endif
#ifdef FINDHAP_LOW_MEMORY
    ActiveOrderedLookup* fallback(int count, const char* reason) {
        ordered_.reset();
        ordered_disabled_ = true;
        static std::atomic_flag warned = ATOMIC_FLAG_INIT;
        if (!warned.test_and_set(std::memory_order_relaxed))
            std::fprintf(stderr, "TurboHap LM warning: using the exact population scan for a "
                         "segment with %d candidate positions (%s).\n", count, reason);
        return nullptr;
    }
#endif
#endif

public:
    CandidateIndex(int length, const int8_t* library, int stride, int haplotypes, const int* picked=nullptr, const int* more=nullptr,const LaterSites* later=nullptr)
        : width_(std::min(length, 64)), contiguous_(length <= 64), entries_(haplotypes) {
        extended_=more && picked && length>128;
        if (extended_) std::copy_n(more,64,second_.begin());
        if (extended_ && later) {
            later_count_=length>=384 ? later_max : 0;
            std::copy_n(later,later_count_,later_sites_.begin());
        }
        for (int k = 0; k < width_; ++k)
            positions_[k] = picked && length>128 ? picked[k] : width_ > 1 ? (int)((int64_t)k * (length - 1) / (width_ - 1)) : 0;
#if FINDHAP_POP_ENCODE >= 2 || FINDHAP_POP_FULL
        length_ = length;
#endif
#if (FINDHAP_POP_COMPRESS_SIGNATURE || FINDHAP_POP_X86_PEXT) && FINDHAP_POP_FULL && !FINDHAP_POP_COMPLETE
        if (length > 64 && length <= 128) {
            uint64_t low = 0, high = 0;
            for (int k = 0; k < width_; ++k) {
                if (positions_[k] < 64) {
                    low |= uint64_t(1) << positions_[k];
                    ++low_selected_;
                } else {
                    high |= uint64_t(1) << (positions_[k] - 64);
                }
            }
#if FINDHAP_POP_COMPRESS_SIGNATURE
            selectors_[0].prepare(low); selectors_[1].prepare(high);
#endif
#if FINDHAP_POP_X86_PEXT
            selected_masks_[0] = low; selected_masks_[1] = high;
#endif
        }
#endif
#if (TURBOHAP_NATIVE_MILAN && !defined(FINDHAP_LOW_MEMORY)) && defined(__BMI2__) && FINDHAP_POP_ENCODE == 2 && !FINDHAP_POP_FULL && !FINDHAP_POP_COMPLETE
        if (length > 64 && length <= 128) {
            for (int k = 0; k < width_; ++k) {
                const int site = positions_[k];
                if (site < 64) {
                    low_sample_mask_ |= uint64_t(1) << site;
                    ++low_sample_count_;
                } else {
                    high_sample_mask_ |= uint64_t(1) << (site - (length - 64));
                }
            }
        }
#endif
#if FINDHAP_POP_ENCODE == 2
        for (int k=0; k<width_; ++k) {
            gather_positions_[k] = std::min(positions_[k], std::max(0,length-4));
            gather_shifts_[k] = (positions_[k]-gather_positions_[k])*8;
        }
#endif
#if FINDHAP_POP_ENCODE == 3 || FINDHAP_POP_ENCODE == 5
        for (int k=0; k<width_; ++k) byte_positions_[k] = uint8_t(positions_[k]);
#endif
#if FINDHAP_POP_COMPACT
        if (later_count_ > 0) { extensions_.configure(later_count_); extensions_.resize(haplotypes); }
#if FINDHAP_POP_FULL
        if (length <= 128) valid_.resize(haplotypes);
        if (length > 64 && length <= 128) full_.resize(haplotypes);
#endif
#endif
        for (int h = 0; h < haplotypes; ++h)
            refresh(h+1, library + (size_t)h * stride);
    }

    Signature encode(const int8_t* alleles) const {
        Signature result;
        int k = 0;
        if(extended_){
            for(int v=0;v<64;++v) {
                const int value=alleles[second_[v]];
                result.extra_zero|=uint64_t(value==0)<<v;
                result.extra_two|=uint64_t(value==2)<<v;
            }
            for(int j=0;j<later_count_;++j) {
                uint64_t z=0,t=0;
                for(int b=0;b<64;++b){
                    const int x=alleles[later_sites_[j][b]];
                    z|=uint64_t(x==0)<<b;
                    t|=uint64_t(x==2)<<b;
                }
                result.later[j]={z,t};
            }
        }
#if FINDHAP_POP_FULL && (FINDHAP_POP_ENCODE == 4 || FINDHAP_POP_ENCODE == 5) && defined(__ARM_NEON)
        // Exact full planes extend the existing full-count/fill path to NEON.
        // Invalid signed bytes keep the original full scan authoritative.
        if (length_ <= 128) {
            result.full_valid = true;
            int q = 0;
#if FINDHAP_POP_FUSED_VALIDITY && !FINDHAP_POP_COMPLETE
            uint8x16_t invalid_seen = vdupq_n_u8(0);
#endif
            for (; q + 16 <= length_; q += 16) {
                const auto values = vld1q_s8(alleles + q);
                const auto zero = findhap_neon::lane_mask(vceqq_s8(values, vdupq_n_s8(0)));
                const auto two = findhap_neon::lane_mask(vceqq_s8(values, vdupq_n_s8(2)));
#if FINDHAP_POP_FUSED_VALIDITY && !FINDHAP_POP_COMPLETE
                // Reinterpreting signed invalid bytes as unsigned also rejects
                // negative alleles. Reduce once after all full vector loads.
                invalid_seen = vorrq_u8(invalid_seen, vcgtq_u8(
                    vreinterpretq_u8_s8(values), vdupq_n_u8(2)));
#else
                const auto invalid = findhap_neon::lane_mask(vorrq_u8(
                    vcltq_s8(values, vdupq_n_s8(0)), vcgtq_s8(values, vdupq_n_s8(2))));
#endif
                result.full_zero[q / 64] |= uint64_t(zero) << (q % 64);
                result.full_two[q / 64] |= uint64_t(two) << (q % 64);
#if !FINDHAP_POP_FUSED_VALIDITY || FINDHAP_POP_COMPLETE
                result.full_valid = result.full_valid && !invalid;
#endif
#if FINDHAP_POP_COMPLETE
                if (contiguous_) result.invalid |= uint64_t(invalid) << q;
#endif
            }
#if FINDHAP_POP_FUSED_VALIDITY && !FINDHAP_POP_COMPLETE
            result.full_valid = vmaxvq_u8(invalid_seen) == 0;
#endif
            for (; q < length_; ++q) {
                const int value = alleles[q];
                result.full_zero[q / 64] |= uint64_t(value == 0) << (q % 64);
                result.full_two[q / 64] |= uint64_t(value == 2) << (q % 64);
                result.full_valid = result.full_valid && value >= 0 && value <= 2;
#if FINDHAP_POP_COMPLETE
                if (contiguous_) result.invalid |= uint64_t(value < 0 || value > 2) << q;
#endif
            }
            if (contiguous_) {
                result.zero = result.full_zero[0]; result.two = result.full_two[0];
                return result;
            }
#if FINDHAP_POP_COMPRESS_SIGNATURE && !FINDHAP_POP_COMPLETE
            // The exact planes already contain all original sampled alleles.
            // Reuse them instead of loading and gathering those bytes again.
            result.zero = selectors_[0].extract(result.full_zero[0]) |
                (selectors_[1].extract(result.full_zero[1]) << low_selected_);
            result.two = selectors_[0].extract(result.full_two[0]) |
                (selectors_[1].extract(result.full_two[1]) << low_selected_);
            return result;
#endif
        }
#endif
#if FINDHAP_POP_ENCODE == 5 && defined(__ARM_NEON)
        if (!contiguous_ && length_ <= 128) {
            // Two 64-byte table lookups gather exactly the original sampled
            // positions. Copy only the valid partial tail before vector loads.
            alignas(16) uint8_t tail[64] = {};
            std::memcpy(tail, alleles + 64, size_t(length_ - 64));
            const auto* bytes=reinterpret_cast<const uint8_t*>(alleles);
            const uint8x16x4_t low={{vld1q_u8(bytes),vld1q_u8(bytes+16),vld1q_u8(bytes+32),vld1q_u8(bytes+48)}};
            const uint8x16x4_t high={{vld1q_u8(tail),vld1q_u8(tail+16),vld1q_u8(tail+32),vld1q_u8(tail+48)}};
            for(;k+16<=width_;k+=16) {
                const auto positions=vld1q_u8(byte_positions_.data()+k);
                const auto values=vreinterpretq_s8_u8(vorrq_u8(vqtbl4q_u8(low,positions),
                    vqtbl4q_u8(high,vsubq_u8(positions,vdupq_n_u8(64)))));
                result.zero|=uint64_t(findhap_neon::lane_mask(vceqq_s8(values,vdupq_n_s8(0))))<<k;
                result.two|=uint64_t(findhap_neon::lane_mask(vceqq_s8(values,vdupq_n_s8(2))))<<k;
#if FINDHAP_POP_COMPLETE
                result.invalid|=uint64_t(findhap_neon::lane_mask(vorrq_u8(vcltq_s8(values,vdupq_n_s8(0)),
                    vcgtq_s8(values,vdupq_n_s8(2)))))<<k;
#endif
            }
        }
#endif
#if (FINDHAP_POP_ENCODE == 4 || FINDHAP_POP_ENCODE == 5) && defined(__ARM_NEON)
        if (contiguous_) {
            for (; k+16<=width_; k+=16) {
                const auto values = vld1q_s8(alleles+k);
                result.zero |= uint64_t(findhap_neon::lane_mask(vceqq_s8(values,vdupq_n_s8(0)))) << k;
                result.two |= uint64_t(findhap_neon::lane_mask(vceqq_s8(values,vdupq_n_s8(2)))) << k;
#if FINDHAP_POP_COMPLETE
                result.invalid |= uint64_t(findhap_neon::lane_mask(vorrq_u8(
                    vcltq_s8(values,vdupq_n_s8(0)),vcgtq_s8(values,vdupq_n_s8(2))))) << k;
#endif
            }
        }
#endif
#if FINDHAP_POP_ENCODE == 3 && defined(__AVX512VBMI__) && defined(__AVX512BW__)
        if (length_ <= 128) {
            const uint64_t first_mask = length_ >= 64 ? UINT64_MAX : (uint64_t(1)<<length_)-1;
            auto values = _mm512_maskz_loadu_epi8(first_mask, alleles);
#if FINDHAP_POP_FULL
            result.full_zero[0] = uint64_t(_mm512_cmpeq_epi8_mask(values,_mm512_setzero_si512())) & first_mask;
            result.full_two[0] = uint64_t(_mm512_cmpeq_epi8_mask(values,_mm512_set1_epi8(2))) & first_mask;
#if FINDHAP_POP_FUSED_VALIDITY
            result.full_valid = !_mm512_cmp_epu8_mask(values,_mm512_set1_epi8(2),_MM_CMPINT_GT);
#else
            result.full_valid = !(_mm512_cmpgt_epi8_mask(values,_mm512_set1_epi8(2)) |
                                  _mm512_cmpgt_epi8_mask(_mm512_setzero_si512(),values));
#endif
#endif
            if (length_ > 64) {
                const uint64_t second_mask = length_ == 128 ? UINT64_MAX : (uint64_t(1)<<(length_-64))-1;
                const auto second = _mm512_maskz_loadu_epi8(second_mask, alleles+64);
#if FINDHAP_POP_FULL
                result.full_zero[1] = uint64_t(_mm512_cmpeq_epi8_mask(second,_mm512_setzero_si512())) & second_mask;
                result.full_two[1] = uint64_t(_mm512_cmpeq_epi8_mask(second,_mm512_set1_epi8(2))) & second_mask;
#if FINDHAP_POP_FUSED_VALIDITY
                result.full_valid = result.full_valid && !_mm512_cmp_epu8_mask(second,_mm512_set1_epi8(2),_MM_CMPINT_GT);
#else
                result.full_valid = result.full_valid && !(_mm512_cmpgt_epi8_mask(second,_mm512_set1_epi8(2)) |
                                  _mm512_cmpgt_epi8_mask(_mm512_setzero_si512(),second));
#endif
#endif
#if FINDHAP_POP_FULL && !FINDHAP_POP_COMPLETE && (FINDHAP_POP_X86_PEXT || FINDHAP_POP_COMPRESS_SIGNATURE)
                // Both paths select exactly the existing sampled positions
                // from full bitplanes, preserving their increasing bit order.
#if FINDHAP_POP_X86_PEXT
                result.zero = _pext_u64(result.full_zero[0],selected_masks_[0]) |
                    (_pext_u64(result.full_zero[1],selected_masks_[1]) << low_selected_);
                result.two = _pext_u64(result.full_two[0],selected_masks_[0]) |
                    (_pext_u64(result.full_two[1],selected_masks_[1]) << low_selected_);
#else
                result.zero = selectors_[0].extract(result.full_zero[0]) |
                    (selectors_[1].extract(result.full_zero[1]) << low_selected_);
                result.two = selectors_[0].extract(result.full_two[0]) |
                    (selectors_[1].extract(result.full_two[1]) << low_selected_);
#endif
                return result;
#endif
                values = _mm512_permutex2var_epi8(values, _mm512_loadu_si512(byte_positions_.data()), second);
            }
            result.zero = uint64_t(_mm512_cmpeq_epi8_mask(values,_mm512_setzero_si512())) & first_mask;
            result.two = uint64_t(_mm512_cmpeq_epi8_mask(values,_mm512_set1_epi8(2))) & first_mask;
#if FINDHAP_POP_COMPLETE
            result.invalid = uint64_t(_mm512_cmpgt_epi8_mask(values,_mm512_set1_epi8(2)) |
                                      _mm512_cmpgt_epi8_mask(_mm512_setzero_si512(),values)) & first_mask;
#endif
            return result;
        }
#endif
#if (TURBOHAP_NATIVE_MILAN && !defined(FINDHAP_LOW_MEMORY)) && defined(__BMI2__) && FINDHAP_POP_ENCODE == 2 && !FINDHAP_POP_FULL && !FINDHAP_POP_COMPLETE
        if (length_ > 64 && length_ <= 128) {
            // Each 64-byte window is in range. Only the high window's sites
            // at 64 and above are selected, including where the windows overlap.
            const auto mask_pair = [&](const int8_t* window, uint64_t& zero, uint64_t& two) {
                const auto a = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(window));
                const auto b = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(window + 32));
                const auto zeros = _mm256_setzero_si256();
                const auto twos = _mm256_set1_epi8(2);
                const auto mask = [](__m256i v) { return uint64_t(uint32_t(_mm256_movemask_epi8(v))); };
                zero = mask(_mm256_cmpeq_epi8(a, zeros)) | (mask(_mm256_cmpeq_epi8(b, zeros)) << 32);
                two = mask(_mm256_cmpeq_epi8(a, twos)) | (mask(_mm256_cmpeq_epi8(b, twos)) << 32);
            };
            uint64_t z0,t0,z1,t1;
            mask_pair(alleles,z0,t0);
            mask_pair(alleles + length_ - 64,z1,t1);
            result.zero = _pext_u64(z0,low_sample_mask_) | (_pext_u64(z1,high_sample_mask_) << low_sample_count_);
            result.two = _pext_u64(t0,low_sample_mask_) | (_pext_u64(t1,high_sample_mask_) << low_sample_count_);
            return result;
        }
#endif
#if FINDHAP_POP_ENCODE == 2 && defined(__AVX2__)
        if (!contiguous_) {
            for (; k<64; k+=8) {
                // Gather dwords entirely inside the segment, then extract the
                // requested byte; even the final sampled locus cannot over-read.
                const auto offsets = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(gather_positions_.data()+k));
                const auto shifts = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(gather_shifts_.data()+k));
                const auto packed = _mm256_i32gather_epi32(reinterpret_cast<const int*>(alleles),offsets,1);
                const auto values = _mm256_and_si256(_mm256_srlv_epi32(packed,shifts),_mm256_set1_epi32(255));
                result.zero |= uint64_t(uint32_t(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(values,_mm256_setzero_si256())))))<<k;
                result.two |= uint64_t(uint32_t(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(values,_mm256_set1_epi32(2))))))<<k;
#if FINDHAP_POP_COMPLETE
                result.invalid |= uint64_t(uint32_t(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(values,_mm256_set1_epi32(2))))))<<k;
#endif
            }
            return result;
        }
#endif
#if FINDHAP_POP_ENCODE && defined(__AVX2__)
        // Loads never cross the segment boundary. Longer sampled signatures
        // retain the original evenly spaced positions and scalar encoding.
        if (contiguous_) {
            const auto zero = _mm256_setzero_si256();
            const auto two = _mm256_set1_epi8(2);
            for (; k + 32 <= width_; k += 32) {
                const auto values = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(alleles + k));
                result.zero |= uint64_t(uint32_t(_mm256_movemask_epi8(_mm256_cmpeq_epi8(values, zero)))) << k;
                result.two |= uint64_t(uint32_t(_mm256_movemask_epi8(_mm256_cmpeq_epi8(values, two)))) << k;
#if FINDHAP_POP_COMPLETE
                const auto valid = _mm256_or_si256(_mm256_cmpeq_epi8(values, zero),
                    _mm256_or_si256(_mm256_cmpeq_epi8(values, two), _mm256_cmpeq_epi8(values, _mm256_set1_epi8(1))));
                result.invalid |= uint64_t(uint32_t(~_mm256_movemask_epi8(valid))) << k;
#endif
            }
            if (k + 16 <= width_) {
                const auto values = _mm_loadu_si128(reinterpret_cast<const __m128i*>(alleles + k));
                result.zero |= uint64_t(uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(values, _mm_setzero_si128())))) << k;
                result.two |= uint64_t(uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(values, _mm_set1_epi8(2))))) << k;
#if FINDHAP_POP_COMPLETE
                const auto valid = _mm_or_si128(_mm_cmpeq_epi8(values, _mm_setzero_si128()),
                    _mm_or_si128(_mm_cmpeq_epi8(values, _mm_set1_epi8(2)), _mm_cmpeq_epi8(values, _mm_set1_epi8(1))));
                result.invalid |= uint64_t(uint32_t(~_mm_movemask_epi8(valid)) & 65535u) << k;
#endif
                k += 16;
            }
        }
#endif
        for (; k < width_; ++k) {
            const int value = alleles[positions_[k]];
            result.zero |= uint64_t(value == 0) << k;
            result.two |= uint64_t(value == 2) << k;
#if FINDHAP_POP_COMPLETE
            result.invalid |= uint64_t(value < 0 || value > 2) << k;
#endif
        }
        return result;
    }

    bool extended17() const {return extended_;}
    // All panels share one bound. The full verifier still makes the final decision.
    template<bool strict>
    bool excess17(const Signature& q,int h,uint64_t first,unsigned allowed) const {
        const uint64_t second=extra_bits(q,h);
        unsigned used=0;
        if constexpr (strict){
            if(first|second)return true;
        }else{
            used=unsigned(__builtin_popcountll(first)+__builtin_popcountll(second));
            if(used>allowed)return true;
        }
        for(int j=0;j<later_count_;++j){
#if FINDHAP_POP_COMPACT
            const auto& v=extensions_.at(h-1,j);
#else
            const auto& v=entries_[h-1].later[j];
#endif
            const auto& a=q.later[j];
            const uint64_t diff=(a[0]&v[1])|(a[1]&v[0]);
            if constexpr(strict){
                if(diff)return true;
            }else{
                used+=unsigned(__builtin_popcountll(diff));
                if(used>allowed)return true;
            }
        }
        return false;
    }
    uint64_t extra_bits(const Signature& query, int h)const {
        const auto& e=entries_[h-1];
        return (query.extra_zero & e.extra_two) | (query.extra_two & e.extra_zero);
    }
    uint64_t conflicts(const Signature& query, int haplotype) const {
        const auto& candidate = entries_[haplotype - 1];
        return (query.zero & candidate.two) | (query.two & candidate.zero);
    }

#if FINDHAP_POP_COMPLETE
    // A complete signature is an exact count only for the 0/1/2 domain.
    // Unusual bytes and sampled (>64-locus) signatures keep the old full scan.
    bool complete(Signature query, int haplotype) const {
        return contiguous_ && !(query.invalid | entries_[haplotype - 1].invalid);
    }
#endif

#if FINDHAP_POP_FULL
    bool full_count(const Signature& query, int haplotype, int& count) const {
#if FINDHAP_POP_COMPACT
        if (!query.full_valid || !valid_[haplotype-1]) return false;
        if (contiguous_) {
            const auto& hap=entries_[haplotype-1];
            count=__builtin_popcountll((query.zero&hap.two)|(query.two&hap.zero));
        } else {
            const auto& hap=full_[haplotype-1];
            count=__builtin_popcountll((query.full_zero[0]&hap.two[0])|(query.full_two[0]&hap.zero[0])) +
                  __builtin_popcountll((query.full_zero[1]&hap.two[1])|(query.full_two[1]&hap.zero[1]));
        }
#else
        const auto& hap = entries_[haplotype-1];
        if (!query.full_valid || !hap.full_valid) return false;
        count = __builtin_popcountll((query.full_zero[0]&hap.full_two[0])|(query.full_two[0]&hap.full_zero[0])) +
                __builtin_popcountll((query.full_zero[1]&hap.full_two[1])|(query.full_two[1]&hap.full_zero[1]));
#endif
        return true;
    }
    int full_fill(const Signature& query, int haplotype, int* positions) const {
        int count=0;
        for (int word=0;word<(contiguous_ ? 1 : 2);++word) {
#if FINDHAP_POP_COMPACT
            const uint64_t known=contiguous_ ? entries_[haplotype-1].zero|entries_[haplotype-1].two :
                full_[haplotype-1].zero[word]|full_[haplotype-1].two[word];
#else
            const auto& hap = entries_[haplotype-1];
            const uint64_t known=hap.full_zero[word]|hap.full_two[word];
#endif
            uint64_t bits=~known & (query.full_zero[word]|query.full_two[word]);
            while(bits) {positions[count++]=word*64+__builtin_ctzll(bits);bits&=bits-1;}
        }
        return count;
    }
#endif

    void refresh(int haplotype, const int8_t* alleles) {
#if FINDHAP_USE_ORDERED && defined(FINDHAP_LOW_MEMORY)
        const uint64_t old_zero = size_t(haplotype) <= entries_.size() ? entries_[haplotype-1].zero : 0;
        const uint64_t old_two = size_t(haplotype) <= entries_.size() ? entries_[haplotype-1].two : 0;
#endif
        if ((size_t)haplotype > entries_.size()) {
#if FINDHAP_POP_COMPACT
            if (later_count_ > 0) extensions_.resize(haplotype);
#endif
            entries_.resize(haplotype);
        }
#if FINDHAP_POP_COMPACT
        const auto signature=encode(alleles);
        auto& stored=entries_[haplotype-1];stored.zero=signature.zero;stored.two=signature.two;
        stored.extra_zero=signature.extra_zero;stored.extra_two=signature.extra_two;
        if (later_count_ > 0) extensions_.store(haplotype-1,signature.later);
#if FINDHAP_POP_COMPLETE
        stored.invalid=signature.invalid;
#endif
#if FINDHAP_POP_FULL
        if (length_ <= 128) {
            if (valid_.size()<size_t(haplotype)) valid_.resize(haplotype);
            valid_[haplotype-1]=signature.full_valid;
            if (!contiguous_) {
                if (full_.size()<size_t(haplotype)) full_.resize(haplotype);
                auto& value=full_[haplotype-1];
                for(int k=0;k<2;++k) {value.zero[k]=signature.full_zero[k];value.two[k]=signature.full_two[k];}
            }
        }
#endif
#else
        entries_[haplotype - 1] = encode(alleles);
#endif
#if FINDHAP_USE_ORDERED
        if (ordered_) {
#ifdef FINDHAP_LOW_MEMORY
            ordered_->refresh(haplotype, old_zero, old_two);
#else
            const auto value = entries_[haplotype - 1];
            ordered_->refresh(haplotype, value.zero, value.two);
#endif
        }
#endif
    }

    Signature entry(int haplotype) const {
#if FINDHAP_POP_COMPACT
        Signature result;result.zero=entries_[haplotype-1].zero;result.two=entries_[haplotype-1].two;
        result.extra_zero=entries_[haplotype-1].extra_zero;result.extra_two=entries_[haplotype-1].extra_two;
        if (later_count_ > 0) extensions_.load(haplotype-1,result.later);
#if FINDHAP_POP_COMPLETE
        result.invalid=entries_[haplotype-1].invalid;
#endif
#if FINDHAP_POP_FULL
        if (length_<=128) {
            result.full_valid=valid_[haplotype-1];
            if(contiguous_) {result.full_zero[0]=result.zero;result.full_two[0]=result.two;}
            else for(int k=0;k<2;++k) {result.full_zero[k]=full_[haplotype-1].zero[k];result.full_two[k]=full_[haplotype-1].two[k];}
        }
#endif
        return result;
#else
        return entries_[haplotype - 1];
#endif
    }
#if FINDHAP_USE_ORDERED
    bool has_ordered() const { return ordered_ != nullptr; }
    int ordered_count() const { return ordered_ ? ordered_->count() : 0; }
    ActiveOrderedLookup* ordered(const int* order, const int* frequencies, int count,
                                 bool track_frequencies = true
#ifdef FINDHAP_LOW_MEMORY
                                 , int maxhap = ActiveOrderedLookup::max_positions
#endif
                                 ) {
        // Small libraries fit the compact signature scan well; amortise the
        // larger ordered bitmap and frequency tree only over longer searches.
        if (count < FINDHAP_ORDERED_MIN_HAPS) return nullptr;
        if (ordered_disabled_) return nullptr;
#ifdef FINDHAP_LOW_MEMORY
        // storage_bound(width_, count) is monotone in count. Limiting the live
        // count to maxhap bounds the index without reserving its worst-case size.
        if (count > ActiveOrderedLookup::max_positions)
            return fallback(count, "this build's index position range was exceeded");
        if (count > maxhap)
            return fallback(count, "the segment exceeds the configured maxhap");
#if FINDHAP_LM_ORDERED_BYTES > 0
        if (ActiveOrderedLookup::storage_bound(width_, count) > FINDHAP_LM_ORDERED_BYTES)
            return fallback(count, "the build's index memory limit was reached");
#endif
        try {
            if (!ordered_) ordered_ = std::make_unique<ActiveOrderedLookup>(width_);
            if (!ordered_->prepare(order, frequencies, count, entries_, track_frequencies))
                return fallback(count, "the candidate order could not be indexed");
        } catch (const std::bad_alloc&) {
            return fallback(count, "index allocation failed; additional job memory may help");
        }
#else
        if (!ordered_) ordered_ = std::make_unique<ActiveOrderedLookup>(width_);
        if (!ordered_->prepare(order, frequencies, count, entries_, track_frequencies)) {
            if (index_trace_ && count > ActiveOrderedLookup::max_positions)
                index_trace_->positions = count;
            ordered_disabled_ = true;
            ordered_.reset();
        }
#endif
        return ordered_.get();
    }
#if !defined(FINDHAP_LOW_MEMORY)
    void report_to(turbohap_reporting::StandardIndexTrace* trace) { index_trace_ = trace; }
    turbohap_reporting::StandardIndexTrace* fallback_trace() const {
        return ordered_disabled_ && index_trace_ && index_trace_->positions ? index_trace_ : nullptr;
    }
#endif
    void frequency_changed(int haplotype) {
        if (ordered_) ordered_->frequency_changed(haplotype);
    }
    void changed_positions(int first, int second) {
        if (ordered_) ordered_->changed_positions(first, second, entries_);
    }
#endif
};

#ifdef FINDHAP_ENGINE_NAMESPACE
} // namespace FINDHAP_ENGINE_NAMESPACE
#endif



#include <cstdint>
#ifdef __ARM_NEON
#include <arm_neon.h>
namespace carbon18_neon {
inline uint16_t lane_mask(uint8x16_t predicate) {
    static constexpr uint8_t weights[16] = {1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
    const auto weighted = vandq_u8(predicate, vld1q_u8(weights));
    return uint16_t(vaddv_u8(vget_low_u8(weighted))) |
           (uint16_t(vaddv_u8(vget_high_u8(weighted))) << 8);
}

// Pack four 16-byte 0x00/0xFF comparison masks into one 64-bit lane mask using
// pairwise byte additions and a single 64-bit NEON-to-GPR move.
inline uint8x16_t pack_quad_bytes(uint8x16_t m0, uint8x16_t m1,
                                  uint8x16_t m2, uint8x16_t m3,
                                  uint8x16_t w) {
    const uint8x16_t p01 = vpaddq_u8(vandq_u8(m0, w), vandq_u8(m1, w));
    const uint8x16_t p23 = vpaddq_u8(vandq_u8(m2, w), vandq_u8(m3, w));
    return vpaddq_u8(p01, p23);
}

inline uint64_t pack_mask64(uint8x16_t m0, uint8x16_t m1,
                            uint8x16_t m2, uint8x16_t m3) {
    static constexpr uint8_t weights[16] = {1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
    const uint8x16_t q = pack_quad_bytes(m0, m1, m2, m3, vld1q_u8(weights));
    const uint8x8_t b = vpadd_u8(vget_low_u8(q), vget_high_u8(q));
    return vget_lane_u64(vreinterpret_u64_u8(b), 0);
}

// Pack two 64-bit lane masks simultaneously (e.g., zero and two planes) with one
// pairwise finale and two 64-bit lane extracts.
inline void pack_two_masks64(uint8x16_t a0, uint8x16_t a1, uint8x16_t a2, uint8x16_t a3,
                             uint8x16_t b0, uint8x16_t b1, uint8x16_t b2, uint8x16_t b3,
                             uint64_t& out_a, uint64_t& out_b) {
    static constexpr uint8_t weights[16] = {1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
    const uint8x16_t w = vld1q_u8(weights);
    const uint8x16_t qa = pack_quad_bytes(a0, a1, a2, a3, w);
    const uint8x16_t qb = pack_quad_bytes(b0, b1, b2, b3, w);
    const uint64x2_t both = vreinterpretq_u64_u8(vpaddq_u8(qa, qb));
    out_a = vgetq_lane_u64(both, 0);
    out_b = vgetq_lane_u64(both, 1);
}

// Convert 16-bit zero and two masks back into 16 int8_t alleles in {0, 1, 2}:
// allele = 1 + is_two - is_zero (since 0xFF in int8_t is -1, 1 + z_mask - t_mask).
inline int8x16_t unpack_alleles16(uint16_t z16, uint16_t t16) {
    static constexpr uint8_t weights[16] = {1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
    const uint8x16_t w = vld1q_u8(weights);
    const uint8x16_t zb = vcombine_u8(vdup_n_u8(uint8_t(z16 & 0xFFu)), vdup_n_u8(uint8_t(z16 >> 8)));
    const uint8x16_t tb = vcombine_u8(vdup_n_u8(uint8_t(t16 & 0xFFu)), vdup_n_u8(uint8_t(t16 >> 8)));
    const int8x16_t zm = vreinterpretq_s8_u8(vtstq_u8(zb, w));
    const int8x16_t tm = vreinterpretq_s8_u8(vtstq_u8(tb, w));
    return vsubq_s8(vaddq_s8(vdupq_n_s8(1), zm), tm);
}
}
#endif

// Complete masks for short segments only.
#ifdef FINDHAP_ENGINE_NAMESPACE
namespace FINDHAP_ENGINE_NAMESPACE {
#endif

#if FINDHAP_USE_ORDERED
#ifdef FINDHAP_LOW_MEMORY
using short18_ActiveOrderedLookup = short18_LowMemoryCandidateLookup;
#else
using short18_ActiveOrderedLookup = short18_OrderedCandidateLookup;
#endif
#endif

// Exact bitplane index keyed by haplotype ID. For segments up to 128 loci,
// stores exact 1-word (<=64 loci) or 2-word (65..128 loci) allele bitplanes
// without 64-locus subsampling, enabling zero-false-positive bitplane scanning
// and register-only backsolve/imputation.
class short18_CandidateIndex {
public:
    struct Signature {
        uint64_t zero = 0;
        uint64_t two = 0;
        uint64_t full_zero[2] = {}, full_two[2] = {};
        bool full_valid = false;
#if FINDHAP_POP_COMPLETE
        uint64_t invalid = 0;
#endif
    };

    struct QueryPlanes {
        uint64_t g0[2]{}, g1[2]{}, g2[2]{};
        bool valid = false;
    };

private:
    int length_;
    int width_;
    bool exact_planes_;
    bool wide_;
    bool contiguous_;
    std::array<int, 64> positions_{};
#if defined(__ARM_NEON)
    alignas(16) uint8_t tail_tbl_[16]{};
    alignas(16) uint8_t tail_hap_pad_[16]{};
    alignas(16) uint8_t tail_raw_pad_[16]{};
#endif
    std::vector<short18_findhap_ordered_scan::Bits64> entries64_;
    std::vector<short18_findhap_ordered_scan::Bits128> entries128_;
    std::vector<uint8_t> valid_;
    size_t invalid_count_ = 0;

#if FINDHAP_USE_ORDERED
    std::unique_ptr<short18_ActiveOrderedLookup> ordered_;
    bool ordered_disabled_ = false;
#if !defined(FINDHAP_LOW_MEMORY)
    turbohap_reporting::StandardIndexTrace* index_trace_ = nullptr;
#endif
#ifdef FINDHAP_LOW_MEMORY
    short18_ActiveOrderedLookup* fallback(int count, const char* reason) {
        ordered_.reset();
        ordered_disabled_ = true;
        static std::atomic_flag warned = ATOMIC_FLAG_INIT;
        if (!warned.test_and_set(std::memory_order_relaxed))
            std::fprintf(stderr, "TurboHap LM warning: using the exact population scan for a "
                         "segment with %d candidate positions (%s).\n", count, reason);
        return nullptr;
    }
#endif
#endif

    void set_validity(size_t idx, bool is_valid) {
        if (idx >= valid_.size()) valid_.resize(idx + 1, 1);
        const uint8_t prev_v = valid_[idx];
        const uint8_t next_v = is_valid ? 1 : 0;
        if (prev_v != next_v) {
            if (next_v) --invalid_count_;
            else ++invalid_count_;
            valid_[idx] = next_v;
        }
    }

    short18_findhap_ordered_scan::EntryView entry_view() const {
        return {&entries64_, &entries128_, wide_};
    }

#if defined(__AVX2__)
    // Both inputs use the same bit order. A query can contain 5 (missing),
    // whereas a stored haplotype must contain only 0, 1 or 2.
    template<bool Query>
    QueryPlanes x86_planes(const int8_t* bytes) const {
        QueryPlanes planes{};
        planes.valid = true;
#if defined(__AVX512F__) && defined(__AVX512BW__)
        for (int i = 0; i < length_; i += 64) {
            const int n = std::min(64, length_ - i);
            const uint64_t used = n == 64 ? UINT64_MAX : (uint64_t(1) << n) - 1;
            const auto v = _mm512_maskz_loadu_epi8(used, bytes + i);
            const int w = i / 64;
            planes.g0[w] = used & _mm512_cmpeq_epi8_mask(v, _mm512_setzero_si512());
            planes.g2[w] = _mm512_cmpeq_epi8_mask(v, _mm512_set1_epi8(2));
            auto invalid = _mm512_cmpgt_epu8_mask(v, _mm512_set1_epi8(2));
            if constexpr (Query) {
                planes.g1[w] = _mm512_cmpeq_epi8_mask(v, _mm512_set1_epi8(1));
                invalid &= ~_mm512_cmpeq_epi8_mask(v, _mm512_set1_epi8(5));
            }
            planes.valid &= !invalid;
        }
#else
        // A short final load overlaps the preceding vector. Discard its
        // duplicate low bits, so no load ever crosses a segment boundary.
        if (length_ >= 32) {
            for (int i = 0; i < length_; i += 32) {
                const int start = std::min(i, length_ - 32);
                const auto v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(bytes + start));
                const auto bits = [&](int8_t value) -> uint64_t {
                    const auto eq = _mm256_cmpeq_epi8(v, _mm256_set1_epi8(value));
                    return uint64_t(uint32_t(_mm256_movemask_epi8(eq)) >> (i - start)) << (i & 63);
                };
                planes.g0[i / 64] |= bits(0);
                planes.g2[i / 64] |= bits(2);
                auto valid = _mm256_cmpeq_epi8(v, _mm256_min_epu8(v, _mm256_set1_epi8(2)));
                if constexpr (Query) {
                    planes.g1[i / 64] |= bits(1);
                    valid = _mm256_or_si256(valid, _mm256_cmpeq_epi8(v, _mm256_set1_epi8(5)));
                }
                planes.valid &= _mm256_movemask_epi8(valid) == -1;
            }
        } else {
            for (int i = 0; i < length_; ++i) {
                const int v = bytes[i];
                planes.g0[0] |= uint64_t(v == 0) << i;
                planes.g2[0] |= uint64_t(v == 2) << i;
                if constexpr (Query) planes.g1[0] |= uint64_t(v == 1) << i;
                planes.valid &= (v >= 0 && v <= 2) || (Query && v == 5);
            }
        }
#endif
        return planes;
    }
#endif

    void encode_exact_alleles(const int8_t* alleles,
                              short18_findhap_ordered_scan::Bits128& out,
                              bool& is_valid) const {
        out = {};
#if defined(__ARM_NEON) && (defined(__aarch64__) || defined(__arm64__))
        if (length_ >= 16) {
            const int nvecs = (length_ + 15) / 16;
            const int full_vecs = length_ / 16;
            const int8x16_t zero_v = vdupq_n_s8(0);
            const int8x16_t two_v = vdupq_n_s8(2);
            const uint8x16_t two_u = vdupq_n_u8(2);
            uint8x16_t inv = vdupq_n_u8(0);
            uint8x16_t mz[8], mt[8];
            int k = 0;
            for (; k < full_vecs; ++k) {
                const int8x16_t val = vld1q_s8(alleles + k * 16);
                mz[k] = vceqq_s8(val, zero_v);
                mt[k] = vceqq_s8(val, two_v);
                inv = vorrq_u8(inv, vcgtq_u8(vreinterpretq_u8_s8(val), two_u));
            }
            if (k < nvecs) {
                const uint8x16_t raw_tail = vld1q_u8(reinterpret_cast<const uint8_t*>(alleles + length_ - 16));
                const int8x16_t val = vreinterpretq_s8_u8(
                    vorrq_u8(vqtbl1q_u8(raw_tail, vld1q_u8(tail_tbl_)), vld1q_u8(tail_hap_pad_)));
                mz[k] = vceqq_s8(val, zero_v);
                mt[k] = vceqq_s8(val, two_v);
                inv = vorrq_u8(inv, vcgtq_u8(vreinterpretq_u8_s8(val), two_u));
                ++k;
            }
            const int nwords = wide_ ? 2 : 1;
            for (; k < nwords * 4; ++k) {
                mz[k] = vdupq_n_u8(0);
                mt[k] = vdupq_n_u8(0);
            }
            carbon18_neon::pack_two_masks64(mz[0], mz[1], mz[2], mz[3],
                                           mt[0], mt[1], mt[2], mt[3], out.z0, out.t0);
            if (nwords == 2) {
                carbon18_neon::pack_two_masks64(mz[4], mz[5], mz[6], mz[7],
                                               mt[4], mt[5], mt[6], mt[7], out.z1, out.t1);
            }
            is_valid = (vmaxvq_u8(inv) == 0);
            return;
        }
#elif defined(__AVX2__)
        const auto planes = x86_planes<false>(alleles);
        out = {planes.g0[0], planes.g2[0], planes.g0[1], planes.g2[1]};
        is_valid = planes.valid;
        return;
#endif
        bool ok = true;
        for (int q = 0; q < length_; ++q) {
            const int v = alleles[q];
            ok = ok && (v >= 0 && v <= 2);
            if (q < 64) {
                out.z0 |= uint64_t(v == 0) << q;
                out.t0 |= uint64_t(v == 2) << q;
            } else {
                out.z1 |= uint64_t(v == 0) << (q - 64);
                out.t1 |= uint64_t(v == 2) << (q - 64);
            }
        }
        is_valid = ok;
    }

public:
    short18_CandidateIndex(int length, const int8_t* library, int stride, int haplotypes)
        : length_(length),
          width_((1 && length <= 128) ? length : std::min(length, 64)),
          exact_planes_(1 && length <= 128),
          wide_(exact_planes_ && length > 64),
          contiguous_(length <= 64) {
        if (!exact_planes_) {
            const int sw = std::min(length, 64);
            for (int k = 0; k < sw; ++k)
                positions_[k] = sw > 1 ? int((int64_t(k) * (length - 1)) / (sw - 1)) : 0;
        }
#if defined(__ARM_NEON)
        const int rem = length_ % 16;
        for (int i = 0; i < 16; ++i) {
            tail_tbl_[i] = (i < rem) ? uint8_t(16 - rem + i) : uint8_t(0x80);
            tail_hap_pad_[i] = (i < rem) ? uint8_t(0) : uint8_t(1);
            tail_raw_pad_[i] = (i < rem) ? uint8_t(0) : uint8_t(5);
        }
#endif
        if (wide_) entries128_.resize(size_t(haplotypes));
        else entries64_.resize(size_t(haplotypes));
        if (exact_planes_) valid_.assign(size_t(haplotypes), 1);

        for (int h = 0; h < haplotypes; ++h)
            refresh(h + 1, library + size_t(h) * stride);
    }

    bool exact_planes() const { return exact_planes_; }
    bool all_valid() const { return invalid_count_ == 0; }
    size_t size() const { return wide_ ? entries128_.size() : entries64_.size(); }

    short18_findhap_ordered_scan::Bits128 get_exact(int haplotype) const {
        if (wide_) return entries128_[size_t(haplotype - 1)];
        const auto& e = entries64_[size_t(haplotype - 1)];
        return {e.z0, e.t0, 0, 0};
    }

    // Single-pass query decode directly from raw storeseg[0..length_-1] into
    // exact (g0, g1, g2) bitplanes + domain validity check ({0, 1, 2, 5}).
    QueryPlanes decode_query(const int8_t* raw) const {
        QueryPlanes qp;
#if defined(__ARM_NEON) && (defined(__aarch64__) || defined(__arm64__))
        if (length_ >= 16 && length_ <= 128) {
            const int nvecs = (length_ + 15) / 16;
            const int full_vecs = length_ / 16;
            const int8x16_t zero_v = vdupq_n_s8(0);
            const int8x16_t one_v = vdupq_n_s8(1);
            const int8x16_t two_v = vdupq_n_s8(2);
            const int8x16_t five_v = vdupq_n_s8(5);
            const uint8x16_t two_u = vdupq_n_u8(2);
            uint8x16_t inv = vdupq_n_u8(0);
            uint8x16_t m0[8], m1[8], m2[8];
            int k = 0;
            for (; k < full_vecs; ++k) {
                const int8x16_t val = vld1q_s8(raw + k * 16);
                m0[k] = vceqq_s8(val, zero_v);
                m1[k] = vceqq_s8(val, one_v);
                m2[k] = vceqq_s8(val, two_v);
                const uint8x16_t gt2 = vcgtq_u8(vreinterpretq_u8_s8(val), two_u);
                inv = vorrq_u8(inv, vbicq_u8(gt2, vceqq_s8(val, five_v)));
            }
            if (k < nvecs) {
                const uint8x16_t raw_tail = vld1q_u8(reinterpret_cast<const uint8_t*>(raw + length_ - 16));
                const int8x16_t val = vreinterpretq_s8_u8(
                    vorrq_u8(vqtbl1q_u8(raw_tail, vld1q_u8(tail_tbl_)), vld1q_u8(tail_raw_pad_)));
                m0[k] = vceqq_s8(val, zero_v);
                m1[k] = vceqq_s8(val, one_v);
                m2[k] = vceqq_s8(val, two_v);
                const uint8x16_t gt2 = vcgtq_u8(vreinterpretq_u8_s8(val), two_u);
                inv = vorrq_u8(inv, vbicq_u8(gt2, vceqq_s8(val, five_v)));
                ++k;
            }
            const int nwords = wide_ ? 2 : 1;
            for (; k < nwords * 4; ++k) {
                m0[k] = m1[k] = m2[k] = vdupq_n_u8(0);
            }
            carbon18_neon::pack_two_masks64(m0[0], m0[1], m0[2], m0[3],
                                           m2[0], m2[1], m2[2], m2[3], qp.g0[0], qp.g2[0]);
            qp.g1[0] = carbon18_neon::pack_mask64(m1[0], m1[1], m1[2], m1[3]);
            if (nwords == 2) {
                carbon18_neon::pack_two_masks64(m0[4], m0[5], m0[6], m0[7],
                                               m2[4], m2[5], m2[6], m2[7], qp.g0[1], qp.g2[1]);
                qp.g1[1] = carbon18_neon::pack_mask64(m1[4], m1[5], m1[6], m1[7]);
            }
            qp.valid = (vmaxvq_u8(inv) == 0);
            return qp;
        }
#elif defined(__AVX2__)
        if (length_ <= 128) return x86_planes<true>(raw);
#endif
        if (length_ <= 128) {
            bool ok = true;
            for (int q = 0; q < length_; ++q) {
                const int v = raw[q];
                ok = ok && ((v >= 0 && v <= 2) || v == 5);
                if (q < 64) {
                    qp.g0[0] |= uint64_t(v == 0) << q;
                    qp.g1[0] |= uint64_t(v == 1) << q;
                    qp.g2[0] |= uint64_t(v == 2) << q;
                } else {
                    const int s = q - 64;
                    qp.g0[1] |= uint64_t(v == 0) << s;
                    qp.g1[1] |= uint64_t(v == 1) << s;
                    qp.g2[1] |= uint64_t(v == 2) << s;
                }
            }
            qp.valid = ok;
        }
        return qp;
    }

    // Update bitplanes directly for imputed missing alleles without re-reading
    // or re-encoding haplist_arr.
    void apply_fill(int haplotype, uint64_t mz0, uint64_t mt0, uint64_t mz1, uint64_t mt1) {
        const size_t idx = size_t(haplotype - 1);
        if (wide_) {
            auto& e = entries128_[idx];
            e.z0 |= mz0; e.t0 |= mt0; e.z1 |= mz1; e.t1 |= mt1;
        } else {
            auto& e = entries64_[idx];
            e.z0 |= mz0; e.t0 |= mt0;
        }
#if FINDHAP_USE_ORDERED
        if (ordered_) ordered_->apply_fill(haplotype, mz0, mt0, mz1, mt1);
#endif
    }

    // Record a newly appended valid haplotype directly from its query bitplanes.
    void append_known(int haplotype, const short18_findhap_ordered_scan::Bits128& bits) {
        const size_t idx = size_t(haplotype - 1);
        short18_findhap_ordered_scan::Bits128 old_bits{};
        if (wide_) {
            if (idx >= entries128_.size()) entries128_.resize(idx + 1);
            else old_bits = entries128_[idx];
            entries128_[idx] = bits;
        } else {
            if (idx >= entries64_.size()) entries64_.resize(idx + 1);
            else { old_bits.z0 = entries64_[idx].z0; old_bits.t0 = entries64_[idx].t0; }
            entries64_[idx] = {bits.z0, bits.t0};
        }
        set_validity(idx, true);
#if FINDHAP_USE_ORDERED
        if (ordered_) {
#ifdef FINDHAP_LOW_MEMORY
            ordered_->refresh_exact(haplotype, old_bits, bits);
#else
            ordered_->refresh_exact(haplotype, bits);
#endif
        }
#endif
    }

    Signature encode(const int8_t* alleles) const {
        Signature result;
        if (exact_planes_) {
            short18_findhap_ordered_scan::Bits128 b;
            bool ok = false;
            encode_exact_alleles(alleles, b, ok);
            result.zero = b.z0;
            result.two = b.t0;
            result.full_zero[0] = b.z0; result.full_zero[1] = b.z1;
            result.full_two[0] = b.t0; result.full_two[1] = b.t1;
            result.full_valid = ok;
#if FINDHAP_POP_COMPLETE
            if (contiguous_ && !ok) {
                for (int q = 0; q < length_; ++q)
                    result.invalid |= uint64_t(alleles[q] < 0 || alleles[q] > 2) << q;
            }
#endif
            return result;
        }
        const int sw = std::min(length_, 64);
        for (int k = 0; k < sw; ++k) {
            const int value = alleles[positions_[k]];
            result.zero |= uint64_t(value == 0) << k;
            result.two |= uint64_t(value == 2) << k;
#if FINDHAP_POP_COMPLETE
            result.invalid |= uint64_t(value < 0 || value > 2) << k;
#endif
        }
        return result;
    }

    uint64_t conflicts(const Signature& query, int haplotype) const {
        const auto h = get_exact(haplotype);
        if (wide_) {
            return (query.full_zero[0] & h.t0) | (query.full_two[0] & h.z0) |
                   (query.full_zero[1] & h.t1) | (query.full_two[1] & h.z1);
        }
        return (query.zero & h.t0) | (query.two & h.z0);
    }

#if FINDHAP_POP_COMPLETE
    bool complete(Signature query, int haplotype) const {
        return exact_planes_ && query.full_valid && valid_[size_t(haplotype - 1)];
    }
#endif

    bool full_count(const Signature& query, int haplotype, int& count) const {
        if (!exact_planes_ || !query.full_valid || !valid_[size_t(haplotype - 1)]) return false;
        const auto h = get_exact(haplotype);
        count = __builtin_popcountll((query.full_zero[0] & h.t0) | (query.full_two[0] & h.z0)) +
                __builtin_popcountll((query.full_zero[1] & h.t1) | (query.full_two[1] & h.z1));
        return true;
    }

    int full_fill(const Signature& query, int haplotype, int* positions) const {
        const auto h = get_exact(haplotype);
        int count = 0;
        uint64_t b0 = ~(h.z0 | h.t0) & (query.full_zero[0] | query.full_two[0]);
        while (b0) { positions[count++] = __builtin_ctzll(b0); b0 &= b0 - 1; }
        if (wide_) {
            uint64_t b1 = ~(h.z1 | h.t1) & (query.full_zero[1] | query.full_two[1]);
            while (b1) { positions[count++] = 64 + __builtin_ctzll(b1); b1 &= b1 - 1; }
        }
        return count;
    }

    void refresh(int haplotype, const int8_t* alleles) {
        const size_t idx = size_t(haplotype - 1);
        short18_findhap_ordered_scan::Bits128 old_bits{};
        if (idx < size()) old_bits = get_exact(haplotype);

        if (exact_planes_) {
            short18_findhap_ordered_scan::Bits128 cur{};
            bool ok = false;
            encode_exact_alleles(alleles, cur, ok);
            if (wide_) {
                if (idx >= entries128_.size()) entries128_.resize(idx + 1);
                entries128_[idx] = cur;
            } else {
                if (idx >= entries64_.size()) entries64_.resize(idx + 1);
                entries64_[idx] = {cur.z0, cur.t0};
            }
            set_validity(idx, ok);
#if FINDHAP_USE_ORDERED
            if (ordered_) {
#ifdef FINDHAP_LOW_MEMORY
                ordered_->refresh_exact(haplotype, old_bits, cur);
#else
                ordered_->refresh_exact(haplotype, cur);
#endif
            }
#endif
            return;
        }

        const auto sig = encode(alleles);
        if (idx >= entries64_.size()) entries64_.resize(idx + 1);
        entries64_[idx] = {sig.zero, sig.two};
#if FINDHAP_USE_ORDERED
        if (ordered_) {
#ifdef FINDHAP_LOW_MEMORY
            ordered_->refresh(haplotype, old_bits.z0, old_bits.t0);
#else
            ordered_->refresh(haplotype, sig.zero, sig.two);
#endif
        }
#endif
    }

    Signature entry(int haplotype) const {
        Signature result;
        const auto h = get_exact(haplotype);
        result.zero = h.z0;
        result.two = h.t0;
        if (exact_planes_) {
            result.full_valid = valid_[size_t(haplotype - 1)] != 0;
            result.full_zero[0] = h.z0; result.full_zero[1] = h.z1;
            result.full_two[0] = h.t0; result.full_two[1] = h.t1;
        }
        return result;
    }

#if FINDHAP_USE_ORDERED
    bool has_ordered() const { return ordered_ != nullptr; }
    int ordered_count() const { return ordered_ ? ordered_->count() : 0; }
    short18_ActiveOrderedLookup* ordered(const int* order, const int* frequencies, int count,
                                 bool track_frequencies = true
#ifdef FINDHAP_LOW_MEMORY
                                 , int maxhap = short18_ActiveOrderedLookup::max_positions
#endif
                                 ) {
        if (count < 512) return nullptr;
        if (ordered_disabled_) return nullptr;
#ifdef FINDHAP_LOW_MEMORY
        if (count > short18_ActiveOrderedLookup::max_positions)
            return fallback(count, "this build's index position range was exceeded");
        if (count > maxhap)
            return fallback(count, "the segment exceeds the configured maxhap");
#if FINDHAP_LM_ORDERED_BYTES > 0
        if (short18_ActiveOrderedLookup::storage_bound(width_, count) > FINDHAP_LM_ORDERED_BYTES)
            return fallback(count, "the build's index memory limit was reached");
#endif
        try {
            if (!ordered_) ordered_ = std::make_unique<short18_ActiveOrderedLookup>(width_);
            if (!ordered_->prepare_exact(order, frequencies, count, entry_view(), track_frequencies))
                return fallback(count, "the candidate order could not be indexed");
        } catch (const std::bad_alloc&) {
            return fallback(count, "index allocation failed; additional job memory may help");
        }
#else
        if (!ordered_) ordered_ = std::make_unique<short18_ActiveOrderedLookup>(width_);
        if (!ordered_->prepare_exact(order, frequencies, count, entry_view(), track_frequencies)) {
            if (index_trace_ && count > short18_ActiveOrderedLookup::max_positions)
                index_trace_->positions = count;
            ordered_disabled_ = true;
            ordered_.reset();
        }
#endif
        return ordered_.get();
    }

#if !defined(FINDHAP_LOW_MEMORY)
    void report_to(turbohap_reporting::StandardIndexTrace* trace) { index_trace_ = trace; }
    turbohap_reporting::StandardIndexTrace* fallback_trace() const {
        return ordered_disabled_ && index_trace_ && index_trace_->positions ? index_trace_ : nullptr;
    }
#endif
    void frequency_changed(int haplotype) {
        if (ordered_) ordered_->frequency_changed(haplotype);
    }
    void changed_positions(int first, int second) {
        if (ordered_) ordered_->changed_positions_exact(first, second, entry_view());
    }
#endif
};

#ifdef FINDHAP_ENGINE_NAMESPACE
} // namespace FINDHAP_ENGINE_NAMESPACE
#endif
