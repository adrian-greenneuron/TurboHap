# Changelog

## v1.10.0

- Across the nine Spark benchmarks, v1.10.0 reduced runtime by **12.9% in Standard** and **12.0% in LM** compared with the published v1.9.0 results, giving each dataset equal weight. Peak memory rose by **0.6% in Standard** and **1.0% in LM**. [Comparison with v1.9.0](docs/turbohap_release_comparison_241226.md)

- **Faster population matching.** Standard and LM use complete masks for short segments and successive screening panels for longer segments. The full comparison checks the candidates that pass screening.

- **Lower peak memory in some long Linux LM runs.** LM releases old library pages after copying them for the next step. The benefit depends on the workload.

[Complete release notes and prior migration guidance](docs/turbohap_release_notes_241226.md).

## v1.9.1

- **Self-contained Linux downloads.** Choose x86-64 or Arm64. The executable selects an engine at startup and runs Standard and LM without installing a compiler or OpenMP runtime.
- **Native processor selection.** The source build checks the processor features available to TurboHap and the targets supported by the compiler. Compile on the target machine for the highest performance.

[v1.9.1 release notes](docs/turbohap_release_notes_111226.md)


## 1.9.0 — 8 December 2026

- Faster updates using a previous haplotype reference in both modes. [Prior benchmarks and input preparation](docs/turbohap_prior_benchmarks_061226.md)
- Both modes recognise single-crossover matches directly during pedigree matching, preserving the existing scoring and choice of haplotype.
- LM can store haplotype identifiers in three bytes when two bytes are too few. Its population-matching index grows with the number of candidates, up to the configured haplotype capacity.
- On Linux, Standard and LM request small pages for sparsely used haplotype tables in from-scratch runs. This reduces peak memory on systems that otherwise allocate huge pages for those tables.
- Standard and LM now store both parental inheritance codes in one byte per pedigree animal and segment by default, including in portable builds.
- TurboHap checks the length of regular output files before trimming them. On XFS this can avoid waiting for pending writes when the file already has the correct length.
- On the DGX Spark, automatic CPU placement now keeps all workers on the selected cores in two-thread runs.
- Fresh Linux builds try five recommended compilers in order of preference: Clang 22, Clang 21, Clang 20, GCC 16 and GCC 15. If none is usable, CMake warns and continues with a fallback. An explicit compiler choice takes precedence.
- Updated the [nine-dataset benchmarks](docs/turbohap_benchmarks_051226.md), [comparison with v1.8.0](docs/turbohap_release_comparison_051226.md) and [ten-release history](docs/turbohap_release_history_051226.md). [v1.9.0 release notes](docs/turbohap_release_notes_051226.md)

## 1.8.0 — 1 December 2026

- Standard and LM store four previous-stage haplotype calls per byte, with AVX2 or AVX-512BW unpacking on supported x86 builds. LM also avoids a second copy of genotyped animals’ haplotype assignments.
- LM closes the expanded-genotype temporary file before writing the final results.
- Both modes format the haplotype library and inheritance records in parallel, preserving record order.
- Modern console mode skips the genome-wide genotype tally used only for the legacy console table.
- Native Linux builds prefer Clang with LLVM OpenMP and fall back to GCC.
- Updated the [nine-dataset benchmarks](https://github.com/adrian-greenneuron/TurboHap/blob/v1.8.0/docs/turbohap_benchmarks_011226.md), [comparison with v1.7.0](https://github.com/adrian-greenneuron/TurboHap/blob/v1.8.0/docs/turbohap_release_comparison_011226.md) and [nine-release history](https://github.com/adrian-greenneuron/TurboHap/blob/v1.8.0/docs/turbohap_release_history_011226.md). [v1.8.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.8.0/docs/turbohap_release_notes_011226.md)

## 1.7.0 — 23 November 2026

- Standard and LM screen up to 512 candidate haplotypes per group. Native builds select the appropriate scanner for the processor. Matching, tie-breaking and output order are preserved.
- Both modes use adjacent candidate data on AVX-512F and NEON systems. Added native Milan scanning improvements, faster genotype expansion and streamed result writing for Milan LM, and streamlined result writing on Apple silicon.
- Added the scanner backend, batch size and memory layout to the per-mode build report.
- Updated the [nine-dataset benchmarks](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_benchmarks_221126.md), [comparison with v1.6.0](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_release_comparison_221126.md) and [eight-release history](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_release_history_221126.md). [v1.7.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_release_notes_221126.md)

## 1.6.0 — 20 November 2026

- Introduced optional segment-specific X-progeny scoring and chromosome-level imputation and reporting. Genome-wide FindHap v3 behaviour remains the default.
- Accelerated pedigree rematching of reconstructed ancestors by reusing an ordered candidate index for each eligible segment. Reduced work and memory in population matching, inheritance storage, Standard snapshots, LM scratch writes and output formatting on supported builds.
- Size the haplotype library using the largest actual stage, check large workspace dimensions and use wide offsets for haplotype rows, frequencies and per-worker storage. Corrected matcher pointer assumptions for compiler portability.
- Reject duplicate genotype rows for pedigree animals, malformed pedigree records, out-of-range or non-finite error rates and unknown long options. Improve reporting of worker and output failures. Modern logging now prints the actual length of each segment stage.
- Added automatic native CPU detection, checked compiler targets, a portable build setting and per-engine build information. Added or expanded native Intel Xeon, AMD EPYC and Linux Arm profiles. The Apple Silicon installer selects the shared native engine and checks both modes.
- Repeated the nine-dataset Spark comparison using GCC 13.3 and the published v1.5.0 GNU FindHap controls. [Release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.6.0/docs/turbohap_release_notes_201126.md) · [Results and figures](https://github.com/adrian-greenneuron/TurboHap/blob/v1.6.0/docs/turbohap_benchmarks_201126.md)
- Included the updated [v1.6.0 manuscript and supplementary methods](docs/paper/README.md).

## 1.5.0 — 12 November 2026

- **Optional modern console output.** `--stdout=modern` adds UTC date/time stamps,
  elapsed phase/iteration progress, peak live haplotypes before pruning and
  capacity summaries. Legacy STDOUT remains the release default. Neither mode
  changes the legacy result files; shell redirection can save a run log.
- **Lower library memory on qualified native profiles.** Frequency/order metadata
  uses demand-zero allocation so unused capacity need not become resident RAM.
  Active library bounds avoid work on unpublished rows. Both standard and LM
  benefit, independently of whether maxhap exceeds 65,535. This is not automatic
  capacity sizing; maxhap remains a hard per-segment limit.
- **Adaptive LM lookup positions.** Qualified Spark, Granite Rapids and Turin
  paths retain 16-bit candidate positions through 65,535 indexed entries and
  can widen to 32 bits beyond that, within the existing lookup memory budget.
  Width follows the live index size. Standard mode is unaffected by this
  LM-specific lookup; other builds retain their compatible fallback paths.
- **Faster exact population matching.** Reused sampled signatures, fused validity
  checks, vectorized normalization/backsolving and ordered bitmap candidate
  filtering reduce repeated work while retaining candidate and tie order.
- **Faster pedigree work.** Integer base-frequency vectorization, bounded
  single-conflict tests, early rejection and segment-owned progeny work reduce
  processing and synchronization without changing inference decisions.
- **Native x86 implementations.** Qualified Intel Granite Rapids and AMD Turin
  profiles select AVX2 population/byte/integer loops, AVX-512BW pedigree conflict
  checks and BMI2 signature extraction under CPU-feature guards. Other x86
  processors retain their established paths; ARM NEON is not executed on x86.
- **Shared ARM64 final scan.** Exact NEON validation-and-fill in the final
  population scan is enabled on supported ARM64 builds, including Apple Silicon
  and Google Axion. The scalar fallback is retained. This kernel is not M4-only.
- **Metadata and prior-output ordering.** Library export preserves the published
  permutation and interprets unpublished slots consistently, maintaining output
  identity when metadata-based allocation and imported priors are used.
- **Optional M4 Pro profile.** A bounded native Apple Clang/libomp configuration
  is available with `FINDHAP_MAC_COHORT_PROFILE=ON`. It is off by default, uses
  fixed M4-specific compiler settings and no profile-guided optimization.
  Select `--row-schedule=dynamic` explicitly for that configuration. General
  Apple Silicon builds retain their ordinary platform policy.
- **New benchmark suite and documentation.** Nine realistic synthetic cohorts,
  20-thread measurements, updated graphs/tables, a dataset-methods document,
  revised platform installation instructions and reproducible release checks.

The standalone exhaustive input auditor, strict in-run validation, file formats
and automatic CPU-placement interfaces are retained from v1.4.0. The new
benchmarks use different datasets and thread counts from v1.4.0; they are not
a direct version-to-version timing comparison. The historical manuscript and
supplementary downloads remain unchanged.

See the [release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.5.0/docs/turbohap_release_notes_111126.md) and [benchmark report](https://github.com/adrian-greenneuron/TurboHap/blob/v1.5.0/docs/turbohap_benchmarks_111126.md).

## 1.4.0 — 5 November 2026

- A separate exhaustive `turbohap-validate-inputs` auditor checks all ordinary inputs and active prior files, including cross-file references.
- Informative reports provide exact issue counts, bounded location examples, suggested fixes, Markdown/JSON output and an optional complete issue TSV.
- Strict exhaustive genotype/map validation is enabled by default in both inference modes. Explicit warning mode supports diagnosis of safe legacy layout ambiguities.
- `turbohap-build-info` records source, compiler, OpenMP runtime and inference executable identity.
- Fresh ten-thread, five-dataset Spark benchmarks: two runs per mode and all 200 raw output checks passed. The five Fortran observations remain unchanged. See [results and methodology](https://github.com/adrian-greenneuron/TurboHap/blob/v1.4.0/docs/turbohap_benchmarks_051126.md).
- Existing native CPU policies and result-file formats are retained. The manuscript and supplementary material are unchanged.

## 1.3.0 — 1 November 2026

- A unified implementation for Apple Silicon macOS, Linux ARM64 and Intel/AMD
  x86-64. Detailed benchmarking across these systems is ongoing.
- Updated native installation instructions, automatic platform defaults and
  support for an external OpenMP runtime on macOS.
- More compact working storage, improved ordered matching/library processing
  and native instruction selection, with unchanged input and result formats.
- Adaptive row scheduling for requests spanning clearly separated core classes;
  the ordinary static path remains available. User thread counts, affinity and
  explicit OpenMP settings take precedence.
- Updated five-dataset DGX Spark benchmark tables, figures and raw checks;
  each current benchmark has at least 10,000 loci.
- Refreshed TurboHap logo.
  The existing GNU Fortran baseline is reused unchanged. See the
  [results and methodology](https://github.com/adrian-greenneuron/TurboHap/blob/v1.3.0/docs/turbohap_benchmarks_011126.md).
- The bundled v1.0.0 manuscript, supplementary material and historical benchmark
  records remain unchanged.

## 1.2.0 — 30 October 2026

- Faster matching, bounded LM lookup and output formatting, with native CPU
  selection for the qualified paths. Input formats, options and commands remain
  compatible with existing workflows.
- Automatic performance-core selection on DGX Spark when the requested thread
  count fits, with no added worker binding. Explicit affinity and OpenMP settings
  take precedence; `--cpu-policy=inherit` retains the caller's placement.
- Automatic core binding on native Milan, Cascade Lake and qualified Turin
  builds, with explicit OpenMP settings preserved. Detailed x86 benchmarks are
  ongoing.
- More efficient pedigree rematching on Spark and checked output finalisation:
  write, flush and close failures now cause an error rather than a success message.
- Fresh seven-dataset Spark benchmarks: two repeats per mode, all 28 runs and
  280 strict raw output checks pass. Standard is faster and LM uses less peak
  resident memory in every measured dataset. See the
  [results and methodology](https://github.com/adrian-greenneuron/TurboHap/blob/v1.2.0/docs/turbohap_benchmarks_301026.md).
- Refreshed GNU Fortran 13.3 baseline: one expanded-flag run per dataset, ten
  threads, no taskset or added binding. The second replicate is deferred; all
  28 TurboHap observations are unchanged. Sample sizes are explicit in the
  tables and figures.
- Historical Fortran records and the bundled v1.0.0 manuscript and supplementary
  material remain unchanged.

## 1.1.0 — 28 October 2026

- Faster population matching and pedigree processing in standard and LM modes.
- Improved performance on AMD and Intel x86 computers; detailed benchmarks are
  ongoing. Build on the target machine to select its native CPU paths.
- Existing input files, options and executable commands continue to work.
  All seven synthetic datasets passed exact result-file checks in both modes,
  including crossover record order.
- Updated DGX Spark runtime and memory tables, figures and individual
  observations. The original Fortran measurements are retained as a historical
  baseline; see the [benchmark methodology](https://github.com/adrian-greenneuron/TurboHap/blob/v1.1.0/docs/turbohap_benchmarks_281026.md).
- The bundled manuscript and supplementary material continue to describe v1.0.0.

## 1.0.0 — 22 October 2026

Initial public release, providing standard TurboHap and TurboHap LM in one
executable. See the [original benchmarks](https://github.com/adrian-greenneuron/TurboHap/blob/v1.0.0/docs/turbohap_benchmarks_221026.md).
