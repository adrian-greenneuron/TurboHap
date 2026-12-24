// TurboHap — C++17 haplotype phasing and genotype imputation
//
// Haplotyping and imputation with dense SNP markers
// Version 3: Can use prior haplotypes to impute only new genotypes,
//            Combines population and pedigree matching in 1 loop,
//            Uses multiple haplotype segment lengths
//
// Original Fortran program written by Paul VanRaden 2009
// Animal Improvement Programs Lab, USDA
// Compatible with the original findhap v3 result-file formats and decisions.
//
// Build from the project root: cmake -S . -B build && cmake --build build -j2
// Standalone engine: [threads] (extra arguments ignored as in findhapV3).
// The default build adds launcher.cpp for standard / --low-memory selection.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cinttypes>
#include <cmath>
#include <cfenv>
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <exception>
#include <stdexcept>
#include <limits>
#include <memory>
#include <filesystem>
#include <string>
#include <sstream>
#include <type_traits>
#include <utility>
#include <vector>
#include <fstream>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "options_reader.hpp"
#include "pedigree_reader.hpp"
#include "prior_reader.hpp"
#include "prior_blocks.hpp"
#ifdef FINDHAP_LOW_MEMORY
#include "prior_id24.hpp"
#endif
#include "next_step_read_ahead.hpp"
#include "prior_digits.hpp"
#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif
static inline void advise_sparse_library_pages(void* data, size_t bytes) {
#if defined(__linux__) && defined(MADV_NOHUGEPAGE)
    const long page_bytes = sysconf(_SC_PAGESIZE);
    if (page_bytes <= 0 || bytes < 4u * (1u << 20)) return;
    const auto start = reinterpret_cast<uintptr_t>(data);
    const size_t skip = (size_t(page_bytes) - start % size_t(page_bytes)) % size_t(page_bytes);
    const size_t length = (bytes - skip) / size_t(page_bytes) * size_t(page_bytes);
    if (length) (void)madvise(reinterpret_cast<void*>(start + skip), length, MADV_NOHUGEPAGE);
#endif
}
static inline void advise_dense_prior_pages(void* ptr, size_t bytes) {
#if defined(__linux__) && defined(MADV_HUGEPAGE)
    const long p = sysconf(_SC_PAGESIZE);
    if (p <= 0 || bytes < 4*(1u<<20)) return;
    const auto base = reinterpret_cast<uintptr_t>(ptr);
    const size_t skip = (size_t(p) - base % size_t(p)) % size_t(p);
    const size_t length = (bytes-skip)/size_t(p)*size_t(p);
    if (length) (void)madvise(reinterpret_cast<void*>(base+skip),length,MADV_HUGEPAGE);
#endif
}
#include "progeny_x.hpp"
#include "thread_request.hpp"
#include "macos_policy.hpp"
#ifndef FINDHAP_ROW_SCHEDULE
#define FINDHAP_ROW_SCHEDULE static
#endif
#include "phase_buffer.hpp"
#include "workspace_capacity.hpp"
#include "genotype_workspace.hpp"
#include "genotype_cache.hpp"
#include "genotype_text.hpp"
#include "ancestor_quality_filter.hpp"
#include "processing_scope.hpp"
#include "chromosome_output_writer.hpp"
#include "input_validation.hpp"
#include "map_validation.hpp"
#ifdef FINDHAP_LOW_MEMORY_PLUS
#include "external_genotype_cache.hpp"
#include "bounded_genotype_workspace.hpp"
using ActiveGenotypeCache = ExternalGenotypeCache;
#else
using ActiveGenotypeCache = GenotypeCache;
#endif
#include "selector.hpp"
#include "candidate_index.hpp"
#if TURBOHAP_NATIVE_MILAN && defined(FINDHAP_LOW_MEMORY)
#include "row_histogram_milan.hpp"
#endif
#ifndef FINDHAP_PACKED_INHERITANCE
#define FINDHAP_PACKED_INHERITANCE 1
#endif
// LM can retain the typed assignments through expansion. Standard's
// measured compact snapshot and explicit split-snapshot overrides stay intact.
#if defined(FINDHAP_LOW_MEMORY) && !FINDHAP_SPLIT_TYPED_SNAPSHOT
#define FINDHAP_LM_IN_PLACE_ASSIGNMENTS 1
#else
#define FINDHAP_LM_IN_PLACE_ASSIGNMENTS 0
#endif
#ifndef FINDHAP_INDEX_MIN_LENGTH
#define FINDHAP_INDEX_MIN_LENGTH 16
#endif
#ifndef FINDHAP_POP_INDEX_HAPS
#define FINDHAP_POP_INDEX_HAPS 64
#endif
#ifndef FINDHAP_POP_INDEX_LENGTH
#define FINDHAP_POP_INDEX_LENGTH FINDHAP_INDEX_MIN_LENGTH
#endif
#if FINDHAP_PEDIGREE_PLACEMENT
#include "pedigree_placement.hpp"
#endif
#include "report_events.hpp"
#include "integer_output.hpp"
#include "library_output.hpp"
#include "legacy_output_limits.hpp"
#include "output_streams.hpp"
#ifndef FINDHAP_INHERIT_RECORD_OUTPUT
#define FINDHAP_INHERIT_RECORD_OUTPUT 0
#endif
#ifndef FINDHAP_OUTPUT_BATCH_WRITE
#define FINDHAP_OUTPUT_BATCH_WRITE 0
#endif
#ifndef FINDHAP_ASYNC_DENSE_OUTPUT
#if (defined(__linux__) && defined(FINDHAP_NATIVE_GB10) && defined(__ARM_NEON)) || TURBOHAP_NATIVE_INTEL_WORKLOAD_PROFILE || TURBOHAP_NATIVE_CASCADE_LAKE || TURBOHAP_NATIVE_AMD_WORKLOAD_PROFILE || TURBOHAP_NATIVE_MILAN
#define FINDHAP_ASYNC_DENSE_OUTPUT 1
#else
#define FINDHAP_ASYNC_DENSE_OUTPUT 0
#endif
#endif
#if FINDHAP_ASYNC_DENSE_OUTPUT
#include "dense_output_writer.hpp"
#endif
#include "pedigree_conflict.hpp"
#include "inheritance_codes.hpp"
#include "ordered_inheritance_output.hpp"
#if FINDHAP_POP_CONFLICT_BACKEND
#include "conflict_scan.hpp"
#endif
#if FINDHAP_PEDIGREE_VECTOR_BASE
#include "pedigree_frequency.hpp"
#endif
#if FINDHAP_POP_VECTOR_SEGMENT || FINDHAP_POP_FINAL_SCAN_NEON || FINDHAP_POP_FINAL_SCAN_X86
#include "population_segment.hpp"
#endif
#include "pedigree_rematch.hpp"
#include "ordered_crossovers.hpp"
#include "prior_sparse_crossovers.hpp"
#include "crossover_output.hpp"
#include "haplotype_initialization.hpp"
#include "haplotype_metadata.hpp"
#if FINDHAP_LIBRARY_METADATA
#include "haplotype_output_order.hpp"
#endif
#if FINDHAP_PEDIGREE_MASK_BACKEND >= 0
#include "pedigree_crossovers.hpp"
#endif
#include <omp.h>
#ifdef __ARM_NEON
#  include <arm_neon.h>
#endif

// The unified executable links two separately optimized engines. Keep their
// entry points and internal types distinct.
#ifndef FINDHAP_ENTRY_POINT
#define FINDHAP_ENTRY_POINT main
#endif
#ifdef FINDHAP_ENGINE_NAMESPACE
namespace FINDHAP_ENGINE_NAMESPACE {
#endif

using turbohap_reporting::legacy_printf;
using turbohap_reporting::status_printf;

// ============================================================================
// Index macros for column-major arrays with Fortran index bounds
//
// Fortran column-major: A(i,j) with dims (dim1, dim2) → offset = (j-1)*dim1 + (i-1)
// Flat storage keeps the first index contiguous for loops over that index:
// flat[(j-1)*dim1 + (i-1)]. Each macro accounts for its array's index bounds.
//
// For 3D: A(i,j,k) with dims (d1,d2,d3) → flat[((k-1)*d2 + (j-1))*d1 + (i-1)]
// ============================================================================

// 2D access: Fortran A(i,j) with dimensions (d1, d2)
#define IDX2(i, j, d1) (((size_t)(j)-1) * (size_t)(d1) + ((size_t)(i)-1))

// 2D access for Fortran arrays with 0-based second dimension: A(i, 0:dim2)
// chiplist(loci, 0:chips+1): chip index j is 0-based
#define CHIPIDX(i, j, d1) ((size_t)(j) * (size_t)(d1) + ((size_t)(i)-1))

// 2D access for Fortran order(0:maxhap, maxseg): first dim 0-based, second dim 1-based
#define ORDIDX(i, seg, d1) (((size_t)(seg)-1) * (size_t)(d1) + (size_t)(i))

// 3D access: Fortran A(i,j,k) with dimensions (d1, d2, d3)
#define IDX3(i, j, k, d1, d2) ((((size_t)(k)-1) * (size_t)(d2) + ((size_t)(j)-1)) * (size_t)(d1) + ((size_t)(i)-1))

// ============================================================================
// keephap/patmat — original seg-first layout matching Fortran column-major
//
// keephap layout: IDX3(pnt, i, seg, 2, maxped)
//   = ((seg-1)*maxped + (i-1))*2 + (pnt-1)
//   Matches Fortran: keephap(pnt, i, seg) with dims (2, maxped, maxseg)
//
// KHIDX(pnt, i, seg, mped) — index into keephap[2 * mped * maxseg]
// PMIDX(i, seg, mped)      — index of the animal's two inheritance codes
// ============================================================================
#define KHIDX(pnt, i, seg, mped) \
    (((size_t)(seg)-1)*(size_t)(mped)*2 + ((size_t)(i)-1)*2 + ((size_t)(pnt)-1))
#define PMIDX(i, seg, mped) \
    (((size_t)(seg)-1)*(size_t)(mped) + ((size_t)(i)-1))

// ============================================================================
// Buffered input and output
// ============================================================================

[[noreturn, gnu::cold, gnu::noinline]] static void input_error(const char* message) {
    throw std::runtime_error(message);
}

static int report_input_error(const char* message) {
    fprintf(stderr, "Input error: %s\n", message);
    return 2;
}

struct HaplotypeCapacityError {
    int limit;
    int segment;
};

[[noreturn, gnu::cold, gnu::noinline]] static void haplotype_capacity_error(int limit, int segment) {
    throw HaplotypeCapacityError{limit, segment};
}

// Catch on the worker that raised the exception. Only rethrow on the caller
// once the team has passed all its worksharing barriers.
class WorkerFailure {
    std::atomic<bool> failed_{false};
    std::exception_ptr error_;

public:
    bool failed() const noexcept { return failed_.load(std::memory_order_relaxed); }

    [[gnu::cold, gnu::noinline]] void capture() noexcept {
        #pragma omp critical(findhap_worker_failure)
        {
            if (!error_) error_ = std::current_exception();
            failed_.store(true, std::memory_order_relaxed);
        }
    }

    void rethrow(const char* phase) const {
        if (!error_) return;
        try {
            std::rethrow_exception(error_);
        } catch (const HaplotypeCapacityError&) {
            throw;
        } catch (...) {
            fprintf(stderr, "TurboHap worker failed during %s\n", phase);
            throw;
        }
    }
};

[[noreturn, gnu::cold, gnu::noinline]] static void duplicate_genotype(int animal, int first_line, int line) {
    char message[200];
    std::snprintf(message, sizeof(message),
                  "genotypes.txt line %d, column 1: duplicate genotype record for animal %d "
                  "(first record at line %d). Keep one record per pedigree animal.",
                  line, animal, first_line);
    input_error(message);
}

static size_t worker_stride(int length) {
#if FINDHAP_PAD_SCRATCH
    // At least one whole M4 cache line between independently written slices,
    // including when malloc's base is aligned to fewer than 128 bytes.
    return (size_t(length) + 255) / 128 * 128;
#else
    return size_t(length);
#endif
}
static void configure_io_buffer(FILE* file) {
#if FINDHAP_IO_BUFFER_BYTES > 0
    if (file && setvbuf(file, nullptr, _IOFBF, FINDHAP_IO_BUFFER_BYTES) != 0)
        input_error("cannot configure I/O buffer");
#endif
}

static constexpr char ancestor_filter_filename[] = "ancestor_filter.tsv";

// The optional event stream is opened at startup, before result files exist.
// Resolve existing parent-directory links so paths such as ./hap.Xseg and an
// absolute path to the same result cannot create a second writer for it.
static void reject_event_result_collision() {
    const char* event_path = std::getenv("TURBOHAP_REPORT_EVENTS");
    if (!event_path || !*event_path) return;
    std::error_code error;
    const auto event = std::filesystem::weakly_canonical(
        std::filesystem::absolute(event_path), error);
    if (error) return; // The optional event open reports an unusable path.
    constexpr std::array<const char*, 14> results = {
        "hap.Xseg", "do_not_distrib", "hap.filled", "hap.list", "hap.found",
        "cross.overs", "hap.inherit", "allele.frequency", "haplotypes.txt",
        "genotypes.filled", "ancestor_filter.tsv", "fort.26",
        "cpp_diag.txt", "cpp_keephap.txt"
    };
    for (size_t i = 0; i < results.size(); ++i) {
        // Chromosome results are written under a new staging directory, so
        // their ordinary names in the working directory do not collide.
        if (findhap::processing::by_chromosome && i < 10) continue;
        const char* name = results[i];
        std::error_code result_error;
        const auto result = std::filesystem::weakly_canonical(
            std::filesystem::absolute(name), result_error);
        if (!result_error && event == result)
            input_error("TURBOHAP_REPORT_EVENTS must not name a TurboHap result file");
    }
}

using FileHandle = std::unique_ptr<FILE, decltype(&fclose)>;

// Fortran OPEN without STATUS='REPLACE' preserves an existing file if no
// records are written. Otherwise CLOSE truncates it after the last record.
class RunOutputs {
    struct File {
        FILE* stream;
        std::string path;
        std::string staged;
        bool existed = false;
        off_t written = 0;
    };
    std::vector<File> files_;
    const turbohap_reporting::Events* events_;
    bool transactional_ = false;
    std::filesystem::path staging_;

    static bool same_file(const struct stat& left, const struct stat& right) noexcept {
        return left.st_dev == right.st_dev && left.st_ino == right.st_ino;
    }

    void reject_alias(const std::string& path, int fd) const {
        struct stat target{};
        if (fstat(fd, &target) != 0) fail("inspect", path.c_str());
        constexpr std::array<const char*, 7> inputs = {
            "findhap.options", "pedigree.file", "genotypes.txt", "chromosome.data",
            "hap.listpriors", "hap.foundpriors", "hap.Xseg"
        };
        for (const char* name : inputs) {
            // A prior update intentionally reads and later rewrites hap.Xseg.
            if (path == "hap.Xseg" && std::strcmp(name, "hap.Xseg") == 0) continue;
            struct stat source{};
            if (stat(name, &source) != 0) continue;
            if (same_file(target, source)) {
                char message[256];
                std::snprintf(message, sizeof(message),
                              "output %s aliases input %s", path.c_str(), name);
                input_error(message);
            }
        }
        if (events_ && events_->descriptor() >= 0) {
            struct stat event{};
            if (fstat(events_->descriptor(), &event) != 0)
                input_error("cannot inspect optional event file");
            if (same_file(target, event))
                input_error("optional event file aliases a TurboHap result file");
        }
        for (const auto& earlier : files_) {
            struct stat output{};
            if (fstat(fileno(earlier.stream), &output) != 0)
                fail("inspect", earlier.path.c_str());
            if (same_file(target, output)) {
                char message[256];
                std::snprintf(message, sizeof(message),
                              "output %s aliases output %s", path.c_str(), earlier.path.c_str());
                input_error(message);
            }
        }
    }

    // In prior runs the physical descriptor belongs to a new staging file.
    // Check the destination separately so staging cannot bypass the usual
    // input, event and output alias protections.
    void reject_destination_alias(const std::string& path) const {
        struct stat link{};
        if (lstat(path.c_str(), &link) != 0) {
            if (errno == ENOENT) return;
            fail("inspect", path.c_str());
        }
        if (S_ISLNK(link.st_mode) && path != "hap.Xseg")
            input_error("prior result path is a symlink; use a regular output path");
        struct stat target{};
        if (stat(path.c_str(), &target) != 0 || !S_ISREG(target.st_mode))
            fail("inspect", path.c_str());
        constexpr std::array<const char*, 7> inputs = {
            "findhap.options", "pedigree.file", "genotypes.txt", "chromosome.data",
            "hap.listpriors", "hap.foundpriors", "hap.Xseg"
        };
        for (const char* name : inputs) {
            if (path == "hap.Xseg" && std::strcmp(name, "hap.Xseg") == 0) continue;
            struct stat source{};
            if (stat(name, &source) == 0 && same_file(target, source)) {
                char message[256];
                std::snprintf(message, sizeof(message), "output %s aliases input %s",
                              path.c_str(), name);
                input_error(message);
            }
        }
        if (events_ && events_->descriptor() >= 0) {
            struct stat event{};
            if (fstat(events_->descriptor(), &event) != 0)
                input_error("cannot inspect optional event file");
            if (same_file(target, event))
                input_error("optional event file aliases a TurboHap result file");
        }
        for (const auto& earlier : files_) {
            struct stat output{};
            if (stat(earlier.path.c_str(), &output) == 0 && same_file(target, output)) {
                char message[256];
                std::snprintf(message, sizeof(message), "output %s aliases output %s",
                              path.c_str(), earlier.path.c_str());
                input_error(message);
            }
        }
    }

    [[noreturn, gnu::cold, gnu::noinline]] static void fail(const char* operation, const char* path) {
        char message[160];
        std::snprintf(message, sizeof(message), "cannot %s output file %s", operation, path);
        input_error(message);
    }

    static int truncate(int fd, off_t position) noexcept {
        int result;
        do { result = ftruncate(fd, position); } while (result < 0 && errno == EINTR);
        return result;
    }

    static void cleanup_warning(const char* operation, const char* path) noexcept {
        fprintf(stderr, "TurboHap output cleanup: cannot %s %s: %s\n",
                operation, path, std::strerror(errno));
    }

    [[gnu::cold, gnu::noinline]] void discard_stale_tails() noexcept {
        const int saved_errno = errno;
        for (const auto& file : files_) {
            if (!file.stream) continue;
            // fopen starts at zero and the output writer never seeks. Keep
            // the shared descriptor offset through fclose, which flushes any
            // pending bytes. A positive offset is the written prefix even
            // when stdio returned a short write or could not flush it all.
            int fd = dup(fileno(file.stream));
            if (fd < 0) cleanup_warning("inspect", file.path.c_str());
            if (fclose(file.stream) != 0) cleanup_warning("close", file.path.c_str());
            if (fd < 0) continue;
            const off_t written = lseek(fd, 0, SEEK_CUR);
            if (written < 0) cleanup_warning("locate the written prefix in", file.path.c_str());
            if (written > 0 && truncate(fd, written) != 0)
                cleanup_warning("truncate", file.path.c_str());
            close(fd);
        }
        errno = saved_errno;
    }

public:
    explicit RunOutputs(const turbohap_reporting::Events& events, bool transactional = false)
        : events_(&events), transactional_(transactional) {
        if (transactional_) {
            char name[] = ".turbohap-prior-results.XXXXXX";
            const char* directory = mkdtemp(name);
            if (!directory) input_error("cannot create temporary prior result directory");
            staging_ = directory;
        }
    }
    RunOutputs(const RunOutputs&) = delete;
    RunOutputs& operator=(const RunOutputs&) = delete;

    ~RunOutputs() {
        if (!files_.empty()) discard_stale_tails();
        if (!staging_.empty()) {
            std::error_code error;
            std::filesystem::remove_all(staging_, error);
        }
    }

    FILE* open(std::string path) {
        if (transactional_) reject_destination_alias(path);
        const std::string staged = transactional_ ? (staging_ / path).string() : path;
        const bool existed = transactional_ &&
            std::filesystem::exists(std::filesystem::symlink_status(path));
        // Opening a pre-existing file for update does not truncate it. For a
        // new file, O_EXCL avoids a creation race. A dangling output symlink
        // may still name a separate destination; the fallback follows it
        // without truncating anything, then checks the opened file identity.
        int fd = ::open(staged.c_str(), O_RDWR);
        if (fd < 0 && errno == ENOENT) {
            fd = ::open(staged.c_str(), O_RDWR | O_CREAT | O_EXCL, 0666);
            if (fd < 0 && errno == EEXIST)
                fd = ::open(staged.c_str(), O_RDWR | O_CREAT, 0666);
        }
        if (fd < 0) fail("open", path.c_str());
        FileHandle file(fdopen(fd, "r+"), fclose);
        if (!file) {
            const int saved_errno = errno;
            close(fd);
            errno = saved_errno;
            fail("open", path.c_str());
        }
        reject_alias(path, fd);
        configure_io_buffer(file.get());
        files_.push_back({file.get(), std::move(path), staged, existed});
        return file.release();
    }

    void finish() {
        for (auto& file : files_) {
            FILE* stream = file.stream;
            const off_t position = ftello(stream);
            // A failed write can leave ferror set even if a flush succeeds.
            if (ferror(stream)) fail("write", file.path.c_str());
            if (fflush(stream) != 0 || position < 0) fail("flush", file.path.c_str());
            if (position > 0) {
                const int fd = fileno(stream);
                struct stat metadata{};
                // A same-length ftruncate can wait for pending writes on XFS.
                const bool at_written_length = fstat(fd, &metadata) == 0 &&
                    S_ISREG(metadata.st_mode) && metadata.st_size == position;
                if (!at_written_length && truncate(fd, position) != 0)
                    fail("truncate", file.path.c_str());
            }
            if (fclose(std::exchange(file.stream, nullptr)) != 0)
                fail("close", file.path.c_str());
            file.written = position;
        }
        if (transactional_) {
            const auto publish = [&](const File& file) {
                if (file.written == 0 && file.existed) {
                    if (::unlink(file.staged.c_str()) != 0) fail("discard", file.path.c_str());
                } else if (::rename(file.staged.c_str(), file.path.c_str()) != 0) {
                    fail("publish", file.path.c_str());
                }
            };
            // The prior summary is the working input. Publish it last so a
            // failed result publication leaves the original summary intact.
            for (const auto& file : files_)
                if (file.path != "hap.Xseg") publish(file);
            for (const auto& file : files_)
                if (file.path == "hap.Xseg") publish(file);
            std::error_code error;
            std::filesystem::remove(staging_, error);
            if (error) input_error("cannot remove temporary prior result directory");
            staging_.clear();
        }
        files_.clear();
    }
};

class ChromosomeResultDirectory {
    const std::filesystem::path destination_{"chromosome-results"};
    std::filesystem::path staging_;

    void require_new_destination() const {
        if (std::filesystem::exists(std::filesystem::symlink_status(destination_)))
            input_error("chromosome-results already exists; use a fresh working directory");
    }

public:
    ChromosomeResultDirectory() {
        require_new_destination();
        char name[] = ".chromosome-results.XXXXXX";
        const char* created = mkdtemp(name);
        if (!created) input_error("cannot create temporary chromosome result directory");
        staging_ = created;
    }
    ChromosomeResultDirectory(const ChromosomeResultDirectory&) = delete;
    ChromosomeResultDirectory& operator=(const ChromosomeResultDirectory&) = delete;
    ~ChromosomeResultDirectory() {
        if (!staging_.empty()) {
            std::error_code error;
            std::filesystem::remove_all(staging_, error);
        }
    }
    const std::filesystem::path& staging() const { return staging_; }
    void publish() {
        require_new_destination();
        std::filesystem::rename(staging_, destination_);
        staging_.clear();
    }
};

struct ResultFiles {
    std::filesystem::path directory;
    FILE *reference = nullptr, *rejected = nullptr, *quality = nullptr;
    FILE *library = nullptr, *assignments = nullptr, *crossovers = nullptr;
    FILE *inheritance = nullptr, *allele_frequency = nullptr, *haplotypes = nullptr, *genotypes = nullptr;
    int reference_count = 0, reported = 0, ancestors = 0, male_ancestors = 0, excluded = 0;
};

static ResultFiles open_result_files(RunOutputs& files, const std::filesystem::path& directory,
                                     int genout, int hapout, int listout) {
    const auto open = [&](const char* name) { return files.open((directory / name).string()); };
    ResultFiles result;
    result.directory = directory;
    result.reference = open("hap.Xseg");
    result.rejected = open("do_not_distrib");
    result.quality = open("hap.filled");
    if (listout != 0) {
        result.library = open("hap.list");
        result.assignments = open("hap.found");
    }
    result.crossovers = open("cross.overs");
    result.inheritance = open("hap.inherit");
    result.allele_frequency = open("allele.frequency");
    if (hapout > 0) result.haplotypes = open("haplotypes.txt");
    if (genout > 0) result.genotypes = open("genotypes.filled");

    FILE* fp28 = result.inheritance;
    fprintf(fp28, " Codes  1 and  2 indicate  progeny hap matches 1st or 2nd parent hap\n");
    fprintf(fp28, " Codes -1 and -2 indicate  progeny and parent match except for 1 SNP\n");
    fprintf(fp28, " Codes X1 and X2 indicate  crossovers from 2 to 1 or from 1 to 2\n");
    fprintf(fp28, " Code   0        indicates progeny hap matches neither hap of parent\n");
    fprintf(fp28, " Code   H        indicates progeny hap matches both (parent is homozygous)\n");
    fprintf(fp28, " Code  ??        indicates progeny and parents each heterozygous for both haps\n");
    fprintf(fp28, " Code  ?1 and ?2 indicate  progeny, parents all heterozygous, set from neighbor segments\n");
    fprintf(fp28, " Codes  m and  p indicate  parents known, not genotyped, no match\n");
    fprintf(fp28, " Code   .        indicates parent  not known\n");
    fprintf(fp28, "\n");
    fprintf(fp28, "  progeny chro pnt haplotype_inheritance_codes\n");
    return result;
}

struct AnimalQuality {
    int observed;
    int filled;
    float score;
    bool reported;
};

static float estimate_output_quality(int observed, int filled, int references,
                                     int progeny, int64_t physical_length, int loci) {
    if (observed > 0) {
        float correct = float(references) / (references + 50.0f);
        correct = correct * observed / (observed + 120.0f * physical_length / 3.0e9);
        return (0.9998f * observed + correct * (loci - observed)) / loci;
    }
    const float correct = float(progeny) / (progeny + 1.0f);
    return (0.9998f * observed + correct * (filled - observed)) / loci;
}

static void write_result_block(FILE* output, int animal, int chip, int loci,
                               const char* payload, size_t bytes) {
    fprintf(output, "%10d%10d%10d ", animal, chip, loci);
    if (fwrite(payload, 1, bytes, output) != bytes || fputc('\n', output) == EOF)
        input_error("cannot write chromosome result record");
}

template <typename T>
static T prior_field(std::string_view record, size_t offset, size_t width) {
    if (record.size() < offset + width) input_error("truncated hap.listpriors header");
    T value;
    const std::string_view fixed(record.data() + offset, width);
    if constexpr (std::is_same_v<T, int>) {
        if (findhap_prior_reader::fixed_integer(fixed, value)) return value;
    } else if constexpr (std::is_same_v<T, double>) {
        if (findhap_prior_reader::fixed_percentage(fixed, value)) return value;
    }
    std::istringstream field{std::string(record.substr(offset, width))};
    if (!(field >> value)) input_error("invalid hap.listpriors header field");
    field >> std::ws;
    if (!field.eof()) input_error("invalid hap.listpriors header field");
    return value;
}

static bool prior_space(char value) {
    return value == ' ' || (value >= '\t' && value <= '\r');
}

static bool prior_only_space(std::string_view text) {
    return std::all_of(text.begin(), text.end(), prior_space);
}

[[noreturn]] static void prior_record_error(const char* name, size_t line, const char* reason) {
    const std::string message = std::string(name) + " line " + std::to_string(line) + ": " + reason;
    input_error(message.c_str());
}

static int prior_leading_integer(std::string_view row, const char* name, size_t line) {
    findhap_prior_reader::AssignmentReader fields(row);
    int value = 0;
    if (!fields.next(value)) prior_record_error(name, line, "expected a complete integer token");
    const char* end = row.data() + row.size();
    if (fields.position() != end && !prior_space(*fields.position()))
        prior_record_error(name, line, "integer has trailing nonnumeric characters");
    return value;
}

// Validate records as the normal loader reads them. The output files are
// staged until both streams reach a valid EOF, so a malformed prior cannot
// alter existing results or the working hap.Xseg input.
class PriorLibraryValidator final : public prior_hot::RecordValidator {
    int step = 1;
    int declared = 0;
    bool has_data = false;
    bool draining = false;
    size_t current_line = 0;
public:
    void data() { has_data = true; }
    void drain_remaining() { draining = true; }
    void separator(std::string_view row) {
        if (row.size() < 57) prior_record_error("hap.listpriors", current_line, "truncated record header");
        const int row_step = prior_field<int>(row, 33, 3);
        const int hap = prior_field<int>(row, 20, 10);
        const int chromosome = prior_field<int>(row, 30, 3);
        const int segment = prior_field<int>(row, 36, 7);
        const int start = prior_field<int>(row, 43, 8);
        const int length = prior_field<int>(row, 51, 6);
        if (hap != 0)
            prior_record_error("hap.listpriors", current_line, "missing or misplaced next-step separator");
        if (chromosome != 0 || segment != 0 || start != 0 || length != 0 ||
            !has_data || row_step != step + 1 || row_step > declared ||
            prior_field<double>(row, 0, 10) != 0 ||
            prior_field<double>(row, 10, 10) != 0 ||
            !prior_only_space(row.substr(57)))
            prior_record_error("hap.listpriors", current_line, "invalid next-step separator");
        step = row_step;
        has_data = false;
    }
    void row(std::string_view row, size_t line) override {
        current_line = line;
        if (line == 1) {
            declared = prior_leading_integer(row, "hap.listpriors", line);
            if (declared < 1) prior_record_error("hap.listpriors", line, "step count must be positive");
            return;
        }
        if (line == 2) return;
        if (!draining) return;
        if (row.size() < 57) prior_record_error("hap.listpriors", line, "truncated record header");
        const int row_step = prior_field<int>(row, 33, 3);
        const int hap = prior_field<int>(row, 20, 10);
        if (hap == 0) {
            separator(row);
            return;
        }
        if (row_step != step)
            prior_record_error("hap.listpriors", line, "missing or misplaced next-step separator");
        // These records were not requested by the run, so the ordinary loader
        // did not decode them. Validate their complete format while draining.
        const int chromosome = prior_field<int>(row, 30, 3);
        const int segment = prior_field<int>(row, 36, 7);
        const int start = prior_field<int>(row, 43, 8);
        const int length = prior_field<int>(row, 51, 6);
        if (hap < 1 || chromosome < 1 || segment < 1 || start < 1 || length < 1 ||
            row.size() < 58 + size_t(length) || row[57] != ' ')
            prior_record_error("hap.listpriors", line, "invalid haplotype record");
        const auto alleles = row.substr(58, size_t(length));
        if (!std::all_of(alleles.begin(), alleles.end(), [](char allele) {
                return allele >= '0' && allele <= '2';
            }) || !prior_only_space(row.substr(58 + size_t(length))))
            prior_record_error("hap.listpriors", line, "invalid or extra haplotype data");
        has_data = true;
    }
    void end(size_t line) override {
        if (line == 0) prior_record_error("hap.listpriors", 1, "missing step-count header");
        if (line == 1) prior_record_error("hap.listpriors", 2, "missing column header");
        if (step == declared && has_data) return;
        prior_record_error("hap.listpriors", line + 1, "missing records for the final step");
    }
};

class PriorAssignmentValidator final : public prior_hot::RecordValidator {
    int max_segments;
    int step = 1;
    int declared = 0;
    bool has_data = false;
    bool draining = false;
    size_t current_line = 0;
public:
    explicit PriorAssignmentValidator(int maximum) : max_segments(maximum) {}
    void data() { has_data = true; }
    void drain_remaining() { draining = true; }
    void separator(int animal, int parent, int row_step, int segments,
                   findhap_prior_reader::AssignmentReader& fields) {
        if (animal != 0)
            prior_record_error("hap.foundpriors", current_line, "missing or misplaced next-step separator");
        if (parent != 0 || segments != 0 ||
            !has_data || row_step != step + 1 || row_step > declared || !fields.finished())
            prior_record_error("hap.foundpriors", current_line, "invalid next-step separator");
        step = row_step;
        has_data = false;
    }
    void row(std::string_view row, size_t line) override {
        current_line = line;
        if (line == 1) {
            declared = prior_leading_integer(row, "hap.foundpriors", line);
            if (declared < 1) prior_record_error("hap.foundpriors", line, "step count must be positive");
            return;
        }
        if (line == 2) return;
        if (!draining) return;
        findhap_prior_reader::AssignmentReader fields(row);
        int animal = 0, parent = 0, row_step = 0, segments = 0;
        if (!fields.next(animal) || !fields.next(parent) ||
            !fields.next(row_step) || !fields.next(segments))
            prior_record_error("hap.foundpriors", line, "invalid assignment header");
        if (animal == 0 && parent == 0 && segments == 0) {
            separator(animal, parent, row_step, segments, fields);
            return;
        }
        if (row_step != step)
            prior_record_error("hap.foundpriors", line, "missing or misplaced next-step separator");
        if (animal < 1 || parent < 1 || parent > 2 || segments < 1 || segments > max_segments)
            prior_record_error("hap.foundpriors", line, "invalid assignment identity or segment count");
        for (int s = 0; s < segments; ++s) {
            int hap = 0;
            if (!fields.next(hap) || hap < 0)
                prior_record_error("hap.foundpriors", line, "missing or invalid haplotype reference");
        }
        if (!fields.finished())
            prior_record_error("hap.foundpriors", line, "extra data after haplotype references");
        has_data = true;
    }
    void end(size_t line) override {
        if (line == 0) prior_record_error("hap.foundpriors", 1, "missing step-count header");
        if (line == 1) prior_record_error("hap.foundpriors", 2, "missing column header");
        if (step == declared && has_data) return;
        prior_record_error("hap.foundpriors", line + 1, "missing records for the final step");
    }
};

// Group by animal so repeated assignments still take effect in file order.
// The map from original haplotype number to slot is fixed for this step.
template<class Id, class Lookup, class Resolve, class Store>
static int read_prior_assignment_batch(prior_hot::BlockRecords& file, PriorAssignmentValidator& validator,
                                      int step, int segments, int maxhap, int threads,
                                      Lookup lookup_animal, Resolve resolve, Store store) {
    struct Row {
        std::string text;
        size_t offset;
        int animal;
        int parent;
    };
    constexpr size_t byte_budget = 2 * 1024 * 1024;
    const size_t longest = 32 + 11 * size_t(segments);
    const size_t capacity = std::max<size_t>(1, std::min<size_t>(512, byte_budget / longest));
    const int workers = std::min(threads, int(capacity));
    std::vector<Row> rows(capacity);
    std::vector<Id> decoded(capacity * size_t(segments));
    int loaded = 0;
    bool finished = false;
    while (!finished) {
        size_t count = 0, bytes = 0;
        const char* header_error = nullptr;
        while (count < capacity && bytes < byte_budget) {
            Row& row = rows[count];
            if (!file.next(row.text)) { finished = true; break; }
            findhap_prior_reader::AssignmentReader fields(row.text);
            int id, row_step, row_segments;
            if (!fields.next(id) || !fields.next(row.parent) || !fields.next(row_step) || !fields.next(row_segments)) {
                header_error = "invalid hap.foundpriors header";
                break;
            }
            if (row_step > step) {
                validator.separator(id, row.parent, row_step, row_segments, fields);
                finished = true;
                break;
            }
            if (row_step < step) {
                header_error = "hap.foundpriors: missing or misplaced next-step separator";
                break;
            }
            if (id < 1 || row_step != step || row.parent < 1 || row.parent > 2 || row_segments != segments) {
                header_error = "hap.foundpriors step, parent or segment count is invalid";
                break;
            }
            validator.data();
            row.animal = lookup_animal(id);
            row.offset = size_t(fields.position() - row.text.data());
            bytes += row.text.size();
            ++count;
        }
        const size_t no_invalid = count * size_t(segments);
        size_t first_missing = no_invalid;
        int invalid_format = 0;
        const bool parallel = workers > 1 && count * size_t(segments) >= 16384;
        #pragma omp parallel num_threads(workers) if(parallel)
        {
            #pragma omp for schedule(static) reduction(|:invalid_format)
            for (int row_number = 0; row_number < int(count); ++row_number) {
                const Row& row = rows[row_number];
                findhap_prior_reader::AssignmentReader values(std::string_view(row.text).substr(row.offset));
                Id* out = decoded.data() + size_t(row_number) * segments;
                for (int ss = 0; ss < segments; ++ss) {
                    int original;
                    if (!values.next(original) || original < 0 || original > maxhap) {
                        invalid_format = 1;
                        break;
                    }
                    out[ss] = Id(original);
                }
                if (!values.finished()) invalid_format = 1;
            }
            if (!invalid_format) {
                // Resolve in segment stripes, as in the original gather. This
                // keeps active columns of the large mapping in cache.
                constexpr int stripe_width = 16;
                #pragma omp for schedule(static) reduction(min:first_missing)
                for (int first = 0; first < segments; first += stripe_width) {
                    const int last = std::min(first + stripe_width, segments);
                    for (size_t ri = 0; ri < count; ++ri) {
                        const Row& row = rows[ri];
                        const Id* values = decoded.data() + ri * size_t(segments);
                        for (int ss = first; ss < last; ++ss) {
                            const int original = int(values[ss]);
                            const int slot = resolve(ss + 1, original);
                            if (slot == 0 && original != 0) {
                                first_missing = std::min(first_missing, ri * segments + ss);
                                continue;
                            }
                            if (row.animal > 0) store(row.parent, row.animal, ss + 1, slot);
                        }
                    }
                }
            }
        }
        if (invalid_format || first_missing != no_invalid) {
            const auto fail = [&](int segment, bool present_field, int original) {
                char message[256];
                if (present_field) {
                    snprintf(message, sizeof(message),
                             "hap.foundpriors step %d segment %d: haplotype ID %d missing from hap.listpriors; check for a missing or misplaced next-step separator",
                             step, segment, original);
                } else {
                    snprintf(message, sizeof(message), "hap.foundpriors step %d segment %d: invalid haplotype ID",
                             step, segment);
                }
                input_error(message);
            };
            if (!invalid_format) {
                const int ss = int(first_missing % segments);
                fail(ss + 1, true, int(decoded[first_missing]));
            }
            // On a syntax error, replay this batch to report the first error
            // in input order even when an earlier well-formed ID was absent.
            for (size_t ri = 0; ri < count; ++ri) {
                const Row& row = rows[ri];
                findhap_prior_reader::AssignmentReader values(std::string_view(row.text).substr(row.offset));
                for (int ss = 0; ss < segments; ++ss) {
                    int original = 0;
                    if (!values.next(original) || original < 0 || original > maxhap)
                        fail(ss + 1, false, original);
                    if (original != 0 && resolve(ss + 1, original) == 0)
                        fail(ss + 1, true, original);
                }
                if (!values.finished())
                    input_error("hap.foundpriors: extra data after haplotype references");
            }
        }
        if (header_error) input_error(header_error);
        loaded += int(count);
        // Release unusually long padded records instead of retaining many oversize buffers.
        for (size_t i = 0; i < count; ++i)
            if (rows[i].text.capacity() > 2 * longest) std::string().swap(rows[i].text);
    }
    return loaded;
}

static void skip_prior_headers(prior_hot::BlockRecords& file) {
    std::string record;
    if (!file.next(record) || !file.next(record))
        input_error("prior file needs two header records");
}

class HaplotypeTextBuffers {
    std::unique_ptr<char[]> list_, found_;
    size_t found_capacity_;

public:
    explicit HaplotypeTextBuffers(size_t max_chip_loci, size_t total_loci)
        // A segment can contain loci from several chips. Its hap.list row is
        // bounded by the map, not by the longest individual input chip.
        : list_(new char[total_loci + 61]), found_(new char[max_chip_loci + 31]),
          found_capacity_(max_chip_loci + 31) {}

    char* list() const noexcept { return list_.get(); }
    char* found(size_t required) {
        if (required > found_capacity_) {
            found_.reset();
            found_.reset(new char[required]);
            found_capacity_ = required;
        }
        return found_.get();
    }
};

// Each hap.list record has a 58-byte header followed by the alleles and newline.
struct HapListRow {
    const int8_t* alleles;
    double cumulative_percent;
    float percent;
    int id, chromosome, step, segment, start, length;
};

static bool format_haplist_line(char* dest, const HapListRow& row) {
#if FINDHAP_LIBRARY_FORMAT
    if (!turbohap_output::haplist_header<(FINDHAP_LIBRARY_FORMAT >= 2)>(dest, row.percent,
        row.cumulative_percent, row.id, row.chromosome, row.step, row.segment, row.start, row.length))
        return false;
#else
    if (snprintf(dest, 59, "%10.5f%10.5f%10d%3d%3d%7d%8d%6d ", row.percent, row.cumulative_percent,
                 row.id, row.chromosome, row.step, row.segment, row.start, row.length) != 58)
        return false;
#endif
    for (int l = 0; l < row.length; ++l) dest[58 + l] = static_cast<char>(row.alleles[l] + '0');
    dest[58 + row.length] = '\n';
    return true;
}

class HapListWriter {
    struct Pending { HapListRow row; size_t offset; };
    static constexpr size_t byte_budget = 2 * 1024 * 1024;
    static constexpr size_t row_limit = 16384;
    int threads_;
    char* single_row_;
    FILE* stream_ = nullptr;
    std::vector<Pending> pending_;
    std::unique_ptr<char[]> text_;
    size_t used_ = 0;

public:
    HapListWriter(int threads, char* single_row) : threads_(threads), single_row_(single_row) {
        if (std::fegetround() != FE_TONEAREST) threads_ = 1;
    }

    void flush() {
        if (pending_.empty()) return;
        const int count = static_cast<int>(pending_.size());
        int invalid = 0;
        #pragma omp parallel for schedule(static) num_threads(threads_) if(count >= 256) reduction(|:invalid)
        for (int i = 0; i < count; ++i) {
            const Pending& p = pending_[i];
            invalid |= !format_haplist_line(text_.get() + p.offset, p.row);
        }
        if (invalid) input_error("hap.list frequency exceeds its 10-column legacy field");
        fwrite(text_.get(), 1, used_, stream_);
        pending_.clear();
        used_ = 0;
    }

    void append(FILE* output, const HapListRow& row) {
        const size_t bytes = 59 + static_cast<size_t>(row.length);
        if (threads_ == 1 || bytes > byte_budget) {
            if (used_) flush();
            if (!format_haplist_line(single_row_, row))
                input_error("hap.list frequency exceeds its 10-column legacy field");
            fwrite(single_row_, 1, bytes, output);
            return;
        }
        if (stream_ != output || bytes > byte_budget - used_ || pending_.size() == row_limit) flush();
        if (!text_) {
            text_.reset(new char[byte_budget]);
            pending_.reserve(row_limit);
        }
        stream_ = output;
        pending_.push_back({row, used_});
        used_ += bytes;
    }
};

// Write one hap.found line: i10,i2,i3,i6,3x,<nsegs>(1x,i0)
template<typename HaplotypeId>
static size_t format_hapfound_line(char* hapfound_buf_io, int id, int pnt_val, int istep,
    int nsegs, const HaplotypeId* keephap_arr, int pnt_idx, int anml_idx, int maxanml) {
    int pos = turbohap_output::assignment_header(hapfound_buf_io, id, pnt_val, istep, nsegs);
    for (int s = 1; s <= nsegs; s++) {
        hapfound_buf_io[pos++] = ' ';
        int v = keephap_arr[KHIDX(pnt_idx, anml_idx, s, maxanml)];
        if (v == 0) {
            hapfound_buf_io[pos++] = '0';
        } else {
            int digits[10], ndigits = 0;
            while (v > 0) {
                digits[ndigits++] = v % 10;
                v /= 10;
            }
            for (int d = ndigits - 1; d >= 0; d--) {
                hapfound_buf_io[pos++] = static_cast<char>(digits[d] + '0');
            }
        }
    }
    hapfound_buf_io[pos++] = '\n';
    return static_cast<size_t>(pos);
}

template<typename HaplotypeId>
static void fast_write_hapfound_line(FILE* fp, HaplotypeTextBuffers& buffers, int id, int pnt_val, int istep,
    int nsegs, const HaplotypeId* keephap_arr, int pnt_idx, int anml_idx,
    int maxanml, int maxseg_dim) {
    // One separator plus up to ten decimal digits per segment, and the header.
    char* hapfound_buf_io = buffers.found(25 + size_t(11) * nsegs);
    const size_t bytes = format_hapfound_line(hapfound_buf_io, id, pnt_val, istep,
                                             nsegs, keephap_arr, pnt_idx, anml_idx, maxanml);
    fwrite(hapfound_buf_io, 1, bytes, fp);
}

#if FINDHAP_PARALLEL_ASSIGNMENT_OUTPUT
static constexpr size_t assignment_buffer_bytes = 8 * 1024 * 1024;

template<bool group_writes = false, typename HaplotypeId>
static void write_typed_assignments(FILE* output, const HaplotypeId* assignments, const int* ids,
    const int* genotyped, int animals, int max_animals, int segments, int step, int threads,
    size_t row_stride) {
    const size_t capacity = std::min({assignment_buffer_bytes / row_stride, size_t(1024), size_t(animals)});
    auto records = findhap::make_phase_buffer<char>(capacity * row_stride);
    std::vector<int> indices(capacity);
    std::vector<size_t> sizes(capacity);
    int next = 1;
    size_t count = 0;
    bool failed = false;
    #pragma omp parallel num_threads(threads)
    {
        const size_t workers = size_t(omp_get_num_threads());
        for (;;) {
            #pragma omp single
            {
                count = 0;
                while (count < capacity && next <= animals) {
                    if (genotyped[next] > 0) indices[count++] = next;
                    ++next;
                }
            }
            if (count == 0) break;
            // Pack each contiguous range straight into its own part of the
            // existing buffer. The serial drain writes those ranges in order.
            const size_t group_size = group_writes ? (count + workers - 1) / workers : 1;
            #pragma omp for schedule(static)
            for (size_t first = 0; first < count; first += group_size) {
                char* range = records.get() + first * row_stride;
                size_t bytes = 0;
                const size_t end = std::min(first + group_size, count);
                for (size_t row = first; row < end; ++row) {
                    const int animal = indices[row];
                    bytes += format_hapfound_line(range + bytes, ids[animal], 1, step, segments,
                                                 assignments, 1, animal, max_animals);
                    bytes += format_hapfound_line(range + bytes, ids[animal], 2, step, segments,
                                                 assignments, 2, animal, max_animals);
                }
                sizes[first] = bytes;
            }
            #pragma omp single
            {
                for (size_t first = 0; first < count; first += group_size) {
                    if (fwrite(records.get() + first * row_stride, 1, sizes[first], output) != sizes[first]) {
                        failed = true;
                        break;
                    }
                }
            }
            if (failed) break;
        }
    }
    if (failed) throw std::runtime_error("cannot write haplotype assignments");
}

// One owner per chromosome preserves each file's original animal/parent order.
// The shared byte budget is split between owners, with no per-batch team or
// serial writer barrier. The existing path handles an exceptionally wide row.
template<typename HaplotypeId>
static bool write_chromosome_assignments(const std::vector<ResultFiles>& results,
    const int* startseg, const int* stopseg,
    const HaplotypeId* assignments, const int* ids, const int* genotyped,
    int animals, int max_animals, int step, int threads) {
    const int chromosomes = int(results.size());
    if (threads < 2 || chromosomes < 2) return false;
    size_t widest = 0;
    for (int c = 0; c < chromosomes; ++c)
        if (results[c].assignments)
            widest = std::max(widest, 2 * (25 + size_t(11) * (stopseg[c] - startseg[c] + 1)));
    if (widest == 0) return true;
    if (widest > assignment_buffer_bytes) return false;
    const int workers = std::min({threads, chromosomes,
                                 int(assignment_buffer_bytes / widest)});
    const size_t bytes_per_worker = assignment_buffer_bytes / workers;
    auto buffers = findhap::make_phase_buffer<char>(bytes_per_worker * workers);
    WorkerFailure failure;
    #pragma omp parallel num_threads(workers)
    {
        findhap::macos::worker_enter();
        char* buffer = buffers.get() + size_t(omp_get_thread_num()) * bytes_per_worker;
        #pragma omp for schedule(dynamic,1)
        for (int c = 0; c < chromosomes; ++c) {
            if (failure.failed()) continue;
            FILE* file = results[c].assignments;
            if (!file) continue;
            try {
                const int first = startseg[c], segments = stopseg[c] - first + 1;
                const auto* slice = assignments + KHIDX(1, 1, first, max_animals);
                const size_t row_bytes = 2 * (25 + size_t(11) * segments);
                size_t used = 0;
                const auto flush = [&] {
                    if (used && fwrite(buffer, 1, used, file) != used)
                        throw std::runtime_error("cannot write chromosome haplotype assignments");
                    used = 0;
                };
                for (int animal = 1; animal <= animals; ++animal) {
                    if (genotyped[animal] == 0) continue;
                    if (bytes_per_worker - used < row_bytes) flush();
                    for (int parent = 1; parent <= 2; ++parent)
                        used += format_hapfound_line(buffer + used, ids[animal], parent, step,
                                                     segments, slice, parent, animal, max_animals);
                }
                flush();
            } catch (...) { failure.capture(); }
        }
    }
    failure.rethrow("chromosome assignment output");
    return true;
}
#endif

// ============================================================================
// nhash function — port of nhash.f90
// ============================================================================

static int nhash(int id, int mode, int* idtab, int isize, int& maxn) {
    if (mode == -1) {
        maxn = 0;
        for (int i = 0; i < isize; i++) idtab[i] = 0;
        return -1;
    }
    if (id == 0) return 0;
    int64_t hash_val = static_cast<int64_t>(id) * 2654435761LL;
    int result = static_cast<int>(std::abs(hash_val) % isize) + 1;
    for (int j = 0; j < isize; j++) {
        if (idtab[result - 1] == 0) {
            if (mode == 1) {
                idtab[result - 1] = id;
                maxn++;
                if (maxn > 0.9 * isize) {
                    status_printf(" hash table size %d   is too small, increase it\n", isize);
                    exit(261);
                }
            } else {
                result = 0;
            }
            return result;
        }
        if (idtab[result - 1] == id) return result;
        result = (result) % isize + 1;  // linear probe: mod(result+1-1, isize) + 1
    }
    status_printf(" Function NHASH dropped out of the loop\n");
    exit(41);
    return 0;
}



// ============================================================================
// ============================================================================
// short18_listhap — Find haplotype from list (port of subroutine short18_listhap)
// ============================================================================

#if 1
namespace findhap_exact_detail {
inline void write_conflicts(int8_t* __restrict__ storeseg, uint64_t c0, uint64_t c1) {
    while (c0) {
        storeseg[__builtin_ctzll(c0)] = 5;
        c0 &= c0 - 1;
    }
    while (c1) {
        storeseg[64 + __builtin_ctzll(c1)] = 5;
        c1 &= c1 - 1;
    }
}

inline void write_fills(int8_t* __restrict__ hap_wr,
                        uint64_t mz0, uint64_t mt0, uint64_t mz1, uint64_t mt1) {
    while (mz0) {
        hap_wr[__builtin_ctzll(mz0)] = 0;
        mz0 &= mz0 - 1;
    }
    while (mt0) {
        hap_wr[__builtin_ctzll(mt0)] = 2;
        mt0 &= mt0 - 1;
    }
    while (mz1) {
        hap_wr[64 + __builtin_ctzll(mz1)] = 0;
        mz1 &= mz1 - 1;
    }
    while (mt1) {
        hap_wr[64 + __builtin_ctzll(mt1)] = 2;
        mt1 &= mt1 - 1;
    }
}

inline void write_new_haplotype(int8_t* __restrict__ new_hap, int len, int maxlen,
                                uint64_t z0, uint64_t t0, uint64_t z1, uint64_t t1) {
    int l = 0;
#ifdef __ARM_NEON
    const int low_lim = std::min(len, 64);
    for (; l + 16 <= low_lim; l += 16) {
        vst1q_s8(new_hap + l,
                 carbon18_neon::unpack_alleles16(uint16_t(z0 >> l), uint16_t(t0 >> l)));
    }
    if (len > 64 && l == 64) {
        for (; l + 16 <= len; l += 16) {
            const int s = l - 64;
            vst1q_s8(new_hap + l,
                     carbon18_neon::unpack_alleles16(uint16_t(z1 >> s), uint16_t(t1 >> s)));
        }
    }
#elif defined(__AVX2__)
    // Broadcast four mask bytes to both 128-bit lanes. Each output byte
    // tests one bit, with lane order matching the encoder's movemask.
    const auto shuffle = _mm256_setr_epi8(
        0,0,0,0,0,0,0,0, 1,1,1,1,1,1,1,1,
        2,2,2,2,2,2,2,2, 3,3,3,3,3,3,3,3);
    const auto weights = _mm256_set1_epi64x(0x8040201008040201ULL);
    const auto expand = [&](uint32_t mask) {
        const auto bytes = _mm256_shuffle_epi8(_mm256_set1_epi32(int(mask)), shuffle);
        return _mm256_cmpeq_epi8(_mm256_and_si256(bytes, weights), weights);
    };
    for (; l + 32 <= len; l += 32) {
        const auto zero = expand(uint32_t((l < 64 ? z0 : z1) >> (l & 63)));
        const auto two  = expand(uint32_t((l < 64 ? t0 : t1) >> (l & 63)));
        // The comparison returns -1 for a set bit.
        const auto values = _mm256_add_epi8(_mm256_set1_epi8(1), _mm256_sub_epi8(zero, two));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(new_hap + l), values);
    }
#endif
    for (; l < len; ++l) {
        const uint64_t zb = (l < 64) ? ((z0 >> l) & 1ULL) : ((z1 >> (l - 64)) & 1ULL);
        const uint64_t tb = (l < 64) ? ((t0 >> l) & 1ULL) : ((t1 >> (l - 64)) & 1ULL);
        new_hap[l] = int8_t(1 + int(tb) - int(zb));
    }
    if (maxlen > len) {
        std::memset(new_hap + len, 0, size_t(maxlen - len));
    }
}

inline int fills_before_last_conflict(uint64_t c0, uint64_t c1, uint64_t m0, uint64_t m1) {
    if (c1) {
        const int hi = 63 - __builtin_clzll(c1);
        return __builtin_popcountll(m0) +
               __builtin_popcountll(m1 & ((uint64_t(1) << hi) - 1));
    }
    const int hi = 63 - __builtin_clzll(c0);
    return __builtin_popcountll(m0 & ((uint64_t(1) << hi) - 1));
}
} // namespace findhap_exact_detail
#endif

// The ordered lookup can access order and frequency storage through views
// retained across calls, including calls that bypass lookup preparation.
template <int SWITCH_VAL>
static bool short18_listhap(int8_t* __restrict__ storeseg, int8_t* __restrict__ haplist_arr, int* hapfreq_arr,
    int* order_arr, int* __restrict__ suggest, int len, int maxlen, int* __restrict__ nhap_arr,
    int maxhap, int seg, int maxseg, int* __restrict__ found, float errate,
    short18_CandidateIndex* candidate_index = nullptr) {

    (void)maxseg;
    const int sugnum = 16;
    const size_t haplotype_stride = maxlen;
    const size_t seg_base = ((size_t)seg - 1) * maxhap * haplotype_stride;
    const size_t freq_base = ((size_t)seg - 1) * maxhap;
    const size_t ord_base = ((size_t)seg - 1) * (maxhap + 1);

#if 1
    if (candidate_index && candidate_index->exact_planes() && candidate_index->all_valid()) {
        const auto qp = candidate_index->decode_query(storeseg);
        if (qp.valid) {
            uint64_t g0_0 = qp.g0[0], g0_1 = qp.g0[1];
            uint64_t g1_0 = qp.g1[0], g1_1 = qp.g1[1];
            uint64_t g2_0 = qp.g2[0], g2_1 = qp.g2[1];
            uint64_t q0_0 = g0_0, q0_1 = g0_1;
            uint64_t q2_0 = g2_0, q2_1 = g2_1;
            int check = __builtin_popcountll(q0_0 | q2_0) + __builtin_popcountll(q0_1 | q2_1);

            int fnd = 0, minhap = 1, minfreq = 99999999;
            bool genotype_changed = false;
            int starti = 1, stopi = 0;
            const int startj = (SWITCH_VAL == 0) ? 1 : (sugnum + 1);
            found[0] = 0;
            found[1] = 0;

            for (int j = startj; j <= sugnum + 2; ++j) {
                int match_i = 0, match_ii = 0, previous_minhap = 0;
                short18_findhap_ordered_scan::Bits128 h_win{};
                bool matched = false;

                if (j <= sugnum) {
                    const int s_id = suggest[j - 1];
                    if (s_id <= 0) continue;
                    if (fnd == 1 && j <= sugnum / 2) continue;
                    if (size_t(s_id) > candidate_index->size()) {
                        if (s_id > maxhap || s_id > nhap_arr[(seg-1)*FINDHAP_NHAP_STRIDE])
                            throw std::logic_error("short suggestion outside the live library");
                        candidate_index->refresh(s_id, &haplist_arr[seg_base + size_t(s_id - 1) * haplotype_stride]);
                        if (!candidate_index->all_valid())
                            throw std::logic_error("invalid short suggestion allele");
                    }
                    const auto h = candidate_index->get_exact(s_id);
                    const uint64_t c0 = (q0_0 & h.t0) | (q2_0 & h.z0);
                    const uint64_t c1 = (q0_1 & h.t1) | (q2_1 & h.z1);
                    const int k = __builtin_popcountll(c0) + __builtin_popcountll(c1);
                    bool ok = true;
                    if constexpr (SWITCH_VAL == 1) {
                        ok = (k == 0);
                    } else {
                        if (float(k) > errate * float(check)) ok = false;
                        else if (k > 0) {
                            const uint64_t hk0 = h.z0 | h.t0, hk1 = h.z1 | h.t1;
                            const uint64_t qk0 = q0_0 | q2_0, qk1 = q0_1 | q2_1;
                            const int mb = findhap_exact_detail::fills_before_last_conflict(
                                c0, c1, qk0 & ~hk0, qk1 & ~hk1);
                            if (float(k) > errate * float(check - mb)) ok = false;
                        }
                    }
                    if (ok && check > 0) {
                        const uint64_t hk0 = h.z0 | h.t0, hk1 = h.z1 | h.t1;
                        if (!(((q0_0 | q2_0) & hk0) | ((q0_1 | q2_1) & hk1))) ok = false;
                    }
                    if (ok) {
                        matched = true;
                        match_i = s_id;
                        match_ii = s_id;
                        previous_minhap = minhap;
                        h_win = h;
                    }
                } else {
                    if (j == sugnum + 1) starti = 1;
                    stopi = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
                    minfreq = 99999999;

#if FINDHAP_USE_ORDERED
                    // Keep any active ordered view synchronized with appended rows
                    // even if this search takes the check == 0 shortcut.
                    if (candidate_index->has_ordered() &&
                        candidate_index->ordered_count() != stopi &&
                        starti < stopi) {
                        (void)candidate_index->ordered(order_arr + ord_base, hapfreq_arr + freq_base,
                                                       stopi, SWITCH_VAL == 1
#ifdef FINDHAP_LOW_MEMORY
                                                       , maxhap
#endif
                                                       );
                    }
#endif
                    if (check == 0) {
                        for (int i = starti; i <= stopi; ++i) {
                            const int ii = order_arr[ord_base + i];
                            if (ii == 0) continue;
                            if constexpr (SWITCH_VAL == 1) {
                                const int fq = hapfreq_arr[freq_base + (ii - 1)];
                                if (fq < minfreq) {
                                    minfreq = fq;
                                    minhap = i;
                                }
                            }
                            matched = true;
                            match_i = i;
                            match_ii = ii;
                            previous_minhap = minhap;
                            h_win = candidate_index->get_exact(ii);
                            break;
                        }
                    } else {
                        const float raw_limit = errate * float(check);
                        const bool nonneg_limit = (SWITCH_VAL == 1) || (raw_limit >= 0.0f);
                        const int max_conflicts = (SWITCH_VAL == 1) ? 0
                            : (raw_limit >= float(len) ? len : int(raw_limit));

                        short18_ActiveOrderedLookup* ordered = nullptr;
#if FINDHAP_USE_ORDERED
                        if (nonneg_limit && starti < stopi) {
                            ordered = candidate_index->ordered(order_arr + ord_base,
                                                               hapfreq_arr + freq_base,
                                                               stopi, SWITCH_VAL == 1
#ifdef FINDHAP_LOW_MEMORY
                                                               , maxhap
#endif
                                                               );
                        }
#endif
                        if (ordered) {
                            const int win_i = ordered->next_accepted(
                                starti, stopi, q0_0, q2_0, q0_1, q2_1,
                                check, max_conflicts, errate, h_win);
                            if (win_i <= stopi) {
                                if constexpr (SWITCH_VAL == 1)
                                    ordered->minimum(starti, win_i, minfreq, minhap);
                                matched = true;
                                match_i = win_i;
                                match_ii = order_arr[ord_base + win_i];
                                previous_minhap = minhap;
                            }
                        } else {
                            const uint64_t qk0 = q0_0 | q2_0, qk1 = q0_1 | q2_1;
                            const bool zero_tol = (SWITCH_VAL == 1) || (raw_limit >= 0.0f && raw_limit < 1.0f);
                            for (int i = starti; i <= stopi; ++i) {
                                const int ii = order_arr[ord_base + i];
                                if (ii == 0) continue;
                                if constexpr (SWITCH_VAL == 1) {
                                    const int fq = hapfreq_arr[freq_base + (ii - 1)];
                                    if (fq < minfreq) {
                                        minfreq = fq;
                                        minhap = i;
                                    }
                                }
                                const auto h = candidate_index->get_exact(ii);
                                const uint64_t c0 = (q0_0 & h.t0) | (q2_0 & h.z0);
                                if (zero_tol) {
                                    if (c0 || ((q0_1 & h.t1) | (q2_1 & h.z1))) continue;
                                } else {
                                    const uint64_t c1 = (q0_1 & h.t1) | (q2_1 & h.z1);
                                    const int k = __builtin_popcountll(c0) + __builtin_popcountll(c1);
                                    if (float(k) > raw_limit) continue;
                                    if (k > 0) {
                                        const uint64_t hk0 = h.z0 | h.t0, hk1 = h.z1 | h.t1;
                                        const int mb = findhap_exact_detail::fills_before_last_conflict(
                                            c0, c1, qk0 & ~hk0, qk1 & ~hk1);
                                        if (float(k) > errate * float(check - mb)) continue;
                                    }
                                }
                                const uint64_t hk0 = h.z0 | h.t0, hk1 = h.z1 | h.t1;
                                if (!((qk0 & hk0) | (qk1 & hk1))) continue;
                                matched = true;
                                match_i = i;
                                match_ii = ii;
                                previous_minhap = minhap;
                                h_win = h;
                                break;
                            }
                        }
                    }
                }

                if (matched) {
                    if constexpr (SWITCH_VAL == 0) {
                        const uint64_t c0 = (q0_0 & h_win.t0) | (q2_0 & h_win.z0);
                        const uint64_t c1 = (q0_1 & h_win.t1) | (q2_1 & h_win.z1);
                        if (c0 | c1) {
                            genotype_changed = true;
                            g0_0 &= ~c0; g1_0 &= ~c0; g2_0 &= ~c0;
                            g0_1 &= ~c1; g1_1 &= ~c1; g2_1 &= ~c1;
                            findhap_exact_detail::write_conflicts(storeseg, c0, c1);
                        }
                    }
                    const uint64_t hk0 = h_win.z0 | h_win.t0, hk1 = h_win.z1 | h_win.t1;
                    const uint64_t mz0 = q0_0 & ~hk0, mt0 = q2_0 & ~hk0;
                    const uint64_t mz1 = q0_1 & ~hk1, mt1 = q2_1 & ~hk1;
                    if (mz0 | mt0 | mz1 | mt1) {
                        int8_t* __restrict__ hap_wr = &haplist_arr[seg_base + size_t(match_ii - 1) * haplotype_stride];
                        findhap_exact_detail::write_fills(hap_wr, mz0, mt0, mz1, mt1);
                        h_win.z0 |= mz0; h_win.t0 |= mt0;
                        h_win.z1 |= mz1; h_win.t1 |= mt1;
                        candidate_index->apply_fill(match_ii, mz0, mt0, mz1, mt1);
                    }
                    ++fnd;
                    found[fnd - 1] = match_ii;
                    const size_t freq_idx = freq_base + size_t(match_ii - 1);
                    hapfreq_arr[freq_idx]++;

                    if (fnd < 2) {
                        q0_0 = g0_0 | (g1_0 & h_win.t0);
                        q2_0 = g2_0 | (g1_0 & h_win.z0);
                        q0_1 = g0_1 | (g1_1 & h_win.t1);
                        q2_1 = g2_1 | (g1_1 & h_win.z1);
                        check = __builtin_popcountll(q0_0 | q2_0) + __builtin_popcountll(q0_1 | q2_1);
                    }

                    if constexpr (SWITCH_VAL == 1) {
                        if (hapfreq_arr[freq_idx] >
                            hapfreq_arr[freq_base + order_arr[ord_base + minhap] - 1]) {
                            const int hold = order_arr[ord_base + minhap];
                            order_arr[ord_base + minhap] = order_arr[ord_base + match_i];
                            order_arr[ord_base + match_i] = hold;
                        } else {
                            minhap = match_i;
                        }
                    } else {
                        minhap = match_i;
                    }
#if FINDHAP_USE_ORDERED
                    if constexpr (SWITCH_VAL == 1) {
                        if (j > sugnum) candidate_index->changed_positions(match_i, minhap);
                        else candidate_index->frequency_changed(match_ii);
                    } else {
                        candidate_index->frequency_changed(match_ii);
                    }
#endif
                } else if (j > sugnum) {
                    ++fnd;
                    const int new_id = ++nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
                    found[fnd - 1] = new_id;
                    minhap = new_id;
                    if (new_id > maxhap)
                        haplotype_capacity_error(maxhap, seg);
#if FINDHAP_LIBRARY_METADATA
#if FINDHAP_METADATA_CHUNK > 1
                    if ((minhap - 1) % FINDHAP_METADATA_CHUNK == 0) {
                        const int end = minhap + std::min(maxhap - minhap, FINDHAP_METADATA_CHUNK - 1);
                        #pragma omp simd
                        for (int position = minhap; position <= end; ++position)
                            order_arr[ord_base + position] = position;
                    }
#else
                    order_arr[ord_base + minhap] = minhap;
#endif
#endif
                    hapfreq_arr[freq_base + new_id - 1] = 1;
                    int8_t* __restrict__ new_hap = &haplist_arr[seg_base + size_t(minhap - 1) * haplotype_stride];
                    findhap_haplotype_init::publish_row(new_hap, maxlen);
                    findhap_exact_detail::write_new_haplotype(
                        new_hap, len, maxlen, q0_0, q2_0, q0_1, q2_1);
                    candidate_index->append_known(new_id, {q0_0, q2_0, q0_1, q2_1});
                }

                if (fnd == 2) break;
                if (j == sugnum + 1) starti = minhap;
                else minhap = 1;
            }

            // Final backsolve for 1st haplotype from 2nd haplotype in bitplanes
            const auto h2 = candidate_index->get_exact(found[1]);
            const uint64_t f0_0 = (g0_0 & h2.z0) | (g1_0 & h2.t0);
            const uint64_t f2_0 = (g2_0 & h2.t0) | (g1_0 & h2.z0);
            const uint64_t f0_1 = (g0_1 & h2.z1) | (g1_1 & h2.t1);
            const uint64_t f2_1 = (g2_1 & h2.t1) | (g1_1 & h2.z1);

            const auto h1 = candidate_index->get_exact(found[0]);
            if ((f0_0 & h1.t0) | (f2_0 & h1.z0) | (f0_1 & h1.t1) | (f2_1 & h1.z1))
                return genotype_changed;

            const uint64_t hk1_0 = h1.z0 | h1.t0, hk1_1 = h1.z1 | h1.t1;
            const uint64_t mz0 = f0_0 & ~hk1_0, mt0 = f2_0 & ~hk1_0;
            const uint64_t mz1 = f0_1 & ~hk1_1, mt1 = f2_1 & ~hk1_1;
            if (mz0 | mt0 | mz1 | mt1) {
                int8_t* __restrict__ hap1_wr = &haplist_arr[seg_base + size_t(found[0] - 1) * haplotype_stride];
                findhap_exact_detail::write_fills(hap1_wr, mz0, mt0, mz1, mt1);
                candidate_index->apply_fill(found[0], mz0, mt0, mz1, mt1);
            }
            return genotype_changed;
        }
    }
#endif

    // Unindexed (<16 loci or <64 rows) and arbitrary-byte fallback path.
    int8_t short_segment[128];
    int short_fill[128], short_conflict[128];
    int8_t* __restrict__ segment = short_segment;
    int* __restrict__ fill_arr = short_fill;
    int* __restrict__ conflict_arr = short_conflict;
    if (len > 128) {
        static thread_local std::vector<int8_t> segment_storage;
        static thread_local std::vector<int> fill_storage, conflict_storage;
        if (segment_storage.size() < (size_t)len) {
            segment_storage.resize(len);
            fill_storage.resize(len);
            conflict_storage.resize(len);
        }
        segment = segment_storage.data();
        fill_arr = fill_storage.data();
        conflict_arr = conflict_storage.data();
    }
    int check = 0, fnd = 0, minhap = 1, minfreq;
    bool genotype_changed = false;
    int starti, stopi, startj, ii, hold, miss, conflicts;

#if FINDHAP_POP_VECTOR_SEGMENT || defined(__ARM_NEON)
    check = findhap_population::normalise(storeseg, segment, len);
#else
    for (int l = 0; l < len; l++) {
        segment[l] = storeseg[l];
        if (segment[l] == 5) segment[l] = 1;
        if (segment[l] != 1) check++;
    }
#endif
    short18_CandidateIndex::Signature signature;
    if (candidate_index) signature = candidate_index->encode(segment);

    starti = 1;
    if constexpr (SWITCH_VAL == 0) {
        startj = 1;
    } else {
        startj = sugnum + 1;
    }

    found[0] = 0;
    found[1] = 0;

    for (int j = startj; j <= sugnum + 2; j++) {
        if (j <= sugnum) {
            if (suggest[j - 1] > 0) {
                starti = suggest[j - 1];
                stopi = suggest[j - 1];
                if (fnd == 1 && j <= sugnum / 2) continue;
            } else {
                continue;
            }
        } else {
            if (j == sugnum + 1) starti = 1;
            stopi = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
        }

        minfreq = 99999999;
#if FINDHAP_USE_ORDERED
        short18_ActiveOrderedLookup* ordered = nullptr;
        if (candidate_index && j > sugnum) {
            const bool batch = !candidate_index->exact_planes() &&
                (SWITCH_VAL == 1 || (errate * check >= 0 && errate * check < 1)) &&
                __builtin_popcountll(signature.zero | signature.two) >= 4;
            // A strict scalar hit can promote an appended row into the
            // indexed prefix. Synchronise before any such change of order.
            if (batch || (SWITCH_VAL == 1 && starti < stopi && candidate_index->has_ordered() &&
                          candidate_index->ordered_count() != stopi)) {
                auto* prepared = candidate_index->ordered(order_arr + ord_base, hapfreq_arr + freq_base,
                                                          stopi, SWITCH_VAL == 1
#ifdef FINDHAP_LOW_MEMORY
                                                          , maxhap
#endif
                                                          );
                if (batch) ordered = prepared;
            }
        }
#endif
        // The optional clock covers the exact search and its acceptance work.
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
        const turbohap_reporting::StandardIndexTrace::Search fallback_search(
            candidate_index && !ordered && j > sugnum && starti <= stopi
                ? candidate_index->fallback_trace() : nullptr);
#endif
        const float limit_f = errate * check;
        const bool zero_only = (SWITCH_VAL == 1) || (limit_f >= 0.0f && limit_f < 1.0f);

        for (int i = starti; i <= stopi; i++) {
#if FINDHAP_USE_ORDERED
            int previous_minhap = 0;
            if (ordered) {
                i = ordered->next(i, stopi, signature.zero, signature.two);
                if (i > stopi) break;
            }
#endif
            if (j <= sugnum) {
                ii = i;
            } else {
                ii = order_arr[ord_base + i];
                if (ii == 0) continue;
            }

            const size_t freq_idx = freq_base + (ii - 1);
            if constexpr (SWITCH_VAL == 1) {
                if (
#if FINDHAP_USE_ORDERED
                    !ordered &&
#endif
                    hapfreq_arr[freq_idx] < minfreq) {
                    minfreq = hapfreq_arr[freq_idx];
                    minhap = i;
                }
            }
            miss = 0;
            conflicts = 0;
            const int8_t* hap_ptr = &haplist_arr[seg_base + (ii - 1) * haplotype_stride];

            if (candidate_index
#if FINDHAP_USE_ORDERED && !FINDHAP_ORDERED_RECHECK
                && !ordered
#endif
            ) {
                const uint64_t bits = candidate_index->conflicts(signature, ii);
                if constexpr (SWITCH_VAL == 1) {
                    if (bits) goto label_50;
                } else {
                    if (__builtin_popcountll(bits) > limit_f) goto label_50;
                }
            }

            if (candidate_index && candidate_index->full_count(signature, ii, conflicts))
                goto population_counted;
#if FINDHAP_POP_COMPLETE
            if (candidate_index && candidate_index->complete(signature, ii)) {
                conflicts = __builtin_popcountll(candidate_index->conflicts(signature, ii));
                goto population_counted;
            }
#endif
            conflicts = 0;
#ifdef __ARM_NEON
            if (zero_only) {
                if (len >= 16) {
                    const uint8x16_t v_one = vdupq_n_u8(1);
                    int l = 0;
                    for (; l + 16 <= len; l += 16) {
                        const uint8x16_t abd = vreinterpretq_u8_s8(
                            vabdq_s8(vld1q_s8(segment + l), vld1q_s8(hap_ptr + l)));
                        if (vmaxvq_u8(vcgtq_u8(abd, v_one)) != 0) goto label_50;
                    }
                    if (l < len) {
                        const uint8x16_t abd = vreinterpretq_u8_s8(
                            vabdq_s8(vld1q_s8(segment + len - 16), vld1q_s8(hap_ptr + len - 16)));
                        if (vmaxvq_u8(vcgtq_u8(abd, v_one)) != 0) goto label_50;
                    }
                } else if (len >= 8) {
                    const uint8x8_t v_one8 = vdup_n_u8(1);
                    const uint8x8_t a0 = vreinterpret_u8_s8(
                        vabd_s8(vld1_s8(segment), vld1_s8(hap_ptr)));
                    const uint8x8_t a1 = vreinterpret_u8_s8(
                        vabd_s8(vld1_s8(segment + len - 8), vld1_s8(hap_ptr + len - 8)));
                    const uint8x8_t m = vorr_u8(vcgt_u8(a0, v_one8), vcgt_u8(a1, v_one8));
                    if (vget_lane_u64(vreinterpret_u64_u8(m), 0) != 0) goto label_50;
                } else if (len >= 4) {
                    uint32_t s_lo, s_hi, h_lo, h_hi;
                    std::memcpy(&s_lo, segment, 4);
                    std::memcpy(&s_hi, segment + len - 4, 4);
                    std::memcpy(&h_lo, hap_ptr, 4);
                    std::memcpy(&h_hi, hap_ptr + len - 4, 4);
                    const int8x8_t sv = vreinterpret_s8_u64(
                        vcreate_u64(uint64_t(s_lo) | (uint64_t(s_hi) << 32)));
                    const int8x8_t hv = vreinterpret_s8_u64(
                        vcreate_u64(uint64_t(h_lo) | (uint64_t(h_hi) << 32)));
                    const uint8x8_t m = vcgt_u8(vreinterpret_u8_s8(vabd_s8(sv, hv)), vdup_n_u8(1));
                    if (vget_lane_u64(vreinterpret_u64_u8(m), 0) != 0) goto label_50;
                } else {
                    int bad = 0;
                    for (int l = 0; l < len; ++l) bad |= (std::abs(segment[l] - hap_ptr[l]) > 1);
                    if (bad) goto label_50;
                }
            } else {
                int l = 0;
                const uint8x16_t v_one = vdupq_n_u8(1);
                const int vector_end = len - len % 16;
                while (l < vector_end) {
                    constexpr int block_size = SWITCH_VAL == 0 ? 32 : 4096;
                    const int block_end = l + std::min(vector_end - l, block_size);
                    uint16x8_t v_acc = vdupq_n_u16(0);
                    for (; l < block_end; l += 16) {
                        int8x16_t s = vld1q_s8(segment + l);
                        int8x16_t h = vld1q_s8(hap_ptr + l);
                        uint8x16_t abd = vreinterpretq_u8_s8(vabdq_s8(s, h));
                        uint8x16_t mask = vcgtq_u8(abd, v_one);
                        uint8x16_t ones = vshrq_n_u8(mask, 7);
                        v_acc = vpadalq_u8(v_acc, ones);
                    }
                    conflicts += (int)vaddvq_u32(vpaddlq_u16(v_acc));
                    if (conflicts > limit_f) goto label_50;
                }
                for (; l < len; l++) {
                    conflicts += (std::abs(segment[l] - hap_ptr[l]) > 1);
                }
            }
#elif FINDHAP_POP_CONFLICT_BACKEND
            conflicts = findhap_simd::scan<SWITCH_VAL, FINDHAP_POP_CONFLICT_BACKEND>(
                segment, hap_ptr, len, limit_f);
            if (conflicts < 0) goto label_50;
#else
            for (int begin = 0; begin < len;) {
                const int end = begin + std::min(len - begin, 32);
                #pragma omp simd reduction(+:conflicts)
                for (int l = begin; l < end; l++) {
                    conflicts += (std::abs(segment[l] - hap_ptr[l]) > 1);
                }
                if constexpr (SWITCH_VAL == 1) {
                    if (conflicts > 0) goto label_50;
                }
                if (conflicts > limit_f) goto label_50;
                begin = end;
            }
#endif

        population_counted:
            if constexpr (SWITCH_VAL == 1) {
                if (conflicts > 0) goto label_50;
            }
            if (conflicts > limit_f) goto label_50;

            if (conflicts == 0) {
                int exact_count;
                if (candidate_index && candidate_index->full_count(signature, ii, exact_count)) {
                    miss = candidate_index->full_fill(signature, ii, fill_arr);
                } else {
                    for (int l = 0; l < len; l++) {
                        if (hap_ptr[l] == 1 && segment[l] != 1) {
                            fill_arr[miss] = l;
                            miss++;
                        }
                    }
                }
            } else {
                conflicts = 0;
                for (int l = 0; l < len; l++) {
                    if (std::abs(segment[l] - hap_ptr[l]) > 1) {
                        conflict_arr[conflicts] = l;
                        conflicts++;
                        if (conflicts > errate * (check - miss)) goto label_50;
                    } else {
                        if (hap_ptr[l] == 1 && segment[l] != 1) {
                            fill_arr[miss] = l;
                            miss++;
                        }
                    }
                }
            }

            if (check - miss == 0 && check > 0) continue;
#if FINDHAP_USE_ORDERED
            if constexpr (SWITCH_VAL == 1)
                if (ordered) ordered->minimum(starti, i, minfreq, minhap);
            previous_minhap = minhap;
#endif
            if (conflicts > 0) {
                genotype_changed = true;
                for (int m = 0; m < conflicts; m++) {
                    storeseg[conflict_arr[m]] = 5;
                }
            }
            if (miss > 0) {
                int8_t* __restrict__ hap_wr = &haplist_arr[seg_base + (ii - 1) * haplotype_stride];
                for (int m = 0; m < miss; m++) {
                    hap_wr[fill_arr[m]] = segment[fill_arr[m]];
                }
                if (candidate_index) candidate_index->refresh(ii, hap_wr);
            }
            fnd++;
            found[fnd - 1] = ii;
            hapfreq_arr[freq_idx]++;
            check = 0;
#if FINDHAP_POP_VECTOR_SEGMENT || defined(__ARM_NEON)
            check = findhap_population::backsolve(segment, hap_ptr, storeseg, len);
#else
            for (int l = 0; l < len; l++) {
                segment[l] = 2 * segment[l] - hap_ptr[l];
                if (storeseg[l] == 5) segment[l] = 1;
                if (segment[l] != 1) check++;
            }
#endif
            if (candidate_index && fnd < 2) signature = candidate_index->encode(segment);
            if constexpr (SWITCH_VAL == 1) {
                if (hapfreq_arr[freq_idx] >
                    hapfreq_arr[freq_base + order_arr[ord_base + minhap] - 1]) {
                    hold = order_arr[ord_base + minhap];
                    order_arr[ord_base + minhap] = order_arr[ord_base + i];
                    order_arr[ord_base + i] = hold;
                } else {
                    minhap = i;
                }
            } else {
                minhap = i;
            }
#if FINDHAP_USE_ORDERED
            if (candidate_index) {
                if constexpr (SWITCH_VAL == 1) {
                    if (j > sugnum) candidate_index->changed_positions(i, previous_minhap);
                    else candidate_index->frequency_changed(ii);
                } else {
                    candidate_index->frequency_changed(ii);
                }
            }
#endif
            goto label_75;
        label_50:
            continue;
        }
        if (j > sugnum) {
            fnd++;
            nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE]++;
            found[fnd - 1] = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
            minhap = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
            if (nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE] > maxhap)
                haplotype_capacity_error(maxhap, seg);
#if FINDHAP_LIBRARY_METADATA
#if FINDHAP_METADATA_CHUNK > 1
            if ((minhap-1)%FINDHAP_METADATA_CHUNK==0) {
                const int end=minhap+std::min(maxhap-minhap,FINDHAP_METADATA_CHUNK-1);
                #pragma omp simd
                for(int position=minhap;position<=end;++position)order_arr[ord_base+position]=position;
            }
#else
            order_arr[ord_base + minhap]=minhap;
#endif
#endif
            hapfreq_arr[freq_base + nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE] - 1] = 1;
            int8_t* __restrict__ new_hap = &haplist_arr[seg_base + (minhap - 1) * haplotype_stride];
            findhap_haplotype_init::publish_row(new_hap, maxlen);
            for (int l = 0; l < len; l++) {
                new_hap[l] = segment[l];
            }
            for (int l = len; l < maxlen; l++) {
                new_hap[l] = 0;
            }
            if (candidate_index) candidate_index->refresh(nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE], new_hap);
        }
    label_75:
        if (fnd == 2) break;
        if (j == sugnum + 1) {
            starti = minhap;
        } else {
            minhap = 1;
        }
    }

    {
        const int8_t* __restrict__ hap2 = &haplist_arr[seg_base + (found[1] - 1) * haplotype_stride];
        for (int l = 0; l < len; l++) {
            if (storeseg[l] == 5 || hap2[l] == 1) {
                segment[l] = 1;
            } else {
                segment[l] = 2 * storeseg[l] - hap2[l];
            }
        }
    }
    {
        const int8_t* hap1 = &haplist_arr[seg_base + (found[0] - 1) * haplotype_stride];
#if (FINDHAP_POP_FINAL_SCAN_NEON && defined(__ARM_NEON)) || FINDHAP_POP_FINAL_SCAN_X86
        if (!findhap_population::final_fill_positions(segment,hap1,len,fill_arr,miss))
            return genotype_changed;
#else
        miss = 0;
        for (int l = 0; l < len; l++) {
            if (std::abs(segment[l] - hap1[l]) > 1) {
                return genotype_changed;
            } else {
                if (hap1[l] == 1 && segment[l] != 1) {
                    miss++;
                    fill_arr[miss - 1] = l;
                }
            }
        }
#endif
        if (miss > 0) {
            int8_t* __restrict__ hap1_wr = &haplist_arr[seg_base + (found[0] - 1) * haplotype_stride];
            for (int m = 0; m < miss; m++) {
                hap1_wr[fill_arr[m]] = segment[fill_arr[m]];
            }
            if (candidate_index) candidate_index->refresh(found[0], hap1_wr);
        }
    }
    return genotype_changed;
}

// The same machine code and panel positions serve both sides of the comparison.
#if !FINDHAP_USE_ORDERED || !FINDHAP_ORDERED_RECHECK
#error "Deeper screen requires ordered lookup with recheck"
#endif
// Fixed private policy for this comparison, using each segment's actual length.
static constexpr float deep19_limit = 4.0f;
#ifdef FINDHAP_LOW_MEMORY
static constexpr int one_end19 = 299;
static constexpr int panel_cap19 = 2;
#else
static constexpr int one_end19 = 265;
static constexpr int panel_cap19 = 6;
#endif
static constexpr int first_six20 = 801;
static inline bool one_only19(int length){return length>128 && length<=one_end19;}
static inline bool six20(int length){
#ifdef FINDHAP_LOW_MEMORY
    (void)length;
    return false;
#else
    return panel_cap19==6 && length>=first_six20;
#endif
}
// listhap — Find haplotype from list (port of subroutine listhap)
// ============================================================================

// The ordered lookup can access order and frequency storage through views
// retained across calls, including calls that bypass lookup preparation.
template <int SWITCH_VAL>
static bool listhap(int8_t* __restrict__ storeseg, int8_t* __restrict__ haplist_arr, int* hapfreq_arr,
    int* order_arr, int* __restrict__ suggest, int len, int maxlen, int* __restrict__ nhap_arr,
    int maxhap, int seg, int maxseg, int* __restrict__ found, float errate,
    CandidateIndex* candidate_index = nullptr) {

    const int sugnum = 16;
    // Keep the original stack storage for short segments. Longer segments use
    // reusable worker-local storage; the actual length bounds every access.
    int8_t short_segment[128];
    int short_fill[128], short_conflict[128];
    int8_t* __restrict__ segment = short_segment;
    int* __restrict__ fill_arr = short_fill;
    int* __restrict__ conflict_arr = short_conflict;
    if (len > 128) {
        static thread_local std::vector<int8_t> segment_storage;
        static thread_local std::vector<int> fill_storage, conflict_storage;
        if (segment_storage.size() < (size_t)len) {
            segment_storage.resize(len);
            fill_storage.resize(len);
            conflict_storage.resize(len);
        }
        segment = segment_storage.data();
        fill_arr = fill_storage.data();
        conflict_arr = conflict_storage.data();
    }
    int check = 0, fnd = 0, minhap = 1, minfreq;
    bool genotype_changed = false;
    int starti, stopi, startj, ii, hold, miss, conflicts;

    // Pre-compute the base offset for this segment's haplist slice
    // haplist(l, hap, seg) → ((seg-1)*maxhap + (hap-1))*maxlen + (l-1)
    // For a given seg, the base is (seg-1)*maxhap*maxlen
    const size_t haplotype_stride = maxlen;
    const size_t seg_base = ((size_t)seg - 1) * maxhap * haplotype_stride;
    // For hapfreq(hap, seg) → (seg-1)*maxhap + (hap-1)
    const size_t freq_base = ((size_t)seg - 1) * maxhap;
    // For order(i, seg) → (seg-1)*(maxhap+1) + i
    const size_t ord_base = ((size_t)seg - 1) * (maxhap + 1);

    // Set missing SNP to 1
#if FINDHAP_POP_VECTOR_SEGMENT
    check = findhap_population::normalise(storeseg, segment, len);
#else
    for (int l = 0; l < len; l++) {
        segment[l] = storeseg[l];
        if (segment[l] == 5) segment[l] = 1;
        if (segment[l] != 1) check++;
    }
#endif
    CandidateIndex::Signature signature;
    if (candidate_index) signature = candidate_index->encode(segment);

    starti = 1;
    // Use suggested haps if locations not switching
    if constexpr (SWITCH_VAL == 0) {
        startj = 1;
    } else {
        startj = sugnum + 1;
    }

    found[0] = 0;
    found[1] = 0;

    // Find 2 haplotypes
    for (int j = startj; j <= sugnum + 2; j++) {
        if (j <= sugnum) {
            // Parent or grandparent haplotypes
            if (suggest[j - 1] > 0) {
                starti = suggest[j - 1];
                stopi = suggest[j - 1];
                // First parent already found
                if (fnd == 1 && j <= sugnum / 2) continue;
            } else {
                continue;
            }
        } else {
            // Population haplotypes
            if (j == sugnum + 1) starti = 1;
            stopi = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
        }

        minfreq = 99999999;
#if FINDHAP_USE_ORDERED
        // Conservative per-query bound. Switching still admits no conflicts.
        // Batch the original first mask at three. Four or more stay individual.
        const float screen_bound = SWITCH_VAL == 1 ? 0.0f : errate * check;
        ActiveOrderedLookup* ordered = nullptr;
        if (candidate_index && j > sugnum) {
            const bool batch = screen_bound >= 0 && screen_bound < 4 &&
                __builtin_popcountll(signature.zero | signature.two) >= 4;
            // A strict scalar hit can promote an appended row into the
            // indexed prefix. Synchronise before any such change of order.
            if (batch || (SWITCH_VAL == 1 && starti < stopi && candidate_index->has_ordered() &&
                          candidate_index->ordered_count() != stopi)) {
                auto* prepared = candidate_index->ordered(order_arr + ord_base, hapfreq_arr + freq_base,
                                                          stopi, SWITCH_VAL == 1
#ifdef FINDHAP_LOW_MEMORY
                                                          , maxhap
#endif
                                                          );
                if (batch) ordered = prepared;
            }
        }
#endif
        // The optional clock covers the exact search and its acceptance work.
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
        const turbohap_reporting::StandardIndexTrace::Search fallback_search(
            candidate_index && !ordered && j > sugnum && starti <= stopi
                ? candidate_index->fallback_trace() : nullptr);
#endif
        // Search list in frequency order
        for (int i = starti; i <= stopi; i++) {
#if FINDHAP_USE_ORDERED
            int previous_minhap = 0;
            if (ordered) {
                i = ordered->next(i, stopi, signature.zero, signature.two,
                                  static_cast<unsigned>(screen_bound));
                if (i > stopi) break;
            }
#endif
            if (j <= sugnum) {
                ii = i;
            } else {
                ii = order_arr[ord_base + i];
                if (ii == 0) continue;
            }

            const size_t freq_idx = freq_base + (ii - 1);
            if (
#if FINDHAP_USE_ORDERED
                !ordered &&
#endif
                hapfreq_arr[freq_idx] < minfreq) {
                minfreq = hapfreq_arr[freq_idx];
                minhap = i;
            }
            miss = 0;
            conflicts = 0;
            // This view reads the row before and after the fill block.
            const int8_t* hap_ptr = &haplist_arr[seg_base + (ii - 1) * haplotype_stride];

            // Keep minfreq/minhap bookkeeping even for filtered candidates.
            // This only rejects a proven conflict excess; survivors still use
            // the unchanged full scan and position-dependent acceptance rule.
            if (candidate_index
#if FINDHAP_USE_ORDERED && !FINDHAP_ORDERED_RECHECK
                && !ordered
#endif
            ) {
                const uint64_t bits = candidate_index->conflicts(signature, ii);
#if FINDHAP_USE_ORDERED
                if (ordered && screen_bound < deep19_limit && candidate_index->extended17()) {
                    if (candidate_index->excess17<SWITCH_VAL==1>(signature,ii,bits,
                            static_cast<unsigned>(screen_bound))) goto label_50;
                } else
#endif
                if constexpr (SWITCH_VAL == 1) {
                    if (bits) goto label_50;
                } else {
                    if (__builtin_popcountll(bits) > errate * check) goto label_50;
                }
            }

#if FINDHAP_POP_FULL
            if (candidate_index && candidate_index->full_count(signature, ii, conflicts))
                goto population_counted;
#endif
#if FINDHAP_POP_COMPLETE
            if (candidate_index && candidate_index->complete(signature, ii)) {
                conflicts = __builtin_popcountll(candidate_index->conflicts(signature, ii));
                goto population_counted;
            }
#endif
            // Phase 1: count conflicts in 16 signed-byte lanes with ARM NEON.
            // Explicit byte intrinsics avoid scalar C++ integer promotion.
            conflicts = 0;
#ifdef __ARM_NEON
            {
                int l = 0;
                const uint8x16_t v_one = vdupq_n_u8(1);
                const int vector_end = len - len % 16;
                while (l < vector_end) {
                    // Error-tolerant searches can reject once a partial count
                    // exceeds the same limit used by the complete count. The
                    // zero-error path already rejects on each conflicting vector.
                    constexpr int block_size = SWITCH_VAL == 0 ? 128 : 4096;
                    const int block_end = l + std::min(vector_end - l, block_size);
                    uint16x8_t v_acc = vdupq_n_u16(0);
                    for (; l < block_end; l += 16) {
                        int8x16_t s = vld1q_s8(segment + l);
                        int8x16_t h = vld1q_s8(hap_ptr + l);
                        uint8x16_t abd = vreinterpretq_u8_s8(vabdq_s8(s, h));
                        uint8x16_t mask = vcgtq_u8(abd, v_one);
                        if constexpr (SWITCH_VAL == 1) {
                            if (vmaxvq_u8(mask) != 0) goto label_50;
                        }
                        uint8x16_t ones = vshrq_n_u8(mask, 7);
                        v_acc = vpadalq_u8(v_acc, ones);
                    }
                    conflicts += (int)vaddvq_u32(vpaddlq_u16(v_acc));
                    if constexpr (SWITCH_VAL == 0) {
                        if (conflicts > errate * check) goto label_50;
                    }
                }
                for (; l < len; l++) {                          // scalar tail
                    conflicts += (std::abs(segment[l] - hap_ptr[l]) > 1);
                }
            }
#elif FINDHAP_POP_CONFLICT_BACKEND
            // Use the same signed, saturating byte predicate already qualified
            // for x86 crossover masks. Rejected candidates never reach the
            // unchanged acceptance/fill pass; survivors retain exact counts.
            conflicts = findhap_simd::scan<SWITCH_VAL, FINDHAP_POP_CONFLICT_BACKEND>(
                segment, hap_ptr, len, errate * check);
            if (conflicts < 0) goto label_50;
#else
            for (int begin = 0; begin < len;) {
                const int end = begin + std::min(len - begin, 32);
                #pragma omp simd reduction(+:conflicts)
                for (int l = begin; l < end; l++) {
                    conflicts += (std::abs(segment[l] - hap_ptr[l]) > 1);
                }
                if constexpr (SWITCH_VAL == 1) {
                    if (conflicts > 0) goto label_50;
                }
                if (conflicts > errate * check) goto label_50;
                begin = end;
            }
#endif

#if FINDHAP_POP_COMPLETE || FINDHAP_POP_FULL
        population_counted:
#endif
            // Quick reject: most candidates fail here
            if constexpr (SWITCH_VAL == 1) {
                if (conflicts > 0) goto label_50;
            }
            if (conflicts > errate * check) goto label_50;

            // Phase 2: reuse the complete zero-conflict result. We still
            // collect missing loci in order and apply every original update.
            // Nonzero conflicts retain the position-dependent reference test.
            if (conflicts == 0) {
#if FINDHAP_POP_FULL >= 2
                int exact_count;
                if (candidate_index && candidate_index->full_count(signature, ii, exact_count)) {
                    miss = candidate_index->full_fill(signature, ii, fill_arr);
                } else
#endif
                for (int l = 0; l < len; l++) {
                    if (hap_ptr[l] == 1 && segment[l] != 1) {
                        fill_arr[miss] = l;
                        miss++;
                    }
                }
            } else {
                conflicts = 0;
                for (int l = 0; l < len; l++) {
                    if (std::abs(segment[l] - hap_ptr[l]) > 1) {
                        conflict_arr[conflicts] = l;
                        conflicts++;
                        // Later missing loci must not reject a match already
                        // accepted at the last conflicting locus.
                        if (conflicts > errate * (check - miss)) goto label_50;
                    } else {
                        if (hap_ptr[l] == 1 && segment[l] != 1) {
                            fill_arr[miss] = l;
                            miss++;
                        }
                    }
                }
            }

            // No checkable loci
            if (check - miss == 0 && check > 0) continue;
#if FINDHAP_USE_ORDERED
            // Skipped candidates still determine the legacy frequency minimum.
            // Query before incrementing the accepted haplotype's frequency.
            if constexpr (SWITCH_VAL == 1)
                if (ordered) ordered->minimum(starti, i, minfreq, minhap);
            previous_minhap = minhap;
#endif
            // Whole segment equals haplotype
            if (conflicts > 0) {
                // Set conflicts to missing
                genotype_changed = true;
                for (int m = 0; m < conflicts; m++) {
                    storeseg[conflict_arr[m]] = 5;
                }
            }
            if (miss > 0) {
                // Fill missing values in haplotype list
                int8_t* __restrict__ hap_wr = &haplist_arr[seg_base + (ii - 1) * haplotype_stride];
                for (int m = 0; m < miss; m++) {
                    hap_wr[fill_arr[m]] = segment[fill_arr[m]];
                }
                if (candidate_index) candidate_index->refresh(ii, hap_wr);
            }
            // Location of matching haplotype
            fnd++;
            found[fnd - 1] = ii;
            hapfreq_arr[freq_idx]++;
            check = 0;
            // Backsolve for other haplotype
#if FINDHAP_POP_VECTOR_SEGMENT
            check = findhap_population::backsolve(segment, hap_ptr, storeseg, len);
#else
            for (int l = 0; l < len; l++) {
                segment[l] = 2 * segment[l] - hap_ptr[l];
                if (storeseg[l] == 5) segment[l] = 1;
                if (segment[l] != 1) check++;
            }
#endif
            if (candidate_index && fnd < 2) signature = candidate_index->encode(segment);
            // Switch order if more frequent
            if constexpr (SWITCH_VAL == 1) {
                // Population startup has a dense active order prefix.
                if (hapfreq_arr[freq_idx] >
                    hapfreq_arr[freq_base + order_arr[ord_base + minhap] - 1]) {
                    hold = order_arr[ord_base + minhap];
                    order_arr[ord_base + minhap] = order_arr[ord_base + i];
                    order_arr[ord_base + i] = hold;
                } else {
                    minhap = i;
                }
            } else {
                minhap = i;
            }
#if FINDHAP_USE_ORDERED
            if (candidate_index) {
                if constexpr (SWITCH_VAL == 1) {
                    if (j > sugnum) candidate_index->changed_positions(i, previous_minhap);
                    else candidate_index->frequency_changed(ii);
                } else {
                    candidate_index->frequency_changed(ii);
                }
            }
#endif
            goto label_75;
        label_50:
            continue;
        }
        // No matching haplotype
        if (j > sugnum) {
            fnd++;
            nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE]++;
            found[fnd - 1] = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
            minhap = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
            if (nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE] > maxhap)
                haplotype_capacity_error(maxhap, seg);
#if FINDHAP_LIBRARY_METADATA
            // Only this new order slot was previously unpublished. Existing
            // frequency-order swaps cannot have reached it.
#if FINDHAP_METADATA_CHUNK > 1
            if ((minhap-1)%FINDHAP_METADATA_CHUNK==0) {
                const int end=minhap+std::min(maxhap-minhap,FINDHAP_METADATA_CHUNK-1);
                #pragma omp simd
                for(int position=minhap;position<=end;++position)order_arr[ord_base+position]=position;
            }
#else
            order_arr[ord_base + minhap]=minhap;
#endif
#endif
            hapfreq_arr[freq_base + nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE] - 1] = 1;
            // Store new haplotype
            int8_t* __restrict__ new_hap = &haplist_arr[seg_base + (minhap - 1) * haplotype_stride];
            findhap_haplotype_init::publish_row(new_hap, maxlen);
            for (int l = 0; l < len; l++) {
                new_hap[l] = segment[l];
            }
            for (int l = len; l < maxlen; l++) {
                new_hap[l] = 0;
            }
            if (candidate_index) candidate_index->refresh(nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE], new_hap);
        }
    label_75:
        // Starting location for next search
        if (fnd == 2) break;
        if (j == sugnum + 1) {
            starti = minhap;
        } else {
            minhap = 1;
        }
    }

    // Backsolve for 1st from 2nd haplotype
    {
        const int8_t* __restrict__ hap2 = &haplist_arr[seg_base + (found[1] - 1) * haplotype_stride];
        for (int l = 0; l < len; l++) {
            if (storeseg[l] == 5 || hap2[l] == 1) {
                segment[l] = 1;
            } else {
                segment[l] = 2 * storeseg[l] - hap2[l];
            }
        }
    }
    // Check for opposite homozygotes in 1st hap
    {
        const int8_t* hap1 = &haplist_arr[seg_base + (found[0] - 1) * haplotype_stride];
#if (FINDHAP_POP_FINAL_SCAN_NEON && defined(__ARM_NEON)) || FINDHAP_POP_FINAL_SCAN_X86
        if (!findhap_population::final_fill_positions(segment,hap1,len,fill_arr,miss))
            return genotype_changed;
#else
        miss = 0;
        for (int l = 0; l < len; l++) {
            if (std::abs(segment[l] - hap1[l]) > 1) {
                return genotype_changed;
            } else {
                if (hap1[l] == 1 && segment[l] != 1) {
                    miss++;
                    fill_arr[miss - 1] = l;
                }
            }
        }
#endif
        // Fill missing values in 1st haplotype
        if (miss > 0) {
            int8_t* __restrict__ hap1_wr = &haplist_arr[seg_base + (found[0] - 1) * haplotype_stride];
            for (int m = 0; m < miss; m++) {
                hap1_wr[fill_arr[m]] = segment[fill_arr[m]];
            }
            if (candidate_index) candidate_index->refresh(found[0], hap1_wr);
        }
    }
    return genotype_changed;
}

// ============================================================================
// MAIN PROGRAM
// ============================================================================

#if TURBOHAP_NATIVE_ICE_LAKE
template<typename HaplotypeId, bool MayUsePriors = true>
#else
template<typename HaplotypeId>
#endif
static int run_findhap(int argc, char* argv[], const findhap::Options& options) {
    using InheritanceCode = findhap::inheritance::Code;
#if FINDHAP_PACKED_INHERITANCE
    // Both parent roles are written by the same segment owner before
    // chromosome orientation and output can access the pair.
    using InheritancePair = findhap::inheritance::NibblePair;
#else
    using InheritancePair = findhap::inheritance::BytePair;
#endif
    // ---- Allocatable arrays (will be allocated after sizes are known) ----
    std::unique_ptr<float[]> freq, basefreq, curfreq;
    std::unique_ptr<float[]> linkREL, patREL;
    std::unique_ptr<int8_t[]> genotype, genovec;
    std::unique_ptr<int8_t[]> haplotype;
    std::unique_ptr<int[]> prog, gprog, pntloc;
    std::unique_ptr<int[]> phaps;
    std::unique_ptr<int[]> ped, chiplist_arr;
    std::unique_ptr<int[]> loclist, chiplen, called;
    std::unique_ptr<int[]> animkey, nhap_arr, missall, keyvec;
    std::unique_ptr<int[]> listeqn, ids, eqns, missadd;
    std::unique_ptr<int[]> startloc, prevstartloc;
    std::unique_ptr<int[]> len_arr, prevlen, chro, chromosome_slot, chip_arr;
    std::unique_ptr<uint8_t[]> high;
    std::unique_ptr<int[]> startseg, stopseg, proghaps;
    std::unique_ptr<int[]> nfreq, ofreq, sumfreq_arr, birth;
    std::unique_ptr<int[]> bfreq, cfreq, sumbase, sumcurr;
    std::unique_ptr<char[]> sexv;
    std::unique_ptr<InheritancePair[]> patmat;
    // These arrays contain only zero or segment-local IDs bounded by maxhap.
    // Animal indices, counts, frequency arithmetic and search remain int.
    std::unique_ptr<HaplotypeId[]> keephap, fromprog;
    findhap::PhaseBuffer<HaplotypeId> historical_typed_assignments;
    std::vector<int> historical_typed_animals;
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
    std::vector<int> untyped_animals, untyped_snapshot_row;
#endif
    findhap::PhaseBuffer<HaplotypeId> prevkeephap;
#if FINDHAP_SPLIT_TYPED_SNAPSHOT
    findhap::PhaseBuffer<HaplotypeId> prev_typed_assignments;
    std::vector<int> previous_row;
    int previous_typed_rows = 0, previous_untyped_rows = 0;
#endif
#if FINDHAP_HAPLIST_INIT == 3
    findhap_haplotype_init::MappedLibrary haplist_arr;
    findhap::PhaseBuffer<int8_t> prevhaplist;
#else
    std::unique_ptr<int8_t[]> haplist_arr;
    findhap::PhaseBuffer<int8_t> prevhaplist;
#endif
    std::vector<size_t> prevhap_offsets;
    std::unique_ptr<int8_t[]> hapseg_arr;
#if FINDHAP_LIBRARY_METADATA
    findhap_haplotype_metadata::Array hapfreq_arr,order_arr;
#else
    std::unique_ptr<int[]> hapfreq_arr, order_arr;
#endif
    // Cache arrays
    std::unique_ptr<ActiveGenotypeCache> genotype_cache;
    std::unique_ptr<int[]> cache_chipn, cache_id, cache_loc;
    std::unique_ptr<int[]> cache_anml_idx;
    std::unique_ptr<int[]> cache_called_cnt, cache_eqns_nn;
    int cache_ngen;

    // Scalar variables
    int l, i, j, k, n, m, ii, maxnhap = 0, maxnseg, ngen, nprior = 0;
    int baseyr, curryr, today, nbase, step, steps, genout, listout;
    int n15, n16, n25, n31, switch_val, seg, segs, maxseg, Xseg, hapout, damout;
    int length, maxlen, minlen, prevmaxlen, maxn, found[2], known;
    int hapswap, segfirst, seglast, chips, chipn, imputed, status;
    char cthrds[3] = {0};
    char chro1_s[3], chroN_s[3];
    char sex;
    int mosthap[4], mosthaps[4], search, usable;
    int maxped, loci, nloci, maxped2, mismatch, maxhap;
    int idnum;
    int prevseg, prevsegs;
    int n13, n13a, hold, cross_arr[2], ncross, pnthap[2], where_arr[2][2];
    int maxl, maxloci, missing, anmlmiss, high1, nhigh, nmed, pedx[2];
    int loc, locus, nped, iter, iter1, iters, suggest[16], agree;
    int pstep, psegs, haplen, haptot, totlen;
    int64_t nped1;
    int nn, pnt, pnt1, pnt2, pnts, grdpnt, bday, nadd, nmale, ndrop;
    int XChrom, match_arr[2][2], matches;
    int maxprog, maxpnt, hap[2];
    float corr2, lenratio, errate;
    float haptotal;
    double totfreq, hapfrq;
    int notfound;
#if TURBOHAP_NATIVE_ICE_LAKE
    bool exist, exist16, exist22;
#else
    bool exist, exist15, exist16, exist22;
#endif
    int gencode[6][6];
    int64_t genfreq[10];
    int threads, nthr;
    reject_event_result_collision();
    turbohap_reporting::Events report_events;
    report_events.phase("Input and workspace setup", "started");

    int* fields[] = {&iters, &XChrom, &maxlen, &minlen, &steps, &maxhap,
                     &hapout, &genout, &damout, &listout};
    for (size_t field = 0; field < options.controls.size(); ++field)
        *fields[field] = options.controls[field];
    errate = options.errate;
    if (turbohap_reporting::modern_stdout())
        turbohap_reporting::stdout_clock().print("Options: iterations %d; steps %d; maxhap %d; errate %.6f\n",
                                                iters, steps, maxhap, double(errate));
    if (maxlen < 1 || minlen < 1 || maxhap < 1 || steps < 1)
        input_error("segment lengths, maxhap and steps must be positive");
    if (maxhap == std::numeric_limits<int>::max())
        input_error("maxhap must leave room for the terminal index (maximum 2147483646)");
    legacy_printf("    iters,XChrom,maxlen,minlen,steps,maxhap,hapout,genout,damout,listout\n");
    legacy_printf("%7d%7d%7d%7d%7d%7d%7d%7d%7d%7d\n",
           iters, XChrom, maxlen, minlen, steps, maxhap, hapout, genout, damout, listout);
    legacy_printf("\n");
    char line[256];
    legacy_printf("%9.6f\n", errate);
    legacy_printf("    errate\n");
    legacy_printf("\n");

    // ------------------------------------------------------ Input data files
    FileHandle pedigree_file(fopen("pedigree.file", "r"), fclose);
    FileHandle genotype_file(fopen("genotypes.txt", "r"), fclose);
    FileHandle map_file(fopen("chromosome.data", "r"), fclose);
    FILE* fp10 = pedigree_file.get();
    FILE* fp13 = genotype_file.get();
    FILE* fp14 = map_file.get();
    if (!fp10 || !fp13 || !fp14) input_error("cannot open pedigree.file, genotypes.txt or chromosome.data for reading");
    configure_io_buffer(fp10); configure_io_buffer(fp13); configure_io_buffer(fp14);

    // Haplotype priors
#if TURBOHAP_NATIVE_ICE_LAKE
    const bool exist15 = MayUsePriors && std::filesystem::exists("hap.listpriors");
#else
    exist15 = std::filesystem::exists("hap.listpriors");
#endif
    exist16 = std::filesystem::exists("hap.foundpriors");
    exist22 = std::filesystem::exists("hap.Xseg");
    FileHandle hap_list_priors(exist15 ? fopen("hap.listpriors", "r") : nullptr, fclose);
    FileHandle hap_found_priors(exist16 ? fopen("hap.foundpriors", "r") : nullptr, fclose);
    FILE* fp15 = hap_list_priors.get();
    FILE* fp16 = hap_found_priors.get();
    configure_io_buffer(fp15); configure_io_buffer(fp16);
    prior_hot::BlockRecords library_records(fp15, input_error, "hap.listpriors");
    prior_hot::BlockRecords assignment_records(fp16, input_error, "hap.foundpriors");
    prior_study::NextStepReadAhead next_prior;

    if (exist15 && (!fp15 || !fp16 || !exist22))
        input_error("hap.listpriors requires readable hap.foundpriors and hap.Xseg");
    int prior_high1 = 0;
    if (exist15) {
        // Read the prior count before opening hap.Xseg as an output.
        FileHandle previous(fopen("hap.Xseg", "r"), fclose);
        if (!previous) input_error("cannot read prior hap.Xseg");
        prior_hot::BlockRecords summary(previous.get(), input_error, "hap.Xseg");
        std::string_view row;
        if (!summary.next(row)) prior_record_error("hap.Xseg", 1, "missing reference count");
        prior_high1 = prior_leading_integer(row, "hap.Xseg", 1);
        if (prior_high1 < 0) prior_record_error("hap.Xseg", 1, "negative reference count");
        if (!summary.next(row)) prior_record_error("hap.Xseg", 2, "missing X-segment boundary");
        if (prior_leading_integer(row, "hap.Xseg", 2) < 1)
            prior_record_error("hap.Xseg", 2, "invalid X-segment boundary");
        size_t line = 2;
        while (summary.next(row)) {
            ++line;
            if (!prior_only_space(row))
                prior_record_error("hap.Xseg", line, "unexpected extra summary record");
        }
    }

    // ---------------------------------------------------- Initialize variables
    baseyr = 19900101;
    today = 0;
    nbase = 0;
    missing = 5;

    // genotype code given 2 parent haplotype codes
    //           0 1 2   5
    int gc_init[6][6] = {
        {0,3,1,5,5,5},
        {3,5,4,5,5,5},
        {1,4,2,5,5,5},
        {5,5,5,5,5,5},
        {5,5,5,5,5,5},
        {5,5,5,5,5,5}
    };
    memcpy(gencode, gc_init, sizeof(gencode));
#if FINDHAP_OUTPUT_STREAMS
    alignas(64) uint8_t output_gencode[64] = {};
    for (int a = 0; a < 6; ++a)
        for (int b = 0; b < 6; ++b) output_gencode[6*a+b] = static_cast<uint8_t>(gencode[a][b]);
#endif

    // Default number of threads
    // Resolve once in the launcher before changing affinity. Standalone
    // engines retain the original OpenMP/argument semantics.
    {
        const auto request = findhap::engine_thread_request(argc, argv);
        nthr = request.openmp_limit;
        threads = request.effective;
    }
    if (argc > 1) legacy_printf("\n");

    legacy_printf(" Maximum number of processors set to    %d\n", threads);
    report_events.emit("run_start", 0, 0, 0, nullptr, 1, threads);
    legacy_printf(" Or set threads by command line argument: findhap 8\n");
    legacy_printf("\n");
    legacy_printf(" Number of processors available =       %d\n", nthr);
    legacy_printf(" Can be controlled using:  export OMP_NUM_THREADS=8\n");
    legacy_printf("\n");

    // ------------------------------------------- Get loci, chromes from chromosome.data
    loci = 0;
    // The external chromosome label is an identifier, not an array index.
    std::vector<int> chromosome_labels, loc1, locN;
    {
        findhap::input::MapReader map(fp14);
        findhap::input::MapRecord record;
        while (map.read(record)) {
            loci++;
            if (chromosome_labels.empty() || chromosome_labels.back() != record.chromosome) {
                chromosome_labels.push_back(record.chromosome);
                loc1.push_back(loci);
                locN.push_back(loci);
            } else {
                locN.back() = loci;
            }
            chips = record.chips;
        }
    }
    if (chromosome_labels.empty()) input_error("chromosome.data contains no markers");
    const int chromosome_count = int(chromosome_labels.size());
    const int last_chromosome_label = chromosome_labels.back();
    legacy_printf(" %d loci on %d chromosomes read from chromosome.data\n", loci, chromosome_count);
    rewind(fp14);
    const bool chromosome_processing = findhap::processing::by_chromosome;
    if (chromosome_processing && exist15 && chromosome_count > 1)
        input_error("chromosome processing needs a separate reference count per chromosome; "
                    "run each chromosome with its own prior files");
    if (XChrom == 0) XChrom = last_chromosome_label + 1;
    if (XChrom < last_chromosome_label) {
        char message[128];
        snprintf(message, sizeof(message), "configured X chromosome %d precedes the last mapped chromosome %d",
                 XChrom, last_chromosome_label);
        input_error(message);
    }

    // Allocate chromosome arrays
    std::vector<int64_t> physical_lengths(chromosome_count);
    startseg.reset(new int[chromosome_count]);
    stopseg.reset(new int[chromosome_count]);
    chiplist_arr.reset(new int[(size_t)loci * (chips + 2)]); // (loci, 0:chips+1) → loci*(chips+2)
    memset(chiplist_arr.get(), 0, (size_t)loci * ((size_t)chips + 2) * sizeof(int));
    loclist.reset(new int[(size_t)(chips + 1)]);
    chiplen.reset(new int[(size_t)(chips + 1)]);

    memset(chiplen.get(), 0, (chips + 1) * sizeof(int));
    maxloci = 0;
    int total_loci = loci;  // Save final loci count for array strides
    loci = 0;

    // --------------------------------------------------- Read chromosome.data
    {
    findhap::input::MapReader map(fp14);
    findhap::input::MapRecord record;
    const int expected_chips = chips;
    int map_slot = 0, first_position = 0;
    while (map.read(record)) {
        if (loci >= total_loci) input_error("chromosome.data changed while loading the map");
        if (loci == locN[map_slot]) ++map_slot;
        if (record.chips != expected_chips || record.chromosome != chromosome_labels[map_slot])
            input_error("chromosome.data changed while loading the map");
        nloci = record.within;
        loci++;
        if (loci == loc1[map_slot]) first_position = record.position;
        if (loci == locN[map_slot])
            physical_lengths[map_slot] = int64_t(record.position) - int64_t(first_position) + 1;
        for (chipn = 1; chipn <= chips; chipn++) {
            loclist[chipn - 1] = record.chip_loci[chipn - 1];
        }
        for (chipn = 1; chipn <= chips; chipn++) {
            if (loclist[chipn - 1] > 0) {
                // chiplist(loclist(chipn), chipn) = loci
                chiplist_arr[CHIPIDX(loclist[chipn - 1], chipn, total_loci)] = loci;
                chiplen[chipn - 1]++;
                if (chiplen[chipn - 1] != loclist[chipn - 1]) {
                    status_printf(" %d %d marker numbers disagree in chromosome.data, chip %d\n",
                           chiplen[chipn - 1], loclist[chipn - 1], chipn);
                    exit(1);
                }
            }
        }
        // chiplist(loci, 0) = loci; chiplist(loci, chips+1) = loci
        chiplist_arr[CHIPIDX(loci, 0, total_loci)] = loci;
        chiplist_arr[CHIPIDX(loci, chips + 1, total_loci)] = loci;
        maxloci = std::max(nloci, maxloci);
        maxl = 0;
        for (int c = 1; c <= chips; c++) maxl = std::max(maxl, chiplen[c - 1]);
    }
    if (loci != total_loci) input_error("chromosome.data changed while loading the map");
    }
    int64_t totlngth = 0;
    for (const int64_t length : physical_lengths) {
        if (length <= 0 || length > std::numeric_limits<int64_t>::max() - totlngth)
            input_error("physical length of chromosome.data is outside the supported range");
        totlngth += length;
    }
    const int64_t maxlngth = *std::max_element(physical_lengths.begin(), physical_lengths.end());
    legacy_printf("\n");
    legacy_printf(" %d missing genotype code\n", missing);

    // ----------------------------------------- Get maxped from pedigree.file
    maxped = 0;
    rewind(fp10);
    {
        findhap::PedigreeReader reader(fp10);
        findhap::PedigreeReader::Record record;
        while (reader.read(record)) {
            if (maxped == std::numeric_limits<int>::max() / 2)
                input_error("pedigree.file has too many records for the animal index");
            ++maxped;
        }
        if (!maxped) input_error("pedigree.file contains no animal records");
    }
    rewind(fp10);
    legacy_printf("\n");
    legacy_printf(" %d animals in pedigree.file (maxped)\n", maxped);

    ngen = 0;
    size_t genotype_entries = 0;
    size_t genotype_cache_bytes = 0;
    HaplotypeTextBuffers text_buffers(maxl, loci);
    {
        // Validate in the existing counting pass; no extra full genotype scan.
        int tmp_id, tmp_chipn, tmp_loc;
        auto tmp_geno = std::make_unique<int8_t[]>(maxl);
        findhap::input::Validator input(fp13, maxl, chiplen.get(), chips, findhap::input::policy);
        while (input.read(tmp_id, tmp_chipn, tmp_loc, tmp_geno.get())) {
            if (ngen == std::numeric_limits<int>::max()) input_error("too many genotype records");
            ngen++;
            if ((size_t)tmp_loc > std::numeric_limits<size_t>::max() - genotype_entries)
                input_error("genotype cache is too large");
            genotype_entries += (size_t)tmp_loc;
            const size_t bytes = GenotypeCache::encoded_bytes(tmp_geno.get(), tmp_loc);
            if (bytes > std::numeric_limits<size_t>::max() - genotype_cache_bytes)
                input_error("genotype cache is too large");
            genotype_cache_bytes += bytes;
        }
        input.finish();
    }
    legacy_printf(" %d animals in genotypes.txt (ngen)\n", ngen);
    rewind(fp13);

    // --------------------------------------------------------------- allocate
    maxped2 = 2 * maxped;
    ped.reset(new int[(size_t)2 * maxped]);
    ids.reset(new int[(size_t)(maxped2)]);
    birth.reset(new int[(size_t)(maxped)]);
    called.reset(new int[(size_t)(maxped)]);
    animkey.reset(new int[(size_t)(maxped + 1)]);  // 0:maxped
    sexv.reset(new char[(size_t)(maxped)]);
    eqns.reset(new int[(size_t)(maxped2 + 1)]);    // 0:maxped2
    keyvec.reset(new int[(size_t)(maxped)]);
    haplotype.reset(new int8_t[(size_t)(loci)]);
    freq.reset(new float[(size_t)(loci)]);
    nfreq.reset(new int[(size_t)(loci)]);
    sumfreq_arr.reset(new int[(size_t)(loci)]);
    genotype.reset(new int8_t[(size_t)(loci)]);
    genovec.reset(new int8_t[(size_t)(maxl)]);
    missall.reset(new int[(size_t)(loci)]);
    listeqn.reset(new int[(size_t)(maxped2 + 1)]); // 0:maxped2
    missadd.reset(new int[(size_t)(loci)]);
    pntloc.reset(new int[(size_t)(maxped + 1)]);   // 0:maxped
    basefreq.reset(new float[(size_t)(loci)]);
    curfreq.reset(new float[(size_t)(loci)]);
    ofreq.reset(new int[(size_t)(loci)]);
    prog.reset(new int[(size_t)(maxped + 1)]);     // 0:maxped
    bfreq.reset(new int[(size_t)(loci)]);
    cfreq.reset(new int[(size_t)(loci)]);
    sumbase.reset(new int[(size_t)(loci)]);
    sumcurr.reset(new int[(size_t)(loci)]);
    startloc.reset(new int[(size_t)(loci + 1)]);   // 0:loci
    prevstartloc.reset(new int[(size_t)(loci + 1)]);
    gprog.reset(new int[(size_t)(maxped + 1)]);
    len_arr.reset(new int[(size_t)(loci + 1)]);    // 0:loci
    prevlen.reset(new int[(size_t)(loci + 1)]);
    chro.reset(new int[(size_t)(loci)]);
    chromosome_slot.reset(new int[(size_t)(loci)]);
    linkREL.reset(new float[(size_t)(maxped + 1)]);
    patREL.reset(new float[(size_t)(maxped + 1)]);
    if (!chromosome_processing) high = std::make_unique<uint8_t[]>(maxped);
    chip_arr.reset(new int[(size_t)(maxped)]);

    memset(ofreq.get(), 0, loci * sizeof(int));
    memset(gprog.get(), 0, (maxped + 1) * sizeof(int));

    // ----------------------------------------------------- Read pedigree data
    memset(eqns.get(), 0, (maxped2 + 1) * sizeof(int));
    memset(listeqn.get(), 0, (maxped2 + 1) * sizeof(int));
    nhash(0, -1, ids.get(), maxped2, maxn);
    animkey[0] = 0;  // animkey(0) = 0
    nped = 0;
    bool wide_crossover_id = false;
    bool has_male = false;
    {
    findhap::PedigreeReader reader(fp10);
    findhap::PedigreeReader::Record record;
    while (reader.read(record)) {
        if (nped >= maxped) input_error("pedigree.file changed while loading records");
        sex = record.sex; idnum = record.id; pnt1 = record.sire;
        pnt2 = record.dam; bday = record.birth;
        nped++;
        sexv[nped - 1] = sex;
        has_male |= sex == 'M';
        ped[IDX2(1, nped, 2)] = pnt1;
        ped[IDX2(2, nped, 2)] = pnt2;
        if (pnt1 <= 0) ped[IDX2(1, nped, 2)] = 0;
        if (pnt2 <= 0) ped[IDX2(2, nped, 2)] = 0;
        animkey[nped] = idnum;  // 1-based
        wide_crossover_id |= idnum > turbohap_output::crossover_id_limit;
        birth[nped - 1] = bday;
        if (bday > today) today = bday;
        if (bday < baseyr) nbase++;
        // Hash individual
        nn = nhash(idnum, 1, ids.get(), maxped2, maxn);
        if (maxn != nped) {
            status_printf(" Duplicate IDs in pedigree.file !\n");
            exit(1);
        }
        eqns[nn] = nped;
    }
    if (nped != maxped) input_error("pedigree.file changed while loading records");
    }
    legacy_printf("\n");

    // Current animals = last 5 years
    curryr = today - 50000;
    if (nbase < 10) baseyr = today;
    legacy_printf(" latest birthday in pedigree.file (today)     =  %d\n", today);
    legacy_printf(" current frequency includes animals born after   %d\n", curryr);
    legacy_printf("    base frequency includes animals born before  %d\n", baseyr);
    legacy_printf("\n");
    legacy_printf("      animal       sire         dam\n");

    // Hash parents
    memset(prog.get(), 0, (maxped + 1) * sizeof(int));
    maxprog = 0;

    for (i = 1; i <= nped; i++) {
        ped[IDX2(1, i, 2)] = eqns[nhash(ped[IDX2(1, i, 2)], 0, ids.get(), maxped2, maxn)];
        ped[IDX2(2, i, 2)] = eqns[nhash(ped[IDX2(2, i, 2)], 0, ids.get(), maxped2, maxn)];
    }

    // Count progeny
    for (i = 1; i <= nped; i++) {
        if (ped[IDX2(1, i, 2)] > 0) prog[ped[IDX2(1, i, 2)]]++;
        if (ped[IDX2(2, i, 2)] > 0) prog[ped[IDX2(2, i, 2)]]++;
        if (i <= 10) legacy_printf(" %d %d %d\n", animkey[i], animkey[ped[IDX2(1, i, 2)]], animkey[ped[IDX2(2, i, 2)]]);
    }
    high1 = prior_high1;

    // Get # animals in hap.foundpriors
    if (exist15) {
        report_events.phase("Prior assignment counting", "started");
        skip_prior_headers(assignment_records);
        nprior = 0;
        std::string record;
        while (assignment_records.next(record)) {
            std::istringstream fields(record);
            if (!(fields >> idnum >> pnt >> pstep)) input_error("invalid hap.foundpriors record");
            if (pstep > 1) break;
            nprior++;
        }
        report_events.phase("Prior assignment counting", "completed");
        legacy_printf(" %d animals with data in hap.foundpriors\n", nprior / 2);
        if (turbohap_reporting::modern_stdout())
            turbohap_reporting::stdout_clock().print("Counted %d parental records in hap.foundpriors\n", nprior);
        assignment_records.rewind_stream();
        legacy_printf("  %d high-density animals in prior data\n", high1);
    }
    if (maxlen == minlen) steps = 1;

    // ----------------------------------------------- Cache genotype file in memory
    // Preserve parsed chip records without whole-genome padding. Four-state
    // records are packed losslessly; other values retain their original bytes.
    genotype_cache = std::make_unique<ActiveGenotypeCache>(ngen, genotype_cache_bytes);
    cache_chipn.reset(new int[(size_t)(ngen)]);
    cache_id.reset(new int[(size_t)(ngen)]);
    cache_loc.reset(new int[(size_t)(ngen)]);
    cache_anml_idx.reset(new int[(size_t)(maxped + 1)]);
    cache_ngen = 0;
    memset(cache_anml_idx.get(), 0, (maxped + 1) * sizeof(int));

    rewind(fp13);
    size_t cache_next = 0;
    {
    findhap::input::Validator input(fp13, maxl, chiplen.get(), chips, findhap::input::policy, false);



    while (input.read(idnum, chipn, loc, genovec.get())) {
        if (cache_ngen >= ngen || (size_t)loc > genotype_entries - cache_next)
            input_error("genotypes.txt changed while loading the cache");
        cache_ngen++;
        cache_id[cache_ngen - 1] = idnum;
        cache_chipn[cache_ngen - 1] = chipn;
        cache_loc[cache_ngen - 1] = loc;
        genotype_cache->append(genovec.get(), loc);
        cache_next += (size_t)loc;
        nn = nhash(idnum, 0, ids.get(), maxped2, maxn);
        if (nn > 0 && eqns[nn] > 0) {
            // The validator accepts one record per physical line and rejects blanks.
            int& first_row = cache_anml_idx[eqns[nn]];
            if (first_row != 0) duplicate_genotype(idnum, first_row, cache_ngen);
            first_row = cache_ngen;
        }
    }
    input.finish();
    }
    if (cache_ngen != ngen || cache_next != genotype_entries || !genotype_cache->complete())
        input_error("genotypes.txt changed while loading the cache");
#ifdef FINDHAP_LOW_MEMORY_PLUS
    genotype_cache->finish_append();
    legacy_printf("  %d genotype records cached on disk (bounded input batches)\n", cache_ngen);
#else
    legacy_printf("  %d genotype records cached in memory\n", cache_ngen);
#endif

    // Use the actual rounded schedule: repeated rounding may finish below
    // minlen, and the reference accepts increasing schedules as well.
    std::vector<int> step_lengths(steps, maxlen);
    if (steps > 1) {
        lenratio = powf(1.0f * maxlen / minlen, 1.0f / (steps - 1));
        for (int stage = 1; stage < steps; ++stage) {
            float length = std::round(step_lengths[stage - 1] / lenratio);
            if (!std::isfinite(length) || length < 1 || length >= 2147483648.0f)
                input_error("rounded segment length is outside the supported range");
            step_lengths[stage] = static_cast<int>(length);
        }
    }
    using findhap::checked_array_count;
    std::vector<uint8_t> chromosome_high;
    std::vector<int> locus_chromosome, chromosome_called;
    std::vector<uint8_t> chromosome_retained;
    if (chromosome_processing) {
        chromosome_high.resize(checked_array_count<uint8_t>("chromosome coverage", maxped, chromosome_count));
        locus_chromosome.resize(loci);
        for (int c = 0; c < chromosome_count; ++c) {
            std::fill(locus_chromosome.begin() + loc1[c] - 1,
                      locus_chromosome.begin() + locN[c], c);
        }
        status_printf(" Coverage and output quality are calculated per chromosome\n");
    }
    const auto segments_in = [&](int slot, int step_length) {
        return 1 + (locN[slot] - loc1[slot]) / step_length;
    };
    turbohap_output::require_field("hap.inherit", "chromosome", last_chromosome_label, 1, 9999);
    if (listout != 0)
        turbohap_output::require_field("hap.found", "step", steps, 1, 99);
    int abs_maxseg = 0;
    size_t haplist_strides = 0;
    const auto reject_false_x = [&](int step, int chromosome, int segment) {
        const std::string message = "unsafe no-X segment layout at step " + std::to_string(step) +
            ", chromosome " + std::to_string(chromosome) + ", segment " + std::to_string(segment) +
            ": legacy FindHap would apply male-X handling to this autosomal segment. "
            "TurboHap stopped before opening result files; --x-corrections does not fix this case.";
        input_error(message.c_str());
    };
    for (int stage = 0; stage < steps; ++stage) {
        const int length = step_lengths[stage];
        const int output_step = stage + 1;
        const bool writes_library = listout == 1 || (listout == -1 && output_step == steps);
        int segments = 0;
        for (int c = 0; c < chromosome_count; ++c) {
            const int added = segments_in(c, length);
            if (added > std::numeric_limits<int>::max() - 1 - segments)
                input_error("segment count exceeds the supported index range");
            segments += added;
            const int markers = locN[c] - loc1[c] + 1;
            // Chromosome scope reproduces the legacy no-X sentinel for each
            // non-X chromosome. Its final segment becomes a false X when all
            // of that chromosome's segments contain one marker.
            if (has_male && chromosome_processing && chromosome_labels[c] != XChrom && added == markers)
                reject_false_x(output_step, chromosome_labels[c], added);
            if (writes_library) {
                const int longest_segment = 1 + (markers - 1) / added;
                const int last_start = (chromosome_processing ? markers : locN[c]) - longest_segment + 1;
                turbohap_output::require_library_geometry(chromosome_labels[c], output_step,
                    chromosome_processing ? added : segments, last_start, longest_segment);
                if (chromosome_processing) turbohap_output::require_assignment_geometry(output_step, added);
            }
        }
        // In whole-genome scope the no-X sentinel is the total locus count.
        // It is reachable only when every segment contains one marker.
        if (has_male && !chromosome_processing && XChrom != last_chromosome_label && segments == loci)
            reject_false_x(output_step, last_chromosome_label, segments);
        if (writes_library && !chromosome_processing)
            turbohap_output::require_assignment_geometry(output_step, segments);
        abs_maxseg = std::max(abs_maxseg, segments);
        haplist_strides = std::max(haplist_strides,
            checked_array_count<int8_t>("haplotype library", segments, length));
    }
    const size_t haplist_capacity_bytes = checked_array_count<int8_t>("haplotype library", haplist_strides, maxhap);
    const size_t hapfreq_entries = checked_array_count<int>("haplotype frequencies", maxhap, abs_maxseg);
    const size_t nhap_entries = checked_array_count<int>("segment counters", abs_maxseg, FINDHAP_NHAP_STRIDE);
    const size_t assignment_entries = checked_array_count<HaplotypeId>("haplotype assignments", size_t{2} * maxped, abs_maxseg);
    const size_t inheritance_entries = checked_array_count<InheritancePair>("inheritance codes", maxped, abs_maxseg);
    const size_t progeny_stride = size_t(maxhap) + 1;
    const size_t order_entries = checked_array_count<int>("haplotype order", progeny_stride, abs_maxseg);
    const size_t crossover_bytes = checked_array_count<char>("crossover output", 80 * 10, abs_maxseg);
    // Pedigree IDs are positive. A breakpoint can use the segment's
    // length plus one, and parent haplotype IDs are bounded by maxhap.
    const bool check_crossover_width = wide_crossover_id ||
        abs_maxseg > turbohap_output::crossover_segment_limit ||
        maxhap > turbohap_output::crossover_segment_limit ||
        step_lengths.back() >= turbohap_output::crossover_segment_limit;
    const size_t progeny_scratch_entries = checked_array_count<int>("progeny scratch", progeny_stride, threads);

    // The genotype record mapping is immutable from this point. A parent
    // with a mapped record will have listeqn > 0 in every progeny pass.
    constexpr bool compact_progeny = FINDHAP_COMPACT_PROGENY;
    int totprog = 1;
    for (i = 1; i <= nped; i++) {
        if (!compact_progeny || cache_anml_idx[i] == 0) totprog += prog[i];
    }
    const size_t progeny_entries = checked_array_count<HaplotypeId>("progeny haplotypes", totprog, abs_maxseg);

    PriorLibraryValidator prior_library_validator;
    PriorAssignmentValidator prior_assignment_validator(abs_maxseg);
    if (exist15) {
        library_records.set_validator(prior_library_validator);
        assignment_records.set_validator(prior_assignment_validator);
    }

    // Validate input and workspace dimensions before opening legacy results.
    // ----------------------------------------------------- Output data files
    std::unique_ptr<ChromosomeResultDirectory> result_directory;
    RunOutputs outputs(report_events, exist15 && !chromosome_processing);
    ResultFiles legacy_results;
    std::vector<ResultFiles> chromosome_results;
    if (chromosome_processing) {
        result_directory = std::make_unique<ChromosomeResultDirectory>();
        chromosome_results.resize(chromosome_count);
        for (int c = 0; c < chromosome_count; ++c) {
            const auto directory = result_directory->staging() / ("chr" + std::to_string(chromosome_labels[c]));
            std::filesystem::create_directory(directory);
            chromosome_results[c] = open_result_files(outputs, directory, genout, hapout, listout);
        }
    } else {
        legacy_results = open_result_files(outputs, {}, genout, hapout, listout);
    }
    FILE* fp22 = legacy_results.reference;
    FILE* fp23 = legacy_results.rejected;
    FILE* fp24 = legacy_results.quality;
    FILE* fp25 = legacy_results.library;
    FILE* fp26 = legacy_results.assignments;
    FILE* fp27 = legacy_results.crossovers;
    FILE* fp28 = legacy_results.inheritance;
    FILE* fp30 = legacy_results.allele_frequency;
    FILE* fp29 = legacy_results.haplotypes;
    FILE* fp31 = legacy_results.genotypes;

    // Reuse the workspace across steps. Each step uses its own count and stride.
#if FINDHAP_HAPLIST_INIT == 3
    haplist_arr.allocate(haplist_capacity_bytes);
#else
    haplist_arr.reset(new int8_t[haplist_capacity_bytes]);
#endif
#if FINDHAP_LIBRARY_METADATA
    hapfreq_arr.allocate(hapfreq_entries);
#else
    hapfreq_arr.reset(new int[hapfreq_entries]);
#endif
    nhap_arr.reset(new int[nhap_entries]);
    keephap.reset(new HaplotypeId[assignment_entries]);
    if (exist15) advise_dense_prior_pages(keephap.get(),assignment_entries*sizeof(HaplotypeId));
    hapseg_arr.reset(new int8_t[(size_t)2 * loci]);
    proghaps.reset(new int[progeny_stride]);
    patmat.reset(new InheritancePair[inheritance_entries]);
    if (exist15) advise_dense_prior_pages(patmat.get(),inheritance_entries*sizeof(InheritancePair));
#if FINDHAP_LIBRARY_METADATA
    order_arr.allocate(order_entries);
#else
    order_arr.reset(new int[order_entries]);
#endif
    phaps.reset(new int[(size_t)abs_maxseg]);
    auto cross_buf = std::make_unique<char[]>(crossover_bytes);
    auto num_cross = std::make_unique<int[]>(abs_maxseg);

    // Reused by the progeny phase in every step.
    auto l_proghaps_all = std::make_unique<int[]>(progeny_scratch_entries);
    fromprog.reset(new HaplotypeId[progeny_entries]);
    if (exist15) advise_dense_prior_pages(fromprog.get(),progeny_entries*sizeof(HaplotypeId));

    // ------------------------------------- Start with maxlen, end with minlen
    if (turbohap_reporting::modern_stdout())
        turbohap_reporting::stdout_clock().print("Inputs: %d pedigree animals; %d genotype records; %d loci; %d chromosomes\n",
                                                maxped, cache_ngen, loci, chromosome_count);
    report_events.phase("Input and workspace setup", "completed");
#if FINDHAP_PEDIGREE_PLACEMENT
    const auto pedigree_assignment = findhap::pedigree_placement::requested_mode(threads, chromosome_count);
    const auto pedigree_cores = findhap::pedigree_placement::fixed_cores(threads, pedigree_assignment);
    const auto pedigree_rates = pedigree_assignment == findhap::pedigree_placement::Mode::weighted
        ? findhap::pedigree_placement::relative_rates(pedigree_cores) : std::vector<double>{};
#endif
#if FINDHAP_MMAP_PHASE_BUFFERS && !defined(FINDHAP_LOW_MEMORY)
    findhap::NativePhaseBufferPool<uint8_t> genotype_workspace_pool;
#endif
#if FINDHAP_MMAP_PHASE_BUFFERS && FINDHAP_PHASE_LM_WORKER_REUSE && defined(FINDHAP_LOW_MEMORY_PLUS)
    findhap::NativePhaseBufferBank<uint8_t> genotype_worker_pools;
#endif
    for (step = 1; step <= steps; step++) {
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
        const bool read_assignments_in_place = step > 1 && !exist15;
#endif
        report_events.emit("step_start", step);
        if (step == 1) {
            legacy_printf("\n");
            legacy_printf(" Begin with maxlen  %d\n", maxlen);
        } else {
            // Report previous maxhap
            maxnhap = 0;
            for (seg = 1; seg <= maxseg; seg++) {
                if (nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE] > maxnhap) {
                    maxnhap = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
                    maxnseg = seg;
                }
            }
            legacy_printf("\n");
            legacy_printf("%8d most haplotypes found in segment %8d on chromosome %5d\n",
                   maxnhap, maxnseg, chro[maxnseg - 1]);
            prevmaxlen = maxlen;
            maxlen = step_lengths[step - 1];
            legacy_printf("\n");
            legacy_printf(" Step  %d change maxlen to  %d\n", step, maxlen);
            // Store previous haplotypes
            prevsegs = maxseg;
            prevhap_offsets.resize(prevsegs);
            std::vector<size_t> previous_sizes(prevsegs);
            const size_t previous_row_bytes = previous_library::row_bytes(prevmaxlen);
            size_t previous_bytes = 0;
            std::vector<std::vector<HaplotypeId>> snapshot_source_ids(exist15 ? prevsegs : 0);
            if (exist15) {
                // With a prior library the ungenotyped pedigree rematch is skipped.
                // Expansion reads the old assignments in incoming genotype-file order.
                if (historical_typed_animals.empty()) {
                    historical_typed_animals.resize(cache_ngen);
                    for (int animal = 1; animal <= nped; ++animal)
                        if (cache_anml_idx[animal] > 0)
                            historical_typed_animals[cache_anml_idx[animal] - 1] = animal;
                }
                historical_typed_assignments = findhap::make_phase_buffer<HaplotypeId>(
                    checked_array_count<HaplotypeId>("typed prior snapshot", size_t(2) * cache_ngen, prevsegs));
#if FINDHAP_SPLIT_TYPED_SNAPSHOT
                #pragma omp parallel for schedule(static) num_threads(threads)
#endif
                for (int ss = 0; ss < prevsegs; ++ss) {
                    int highest = 0;
                    std::vector<HaplotypeId> snapshot_id(size_t(maxhap) + 1, HaplotypeId(0));
                    const auto* source = keephap.get() + size_t(ss) * 2 * maxped;
                    auto* destination = historical_typed_assignments.get() + size_t(ss) * 2 * cache_ngen;
                    for (int row = 0; row < cache_ngen; ++row) {
                        const int animal = historical_typed_animals[row];
                        for (int parent = 0; parent < 2; ++parent) {
                            const auto id = animal ? source[size_t(animal - 1) * 2 + parent] : HaplotypeId{};
                            destination[size_t(row) * 2 + parent] = id;
                            highest = std::max(highest, int(id));
                            if (id) snapshot_id[id] = 1;
                        }
                    }
                    auto& source_ids = snapshot_source_ids[ss];
                    for (int original = 1; original <= highest; ++original) {
                        if (snapshot_id[original]) {
                            source_ids.push_back(HaplotypeId(original));
                            snapshot_id[original] = HaplotypeId(source_ids.size());
                        }
                    }
                    for (size_t entry = 0; entry < size_t(2) * cache_ngen; ++entry)
                        destination[entry] = snapshot_id[destination[entry]];
                    previous_sizes[ss] = previous_row_bytes * source_ids.size();
                }
                for (int ss = 0; ss < prevsegs; ++ss) {
                    prevhap_offsets[ss] = previous_bytes;
                    if (previous_sizes[ss] > std::numeric_limits<size_t>::max() - previous_bytes)
                        input_error("previous haplotype storage is too large");
                    previous_bytes += previous_sizes[ss];
                }
            } else {
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
            if (read_assignments_in_place && untyped_snapshot_row.empty()) {
                untyped_snapshot_row.resize(size_t(nped) + 1);
                for (int animal = 1; animal <= nped; ++animal) {
                    if (listeqn[animal] == 0) {
                        untyped_animals.push_back(animal);
                        untyped_snapshot_row[animal] = static_cast<int>(untyped_animals.size());
                    }
                }
            }
            const size_t rows = read_assignments_in_place ? untyped_animals.size() : size_t(maxped);
            prevkeephap.reset();
            prevkeephap = findhap::make_phase_buffer<HaplotypeId>(2 * rows * prevsegs);
#elif FINDHAP_SPLIT_TYPED_SNAPSHOT
            // Genotype presence is fixed. Expansion reads the typed rows;
            // later rematching reads only the untyped rows.
            if (previous_row.empty()) {
                previous_row.resize(size_t(nped) + 1);
                for (int animal = 1; animal <= nped; ++animal) {
                    previous_row[animal] = listeqn[animal] > 0
                        ? ++previous_typed_rows : -(++previous_untyped_rows);
                }
            }
            prev_typed_assignments = findhap::make_phase_buffer<HaplotypeId>(
                size_t(2) * previous_typed_rows * prevsegs);
            prevkeephap.reset();
            prevkeephap = findhap::make_phase_buffer<HaplotypeId>(
                size_t(2) * previous_untyped_rows * prevsegs);
#else
            prevkeephap = findhap::make_phase_buffer<HaplotypeId>((size_t)2 * maxped * prevsegs);
#endif
            // The output pass changes nhap_arr to a count of used haplotypes,
            // but their IDs can have gaps. Copy through the largest referenced
            // ID in each segment, preserving those IDs and all required alleles.
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
            if (read_assignments_in_place) {
                #pragma omp parallel for schedule(static) num_threads(threads)
                for (int ss = 0; ss < prevsegs; ++ss) {
                    const auto* source = keephap.get() + size_t(ss) * 2 * maxped;
                    int highest_id = 0;
                    for (size_t entry = 0; entry < size_t(2) * nped; ++entry)
                        highest_id = std::max(highest_id, int(source[entry]));
                    previous_sizes[ss] = previous_row_bytes * highest_id;
                    for (size_t row = 0; row < untyped_animals.size(); ++row) {
                        const size_t from = 2 * size_t(untyped_animals[row] - 1);
                        const size_t to = 2 * (size_t(ss) * untyped_animals.size() + row);
                        prevkeephap[to] = source[from];
                        prevkeephap[to + 1] = source[from + 1];
                    }
                }
            }
#endif
#if FINDHAP_SPLIT_TYPED_SNAPSHOT
            #pragma omp parallel for schedule(static) num_threads(threads)
            for (int segment = 1; segment <= prevsegs; ++segment) {
                const HaplotypeId* source = keephap.get() + KHIDX(1, 1, segment, maxped);
                HaplotypeId* typed = prev_typed_assignments.get();
                HaplotypeId* untyped = prevkeephap.get();
                if (previous_typed_rows) typed += KHIDX(1, 1, segment, previous_typed_rows);
                if (previous_untyped_rows) untyped += KHIDX(1, 1, segment, previous_untyped_rows);
                int highest_id = 0;
                for (int animal = 1; animal <= nped; ++animal, source += 2) {
                    HaplotypeId*& destination = previous_row[animal] > 0 ? typed : untyped;
                    *destination++ = source[0];
                    *destination++ = source[1];
                    highest_id = std::max({highest_id, int(source[0]), int(source[1])});
                }
                previous_sizes[segment - 1] = previous_row_bytes * highest_id;
            }
            for (int ss = 0; ss < prevsegs; ++ss) {
                const size_t bytes = previous_sizes[ss];
#else
            for (int ss = 0; ss < prevsegs; ++ss) {
                int highest_id = 0;
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
                if (!read_assignments_in_place) {
#endif
                    size_t first = (size_t)ss * 2 * maxped;
                    for (size_t entry = 0; entry < (size_t)2 * maxped; ++entry) {
                        int id = keephap[first + entry];
                        prevkeephap[first + entry] = id;
                        highest_id = std::max(highest_id, id);
                    }
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
                    previous_sizes[ss] = previous_row_bytes * highest_id;
                }
                const size_t bytes = previous_sizes[ss];
#else
                const size_t bytes = previous_row_bytes * highest_id;
                previous_sizes[ss] = bytes;
#endif
#endif
                prevhap_offsets[ss] = previous_bytes;
                if (bytes > std::numeric_limits<size_t>::max() - previous_bytes)
                    input_error("previous haplotype storage is too large");
                previous_bytes += bytes;
            }
            }
            prevhaplist.reset();
            prevhaplist = findhap::make_phase_buffer<int8_t>(previous_bytes);
            memcpy(prevlen.get(), len_arr.get(), (loci + 1) * sizeof(int));
#if FINDHAP_SPLIT_TYPED_SNAPSHOT
            #pragma omp parallel for schedule(static) num_threads(threads)
#endif
            for (int ss = 0; ss < prevsegs; ++ss) {
                if (previous_sizes[ss] == 0) continue;
                const int8_t* source = haplist_arr.get() + size_t(ss) * maxhap * prevmaxlen;
                auto* destination = reinterpret_cast<uint8_t*>(prevhaplist.get() + prevhap_offsets[ss]);
                const size_t rows = previous_sizes[ss] / previous_row_bytes;
                if (exist15) {
                    const auto& source_ids = snapshot_source_ids[ss];
                    for (size_t row = 0; row < rows; ++row) {
                        const size_t original = size_t(source_ids[row]) - 1;
                        findhap_packed::pack(destination + row * previous_row_bytes,
                                             source + original * prevmaxlen, size_t(len_arr[ss + 1]));
                    }
                } else {
                    for (size_t id = 0; id < rows; ++id) {
                        findhap_packed::pack(destination + id*previous_row_bytes, source + id*prevmaxlen,
                                             size_t(len_arr[ss+1]));
                    }
                }
#if defined(FINDHAP_LOW_MEMORY) && FINDHAP_HAPLIST_INIT == 3 && defined(__linux__)
                const size_t slice_bytes = size_t(maxhap) * prevmaxlen;
                haplist_arr.release_copied_slice(size_t(ss) * slice_bytes, slice_bytes);
#endif
            }
            memcpy(prevstartloc.get(), startloc.get(), (loci + 1) * sizeof(int));
        }

        if (turbohap_reporting::modern_stdout())
            turbohap_reporting::stdout_clock().print(
                "Step %d of %d: maximum segment length %d loci\n", step, steps, maxlen);

        // Divide chromosomes into segments
        legacy_printf("\n");
        legacy_printf("  chromosome      length     markers    segments\n");
        Xseg = loci;
        maxseg = 0;
        startloc[0] = 0;
        len_arr[0] = 1;
        for (int c = 0; c < chromosome_count; ++c) {
            const int label = chromosome_labels[c];
            segs = segments_in(c, maxlen);
            for (seg = maxseg + 1; seg <= maxseg + segs; seg++) {
                startloc[seg] = startloc[seg - 1] + len_arr[seg - 1];
                len_arr[seg] = (locN[c] - startloc[seg] + 1) / (maxseg + segs - seg + 1);
                chro[seg - 1] = label;
                chromosome_slot[seg - 1] = c;
            }
            if (label == XChrom) Xseg = maxseg + 1;
            startseg[c] = maxseg + 1;
            stopseg[c] = maxseg + segs;
            maxseg += segs;
            legacy_printf("%12d%12" PRId64 "%12d%12d\n", label, physical_lengths[c],
                   locN[c] - loc1[c] + 1, segs);
        }
        std::vector<uint8_t> local_x_context;
        std::vector<uint8_t> local_legacy_maternal;
        if (chromosome_processing) {
            local_x_context.resize(size_t(maxseg) + 1);
            local_legacy_maternal.resize(chromosome_count);
            for (int c = 0; c < chromosome_count; ++c) {
                const int first = startseg[c], last = stopseg[c];
                const int markers = locN[c] - loc1[c] + 1;
                // A standalone autosome uses its locus count as the no-X
                // sentinel. When every segment is one locus, it is reachable.
                const int segments = last - first + 1;
                if (chromosome_labels[c] == XChrom)
                    std::fill(local_x_context.begin() + first, local_x_context.begin() + last + 1, 1);
                else if (markers == segments)
                    local_x_context[last] = 1;
                // The legacy progeny check uses the preceding loop's endpoint.
                local_legacy_maternal[c] = chromosome_labels[c] == XChrom || segments + 1 >= markers;
            }
        }
        const auto uses_x_context = [&](int s) {
            return chromosome_processing ? local_x_context[s] != 0 : s >= Xseg;
        };
        std::vector<FILE*> crossover_destinations;
        if (chromosome_processing && step == steps) {
            crossover_destinations.resize(maxseg);
            for (int s = 1; s <= maxseg; ++s)
                crossover_destinations[s - 1] = chromosome_results[chromosome_slot[s - 1]].crossovers;
        }
        legacy_printf("\n");
        legacy_printf(" %d total segments across chromosomes\n", maxseg);
        if (step == 1) {
            legacy_printf(" %d maximum loci on individual chromosome\n", maxloci);
            legacy_printf(" %" PRId64 " physical length of longest chromosome\n", maxlngth);
            legacy_printf(" %" PRId64 " total length of genome processed\n", totlngth);
        }
        legacy_printf("\n");

#if FINDHAP_PEDIGREE_PLACEMENT
        const auto pedigree_cuts = findhap::pedigree_placement::weighted_cuts(len_arr.get() + 1,
                                                                             maxseg, pedigree_rates);
#endif
        report_events.phase("Library initialization", "started", step);

#if FINDHAP_HAPLIST_INIT == 3
        if (step > 1) haplist_arr.allocate(haplist_capacity_bytes);
#endif
        findhap_haplotype_init::begin_step(haplist_arr.get(), haplist_capacity_bytes);
#if FINDHAP_LIBRARY_METADATA
        if(step>1){hapfreq_arr.allocate(size_t(maxhap)*abs_maxseg);order_arr.allocate((size_t(maxhap)+1)*abs_maxseg);}
#endif
        // These tables reserve capacity for every segment, even when loading priors.
        // Keep unused capacity sparse without changing the dense pedigree arrays.
        advise_sparse_library_pages(haplist_arr.get(), haplist_capacity_bytes);
#if FINDHAP_LIBRARY_METADATA
        advise_sparse_library_pages(hapfreq_arr.get(), hapfreq_entries * sizeof(int));
        advise_sparse_library_pages(order_arr.get(), order_entries * sizeof(int));
#endif
        // Initialize arrays in parallel to avoid single-thread memory bandwidth bottleneck
#if defined(__APPLE__) && defined(__aarch64__)
        #pragma omp parallel num_threads(threads)
        {
            findhap::macos::worker_enter();
            #pragma omp for schedule(static)
#else
        #pragma omp parallel for schedule(static) num_threads(threads)
#endif
        for (seg = 1; seg <= maxseg; seg++) {
            findhap_haplotype_init::clear_capacity(
                &haplist_arr[((size_t)seg - 1) * maxhap * maxlen], (size_t)maxhap * maxlen);
#if !FINDHAP_LIBRARY_METADATA
            memset(&hapfreq_arr[((size_t)seg - 1) * maxhap], 0, (size_t)maxhap * sizeof(int));
#endif
        }
#if defined(__APPLE__) && defined(__aarch64__)
        }
#endif
        memset(nhap_arr.get(), 0, (size_t)maxseg * FINDHAP_NHAP_STRIDE * sizeof(int));
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
        if (!read_assignments_in_place)
#endif
            memset(keephap.get(), 0, (size_t)2 * maxped * maxseg * sizeof(HaplotypeId));
        memset(hapseg_arr.get(), 0, 2 * loci * sizeof(int8_t));
        memset(phaps.get(), 0, maxseg * sizeof(int));

#if defined(__APPLE__) && defined(__aarch64__)
        #pragma omp parallel num_threads(threads)
        {
            findhap::macos::worker_enter();
            #pragma omp for schedule(static)
#else
        #pragma omp parallel for schedule(static) num_threads(threads)
#endif
        for (seg = 1; seg <= maxseg; seg++) {
            std::fill_n(patmat.get() + PMIDX(1, seg, maxped), size_t(maxped),
                        InheritancePair::both(InheritanceCode::no_parent));
#if !FINDHAP_LIBRARY_METADATA
            for (int jj = 0; jj <= maxhap; jj++) {
                order_arr[ORDIDX(jj, seg, maxhap + 1)] = 0;
            }
#endif
        }
#if defined(__APPLE__) && defined(__aarch64__)
        }
#endif

        report_events.phase("Library initialization", "completed", step);

        // Read each step in file order, remapping original haplotype numbers
        // to their loaded slots before resetting the population search order.
        if (exist15) {
            next_prior.finish();
            if (step == 1) skip_prior_headers(library_records);
            int previous_segment = 0, loaded = 0, slot = 0;
            int64_t total_length = 0;
            std::vector<int> prior_starts(size_t(maxseg) + 1);
            const auto check_prior_geometry = [&](int segment, int chromosome, int start, int length) {
                const int c = chromosome_slot[segment - 1];
                if (chromosome != chromosome_labels[c] || start < loc1[c] ||
                    int64_t(start) + length - 1 > locN[c] || length != len_arr[segment] ||
                    (prior_starts[segment] != 0 && start != prior_starts[segment])) {
                    char message[230];
                    snprintf(message, sizeof(message),
                             "hap.listpriors step %d segment %d: inconsistent chromosome or segment geometry "
                             "(chromosome %d, start %d, length %d; expected chromosome %d, within %d-%d, length %d)",
                             step, segment, chromosome, start, length, chromosome_labels[c],
                             loc1[c], locN[c], len_arr[segment]);
                    input_error(message);
                }
                prior_starts[segment] = start;
            };
            auto serial_record = [&](std::string_view record) {
                int prior_step = prior_field<int>(record, 33, 3);
                // The reference consumes the end-of-step sentinel and stops here.
                if (prior_step > step) {
                    prior_library_validator.separator(record);
                    return false;
                }
                if (prior_step != step)
                    input_error("hap.listpriors: missing or misplaced next-step separator");
                int original_hap = prior_field<int>(record, 20, 10);
                int chromosome = prior_field<int>(record, 30, 3);
                int prior_segment = prior_field<int>(record, 36, 7);
                int start = prior_field<int>(record, 43, 8);
                int prior_length = prior_field<int>(record, 51, 6);
                double prior_frequency = prior_field<double>(record, 0, 10);
                if (prior_segment < 1 || prior_segment > maxseg || original_hap < 1 ||
                    original_hap > maxhap || prior_length < 1 || prior_length > maxlen ||
                    start < 1 || start > loci - prior_length + 1 ||
                    record.size() < 58 + (size_t)prior_length || record[57] != ' ')
                    input_error("hap.listpriors dimensions disagree with options/chromosome.data");
                if (!prior_only_space(record.substr(58 + size_t(prior_length))))
                    input_error("hap.listpriors: invalid or extra haplotype data");
                check_prior_geometry(prior_segment, chromosome, start, prior_length);
                if (prior_segment != previous_segment) {
                    slot = 0;
                    previous_segment = prior_segment;
                    total_length += prior_length;
                }
                if (++slot > maxhap) input_error("prior haplotypes exceed maxhap");
                startloc[prior_segment] = start;
#if FINDHAP_HAPLIST_INIT
                // Prior records may be shorter than the stride. Preserve the
                // original zero padding for every published row.
                int8_t* prior_row = &haplist_arr[IDX3(1, slot, prior_segment, maxlen, maxhap)];
                findhap_haplotype_init::publish_row(prior_row, maxlen);
                std::memset(prior_row, 0, size_t(maxlen));
#endif
                auto* target = &haplist_arr[IDX3(1, slot, prior_segment, maxlen, maxhap)];
                if (!prior_hot::decode_digits(record.data() + 58, target, size_t(prior_length)))
                    input_error("invalid haplotype digit in priors");
                prior_library_validator.data();
                hapfreq_arr[IDX2(slot, prior_segment, maxhap)] = std::lround(prior_frequency * nprior / 100.0);
                order_arr[ORDIDX(original_hap, prior_segment, maxhap + 1)] = slot;
                nhap_arr[(prior_segment - 1) * FINDHAP_NHAP_STRIDE] = std::max(slot, nhap_arr[(prior_segment - 1) * FINDHAP_NHAP_STRIDE]);
                ++loaded;
                return true;
            };
            struct LibraryItem {
                std::string_view text;
                int segment = 0, slot = 0, original = 0, chromosome = 0, start = 0, length = 0;
            };
            std::vector<LibraryItem> items;
            items.reserve(32768);
            std::vector<int> generation(size_t(maxseg) + 1, 0);
            int window = 0;
            bool finished_library = false;
            while (!finished_library) {
                library_records.begin_window();
                items.clear();
                bool serial = false;
                int local_segment = previous_segment, local_slot = slot;
                ++window;
                size_t bytes = 0;
                while (items.size() < 32768 && bytes < (8u << 20)) {
                    std::string_view text;
                    if (!library_records.next_pinned(text)) {
                        finished_library = true;
                        break;
                    }
                    int row_step = 0;
                    if (text.size() < 57 || !findhap_prior_reader::fixed_integer(text.substr(33, 3), row_step)) {
                        items.push_back({text});
                        serial = true;
                        break;
                    }
                    if (row_step > step) {
                        prior_library_validator.separator(text);
                        finished_library = true;
                        break;
                    }
                    items.push_back({text});
                    auto& row = items.back();
                    if (row_step != step ||
                        !findhap_prior_reader::fixed_integer(text.substr(36, 7), row.segment) ||
                        row.segment < 1 || row.segment > maxseg) {
                        serial = true;
                        break;
                    }
                    if (row.segment != local_segment) {
                        if (generation[row.segment] == window) { serial = true; break; }
                        local_segment = row.segment;
                        local_slot = 0;
                    }
                    generation[row.segment] = window;
                    row.slot = ++local_slot;
                    if (row.slot > maxhap) { serial = true; break; }
                    prior_library_validator.data();
                    bytes += text.size();
                }
                if (!serial && !items.empty()) {
                    int invalid = 0;
                    #pragma omp parallel for schedule(static) num_threads(threads) if(items.size() >= 2048) reduction(|:invalid)
                    for (size_t ri = 0; ri < items.size(); ++ri) {
                        auto& row = items[ri];
                        const auto text = row.text;
                        double frequency = 0;
                        if (!findhap_prior_reader::fixed_integer(text.substr(20, 10), row.original) ||
                            !findhap_prior_reader::fixed_integer(text.substr(30, 3), row.chromosome) ||
                            !findhap_prior_reader::fixed_integer(text.substr(43, 8), row.start) ||
                            !findhap_prior_reader::fixed_integer(text.substr(51, 6), row.length) ||
                            !findhap_prior_reader::fixed_percentage(text.substr(0, 10), frequency) ||
                            row.original < 1 || row.original > maxhap || row.length < 1 || row.length > maxlen ||
                            row.start < 1 || row.start > loci - row.length + 1 ||
                            text.size() < 58 + size_t(row.length) || text[57] != ' ' ||
                            !prior_only_space(text.substr(58 + size_t(row.length)))) {
                            invalid = 1;
                            continue;
                        }
                        auto* target = &haplist_arr[IDX3(1, row.slot, row.segment, maxlen, maxhap)];
#if FINDHAP_HAPLIST_INIT
                        findhap_haplotype_init::publish_row(target, maxlen);
                        std::memset(target + row.length, 0, size_t(maxlen - row.length));
#endif
                        if (!prior_hot::decode_digits(text.data() + 58, target, size_t(row.length))) {
                            invalid = 1;
                            continue;
                        }
                        hapfreq_arr[IDX2(row.slot, row.segment, maxhap)] = std::lround(frequency * nprior / 100.0);
                    }
                    serial = invalid != 0;
                }
                if (serial) {
                    // Replay in file order to retain the first legacy diagnostic and duplicate semantics.
                    for (const auto& row : items) {
                        if (!serial_record(row.text)) { finished_library = true; break; }
                    }
                } else {
                    for (const auto& row : items) {
                        check_prior_geometry(row.segment, row.chromosome, row.start, row.length);
                        if (row.segment != previous_segment) {
                            previous_segment = row.segment;
                            total_length += row.length;
                        }
                        slot = row.slot;
                        startloc[row.segment] = row.start;
                        order_arr[ORDIDX(row.original, row.segment, maxhap + 1)] = slot;
                        auto& n = nhap_arr[(row.segment - 1) * FINDHAP_NHAP_STRIDE];
                        n = std::max(n, slot);
                    }
                    loaded += int(items.size());
                }
            }
            library_records.finish_windows();
            legacy_printf(" %d records read from hap.listpriors (unit 15)\n", loaded);
            // Exported segments partition each chromosome within a step. An
            // imported start can override the generated start without changing
            // its length, so the old sum-of-lengths check misses overlaps and
            // the corresponding uncovered loci.
            for (int c = 0; c < chromosome_count; ++c) {
                int64_t expected_start = loc1[c];
                for (int s = startseg[c]; s <= stopseg[c]; ++s) {
                    const int actual_start = startloc[s];
                    if (actual_start != expected_start) {
                        const bool overlaps = int64_t(actual_start) < expected_start;
                        const int64_t first = overlaps ? actual_start : expected_start;
                        const int64_t last = overlaps ? expected_start - 1 : int64_t(actual_start) - 1;
                        char message[320];
                        snprintf(message, sizeof(message),
                                 "hap.listpriors step %d chromosome %d: segment %d starts at locus %d, "
                                 "expected %" PRId64 "; %s loci %" PRId64 "-%" PRId64
                                 ". Regenerate priors with the matching map and settings.",
                                 step, chromosome_labels[c], s, actual_start, expected_start,
                                 overlaps ? "overlapping" : "uncovered", first, last);
                        input_error(message);
                    }
                    expected_start += len_arr[s];
                }
                if (expected_start != int64_t(locN[c]) + 1) {
                    char message[280];
                    snprintf(message, sizeof(message),
                             "hap.listpriors step %d chromosome %d: segment %d ends at locus %" PRId64
                             ", expected %d; uncovered loci %" PRId64 "-%d. "
                             "Regenerate priors with the matching map and settings.",
                             step, chromosome_labels[c], stopseg[c], expected_start - 1,
                             locN[c], expected_start, locN[c]);
                    input_error(message);
                }
            }
            if (total_length != loci) input_error("locus counts in chromosome.data and hap.listpriors disagree");
            if (step == 1) skip_prior_headers(assignment_records);
            loaded = read_prior_assignment_batch<HaplotypeId>(assignment_records, prior_assignment_validator,
                step, maxseg, maxhap, threads,
                [&](int id) { return eqns[nhash(id, 0, ids.get(), maxped2, maxn)]; },
                // During prior loading zero is the unknown assignment. The
                // freshly cleared mapping also has slot zero at original ID 0.
                [&](int ss, int original) { return order_arr[ORDIDX(original, ss, maxhap + 1)]; },
                [&](int parent, int animal, int ss, int slot) {
                    keephap[KHIDX(parent, animal, ss, maxped)] = slot;
                });
            legacy_printf(" %d records read from hap.foundpriors (unit 16)\n", loaded);
            if (step < steps) next_prior.start(fp15, fp16, step + 1);
        }

        // Initialize sort order
        for (seg = 1; seg <= maxseg; seg++) {
#if FINDHAP_LIBRARY_METADATA
            const int loaded=nhap_arr[(seg-1)*FINDHAP_NHAP_STRIDE];
            const int published=int(std::min(size_t(maxhap),((size_t(loaded)+FINDHAP_METADATA_CHUNK-1)/FINDHAP_METADATA_CHUNK)*FINDHAP_METADATA_CHUNK));
#else
            const int published=maxhap;
#endif
            for (i = 1; i <= published; i++) {
                order_arr[ORDIDX(i, seg, maxhap + 1)] = i;
            }
        }

        // Initialize variables
        switch_val = 1;
        memset(suggest, 0, sizeof(suggest));
        memset(chip_arr.get(), 0, maxped * sizeof(int));
        memset(proghaps.get(), 0, (maxhap + 1) * sizeof(int));
        if (exist15 && size_t(totprog)*maxseg >= (16u<<20)/sizeof(HaplotypeId)) {
            const size_t n=size_t(totprog)*maxseg;
            const int workers=std::max(1,threads);
            #pragma omp parallel for schedule(static) num_threads(workers)
            for (int w=0; w<workers; ++w) {
                const size_t first=n/workers*w+std::min(size_t(w),n%workers);
                const size_t last=n/workers*(w+1)+std::min(size_t(w+1),n%workers);
                std::memset(fromprog.get()+first,0,(last-first)*sizeof(HaplotypeId));
            }
        } else {
            memset(fromprog.get(), 0, (size_t)totprog * maxseg * sizeof(HaplotypeId));
        }
        memset(nfreq.get(), 0, loci * sizeof(int));
        memset(bfreq.get(), 0, loci * sizeof(int));
        memset(cfreq.get(), 0, loci * sizeof(int));
        memset(genfreq, 0, sizeof(genfreq));
        memset(sumfreq_arr.get(), 0, loci * sizeof(int));
        memset(sumbase.get(), 0, loci * sizeof(int));
        memset(sumcurr.get(), 0, loci * sizeof(int));

        // ----------------------------------------------- Iterate to find haplotypes
        if (iters < 3) {
            legacy_printf("    iters set to minimum of 3 (was%4d)\n", iters);
            iters = 3;
        }
        legacy_printf("\n");
        iter1 = 1;
        if (exist15) iter1 = iters;

#if FINDHAP_PEDIGREE_REMATCH == 2
        pedigree_rematch::Plan rematch_plan;
        if (step > 1 && !exist15)
            rematch_plan = pedigree_rematch::make_plan(startloc.get(), len_arr.get(), maxseg,
                                                      prevstartloc.get(), prevlen.get(), prevsegs);
#endif

        // ---- Pre-expand genotypes ----
        report_events.phase("Genotype expansion", "started", step);
        memset(called.get(), 0, maxped * sizeof(int));
#ifdef FINDHAP_LOW_MEMORY_PLUS
#if FINDHAP_MMAP_PHASE_BUFFERS && FINDHAP_PHASE_LM_WORKER_REUSE
        BoundedGenotypeWorkspace cache_expanded(cache_ngen, loci, startloc.get(), len_arr.get(), maxseg, chro.get(),
                                                64 * 1024 * 1024, 128 * 1024 * 1024, &genotype_worker_pools, exist15);
#else
        BoundedGenotypeWorkspace cache_expanded(cache_ngen, loci, startloc.get(), len_arr.get(), maxseg, chro.get(),
                                                64 * 1024 * 1024, 128 * 1024 * 1024, exist15);
#endif
#elif defined(FINDHAP_LOW_MEMORY)
        ChromosomeWorkspace cache_expanded(cache_ngen, loci, startloc.get(), len_arr.get(), maxseg, chro.get());
#else
#if FINDHAP_MMAP_PHASE_BUFFERS
        GenotypeWorkspace cache_expanded(cache_ngen, loci, startloc.get(), len_arr.get(), maxseg,
                                          nullptr, 64 * 1024 * 1024, &genotype_workspace_pool);
#else
        GenotypeWorkspace cache_expanded(cache_ngen, loci, startloc.get(), len_arr.get(), maxseg);
#endif
#endif
        const size_t expansion_loci_stride = worker_stride(loci), expansion_raw_stride = worker_stride(maxl);
        auto expanded_scratch = std::make_unique<int8_t[]>(expansion_loci_stride * threads);
        auto raw_scratch = std::make_unique<int8_t[]>(expansion_raw_stride * threads);
        int expanded_nhigh = 0;
        const bool report_input_histogram = !turbohap_reporting::modern_stdout();
        const bool count_chromosome_calls = chromosome_processing && step == steps;
        if (count_chromosome_calls)
            chromosome_called.resize(checked_array_count<int>("chromosome observed calls", maxped, chromosome_count));
        int* p_sumfreq = sumfreq_arr.get();
        int* p_nfreq = nfreq.get();
        int* p_sumcurr = sumcurr.get();
        int* p_cfreq = cfreq.get();
        int* p_ofreq = ofreq.get();
        int* p_birth = birth.get();
        uint8_t* p_high = high.get();
        if (!cache_called_cnt) cache_called_cnt.reset(new int[(size_t)(cache_ngen)]);
        if (!cache_eqns_nn) cache_eqns_nn.reset(new int[(size_t)(cache_ngen)]);
        memset(cache_eqns_nn.get(), 0, cache_ngen * sizeof(int));

        int* __restrict__ p_cache_called_cnt = cache_called_cnt.get();
        int* __restrict__ p_cache_eqns_nn = cache_eqns_nn.get();
        const int* __restrict__ p_cache_id = cache_id.get();
        const int* __restrict__ p_cache_chipn = cache_chipn.get();
        const int* __restrict__ p_cache_loc = cache_loc.get();
        int* __restrict__ p_ids = ids.get(); // mutable for nhash
        const int* __restrict__ p_chiplen = chiplen.get();
        const int* __restrict__ p_eqns = eqns.get();
        int* __restrict__ p_chip_arr = chip_arr.get();
        int* __restrict__ p_called = called.get();
        const int* __restrict__ p_chiplist = chiplist_arr.get();
#if FINDHAP_SPLIT_TYPED_SNAPSHOT
        const HaplotypeId* __restrict__ p_prevkeephap = exist15 ? historical_typed_assignments.get() : prev_typed_assignments.get();
        const int typed_snapshot_rows = exist15 ? cache_ngen : previous_typed_rows;
#elif FINDHAP_LM_IN_PLACE_ASSIGNMENTS
        const HaplotypeId* p_prevkeephap = exist15 ? historical_typed_assignments.get() : read_assignments_in_place ? keephap.get() : prevkeephap.get();
        const int typed_snapshot_rows = exist15 ? cache_ngen : maxped;
#else
        const HaplotypeId* __restrict__ p_prevkeephap = exist15 ? historical_typed_assignments.get() : prevkeephap.get();
        const int typed_snapshot_rows = exist15 ? cache_ngen : maxped;
#endif
        const int8_t* __restrict__ p_prevhaplist = prevhaplist.get();
        const size_t* __restrict__ p_prevhap_offsets = prevhap_offsets.data();
        const int* __restrict__ p_prevlen = prevlen.get();
        const int* __restrict__ p_prevstartloc = prevstartloc.get();

        for (size_t input_first = 0; input_first < (size_t)cache_ngen;) {
#ifdef FINDHAP_LOW_MEMORY_PLUS
        const size_t input_count = genotype_cache->prepare_sequential(input_first,
            std::min(cache_expanded.input_batch_size(), (size_t)cache_ngen - input_first));
        WorkerFailure expansion_failure;
#else
        const size_t input_count = std::min(cache_expanded.input_batch_size(), (size_t)cache_ngen - input_first);
#endif
        cache_expanded.begin_input(input_first, input_count);
#if defined(__APPLE__) && defined(__aarch64__)
        #pragma omp parallel private(n, idnum, chipn, loc, nn, locus, seg, pnt, l, hap, anmlmiss) reduction(+: expanded_nhigh, p_sumfreq[:loci], p_nfreq[:loci], p_sumcurr[:loci], p_cfreq[:loci], p_ofreq[:loci], genfreq[:6]) num_threads(threads)
        {
            findhap::macos::worker_enter();
            #pragma omp for schedule(FINDHAP_ROW_SCHEDULE)
#else
        #pragma omp parallel for private(n, idnum, chipn, loc, nn, locus, seg, pnt, l, hap, anmlmiss) \
                reduction(+: expanded_nhigh, p_sumfreq[:loci], p_nfreq[:loci], p_sumcurr[:loci], p_cfreq[:loci], p_ofreq[:loci], genfreq[:6]) \
                schedule(FINDHAP_ROW_SCHEDULE) num_threads(threads)
#endif
        for (n = (int)input_first + 1; n <= (int)(input_first + input_count); n++) {
            int8_t* expanded = expanded_scratch.get() + (size_t)omp_get_thread_num() * expansion_loci_stride;
            int l_idnum = p_cache_id[n - 1];
            int l_chipn = p_cache_chipn[n - 1];
            int l_loc = p_cache_loc[n - 1];
            int l_nn = nhash(l_idnum, 0, p_ids, maxped2, maxn);
            if (l_nn == 0) {
                p_cache_eqns_nn[n - 1] = 0;
                memset(expanded, missing, loci);
                p_cache_called_cnt[n - 1] = 0;
#ifdef FINDHAP_LOW_MEMORY
                cache_expanded.store_row(n - 1, expanded);
#endif
                continue;
            }
            if (p_chiplen[l_chipn - 1] != l_loc) {
                #pragma omp critical
                {
                    status_printf(" Chip lengths differ in genotypes.txt vs chromosome.data: %d %d  for chip %d  animal %d\n",
                           p_chiplen[l_chipn - 1], l_loc, l_chipn, l_idnum);
                    exit(1);
                }
            }
            p_cache_eqns_nn[n - 1] = p_eqns[l_nn];
            if (p_eqns[l_nn] > 0) p_chip_arr[p_eqns[l_nn] - 1] = l_chipn;
            // Pad low density to max loci
            memset(expanded, missing, loci);
            p_cache_called_cnt[n - 1] = 0;
            const int8_t* raw_genotype;
#ifdef FINDHAP_LOW_MEMORY_PLUS
            try {
#endif
                raw_genotype = genotype_cache->row(n - 1, l_loc,
                    raw_scratch.get() + (size_t)omp_get_thread_num() * expansion_raw_stride);
#ifdef FINDHAP_LOW_MEMORY_PLUS
            } catch (...) {
                expansion_failure.capture();
                continue;
            }
#endif
            const auto copy_calls = [&](int* observed_by_chromosome, auto local_counts) {
                for (int ll = 1; ll <= l_loc; ll++) {
                    int cl = p_chiplist[CHIPIDX(ll, l_chipn, loci)];
                    if (cl < 1 || cl > loci) continue;
                    expanded[cl - 1] = raw_genotype[ll - 1];
                    if (raw_genotype[ll - 1] <= 2) {
                        p_cache_called_cnt[n - 1]++;
                        if constexpr (decltype(local_counts)::value)
                            ++observed_by_chromosome[locus_chromosome[cl - 1]];
                    } else {
                        expanded[cl - 1] = missing;
                    }
                }
            };
            const int equation = p_eqns[l_nn];
            if (count_chromosome_calls && equation > 0)
                copy_calls(chromosome_called.data() + size_t(equation - 1) * chromosome_count, std::true_type{});
            else
                copy_calls(nullptr, std::false_type{});
            if (p_eqns[l_nn] > 0) p_called[p_eqns[l_nn] - 1] = p_cache_called_cnt[n - 1];
            // Fill genotype from previous hap list
            if (step > 1) {
#if FINDHAP_SPLIT_TYPED_SNAPSHOT
                const int snapshot_animal = exist15 ? n : previous_row[p_cache_eqns_nn[n - 1]];
#else
                const int snapshot_animal = exist15 ? n : p_cache_eqns_nn[n - 1];
#endif
                int l_hap[2];
                for (int l_seg = 1; l_seg <= prevsegs; l_seg++) {
                    for (int l_pnt = 1; l_pnt <= 2; l_pnt++) {
                        l_hap[l_pnt - 1] = p_prevkeephap[KHIDX(l_pnt, snapshot_animal, l_seg, typed_snapshot_rows)];
                    }
                    if (l_hap[0] > 0 && l_hap[1] > 0) {
                        const int8_t* previous1 = p_prevhaplist + p_prevhap_offsets[l_seg - 1]
                            + size_t(l_hap[0] - 1) * previous_library::row_bytes(prevmaxlen);
                        const int8_t* previous2 = p_prevhaplist + p_prevhap_offsets[l_seg - 1]
                            + size_t(l_hap[1] - 1) * previous_library::row_bytes(prevmaxlen);
                        previous_library::merge<true>(expanded+p_prevstartloc[l_seg]-1, previous1, previous2,
                                                      0, p_prevlen[l_seg], missing);
                    }
                }
            }
            // Compute the unchanged first-iteration statistics while this
            // animal's expanded row is resident, then retain only packed state.
            nn = p_cache_eqns_nn[n - 1];
            if (nn != 0) {
                anmlmiss = 0;
                for (locus = 1; locus <= loci; locus++) {
                    if (expanded[locus - 1] != missing) {
                        p_sumfreq[locus - 1] += expanded[locus - 1];
                        p_nfreq[locus - 1]++;
                        if (p_birth[nn - 1] >= curryr) {
                            p_sumcurr[locus - 1] += expanded[locus - 1];
                            p_cfreq[locus - 1]++;
                        }
                        if (step == 1) p_ofreq[locus - 1]++;
                    } else {
                        anmlmiss++;
                    }
                }
                if (chromosome_processing) {
                    // Count while the expanded row is resident, including calls filled
                    // from the previous segment-length stage.
                    for (int c = 0; c < chromosome_count; ++c) {
                        const int first = loc1[c], last = locN[c];
                        if (first < 1 || first > last) continue;
                        const int64_t before = genfreq[missing];
                        for (int site = first; site <= last; ++site)
                            genfreq[expanded[site - 1]]++;
                        const int64_t missing_calls = genfreq[missing] - before;
                        const int chromosome_loci = last - first + 1;
                        auto& density = chromosome_high[size_t(c) * maxped + nn - 1];
                        if (exist15 || missing_calls <= 0.6 * chromosome_loci) density = 1;
                        else if (missing_calls < 0.95 * chromosome_loci) density = 2;
                    }
                } else if (report_input_histogram) {
#if TURBOHAP_NATIVE_MILAN && defined(FINDHAP_LOW_MEMORY)
                    count_expanded_row(expanded, loci, genfreq);
#else
                    for (locus = 1; locus <= loci; locus++)
                        genfreq[expanded[locus - 1]]++;
#endif
                }
                if (!chromosome_processing) {
                    if (findhap::whole_genome_high_density || anmlmiss <= 0.6 * loci || exist15) {
                        expanded_nhigh++;
                        p_high[nn - 1] = 1;
                    } else if (anmlmiss < 0.95 * loci) {
                        p_high[nn - 1] = 2;
                    }
                }
                cache_expanded.store_row(n - 1, expanded);
            }
        }
#if defined(__APPLE__) && defined(__aarch64__)
        }
#endif
#ifdef FINDHAP_LOW_MEMORY_PLUS
        expansion_failure.rethrow("genotype expansion");
#endif
        cache_expanded.end_input();
        input_first += input_count;
        }
        cache_expanded.finish_input();
        historical_typed_assignments.reset();
#if FINDHAP_SPLIT_TYPED_SNAPSHOT
        prev_typed_assignments.reset();
#endif
#ifdef FINDHAP_LOW_MEMORY_PLUS
        genotype_cache->release_batch();
#endif
        expanded_scratch.reset();
        raw_scratch.reset();
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
        if (read_assignments_in_place)
            memset(keephap.get(), 0, (size_t)2 * maxped * maxseg * sizeof(HaplotypeId));
#endif
        // ---- End pre-expansion ----
        report_events.phase("Genotype expansion", "completed", step);

        th_positions16::Context placement16(cache_ngen, cache_eqns_nn.get(), maxseg,
            std::any_of(&len_arr[1], &len_arr[1]+maxseg, [](int x){return x>128;}));
        for (iter = iter1; iter <= iters; iter++) {
            report_events.emit("iteration_start", step, iter);
            legacy_printf(" Step  %d   Haplotype iteration  %d\n", step, iter);
            if (iter >= iters / 2) switch_val = 0;
            notfound = 0;
            n13 = 0;
            nhigh = iter == iter1 ? expanded_nhigh : 0;
            nmed = 0;

            if (iter > iter1) {
                // Zero active hapfreq entries
#if defined(__APPLE__) && defined(__aarch64__)
                #pragma omp parallel num_threads(threads)
                {
                    findhap::macos::worker_enter();
                    #pragma omp for
#else
                #pragma omp parallel for num_threads(threads)
#endif
                for (seg = 1; seg <= maxseg; seg++) {
                    // i is shared outside this worksharing loop. A local
                    // counter prevents incomplete resets under concurrency.
                    for (int hap = 1; hap <= nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE]; hap++) {
                        hapfreq_arr[IDX2(hap, seg, maxhap)] = 0;
                    }
                }
#if defined(__APPLE__) && defined(__aarch64__)
                }
#endif
            }

            // Serial pre-pass
            for (n = 1; n <= cache_ngen; n++) {
                nn = cache_eqns_nn[n - 1];
                if (nn == 0) {
                    if (iter == iter1 && step == 1)
                        status_printf(" no pedigree for genotyped animal  %d\n", cache_id[n - 1]);
                    continue;
                }
                n13++;
                listeqn[nn] = n13;
            }

            if (!chromosome_processing && iter == 2) {
#if defined(__APPLE__) && defined(__aarch64__)
                #pragma omp parallel private(n, nn) reduction(+: nmed) num_threads(threads)
                {
                    findhap::macos::worker_enter();
                    #pragma omp for schedule(static)
#else
                #pragma omp parallel for private(n, nn) reduction(+: nmed) \
                    schedule(static) num_threads(threads)
#endif
                for (n = 1; n <= cache_ngen; n++) {
                    nn = cache_eqns_nn[n - 1];
                    if (nn == 0) continue;
                    if (high[nn - 1] != 0) nmed++;
                }
#if defined(__APPLE__) && defined(__aarch64__)
                }
#endif
            }

            // ---- Parallel segment processing ----
            report_events.phase("Population matching", "started", step, iter);
            // The reference rereads the input row for each iteration. Keep
            // conflicts local to the current match. Overlapping prior segments
            // can still share the dense row during their single update pass.
            for (size_t tile_first = 0; tile_first < (size_t)maxseg;) {
            WorkerFailure population_failure;
#ifdef FINDHAP_LOW_MEMORY
            const size_t tile_end = maxseg;
            const int population_threads = cache_expanded.population_workers(threads);
            auto population_workers = cache_expanded.make_population_workers(population_threads);
#else
            const size_t tile_end = cache_expanded.tile_end(tile_first, threads);
#endif
#ifndef FINDHAP_LOW_MEMORY
            cache_expanded.begin_tile(tile_first, tile_end);
            #pragma omp parallel num_threads(threads) firstprivate(switch_val)
#else
            #pragma omp parallel num_threads(population_threads) firstprivate(switch_val)
#endif
            {
                findhap::macos::worker_enter();
                int n, nn, j, k, l, pnt, pedx_temp, length, found_temp;
                int suggest[16] = {0}; // Thread-private initialized ONCE to zero
                int l_found[2];
                int l_pedx[2];
                std::vector<int8_t> segment_scratch;
                try {
                    segment_scratch.resize(maxlen);
                } catch (...) {
                    population_failure.capture();
                }
#ifdef FINDHAP_LOW_MEMORY
                auto& population_worker = *population_workers[omp_get_thread_num()];
#endif
                #pragma omp for schedule(dynamic, 1)
                for (seg = (int)tile_first + 1; seg <= (int)tile_end; seg++) {
                if (population_failure.failed()) continue;
                try {
#ifdef FINDHAP_LOW_MEMORY
                population_worker.begin_segment(seg - 1);
#endif
                auto& chosen16=placement16.sites[seg];
                if(iter==iter1 && !placement16.draw.rows.empty()) {
                    th_positions16::choose(chosen16,placement16.draw,len_arr[seg],
                        [&](int r)->const int8_t* {
#ifdef FINDHAP_LOW_MEMORY
                            return population_worker.segment(r,segment_scratch.data());
#else
                            return cache_expanded.segment(r,seg-1,segment_scratch.data());
#endif
                        });
                }
                if(iter==iter1 && chosen16.sample && len_arr[seg]>128 && !one_only19(len_arr[seg]))
                    chosen16.extend(len_arr[seg],six20(len_arr[seg]));
                // Own this index only during one population segment pass.
                // Rebuild after pedigree/prior mutations in later iterations.
                if (len_arr[seg] <= 128) {
                std::unique_ptr<short18_CandidateIndex> candidate_index;
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                turbohap_reporting::StandardIndexTrace index_trace;
#endif
                const uint8_t* segment_high = chromosome_processing
                    ? chromosome_high.data() + size_t(chromosome_slot[seg - 1]) * maxped
                    : high.get();
                const bool x_segment = uses_x_context(seg);
                for (n = 1; n <= cache_ngen; n++) {
                    nn = cache_eqns_nn[n - 1];
                    if (nn == 0) continue;
                    if (iter == iter1 && segment_high[nn - 1] != 1) continue;
                    if (iter == 2 && segment_high[nn - 1] == 0) continue;
                    // short18_listhap<1> starts after all 16 suggestion slots.
#if FINDHAP_POP_SKIP_UNUSED
                    if (switch_val == 0)
#endif
                    for (int s = 0; s < 16; s++) suggest[s] = 0;
                    for (pnt = 1; pnt <= 2; pnt++) {
                        l_pedx[pnt - 1] = ped[IDX2(pnt, nn, 2)];
                    }
                    if (sexv[nn - 1] == 'M' && x_segment)
                        l_pedx[0] = l_pedx[1];
                    for (pnt = 1; pnt <= 2; pnt++) {
                        if (l_pedx[pnt - 1] > 0) {
                            const auto code = listeqn[l_pedx[pnt - 1]] > 0 ? InheritanceCode::unmatched
                                : pnt == 1 ? InheritanceCode::sire_without_genotype
                                           : InheritanceCode::dam_without_genotype;
                            patmat[PMIDX(nn, seg, maxped)].set(pnt - 1, code);
                            // Inheritance initialisation above also runs when
                            // the population matcher skips relative suggestions.
#if FINDHAP_POP_SKIP_UNUSED
                            if (switch_val == 0)
#endif
                            for (j = 1; j <= 2; j++) {
                                suggest[(pnt - 1) * 8 + (j - 1) * 4] =
                                    keephap[KHIDX(j, l_pedx[pnt - 1], seg, maxped)];
                                if (keephap[KHIDX(j, l_pedx[pnt - 1], seg, maxped)] == 0) {
                                    if (ped[IDX2(j, l_pedx[pnt - 1], 2)] > 0) {
                                        for (k = 1; k <= 2; k++) {
                                            suggest[(pnt - 1) * 8 + (j - 1) * 4 + (k - 1) * 2] =
                                                keephap[KHIDX(k, ped[IDX2(j, l_pedx[pnt - 1], 2)], seg, maxped)];
                                            if (keephap[KHIDX(k, ped[IDX2(j, l_pedx[pnt - 1], 2)], seg, maxped)] == 0) {
                                                if (ped[IDX2(k, ped[IDX2(j, l_pedx[pnt - 1], 2)], 2)] > 0) {
                                                    for (l = 1; l <= 2; l++) {
                                                        suggest[(pnt - 1) * 8 + (j - 1) * 4 + (k - 1) * 2 + l - 1] =
                                                            keephap[KHIDX(l, ped[IDX2(k, ped[IDX2(j, l_pedx[pnt - 1], 2)], 2)], seg, maxped)];
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    } // end pnt loop

                    length = len_arr[seg];
#ifdef FINDHAP_LOW_MEMORY
                    int8_t* working_genotype = population_worker.segment(n - 1, segment_scratch.data());
#else
                    int8_t* working_genotype = cache_expanded.segment(n - 1, seg - 1, segment_scratch.data());
#endif
                    if (!candidate_index && length >= FINDHAP_POP_INDEX_LENGTH && nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE] >= FINDHAP_POP_INDEX_HAPS) {
                        candidate_index = std::make_unique<short18_CandidateIndex>(length,
                            haplist_arr.get() + (size_t)(seg - 1) * maxhap * maxlen,
                            maxlen, nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE]);
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                        if (report_events.enabled()) candidate_index->report_to(&index_trace);
#endif
                    }
                    if (iter1 != iters && working_genotype != segment_scratch.data()) {
                        std::memcpy(segment_scratch.data(), working_genotype, length);
                        working_genotype = segment_scratch.data();
                    }
                    if (switch_val == 1) {
                        short18_listhap<1>(working_genotype,
                                haplist_arr.get(), hapfreq_arr.get(), order_arr.get(), suggest,
                                length, maxlen, nhap_arr.get(), maxhap, seg, maxseg, l_found, errate, candidate_index.get());
                    } else {
                        short18_listhap<0>(working_genotype,
                                haplist_arr.get(), hapfreq_arr.get(), order_arr.get(), suggest,
                                length, maxlen, nhap_arr.get(), maxhap, seg, maxseg, l_found, errate, candidate_index.get());
                    }
                    if (switch_val == 0) {
                        if (!(keephap[KHIDX(1, nn, seg, maxped)] == l_found[1] &&
                              keephap[KHIDX(2, nn, seg, maxped)] == l_found[0])) {
                            keephap[KHIDX(1, nn, seg, maxped)] = l_found[0];
                            keephap[KHIDX(2, nn, seg, maxped)] = l_found[1];
#ifdef FINDHAP_DEBUG
                            if (seg == 1) {
                                FILE* fp = fopen("cpp_keephap.txt", "a");
                                if (fp) {
                                    fprintf(fp, " n= %d  keephap1= %d  keephap2= %d\n", n, l_found[0], l_found[1]);
                                    fclose(fp);
                                }
                            }
#endif
                        }
                    }
                } // end n loop
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                report_events.standard_index_fallback(index_trace, short18_ActiveOrderedLookup::max_positions,
                                                       "population", step, iter, chro[seg - 1], seg);
#endif
                } else {
                std::unique_ptr<CandidateIndex> candidate_index;
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                turbohap_reporting::StandardIndexTrace index_trace;
#endif
                const uint8_t* segment_high = chromosome_processing
                    ? chromosome_high.data() + size_t(chromosome_slot[seg - 1]) * maxped
                    : high.get();
                const bool x_segment = uses_x_context(seg);
                for (n = 1; n <= cache_ngen; n++) {
                    nn = cache_eqns_nn[n - 1];
                    if (nn == 0) continue;
                    if (iter == iter1 && segment_high[nn - 1] != 1) continue;
                    if (iter == 2 && segment_high[nn - 1] == 0) continue;
                    // listhap<1> starts after all 16 suggestion slots.
#if FINDHAP_POP_SKIP_UNUSED
                    if (switch_val == 0)
#endif
                    for (int s = 0; s < 16; s++) suggest[s] = 0;
                    for (pnt = 1; pnt <= 2; pnt++) {
                        l_pedx[pnt - 1] = ped[IDX2(pnt, nn, 2)];
                    }
                    if (sexv[nn - 1] == 'M' && x_segment)
                        l_pedx[0] = l_pedx[1];
                    for (pnt = 1; pnt <= 2; pnt++) {
                        if (l_pedx[pnt - 1] > 0) {
                            const auto code = listeqn[l_pedx[pnt - 1]] > 0 ? InheritanceCode::unmatched
                                : pnt == 1 ? InheritanceCode::sire_without_genotype
                                           : InheritanceCode::dam_without_genotype;
                            patmat[PMIDX(nn, seg, maxped)].set(pnt - 1, code);
                            // Inheritance initialisation above also runs when
                            // the population matcher skips relative suggestions.
#if FINDHAP_POP_SKIP_UNUSED
                            if (switch_val == 0)
#endif
                            for (j = 1; j <= 2; j++) {
                                suggest[(pnt - 1) * 8 + (j - 1) * 4] =
                                    keephap[KHIDX(j, l_pedx[pnt - 1], seg, maxped)];
                                if (keephap[KHIDX(j, l_pedx[pnt - 1], seg, maxped)] == 0) {
                                    if (ped[IDX2(j, l_pedx[pnt - 1], 2)] > 0) {
                                        for (k = 1; k <= 2; k++) {
                                            suggest[(pnt - 1) * 8 + (j - 1) * 4 + (k - 1) * 2] =
                                                keephap[KHIDX(k, ped[IDX2(j, l_pedx[pnt - 1], 2)], seg, maxped)];
                                            if (keephap[KHIDX(k, ped[IDX2(j, l_pedx[pnt - 1], 2)], seg, maxped)] == 0) {
                                                if (ped[IDX2(k, ped[IDX2(j, l_pedx[pnt - 1], 2)], 2)] > 0) {
                                                    for (l = 1; l <= 2; l++) {
                                                        suggest[(pnt - 1) * 8 + (j - 1) * 4 + (k - 1) * 2 + l - 1] =
                                                            keephap[KHIDX(l, ped[IDX2(k, ped[IDX2(j, l_pedx[pnt - 1], 2)], 2)], seg, maxped)];
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    } // end pnt loop

                    length = len_arr[seg];
#ifdef FINDHAP_LOW_MEMORY
                    int8_t* working_genotype = population_worker.segment(n - 1, segment_scratch.data());
#else
                    int8_t* working_genotype = cache_expanded.segment(n - 1, seg - 1, segment_scratch.data());
#endif
                    if (!candidate_index && length >= FINDHAP_POP_INDEX_LENGTH && nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE] >= FINDHAP_POP_INDEX_HAPS) {
                        candidate_index = std::make_unique<CandidateIndex>(length,
                            haplist_arr.get() + (size_t)(seg - 1) * maxhap * maxlen,
                            maxlen, nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE],
                            chosen16.sample ? chosen16.sites.data() : nullptr,
                            chosen16.sample && !one_only19(length) ? chosen16.second.data() : nullptr,
                            chosen16.more_count ? chosen16.later.data() : nullptr);
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                        if (report_events.enabled()) candidate_index->report_to(&index_trace);
#endif
                    }
                    if (iter1 != iters && working_genotype != segment_scratch.data()) {
                        std::memcpy(segment_scratch.data(), working_genotype, length);
                        working_genotype = segment_scratch.data();
                    }
                    if (switch_val == 1) {
                        listhap<1>(working_genotype,
                                haplist_arr.get(), hapfreq_arr.get(), order_arr.get(), suggest,
                                length, maxlen, nhap_arr.get(), maxhap, seg, maxseg, l_found, errate, candidate_index.get());
                    } else {
                        listhap<0>(working_genotype,
                                haplist_arr.get(), hapfreq_arr.get(), order_arr.get(), suggest,
                                length, maxlen, nhap_arr.get(), maxhap, seg, maxseg, l_found, errate, candidate_index.get());
                    }
                    if (switch_val == 0) {
                        if (!(keephap[KHIDX(1, nn, seg, maxped)] == l_found[1] &&
                              keephap[KHIDX(2, nn, seg, maxped)] == l_found[0])) {
                            keephap[KHIDX(1, nn, seg, maxped)] = l_found[0];
                            keephap[KHIDX(2, nn, seg, maxped)] = l_found[1];
#ifdef FINDHAP_DEBUG
                            if (seg == 1) {
                                FILE* fp = fopen("cpp_keephap.txt", "a");
                                if (fp) {
                                    fprintf(fp, " n= %d  keephap1= %d  keephap2= %d\n", n, l_found[0], l_found[1]);
                                    fclose(fp);
                                }
                            }
#endif
                        }
                    }
                } // end n loop
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                report_events.standard_index_fallback(index_trace, ActiveOrderedLookup::max_positions,
                                                       "population", step, iter, chro[seg - 1], seg);
#endif
                }
#ifdef FINDHAP_LOW_MEMORY
                population_worker.end_segment();
#endif
                } catch (...) {
                    population_failure.capture();
                }
            } // end seg loop
            } // Close omp parallel block
            population_failure.rethrow("population matching");
#ifdef FINDHAP_LOW_MEMORY
            cache_expanded.finish_population_workers(population_workers);
#else
            cache_expanded.end_tile(tile_end);
#endif
            tile_first = tile_end;
            }
            cache_expanded.finish_population();

            report_events.phase("Population matching", "completed", step, iter);

            // ---- Allele frequency report ----
            if (iter == iter1) {
                legacy_printf(" %d records read from file genotypes.txt\n", n13);
                if (!chromosome_processing && nhigh < n13) {
                    legacy_printf(" %d high  density genotypes used in iter 1\n", nhigh);
                    legacy_printf(" %d lower density genotypes used in later iters\n", n13 - nhigh);
                }
                legacy_printf("\n");
                legacy_printf(" Frequency of genotype codes input in step  %d\n", step);
                for (i = 0; i <= 9; i++) {
                    if (genfreq[i] > 0)
                        legacy_printf("%15ld genotypes with code %2d%12.5f%%\n",
                               (long)genfreq[i], i, 100.0 * genfreq[i] / n13 / loci);
                }
                for (locus = 1; locus <= loci; locus++) {
                    if (nfreq[locus - 1] > 0) {
                        freq[locus - 1] = 0.5f * sumfreq_arr[locus - 1] / nfreq[locus - 1];
                    } else {
                        freq[locus - 1] = 0.5f;
                    }
                }
                legacy_printf("\n");
                legacy_printf(" Allele frequencies estimated\n");
                for (locus = 1; locus <= std::min(10, loci); locus++) {
                    legacy_printf("%8.4f", freq[locus - 1]);
                }
                legacy_printf("\n\n");
            }
            if (!chromosome_processing && iter == 2 && nmed < n13 && nmed != nhigh) {
                legacy_printf(" %d medium and high density genotypes used in iter 2\n", nmed);
                legacy_printf(" %d low density genotypes used in iters 3+\n", n13 - nmed);
            }

            ncross = 0;
            if (iter == iters && step == steps) {
                constexpr const char* header = " animkey pntkey segment endloc beginloc new_hap pnthap1 pnthap2\n";
                if (chromosome_processing) {
                    for (const auto& result : chromosome_results)
                        if (result.crossovers) fputs(header, result.crossovers);
                } else fputs(header, fp27);
            }

            // Count genotyped progeny
            if (step == 1 && iter == iter1) {
                maxprog = 0;
                for (i = nped; i >= 1; i--) {
                    if (listeqn[i] > 0 || gprog[i] >= 3) {
                        for (pnt = 1; pnt <= 2; pnt++) {
                            if (ped[IDX2(pnt, i, 2)] > 0 && listeqn[ped[IDX2(3 - pnt, i, 2)]] > 0) {
                                gprog[ped[IDX2(pnt, i, 2)]]++;
                                if (gprog[ped[IDX2(pnt, i, 2)]] > maxprog) {
                                    maxprog = gprog[ped[IDX2(pnt, i, 2)]];
                                    maxpnt = animkey[ped[IDX2(pnt, i, 2)]];
                                }
                            }
                        }
                    }
                }
                if (maxprog > 0)
                    legacy_printf("%9d maximum genotyped progeny for parent id = %9d\n", maxprog, maxpnt);
            }

            // Set up parent location vector
            int progeny_slot = 1;
            for (i = 1; i <= nped; i++) {
                if (prog[i] > 0) {
                    if (!compact_progeny || listeqn[i] == 0) {
                        pntloc[i] = progeny_slot;
                        progeny_slot += prog[i];
                    } else {
                        // Role cursors still advance for every recorded link.
                        pntloc[i] = 0;
                    }
                    if (prog[i] >= maxprog) maxpnt = animkey[i];
                    maxprog = std::max(maxprog, prog[i]);
                }
            }
            if (step == 1 && iter == iter1) {
                legacy_printf("%9d maximum progeny for parent id = %9d\n", maxprog, maxpnt);
                legacy_printf("\n");
            }
#ifdef FINDHAP_DEBUG
            // Diagnostic dump of nhap
            {
                FILE* fp98 = fopen("cpp_diag.txt", "a");
                if (fp98) {
                    fprintf(fp98, "=== NHAP AFTER STEP %d ITER %d ===\n", step, iter);
                    for (seg = 1; seg <= maxseg; seg++) {
                        fprintf(fp98, "seg=%d nhap=%d\n", seg, nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE]);
                    }
                    fclose(fp98);
                }
            }
#endif

            if (switch_val == 1) continue;
            report_events.phase("Pedigree matching", "started", step, iter);
            memset(suggest, 0, sizeof(suggest));

            // ===================================================================
            // Pedigree matching and inheritance correction
            // ===================================================================

            // Destination segments own disjoint mutable library state. Keep
            // the original animal order within each segment; do not parallelise
            // families or generations sharing a parent or haplotype library.
            WorkerFailure rematch_failure;
#if FINDHAP_LM_IN_PLACE_ASSIGNMENTS
            const int untyped_snapshot_rows = static_cast<int>(untyped_animals.size());
            auto snapshot_animal = [&](int animal) noexcept { return untyped_snapshot_row[animal]; };
#elif FINDHAP_SPLIT_TYPED_SNAPSHOT
            const int untyped_snapshot_rows = previous_untyped_rows;
            auto snapshot_animal = [&](int animal) noexcept { return -previous_row[animal]; };
#else
            const int untyped_snapshot_rows = maxped;
            auto snapshot_animal = [](int animal) noexcept { return animal; };
#endif
#if FINDHAP_PEDIGREE_REMATCH == 2
            if (step > 1 && !exist15 && rematch_plan.disjoint) {
                std::vector<int> rematch_animals;
                for (int animal = 1; animal <= nped; ++animal)
                    if (listeqn[animal] == 0) rematch_animals.push_back(animal);
                if (!rematch_animals.empty()) {
                    #pragma omp parallel num_threads(threads)
                    {
                        findhap::macos::worker_enter();
                        int local_suggest[16] = {};
                        std::vector<int8_t> reconstructed;
                        #pragma omp for schedule(dynamic, 1)
                        for (int current = 1; current <= maxseg; ++current) {
                            if (rematch_failure.failed()) continue;
                            try {
                                const int length = len_arr[current];
                                reconstructed.resize(length);
                                std::unique_ptr<CandidateIndex> candidate_index;
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                                turbohap_reporting::StandardIndexTrace index_trace;
#endif
                                for (int animal : rematch_animals) {
                                    const int known = pedigree_rematch::reconstruct<true>(
                                        reconstructed.data(), length, snapshot_animal(animal), untyped_snapshot_rows,
                                        rematch_plan.segments[current - 1], prevkeephap.get(),
                                        prevhaplist.get(), prevhap_offsets.data(), prevmaxlen, missing);
                                    if (known == 0) continue;
                                    if (!candidate_index && length >= FINDHAP_POP_INDEX_LENGTH) {
                                        const int count = nhap_arr[(current - 1) * FINDHAP_NHAP_STRIDE];
                                        if (count >= FINDHAP_POP_INDEX_HAPS) {
                                            candidate_index = std::make_unique<CandidateIndex>(length,
                                                haplist_arr.get() + size_t(current - 1) * maxhap * maxlen,
                                                maxlen, count);
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                                            if (report_events.enabled()) candidate_index->report_to(&index_trace);
#endif
                                        }
                                    }
                                    int local_found[2] = {};
                                    listhap<0>(reconstructed.data(), haplist_arr.get(), hapfreq_arr.get(),
                                               order_arr.get(), local_suggest, length, maxlen,
                                               nhap_arr.get(), maxhap, current, maxseg, local_found, errate,
                                               candidate_index.get());
                                    if (local_found[0] != local_found[1]) {
                                        keephap[KHIDX(1, animal, current, maxped)] = local_found[0];
                                        keephap[KHIDX(2, animal, current, maxped)] = local_found[1];
                                    }
                                }
#if FINDHAP_USE_ORDERED && !defined(FINDHAP_LOW_MEMORY)
                                report_events.standard_index_fallback(index_trace, ActiveOrderedLookup::max_positions,
                                    "pedigree_rematch", step, iter, chro[current - 1], current);
#endif
                            } catch (...) {
                                rematch_failure.capture();
                            }
                        }
                    }
                    rematch_failure.rethrow("pedigree rematching");
                    // Preserve the legacy shared loop endpoint as well as the
                    // result state; later pedigree code observes this variable.
                    seg = prevsegs + 1;
                }
                i = nped + 1;
            } else
#endif
            {
            // Use previous haplotypes of imputed dams
            for (i = 1; i <= nped; i++) {
                if (step > 1 && listeqn[i] == 0 && !exist15) {
                    // Create genotypes from previous haplotypes
                    for (int ll = 0; ll < loci; ll++) genotype[ll] = 5;
                    for (seg = 1; seg <= prevsegs; seg++) {
                        for (pnt = 1; pnt <= 2; pnt++) {
                            hap[pnt - 1] = prevkeephap[KHIDX(pnt, snapshot_animal(i), seg, untyped_snapshot_rows)];
                        }
                        if (hap[0] > 0 && hap[1] > 0) {
                            const int8_t* previous1 = prevhaplist.get() + prevhap_offsets[seg - 1]
                                + size_t(hap[0] - 1) * previous_library::row_bytes(prevmaxlen);
                            const int8_t* previous2 = prevhaplist.get() + prevhap_offsets[seg - 1]
                                + size_t(hap[1] - 1) * previous_library::row_bytes(prevmaxlen);
                            previous_library::merge<false>(genotype.get()+prevstartloc[seg]-1, previous1, previous2,
                                                           0, prevlen[seg], missing);
                        }
                    }
#if defined(__APPLE__) && defined(__aarch64__)
                    #pragma omp parallel private(length, l, locus, found, known) num_threads(threads)
                    {
                        findhap::macos::worker_enter();
                        #pragma omp for
#else
                    #pragma omp parallel for private(length, l, locus, found, known) num_threads(threads)
#endif
                    for (seg = 1; seg <= maxseg; seg++) {
                        known = 0;
                        for (l = 1; l <= len_arr[seg]; l++) {
                            locus = startloc[seg] + l - 1;
                            if (genotype[locus - 1] != missing) known++;
                        }
                        int l_found[2] = {0, 0};
                        length = len_arr[seg];
                        if (known > 0) {
                            try {
                                if (switch_val == 1) {
                                    listhap<1>(&genotype[startloc[seg] - 1],
                                        haplist_arr.get(), hapfreq_arr.get(), order_arr.get(), suggest,
                                        length, maxlen, nhap_arr.get(), maxhap, seg, maxseg, l_found, errate);
                                } else {
                                    listhap<0>(&genotype[startloc[seg] - 1],
                                        haplist_arr.get(), hapfreq_arr.get(), order_arr.get(), suggest,
                                        length, maxlen, nhap_arr.get(), maxhap, seg, maxseg, l_found, errate);
                                }
                            } catch (...) {
                                rematch_failure.capture();
                                continue;
                            }
                            if (l_found[0] != l_found[1]) {
                                keephap[KHIDX(1, i, seg, maxped)] = l_found[0];
                                keephap[KHIDX(2, i, seg, maxped)] = l_found[1];
                            }
                        }
                    }
#if defined(__APPLE__) && defined(__aarch64__)
                    }
#endif
                    rematch_failure.rethrow("pedigree rematching");
                }
            }

            }

            // Each chromosome owns disjoint segment/genotype/frequency state.
            // Preserve animal order within it, including parent mutations and
            // adjacent-segment orientation. Final-pass batches emit records in
            // the original animal/segment order; the fallback keeps that traversal.
            const bool final_pedigree = iter == iters && step == steps;
            const bool scoped_final = chromosome_processing && final_pedigree &&
                FINDHAP_PEDIGREE_CHROMOSOMES && chromosome_count >= threads;
            const bool ordered_final = !scoped_final && FINDHAP_PEDIGREE_ORDERED_FINAL && final_pedigree &&
                FINDHAP_PEDIGREE_CHROMOSOMES && chromosome_count >= threads &&
                (exist15 ? prior_hot::SparseCrossoverBatch::capacity(size_t(maxseg)) : findhap::OrderedCrossoverBatch::capacity(size_t(maxseg))) > 0;
            const bool chromosome_pass = FINDHAP_PEDIGREE_CHROMOSOMES &&
                chromosome_count >= threads && (!final_pedigree || ordered_final || scoped_final);
            constexpr size_t half_crossover_budget = FINDHAP_CROSSOVER_BATCH_BYTES / 2;
            const bool overlap_crossovers = FINDHAP_OVERLAP_CROSSOVERS && ordered_final &&
                !chromosome_processing && threads > 1 &&
                !FINDHAP_PEDIGREE_SERIAL_FINAL &&
                (exist15 ? prior_hot::SparseCrossoverBatch::capacity(size_t(maxseg), half_crossover_budget) : findhap::OrderedCrossoverBatch::capacity(size_t(maxseg), half_crossover_budget)) > 0;
            std::unique_ptr<prior_hot::SparseCrossoverBatch> crossover_batches[2];
            if (ordered_final) {
                const size_t budget = overlap_crossovers ? half_crossover_budget : FINDHAP_CROSSOVER_BATCH_BYTES;
                crossover_batches[0] = std::make_unique<prior_hot::SparseCrossoverBatch>(size_t(maxseg), budget, exist15);
                if (overlap_crossovers)
                    crossover_batches[1] = std::make_unique<prior_hot::SparseCrossoverBatch>(size_t(maxseg), budget, exist15);
            }
            constexpr size_t scoped_crossover_bytes = 65536;
            std::vector<char> scoped_crossover_buffers(scoped_final ? size_t(threads) * scoped_crossover_bytes : 0);
            std::vector<int> parent_slots;
            if (chromosome_pass) {
                parent_slots.resize(2 * (size_t(maxped) + 1));
                for (int animal = 1; animal <= maxped; ++animal) {
                    // Snapshot both slots before incrementing either parent:
                    // this also preserves the case where both IDs coincide.
                    for (int parent = 1; parent <= 2; ++parent) {
                        const int id = ped[IDX2(parent, animal, 2)];
                        if (id > 0) parent_slots[2 * size_t(animal) + parent - 1] = pntloc[id];
                    }
                    for (int parent = 1; parent <= 2; ++parent) {
                        const int id = ped[IDX2(parent, animal, 2)];
                        if (id > 0) ++pntloc[id];
                    }
                }
            }
            const int pedigree_threads = FINDHAP_PEDIGREE_SERIAL_FINAL && iter == iters && step == steps ? 1 : threads;
#if FINDHAP_PEDIGREE_PLACEMENT
            std::vector<findhap::pedigree_placement::Worker> pedigree_team(
                !chromosome_pass && int(pedigree_cores.size()) == pedigree_threads ? pedigree_threads : 0);
            bool pedigree_pinned = false;
#endif
            WorkerFailure crossover_failure;
            bool crossover_batch_failed = false;
            #pragma omp parallel private(i, pnt, j, grdpnt, pnthap, mismatch, match_arr, matches, pedx, found, k, l, locus, hold) \
                reduction(+: ncross) num_threads(pedigree_threads)
            {
                findhap::macos::worker_enter();
                // These operations sit inside millions of animal/segment
                // visits. Outlining the lambdas hides loop-invariant state
                // and proved substantially slower in the qualification study.
                auto segment_parents = [&](bool male_x) __attribute__((always_inline)) {
                    const int dam = ped[IDX2(2, i, 2)];
                    return std::array<int, 2>{male_x ? dam : ped[IDX2(1, i, 2)], dam};
                };
                auto process_segment = [&](int seg, bool independent) __attribute__((always_inline)) {
                    const bool male_x = sexv[i - 1] == 'M' && uses_x_context(seg);
                    if (iter == iters && step == steps) num_cross[seg - 1] = 0;
                    int l_match[2][2] = {{0,0},{0,0}};
                    int l_matches = 0;
                    int l_found[2], l_pnthap[2];
                    int l_cross[2], l_where[2][2];

                    const auto l_pedx = segment_parents(male_x);

                    for (j = 1; j <= 2; j++) {
                        l_found[j - 1] = keephap[KHIDX(j, i, seg, maxped)];
                        if (l_found[j - 1] > 0) {
                            for (pnt = 1; pnt <= 2; pnt++) {
                                if (l_pedx[pnt - 1] > 0) {
                                    for (grdpnt = 1; grdpnt <= 2; grdpnt++) {
                                        l_pnthap[grdpnt - 1] = keephap[KHIDX(grdpnt, l_pedx[pnt - 1], seg, maxped)];
                                        if (l_pnthap[grdpnt - 1] == l_found[j - 1]) {
                                            l_match[j - 1][pnt - 1] = grdpnt;
                                            continue;
                                        }
                                        if (l_pnthap[grdpnt - 1] > 0) {
#if FINDHAP_PEDIGREE_EARLY_REJECT
                                            if (pedigree_single_conflict(
                                                    &haplist_arr[IDX3(1, l_found[j - 1], seg, maxlen, maxhap)],
                                                    &haplist_arr[IDX3(1, l_pnthap[grdpnt - 1], seg, maxlen, maxhap)],
                                                    len_arr[seg]))
                                                l_match[j - 1][pnt - 1] = 4 + grdpnt;
#else
                                            mismatch = 0;
                                            for (l = 1; l <= len_arr[seg]; l++) {
                                                if (std::abs(haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] -
                                                             haplist_arr[IDX3(l, l_pnthap[grdpnt - 1], seg, maxlen, maxhap)]) > 1)
                                                    mismatch++;
                                            }
                                            if (mismatch == 1) l_match[j - 1][pnt - 1] = 4 + grdpnt;
#endif
                                        }
                                    }
                                    if (l_pnthap[0] == l_pnthap[1] && l_match[j - 1][pnt - 1] > 0)
                                        l_match[j - 1][pnt - 1] = 7;
                                }
                            }
                        }
                        if (l_match[j - 1][0] > 0 || l_match[j - 1][1] > 0) l_matches++;
                    }

                    // Check for crossovers
                    for (j = 1; j <= 2; j++) {
                        if (l_found[j - 1] > 0 && l_matches < 2) {
                            for (pnt = 1; pnt <= 2; pnt++) {
                                if (l_pedx[pnt - 1] > 0) {
                                    for (grdpnt = 1; grdpnt <= 2; grdpnt++) {
                                        l_pnthap[grdpnt - 1] = keephap[KHIDX(grdpnt, l_pedx[pnt - 1], seg, maxped)];
                                    }
                                    if (l_pnthap[0] == 0 || l_pnthap[1] == 0) continue;
#if FINDHAP_PEDIGREE_MASK_BACKEND >= 0
                                    const auto crossover_scan = findhap_pedigree::single_crossover<FINDHAP_PEDIGREE_MASK_BACKEND>(
                                        &haplist_arr[IDX3(1, l_found[j - 1], seg, maxlen, maxhap)],
                                        &haplist_arr[IDX3(1, l_pnthap[0], seg, maxlen, maxhap)],
                                        &haplist_arr[IDX3(1, l_pnthap[1], seg, maxlen, maxhap)], len_arr[seg]);
                                    for (int start = 0; start < 2; ++start) {
                                        l_cross[start] = crossover_scan.count[start];
                                        l_where[0][start] = crossover_scan.first[start];
                                        l_where[1][start] = crossover_scan.last[start];
                                    }
#else
                                    for (grdpnt = 1; grdpnt <= 2; grdpnt++) {
                                        k = grdpnt;
                                        l_cross[grdpnt - 1] = 0;
                                        l_where[0][grdpnt - 1] = 0;
                                        l_where[1][grdpnt - 1] = len_arr[seg] + 1;
                                        for (l = 1; l <= len_arr[seg]; l++) {
                                            if (std::abs(haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] -
                                                         haplist_arr[IDX3(l, l_pnthap[k - 1], seg, maxlen, maxhap)]) > 1) {
                                                l_cross[grdpnt - 1]++;
                                                l_where[1][grdpnt - 1] = l;
                                                k = 3 - k;
                                                if (std::abs(haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] -
                                                             haplist_arr[IDX3(l, l_pnthap[k - 1], seg, maxlen, maxhap)]) > 1)
                                                    l_cross[grdpnt - 1]++;
                                            } else {
                                                if (std::abs(haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] -
                                                             haplist_arr[IDX3(l, l_pnthap[2 - k], seg, maxlen, maxhap)]) > 1 &&
                                                    l_cross[grdpnt - 1] == 0)
                                                    l_where[0][grdpnt - 1] = l;
                                            }
                                        }
                                    }
#endif
                                    // Output crossover list
                                    for (grdpnt = 1; grdpnt <= 2; grdpnt++) {
                                        if (l_cross[grdpnt - 1] == 1 && l_cross[2 - grdpnt] > 1) {
                                            ncross++;
                                            if (iter == iters && step == steps) {
                                                num_cross[seg - 1]++;
                                                if (num_cross[seg - 1] <= 10) { // legacy 80-byte, ten-record slot
                                                    char* destination = &cross_buf[(num_cross[seg - 1] - 1) * 80 + ((size_t)seg - 1) * 800];
                                                    const int reported_segment = chromosome_processing
                                                        ? seg - startseg[chromosome_slot[seg - 1]] + 1 : seg;
                                                    const int parent_id = animkey[ped[IDX2(pnt, i, 2)]];
                                                    const int first = l_where[0][grdpnt - 1], last = l_where[1][grdpnt - 1];
                                                    const int first_hap = l_pnthap[grdpnt - 1], second_hap = l_pnthap[2 - grdpnt];
                                                    if (check_crossover_width) {
                                                        try {
                                                            turbohap_output::require_crossover_fields(animkey[i], parent_id,
                                                                reported_segment, first, last, l_found[j - 1], first_hap, second_hap);
                                                        } catch (...) {
                                                            --num_cross[seg - 1];
                                                            crossover_failure.capture();
                                                            continue;
                                                        }
                                                    }
#if FINDHAP_CROSSOVER_FORMAT
                                                    turbohap_output::crossover_line(destination,
#else
                                                    snprintf(destination, 80, "%9d%9d%7d%7d%7d%7d%7d%7d",
#endif
                                                        animkey[i], parent_id, reported_segment, first, last,
                                                        l_found[j - 1], first_hap, second_hap);
                                                }
                                            }
                                            if (l_match[j - 1][pnt - 1] == 0)
                                                l_match[j - 1][pnt - 1] = 2 + grdpnt;
                                            // Fill missing from crossover haps — left segment
                                            for (l = 1; l <= l_where[0][grdpnt - 1]; l++) {
                                                if (haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] == 1 &&
                                                    haplist_arr[IDX3(l, l_pnthap[grdpnt - 1], seg, maxlen, maxhap)] != 1)
                                                    haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] =
                                                        haplist_arr[IDX3(l, l_pnthap[grdpnt - 1], seg, maxlen, maxhap)];
                                            }
                                            // Right segment
                                            for (l = l_where[1][grdpnt - 1]; l <= len_arr[seg]; l++) {
                                                if (haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] == 1 &&
                                                    haplist_arr[IDX3(l, l_pnthap[2 - grdpnt], seg, maxlen, maxhap)] != 1)
                                                    haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] =
                                                        haplist_arr[IDX3(l, l_pnthap[2 - grdpnt], seg, maxlen, maxhap)];
                                            }
                                            // Middle segment
                                            for (l = l_where[0][grdpnt - 1] + 1; l <= l_where[1][grdpnt - 1] - 1; l++) {
                                                if (haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] == 1 &&
                                                    haplist_arr[IDX3(l, l_pnthap[grdpnt - 1], seg, maxlen, maxhap)] != 1 &&
                                                    haplist_arr[IDX3(l, l_pnthap[0], seg, maxlen, maxhap)] ==
                                                    haplist_arr[IDX3(l, l_pnthap[1], seg, maxlen, maxhap)])
                                                    haplist_arr[IDX3(l, l_found[j - 1], seg, maxlen, maxhap)] =
                                                        haplist_arr[IDX3(l, l_pnthap[grdpnt - 1], seg, maxlen, maxhap)];
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Delete double match for homozygotes
                    if (l_found[0] == l_found[1]) {
                        l_match[0][1] = 0;
                        l_match[1][0] = 0;
                    }
                    // Reverse haps if opposite parents match
                    if ((l_match[0][1] > 0 && l_match[0][0] == 0) ||
                        (l_match[1][0] > 0 && l_match[1][1] == 0)) {
                        keephap[KHIDX(1, i, seg, maxped)] = l_found[1];
                        keephap[KHIDX(2, i, seg, maxped)] = l_found[0];
                        std::swap(l_found[0], l_found[1]);
                        hold = l_match[0][0]; l_match[0][0] = l_match[1][0]; l_match[1][0] = hold;
                        hold = l_match[1][1]; l_match[1][1] = l_match[0][1]; l_match[0][1] = hold;
                    }
                    // Code paternal, maternal alleles
                    if ((l_match[0][0] > 0 && l_match[0][1] == 0) ||
                        (l_match[1][1] > 0 && l_match[1][0] == 0)) {
                        if (l_match[0][0] > 0) {
                            patmat[PMIDX(i, seg, maxped)].set(0, findhap::inheritance::match_codes[l_match[0][0] - 1]);
                        }
                        if (l_match[1][1] > 0) {
                            patmat[PMIDX(i, seg, maxped)].set(1, findhap::inheritance::match_codes[l_match[1][1] - 1]);
                        }
                        // Fix noninheritance (errate handling)
                        if (errate * maxlen >= 0.2f) {
                            if (l_match[0][0] == 5) {
                                if (hapfreq_arr[IDX2(l_found[0], seg, maxhap)] > hapfreq_arr[IDX2(keephap[KHIDX(1, l_pedx[0], seg, maxped)], seg, maxhap)]) {
                                    keephap[KHIDX(1, l_pedx[0], seg, maxped)] = l_found[0];
                                    hapfreq_arr[IDX2(keephap[KHIDX(1, l_pedx[0], seg, maxped)], seg, maxhap)]--;
                                    hapfreq_arr[IDX2(l_found[0], seg, maxhap)]++;
                                } else {
                                    l_found[0] = keephap[KHIDX(1, l_pedx[0], seg, maxped)];
                                    keephap[KHIDX(1, i, seg, maxped)] = keephap[KHIDX(1, l_pedx[0], seg, maxped)];
                                    hapfreq_arr[IDX2(l_found[0], seg, maxhap)]--;
                                    hapfreq_arr[IDX2(keephap[KHIDX(1, l_pedx[0], seg, maxped)], seg, maxhap)]++;
                                }
                            }
                            if (l_match[0][0] == 6) {
                                if (hapfreq_arr[IDX2(l_found[0], seg, maxhap)] > hapfreq_arr[IDX2(keephap[KHIDX(2, l_pedx[0], seg, maxped)], seg, maxhap)]) {
                                    keephap[KHIDX(2, l_pedx[0], seg, maxped)] = l_found[0];
                                    hapfreq_arr[IDX2(keephap[KHIDX(2, l_pedx[0], seg, maxped)], seg, maxhap)]--;
                                    hapfreq_arr[IDX2(l_found[0], seg, maxhap)]++;
                                } else {
                                    l_found[0] = keephap[KHIDX(2, l_pedx[0], seg, maxped)];
                                    keephap[KHIDX(1, i, seg, maxped)] = keephap[KHIDX(2, l_pedx[0], seg, maxped)];
                                    hapfreq_arr[IDX2(l_found[0], seg, maxhap)]--;
                                    hapfreq_arr[IDX2(keephap[KHIDX(2, l_pedx[0], seg, maxped)], seg, maxhap)]++;
                                }
                            }
                            if (l_match[1][1] == 5) {
                                if (hapfreq_arr[IDX2(l_found[1], seg, maxhap)] > hapfreq_arr[IDX2(keephap[KHIDX(1, l_pedx[1], seg, maxped)], seg, maxhap)]) {
                                    keephap[KHIDX(1, l_pedx[1], seg, maxped)] = l_found[1];
                                    hapfreq_arr[IDX2(keephap[KHIDX(1, l_pedx[1], seg, maxped)], seg, maxhap)]--;
                                    hapfreq_arr[IDX2(l_found[1], seg, maxhap)]++;
                                } else {
                                    l_found[1] = keephap[KHIDX(1, l_pedx[1], seg, maxped)];
                                    keephap[KHIDX(2, i, seg, maxped)] = keephap[KHIDX(1, l_pedx[1], seg, maxped)];
                                    hapfreq_arr[IDX2(l_found[1], seg, maxhap)]--;
                                    hapfreq_arr[IDX2(keephap[KHIDX(1, l_pedx[1], seg, maxped)], seg, maxhap)]++;
                                }
                            }
                            if (l_match[1][1] == 6) {
                                if (hapfreq_arr[IDX2(l_found[1], seg, maxhap)] > hapfreq_arr[IDX2(keephap[KHIDX(2, l_pedx[1], seg, maxped)], seg, maxhap)]) {
                                    keephap[KHIDX(2, l_pedx[1], seg, maxped)] = l_found[1];
                                    hapfreq_arr[IDX2(keephap[KHIDX(2, l_pedx[1], seg, maxped)], seg, maxhap)]--;
                                    hapfreq_arr[IDX2(l_found[1], seg, maxhap)]++;
                                } else {
                                    l_found[1] = keephap[KHIDX(2, l_pedx[1], seg, maxped)];
                                    keephap[KHIDX(2, i, seg, maxped)] = keephap[KHIDX(2, l_pedx[1], seg, maxped)];
                                    hapfreq_arr[IDX2(l_found[1], seg, maxhap)]--;
                                    hapfreq_arr[IDX2(keephap[KHIDX(2, l_pedx[1], seg, maxped)], seg, maxhap)]++;
                                }
                            }
                        }
                    }
                    // Both parents have both haps
                    if (l_match[0][0] > 0 && l_match[0][1] > 0 &&
                        l_match[1][0] > 0 && l_match[1][1] > 0 &&
                        l_match[0][0] < 3 && l_match[0][1] < 3 &&
                        l_match[1][0] < 3 && l_match[1][1] < 3 &&
                        l_found[0] != l_found[1]) {
                        patmat[PMIDX(i, seg, maxped)] = InheritancePair::both(InheritanceCode::ambiguous);
                    }

                    // Fill missing hap of mate + base frequency + progeny imputation
                    for (pnt = 1; pnt <= 2; pnt++) {
                        if (l_pedx[pnt - 1] > 0 &&
                            (listeqn[l_pedx[2 - pnt]] > 0 || gprog[l_pedx[2 - pnt]] > 3)) {
                            const int parent = l_pedx[pnt - 1];
                            const bool save_evidence = !compact_progeny || listeqn[parent] == 0;
                            for (j = 1; j <= 2; j++) {
                                if ((l_match[j - 1][2 - pnt] > 0 && l_match[2 - j][2 - pnt] == 0) ||
                                    l_match[j - 1][2 - pnt] == 7) {
                                    if (save_evidence) {
                                        const int role = male_x ? 1 : pnt - 1;
                                        const int slot = independent ? parent_slots[2 * size_t(i) + role] : pntloc[parent];
                                        fromprog[IDX2(slot, seg, totprog)] = l_found[2 - j];
                                    }
                                    if (keephap[KHIDX(1, l_pedx[pnt - 1], seg, maxped)] == 0 &&
                                        keephap[KHIDX(2, l_pedx[pnt - 1], seg, maxped)] != l_found[2 - j]) {
                                        patmat[PMIDX(i, seg, maxped)].set(pnt - 1, InheritanceCode::first_match);
                                    } else {
                                        if (keephap[KHIDX(2, l_pedx[pnt - 1], seg, maxped)] == 0 &&
                                            keephap[KHIDX(1, l_pedx[pnt - 1], seg, maxped)] != l_found[2 - j]) {
                                            patmat[PMIDX(i, seg, maxped)].set(pnt - 1, InheritanceCode::second_match);
                                        }
                                    }
                                }
                            }
                            // Impute dam from son's X
                            if (male_x) {
                                if (save_evidence) {
                                    // Male X uses the dam for either role, so
                                    // save_evidence and the cursor both refer to her.
                                    const int slot = independent ? parent_slots[2 * size_t(i) + 1] : pntloc[l_pedx[1]];
                                    fromprog[IDX2(slot, seg, totprog)] = l_found[0];
                                }
                                if (keephap[KHIDX(1, l_pedx[1], seg, maxped)] == 0) {
                                    keephap[KHIDX(1, l_pedx[1], seg, maxped)] = l_found[0];
                                    patmat[PMIDX(i, seg, maxped)].set(0, InheritanceCode::first_match);
                                }
                                if (keephap[KHIDX(2, l_pedx[1], seg, maxped)] == 0 &&
                                    keephap[KHIDX(1, l_pedx[1], seg, maxped)] != l_found[0]) {
                                    keephap[KHIDX(2, l_pedx[1], seg, maxped)] = l_found[0];
                                    patmat[PMIDX(i, seg, maxped)].set(0, InheritanceCode::second_match);
                                }
                                patmat[PMIDX(i, seg, maxped)].set(1, InheritanceCode::maternal_x);
                            }
                        }
                        // Base frequency estimation
                        if (birth[i - 1] < baseyr && listeqn[l_pedx[pnt - 1]] == 0 && l_found[pnt - 1] > 0) {
#if FINDHAP_PEDIGREE_VECTOR_BASE
                            if (independent) {
                                findhap_pedigree::add_base_frequency(
                                    &haplist_arr[IDX3(1,l_found[pnt-1],seg,maxlen,maxhap)],
                                    sumbase.get()+startloc[seg]-1,bfreq.get()+startloc[seg]-1,len_arr[seg]);
                            } else
#endif
                            for (l = 1; l <= len_arr[seg]; l++) {
                                locus = startloc[seg] + l - 1;
                                if (haplist_arr[IDX3(l, l_found[pnt - 1], seg, maxlen, maxhap)] != 1) {
                                    sumbase[locus - 1] += haplist_arr[IDX3(l, l_found[pnt - 1], seg, maxlen, maxhap)];
                                    bfreq[locus - 1]++;
                                }
                            }
                        }
                    }
                };
                auto orient_chromosome = [&](int seg, int segs) __attribute__((always_inline)) {
                    const int last_segment = seg + segs - 1;
                    // The legacy pass resolves only the first contiguous run.
                    // Corrected male X ordering must also visit later runs
                    // separated by a segment that already has an assignment.
                    const bool resolve_all_runs = findhap::progeny::fix_x_orientation &&
                        sexv[i - 1] == 'M' && chro[seg - 1] == XChrom;
                    int search_from = seg;
                    for (;;) {
                        int segfirst = 0, seglast = 0;
                        int next_run = last_segment + 1;
                        for (j = search_from; j <= last_segment; j++) {
                            if (patmat[PMIDX(i, j, maxped)].get(0) == InheritanceCode::ambiguous) {
                                if (segfirst == 0) { segfirst = j; seglast = j; }
                                else if (j == seglast + 1) seglast = j;
                                else if (resolve_all_runs) { next_run = j; break; }
                            }
                        }
                        if (segfirst == 0) return;
                        // Neighbor segment consistency check
                        int orientation[2];
                        for (pnt = 1; pnt <= 2; pnt++) {
                            const auto preceding = segfirst > seg
                                ? patmat[PMIDX(i, segfirst - 1, maxped)].get(pnt - 1) : InheritanceCode::no_parent;
                            const auto following = seglast < last_segment
                                ? patmat[PMIDX(i, seglast + 1, maxped)].get(pnt - 1) : InheritanceCode::no_parent;
                            orientation[pnt - 1] = findhap::inheritance::orientation(preceding, following);
                        }
                        // Switch heterozygotes
                        for (j = segfirst; j <= seglast; j++) {
                            // FindHap v3 returns to the recorded sire and dam here.
                            // Only the opt-in policy reuses the male X matching parents.
                            const auto parents = segment_parents(findhap::progeny::fix_x_orientation &&
                                                                 sexv[i - 1] == 'M' && uses_x_context(j));
                            // A missing sire cannot match. Never index animal zero, which
                            // would read before the array or alias a different segment.
                            const auto matches_parent = [&](int copy, int parent, int parent_copy) {
                                assert(parent >= 0 && parent <= maxped);
                                if (parent == 0) return false;
                                return keephap[KHIDX(copy, i, j, maxped)] ==
                                       keephap[KHIDX(parent_copy, parent, j, maxped)];
                            };
                            int hapswap = 0;
                            for (pnt = 1; pnt <= 2; pnt++) {
                                const int parent_haplotype = orientation[pnt - 1];
                                if (parent_haplotype == 0) continue;
                                if (matches_parent(3 - pnt, parents[pnt - 1], parent_haplotype))
                                    hapswap = 1;
                                break;
                            }
                            if (hapswap == 1) {
                                hold = keephap[KHIDX(2, i, j, maxped)];
                                keephap[KHIDX(2, i, j, maxped)] = keephap[KHIDX(1, i, j, maxped)];
                                keephap[KHIDX(1, i, j, maxped)] = hold;
                            }
                            for (pnt = 1; pnt <= 2; pnt++) {
                                if (matches_parent(pnt, parents[pnt - 1], 1)) {
                                    patmat[PMIDX(i, j, maxped)].set(pnt - 1, InheritanceCode::resolved_first);
                                } else {
                                    patmat[PMIDX(i, j, maxped)].set(pnt - 1, InheritanceCode::resolved_second);
                                }
                            }
                        }
                        if (!resolve_all_runs || next_run > last_segment) return;
                        search_from = next_run;
                    }
                };
                if (scoped_final) {
                    // Separate chromosome files need order only within each chromosome.
                    // Preserve the full animal/segment traversal without global batch barriers.
                    #pragma omp for schedule(dynamic, 1)
                    for (int chromosome = 0; chromosome < chromosome_count; ++chromosome) {
                        try {
                            FILE* destination = chromosome_results[chromosome].crossovers;
                            if (!destination) continue;
                            char* buffer = scoped_crossover_buffers.data() + size_t(omp_get_thread_num()) * scoped_crossover_bytes;
                            size_t used = 0;
                            const auto flush = [&] {
                                if (used && fwrite(buffer, 1, used, destination) != used)
                                    throw std::runtime_error("cannot write chromosome crossovers");
                                used = 0;
                            };
                            const int first = startseg[chromosome], last = stopseg[chromosome];
                            for (i = 1; i <= maxped; ++i) {
                                for (int segment = first; segment <= last; ++segment) {
                                    process_segment(segment, true);
                                    const int count = num_cross[segment - 1];
                                    if (count < 0 || count > 10)
                                        throw std::out_of_range("invalid chromosome crossover count");
                                    for (int record = 0; record < count; ++record) {
                                        const char* text = cross_buf.get() + size_t(segment - 1) * 800 + size_t(record) * 80;
                                        const size_t bytes = strnlen(text, 80);
                                        if (bytes == 80) throw std::runtime_error("unterminated chromosome crossover record");
                                        if (used + bytes + 1 > scoped_crossover_bytes) flush();
                                        memcpy(buffer + used, text, bytes); used += bytes; buffer[used++] = '\n';
                                    }
                                }
                                orient_chromosome(first, last - first + 1);
                            }
                            flush();
                        } catch (...) { crossover_failure.capture(); }
                    }
                } else if (ordered_final) {
                    // Independent chromosome state keeps the original animal
                    // traversal. Batch boundaries replace per-animal barriers;
                    // crossover emission still uses the exact historical order.
                    const int batch_rows = int(crossover_batches[0]->rows());
                    for (int begin = 1, slot = 0; begin <= maxped; begin += batch_rows) {
                        const int end = std::min(maxped + 1, begin + batch_rows);
                        auto& batch = *crossover_batches[slot];
                        #pragma omp for schedule(dynamic, 1)
                        for (int chromosome = 0; chromosome < chromosome_count; ++chromosome) {
                            if (crossover_failure.failed()) continue;
                            try {
                                const int first = startseg[chromosome];
                                const int last = stopseg[chromosome];
                                for (i = begin; i < end; ++i) {
                                    for (int segment = first; segment <= last; ++segment) {
                                        process_segment(segment, true);
                                        batch.capture(size_t(i - begin), size_t(segment - 1),
                                            num_cross[segment - 1], cross_buf.get() + size_t(segment - 1) * 800);
                                    }
                                    orient_chromosome(first, last - first + 1);
                                }
                            } catch (...) {
                                crossover_failure.capture();
                            }
                        }
                        // The loop barrier publishes the completed slot and waits for
                        // the preceding writer before a third batch can reuse it.
                        // One member of this same team writes in animal/segment order.
                        #pragma omp single nowait
                        {
                            if (!crossover_failure.failed()) {
                                try {
                                    const size_t rows = size_t(end - begin);
                                    if (!(chromosome_processing
                                              ? batch.emit_scoped(crossover_destinations.data(), rows)
                                              : batch.emit(fp27, rows)))
                                        throw std::runtime_error("cannot write crossover output");
                                } catch (...) {
                                    crossover_failure.capture();
                                }
                            }
                            if (!overlap_crossovers) crossover_batch_failed = crossover_failure.failed();
                        }
                        if (overlap_crossovers) {
                            slot ^= 1;
                        } else {
                            #pragma omp barrier
                            if (crossover_batch_failed) break;
                        }
                    }
                } else if (chromosome_pass) {
                    // One scheduling operation per chromosome, not per animal.
                    #pragma omp for schedule(dynamic, 1)
                    for (int chromosome = 0; chromosome < chromosome_count; ++chromosome) {
                        const int first = startseg[chromosome];
                        const int last = stopseg[chromosome];
                        for (i = 1; i <= maxped; ++i) {
                            for (int segment = first; segment <= last; ++segment)
                                process_segment(segment, true);
                            orient_chromosome(first, last - first + 1);
                        }
                    }
                } else {
#if FINDHAP_PEDIGREE_COORDINATION >= 2
                    // The same contiguous partition on every animal; no scheduling
                    // call in the inner pedigree loop. Empty partitions still barrier.
                    const int tid = omp_get_thread_num(), team = omp_get_num_threads();
                    const int width = maxseg / team, extra = maxseg % team;
                    const int equal_first = 1 + tid * width + std::min(tid, extra);
                    const int equal_past = equal_first + width + (tid < extra);
#if FINDHAP_PEDIGREE_PLACEMENT
                    findhap::pedigree_placement::ScopedCpu pedigree_cpu;
                    if (int(pedigree_team.size()) == team) {
                        const int cpu = pedigree_cores[tid].id;
                        if (pedigree_cpu.bind(cpu)) pedigree_team[tid].before = cpu;
                        #pragma omp barrier
                        #pragma omp single
                        {
                            pedigree_pinned = std::all_of(pedigree_team.begin(), pedigree_team.end(),
                                [](const auto& worker) { return worker.before >= 0; });
                        }
                        if (!pedigree_pinned) pedigree_team[tid].restored = pedigree_cpu.restore();
                    }
                    const bool use_weighted_ranges = pedigree_pinned && !pedigree_cuts.empty();
                    const int first_segment = use_weighted_ranges ? pedigree_cuts[tid] : equal_first;
                    const int past_segment = use_weighted_ranges ? pedigree_cuts[tid + 1] : equal_past;
#else
                    const int first_segment = equal_first;
                    const int past_segment = equal_past;
#endif
#endif
                    for (i = 1; i <= maxped; i++) {
#if FINDHAP_PEDIGREE_COORDINATION >= 2
                        for (int seg = first_segment; seg < past_segment; seg++) {
#else
                        #pragma omp for
                        for (seg = 1; seg <= maxseg; seg++) {
#endif
                            process_segment(seg, false);
                        } // end parallel seg loop
#if FINDHAP_PEDIGREE_COORDINATION >= 2
                        #pragma omp barrier
#endif

                        // The worksharing barrier completes all segment writes. The
                        // single-stage barrier publishes orientation/cursor updates
                        // and keeps crossover records in animal then segment order.
#if FINDHAP_PEDIGREE_COORDINATION >= 1
                        #pragma omp master
#else
                        #pragma omp single
#endif
                        {
                        // Cross.overs output
                        if (iter == iters && step == steps) {
                            for (seg = 1; seg <= maxseg; seg++) {
                                for (k = 0; k < num_cross[seg - 1]; k++) {
                                    FILE* destination = chromosome_processing ? crossover_destinations[seg - 1] : fp27;
                                    fprintf(destination, "%s\n", &cross_buf[k * 80 + ((size_t)seg - 1) * 80 * 10]);
                                }
                            }
                        }

                        // Resolve ambiguous parental assignments across adjacent segments.
                        seg = 1;
                        for (int c = 0; c < chromosome_count; ++c) {
                            segs = segments_in(c, maxlen);
                            orient_chromosome(seg, segs);
                            seg += segs;
                        }

                        // Update parent locations
                        for (pnt = 1; pnt <= 2; pnt++) {
                            if (ped[IDX2(pnt, i, 2)] > 0) pntloc[ped[IDX2(pnt, i, 2)]]++;
                        }
                        } // end single animal finalisation
#if FINDHAP_PEDIGREE_COORDINATION >= 1
                        // master has no implicit barrier. Publish all orientation and
                        // parent-cursor writes before processing the next animal.
                        #pragma omp barrier
#endif
                    } // end i (all animals in ped)
#if FINDHAP_PEDIGREE_PLACEMENT
                    if (pedigree_pinned) {
                        pedigree_team[tid].after = sched_getcpu();
                        pedigree_team[tid].restored = pedigree_cpu.restore();
                    }
#endif
                } // end animal-major fallback
            } // end persistent pedigree team
            crossover_failure.rethrow("crossover output");
            // The legacy progeny stage observes this shared loop endpoint.
            if (chromosome_pass) seg = maxseg + 1;
#if FINDHAP_PEDIGREE_PLACEMENT
            if (!pedigree_team.empty())
                findhap::pedigree_placement::report(pedigree_team, pedigree_cores, step, iter, maxseg,
                                                   pedigree_pinned, pedigree_cuts);
#endif

            // Process progeny by parent
            nhigh = 0;
            progeny_slot = 1;
            for (i = 1; i <= nped; i++) {
                if (prog[i] > 0 && (!compact_progeny || listeqn[i] == 0)) {
                    pntloc[i] = progeny_slot;
                    progeny_slot += prog[i];
                }
            }

            nhigh = 0;
            const bool fix_x_progeny = findhap::progeny::fix_x_progeny;
            // A configured X can only be the last mapped chromosome. When
            // X is absent, the legacy Xseg sentinel can be a real segment index.
            const int after_last_segment = maxseg + 1;
            const int first_x_progeny_segment = XChrom == last_chromosome_label ? Xseg : after_last_segment;
#if FINDHAP_PROGENY_SEGMENT_OWNED
            // All dependencies in this stage remain within one segment. Each
            // worker keeps the original parent/offspring traversal while owning
            // a complete segment, removing one team barrier per untyped parent.
            std::vector<int> progeny_parents;
            for (int parent=1;parent<=nped;++parent)
                if (prog[parent]>0 && listeqn[parent]==0) progeny_parents.push_back(parent);
            // Legacy scoring uses the retained segment from the previous pass.
            const int maternal_evidence_start = fix_x_progeny ? first_x_progeny_segment
                : (seg >= Xseg ? 1 : after_last_segment);
            #pragma omp parallel private(i, pnt, pedx, mosthap, mosthaps, j, agree, grdpnt, search, proghaps) num_threads(threads)
            {
                findhap::macos::worker_enter();
                int* l_proghaps = &l_proghaps_all[omp_get_thread_num() * progeny_stride];
                memset(l_proghaps, 0, progeny_stride * sizeof(int));
                #pragma omp for schedule(dynamic,1)
                for (int owned_segment=1;owned_segment<=maxseg;++owned_segment) {
                    const int seg=owned_segment;
                    const bool maternal_evidence = chromosome_processing && !fix_x_progeny
                        ? local_legacy_maternal[chromosome_slot[seg - 1]] != 0 : seg >= maternal_evidence_start;
                    const bool x_segment = uses_x_context(seg);
                    for (int parent : progeny_parents) {
                        i=parent;
                        int l_pedx[2];
                        for(pnt=1;pnt<=2;++pnt)l_pedx[pnt-1]=ped[IDX2(pnt,i,2)];
                        if (maternal_evidence && sexv[i - 1] == 'M') l_pedx[0] = l_pedx[1];
                        int l_mosthap[4] = {0}, l_mosthaps[4] = {0};
                        for (j = 1; j <= prog[i]; j++) {
                            agree = 0;
                            for (pnt = 1; pnt <= 2; pnt++) {
                                if (l_pedx[pnt - 1] > 0) {
                                    for (grdpnt = 1; grdpnt <= 2; grdpnt++) {
                                        if (keephap[KHIDX(grdpnt, l_pedx[pnt - 1], seg, maxped)] ==
                                            fromprog[IDX2(pntloc[i] + j - 1, seg, totprog)])
                                            agree++;
                                    }
                                }
                            }
                            l_proghaps[fromprog[IDX2(pntloc[i] + j - 1, seg, totprog)]] += 1 + agree;
                        }
                        for (search = 1; search <= 2; search++) {
                            for (j = 1; j <= prog[i]; j++) {
                                int fp = fromprog[IDX2(pntloc[i] + j - 1, seg, totprog)];
                                if (fp != l_mosthap[search - 1] &&   // Exclude previous winner: mosthap(search-1)
                                    l_proghaps[fp] > l_mosthaps[search] && fp > 0) {  // Compare: mosthaps(search)
                                    l_mosthap[search] = fp;          // Store: mosthap(search)
                                    l_mosthaps[search] = l_proghaps[fp]; // Store: mosthaps(search)
                                }
                            }
                        }
                        if (keephap[KHIDX(1, i, seg, maxped)] != l_mosthap[2] &&
                            keephap[KHIDX(2, i, seg, maxped)] != l_mosthap[1]) {
                            if (step == 1 || keephap[KHIDX(1, i, seg, maxped)] == 0 ||
                                keephap[KHIDX(2, i, seg, maxped)] == 0) {
                                keephap[KHIDX(1, i, seg, maxped)] = l_mosthap[1];
                                keephap[KHIDX(2, i, seg, maxped)] = l_mosthap[2];
                            }
                        }
                        if ((l_mosthaps[1] >= 8 && l_mosthaps[2] == 0) ||
                            (sexv[i - 1] == 'M' && x_segment))
                            keephap[KHIDX(2, i, seg, maxped)] = keephap[KHIDX(1, i, seg, maxped)];
                        for (j = 1; j <= prog[i]; j++) {
                            l_proghaps[fromprog[IDX2(pntloc[i] + j - 1, seg, totprog)]] = 0;
                        }
                    }
                }
            }
#else
            #pragma omp parallel private(i, pnt, pedx, mosthap, mosthaps, j, agree, grdpnt, search, proghaps) \
                num_threads(threads)
            {
                findhap::macos::worker_enter();
                int tid = omp_get_thread_num();
                int* l_proghaps = &l_proghaps_all[tid * progeny_stride];
                memset(l_proghaps, 0, progeny_stride * sizeof(int));

                for (i = 1; i <= nped; i++) {
                    if (prog[i] > 0) {
                        if (listeqn[i] == 0) {
                            const int sire = ped[IDX2(1, i, 2)];
                            const int dam = ped[IDX2(2, i, 2)];
                            int maternal_evidence_start = after_last_segment;
                            if (sexv[i - 1] == 'M') {
                                maternal_evidence_start = fix_x_progeny ? first_x_progeny_segment
                                    : (seg >= Xseg ? 1 : after_last_segment);
                            }

                            #pragma omp for
                            for (seg = 1; seg <= maxseg; seg++) {
                                const bool maternal_evidence = chromosome_processing && !fix_x_progeny
                                    ? sexv[i - 1] == 'M' && local_legacy_maternal[chromosome_slot[seg - 1]] != 0
                                    : seg >= maternal_evidence_start;
                                const int l_pedx[2] = {maternal_evidence ? dam : sire, dam};
                                int l_mosthap[4] = {0}, l_mosthaps[4] = {0};
                                for (j = 1; j <= prog[i]; j++) {
                                    agree = 0;
                                    for (pnt = 1; pnt <= 2; pnt++) {
                                        if (l_pedx[pnt - 1] > 0) {
                                            for (grdpnt = 1; grdpnt <= 2; grdpnt++) {
                                                if (keephap[KHIDX(grdpnt, l_pedx[pnt - 1], seg, maxped)] ==
                                                    fromprog[IDX2(pntloc[i] + j - 1, seg, totprog)])
                                                    agree++;
                                            }
                                        }
                                    }
                                    l_proghaps[fromprog[IDX2(pntloc[i] + j - 1, seg, totprog)]] += 1 + agree;
                                }
                                for (search = 1; search <= 2; search++) {
                                    for (j = 1; j <= prog[i]; j++) {
                                        int fp = fromprog[IDX2(pntloc[i] + j - 1, seg, totprog)];
                                        if (fp != l_mosthap[search - 1] &&   // Exclude previous winner: mosthap(search-1)
                                            l_proghaps[fp] > l_mosthaps[search] && fp > 0) {  // Compare: mosthaps(search)
                                            l_mosthap[search] = fp;          // Store: mosthap(search)
                                            l_mosthaps[search] = l_proghaps[fp]; // Store: mosthaps(search)
                                        }
                                    }
                                }
                                if (keephap[KHIDX(1, i, seg, maxped)] != l_mosthap[2] &&
                                    keephap[KHIDX(2, i, seg, maxped)] != l_mosthap[1]) {
                                    if (step == 1 || keephap[KHIDX(1, i, seg, maxped)] == 0 ||
                                        keephap[KHIDX(2, i, seg, maxped)] == 0) {
                                        keephap[KHIDX(1, i, seg, maxped)] = l_mosthap[1];
                                        keephap[KHIDX(2, i, seg, maxped)] = l_mosthap[2];
                                    }
                                }
                                if ((l_mosthaps[1] >= 8 && l_mosthaps[2] == 0) ||
                                    (sexv[i - 1] == 'M' && uses_x_context(seg)))
                                    keephap[KHIDX(2, i, seg, maxped)] = keephap[KHIDX(1, i, seg, maxped)];
                                for (j = 1; j <= prog[i]; j++) {
                                    l_proghaps[fromprog[IDX2(pntloc[i] + j - 1, seg, totprog)]] = 0;
                                }
                            }
                        }
                    }
                }
            }
#endif
            // Every worker walks the pedigree loop above. Count once, outside
            // the parallel region, to avoid duplicate counts and shared writes.
            if (!chromosome_processing)
                for (i = 1; i <= nped; ++i)
                    if (called[i - 1] > 0.4f * loci) ++nhigh;

            report_events.phase("Pedigree matching", "completed", step, iter);
            report_events.emit("iteration_end", step, iter, maxseg, nhap_arr.get(),
                FINDHAP_NHAP_STRIDE, threads, n13, nped, loci,
                chromosome_processing ? -1 : nhigh, chromosome_processing ? -1 : nmed
                , chro.get(), maxhap
                );
        } // end iter loop
        report_events.phase("Result output", "started", step);

#ifdef FINDHAP_LOW_MEMORY
        legacy_printf(" TurboHap LM working storage: %zu bytes, %llu read, %llu written, %s\n",
               cache_expanded.bytes(), (unsigned long long)cache_expanded.read_bytes(),
               (unsigned long long)cache_expanded.write_bytes(),
#ifdef FINDHAP_LOW_MEMORY_PLUS
               cache_expanded.packed() ? "bounded animal batches" : "overlapping-prior fallback");
#else
               cache_expanded.packed() ? "chromosome windows" : "overlapping-prior fallback");
#endif
#endif

        // ===================================================================
        // OUTPUT PHASE (step == steps only)
        // ===================================================================
        // A single-step run can emit inferred ancestor assignments during
        // result output. Write the library headers before any assignments.
        if (listout != 0 && step == 1) {
            const auto write_library_headers = [&](FILE* library, FILE* assignments) {
                fprintf(library, "%31s%3d %s\n", "", steps, "steps");
                fputs("  hap_freq  tot_freq    hap_# chro step seg   locus  lngth  haplotypes\n", library);
                fprintf(assignments, "%10s%3d %s\n", "", steps, "steps");
                fputs("  animal  pnt step segments haplotypes\n", assignments);
            };
            if (chromosome_processing) {
                for (const auto& result : chromosome_results)
                    if (result.library) write_library_headers(result.library, result.assignments);
            } else write_library_headers(fp25, fp26);
        }
#if FINDHAP_PARALLEL_ASSIGNMENT_COUNTS
        std::vector<uint8_t> count_assignment(nped);
        for (int animal = 1; animal <= nped; ++animal)
            count_assignment[animal - 1] = listeqn[animal] > 0;
#endif
        if (step == steps) {
#ifdef FINDHAP_LOW_MEMORY_PLUS
            cache_expanded.release_expanded_file();
#endif
            legacy_printf("\n");
            const auto write_quality_headers = [](const ResultFiles& result, int x_segment) {
                fprintf(result.reference, "%12d  high-density genotypes in reference\n", result.reference_count);
                fprintf(result.reference, "%12d  segment where X-specific loci begin\n", x_segment);
                fprintf(result.quality, "                   total     markers   total SNP\n");
                fprintf(result.quality, "    animal  chip  progeny    observed    filled  corr2(est,true)\n");
            };
            if (chromosome_processing) {
                chromosome_retained.resize(checked_array_count<uint8_t>(
                    "chromosome output eligibility", maxped, chromosome_count));
                for (int c = 0; c < chromosome_count; ++c) {
                    auto& result = chromosome_results[c];
                    if (!result.quality) continue;
                    const int markers = locN[c] - loc1[c] + 1;
                    int references = 0;
                    for (int animal = 0; animal < nped; ++animal)
                        if (chromosome_called[size_t(animal) * chromosome_count + c] > 0.4f * markers)
                            ++references;
                    result.reference_count = std::max(prior_high1, references);
                    write_quality_headers(result, chromosome_labels[c] == XChrom ? 1 : markers);
                }
            } else {
                high1 = std::max(high1, nhigh);
                legacy_results.reference_count = high1;
                write_quality_headers(legacy_results, Xseg);
                legacy_printf(" First 10 genotypes created\n\n");
            }

#if FINDHAP_LIBRARY_METADATA
            for(int ss=0;ss<maxseg;++ss)
                std::memset(hapfreq_arr.get()+size_t(ss)*maxhap,0,size_t(nhap_arr[size_t(ss)*FINDHAP_NHAP_STRIDE])*sizeof(int));
#else
            memset(hapfreq_arr.get(), 0, (size_t)maxhap * maxseg * sizeof(int));
#endif
            n13a = 0;
            n31 = 0;
            memset(missall.get(), 0, loci * sizeof(int));
            memset(missadd.get(), 0, loci * sizeof(int));
            nadd = 0;
            nmale = 0;
            ndrop = 0;
            memset(genfreq, 0, sizeof(genfreq));
            nped1 = nped;

            // Copy animkey to keyvec and sort
            for (i = 0; i < nped; i++) keyvec[i] = animkey[i + 1];
            std::sort(keyvec.get(), keyvec.get() + nped);

            int* p_missall = missall.get();
            int* p_missadd = missadd.get();

            // Output storage is needed only in the last step. Bound each batch
            // by bytes as well as animals; a single wider record still fits.
            constexpr size_t output_buffer_budget = FINDHAP_OUTPUT_BUFFER_BYTES;
            const size_t record_headers = chromosome_processing ? size_t(chromosome_count) * 32 : 32;
            const size_t geno_record_bytes = (size_t)loci + record_headers;
            const size_t hap_record_bytes = (size_t)2 * loci + record_headers;
            const size_t bytes_per_animal =
                (genout > 0 ? geno_record_bytes : 0) +
                (hapout == 1 ? hap_record_bytes : 0) +
                3 * sizeof(int) + sizeof(float) + 50 * sizeof(int8_t) +
                (chromosome_processing ? size_t(chromosome_count) * (sizeof(AnimalQuality) + sizeof(int)) : 0);
#if FINDHAP_ASYNC_DENSE_OUTPUT
            const bool async_dense = threads > 1 && (genout > 0 || hapout == 1) &&
                                     bytes_per_animal <= output_buffer_budget / 2;
            const int slots = async_dense ? 2 : 1;
            const int output_threads = threads - (async_dense ? 1 : 0);
#else
            constexpr int slots = 1;
            const int output_threads = threads;
#endif
            const int output_chunk_size = static_cast<int>(std::max<size_t>(1,
                std::min({(size_t)1000, (size_t)nped, output_buffer_budget / slots / bytes_per_animal})));
            findhap::PhaseBuffer<char> chunk_buffer_geno, chunk_buffer_hap;
            // Every emitted byte is filled before the serial writer reads it.
            if (genout > 0)
                chunk_buffer_geno = findhap::make_phase_buffer<char>(slots * output_chunk_size * geno_record_bytes);
            if (hapout == 1)
                chunk_buffer_hap = findhap::make_phase_buffer<char>(slots * output_chunk_size * hap_record_bytes);
            const size_t output_loci_stride = worker_stride(loci), output_raw_stride = worker_stride(maxl);
            auto thread_genotype = std::make_unique<int8_t[]>(output_loci_stride * threads);
            auto thread_raw_genotypes = std::make_unique<int8_t[]>(output_raw_stride * threads);
            auto usable_slots = std::make_unique<int[]>(slots * output_chunk_size);
            std::vector<int> scoped_usable(chromosome_processing ? size_t(slots) * output_chunk_size * chromosome_count : 0);
            std::vector<turbohap_output::ChromosomeDenseLayout> dense_layout(chromosome_processing ? chromosome_count : 0);
            if (chromosome_processing) {
                size_t go = 0, ho = 0;
                for (int c = 0; c < chromosome_count; ++c) {
                    const auto& result = chromosome_results[c];
                    if (!result.quality) continue;
                    const size_t markers = locN[c] - loc1[c] + 1;
                    // hapout=2 opens an intentionally empty legacy file. Only
                    // hapout=1 allocates and fills the corresponding buffer.
                    FILE* haplotype_output = hapout == 1 ? result.haplotypes : nullptr;
                    dense_layout[c] = {result.genotypes, haplotype_output, go, ho,
                                       markers + 32, 2 * markers + 32};
                    go += output_chunk_size * (markers + 32);
                    ho += output_chunk_size * (2 * markers + 32);
                }
            }
            auto imputed_chunk = std::make_unique<int[]>(output_chunk_size);
            // For an unusual map, prove that even fully resolved haplotypes cannot
            // contribute more allele pairs than the denominator used for this score.
            bool ancestor_coverage_bounded = true;
            int64_t covered_positions = 0;
            for (int c = 0; c < chromosome_count; ++c) {
                int64_t covered_chr = 0;
                for (int ss = startseg[c]; ss <= stopseg[c]; ++ss)
                    covered_chr += std::max(0, len_arr[ss]);
                covered_positions += covered_chr;
                if (chromosome_processing &&
                    covered_chr > int64_t(locN[c]) - loc1[c] + 1)
                    ancestor_coverage_bounded = false;
            }
            if (!chromosome_processing && covered_positions > loci) ancestor_coverage_bounded = false;
            const bool defer_ancestor_filter = findhap::defer_ancestor_quality_filter;
            const bool defer_genotyped_filter = findhap::defer_genotyped_quality_filter;
            FILE* ancestor_filter = nullptr;
            if (defer_ancestor_filter) {
                ancestor_filter = outputs.open(ancestor_filter_filename);
                fputs("# turbohap-ancestor-filter/v1\nanimal_id\teligible_progeny\tresolved_alleles\n",
                      ancestor_filter);
            }
            std::vector<int> resolved_chunk(defer_ancestor_filter ? output_chunk_size : 0);
            std::vector<AnimalQuality> chromosome_quality(chromosome_processing
                ? size_t(output_chunk_size) * chromosome_count : 0);
            auto corr2_chunk = std::make_unique<float[]>(output_chunk_size);
            auto i_chunk = std::make_unique<int[]>(output_chunk_size);
            auto preview_chunk = std::make_unique<int8_t[]>((size_t)output_chunk_size * 50);
            WorkerFailure output_failure;
#ifdef FINDHAP_LOW_MEMORY_PLUS
            std::vector<size_t> output_raw_rows(output_chunk_size);
            int prepared_output_count = 0;
            std::exception_ptr output_cache_error;
#endif

#if FINDHAP_BUFFER_INHERIT
            std::vector<char> inherit_payload(2 * size_t(maxseg) +
                                             (FINDHAP_INHERIT_RECORD_OUTPUT ? 64 : 1));
#endif
            // Different chromosome files have one owner each during this batch.
            // Only the small inheritance scratch buffer is replicated per worker.
            const size_t scoped_inherit_stride = 2 * size_t(maxseg) + 64;
            std::vector<char> scoped_inheritance(chromosome_processing ? scoped_inherit_stride * output_threads : 0);
            const size_t inheritance_row_bound = 4 * size_t(maxseg) + 64 * size_t(chromosome_count);
            const bool ordered_inheritance = !chromosome_processing && threads > 1 &&
                inheritance_row_bound <= turbohap_output::inheritance_batch_bytes;
            std::vector<int> eligible_inheritance;
            if (ordered_inheritance) eligible_inheritance.reserve(nped);
            const auto write_inheritance = [&](FILE* output, int animal, int c, char* scoped_buffer = nullptr) {
#if FINDHAP_BUFFER_INHERIT
                char* payload = scoped_buffer ? scoped_buffer : inherit_payload.data();
#endif
                for (int parent = 1; parent <= 2; ++parent) {
#if FINDHAP_INHERIT_RECORD_OUTPUT && FINDHAP_BUFFER_INHERIT
                    char* end = payload;
                    end = turbohap_output::append_integer(end, animkey[animal], 10);
                    end = turbohap_output::append_integer(end, chromosome_labels[c], 4);
                    end = turbohap_output::append_integer(end, parent, 2);
                    *end++ = ' ';
                    *end++ = ' ';
                    size_t bytes = static_cast<size_t>(end - payload);
#else
                    fprintf(output, "%10d%4d%2d  ", animkey[animal], chromosome_labels[c], parent);
#if FINDHAP_BUFFER_INHERIT
                    size_t bytes = 0;
#endif
#endif
                    for (int s = startseg[c]; s <= stopseg[c]; ++s) {
                        const auto code = patmat[PMIDX(animal, s, maxped)].get(parent - 1);
                        const auto& text = findhap::inheritance::definition(code).text;
#if FINDHAP_BUFFER_INHERIT
                        std::memcpy(payload + bytes, text, 2);
                        bytes += 2;
#else
                        fprintf(output, "%c%c", text[0], text[1]);
#endif
                    }
#if FINDHAP_BUFFER_INHERIT
                    payload[bytes++] = '\n';
                    fwrite(payload, 1, bytes, output);
#else
                    fputc('\n', output);
#endif
                }
            };
#if FINDHAP_ASYNC_DENSE_OUTPUT
            // Declared after the buffers, so the writer joins before their
            // destruction on both normal completion and an exception.
            std::unique_ptr<turbohap_output::ChromosomeOutputWriter> chromosome_writer;
            if (async_dense && chromosome_processing)
                chromosome_writer = std::make_unique<turbohap_output::ChromosomeOutputWriter>(dense_layout, output_chunk_size);
            std::unique_ptr<turbohap_output::DenseOutputWriter> dense_writer;
            if (async_dense && !chromosome_processing) {
                dense_writer = std::make_unique<turbohap_output::DenseOutputWriter>(
                    genout > 0 ? fp31 : nullptr, geno_record_bytes,
                    hapout == 1 ? fp29 : nullptr, hap_record_bytes);
            }
#endif

            // Reuse one team and its reduction arrays across all output batches.
            #pragma omp parallel private(ii, i, imputed, seg, pnt, loc, locus, corr2, \
                usable, n, l, m, k) \
                reduction(+: nmale, ndrop, nadd, n13a, p_missall[:loci], p_missadd[:loci], genfreq[:10]) \
                num_threads(output_threads)
            {
                findhap::macos::worker_enter();
                for (int chunk_start = 1, slot = 0; chunk_start <= nped;) {
                    const size_t slot_start = size_t(slot) * output_chunk_size;
                    int* usable_chunk = usable_slots.get() + slot_start;
                    int* scoped_mask = chromosome_processing ? scoped_usable.data() + slot_start * chromosome_count : nullptr;
                    char* batch_geno = genout > 0 ? chunk_buffer_geno.get() + slot_start * geno_record_bytes : nullptr;
                    char* batch_hap = hapout == 1 ? chunk_buffer_hap.get() + slot_start * hap_record_bytes : nullptr;
#ifdef FINDHAP_LOW_MEMORY_PLUS
                    // Prepare immutable raw bytes before workers format this
                    // output batch. Disk reads can be sorted independently of
                    // the unchanged ID order used by the serial writer.
                    #pragma omp single
                    {
                        try {
                            const int requested = std::min(output_chunk_size, nped - chunk_start + 1);
                            for (int item = 0; item < requested; ++item) {
                                const int eqn = eqns[nhash(keyvec[chunk_start + item - 1], 0,
                                                          ids.get(), maxped2, maxn)];
                                const int record = cache_anml_idx[eqn];
                                output_raw_rows[item] = record > 0 ? size_t(record - 1) : ExternalGenotypeCache::absent;
                            }
                            prepared_output_count = genotype_cache->prepare_gather(output_raw_rows.data(), requested);
                        } catch (...) { output_cache_error = std::current_exception(); }
                    }
                    if (output_cache_error) break;
                    const int chunk_count = prepared_output_count;
#else
                    const int chunk_count = std::min(output_chunk_size, nped - chunk_start + 1);
#endif
                    const int chunk_end = chunk_start + chunk_count - 1;

                    // Keep dynamic row allocation on heterogeneous Arm cores. LLVM's
                    // monotonic dispatcher does not steal partial ranges across output batches.
#if defined(__linux__) && defined(__aarch64__) && defined(__clang__) && defined(_OPENMP) && _OPENMP >= 201511
                    #pragma omp for schedule(monotonic:FINDHAP_ROW_SCHEDULE)
#else
                    #pragma omp for schedule(FINDHAP_ROW_SCHEDULE)
#endif
                    for (ii = chunk_start; ii <= chunk_end; ii++) {
                        int tid = omp_get_thread_num();
                        int chunk_idx = ii - chunk_start;
                        i = eqns[nhash(keyvec[ii - 1], 0, ids.get(), maxped2, maxn)];
                        i_chunk[chunk_idx] = i;
                        const auto resolved_alleles = [&](int first_segment, int last_segment) {
                            // Even complete calls give this untyped ancestor a score of at most 2/3.
                            // The ordinary reporting and per-chromosome bookkeeping still run.
                            if (exist15 && ancestor_coverage_bounded && listeqn[i] == 0 && called[i - 1] == 0 && gprog[i] < 3)
                                return 0;
                            int count = 0;
                            for (int s = first_segment; s <= last_segment; ++s) {
                                for (int parent = 1; parent <= 2; ++parent) {
                                    const auto id = keephap[KHIDX(parent, i, s, maxped)];
                                    if (id > 0) {
                                        const int8_t* alleles = haplist_arr.get() + IDX3(1, id, s, maxlen, maxhap);
                                        for (int marker = 0; marker < len_arr[s]; ++marker)
                                            count += alleles[marker] != 1;
                                    }
                                }
                            }
                            return count;
                        };
                        usable = 0;
                        if (chromosome_processing) {
                            const bool genotyped = listeqn[i] > 0;
                            const bool allowed = genotyped || (damout >= 1 && sexv[i - 1] == 'F') ||
                                                 (damout == 2 && sexv[i - 1] == 'M');
                            for (int c = 0; c < chromosome_count; ++c) {
                                const auto& result = chromosome_results[c];
                                if (!result.quality) continue;
                                const size_t animal_offset = size_t(c) * maxped + i - 1;
                                const int observed = chromosome_called[size_t(i - 1) * chromosome_count + c];
                                int filled = resolved_alleles(startseg[c], stopseg[c]) / 2;
                                if (genotyped && chromosome_high[animal_offset] == 1)
                                    filled = std::max(filled, observed);
                                const int markers = locN[c] - loc1[c] + 1;
                                const float score = estimate_output_quality(observed, filled, result.reference_count,
                                                                           gprog[i], physical_lengths[c], markers);
                                const bool reported = allowed && score > 0.84f * 0.84f;
                                chromosome_quality[size_t(chunk_idx) * chromosome_count + c] =
                                    {observed, filled, score, reported};
                                chromosome_retained[animal_offset] = reported;
                                scoped_mask[size_t(c) * output_chunk_size + chunk_idx] = reported;
                                usable |= reported;
                            }
                        } else {
                            imputed = resolved_alleles(1, maxseg);
                            bool retain_for_merge = false;
                            if (defer_ancestor_filter) {
                                const bool allowed_sex = (damout >= 1 && sexv[i - 1] == 'F') ||
                                                         (damout == 2 && sexv[i - 1] == 'M');
                                // Two or fewer eligible progeny cannot clear the cutoff even at full coverage.
                                retain_for_merge = allowed_sex && listeqn[i] == 0 && called[i - 1] == 0 &&
                                                   gprog[i] >= 3;
                                // Divide by two only after summing raw allele counts across buckets.
                                resolved_chunk[chunk_idx] = retain_for_merge ? imputed : -1;
                            }
                            imputed = imputed / 2;
                            if (listeqn[i] > 0 && high[i - 1] == 1)
                                imputed = std::max(imputed, called[i - 1]);
                            corr2 = estimate_output_quality(called[i - 1], imputed, high1, gprog[i], totlngth, loci);
                            if (corr2 > 0.84f * 0.84f) {
                                if (listeqn[i] > 0) usable = 1;
                                if (damout >= 1 && sexv[i - 1] == 'F') usable = 1;
                                if (damout == 2 && sexv[i - 1] == 'M') usable = 1;
                                if (listeqn[i] == 0 && sexv[i - 1] == 'M') nmale++;
                            } else if (retain_for_merge) {
                                usable = 1;
                                if (sexv[i - 1] == 'M') nmale++;
                            } else if (listeqn[i] > 0) {
                                if (defer_genotyped_filter) usable = 1;
                                else ndrop++;
                            }
                            imputed_chunk[chunk_idx] = imputed;
                            corr2_chunk[chunk_idx] = corr2;
                        }
                        usable_chunk[chunk_idx] = usable;

                        // Create genotypes.filled from haplotypes
                        if (usable == 1) {
                            int l_pnthap[2];
                            for (seg = 1; seg <= maxseg; seg++) {
                                const bool male_x = sexv[i - 1] == 'M' && uses_x_context(seg);
#if FINDHAP_OUTPUT_STREAMS
                                const auto first = keephap[KHIDX(1, i, seg, maxped)];
                                const auto second = keephap[KHIDX(2, i, seg, maxped)];
                                const int8_t* a = first > 0 ? &haplist_arr[IDX3(1, first, seg, maxlen, maxhap)] : nullptr;
                                const int8_t* b = second > 0 ? &haplist_arr[IDX3(1, second, seg, maxlen, maxhap)] : nullptr;
                                turbohap_output::reconstruct(a, b, thread_genotype.get() + size_t(tid)*output_loci_stride + startloc[seg]-1,
                                    len_arr[seg], gencode, output_gencode, male_x);
#else
                                for (loc = 1; loc <= len_arr[seg]; loc++) {
                                    locus = startloc[seg] + loc - 1;
                                    for (pnt = 1; pnt <= 2; pnt++) {
                                        if (keephap[KHIDX(pnt, i, seg, maxped)] > 0) {
                                            l_pnthap[pnt - 1] = haplist_arr[IDX3(loc, keephap[KHIDX(pnt, i, seg, maxped)], seg, maxlen, maxhap)];
                                        } else {
                                            l_pnthap[pnt - 1] = missing;
                                        }
                                    }
                                    thread_genotype[size_t(tid) * output_loci_stride + locus - 1] = gencode[l_pnthap[0]][l_pnthap[1]];
                                    if (male_x) {
                                        if (thread_genotype[size_t(tid) * output_loci_stride + locus - 1] == 1 ||
                                            thread_genotype[size_t(tid) * output_loci_stride + locus - 1] > 2)
                                            thread_genotype[size_t(tid) * output_loci_stride + locus - 1] = 5;
                                    }
                                }
#endif
                            }
                        }

                        n = cache_anml_idx[i];
                        if (n > 0) {
                            const int chipn = cache_chipn[n - 1];
                            loc = cache_loc[n - 1];
                            const int8_t* raw_genotype;
#ifdef FINDHAP_LOW_MEMORY_PLUS
                            try {
#endif
                                raw_genotype = genotype_cache->row(n - 1, loc,
                                    thread_raw_genotypes.get() + (size_t)tid * output_raw_stride);
#ifdef FINDHAP_LOW_MEMORY_PLUS
                            } catch (...) {
                                output_failure.capture();
                                continue;
                            }
#endif
                            // Each chip ordinal maps to a different genome locus.
                            // A missing or non-observed call leaves its imputation intact.
                            const int* chip_loci = chiplist_arr.get() + CHIPIDX(1, chipn, loci);
                            int8_t* output_genotype = thread_genotype.get() + size_t(tid) * output_loci_stride;
                            for (int marker = 0; marker < loc; ++marker) {
                                const int locus = chip_loci[marker];
                                const int8_t call = raw_genotype[marker];
                                if (locus >= 1 && locus <= loci && call >= 0 && call <= 2)
                                    output_genotype[locus - 1] = call;
                            }
                            n13a++;
                        }

                        if (usable == 1) {
                            if (!chromosome_processing) {
                                if (listeqn[i] == 0) nadd++;
                                memcpy(&preview_chunk[chunk_idx * 50],
                                       &thread_genotype[size_t(tid) * output_loci_stride], std::min(50, loci));
                            }
                            char* geno_record = genout > 0 ? batch_geno + chunk_idx * geno_record_bytes : nullptr;
                            if (geno_record && !chromosome_processing)
                                snprintf(geno_record, 32, "%10d%10d%10d ", animkey[i], chip_arr[i - 1], loci);
                            int8_t* output_genotype = thread_genotype.get() + size_t(tid) * output_loci_stride;
                            const auto encode_genotypes = [&](int first, int last, char* record, int record_first) {
                                for (int marker = first; marker <= last; ++marker) {
                                    // Count codes before genout transforms them.
                                    auto& call = output_genotype[marker - 1];
                                    genfreq[call]++;
                                    if (genout == 5 && call > 2) call = 5;
                                    if (genout == 2) {
                                        if (call == 3) call = static_cast<int8_t>(freq[marker - 1] + 0.5f);
                                        if (call == 4) call = static_cast<int8_t>(freq[marker - 1] + 1.5f);
                                        if (call == 5) {
                                            call = 1;
                                            if (freq[marker - 1] < 0.3333f) call = 0;
                                            if (freq[marker - 1] > 0.6666f) call = 2;
                                        }
                                    }
                                    if (call == missing) {
                                        p_missall[marker - 1]++;
                                        if (listeqn[i] == 0) p_missadd[marker - 1]++;
                                    }
                                    if (record) record[31 + marker - record_first] = static_cast<char>(call + '0');
                                }
                            };
                            if (chromosome_processing) {
                                const auto* quality = chromosome_quality.data() + size_t(chunk_idx) * chromosome_count;
                                for (int c = 0; c < chromosome_count; ++c) {
                                    if (!quality[c].reported) continue;
                                    const auto& layout = dense_layout[c];
                                    char* record = batch_geno ? batch_geno + layout.genotype_offset + size_t(chunk_idx) * layout.genotype_width : nullptr;
                                    if (record) {
                                        snprintf(record, 32, "%10d%10d%10d ", animkey[i], chip_arr[i - 1], locN[c] - loc1[c] + 1);
                                        record[layout.genotype_width - 1] = '\n';
                                    }
                                    encode_genotypes(loc1[c], locN[c], record, loc1[c]);
                                }
                            } else encode_genotypes(1, loci, geno_record, 1);
                        }

                        // Write haplotypes.txt
                        if (hapout == 1 && usable == 1) {
                            char* hap_record = batch_hap + chunk_idx * hap_record_bytes;
                            if (!chromosome_processing)
                                snprintf(hap_record, 32, "%10d%10d%10d ", animkey[i], 1, loci);
                            m = 0;
                            for (seg = 1; seg <= maxseg; seg++) {
                                if (chromosome_processing) {
                                    const int c = chromosome_slot[seg - 1];
                                    if (!chromosome_quality[size_t(chunk_idx) * chromosome_count + c].reported) continue;
                                    const auto& layout = dense_layout[c];
                                    hap_record = batch_hap + layout.haplotype_offset + size_t(chunk_idx) * layout.haplotype_width;
                                    m = 2 * (startloc[seg] - loc1[c]);
                                    if (seg == startseg[c]) {
                                        snprintf(hap_record, 32, "%10d%10d%10d ", animkey[i], 1, locN[c] - loc1[c] + 1);
                                        hap_record[layout.haplotype_width - 1] = '\n';
                                    }
                                }
#if FINDHAP_OUTPUT_STREAMS
                                if (listeqn[i] > 0) {
                                    const auto first = keephap[KHIDX(1, i, seg, maxped)];
                                    const auto second = keephap[KHIDX(2, i, seg, maxped)];
                                    const int8_t* a = first > 0 ? &haplist_arr[IDX3(1, first, seg, maxlen, maxhap)] : nullptr;
                                    const int8_t* b = second > 0 ? &haplist_arr[IDX3(1, second, seg, maxlen, maxhap)] : nullptr;
                                    turbohap_output::encode_haplotypes(a, b, hap_record + 31 + m, len_arr[seg]);
                                    m += 2 * len_arr[seg];
                                    continue;
                                }
#endif
                                for (l = 1; l <= len_arr[seg]; l++) {
                                    for (k = 1; k <= 2; k++) {
                                        int8_t hap_value;
                                        if (keephap[KHIDX(k, i, seg, maxped)] > 0) {
                                            hap_value =
                                                haplist_arr[IDX3(l, keephap[KHIDX(k, i, seg, maxped)], seg, maxlen, maxhap)];
                                        } else {
                                            hap_value = 1;
                                        }
                                        if (hap_value == 1) {
                                            hap_value = k;
                                            if (listeqn[i] == 0) {
                                                if (freq[startloc[seg] + l - 2] < 0.33333f)
                                                    hap_value = 1;
                                                if (freq[startloc[seg] + l - 2] > 0.66666f)
                                                    hap_value = 2;
                                            }
                                        } else {
                                            hap_value = hap_value / 2 + 1;
                                        }
                                        hap_record[31 + (size_t)m] = static_cast<char>(hap_value + '0');
                                        m++;
                                    }
                                }
                            }
                        }
                    } // end parallel for

                    if (chromosome_processing) {
                        #pragma omp for schedule(dynamic, 1)
                        for (int c = 0; c < chromosome_count; ++c) {
                            try {
                                auto& result = chromosome_results[c];
                                if (!result.quality) continue;
                                char* payload = scoped_inheritance.data() + size_t(omp_get_thread_num()) * scoped_inherit_stride;
                                for (int item = 0; item < chunk_count; ++item) {
                                    const int animal = i_chunk[item];
                                    const bool genotyped = listeqn[animal] > 0;
                                    const auto& record = chromosome_quality[size_t(item) * chromosome_count + c];
                                    if (!record.reported && !genotyped) continue;
                                    if (fprintf(record.reported ? result.quality : result.rejected,
                                            "%10d%5d%8d%12d%12d%8.4f\n", animkey[animal], chip_arr[animal - 1],
                                            gprog[animal], record.observed, record.filled, record.score) < 0)
                                        throw std::runtime_error("cannot write chromosome quality record");
                                    if (!record.reported) { ++result.excluded; continue; }
                                    write_inheritance(result.inheritance, animal, c, payload);
                                    ++result.reported;
                                    if (!genotyped) {
                                        ++result.ancestors;
                                        if (sexv[animal - 1] == 'M') ++result.male_ancestors;
                                    }
                                }
                            } catch (...) { output_failure.capture(); }
                        }
                    }

                    // One worker writes the completed batch in ID order. Both
                    // worksharing barriers protect the buffer before it is reused.
                    #pragma omp single
                    {
                        if (!output_failure.failed()) try {
                        for (int chunk_idx = 0; chunk_idx < chunk_count; chunk_idx++) {
                            i = i_chunk[chunk_idx];
                            if (chromosome_processing) {
                                n31 += usable_chunk[chunk_idx] != 0;
                                const bool genotyped = listeqn[i] > 0;
                                if (genotyped) continue;
                                const auto* quality = chromosome_quality.data() + size_t(chunk_idx) * chromosome_count;
                                for (int c = 0; c < chromosome_count; ++c) {
                                    auto& result = chromosome_results[c];
                                    if (!result.quality || !quality[c].reported) continue;
                                    const int id = animkey[i];
                                    if (!genotyped) {
                                        if (!result.assignments)
                                            result.assignments = outputs.open((result.directory / "fort.26").string());
                                        const int first = startseg[c], last = stopseg[c];
                                        const HaplotypeId* assignments = keephap.get() + KHIDX(1, 1, first, maxped);
                                        for (int parent = 1; parent <= 2; ++parent)
                                            fast_write_hapfound_line(result.assignments, text_buffers, id, parent, steps,
                                                last - first + 1, assignments, parent, i, maxped, last - first + 1);
                                    }
                                }
                                continue;
                            }
                            imputed = imputed_chunk[chunk_idx];
                            corr2 = corr2_chunk[chunk_idx];
                            usable = usable_chunk[chunk_idx];
                            if (ancestor_filter && resolved_chunk[chunk_idx] >= 0) {
                                fprintf(ancestor_filter, "%d\t%d\t%d\n",
                                        animkey[i], gprog[i], resolved_chunk[chunk_idx]);
                            }

                            if (usable == 1) {
#if FINDHAP_PARALLEL_ASSIGNMENT_COUNTS
                                count_assignment[i - 1] = 1;
#endif
                                for (pnt = 1; pnt <= 2; pnt++) {
                                    if (listeqn[i] == 0) {
                                        // Fortran implicitly opens unit 26 even when listout=0.
                                        if (!fp26) fp26 = outputs.open("fort.26");
                                        fast_write_hapfound_line(fp26, text_buffers, animkey[i], pnt, steps,
                                            maxseg, keephap.get(), pnt, i, maxped, maxseg);
#if !FINDHAP_PARALLEL_ASSIGNMENT_COUNTS
                                        for (seg = 1; seg <= maxseg; seg++) {
                                            if (keephap[KHIDX(pnt, i, seg, maxped)] > 0)
                                                hapfreq_arr[IDX2(keephap[KHIDX(pnt, i, seg, maxped)], seg, maxhap)]++;
                                        }
#endif
                                    }
                                }
                                fprintf(fp24, "%10d%5d%8d%12d%12d%8.4f\n",
                                        animkey[i], chip_arr[i - 1], gprog[i], called[i - 1], imputed, corr2);
                            } else {
                                if (listeqn[i] > 0)
                                    fprintf(fp23, "%10d%5d%8d%12d%12d%8.4f\n",
                                            animkey[i], chip_arr[i - 1], gprog[i], called[i - 1], imputed, corr2);
                            }

                            // hap.inherit
                            if (usable == 1) {
                                if (ordered_inheritance) eligible_inheritance.push_back(i);
                                else for (int c = 0; c < chromosome_count; ++c) write_inheritance(fp28, i, c);
                            }

                            if (usable == 1) {
                                n31++;
                                if (n31 <= 10) {
                                    legacy_printf("%10d  ", animkey[i]);
                                    for (locus = 1; locus <= std::min(50, loci); locus++) {
                                        legacy_printf("%d", preview_chunk[chunk_idx * 50 + locus - 1]);
                                    }
                                    legacy_printf("\n");
                                }
                                if (genout > 0) {
                                    char* geno_ptr = batch_geno + chunk_idx * geno_record_bytes;
                                    geno_ptr[geno_record_bytes - 1] = '\n';
#if !FINDHAP_OUTPUT_BATCH_WRITE
#if FINDHAP_ASYNC_DENSE_OUTPUT
                                    if (!dense_writer)
#endif
                                    if (fwrite(geno_ptr, 1, geno_record_bytes, fp31) != size_t(geno_record_bytes))
                                        throw std::runtime_error("cannot write genotype output record");
#endif
                                }
                            }
                            if (hapout == 1 && usable == 1) {
                                char* hap_ptr = batch_hap + chunk_idx * hap_record_bytes;
                                hap_ptr[hap_record_bytes - 1] = '\n';
#if !FINDHAP_OUTPUT_BATCH_WRITE
#if FINDHAP_ASYNC_DENSE_OUTPUT
                                if (!dense_writer)
#endif
                                if (fwrite(hap_ptr, 1, hap_record_bytes, fp29) != size_t(hap_record_bytes))
                                    throw std::runtime_error("cannot write haplotype output record");
#endif
                            }
                        }
#if FINDHAP_ASYNC_DENSE_OUTPUT
                        if (dense_writer) {
                            dense_writer->submit({batch_geno, batch_hap, usable_chunk, chunk_count});
                        }
                        if (chromosome_writer)
                            chromosome_writer->submit({batch_geno, batch_hap, scoped_mask, chunk_count});
                        else
#endif
                        if (chromosome_processing) {
                            if (const char* error = turbohap_output::write_chromosome_batch(
                                    {batch_geno, batch_hap, scoped_mask, chunk_count}, dense_layout, output_chunk_size))
                                throw std::runtime_error(error);
                        }
#if FINDHAP_OUTPUT_BATCH_WRITE
                        if (!chromosome_processing
#if FINDHAP_ASYNC_DENSE_OUTPUT
                            && !dense_writer
#endif
                        ) {
                        // The records are already contiguous. Coalesce only
                        // consecutive usable runs; never write an unfilled row.
                        for (int first = 0; first < chunk_count;) {
                            while (first < chunk_count && usable_chunk[first] != 1) ++first;
                            int last = first;
                            while (last < chunk_count && usable_chunk[last] == 1) ++last;
                            if (last > first) {
                                if (genout > 0) {
                                    const size_t bytes = size_t(last-first) * geno_record_bytes;
                                    if (fwrite(batch_geno + size_t(first) * geno_record_bytes, 1, bytes, fp31) != bytes)
                                        throw std::runtime_error("cannot write genotype output batch");
                                }
                                if (hapout == 1) {
                                    const size_t bytes = size_t(last-first) * hap_record_bytes;
                                    if (fwrite(batch_hap + size_t(first) * hap_record_bytes, 1, bytes, fp29) != bytes)
                                        throw std::runtime_error("cannot write haplotype output batch");
                                }
                            }
                            first = last;
                        }
                        }
#endif
                        } catch (...) {
                            output_failure.capture();
                        }
                    } // end single writer
                    if (output_failure.failed() || chunk_end == nped) break;
                    slot ^= slots - 1;
                    chunk_start = chunk_end + 1;
                } // end chunk loop
            } // end output team
            output_failure.rethrow("result output");
#if FINDHAP_ASYNC_DENSE_OUTPUT
            if (dense_writer) dense_writer->finish();
            if (chromosome_writer) chromosome_writer->finish();
#endif
            if (ordered_inheritance) {
                report_events.phase("Inheritance file", "started", step);
                turbohap_output::write_ordered_inheritance(fp28, eligible_inheritance, animkey.get(),
                    patmat.get(), maxped, chromosome_labels, startseg.get(), stopseg.get(), threads);
                report_events.phase("Inheritance file", "completed", step);
            }
#ifdef FINDHAP_LOW_MEMORY_PLUS
            if (output_cache_error) std::rethrow_exception(output_cache_error);
            genotype_cache->release_batch();
            legacy_printf(" Raw disk cache: %zu bytes, %llu read, %llu written\n", genotype_cache->bytes(),
                   (unsigned long long)genotype_cache->read_bytes(),
                   (unsigned long long)genotype_cache->write_bytes());
#endif

            legacy_printf(" %d genotype records rematched to output\n", n13a);
            if (n13a != n13) status_printf(" %d genotype records expected - MUST SORT BY ID\n", n13);
        } // end if step == steps

        // ---- Write haplotype list ----
        legacy_printf("\n");
        if (step == steps) legacy_printf("    hap   freq  haplotype\n");

        // Write hap.found
        if (chromosome_processing) {
            if (listout == 1 || (listout == -1 && step == steps)) {
#if FINDHAP_PARALLEL_ASSIGNMENT_OUTPUT
                const bool written = write_chromosome_assignments(chromosome_results,
                    startseg.get(), stopseg.get(), keephap.get(), animkey.get(),
                    listeqn.get(), nped, maxped, step, threads);
                if (!written)
#endif
                for (int c = 0; c < chromosome_count; ++c) {
                    FILE* output = chromosome_results[c].assignments;
                    if (!output) continue;
                    const int first = startseg[c], segments = stopseg[c] - first + 1;
                    const auto* assignments = keephap.get() + KHIDX(1, 1, first, maxped);
#if FINDHAP_PARALLEL_ASSIGNMENT_OUTPUT
                    const size_t assignment_stride = 2 * (25 + size_t(11) * segments);
                    if (threads > 1 && nped >= 256 && assignment_stride <= assignment_buffer_bytes) {
                        write_typed_assignments(output, assignments, animkey.get(), listeqn.get(),
                                                nped, maxped, segments, step, threads, assignment_stride);
                        continue;
                    }
#endif
                    for (int animal = 1; animal <= nped; ++animal) {
                        if (listeqn[animal] == 0) continue;
                        for (int parent = 1; parent <= 2; ++parent)
                            fast_write_hapfound_line(output, text_buffers, animkey[animal], parent, step,
                                segments, assignments, parent, animal, maxped, segments);
                    }
                }
            }
            #pragma omp parallel for schedule(static) num_threads(threads)
            for (int s = 1; s <= maxseg; ++s) {
                const auto* assignments = keephap.get() + KHIDX(1, 1, s, maxped);
                int* counts = hapfreq_arr.get() + (size_t(s) - 1) * maxhap;
                const auto* retained = step == steps
                    ? chromosome_retained.data() + size_t(chromosome_slot[s - 1]) * maxped : nullptr;
                for (int animal = 0; animal < nped; ++animal, assignments += 2) {
                    if (listeqn[animal + 1] == 0 && (!retained || !retained[animal])) continue;
                    if (assignments[0]) ++counts[assignments[0] - 1];
                    if (assignments[1]) ++counts[assignments[1] - 1];
                }
            }
        } else {
#if FINDHAP_PARALLEL_ASSIGNMENT_COUNTS
        if (listout == 1 || (listout == -1 && step == steps)) {
#if FINDHAP_PARALLEL_ASSIGNMENT_OUTPUT
            const size_t assignment_stride = 2 * (25 + size_t(11) * maxseg);
            if (threads > 1 && nped >= 256 && assignment_stride <= assignment_buffer_bytes) {
                write_typed_assignments<FINDHAP_GROUP_HAPFOUND>(fp26, keephap.get(), animkey.get(),
                    listeqn.get(), nped, maxped, maxseg, step, threads, assignment_stride);
            } else
#endif
            {
                for (int animal = 1; animal <= nped; ++animal) {
                    if (listeqn[animal] == 0) continue;
                    for (int parent = 1; parent <= 2; ++parent)
                        fast_write_hapfound_line(fp26, text_buffers, animkey[animal], parent, step,
                            maxseg, keephap.get(), parent, animal, maxped, maxseg);
                }
            }
        }
        // Each segment owns a contiguous assignment slice and independent
        // integer counts. Existing prior counts and the library order survive.
        {
            #pragma omp parallel for schedule(static) num_threads(threads)
            for (int segment = 1; segment <= maxseg; ++segment) {
                const HaplotypeId* assignments = keephap.get() + KHIDX(1, 1, segment, maxped);
                int* counts = hapfreq_arr.get() + (size_t(segment) - 1) * maxhap;
                for (int animal = 0; animal < nped; ++animal, assignments += 2) {
                    if (!count_assignment[animal]) continue;
                    const auto first = assignments[0], second = assignments[1];
                    if (first) ++counts[first - 1];
                    if (second) ++counts[second - 1];
                }
            }
        }
#else
        for (i = 1; i <= nped; i++) {
            if (listeqn[i] > 0) {
                for (pnt = 1; pnt <= 2; pnt++) {
                    if (listout == 1 || (listout == -1 && step == steps))
                        fast_write_hapfound_line(fp26, text_buffers, animkey[i], pnt, step,
                            maxseg, keephap.get(), pnt, i, maxped, maxseg);
                    for (seg = 1; seg <= maxseg; seg++) {
                        if (keephap[KHIDX(pnt, i, seg, maxped)] > 0)
                            hapfreq_arr[IDX2(keephap[KHIDX(pnt, i, seg, maxped)], seg, maxhap)]++;
                    }
                }
            }
        }
#endif
        }

        HapListWriter library_writer(threads, text_buffers.list());
        n25 = 0;
        for (seg = 1; seg <= maxseg; seg++) {
            totfreq = 0.0;
            haptot = 0;
#if FINDHAP_LIBRARY_METADATA
            const int metadata_published = nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE];
#endif
#if FINDHAP_LIBRARY_ACTIVE_BOUND
            // IDs beyond the published prefix have zero frequency and retain
            // identity order positions. Keep all arithmetic for published IDs,
            // including the original REAL(4)-then-REAL(8) accumulation order.
            const int published=nhap_arr[(seg-1)*FINDHAP_NHAP_STRIDE];
#if FINDHAP_LIBRARY_METADATA
            // Preserve the legacy full-capacity empty-library fallback without
            // reading an unpublished zero order slot as a haplotype ID.
            if(!published)for(int position=1;position<=maxhap;++position)
                order_arr[ORDIDX(position,seg,maxhap+1)]=position;
#endif
            const int library_limit=published>0 ? published : maxhap;
            for (i = 1; i <= library_limit; i++) {
#else
            for (i = 1; i <= maxhap; i++) {
#endif
                haptot += std::max(hapfreq_arr[IDX2(i, seg, maxhap)], 0);
            }
            n = 0;
#if FINDHAP_LIBRARY_ACTIVE_BOUND
            for (i = 1; i <= library_limit; i++) {
#else
            for (i = 1; i <= maxhap; i++) {
#endif
#if FINDHAP_LIBRARY_METADATA
                const int ordered_haplotype = findhap_haplotype_metadata::output_order_id(
                    order_arr[ORDIDX(i, seg, maxhap + 1)], i, metadata_published);
#else
                const int ordered_haplotype = order_arr[ORDIDX(i, seg, maxhap + 1)];
#endif
                // Fortran rounds each REAL(4) fraction before adding to REAL(8) totfreq.
                totfreq += static_cast<double>(1.0f * hapfreq_arr[IDX2(ordered_haplotype, seg, maxhap)] / haptot);
                if (hapfreq_arr[IDX2(ordered_haplotype, seg, maxhap)] > 0) {
                    n++;
                    if (listout == 1 || (listout == -1 && step == steps)) {
                        const int c = chromosome_slot[seg - 1];
                        FILE* output = chromosome_processing ? chromosome_results[c].library : fp25;
                        const int segment = chromosome_processing ? seg - startseg[c] + 1 : seg;
                        const int start = chromosome_processing ? startloc[seg] - loc1[c] + 1 : startloc[seg];
                        if (output && n == 1)
                            turbohap_output::require_library_geometry(chromosome_labels[c], step,
                                                                     segment, start, len_arr[seg]);
                        if (output) library_writer.append(output, {
                            &haplist_arr[IDX3(1, ordered_haplotype, seg, maxlen, maxhap)],
                            100.0 * totfreq,
                            100.0f * hapfreq_arr[IDX2(ordered_haplotype, seg, maxhap)] / haptot,
                            ordered_haplotype, chromosome_labels[c], step,
                            segment, start,
                            len_arr[seg]});
                    }
                    n25++;
                    if (n <= 20 && seg == 1 && step == steps) {
                        legacy_printf("%7d%7d  ", i, hapfreq_arr[IDX2(ordered_haplotype, seg, maxhap)]);
                        for (l = 1; l <= std::min(len_arr[seg], 100); l++) {
                            legacy_printf("%d", haplist_arr[IDX3(l, ordered_haplotype, seg, maxlen, maxhap)]);
                        }
                        legacy_printf("\n");
                    }
                    maxnhap = std::max(ordered_haplotype, maxnhap);
                }
            }
            nhap_arr[(seg - 1) * FINDHAP_NHAP_STRIDE] = n;
        }
        library_writer.flush();

        // End of step
        if (step < steps && listout != 0) {
            const auto write_next_step = [&](FILE* library, FILE* assignments) {
                fprintf(library, "%10.5f%10.5f%10d%3d%3d%7d%8d%6d\n", 0.0, 0.0, 0, 0, step + 1, 0, 0, 0);
                fprintf(assignments, "%10d%2d%3d%6d\n", 0, 0, step + 1, 0);
            };
            if (chromosome_processing) {
                for (const auto& result : chromosome_results)
                    if (result.library) write_next_step(result.library, result.assignments);
            } else write_next_step(fp25, fp26);
        }
        report_events.phase("Result output", "completed", step);
        report_events.emit("step_end", step, 0, maxseg, nhap_arr.get(),
            FINDHAP_NHAP_STRIDE, threads, n13, nped, loci
            , -1, -1, chro.get(), maxhap
            );
    } // end step loop
    report_events.phase("Final output and file close", "started");

    // -------------------------------------------------------- Genotype frequency
    legacy_printf("\n");
    legacy_printf(" Frequency of codes in genotypes.filled\n");
    int64_t reported_marker_count = 0;
    if (chromosome_processing)
        for (int c = 0; c < chromosome_count; ++c)
            reported_marker_count += int64_t(chromosome_results[c].reported) *
                                     (locN[c] - loc1[c] + 1);
    for (i = 0; i <= 9; i++) {
        if (genfreq[i] > 0)
            legacy_printf("%15ld genotypes with code %2d%12.5f%%\n",
                   (long)genfreq[i], i, chromosome_processing
                       ? 100.0 * genfreq[i] / reported_marker_count : 100.0 * genfreq[i] / n31 / loci);
    }
    if (genout == 5) legacy_printf(" Codes 3 and 4 written as code 5 with option genout = 5\n");
    if (genout == 2) legacy_printf(" Codes 3, 4, 5 written as 0, 1, 2 by best call with option genout = 5\n");
    legacy_printf("\n");
    legacy_printf(" %d maximum haplotype number within segment\n", maxnhap);
    legacy_printf("\n");
    legacy_printf("          Starting marker within each segment\n");
    segs = segments_in(0, maxlen);
    legacy_printf("   ");
    for (i = 1; i <= segs; i++) legacy_printf("%7d", i);
    legacy_printf("\n");
    legacy_printf(" Chrome\n");
    seg = 1;
    for (int c = 0; c < chromosome_count; ++c) {
        segs = segments_in(c, maxlen);
        legacy_printf("%3d", chromosome_labels[c]);
        for (i = seg; i <= seg + segs - 1; i++) legacy_printf("%7d", startloc[i]);
        legacy_printf("\n");
        seg += segs;
    }
    legacy_printf("\n");
    legacy_printf("          Number of haplotypes found within each segment\n");
    segs = segments_in(0, maxlen);
    legacy_printf("   ");
    for (i = 1; i <= segs; i++) legacy_printf("%7d", i);
    legacy_printf("\n");
    legacy_printf(" Chrome\n");
    seg = 1;
    for (int c = 0; c < chromosome_count; ++c) {
        segs = segments_in(c, maxlen);
        legacy_printf("%3d", chromosome_labels[c]);
        for (i = seg; i <= seg + segs - 1; i++) legacy_printf("%7d", nhap_arr[(i - 1) * FINDHAP_NHAP_STRIDE]);
        legacy_printf("\n");
        seg += segs;
    }
    legacy_printf("\n");
    if (chromosome_processing) {
        for (int c = 0; c < chromosome_count; ++c) {
            const auto& result = chromosome_results[c];
            if (result.quality)
                status_printf(" Chromosome %d: %d animals reported, including %d inferred ancestors; "
                              "%d genotyped animals excluded\n", chromosome_labels[c], result.reported, result.ancestors, result.excluded);
        }
    } else {
        if (genout > 0) legacy_printf(" %d records written to genotypes.filled\n", n31);
        if (damout == 2) nadd -= nmale;
        if (damout >= 1) legacy_printf(" %d female ancestor genotypes imputed from progeny\n", nadd);
        if (damout == 2) legacy_printf(" %d male ancestor genotypes imputed from progeny\n", nmale);
        if (nmale > 0) legacy_printf(" %d male ancestor genotypes that could be imputed\n", nmale);
        legacy_printf(" %d genotyped animals with poor imputation not distributed\n", ndrop);
        if (turbohap_reporting::modern_stdout())
            turbohap_reporting::stdout_clock().print("Results: %d genotype records written; %d female and %d male ancestor genotypes; %d poor-imputation animals excluded\n",
                                                    n31, nadd, nmale, ndrop);
    }

    // -------------------------------------------------------- Allele frequency output
    const auto write_allele_frequencies = [&](FILE* output, int first, int last, int reported, int ancestors) {
        if (ancestors == 0) ancestors = 1;
        fputs("           allele_frequency_estimates    missing_genotype_frequency\n", output);
        fputs("    locus   simple     base  current    input   output  imputed      all\n", output);
        for (int locus = first; locus <= last; ++locus) {
            if (cfreq[locus - 1] > 0) {
                curfreq[locus - 1] = 0.5f * sumcurr[locus - 1] / cfreq[locus - 1];
            } else {
                curfreq[locus - 1] = 0.5f;
            }
            if (bfreq[locus - 1] >= 10) {
                basefreq[locus - 1] = 0.5f * sumbase[locus - 1] / bfreq[locus - 1];
            } else {
                basefreq[locus - 1] = curfreq[locus - 1];
            }
            freq[locus - 1] = std::min(freq[locus - 1], 0.99999f);
            freq[locus - 1] = std::max(freq[locus - 1], 0.00001f);
            curfreq[locus - 1] = std::min(curfreq[locus - 1], 0.99999f);
            curfreq[locus - 1] = std::max(curfreq[locus - 1], 0.00001f);
            basefreq[locus - 1] = std::min(basefreq[locus - 1], 0.99999f);
            basefreq[locus - 1] = std::max(basefreq[locus - 1], 0.00001f);
            const float input_missing = n13 > 0 ? 1.0f - 1.0f * ofreq[locus - 1] / n13 : 0.0f;
            fprintf(output, "%9d%9.6f%9.6f%9.6f%9.6f%9.6f%9.6f%9.6f\n",
                locus - first + 1, freq[locus - 1], basefreq[locus - 1], curfreq[locus - 1],
                input_missing,
                1.0f * (missall[locus - 1] - missadd[locus - 1]) / std::max(reported - ancestors, 1),
                1.0f * missadd[locus - 1] / ancestors,
                1.0f * missall[locus - 1] / std::max(reported, 1));
        }
    };
    if (chromosome_processing) {
        for (int c = 0; c < chromosome_count; ++c) {
            const auto& result = chromosome_results[c];
            if (result.allele_frequency)
                write_allele_frequencies(result.allele_frequency, loc1[c], locN[c],
                    result.reported, result.ancestors - (damout == 2 ? result.male_ancestors : 0));
        }
    } else {
        write_allele_frequencies(fp30, 1, loci, n31, nadd);
    }
    legacy_printf("\n");
    // Close files
    if (exist15) {
        // A requested run can stop before the last step in a supplied prior.
        // Validate its remaining records before publishing any staged output.
        prior_library_validator.drain_remaining();
        prior_assignment_validator.drain_remaining();
        std::string_view unused;
        while (library_records.next(unused)) {}
        while (assignment_records.next(unused)) {}
    }
    pedigree_file.reset();
    genotype_file.reset();
    map_file.reset();
    hap_list_priors.reset();
    hap_found_priors.reset();
    outputs.finish();
    if (result_directory) result_directory->publish();
    if (findhap::defer_ancestor_quality_filter && turbohap_reporting::modern_stdout())
        status_printf("Ancestor quality filtering deferred. Provisional ancestor counts written to %s\n",
                      ancestor_filter_filename);
    if (findhap::defer_genotyped_quality_filter)
        status_printf("Genotyped quality filtering deferred\n");
    if (findhap::whole_genome_high_density)
        status_printf("Whole-genome high-density reference classification applied\n");
    report_events.phase("Final output and file close", "completed");
    status_printf(" Program findhap completed normally\n");
    report_events.emit("run_complete", steps, iters, maxseg, nhap_arr.get(),
        FINDHAP_NHAP_STRIDE, threads, n31, nped, loci
        , -1, -1, chro.get(), maxhap
        );

    return 0;
}

template<typename HaplotypeId>
static int run_with_id_width(int argc, char* argv[], const findhap::Options& options) {
#if TURBOHAP_NATIVE_ICE_LAKE
    // Ice Lake has a separately compiled ordinary engine for each ID width.
    // On a lookup error, let the normal input checks report the failure.
    std::error_code prior_status;
    if (!std::filesystem::exists("hap.listpriors", prior_status) && !prior_status)
        return run_findhap<HaplotypeId, false>(argc, argv, options);
#endif
    return run_findhap<HaplotypeId>(argc, argv, options);
}

int FINDHAP_ENTRY_POINT(int argc, char* argv[]) {
    if (turbohap_reporting::modern_stdout())
#ifdef FINDHAP_LOW_MEMORY
        turbohap_reporting::stdout_clock().print("TurboHap LM started\n");
#else
        turbohap_reporting::stdout_clock().print("TurboHap standard started\n");
#endif
    legacy_printf(" Output from findhap.cpp (C++ port)\n");
    legacy_printf("\n");
    if (!std::filesystem::exists("findhap.options")) {
        status_printf(" file findhap.options is missing\n"); exit(8);
    }
    if (!std::filesystem::exists("pedigree.file")) {
        status_printf(" file pedigree.file is missing\n"); exit(10);
    }
    if (!std::filesystem::exists("genotypes.txt")) {
        status_printf(" file genotypes.txt is missing\n"); exit(13);
    }
    if (!std::filesystem::exists("chromosome.data")) {
        status_printf(" file chromosome.data is missing\n"); exit(14);
    }
    findhap::Options options;
    try {
        std::ifstream options_file("findhap.options");
        options = findhap::read_options(options_file);
    } catch (const std::exception& error) { return report_input_error(error.what()); }

    // Select once from the user's unchanged capacity limit. No width branch
    // is needed in the hot loops, and larger libraries retain full-width IDs.
    try {
        const int maxhap = options.controls[5];
        if (maxhap <= std::numeric_limits<uint16_t>::max())
            return run_with_id_width<uint16_t>(argc, argv, options);
#ifdef FINDHAP_LOW_MEMORY
        // Pack wide assignment and progeny IDs in LM, with or without priors.
        if (maxhap <= prior_study::Id24::max_value)
            return run_with_id_width<prior_study::Id24>(argc, argv, options);
#endif
        return run_with_id_width<int>(argc, argv, options);
    } catch (const HaplotypeCapacityError& error) {
        legacy_printf("\n");
        status_printf(" More haplotypes than maxhap = %d in segment %d\n", error.limit, error.segment);
        if (turbohap_reporting::modern_stdout())
            status_printf(" TurboHap capacity: segment %d requires at least %lld slots; maxhap %d\n",
                          error.segment, static_cast<long long>(error.limit) + 1, error.limit);
        status_printf(" Increase maxhap in findhap.options\n");
        return 100;
    } catch (const std::exception& error) {
        return report_input_error(error.what());
    } catch (...) {
        return report_input_error("unknown TurboHap failure");
    }
}

#ifdef FINDHAP_ENGINE_NAMESPACE
} // namespace FINDHAP_ENGINE_NAMESPACE
#endif
