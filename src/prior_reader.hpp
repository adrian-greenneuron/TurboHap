#pragma once

#include <charconv>
#include <cstdint>
#include <string_view>

namespace findhap_prior_reader {

// The two public writers right-align integer fields with spaces. The caller
// retains its general stream parser for other, previously accepted spellings.
inline bool fixed_integer(std::string_view field, int& result) {
    const auto start = field.find_first_not_of(' ');
    if (start == field.npos) return false;
    const char* end = field.data() + field.size();
    const auto parsed = std::from_chars(field.data() + start, end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

// F10.5 represents a scaled integer exactly before a single floating-point
// division. Preserve the original double and subsequent nprior multiplication.
inline bool fixed_percentage(std::string_view field, double& result) {
    const auto start = field.find_first_not_of(' ');
    if (start == field.npos) return false;
    field.remove_prefix(start);
    if (field.size() < 7 || field.size() > 10 || field[field.size() - 6] != '.') return false;
    const size_t dot = field.size() - 6;
    uint32_t scaled = 0;
    for (size_t i = 0; i < field.size(); ++i) {
        if (i == dot) continue;
        const unsigned digit = static_cast<unsigned>(field[i] - '0');
        if (digit > 9) return false;
        scaled = 10 * scaled + digit;
    }
    result = static_cast<double>(scaled) / 100000.0;
    return true;
}

// Extract the same signed decimal tokens as a classic-locale integer stream.
// The caller checks the domain of each field and can stop at the step sentinel.
class AssignmentReader {
public:
    explicit AssignmentReader(std::string_view row) : cursor_(row.data()), end_(row.data() + row.size()) {}

    const char* position() const { return cursor_; }

    bool finished() const {
        const char* next = cursor_;
        while (next != end_ && (*next == ' ' || (*next >= '\t' && *next <= '\r'))) ++next;
        return next == end_;
    }

    bool next(int& value) {
        while (cursor_ != end_ && (*cursor_ == ' ' || (*cursor_ >= '\t' && *cursor_ <= '\r'))) ++cursor_;
        if (cursor_ == end_) return false;
        if (*cursor_ == '+') {
            ++cursor_;
            if (cursor_ == end_ || *cursor_ < '0' || *cursor_ > '9') return false;
        }
        const auto parsed = std::from_chars(cursor_, end_, value);
        if (parsed.ec != std::errc{}) return false;
        cursor_ = parsed.ptr;
        return true;
    }

private:
    const char* cursor_;
    const char* end_;
};

} // namespace findhap_prior_reader
