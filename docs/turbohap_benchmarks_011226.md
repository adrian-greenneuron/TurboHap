# TurboHap v1.8.0 benchmark results

On the 250,000-animal, 20,000-locus dataset, TurboHap ran **326.5× faster** than GNU FindHap. The largest reduction in peak memory against GNU FindHap was **95.1%**. Both TurboHap modes ran twice on each of nine datasets.

![Mean runtime and peak process memory across nine datasets, with ranges across repeats](assets/turbohap_benchmarks_011226.png)

### Runtime

| Genotyped animals × loci | GNU FindHap | TurboHap | Speedup | TurboHap LM | Speedup |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 3m 58s | 1.96 s | 121.5× | 2.60 s | 91.2× |
| 10,000 × 80,000 | 7m 38s | 6.02 s | 76.0× | 9.88 s | 46.3× |
| 25,000 × 20,000 | 12m 44s | 4.95 s | 154.2× | 6.26 s | 122.0× |
| 25,000 × 80,000 | 21m 50s | 15.04 s | 87.1× | 22.51 s | 58.2× |
| 100,000 × 20,000 | 1h 49m 02s | 24.75 s | 264.3× | 29.45 s | 222.2× |
| 100,000 × 80,000 | 2h 3m 02s | 1m 03s | 117.8× | 1m 29s | 82.9× |
| 250,000 × 20,000 | 7h 58m 46s | 1m 28s | 326.5× | 1m 31s | 316.4× |
| 250,000 × 80,000 | 7h 8m 23s | 2m 47s | 153.5× | 3m 52s | 110.7× |
| 1,000,000 × 80,000 | Not run | 16m 28s | — | 21m 13s | — |

### Peak memory

Peak process RSS is given in GiB. Reductions are relative to GNU FindHap.

| Genotyped animals × loci | GNU FindHap | TurboHap | Reduction | TurboHap LM | Reduction |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 2.213 | 0.287 | 87.0% | 0.198 | 91.1% |
| 10,000 × 80,000 | 8.578 | 0.765 | 91.1% | 0.423 | 95.1% |
| 25,000 × 20,000 | 2.385 | 0.585 | 75.5% | 0.364 | 84.8% |
| 25,000 × 80,000 | 9.243 | 1.645 | 82.2% | 0.793 | 91.4% |
| 100,000 × 20,000 | 3.669 | 2.013 | 45.1% | 1.194 | 67.5% |
| 100,000 × 80,000 | 12.591 | 5.762 | 54.2% | 2.339 | 81.4% |
| 250,000 × 20,000 | 8.325 | 5.102 | 38.7% | 3.088 | 62.9% |
| 250,000 × 80,000 | 20.893 | 13.567 | 35.1% | 5.070 | 75.7% |
| 1,000,000 × 80,000 | Not run | 65.906 | — | 26.905 | — |

## Speedup and memory saved relative to GNU FindHap

![Runtime speedup over GNU FindHap](assets/turbohap_benchmarks_011226_speedup.png)

![Peak memory saved relative to GNU FindHap](assets/turbohap_benchmarks_011226_memory.png)

## Datasets and settings

The inputs are the same nine simulated dairy-cattle datasets used for v1.5.0 through v1.7.0. They include incomplete pedigrees, uneven marker spacing, overlapping SNP panels, missing calls and genotyping errors. [Dataset methods](SYNTHETIC_DATASETS.md) · [Archived inputs on Zenodo](https://doi.org/10.5281/zenodo.24144449)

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

The DGX Spark has an NVIDIA GB10 CPU with ten Cortex-X925 cores and ten Cortex-A725 cores, 128 GB of unified memory and internal NVMe storage. The runs used CPU execution, Clang 20.1.2 with LLVM OpenMP for TurboHap and GNU Fortran 15.3.0 for FindHap. The compiler flags are recorded in the JSON.

TurboHap ran in fresh working directories, with automatic CPU placement, modern console logging and 20 OpenMP threads. Within each mode, v1.7.0 and v1.8.0 ran in opposite orders in the two repeats. GNU time measured through process exit, including input, calculation, buffered output and LM scratch I/O. The final disk flush and file checks ran after the timer stopped. One GiB is 1,048,576 KiB.

For the comparison using Clang, a pair was replaced if host swap reads and writes together reached 256 MiB during either run. The tables use the replacement pair for 1,000,000 × 80,000 Standard (repeat 2). The JSON lists the excluded observations separately. As in v1.7.0, the benchmark requested eviction of the genotype file from cache before each million-animal Standard run to reduce memory pressure. The other TurboHap runs used warmed inputs.

Tables report arithmetic means. Whiskers show the range of the observed technical repeats. The GNU Fortran 15.3.0 FindHap controls have two runs per dataset through 100,000 animals and one for each 250,000-animal dataset. The million-animal workload has TurboHap measurements only.

## Output verification

All 360 files from the 36 accepted TurboHap runs matched the trusted references in raw size and SHA-256. The 14 GNU FindHap runs on eight datasets had 126 exact file matches. Each of the other 14 files was `cross.overs`. Its header and complete collection of records, including duplicates, matched after allowing for record order. [Output compatibility](COMPATIBILITY.md)

[Individual measurements (CSV)](turbohap_benchmarks_011226.csv) · [Settings, previous measurements and file checks (JSON)](turbohap_benchmarks_011226.json) · [Comparison with v1.7.0](turbohap_release_comparison_011226.md) · [Performance across nine releases](turbohap_release_history_011226.md)
