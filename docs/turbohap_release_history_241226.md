# TurboHap performance from v1.0.0 to v1.10.0

Across eight matched datasets, Standard ran **9.51× faster** than v1.0.0 with a **64.3% reduction in peak memory**. LM ran **8.66× faster** with a **76.8% reduction in peak memory**.

![Four heatmaps of runtime speedup and peak memory saved across eleven releases, separately in Standard and LM](assets/turbohap_release_history_241226.png)

Each row follows one dataset. Each mode uses its own v1.0.0 result as the baseline. A speedup of 2× means the analysis finished in half the time.

## Changes in v1.10.0

| Compared with | Mode | Speedup | Peak memory saved |
| --- | --- | --- | --- |
| v1.9.0 | Standard | 1.15× | −0.7% |
| v1.9.0 | LM | 1.14× | −1.1% |
| v1.0.0 | Standard | 9.51× | +64.3% |
| v1.0.0 | LM | 8.66× | +76.8% |

Each of the eight datasets contributes equally. The summary uses geometric means of ratios between releases. The five most recent releases use the mean of two technical repeats per mode. For v1.0.0 through v1.5.0 the published historical study timed each mode once on each of the eight datasets. All used 20 threads on the DGX Spark. Releases through v1.7.0 used GCC 13.3.0. v1.8.0 used Clang 20.1.2 and v1.9.0 and v1.10.0 used Clang 22.1.8.

These eight workloads include 10,000 to 250,000 animals at 20,000 and 80,000 loci. The separate nine-dataset release comparison also includes one million animals.

The original six-release study recorded 958 byte-for-byte matches in 960 comparisons. On 25,000 × 80,000, two values in the v1.0.0 `hap.filled` file differed by 0.0001 in both modes. All 320 v1.10.0 files on the eight common workloads matched their references.

[Historical measurements (CSV)](turbohap_historical_benchmarks_111126.csv) · [Individual measurements (CSV)](turbohap_benchmarks_241226.csv) · [Settings, previous measurements and file checks (JSON)](turbohap_benchmarks_241226.json) · [Comparison with v1.9.0](turbohap_release_comparison_241226.md) · [Original six-release study](https://github.com/adrian-greenneuron/TurboHap/blob/v1.5.0/docs/turbohap_release_comparison_111126.md)
