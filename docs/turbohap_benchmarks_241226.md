# TurboHap v1.10.0 benchmark results

On the 250,000-animal, 20,000-locus dataset, TurboHap ran **447.6× faster** than GNU FindHap. The largest reduction in peak memory against GNU FindHap was **95.0%**. Both TurboHap modes have two accepted runs on each of nine datasets.

![Mean runtime and peak process memory across nine datasets, with ranges across repeats](assets/turbohap_benchmarks_241226.png)

### Runtime

| Genotyped animals × loci | GNU FindHap | TurboHap | Speedup | TurboHap LM | Speedup |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 3m 58s | 1.42 s | 167.3× | 1.92 s | 123.4× |
| 10,000 × 80,000 | 7m 38s | 4.71 s | 97.1× | 8.06 s | 56.8× |
| 25,000 × 20,000 | 12m 44s | 3.80 s | 200.7× | 4.74 s | 161.1× |
| 25,000 × 80,000 | 21m 50s | 11.41 s | 114.8× | 18.55 s | 70.6× |
| 100,000 × 20,000 | 1h 49m 02s | 18.16 s | 360.2× | 21.72 s | 301.2× |
| 100,000 × 80,000 | 2h 3m 02s | 48.23 s | 153.1× | 1m 12s | 102.3× |
| 250,000 × 20,000 | 7h 58m 46s | 1m 04s | 447.6× | 1m 05s | 442.5× |
| 250,000 × 80,000 | 7h 8m 23s | 2m 09s | 199.6× | 3m 15s | 132.1× |
| 1,000,000 × 80,000 | Not run | 13m 10s | — | 16m 16s | — |

### Peak memory

Peak process RSS is given in GiB. Reductions are relative to GNU FindHap.

| Genotyped animals × loci | GNU FindHap | TurboHap | Reduction | TurboHap LM | Reduction |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 2.213 | 0.291 | 86.8% | 0.201 | 90.9% |
| 10,000 × 80,000 | 8.578 | 0.768 | 91.0% | 0.427 | 95.0% |
| 25,000 × 20,000 | 2.385 | 0.591 | 75.2% | 0.372 | 84.4% |
| 25,000 × 80,000 | 9.243 | 1.651 | 82.1% | 0.797 | 91.4% |
| 100,000 × 20,000 | 3.669 | 2.054 | 44.0% | 1.223 | 66.7% |
| 100,000 × 80,000 | 12.591 | 5.778 | 54.1% | 2.353 | 81.3% |
| 250,000 × 20,000 | 8.325 | 5.139 | 38.3% | 2.865 | 65.6% |
| 250,000 × 80,000 | 20.893 | 13.597 | 34.9% | 5.100 | 75.6% |
| 1,000,000 × 80,000 | Not run | 65.952 | — | 22.038 | — |

## Speedup and memory saved relative to GNU FindHap

![Runtime speedup over GNU FindHap](assets/turbohap_benchmarks_241226_speedup.png)

![Peak memory saved relative to GNU FindHap](assets/turbohap_benchmarks_241226_memory.png)

## Datasets and settings

The inputs are the same nine simulated dairy-cattle datasets used for v1.5.0 through v1.9.0. They include incomplete pedigrees, uneven marker spacing, overlapping SNP panels, missing calls and genotyping errors. [Dataset methods](SYNTHETIC_DATASETS.md) · [Archived inputs on Zenodo](https://doi.org/10.5281/zenodo.24144449)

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

TurboHap ran in fresh working directories, with automatic CPU placement, modern console logging and 20 OpenMP threads. The published v1.9.0 comparison runs were measured in a separate session. GNU time measured through process exit, including input, calculation, buffered output and LM scratch I/O. The final disk flush and file checks ran after the timer stopped. One GiB is 1,048,576 KiB.

A run was repeated if host swap reads and writes together reached 256 MiB through the final disk flush. One million-animal Standard run exceeded this limit and was repeated. As in v1.9.0, the benchmark requested eviction of the genotype file from cache before each from-scratch million-animal Standard run to reduce memory pressure. The other TurboHap runs used warmed inputs.

Tables report arithmetic means. Whiskers show the range of the observed technical repeats. The GNU Fortran 15.3.0 FindHap controls have two runs per dataset through 100,000 animals and one for each 250,000-animal dataset. The million-animal workload has TurboHap measurements only.

## Output verification

All 360 files from the 36 accepted TurboHap runs matched the trusted references in raw size and SHA-256. The 14 GNU FindHap runs on eight datasets had 126 exact file matches. Each of the other 14 files was `cross.overs`. Its header and complete collection of records, including duplicates, matched after allowing for record order. [Output compatibility](COMPATIBILITY.md)

[Individual measurements (CSV)](turbohap_benchmarks_241226.csv) · [Settings, previous measurements and file checks (JSON)](turbohap_benchmarks_241226.json) · [Comparison with v1.9.0](turbohap_release_comparison_241226.md) · [Performance across eleven releases](turbohap_release_history_241226.md)

## Selection of repeat runs

For each dataset and mode we used the first two runs that passed the swap and output checks. The exception was the [950,000 + 50,000 prior update](turbohap_prior_benchmarks_241226.md#how-the-benchmarks-were-run), where we used the first two qualifying runs per mode after rebooting the Spark. The [JSON](turbohap_benchmarks_241226.json) retains both sets of measurements. Earlier releases and GNU FindHap retain their published measurements.
