#pragma once

#include "inheritance_codes.hpp"
#include "integer_output.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>

namespace turbohap_output {

inline constexpr size_t inheritance_batch_bytes = 4 * 1024 * 1024;

// Write eligible animals in the caller's output order. Within a small tile,
// visit each segment once and expand both parents from the same stored pair.
template<class Pair>
void write_ordered_inheritance(FILE* output, const std::vector<int>& eligible,
        const int* ids, const Pair* states, int animals, int first_chromosome,
        int last_chromosome, const int* starts, const int* stops, int threads) {
    if (eligible.empty()) return;
    struct Chromosome {
        int first, count;
        std::array<std::array<char,20>,2> suffix;
        size_t suffix_bytes;
    };
    std::vector<Chromosome> chromosomes;
    size_t fixed_bytes = 0;
    for (int c = first_chromosome; c <= last_chromosome; ++c) {
        Chromosome chr{starts[c-1], std::max(0, stops[c-1] - starts[c-1] + 1), {}, 0};
        for (int parent = 0; parent < 2; ++parent) {
            char* const begin = chr.suffix[parent].data();
            char* end = append_integer(begin, c, 4);
            end = append_integer(end, parent + 1, 2);
            *end++ = ' ';
            *end++ = ' ';
            chr.suffix_bytes = static_cast<size_t>(end - begin);
        }
        fixed_bytes += 2 * (chr.suffix_bytes + 2 * size_t(chr.count) + 1);
        chromosomes.push_back(chr);
    }
    const size_t record_count = 2 * chromosomes.size();
    const size_t max_row_bytes = fixed_bytes + record_count * 11;
    const size_t capacity = std::min(eligible.size(), inheritance_batch_bytes / max_row_bytes);
    if (!capacity) throw std::logic_error("inheritance row exceeded batch limit");
    std::unique_ptr<char[]> bytes(new char[capacity * max_row_bytes]);
    struct Row { int animal; size_t offset, id_bytes; char id[12]; };
    std::vector<Row> rows(capacity);
    constexpr int tile_size = 8;
    for (size_t first = 0; first < eligible.size(); first += capacity) {
        const int count = static_cast<int>(std::min(capacity, eligible.size() - first));
        size_t used = 0;
        for (int row = 0; row < count; ++row) {
            Row& r = rows[row];
            r.animal = eligible[first + row];
            r.offset = used;
            r.id_bytes = static_cast<size_t>(append_integer(r.id, ids[r.animal], 10) - r.id);
            used += fixed_bytes + record_count * r.id_bytes;
        }
        #pragma omp parallel for schedule(static) num_threads(threads)
        for (int tile = 0; tile < count; tile += tile_size) {
            const int width = std::min(tile_size, count - tile);
            char* next[tile_size];
            int animals_in_tile[tile_size];
            for (int j = 0; j < width; ++j) {
                next[j] = bytes.get() + rows[tile+j].offset;
                animals_in_tile[j] = rows[tile+j].animal - 1;
            }
            for (const auto& chr : chromosomes) {
                char* fields[2][tile_size];
                for (int j = 0; j < width; ++j) {
                    const Row& record = rows[tile+j];
                    char* cursor = next[j];
                    for (int parent = 0; parent < 2; ++parent) {
                        std::memcpy(cursor, record.id, record.id_bytes);
                        cursor += record.id_bytes;
                        std::memcpy(cursor, chr.suffix[parent].data(), chr.suffix_bytes);
                        cursor += chr.suffix_bytes;
                        fields[parent][j] = cursor;
                        cursor += 2 * size_t(chr.count);
                        *cursor++ = '\n';
                    }
                    next[j] = cursor;
                }
                for (int k = 0; k < chr.count; ++k) {
                    const Pair* column = states + size_t(chr.first + k - 1) * animals;
                    for (int j = 0; j < width; ++j) {
                        const Pair pair = column[animals_in_tile[j]];
                        std::memcpy(fields[0][j] + 2*k, findhap::inheritance::definition(pair.get(0)).text, 2);
                        std::memcpy(fields[1][j] + 2*k, findhap::inheritance::definition(pair.get(1)).text, 2);
                    }
                }
            }
        }
        if (std::fwrite(bytes.get(), 1, used, output) != used)
            throw std::runtime_error("cannot write hap.inherit batch");
    }
}

} // namespace turbohap_output
