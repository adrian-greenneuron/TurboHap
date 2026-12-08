# TurboHap v1.9.0 benchmark results

On the 250,000-animal, 20,000-locus dataset, TurboHap ran **367.9× faster** than GNU FindHap. The largest reduction in peak memory against GNU FindHap was **95.1%**. Both TurboHap modes ran twice on each of nine datasets.

![Mean runtime and peak process memory across nine datasets, with ranges across repeats](assets/turbohap_benchmarks_051226.png)

### Runtime

| Genotyped animals × loci | GNU FindHap | TurboHap | Speedup | TurboHap LM | Speedup |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 3m 58s | 1.70 s | 139.7× | 2.19 s | 108.4× |
| 10,000 × 80,000 | 7m 38s | 5.13 s | 89.2× | 8.73 s | 52.4× |
| 25,000 × 20,000 | 12m 44s | 4.23 s | 180.3× | 5.34 s | 143.0× |
| 25,000 × 80,000 | 21m 50s | 12.71 s | 103.1× | 19.97 s | 65.6× |
| 100,000 × 20,000 | 1h 49m 02s | 22.02 s | 297.2× | 26.25 s | 249.2× |
| 100,000 × 80,000 | 2h 3m 02s | 54.25 s | 136.1× | 1m 19s | 93.0× |
| 250,000 × 20,000 | 7h 58m 46s | 1m 18s | 367.9× | 1m 23s | 345.4× |
| 250,000 × 80,000 | 7h 8m 23s | 2m 28s | 174.0× | 3m 31s | 122.1× |
| 1,000,000 × 80,000 | Not run | 14m 54s | — | 18m 40s | — |

### Peak memory

Peak process RSS is given in GiB. Reductions are relative to GNU FindHap.

| Genotyped animals × loci | GNU FindHap | TurboHap | Reduction | TurboHap LM | Reduction |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 2.213 | 0.287 | 87.0% | 0.198 | 91.1% |
| 10,000 × 80,000 | 8.578 | 0.765 | 91.1% | 0.424 | 95.1% |
| 25,000 × 20,000 | 2.385 | 0.584 | 75.5% | 0.364 | 84.8% |
| 25,000 × 80,000 | 9.243 | 1.645 | 82.2% | 0.793 | 91.4% |
| 100,000 × 20,000 | 3.669 | 2.031 | 44.6% | 1.195 | 67.4% |
| 100,000 × 80,000 | 12.591 | 5.763 | 54.2% | 2.339 | 81.4% |
| 250,000 × 20,000 | 8.325 | 5.100 | 38.7% | 2.860 | 65.6% |
| 250,000 × 80,000 | 20.893 | 13.569 | 35.1% | 5.070 | 75.7% |
| 1,000,000 × 80,000 | Not run | 65.906 | — | 21.931 | — |

## Speedup and memory saved relative to GNU FindHap

![Runtime speedup over GNU FindHap](assets/turbohap_benchmarks_051226_speedup.png)

![Peak memory saved relative to GNU FindHap](assets/turbohap_benchmarks_051226_memory.png)

## Datasets and settings

The inputs are the same nine simulated dairy-cattle datasets used for v1.5.0 through v1.8.0. They include incomplete pedigrees, uneven marker spacing, overlapping SNP panels, missing calls and genotyping errors. [Dataset methods](SYNTHETIC_DATASETS.md) · [Archived inputs on Zenodo](https://doi.org/10.5281/zenodo.24144449)

| Genotyped animals × loci | maxhap | Peak live haplotypes | Standard + LM repeats | GNU repeats |
| --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 50,000 | 7,204 | 2 + 2 | 2 |
| 10,000 × 80,000 | 50,000 | 4,170 | 2 + 2 | 2 |
| 25,000 × 20,000 | 50,000 | 15,458 | 2 + 2 | 2 |
| 25,000 × 80,000 | 50,000 | 7,899 | 2 + 2 | 2 |
| 100,000 × 20,000 | 60,000 | 55,564 | 2 + 2 | 2 |
| 100,000 × 80,000 | 50,000 | 26,039 | 2 + 2 | 2 |
| 250,000 × 20,000 | 130,000 | 120,124 | 2 + 2 | 1 |
| 250,000 × 80,000 | 60,000 | 52,936 | 2 + 2 | 1 |
| 1,000,000 × 80,000 | 170,000 | 167,248 | 2 + 2 | Not run |

All runs used 20 CPU threads. The inputs specify four iterations, three segment-length stages, maximum and minimum lengths of 100 and 50 loci, `errate=0.004`, `XChrom=0` and all ten result files. The runs used the default genome-wide analysis. The table distinguishes the configured per-segment capacity (`maxhap`) from the largest number of live haplotypes before pruning.

## Timing and memory

The DGX Spark has an NVIDIA GB10 CPU with ten Cortex-X925 cores and ten Cortex-A725 cores, 128 GB of unified memory and internal NVMe storage. The runs used CPU execution, Clang 22.1.8 with LLVM OpenMP for TurboHap and GNU Fortran 15.3.0 for FindHap. The compiler flags are recorded in the JSON.

TurboHap ran in fresh working directories, with automatic CPU placement, modern console logging and 20 OpenMP threads. The published v1.8.0 comparison runs were measured in a separate session. GNU time measured through process exit, including input, calculation, buffered output and LM scratch I/O. The final disk flush and file checks ran after the timer stopped. One GiB is 1,048,576 KiB.

A run was repeated if host swap reads and writes together reached 256 MiB through the final disk flush. All 36 timings met the swap criterion on their first attempt. As in v1.8.0, the benchmark requested eviction of the genotype file from cache before each million-animal Standard run to reduce memory pressure. The other TurboHap runs used warmed inputs.

Tables report arithmetic means. Whiskers show the range of the observed technical repeats. The GNU Fortran 15.3.0 FindHap controls have two runs per dataset through 100,000 animals and one for each 250,000-animal dataset. The million-animal workload has TurboHap measurements only.

## Output verification

All 360 files from the 36 accepted TurboHap runs matched the trusted references in raw size and SHA-256. The 14 GNU FindHap runs on eight datasets had 126 exact file matches. Each of the other 14 files was `cross.overs`. Its header and complete collection of records, including duplicates, matched after allowing for record order. [Output compatibility](COMPATIBILITY.md)

[Individual measurements (CSV)](turbohap_benchmarks_051226.csv) · [Settings, previous measurements and file checks (JSON)](turbohap_benchmarks_051226.json) · [Comparison with v1.8.0](turbohap_release_comparison_051226.md) · [Performance across ten releases](turbohap_release_history_051226.md)

## Selection of repeat runs

The v1.9.0 results use a fresh Spark benchmark batch. Seven workload and mode combinations were retested because the initial mean runtime exceeded the earlier Clang 20.1.2 mean or was more than 1% above the previous Clang 22.1.8 mean. For those combinations, the tables use both runs from the new pair. The original and replacement measurements are recorded in the benchmark JSON.
