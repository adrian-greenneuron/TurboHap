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
class BlockRecords {
    static constexpr size_t block_size = 64 * 1024;
    FILE* file_;
    void (*fail_)(const char*);
    std::unique_ptr<char[]> block_;
    size_t pos_ = 0, size_ = 0;
    bool nul_in_block_ = false;
    std::string split_, reconstructed_;
    bool pinning_ = false;
    std::vector<std::unique_ptr<char[]>> pinned_, spare_;
    std::deque<std::string> split_rows_;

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
    BlockRecords(FILE* file, void (*fail)(const char*)) : file_(file), fail_(fail) {}
    void begin_window() {
        for (auto& block : pinned_) spare_.push_back(std::move(block));
        pinned_.clear();
        split_rows_.clear();
        pinning_ = true;
    }
    bool next_pinned(std::string_view& row) {
        if (!next(row)) return false;
        if (row.data() == split_.data() || row.data() == reconstructed_.data()) {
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
    }
    // The view remains valid until the next read or rewind on this stream.
    bool next(std::string_view& row) {
        reconstructed_.clear();
        bool possible_nul;
        while (physical(row, possible_nul)) {
            if (!possible_nul || row.find('\0') == row.npos) {
                if (reconstructed_.empty()) return true;
                reconstructed_.append(row);
                row = reconstructed_;
                return true;
            }
            // Preserve the former fgets(4096) + append(C-string) behaviour
            // even in a malformed file. The common pathway never copies a line.
            constexpr size_t chunk = 4095;
            for (size_t i = 0; i < row.size(); i += chunk) {
                const auto part = row.substr(i, chunk);
                reconstructed_.append(part.substr(0, part.find('\0')));
            }
            if (!reconstructed_.empty() && reconstructed_.back() == '\n') {
                row = reconstructed_;
                return true;
            }
        }
        row = reconstructed_;
        return !row.empty();
    }
    bool next(std::string& owned) {
        std::string_view row;
        if (!next(row)) { owned.clear(); return false; }
        owned.assign(row);
        return true;
    }
};
}
