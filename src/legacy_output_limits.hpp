#pragma once

#include <cstdio>
#include <stdexcept>

namespace turbohap_output {

constexpr int crossover_id_limit = 999999999;
constexpr int crossover_segment_limit = 9999999;

[[noreturn, gnu::cold]] inline void unrepresentable_field(
    const char* file, const char* field, int value, int minimum, int maximum) {
    char message[180];
    std::snprintf(message, sizeof(message), "%s %s %d is outside its legacy field range [%d, %d]",
                  file, field, value, minimum, maximum);
    throw std::runtime_error(message);
}

inline void require_field(const char* file, const char* field, int value, int minimum, int maximum) {
    if (value < minimum || value > maximum)
        unrepresentable_field(file, field, value, minimum, maximum);
}

inline void require_library_geometry(int chromosome, int step, int segment, int start, int length) {
    require_field("hap.list", "chromosome", chromosome, 1, 999);
    require_field("hap.list", "step", step, 1, 999);
    require_field("hap.list", "segment", segment, 1, 9999999);
    require_field("hap.list", "marker start", start, 1, 99999999);
    require_field("hap.list", "segment length", length, 1, 999999);
}

inline void require_assignment_geometry(int step, int segments) {
    // One column must stay blank before each of these adjacent integers so the
    // same row can be read as input by the whitespace-delimited prior reader.
    require_field("hap.found/fort.26", "step", step, 1, 99);
    require_field("hap.found/fort.26", "segment count", segments, 1, 99999);
}

inline int assignment_header(char* text, int id, int parent, int step, int segments) {
    require_field("hap.found/fort.26", "animal ID", id, -999999999, 2147483647);
    require_field("hap.found/fort.26", "parent", parent, 1, 2);
    require_assignment_geometry(step, segments);
    const int bytes = std::snprintf(text, 25, "%10d%2d%3d%6d   ", id, parent, step, segments);
    if (bytes != 24) throw std::runtime_error("hap.found/fort.26 header must occupy 24 bytes");
    return bytes;
}

inline void require_crossover_fields(int animal, int parent, int segment,
                                     int first, int last, int hap, int first_parent, int second_parent) {
    require_field("cross.overs", "animal ID", animal, -99999999, crossover_id_limit);
    require_field("cross.overs", "parent ID", parent, -99999999, crossover_id_limit);
    require_field("cross.overs", "segment", segment, 1, crossover_segment_limit);
    require_field("cross.overs", "first marker", first, 0, crossover_segment_limit);
    require_field("cross.overs", "last marker", last, 0, crossover_segment_limit);
    require_field("cross.overs", "haplotype", hap, 0, crossover_segment_limit);
    require_field("cross.overs", "first parental haplotype", first_parent, 0, crossover_segment_limit);
    require_field("cross.overs", "second parental haplotype", second_parent, 0, crossover_segment_limit);
}

} // namespace turbohap_output
