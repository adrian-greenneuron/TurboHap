#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>
#include <cstdlib>
#include <new>
template<class T> struct AlignIndex:std::allocator<T>{
 using value_type=T;
 template<class U> struct rebind{using other=AlignIndex<U>;};
 AlignIndex()=default;
 template<class U> AlignIndex(const AlignIndex<U>&) noexcept {}
 T *allocate(size_t n){
  if(n>SIZE_MAX/sizeof(T))throw std::bad_alloc();
  void *p=nullptr;
  if(posix_memalign(&p,64,n*sizeof(T)))throw std::bad_alloc();
  return static_cast<T*>(p);
 }
 void deallocate(T *p,size_t)noexcept {free(p);}
};
#include "ordered_scan.hpp"

#ifndef FINDHAP_POP_MINIMUM
#define FINDHAP_POP_MINIMUM 0
#endif

// Population-pass-local lookup in the original order positions. Allele planes
// reject only known opposite alleles. A range-minimum tree retains the earliest
// minimum-frequency position, including every candidate skipped by the planes.
class OrderedCandidateLookup {
    mutable findhap_ordered_scan::Cache scan_;
    int width_, count_ = 0, capacity_ = 0;
    bool track_frequencies_ = false;
    const int* order_ = nullptr;
    const int* frequencies_ = nullptr;
    std::vector<int> positions_;
    std::vector<uint64_t,AlignIndex<uint64_t>> zero_, two_; std::vector<uint64_t> active_, minima_, slot_zero_, slot_two_;

    static uint64_t frequency_key(int frequency, int position) {
        return (uint64_t(uint32_t(frequency) ^ 0x80000000u) << 32) | uint32_t(position);
    }

    size_t plane_index(int locus, size_t word) const {
        return findhap_ordered_scan::plane_index(size_t(locus), word, active_.size(), size_t(width_));
    }

    void update_minimum(int position) {
        if (!track_frequencies_) return;
        int leaf = capacity_ + position - 1;
        const int hap = order_[position];
        minima_[leaf] = hap ? frequency_key(frequencies_[hap - 1], position) : UINT64_MAX;
        for (leaf /= 2; leaf; leaf /= 2) {
            const uint64_t value = std::min(minima_[leaf * 2], minima_[leaf * 2 + 1]);
#if FINDHAP_POP_MINIMUM
            if (minima_[leaf] == value) break;
#endif
            minima_[leaf] = value;
        }
    }

    void set_signature(int position, uint64_t zero, uint64_t two) {
        scan_.invalidate();
        const size_t word = size_t(position - 1) / 64;
        const uint64_t bit = uint64_t(1) << ((position - 1) % 64);
        uint64_t changes = zero ^ slot_zero_[position - 1];
        while (changes) {
            const int locus = __builtin_ctzll(changes);
            zero_[plane_index(locus, word)] ^= bit;
            changes &= changes - 1;
        }
        changes = two ^ slot_two_[position - 1];
        while (changes) {
            const int locus = __builtin_ctzll(changes);
            two_[plane_index(locus, word)] ^= bit;
            changes &= changes - 1;
        }
        slot_zero_[position - 1] = zero;
        slot_two_[position - 1] = two;
    }

public:
    static constexpr int max_positions = 1 << 20;
    static constexpr bool supports_count(int count) {
        return count >= 0 && count <= max_positions;
    }

    static size_t storage_bound(int width, int count) {
        if (!supports_count(count)) return SIZE_MAX;
        size_t capacity = 64;
        while (capacity < size_t(count)) capacity *= 2;
        const size_t words = capacity / 64;
        // Two allele planes, active mask, two slot arrays, minima, reverse map.
        return sizeof(scan_) + (2 * size_t(width) * words + words + 4 * capacity) * sizeof(uint64_t) +
               (capacity + 1) * sizeof(int);
    }

    int count() const { return count_; }
    explicit OrderedCandidateLookup(int width) : width_(width) {}

    template<class Entries>
    bool prepare(const int* order, const int* frequencies, int count, const Entries& entries,
                 bool track_frequencies = true) {
        // Bound optional index memory independently of the user's haplotype
        // capacity; larger libraries retain the qualified scalar search.
        if (!supports_count(count)) return false;
        order_ = order;
        frequencies_ = frequencies;
        const bool enable_minima = track_frequencies && !track_frequencies_;
        track_frequencies_ = track_frequencies;
        if (enable_minima && capacity_) {
            minima_.assign(size_t(capacity_) * 2, UINT64_MAX);
            for (int position = 1; position <= count_; ++position) {
                const int hap = order_[position];
                if (hap)
                    minima_[capacity_ + position - 1] =
                        frequency_key(frequencies_[hap - 1], position);
            }
            for (int node = capacity_ - 1; node; --node)
                minima_[node] = std::min(minima_[node * 2], minima_[node * 2 + 1]);
        }
        if (count == count_) return true;
        scan_.invalidate();
        if (count > capacity_) {
            capacity_ = 64;
            while (capacity_ < count) capacity_ *= 2;
            const size_t words = size_t(capacity_) / 64;
            zero_.assign(size_t(width_) * words, 0);
            two_.assign(size_t(width_) * words, 0);
            active_.assign(words, 0);
            slot_zero_.assign(capacity_, 0);
            slot_two_.assign(capacity_, 0);
            if (track_frequencies_) minima_.assign(size_t(capacity_) * 2, UINT64_MAX);
            positions_.assign(capacity_ + 1, 0);
            count_ = 0;
        }
        for (int position = count_ + 1; position <= count; ++position) {
            const int hap = order[position];
            if (!hap) continue;
            // A non-permutation order retains the original scalar path.
            if (hap < 0 || hap > count || positions_[hap]) return false;
            positions_[hap] = position;
            active_[size_t(position - 1) / 64] |= uint64_t(1) << ((position - 1) % 64);
            set_signature(position, entries[hap - 1].zero, entries[hap - 1].two);
            update_minimum(position);
        }
        count_ = count;
        return true;
    }

    void refresh(int hap, uint64_t zero, uint64_t two) {
        if (hap <= count_ && positions_[hap]) set_signature(positions_[hap], zero, two);
    }

    template<class Entries>
    void changed_positions(int first, int second, const Entries& entries) {
        // A hit already at the minimum position does not move either slot.
        if (first == second) {
            if (first > 0 && first <= count_) update_minimum(first);
            return;
        }
        if (!findhap_ordered_scan::prepare_swap(first, second, order_, count_, capacity_, active_))
            return;
        for (int position : {first, second}) {
            if (position <= 0 || position > count_) continue;
            const int hap = order_[position];
            if (hap) {
                positions_[hap] = position;
                set_signature(position, entries[hap - 1].zero, entries[hap - 1].two);
            } else {
                set_signature(position, 0, 0);
            }
            update_minimum(position);
        }
    }

    void frequency_changed(int hap) {
        if (hap <= count_ && positions_[hap]) update_minimum(positions_[hap]);
    }

    int next(int first, int last, uint64_t query_zero, uint64_t query_two, unsigned allowance = 0) const {
        if (first > last) return last + 1;
        if (allowance) return scan_.next(first, last, active_.size(), size_t(width_), &active_[0],
                                         &zero_[0], &two_[0], query_zero, query_two, allowance);
        // Common haplotypes often occupy the first position. Test that one
        // signature before intersecting all allele planes for its whole word.
        if (!scan_.reusable(first, query_zero, query_two) && order_[first] &&
            !((query_zero & slot_two_[first - 1]) | (query_two & slot_zero_[first - 1])))
            return first;
        return scan_.next(first, last, active_.size(), size_t(width_), &active_[0],
                          &zero_[0], &two_[0], query_zero, query_two);
    }

    void minimum(int first, int last, int& frequency, int& position) const {
        if (first == last) {
            const int hap = order_[first];
            if (hap && frequencies_[hap - 1] < frequency) {
                frequency = frequencies_[hap - 1];
                position = first;
            }
            return;
        }
        uint64_t key = UINT64_MAX;
        for (int left = capacity_ + first - 1, right = capacity_ + last;
             left < right; left /= 2, right /= 2) {
            if (left & 1) key = std::min(key, minima_[left++]);
            if (right & 1) key = std::min(key, minima_[--right]);
        }
        if (key == UINT64_MAX) return;
        const int value = int(int64_t(key >> 32) - 0x80000000LL);
        if (value < frequency) {
            frequency = value;
            position = int(uint32_t(key));
        }
    }
};


// Complete masks for short segments only.


#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>


#ifndef FINDHAP_POP_MINIMUM
#define FINDHAP_POP_MINIMUM 1
#endif

// Population-pass-local lookup in the original order positions. Full-width
// padded-tile allele planes (no L1D power-of-2 set aliasing) reject opposite
// known alleles across all loci (1..128) and support multi-conflict counters.
// Range-minimum queries use an O(1) tightest-superset left-spine short-circuit
// backed by an early-terminating binary segment tree.
class short18_OrderedCandidateLookup {
    mutable short18_findhap_ordered_scan::ExactCache exact_scan_;
    int width_, count_ = 0, capacity_ = 0, active_count_ = 0;
    bool wide_ = false;
    bool track_frequencies_ = false;
    const int* order_ = nullptr;
    const int* frequencies_ = nullptr;
    std::vector<int> positions_;
#if TURBOHAP_X86_SCAN_DISPATCH && FINDHAP_X86_SHORT_ALIGN
    // Both arrays advance in eight-word rows, including after capacity growth.
    static_assert(short18_findhap_ordered_scan::batch_words * sizeof(uint64_t) == 64);
    std::vector<uint64_t, AlignIndex<uint64_t>> planes_, active_;
#else
    std::vector<uint64_t> planes_, active_;
#endif
    std::vector<uint64_t> minima_;
    std::vector<short18_findhap_ordered_scan::Bits64> slot64_;
    std::vector<short18_findhap_ordered_scan::Bits128> slot128_;
    uint32_t count_zero_[128]{};
    uint32_t count_two_[128]{};

    static uint64_t frequency_key(int frequency, int position) {
        return (uint64_t(uint32_t(frequency) ^ 0x80000000u) << 32) | uint32_t(position);
    }

    short18_findhap_ordered_scan::Bits128 get_slot(int position) const {
        if (!wide_) {
            const auto& s = slot64_[size_t(position - 1)];
            return {s.z0, s.t0, 0, 0};
        }
        return slot128_[size_t(position - 1)];
    }

    void write_slot(int position, const short18_findhap_ordered_scan::Bits128& v) {
        if (!wide_) slot64_[size_t(position - 1)] = {v.z0, v.t0};
        else slot128_[size_t(position - 1)] = v;
    }

    void update_minimum(int position) {
        if (!track_frequencies_) return;
        int leaf = capacity_ + position - 1;
        const int hap = order_[position];
        minima_[leaf] = hap ? frequency_key(frequencies_[hap - 1], position) : UINT64_MAX;
        for (leaf /= 2; leaf; leaf /= 2) {
            const uint64_t value = std::min(minima_[leaf * 2], minima_[leaf * 2 + 1]);
            if (minima_[leaf] == value) break;
            minima_[leaf] = value;
        }
    }

    void rebuild_minima_tree() {
        if (!track_frequencies_ || !capacity_) return;
        for (int node = capacity_ - 1; node >= 1; --node)
            minima_[node] = std::min(minima_[node * 2], minima_[node * 2 + 1]);
    }

    static void xor_one_tile(uint64_t* __restrict__ base, uint64_t bits, uint64_t mask) {
        while (bits & (bits - 1)) {
            const int l0 = __builtin_ctzll(bits); bits &= bits - 1;
            const int l1 = __builtin_ctzll(bits); bits &= bits - 1;
            base[size_t(l0) * 8] ^= mask;
            base[size_t(l1) * 8] ^= mask;
        }
        if (bits) base[size_t(__builtin_ctzll(bits)) * 8] ^= mask;
    }

    static void xor_two_tiles(uint64_t* __restrict__ base1, uint64_t* __restrict__ base2,
                              uint64_t bits, uint64_t b1, uint64_t b2) {
        while (bits & (bits - 1)) {
            const int l0 = __builtin_ctzll(bits); bits &= bits - 1;
            const int l1 = __builtin_ctzll(bits); bits &= bits - 1;
            base1[size_t(l0) * 8] ^= b1;
            base2[size_t(l0) * 8] ^= b2;
            base1[size_t(l1) * 8] ^= b1;
            base2[size_t(l1) * 8] ^= b2;
        }
        if (bits) {
            const size_t off = size_t(__builtin_ctzll(bits)) * 8;
            base1[off] ^= b1;
            base2[off] ^= b2;
        }
    }

    void set_slot_signature(int position, const short18_findhap_ordered_scan::Bits128& cur) {
        exact_scan_.invalidate();
        const size_t word = size_t(position - 1) / 64;
        const uint64_t bit = uint64_t(1) << ((position - 1) % 64);
        const auto prev = get_slot(position);
        const size_t tile_base = (word & ~size_t(7)) * 2 * size_t(width_) + (word & size_t(7));

        uint64_t cz0 = prev.z0 ^ cur.z0;
        while (cz0) {
            const int l = __builtin_ctzll(cz0);
            planes_[tile_base + size_t(width_ + l) * 8] ^= bit;
            count_zero_[l] += ((cur.z0 >> l) & 1u) ? 1u : uint32_t(-1);
            cz0 &= cz0 - 1;
        }
        uint64_t ct0 = prev.t0 ^ cur.t0;
        while (ct0) {
            const int l = __builtin_ctzll(ct0);
            planes_[tile_base + size_t(l) * 8] ^= bit;
            count_two_[l] += ((cur.t0 >> l) & 1u) ? 1u : uint32_t(-1);
            ct0 &= ct0 - 1;
        }
        if (wide_) {
            uint64_t cz1 = prev.z1 ^ cur.z1;
            while (cz1) {
                const int b = __builtin_ctzll(cz1);
                const int l = 64 + b;
                planes_[tile_base + size_t(width_ + l) * 8] ^= bit;
                count_zero_[l] += ((cur.z1 >> b) & 1u) ? 1u : uint32_t(-1);
                cz1 &= cz1 - 1;
            }
            uint64_t ct1 = prev.t1 ^ cur.t1;
            while (ct1) {
                const int b = __builtin_ctzll(ct1);
                const int l = 64 + b;
                planes_[tile_base + size_t(l) * 8] ^= bit;
                count_two_[l] += ((cur.t1 >> b) & 1u) ? 1u : uint32_t(-1);
                ct1 &= ct1 - 1;
            }
        }
        write_slot(position, cur);
    }

    void swap_active_slots(int first, int second) {
        exact_scan_.invalidate();
        const auto s1 = get_slot(first);
        const auto s2 = get_slot(second);
        write_slot(first, s2);
        write_slot(second, s1);

        const size_t w1 = size_t(first - 1) / 64, w2 = size_t(second - 1) / 64;
        const uint64_t b1 = uint64_t(1) << ((first - 1) % 64);
        const uint64_t b2 = uint64_t(1) << ((second - 1) % 64);
        const uint64_t dz0 = s1.z0 ^ s2.z0;
        const uint64_t dt0 = s1.t0 ^ s2.t0;
        uint64_t* pl = planes_.data();
        const size_t z_off = size_t(width_) * 8;

        if (w1 == w2) {
            const uint64_t mask = b1 | b2;
            uint64_t* tb = pl + (w1 & ~size_t(7)) * 2 * size_t(width_) + (w1 & size_t(7));
            xor_one_tile(tb + z_off, dz0, mask);
            xor_one_tile(tb, dt0, mask);
            if (wide_) {
                xor_one_tile(tb + z_off + 64 * 8, s1.z1 ^ s2.z1, mask);
                xor_one_tile(tb + 64 * 8, s1.t1 ^ s2.t1, mask);
            }
        } else {
            uint64_t* tb1 = pl + (w1 & ~size_t(7)) * 2 * size_t(width_) + (w1 & size_t(7));
            uint64_t* tb2 = pl + (w2 & ~size_t(7)) * 2 * size_t(width_) + (w2 & size_t(7));
            xor_two_tiles(tb1 + z_off, tb2 + z_off, dz0, b1, b2);
            xor_two_tiles(tb1, tb2, dt0, b1, b2);
            if (wide_) {
                xor_two_tiles(tb1 + z_off + 64 * 8, tb2 + z_off + 64 * 8, s1.z1 ^ s2.z1, b1, b2);
                xor_two_tiles(tb1 + 64 * 8, tb2 + 64 * 8, s1.t1 ^ s2.t1, b1, b2);
            }
        }
    }

public:
    static size_t storage_bound(int width, int count) {
        if (width < 1 || width > 128 || count < 0 || count > (1 << 20)) return SIZE_MAX;
        size_t capacity = 512;
        while (capacity < size_t(count)) capacity *= 2;
        const size_t words = capacity / 64;
        const size_t slot_bytes = (width > 64) ? sizeof(short18_findhap_ordered_scan::Bits128)
                                               : sizeof(short18_findhap_ordered_scan::Bits64);
        return sizeof(short18_OrderedCandidateLookup) +
               (2 * size_t(width) * words + words + 2 * capacity) * sizeof(uint64_t) +
               capacity * slot_bytes + (capacity + 1) * sizeof(int);
    }

    static constexpr int max_positions = 1 << 20;
    explicit short18_OrderedCandidateLookup(int width)
        : width_(width), wide_(width > 64) {}


    bool prepare_exact(const int* order, const int* frequencies, int count,
                       short18_findhap_ordered_scan::EntryView entries, bool track_frequencies = true) {
        if (count > max_positions) return false;
        order_ = order;
        frequencies_ = frequencies;
        const bool enable_minima = track_frequencies && !track_frequencies_;
        track_frequencies_ = track_frequencies;
        if (enable_minima && capacity_) {
            minima_.assign(size_t(capacity_) * 2, UINT64_MAX);
            for (int position = 1; position <= count_; ++position) {
                const int hap = order_[position];
                if (hap) minima_[capacity_ + position - 1] = frequency_key(frequencies_[hap - 1], position);
            }
            rebuild_minima_tree();
        }
        if (count == count_) return true;
        exact_scan_.invalidate();

        if (count_ == 0) {
            capacity_ = 512;
            while (capacity_ < count) capacity_ *= 2;
            positions_.assign(size_t(capacity_) + 1, 0);
            int act_total = 0;
            for (int position = 1; position <= count; ++position) {
                const int hap = order[position];
                if (!hap) continue;
                if (hap < 0 || hap > count || positions_[hap]) return false;
                positions_[hap] = position;
                ++act_total;
            }
            active_count_ = act_total;
            const size_t words = size_t(capacity_) / 64;
            planes_.assign(2 * size_t(width_) * words, 0);
            active_.assign(words, 0);
            if (!wide_) slot64_.assign(size_t(capacity_), {});
            else slot128_.assign(size_t(capacity_), {});
            if (track_frequencies_) minima_.assign(size_t(capacity_) * 2, UINT64_MAX);
            std::memset(count_zero_, 0, sizeof(count_zero_));
            std::memset(count_two_, 0, sizeof(count_two_));

            if (!short18_findhap_ordered_scan::bulk19()) {
                for (int position=1; position<=count; ++position) {
                    const int hap = order[position];
                    if (!hap) continue;
                    active_[size_t(position - 1) / 64] |= uint64_t(1) << ((position - 1) % 64);
                    set_slot_signature(position, entries.get(hap));
                    if (track_frequencies_)
                        minima_[capacity_ + position - 1] = frequency_key(frequencies[hap - 1], position);
                }
            } else {
            const size_t used_words = size_t(count + 63) / 64;
            const int low_w = std::min(width_, 64);
            const int high_w = width_ > 64 ? (width_ - 64) : 0;
            for (size_t w = 0; w < used_words; ++w) {
                uint64_t cz0[64]{}, ct0[64]{}, cz1[64]{}, ct1[64]{};
                uint64_t act = 0;
                const int base_pos = int(w * 64) + 1;
                const int lim = std::min(64, count - base_pos + 1);
                for (int c = 0; c < lim; ++c) {
                    const int pos = base_pos + c;
                    const int hap = order[pos];
                    if (!hap) continue;
                    act |= uint64_t(1) << c;
                    const auto sig = entries.get(hap);
                    write_slot(pos, sig);
                    cz0[c] = sig.z0;
                    ct0[c] = sig.t0;
                    if (wide_) { cz1[c] = sig.z1; ct1[c] = sig.t1; }
                    if (track_frequencies_)
                        minima_[capacity_ + pos - 1] = frequency_key(frequencies[hap - 1], pos);
                }
                active_[w] = act;
                short18_findhap_ordered_scan::transpose64x64(ct0);
                short18_findhap_ordered_scan::transpose64x64(cz0);
                const size_t tb = (w & ~size_t(7)) * 2 * size_t(width_) + (w & size_t(7));
                for (int l = 0; l < low_w; ++l) {
                    planes_[tb + size_t(l) * 8] = ct0[l];
                    planes_[tb + size_t(width_ + l) * 8] = cz0[l];
                    count_two_[l] += uint32_t(__builtin_popcountll(ct0[l]));
                    count_zero_[l] += uint32_t(__builtin_popcountll(cz0[l]));
                }
                if (wide_) {
                    short18_findhap_ordered_scan::transpose64x64(ct1);
                    short18_findhap_ordered_scan::transpose64x64(cz1);
                    for (int b = 0; b < high_w; ++b) {
                        const int l = 64 + b;
                        planes_[tb + size_t(l) * 8] = ct1[b];
                        planes_[tb + size_t(width_ + l) * 8] = cz1[b];
                        count_two_[l] += uint32_t(__builtin_popcountll(ct1[b]));
                        count_zero_[l] += uint32_t(__builtin_popcountll(cz1[b]));
                    }
                }
            }
            }
            rebuild_minima_tree();
            count_ = count;
            return true;
        }

        bool resized_tree = false;
        if (count > capacity_) {
            const int old_cap = capacity_;
            int new_cap = capacity_;
            while (new_cap < count) new_cap *= 2;
            const size_t new_words = size_t(new_cap) / 64;
            planes_.resize(2 * size_t(width_) * new_words, 0);
            active_.resize(new_words, 0);
            positions_.resize(size_t(new_cap) + 1, 0);
            if (!wide_) slot64_.resize(size_t(new_cap), {});
            else slot128_.resize(size_t(new_cap), {});
            if (track_frequencies_) {
                std::vector<uint64_t> new_minima(size_t(new_cap) * 2, UINT64_MAX);
                std::memcpy(&new_minima[size_t(new_cap)], &minima_[size_t(old_cap)],
                            size_t(count_) * sizeof(uint64_t));
                minima_.swap(new_minima);
                resized_tree = true;
            }
            capacity_ = new_cap;
        }
        for (int position = count_ + 1; position <= count; ++position) {
            const int hap = order[position];
            if (!hap) continue;
            if (hap < 0 || hap > count || positions_[hap]) return false;
            positions_[hap] = position;
            ++active_count_;
            active_[size_t(position - 1) / 64] |= uint64_t(1) << ((position - 1) % 64);
            set_slot_signature(position, entries.get(hap));
            if (track_frequencies_) {
                if (resized_tree)
                    minima_[capacity_ + position - 1] = frequency_key(frequencies[hap - 1], position);
                else
                    update_minimum(position);
            }
        }
        if (resized_tree) rebuild_minima_tree();
        count_ = count;
        return true;
    }

    template<class Entries>
    bool prepare(const int* order, const int* frequencies, int count, const Entries& entries,
                 bool track_frequencies = true) {
        std::vector<short18_findhap_ordered_scan::Bits64> tmp;
        tmp.reserve(entries.size());
        for (const auto& e : entries) tmp.push_back({e.zero, e.two});
        return prepare_exact(order, frequencies, count, {&tmp, nullptr, false}, track_frequencies);
    }

    void refresh_exact(int hap, const short18_findhap_ordered_scan::Bits128& sig) {
        if (hap <= count_ && positions_[hap]) set_slot_signature(positions_[hap], sig);
    }

    void refresh(int hap, uint64_t zero, uint64_t two) {
        refresh_exact(hap, {zero, two, 0, 0});
    }

    void apply_fill(int hap, uint64_t mz0, uint64_t mt0, uint64_t mz1, uint64_t mt1) {
        if (hap > count_ || !positions_[hap]) return;
        exact_scan_.invalidate();
        const int position = positions_[hap];
        auto s = get_slot(position);
        s.z0 |= mz0; s.t0 |= mt0; s.z1 |= mz1; s.t1 |= mt1;
        write_slot(position, s);

        const size_t word = size_t(position - 1) / 64;
        const uint64_t bit = uint64_t(1) << ((position - 1) % 64);
        const size_t tb = (word & ~size_t(7)) * 2 * size_t(width_) + (word & size_t(7));
        while (mz0) {
            const int l = __builtin_ctzll(mz0);
            planes_[tb + size_t(width_ + l) * 8] |= bit;
            ++count_zero_[l];
            mz0 &= mz0 - 1;
        }
        while (mt0) {
            const int l = __builtin_ctzll(mt0);
            planes_[tb + size_t(l) * 8] |= bit;
            ++count_two_[l];
            mt0 &= mt0 - 1;
        }
        if (wide_) {
            while (mz1) {
                const int l = 64 + __builtin_ctzll(mz1);
                planes_[tb + size_t(width_ + l) * 8] |= bit;
                ++count_zero_[l];
                mz1 &= mz1 - 1;
            }
            while (mt1) {
                const int l = 64 + __builtin_ctzll(mt1);
                planes_[tb + size_t(l) * 8] |= bit;
                ++count_two_[l];
                mt1 &= mt1 - 1;
            }
        }
    }

    void changed_positions_exact(int first, int second, short18_findhap_ordered_scan::EntryView entries) {
        if (first == second) {
            if (first > 0 && first <= count_) update_minimum(first);
            return;
        }
        if (!findhap_ordered_scan::prepare_swap(first, second, order_, count_, capacity_, active_))
            return;
        if (first > 0 && first <= count_ && second > 0 && second <= count_) {
            const int h1 = order_[first], h2 = order_[second];
            if (h1 > 0 && h1 <= count_ && h2 > 0 && h2 <= count_) {
                if (positions_[h1] == first && positions_[h2] == second) {
                    update_minimum(first);
                    update_minimum(second);
                    return;
                }
                if (positions_[h1] == second && positions_[h2] == first) {
                    positions_[h1] = first;
                    positions_[h2] = second;
                    swap_active_slots(first, second);
                    update_minimum(first);
                    update_minimum(second);
                    return;
                }
            }
        }
        for (int position : {first, second}) {
            if (position <= 0 || position > count_) continue;
            const int hap = order_[position];
            if (hap > 0 && hap <= count_) {
                positions_[hap] = position;
                active_[size_t(position - 1) / 64] |= uint64_t(1) << ((position - 1) % 64);
                set_slot_signature(position, entries.get(hap));
            } else {
                active_[size_t(position - 1) / 64] &= ~(uint64_t(1) << ((position - 1) % 64));
                set_slot_signature(position, {});
            }
            update_minimum(position);
        }
    }

    template<class Entries>
    void changed_positions(int first, int second, const Entries& entries) {
        if (first == second) {
            if (first > 0 && first <= count_) update_minimum(first);
            return;
        }
        if (!findhap_ordered_scan::prepare_swap(first, second, order_, count_, capacity_, active_))
            return;
        if (first > 0 && first <= count_ && second > 0 && second <= count_ &&
            order_[first] > 0 && order_[second] > 0) {
            positions_[order_[first]] = first;
            positions_[order_[second]] = second;
            swap_active_slots(first, second);
            update_minimum(first);
            update_minimum(second);
            return;
        }
        for (int position : {first, second}) {
            if (position <= 0 || position > count_) continue;
            const int hap = order_[position];
            if (hap) {
                positions_[hap] = position;
                set_slot_signature(position, {entries[hap - 1].zero, entries[hap - 1].two, 0, 0});
            } else {
                set_slot_signature(position, {});
            }
            update_minimum(position);
        }
    }

    void frequency_changed(int hap) {
        if (hap <= count_ && positions_[hap]) update_minimum(positions_[hap]);
    }

    int count() const { return count_; }

    int next_accepted(int first, int last,
                      uint64_t q0_0, uint64_t q2_0, uint64_t q0_1, uint64_t q2_1,
                      int check, int max_conflicts, float errate,
                      short18_findhap_ordered_scan::Bits128& out_hap) const {
        if (first > last) return last + 1;
        const uint64_t qk0 = q0_0 | q2_0, qk1 = q0_1 | q2_1;

        auto accept_slot = [&](int pos, bool conflict_prechecked) -> bool {
            const auto h = get_slot(pos);
            const uint64_t hk0 = h.z0 | h.t0, hk1 = h.z1 | h.t1;
            if (max_conflicts == 0) {
                if (!conflict_prechecked) {
                    if ((q0_0 & h.t0) | (q2_0 & h.z0) | (q0_1 & h.t1) | (q2_1 & h.z1))
                        return false;
                }
                if (check > 0 && !((qk0 & hk0) | (qk1 & hk1))) return false;
                out_hap = h;
                return true;
            }
            const uint64_t c0 = (q0_0 & h.t0) | (q2_0 & h.z0);
            const uint64_t c1 = (q0_1 & h.t1) | (q2_1 & h.z1);
            const int k = __builtin_popcountll(c0) + __builtin_popcountll(c1);
            if (k > max_conflicts) return false;
            if (k > 0) {
                const uint64_t m0 = qk0 & ~hk0, m1 = qk1 & ~hk1;
                int m_before;
                if (c1) {
                    const int hi = 63 - __builtin_clzll(c1);
                    m_before = __builtin_popcountll(m0) +
                               __builtin_popcountll(m1 & ((uint64_t(1) << hi) - 1));
                } else {
                    const int hi = 63 - __builtin_clzll(c0);
                    m_before = __builtin_popcountll(m0 & ((uint64_t(1) << hi) - 1));
                }
                if (float(k) > errate * float(check - m_before)) return false;
            }
            if (check > 0 && !((qk0 & hk0) | (qk1 & hk1))) return false;
            out_hap = h;
            return true;
        };

        const int prefix_end = std::min(last, first + 2 - 1);
        for (int p = first; p <= prefix_end; ++p) {
            if (order_[p] && accept_slot(p, false)) return p;
        }
        int cur = prefix_end + 1;
        if (cur > last) return last + 1;

        if (check == 1 && max_conflicts == 0) {
            const int pos = exact_scan_.next_single_locus(cur, last, size_t(width_),
                active_.data(), planes_.data(), count_zero_, count_two_, q0_0, q2_0, q0_1, q2_1);
            if (pos <= last) out_hap = get_slot(pos);
            return pos;
        }

        while (cur <= last) {
            const int pos = exact_scan_.next(cur, last, size_t(width_), active_count_,
                active_.data(), planes_.data(), count_zero_, count_two_,
                q0_0, q2_0, q0_1, q2_1, max_conflicts);
            if (pos > last) return last + 1;
            if (accept_slot(pos, max_conflicts == 0)) return pos;
            cur = pos + 1;
        }
        return last + 1;
    }

    int next(int first, int last, uint64_t query_zero, uint64_t query_two) const {
        if (first > last) return last + 1;
        if (order_[first]) {
            const auto s = get_slot(first);
            if (!((query_zero & s.t0) | (query_two & s.z0))) return first;
        }
        return exact_scan_.next(first, last, size_t(width_), active_count_,
                                active_.data(), planes_.data(), count_zero_, count_two_,
                                query_zero, query_two, 0, 0, 0);
    }

    void minimum(int first, int last, int& frequency, int& position) const {
        if (last - first < 8) {
            for (int p = first; p <= last; ++p) {
                const int hap = order_[p];
                if (hap && frequencies_[hap - 1] < frequency) {
                    frequency = frequencies_[hap - 1];
                    position = p;
                }
            }
            return;
        }
        // O(1) tightest left-spine superset check: node `spine` covers [1..M]
        // where M is the smallest power of 2 >= last (so [first, last] <= [1..M]).
        // If the winner of [1..M] lies in [first, last], it is the exact argmin.
        const int spine = capacity_ >> (32 - __builtin_clz(unsigned(last - 1)));
        const uint64_t skey = minima_[spine];
        if (skey != UINT64_MAX) {
            const int spos = int(uint32_t(skey));
            if (spos >= first && spos <= last) {
                const int sfreq = int(int64_t(skey >> 32) - 0x80000000LL);
                if (sfreq < frequency) {
                    frequency = sfreq;
                    position = spos;
                }
                return;
            }
        }
        uint64_t key = UINT64_MAX;
        for (int left = capacity_ + first - 1, right = capacity_ + last;
             left < right; left /= 2, right /= 2) {
            if (left & 1) key = std::min(key, minima_[left++]);
            if (right & 1) key = std::min(key, minima_[--right]);
        }
        if (key == UINT64_MAX) return;
        const int value = int(int64_t(key >> 32) - 0x80000000LL);
        if (value < frequency) {
            frequency = value;
            position = int(uint32_t(key));
        }
    }
};
