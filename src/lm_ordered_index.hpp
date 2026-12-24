#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>
#include <variant>
#include "ordered_scan.hpp"
#include <new>
#include <sys/mman.h>
#include <unistd.h>

namespace lm_lookup_storage {
inline size_t page_size() {
    static const size_t value = size_t(sysconf(_SC_PAGESIZE));
    return value;
}
// Give each optional index allocation an explicit OS lifetime. Repeated segment
// passes must not accumulate freed index buffers in the allocator's arenas.
template<class T>
class Array {
    T* data_ = nullptr;
    size_t count_ = 0, bytes_ = 0;
    void release() {
        if (data_) munmap(data_, bytes_);
        data_ = nullptr; count_ = bytes_ = 0;
    }
public:
    Array() = default;
    Array(const Array&) = delete;
    Array& operator=(const Array&) = delete;
    ~Array() { release(); }
    void assign(size_t count, T value) {
        if (count != count_) {
            release();
            if (!count) return;
            const size_t page = page_size();
            const size_t bytes = ((count * sizeof(T) + page - 1) / page) * page;
            void* memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (memory == MAP_FAILED) throw std::bad_alloc();
            data_ = static_cast<T*>(memory); count_ = count; bytes_ = bytes;
        }
        std::fill_n(data_, count, value);
    }
    size_t size() const { return count_; }
    size_t allocated_bytes() const { return bytes_; }
    T& operator[](size_t index) { return data_[index]; }
    const T& operator[](size_t index) const { return data_[index]; }
};
}

// Bounded LM counterpart of OrderedCandidateLookup. Allele signatures stay in
// CandidateIndex; this index stores only planes, reverse positions and tree
// winners. Every tree tie retains the earliest original order position.
// Adaptive builds widen both position arrays when the live count exceeds 65,535.
#if FINDHAP_LM_ADAPTIVE_POSITIONS
class LowMemoryCandidateLookup {
    mutable findhap_ordered_scan::Cache scan_;
    int width_, count_ = 0, capacity_ = 0;
    bool track_frequencies_ = false;
    const int* order_ = nullptr;
    const int* frequencies_ = nullptr;
    const void* entries_ = nullptr;
    using Signature = std::array<uint64_t, 2>;
    Signature (*read_signature_)(const void*, int) = nullptr;
    template<class Position> struct Positions {
        using value_type = Position;
        lm_lookup_storage::Array<Position> positions, minima;
    };
    using Compact = Positions<uint16_t>;
    using Wide = Positions<uint32_t>;
    std::variant<Compact, Wide> positions_;
    lm_lookup_storage::Array<uint64_t> zero_, two_, active_;

    template<class Position>
    Position winner(Position a, Position b) const {
        if (!a) return b;
        if (!b) return a;
        const int af = frequencies_[order_[a] - 1], bf = frequencies_[order_[b] - 1];
        return af < bf || (af == bf && a < b) ? a : b;
    }
    size_t plane_index(int locus, size_t word) const {
        return findhap_ordered_scan::plane_index(size_t(locus), word, active_.size(), size_t(width_));
    }

    template<class Position>
    void update_minimum(Positions<Position>& storage, int position) {
        if (!track_frequencies_) return;
        int leaf = capacity_ + position - 1;
        storage.minima[leaf] = order_[position] ? Position(position) : 0;
        for (leaf /= 2; leaf; leaf /= 2)
            storage.minima[leaf] = winner(storage.minima[leaf * 2], storage.minima[leaf * 2 + 1]);
    }
    void change_signature(int position, Signature previous, Signature current) {
        scan_.invalidate();
        const size_t word = size_t(position - 1) / 64;
        const uint64_t bit = uint64_t(1) << ((position - 1) % 64);
        uint64_t changes = previous[0] ^ current[0];
        while (changes) {
            zero_[plane_index(__builtin_ctzll(changes), word)] ^= bit;
            changes &= changes - 1;
        }
        changes = previous[1] ^ current[1];
        while (changes) {
            two_[plane_index(__builtin_ctzll(changes), word)] ^= bit;
            changes &= changes - 1;
        }
    }
    Signature signature(int hap) const {
        return hap ? read_signature_(entries_, hap) : Signature{};
    }
public:
    static constexpr int max_positions = 1 << 29;  // Keep tree endpoints in signed int range.
    int count() const { return count_; }
    explicit LowMemoryCandidateLookup(int width) noexcept : width_(width) {}
    static size_t storage_bound(int width, int count) {
        if (width < 1 || width > 64 || count < 0 || count > max_positions) return SIZE_MAX;
        size_t capacity = 64;
        while (capacity < size_t(count)) capacity *= 2;
        const size_t words = capacity / 64;
        const size_t position_bytes = count > UINT16_MAX ? sizeof(uint32_t) : sizeof(uint16_t);
        return sizeof(scan_) + (2 * size_t(width) * words + words) * sizeof(uint64_t) +
               (3 * capacity + 1) * position_bytes + 5 * (lm_lookup_storage::page_size() - 1);
    }
    int position_bits() const { return std::holds_alternative<Wide>(positions_) ? 32 : 16; }
    size_t resident_bytes() const {
        if (!capacity_) return 0;
        return sizeof(scan_) + std::visit([&](const auto& storage) {
            return storage.positions.allocated_bytes() + storage.minima.allocated_bytes();
        }, positions_) + zero_.allocated_bytes() + two_.allocated_bytes() + active_.allocated_bytes();
    }
    template<class Entries>
    bool prepare(const int* order, const int* frequencies, int count, const Entries& entries,
                 bool track_frequencies = true) {
        if (count < 0 || count > max_positions) return false;
        if (count > UINT16_MAX && !std::holds_alternative<Wide>(positions_)) {
            // Release compact position mappings before widening. Common bit
            // planes are rebuilt in place from the authoritative current order.
            positions_.emplace<Wide>();
            count_ = capacity_ = 0;
            track_frequencies_ = false;
        }
        return std::visit([&](auto& storage) {
            return prepare_positions(order, frequencies, count, entries, track_frequencies, storage);
        }, positions_);
    }
private:
    template<class Entries, class Position>
    bool prepare_positions(const int* order, const int* frequencies, int count, const Entries& entries,
                           bool track_frequencies, Positions<Position>& storage) {
        order_ = order; frequencies_ = frequencies; entries_ = &entries;
        read_signature_ = [](const void* pointer, int hap) -> Signature {
            const auto& value = (*static_cast<const Entries*>(pointer))[hap - 1];
            return {value.zero, value.two};
        };
        const bool enable_minima = track_frequencies && !track_frequencies_;
        track_frequencies_ = track_frequencies;
        if (enable_minima && capacity_) {
            storage.minima.assign(size_t(capacity_) * 2, 0);
            for (int position = 1; position <= count_; ++position)
                if (order_[position]) storage.minima[capacity_ + position - 1] = Position(position);
            for (int node = capacity_ - 1; node; --node)
                storage.minima[node] = winner(storage.minima[node * 2], storage.minima[node * 2 + 1]);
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
            storage.positions.assign(capacity_ + 1, 0);
            if (track_frequencies_) storage.minima.assign(size_t(capacity_) * 2, 0);
            count_ = 0;
        }
        for (int position = count_ + 1; position <= count; ++position) {
            const int hap = order_[position];
            if (!hap) continue;
            if (hap < 0 || hap > count || storage.positions[hap]) return false;
            storage.positions[hap] = Position(position);
            active_[size_t(position - 1) / 64] |= uint64_t(1) << ((position - 1) % 64);
            change_signature(position, {}, {entries[hap - 1].zero, entries[hap - 1].two});
            update_minimum(storage, position);
        }
        count_ = count;
        return true;
    }
    // CandidateIndex snapshots old alleles before updating its keyed entry.
    template<class Position>
    void refresh_positions(Positions<Position>& storage, int hap, uint64_t old_zero, uint64_t old_two) {
        if (hap <= count_ && storage.positions[hap])
            change_signature(storage.positions[hap], {old_zero, old_two}, signature(hap));
    }
    template<class Position>
    void swap_positions(Positions<Position>& storage, int first, int second) {
        if (first == second) {
            if (first > 0 && first <= count_) update_minimum(storage, first);
            return;
        }
        if (!findhap_ordered_scan::prepare_swap(first, second, order_, count_, capacity_, active_))
            return;
        // The caller has swapped these order positions. Read both pre-swap
        // signatures before updating either reverse position or plane.
        const Signature old_first = signature(order_[second]);
        const Signature old_second = signature(order_[first]);
        if (first > 0 && first <= count_) {
            const int hap = order_[first];
            if (hap) storage.positions[hap] = Position(first);
            change_signature(first, old_first, old_second);
            update_minimum(storage, first);
        }
        if (second > 0 && second <= count_) {
            const int hap = order_[second];
            if (hap) storage.positions[hap] = Position(second);
            change_signature(second, old_second, old_first);
            update_minimum(storage, second);
        }
    }
public:
    void refresh(int hap, uint64_t old_zero, uint64_t old_two) {
        std::visit([&](auto& storage) { refresh_positions(storage, hap, old_zero, old_two); }, positions_);
    }
    template<class Entries>
    void changed_positions(int first, int second, const Entries&) {
        std::visit([&](auto& storage) { swap_positions(storage, first, second); }, positions_);
    }
    void frequency_changed(int hap) {
        std::visit([&](auto& storage) {
            if (hap <= count_ && storage.positions[hap]) update_minimum(storage, storage.positions[hap]);
        }, positions_);
    }
    int next(int first, int last, uint64_t query_zero, uint64_t query_two, unsigned allowance = 0) const {
        if (first > last) return last + 1;
        if (allowance) return scan_.next(first, last, active_.size(), size_t(width_), &active_[0],
                                         &zero_[0], &two_[0], query_zero, query_two, allowance);
        if (!scan_.reusable(first, query_zero, query_two) && order_[first]) {
            const Signature value = signature(order_[first]);
            if (!((query_zero & value[1]) | (query_two & value[0]))) return first;
        }
        return scan_.next(first, last, active_.size(), size_t(width_), &active_[0],
                          &zero_[0], &two_[0], query_zero, query_two);
    }
    void minimum(int first, int last, int& frequency, int& position) const {
        std::visit([&](const auto& storage) { minimum_positions(storage, first, last, frequency, position); }, positions_);
    }
private:
    template<class Position>
    void minimum_positions(const Positions<Position>& storage, int first, int last, int& frequency, int& position) const {
        Position best = 0;
        for (int left = capacity_ + first - 1, right = capacity_ + last;
             left < right; left /= 2, right /= 2) {
            if (left & 1) best = winner(best, storage.minima[left++]);
            if (right & 1) best = winner(best, storage.minima[--right]);
        }
        if (best && frequencies_[order_[best] - 1] < frequency) {
            frequency = frequencies_[order_[best] - 1];
            position = best;
        }
    }
};

#else
class LowMemoryCandidateLookup {
    using Position = uint16_t;
    mutable findhap_ordered_scan::Cache scan_;
    int width_, count_ = 0, capacity_ = 0;
    bool track_frequencies_ = false;
    const int* order_ = nullptr;
    const int* frequencies_ = nullptr;
    const void* entries_ = nullptr;
    using Signature = std::array<uint64_t, 2>;
    Signature (*read_signature_)(const void*, int) = nullptr;
    lm_lookup_storage::Array<Position> positions_, minima_;
    lm_lookup_storage::Array<uint64_t> zero_, two_, active_;

    Position winner(Position a, Position b) const {
        if (!a) return b;
        if (!b) return a;
        const int af = frequencies_[order_[a] - 1], bf = frequencies_[order_[b] - 1];
        return af < bf || (af == bf && a < b) ? a : b;
    }
    size_t plane_index(int locus, size_t word) const {
        return findhap_ordered_scan::plane_index(size_t(locus), word, active_.size(), size_t(width_));
    }

    void update_minimum(int position) {
        if (!track_frequencies_) return;
        int leaf = capacity_ + position - 1;
        minima_[leaf] = order_[position] ? Position(position) : 0;
        for (leaf /= 2; leaf; leaf /= 2)
            minima_[leaf] = winner(minima_[leaf * 2], minima_[leaf * 2 + 1]);
    }
    void change_signature(int position, Signature previous, Signature current) {
        scan_.invalidate();
        const size_t word = size_t(position - 1) / 64;
        const uint64_t bit = uint64_t(1) << ((position - 1) % 64);
        uint64_t changes = previous[0] ^ current[0];
        while (changes) {
            zero_[plane_index(__builtin_ctzll(changes), word)] ^= bit;
            changes &= changes - 1;
        }
        changes = previous[1] ^ current[1];
        while (changes) {
            two_[plane_index(__builtin_ctzll(changes), word)] ^= bit;
            changes &= changes - 1;
        }
    }
    Signature signature(int hap) const {
        return hap ? read_signature_(entries_, hap) : Signature{};
    }
public:
    static constexpr int max_positions = UINT16_MAX;
    int count() const { return count_; }
    explicit LowMemoryCandidateLookup(int width) : width_(width) {}
    static size_t storage_bound(int width, int count) {
        if (count < 0 || count > max_positions) return SIZE_MAX;
        size_t capacity = 64;
        while (capacity < size_t(count)) capacity *= 2;
        const size_t words = capacity / 64;
        return sizeof(scan_) + (2 * size_t(width) * words + words) * sizeof(uint64_t) +
               (3 * capacity + 1) * sizeof(Position) + 5 * (lm_lookup_storage::page_size() - 1);
    }
    size_t resident_bytes() const {
        if (!capacity_) return 0;
        return sizeof(scan_) + positions_.allocated_bytes() + minima_.allocated_bytes() +
               zero_.allocated_bytes() + two_.allocated_bytes() + active_.allocated_bytes();
    }
    template<class Entries>
    bool prepare(const int* order, const int* frequencies, int count, const Entries& entries,
                 bool track_frequencies = true) {
        if (count < 0 || count > max_positions) return false;
        order_ = order; frequencies_ = frequencies; entries_ = &entries;
        read_signature_ = [](const void* pointer, int hap) -> Signature {
            const auto& value = (*static_cast<const Entries*>(pointer))[hap - 1];
            return {value.zero, value.two};
        };
        const bool enable_minima = track_frequencies && !track_frequencies_;
        track_frequencies_ = track_frequencies;
        if (enable_minima && capacity_) {
            minima_.assign(size_t(capacity_) * 2, 0);
            for (int position = 1; position <= count_; ++position)
                if (order_[position]) minima_[capacity_ + position - 1] = Position(position);
            for (int node = capacity_ - 1; node; --node)
                minima_[node] = winner(minima_[node * 2], minima_[node * 2 + 1]);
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
            positions_.assign(capacity_ + 1, 0);
            if (track_frequencies_) minima_.assign(size_t(capacity_) * 2, 0);
            count_ = 0;
        }
        for (int position = count_ + 1; position <= count; ++position) {
            const int hap = order_[position];
            if (!hap) continue;
            if (hap < 0 || hap > count || positions_[hap]) return false;
            positions_[hap] = Position(position);
            active_[size_t(position - 1) / 64] |= uint64_t(1) << ((position - 1) % 64);
            change_signature(position, {}, {entries[hap - 1].zero, entries[hap - 1].two});
            update_minimum(position);
        }
        count_ = count;
        return true;
    }
    // CandidateIndex snapshots old alleles before updating its keyed entry.
    void refresh(int hap, uint64_t old_zero, uint64_t old_two) {
        if (hap <= count_ && positions_[hap])
            change_signature(positions_[hap], {old_zero, old_two}, signature(hap));
    }
    template<class Entries>
    void changed_positions(int first, int second, const Entries&) {
        if (first == second) {
            if (first > 0 && first <= count_) update_minimum(first);
            return;
        }
        if (!findhap_ordered_scan::prepare_swap(first, second, order_, count_, capacity_, active_))
            return;
        // The caller has swapped these order positions. Read both pre-swap
        // signatures before updating either reverse position or plane.
        const Signature old_first = signature(order_[second]);
        const Signature old_second = signature(order_[first]);
        if (first > 0 && first <= count_) {
            const int hap = order_[first];
            if (hap) positions_[hap] = Position(first);
            change_signature(first, old_first, old_second);
            update_minimum(first);
        }
        if (second > 0 && second <= count_) {
            const int hap = order_[second];
            if (hap) positions_[hap] = Position(second);
            change_signature(second, old_second, old_first);
            update_minimum(second);
        }
    }
    void frequency_changed(int hap) {
        if (hap <= count_ && positions_[hap]) update_minimum(positions_[hap]);
    }
    int next(int first, int last, uint64_t query_zero, uint64_t query_two, unsigned allowance = 0) const {
        if (first > last) return last + 1;
        if (allowance) return scan_.next(first, last, active_.size(), size_t(width_), &active_[0],
                                         &zero_[0], &two_[0], query_zero, query_two, allowance);
        if (!scan_.reusable(first, query_zero, query_two) && order_[first]) {
            const Signature value = signature(order_[first]);
            if (!((query_zero & value[1]) | (query_two & value[0]))) return first;
        }
        return scan_.next(first, last, active_.size(), size_t(width_), &active_[0],
                          &zero_[0], &two_[0], query_zero, query_two);
    }
    void minimum(int first, int last, int& frequency, int& position) const {
        Position best = 0;
        for (int left = capacity_ + first - 1, right = capacity_ + last;
             left < right; left /= 2, right /= 2) {
            if (left & 1) best = winner(best, minima_[left++]);
            if (right & 1) best = winner(best, minima_[--right]);
        }
        if (best && frequencies_[order_[best] - 1] < frequency) {
            frequency = frequencies_[order_[best] - 1];
            position = best;
        }
    }
};

#endif


// Complete masks for short segments only.


#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <new>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>


namespace short18_lm_lookup_storage {
inline size_t page_size() {
    static const size_t value = size_t(sysconf(_SC_PAGESIZE));
    return value;
}

inline size_t round_up_page(size_t bytes) {
    if (!bytes) return 0;
    const size_t page = page_size();
    return ((bytes + page - 1) / page) * page;
}

struct Slab {
    uint8_t* data = nullptr;
    size_t bytes = 0;

    Slab() = default;
    Slab(const Slab&) = delete;
    Slab& operator=(const Slab&) = delete;
    Slab(Slab&& other) noexcept : data(other.data), bytes(other.bytes) {
        other.data = nullptr;
        other.bytes = 0;
    }
    Slab& operator=(Slab&& other) noexcept {
        if (this != &other) {
            release();
            data = other.data;
            bytes = other.bytes;
            other.data = nullptr;
            other.bytes = 0;
        }
        return *this;
    }
    ~Slab() { release(); }

    void release() {
        if (data) munmap(data, bytes);
        data = nullptr;
        bytes = 0;
    }

    void allocate(size_t requested_bytes) {
        release();
        if (!requested_bytes) return;
        const size_t aligned = round_up_page(requested_bytes);
        void* memory = mmap(nullptr, aligned, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (memory == MAP_FAILED) throw std::bad_alloc();
        data = static_cast<uint8_t*>(memory);
        bytes = aligned;
    }
};
} // namespace short18_lm_lookup_storage

// Bounded LM counterpart of short18_OrderedCandidateLookup using a single consolidated
// demand-zero anonymous mmap slab, padded 8-word tiles (zero L1D set aliasing,
// incremental memcpy resize), and O(1) left-spine superset RMQ short-circuit.
class short18_LowMemoryCandidateLookup {
    mutable short18_findhap_ordered_scan::ExactCache exact_scan_;
    int width_, count_ = 0, capacity_ = 0, active_count_ = 0;
    bool wide_loci_ = false;
    bool wide_pos_ = false;
    bool track_frequencies_ = false;
    const int* order_ = nullptr;
    const int* frequencies_ = nullptr;
    short18_findhap_ordered_scan::EntryView entries_{};

    short18_lm_lookup_storage::Slab slab_;
    uint64_t* planes_ = nullptr;
    uint64_t* active_ = nullptr;
    void* positions_ = nullptr;
    void* minima_ = nullptr;
    uint32_t count_zero_[128]{};
    uint32_t count_two_[128]{};

    static size_t align8(size_t offset) { return (offset + 7u) & ~size_t(7u); }

    static size_t compute_layout(int width, size_t capacity, bool wide_pos, bool with_minima,
                                 size_t& off_active, size_t& off_pos, size_t& off_min) {
        const size_t words = capacity / 64;
        const size_t pos_elem = wide_pos ? sizeof(uint32_t) : sizeof(uint16_t);
        size_t cursor = 2 * size_t(width) * words * sizeof(uint64_t);
        off_active = cursor;
        cursor += words * sizeof(uint64_t);
        off_pos = align8(cursor);
        cursor = off_pos + (capacity + 1) * pos_elem;
        off_min = align8(cursor);
        if (with_minima) cursor = off_min + (2 * capacity) * pos_elem;
        return cursor;
    }

    void bind_slab(short18_lm_lookup_storage::Slab& s, size_t capacity, bool wide_pos, bool with_minima) {
        size_t off_active = 0, off_pos = 0, off_min = 0;
        compute_layout(width_, capacity, wide_pos, with_minima, off_active, off_pos, off_min);
        planes_ = reinterpret_cast<uint64_t*>(s.data);
        active_ = reinterpret_cast<uint64_t*>(s.data + off_active);
        positions_ = s.data + off_pos;
        minima_ = with_minima ? (s.data + off_min) : nullptr;
    }

    uint32_t get_pos(int hap) const {
        return wide_pos_ ? static_cast<const uint32_t*>(positions_)[hap]
                         : uint32_t(static_cast<const uint16_t*>(positions_)[hap]);
    }
    void set_pos(int hap, uint32_t pos) {
        if (wide_pos_) static_cast<uint32_t*>(positions_)[hap] = pos;
        else static_cast<uint16_t*>(positions_)[hap] = uint16_t(pos);
    }

    template<class Pos>
    Pos winner(Pos a, Pos b) const {
        if (!a) return b;
        if (!b) return a;
        const int af = frequencies_[order_[a] - 1], bf = frequencies_[order_[b] - 1];
        return (af < bf || (af == bf && a < b)) ? a : b;
    }

    template<class Pos>
    void update_minimum_typed(Pos* min_arr, int position) {
        int leaf = capacity_ + position - 1;
        min_arr[leaf] = order_[position] ? Pos(position) : Pos(0);
        for (leaf /= 2; leaf; leaf /= 2) {
            const Pos w = winner(min_arr[leaf * 2], min_arr[leaf * 2 + 1]);
            if (w == min_arr[leaf] && w != Pos(position)) break;
            min_arr[leaf] = w;
        }
    }

    void update_minimum(int position) {
        if (!track_frequencies_ || !minima_) return;
        if (wide_pos_) update_minimum_typed(static_cast<uint32_t*>(minima_), position);
        else update_minimum_typed(static_cast<uint16_t*>(minima_), position);
    }

    template<class Pos>
    void rebuild_minima_typed(Pos* min_arr) {
        for (int p = 1; p <= count_; ++p)
            min_arr[capacity_ + p - 1] = order_[p] ? Pos(p) : Pos(0);
        for (int p = count_ + 1; p <= capacity_; ++p)
            min_arr[capacity_ + p - 1] = Pos(0);
        for (int node = capacity_ - 1; node >= 1; --node)
            min_arr[node] = winner(min_arr[node * 2], min_arr[node * 2 + 1]);
    }

    void rebuild_minima_all() {
        if (!track_frequencies_ || !minima_ || !capacity_) return;
        if (wide_pos_) rebuild_minima_typed(static_cast<uint32_t*>(minima_));
        else rebuild_minima_typed(static_cast<uint16_t*>(minima_));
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

    void change_signature(int position,
                          const short18_findhap_ordered_scan::Bits128& prev,
                          const short18_findhap_ordered_scan::Bits128& cur) {
        exact_scan_.invalidate();
        const size_t word = size_t(position - 1) / 64;
        const uint64_t bit = uint64_t(1) << ((position - 1) % 64);
        const size_t tb = (word & ~size_t(7)) * 2 * size_t(width_) + (word & size_t(7));

        uint64_t cz0 = prev.z0 ^ cur.z0;
        while (cz0) {
            const int l = __builtin_ctzll(cz0);
            planes_[tb + size_t(width_ + l) * 8] ^= bit;
            count_zero_[l] += ((cur.z0 >> l) & 1u) ? 1u : uint32_t(-1);
            cz0 &= cz0 - 1;
        }
        uint64_t ct0 = prev.t0 ^ cur.t0;
        while (ct0) {
            const int l = __builtin_ctzll(ct0);
            planes_[tb + size_t(l) * 8] ^= bit;
            count_two_[l] += ((cur.t0 >> l) & 1u) ? 1u : uint32_t(-1);
            ct0 &= ct0 - 1;
        }
        if (wide_loci_) {
            uint64_t cz1 = prev.z1 ^ cur.z1;
            while (cz1) {
                const int b = __builtin_ctzll(cz1);
                const int l = 64 + b;
                planes_[tb + size_t(width_ + l) * 8] ^= bit;
                count_zero_[l] += ((cur.z1 >> b) & 1u) ? 1u : uint32_t(-1);
                cz1 &= cz1 - 1;
            }
            uint64_t ct1 = prev.t1 ^ cur.t1;
            while (ct1) {
                const int b = __builtin_ctzll(ct1);
                const int l = 64 + b;
                planes_[tb + size_t(l) * 8] ^= bit;
                count_two_[l] += ((cur.t1 >> b) & 1u) ? 1u : uint32_t(-1);
                ct1 &= ct1 - 1;
            }
        }
    }

    void swap_active_planes(int first, int second,
                            const short18_findhap_ordered_scan::Bits128& s1,
                            const short18_findhap_ordered_scan::Bits128& s2) {
        exact_scan_.invalidate();
        const size_t w1 = size_t(first - 1) / 64, w2 = size_t(second - 1) / 64;
        const uint64_t b1 = uint64_t(1) << ((first - 1) % 64);
        const uint64_t b2 = uint64_t(1) << ((second - 1) % 64);
        const uint64_t dz0 = s1.z0 ^ s2.z0;
        const uint64_t dt0 = s1.t0 ^ s2.t0;
        const size_t z_off = size_t(width_) * 8;

        if (w1 == w2) {
            const uint64_t mask = b1 | b2;
            uint64_t* tb = planes_ + (w1 & ~size_t(7)) * 2 * size_t(width_) + (w1 & size_t(7));
            xor_one_tile(tb + z_off, dz0, mask);
            xor_one_tile(tb, dt0, mask);
            if (wide_loci_) {
                xor_one_tile(tb + z_off + 64 * 8, s1.z1 ^ s2.z1, mask);
                xor_one_tile(tb + 64 * 8, s1.t1 ^ s2.t1, mask);
            }
        } else {
            uint64_t* tb1 = planes_ + (w1 & ~size_t(7)) * 2 * size_t(width_) + (w1 & size_t(7));
            uint64_t* tb2 = planes_ + (w2 & ~size_t(7)) * 2 * size_t(width_) + (w2 & size_t(7));
            xor_two_tiles(tb1 + z_off, tb2 + z_off, dz0, b1, b2);
            xor_two_tiles(tb1, tb2, dt0, b1, b2);
            if (wide_loci_) {
                xor_two_tiles(tb1 + z_off + 64 * 8, tb2 + z_off + 64 * 8, s1.z1 ^ s2.z1, b1, b2);
                xor_two_tiles(tb1 + 64 * 8, tb2 + 64 * 8, s1.t1 ^ s2.t1, b1, b2);
            }
        }
    }

public:
#if FINDHAP_LM_ADAPTIVE_POSITIONS
    static constexpr int max_positions = 1 << 29;
#else
    static constexpr int max_positions = UINT16_MAX;
#endif

    explicit short18_LowMemoryCandidateLookup(int width) noexcept
        : width_(width), wide_loci_(width > 64) {}

    static size_t storage_bound(int width, int count) {
        if (width < 1 || width > 128 || count < 0 || count > max_positions) return SIZE_MAX;
        size_t capacity = 512;
        while (capacity < size_t(count)) capacity *= 2;
        const bool wide_pos = FINDHAP_LM_ADAPTIVE_POSITIONS && (count > UINT16_MAX);
        size_t off_a = 0, off_p = 0, off_m = 0;
        const size_t raw = compute_layout(width, capacity, wide_pos, true, off_a, off_p, off_m);
        return sizeof(short18_LowMemoryCandidateLookup) + short18_lm_lookup_storage::round_up_page(raw);
    }

    int position_bits() const { return wide_pos_ ? 32 : 16; }

    size_t resident_bytes() const {
        return capacity_ ? (sizeof(short18_LowMemoryCandidateLookup) + slab_.bytes) : 0;
    }

    bool prepare_exact(const int* order, const int* frequencies, int count,
                       short18_findhap_ordered_scan::EntryView entries, bool track_frequencies = true) {
        if (count < 0 || count > max_positions) return false;
        order_ = order;
        frequencies_ = frequencies;
        entries_ = entries;

        const bool need_wide_pos = FINDHAP_LM_ADAPTIVE_POSITIONS && (count > UINT16_MAX);
        const bool enable_minima = track_frequencies && !track_frequencies_;
        track_frequencies_ = track_frequencies;

        if (count_ == 0) {
            if (count == 0) return true;
            exact_scan_.invalidate();
            capacity_ = 512;
            while (capacity_ < count) capacity_ *= 2;
            wide_pos_ = need_wide_pos;
            size_t off_a = 0, off_p = 0, off_m = 0;
            const size_t raw = compute_layout(width_, size_t(capacity_), wide_pos_, track_frequencies_,
                                              off_a, off_p, off_m);
            slab_.allocate(raw);
            bind_slab(slab_, size_t(capacity_), wide_pos_, track_frequencies_);

            int act_total = 0;
            for (int position = 1; position <= count; ++position) {
                const int hap = order[position];
                if (!hap) continue;
                if (hap < 0 || hap > count || get_pos(hap)) return false;
                set_pos(hap, uint32_t(position));
                ++act_total;
            }
            active_count_ = act_total;
            std::memset(count_zero_, 0, sizeof(count_zero_));
            std::memset(count_two_, 0, sizeof(count_two_));

            if (!short18_findhap_ordered_scan::bulk19()) {
                for (int position=1; position<=count; ++position) {
                    const int hap = order[position];
                    if (!hap) continue;
                    active_[size_t(position - 1) / 64] |= uint64_t(1) << ((position - 1) % 64);
                    change_signature(position, {}, entries_.get(hap));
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
                    const auto sig = entries_.get(hap);
                    cz0[c] = sig.z0;
                    ct0[c] = sig.t0;
                    if (wide_loci_) { cz1[c] = sig.z1; ct1[c] = sig.t1; }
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
                if (wide_loci_) {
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
            count_ = count;
            if (track_frequencies_) rebuild_minima_all();
            return true;
        }

        const bool need_realloc = (count > capacity_) || (need_wide_pos && !wide_pos_) || enable_minima;
        if (need_realloc) {
            int new_cap = capacity_;
            while (new_cap < count) new_cap *= 2;
            const bool new_wide_pos = wide_pos_ || need_wide_pos;
            size_t off_a = 0, off_p = 0, off_m = 0;
            const size_t raw = compute_layout(width_, size_t(new_cap), new_wide_pos, track_frequencies_,
                                              off_a, off_p, off_m);
            short18_lm_lookup_storage::Slab next_slab;
            next_slab.allocate(raw);

            const size_t old_words = size_t(capacity_) / 64;
            std::memcpy(next_slab.data, planes_, 2 * size_t(width_) * old_words * sizeof(uint64_t));
            std::memcpy(next_slab.data + off_a, active_, old_words * sizeof(uint64_t));
            if (new_wide_pos == wide_pos_) {
                const size_t pos_elem = wide_pos_ ? sizeof(uint32_t) : sizeof(uint16_t);
                std::memcpy(next_slab.data + off_p, positions_, (size_t(count_) + 1) * pos_elem);
            } else {
                const auto* old_p16 = static_cast<const uint16_t*>(positions_);
                auto* new_p32 = reinterpret_cast<uint32_t*>(next_slab.data + off_p);
                for (int h = 1; h <= count_; ++h) new_p32[h] = uint32_t(old_p16[h]);
            }
            slab_ = std::move(next_slab);
            capacity_ = new_cap;
            wide_pos_ = new_wide_pos;
            bind_slab(slab_, size_t(capacity_), wide_pos_, track_frequencies_);
        }

        if (count == count_) {
            if (need_realloc && track_frequencies_) rebuild_minima_all();
            return true;
        }

        exact_scan_.invalidate();
        for (int position = count_ + 1; position <= count; ++position) {
            const int hap = order[position];
            if (!hap) continue;
            if (hap < 0 || hap > count || get_pos(hap)) return false;
            set_pos(hap, uint32_t(position));
            ++active_count_;
            active_[size_t(position - 1) / 64] |= uint64_t(1) << ((position - 1) % 64);
            change_signature(position, {}, entries_.get(hap));
            if (!need_realloc && track_frequencies_) update_minimum(position);
        }
        count_ = count;
        if (need_realloc && track_frequencies_) rebuild_minima_all();
        return true;
    }

    void refresh_exact(int hap,
                       const short18_findhap_ordered_scan::Bits128& old_sig,
                       const short18_findhap_ordered_scan::Bits128& new_sig) {
        if (hap <= count_) {
            const uint32_t pos = get_pos(hap);
            if (pos) change_signature(int(pos), old_sig, new_sig);
        }
    }

    void refresh(int hap, uint64_t old_zero, uint64_t old_two) {
        if (hap <= count_) {
            const uint32_t pos = get_pos(hap);
            if (pos) change_signature(int(pos), {old_zero, old_two, 0, 0}, entries_.get(hap));
        }
    }

    void apply_fill(int hap, uint64_t mz0, uint64_t mt0, uint64_t mz1, uint64_t mt1) {
        if (hap > count_) return;
        const uint32_t position = get_pos(hap);
        if (!position) return;
        exact_scan_.invalidate();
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
        if (wide_loci_) {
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

    void changed_positions_exact(int first, int second, short18_findhap_ordered_scan::EntryView) {
        if (first == second) {
            if (first > 0 && first <= count_) update_minimum(first);
            return;
        }
        if (!findhap_ordered_scan::prepare_swap(first, second, order_, count_, capacity_, active_))
            return;
        const int h_now_first = (first > 0 && first <= count_) ? order_[first] : 0;
        const int h_now_second = (second > 0 && second <= count_) ? order_[second] : 0;
        if (first > 0 && first <= count_ && second > 0 && second <= count_ &&
            h_now_first > 0 && h_now_first <= count_ &&
            h_now_second > 0 && h_now_second <= count_) {
            if (get_pos(h_now_first) == uint32_t(first) &&
                get_pos(h_now_second) == uint32_t(second)) {
                update_minimum(first);
                update_minimum(second);
                return;
            }
            if (get_pos(h_now_first) == uint32_t(second) &&
                get_pos(h_now_second) == uint32_t(first)) {
                set_pos(h_now_first, uint32_t(first));
                set_pos(h_now_second, uint32_t(second));
                swap_active_planes(first, second, entries_.get(h_now_second), entries_.get(h_now_first));
                update_minimum(first);
                update_minimum(second);
                return;
            }
        }
        const auto old_first = (h_now_second > 0 && h_now_second <= count_) ? entries_.get(h_now_second)
                                                                            : short18_findhap_ordered_scan::Bits128{};
        const auto old_second = (h_now_first > 0 && h_now_first <= count_) ? entries_.get(h_now_first)
                                                                           : short18_findhap_ordered_scan::Bits128{};
        if (first > 0 && first <= count_) {
            if (h_now_first > 0 && h_now_first <= count_) {
                set_pos(h_now_first, uint32_t(first));
                active_[size_t(first - 1) / 64] |= uint64_t(1) << ((first - 1) % 64);
                change_signature(first, old_first, old_second);
            } else {
                active_[size_t(first - 1) / 64] &= ~(uint64_t(1) << ((first - 1) % 64));
                change_signature(first, old_first, {});
            }
            update_minimum(first);
        }
        if (second > 0 && second <= count_) {
            if (h_now_second > 0 && h_now_second <= count_) {
                set_pos(h_now_second, uint32_t(second));
                active_[size_t(second - 1) / 64] |= uint64_t(1) << ((second - 1) % 64);
                change_signature(second, old_second, old_first);
            } else {
                active_[size_t(second - 1) / 64] &= ~(uint64_t(1) << ((second - 1) % 64));
                change_signature(second, old_second, {});
            }
            update_minimum(second);
        }
    }

    template<class Entries>
    void changed_positions(int first, int second, const Entries&) {
        changed_positions_exact(first, second, entries_);
    }

    void frequency_changed(int hap) {
        if (hap <= count_) {
            const uint32_t pos = get_pos(hap);
            if (pos) update_minimum(int(pos));
        }
    }

    int count() const { return count_; }

    int next_accepted(int first, int last,
                      uint64_t q0_0, uint64_t q2_0, uint64_t q0_1, uint64_t q2_1,
                      int check, int max_conflicts, float errate,
                      short18_findhap_ordered_scan::Bits128& out_hap) const {
        if (first > last) return last + 1;
        const uint64_t qk0 = q0_0 | q2_0, qk1 = q0_1 | q2_1;

        auto accept_slot = [&](int pos, bool conflict_prechecked) -> bool {
            const int hap = order_[pos];
            if (!hap) return false;
            const auto h = entries_.get(hap);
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
            if (accept_slot(p, false)) return p;
        }
        int cur = prefix_end + 1;
        if (cur > last) return last + 1;

        if (check == 1 && max_conflicts == 0) {
            const int pos = exact_scan_.next_single_locus(cur, last, size_t(width_),
                active_, planes_, count_zero_, count_two_, q0_0, q2_0, q0_1, q2_1);
            if (pos <= last) out_hap = entries_.get(order_[pos]);
            return pos;
        }

        while (cur <= last) {
            const int pos = exact_scan_.next(cur, last, size_t(width_), active_count_,
                active_, planes_, count_zero_, count_two_,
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
            const auto value = entries_.get(order_[first]);
            if (!((query_zero & value.t0) | (query_two & value.z0))) return first;
        }
        return exact_scan_.next(first, last, size_t(width_), active_count_,
                                active_, planes_, count_zero_, count_two_,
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
        if (!minima_) return;
        const int spine = capacity_ >> (32 - __builtin_clz(unsigned(last - 1)));
        if (wide_pos_) {
            const auto* min_arr = static_cast<const uint32_t*>(minima_);
            const uint32_t spos = min_arr[spine];
            if (spos >= uint32_t(first) && spos <= uint32_t(last)) {
                const int sfreq = frequencies_[order_[spos] - 1];
                if (sfreq < frequency) { frequency = sfreq; position = int(spos); }
                return;
            }
            uint32_t best = 0;
            for (int left = capacity_ + first - 1, right = capacity_ + last;
                 left < right; left /= 2, right /= 2) {
                if (left & 1) best = winner(best, min_arr[left++]);
                if (right & 1) best = winner(best, min_arr[--right]);
            }
            if (best && frequencies_[order_[best] - 1] < frequency) {
                frequency = frequencies_[order_[best] - 1];
                position = int(best);
            }
        } else {
            const auto* min_arr = static_cast<const uint16_t*>(minima_);
            const uint16_t spos = min_arr[spine];
            if (spos >= uint16_t(first) && spos <= uint16_t(last)) {
                const int sfreq = frequencies_[order_[spos] - 1];
                if (sfreq < frequency) { frequency = sfreq; position = int(spos); }
                return;
            }
            uint16_t best = 0;
            for (int left = capacity_ + first - 1, right = capacity_ + last;
                 left < right; left /= 2, right /= 2) {
                if (left & 1) best = winner(best, min_arr[left++]);
                if (right & 1) best = winner(best, min_arr[--right]);
            }
            if (best && frequencies_[order_[best] - 1] < frequency) {
                frequency = frequencies_[order_[best] - 1];
                position = int(best);
            }
        }
    }
};
