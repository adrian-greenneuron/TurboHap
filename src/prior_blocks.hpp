#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#include <deque>
#include <string>
#include <string_view>

namespace prior_hot {
struct RecordValidator {
    virtual ~RecordValidator() = default;
    virtual void row(std::string_view text, size_t line) = 0;
    virtual void end(size_t line) = 0;
};

class BlockRecords {
    static constexpr size_t block_size = 64 * 1024;
    FILE* file_;
    void (*fail_)(const char*);
    const char* name_;
    size_t line_ = 0;
    std::unique_ptr<char[]> block_;
    size_t pos_ = 0, size_ = 0;
    bool nul_in_block_ = false;
    std::string split_;
    bool pinning_ = false;
    std::vector<std::unique_ptr<char[]>> pinned_, spare_;
    std::deque<std::string> split_rows_;
    RecordValidator* validator_ = nullptr;
    bool validated_end_ = false;

    bool physical(std::string_view& line, bool& possible_nul) {
        split_.clear();
        possible_nul = false;
        for (;;) {
            if (pos_ == size_) {
                if (pinning_ && block_) {
                    pinned_.push_back(std::move(block_));
                    if (!spare_.empty()) { block_ = std::move(spare_.back()); spare_.pop_back(); }
                }
                if (!block_) block_.reset(new char[block_size]);
                size_ = std::fread(block_.get(), 1, block_size, file_);
                pos_ = 0;
                if (size_ == 0) {
                    if (std::ferror(file_)) fail_("cannot read prior file");
                    line = split_;
                    return !line.empty();
                }
                nul_in_block_ = std::memchr(block_.get(), 0, size_) != nullptr;
            }
            const char* start = block_.get() + pos_;
            const char* lf = static_cast<const char*>(std::memchr(start, '\n', size_ - pos_));
            const size_t n = lf ? size_t(lf - start) + 1 : size_ - pos_;
            pos_ += n;
            possible_nul |= nul_in_block_;
            if (lf && split_.empty()) {
                line = {start, n};
                return true;
            }
            split_.append(start, n);
            if (lf) {
                line = split_;
                return true;
            }
        }
    }

public:
    BlockRecords(FILE* file, void (*fail)(const char*), const char* name)
        : file_(file), fail_(fail), name_(name) {}
    void set_validator(RecordValidator& validator) {
        validator_ = &validator;
        validated_end_ = false;
    }
    void begin_window() {
        for (auto& block : pinned_) spare_.push_back(std::move(block));
        pinned_.clear();
        split_rows_.clear();
        pinning_ = true;
    }
    bool next_pinned(std::string_view& row) {
        if (!next(row)) return false;
        if (row.data() == split_.data()) {
            split_rows_.emplace_back(row);
            row = split_rows_.back();
        }
        return true;
    }
    void finish_windows() {
        pinning_ = false;
        pinned_.clear(); spare_.clear(); split_rows_.clear();
    }
    void rewind_stream() {
        std::rewind(file_);
        pos_ = size_ = 0;
        line_ = 0;
        validated_end_ = false;
    }
    // The view remains valid until the next read or rewind on this stream.
    bool next(std::string_view& row) {
        bool possible_nul;
        if (!physical(row, possible_nul)) {
            if (validator_ && !validated_end_) {
                validated_end_ = true;
                validator_->end(line_);
            }
            return false;
        }
        ++line_;
        if (possible_nul && row.find('\0') != row.npos) {
            const std::string message = std::string(name_) + " line " + std::to_string(line_) +
                ": embedded NUL byte";
            fail_(message.c_str());
        }
        if (validator_) validator_->row(row, line_);
        return true;
    }
    bool next(std::string& owned) {
        std::string_view row;
        if (!next(row)) { owned.clear(); return false; }
        owned.assign(row);
        return true;
    }
};
}
