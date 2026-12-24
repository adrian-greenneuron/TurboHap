# TurboHap v1.10.0 compared with v1.9.0

![Elapsed time and peak memory saved in Standard and LM for all nine datasets](assets/turbohap_release_comparison_241226.png)

Across the nine Spark benchmarks, v1.10.0 reduced runtime by **12.9% in Standard** and **12.0% in LM** compared with the published v1.9.0 results, giving each dataset equal weight. Peak memory rose by **0.6% in Standard** and **1.0% in LM**. Both releases used Clang 22.1.8. The v1.9.1 release used the published v1.9.0 results.

All 18 dataset–mode combinations finished sooner.

Each row compares the mean of two runs per release, using the same mode, input files, settings and 20 CPU threads on the same DGX Spark. The figure and table use the same sign convention. Positive percentages mean less time or memory than v1.9.0. A negative value means v1.10.0 used more.

| Genotyped animals × loci | Mode | v1.9.0 time (s) | v1.10.0 time (s) | Time saved | v1.9.0 peak (GiB) | v1.10.0 peak (GiB) | Memory saved |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | Standard | 1.70 | 1.42 | +16.5% | 0.287 | 0.291 | −1.34% |
| 10,000 × 20,000 | LM | 2.19 | 1.92 | +12.1% | 0.198 | 0.201 | −1.69% |
| 10,000 × 80,000 | Standard | 5.13 | 4.71 | +8.2% | 0.765 | 0.768 | −0.33% |
| 10,000 × 80,000 | LM | 8.73 | 8.06 | +7.7% | 0.424 | 0.427 | −0.62% |
| 25,000 × 20,000 | Standard | 4.23 | 3.80 | +10.2% | 0.584 | 0.591 | −1.16% |
| 25,000 × 20,000 | LM | 5.34 | 4.74 | +11.2% | 0.364 | 0.372 | −2.41% |
| 25,000 × 80,000 | Standard | 12.71 | 11.41 | +10.2% | 1.645 | 1.651 | −0.34% |
| 25,000 × 80,000 | LM | 19.97 | 18.55 | +7.1% | 0.793 | 0.797 | −0.53% |
| 100,000 × 20,000 | Standard | 22.02 | 18.16 | +17.5% | 2.031 | 2.054 | −1.15% |
| 100,000 × 20,000 | LM | 26.25 | 21.72 | +17.3% | 1.195 | 1.223 | −2.27% |
| 100,000 × 80,000 | Standard | 54.25 | 48.23 | +11.1% | 5.763 | 5.778 | −0.26% |
| 100,000 × 80,000 | LM | 79.36 | 72.16 | +9.1% | 2.339 | 2.353 | −0.62% |
| 250,000 × 20,000 | Standard | 78.07 | 64.17 | +17.8% | 5.100 | 5.139 | −0.76% |
| 250,000 × 20,000 | LM | 83.17 | 64.91 | +22.0% | 2.860 | 2.865 | −0.20% |
| 250,000 × 80,000 | Standard | 147.75 | 128.75 | +12.9% | 13.569 | 13.597 | −0.20% |
| 250,000 × 80,000 | LM | 210.56 | 194.57 | +7.6% | 5.070 | 5.100 | −0.59% |
| 1,000,000 × 80,000 | Standard | 893.77 | 790.01 | +11.6% | 65.906 | 65.952 | −0.07% |
| 1,000,000 × 80,000 | LM | 1,120.33 | 976.19 | +12.9% | 21.931 | 22.038 | −0.49% |

The across-dataset summary takes the geometric mean of the nine v1.10.0/v1.9.0 ratios before converting to a percentage. The two releases were measured in separate sessions.

[How the v1.10.0 runs were selected](turbohap_benchmarks_241226.md#selection-of-repeat-runs)

## Historical v1.8.0 → v1.9.0 comparison

![Elapsed time and peak memory saved in Standard and LM for all nine datasets](assets/turbohap_release_comparison_051226.png)

Across the nine Spark benchmarks, v1.9.0 reduced runtime by **12.8% in Standard** and **11.7% in LM** compared with the published v1.8.0 results, giving each dataset equal weight. Peak memory changed by less than **0.1% in Standard** and fell by **3.0% in LM**. v1.8.0 used Clang 20.1.2 and v1.9.0 used Clang 22.1.8.

All 18 dataset–mode combinations finished sooner.

Each row compares the mean of two runs per release, using the same mode, input files, settings and 20 CPU threads on the same DGX Spark. The figure and table use the same sign convention. Positive percentages mean less time or memory than v1.8.0. A negative value means v1.9.0 used more.

| Genotyped animals × loci | Mode | v1.8.0 time (s) | v1.9.0 time (s) | Time saved | v1.8.0 peak (GiB) | v1.9.0 peak (GiB) | Memory saved |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | Standard | 1.96 | 1.70 | +13.0% | 0.287 | 0.287 | 0.00% |
| 10,000 × 20,000 | LM | 2.60 | 2.19 | +15.9% | 0.198 | 0.198 | −0.08% |
| 10,000 × 80,000 | Standard | 6.02 | 5.13 | +14.8% | 0.765 | 0.765 | −0.02% |
| 10,000 × 80,000 | LM | 9.88 | 8.73 | +11.6% | 0.423 | 0.424 | −0.19% |
| 25,000 × 20,000 | Standard | 4.95 | 4.23 | +14.4% | 0.585 | 0.584 | +0.08% |
| 25,000 × 20,000 | LM | 6.26 | 5.34 | +14.7% | 0.364 | 0.364 | +0.05% |
| 25,000 × 80,000 | Standard | 15.04 | 12.71 | +15.5% | 1.645 | 1.645 | +0.01% |
| 25,000 × 80,000 | LM | 22.51 | 19.97 | +11.3% | 0.793 | 0.793 | −0.09% |
| 100,000 × 20,000 | Standard | 24.75 | 22.02 | +11.1% | 2.013 | 2.031 | −0.92% |
| 100,000 × 20,000 | LM | 29.45 | 26.25 | +10.8% | 1.194 | 1.195 | −0.16% |
| 100,000 × 80,000 | Standard | 62.69 | 54.25 | +13.5% | 5.762 | 5.763 | −0.01% |
| 100,000 × 80,000 | LM | 89.09 | 79.36 | +10.9% | 2.339 | 2.339 | +0.01% |
| 250,000 × 20,000 | Standard | 87.97 | 78.07 | +11.3% | 5.102 | 5.100 | +0.04% |
| 250,000 × 20,000 | LM | 90.80 | 83.17 | +8.4% | 3.088 | 2.860 | +7.39% |
| 250,000 × 80,000 | Standard | 167.46 | 147.75 | +11.8% | 13.567 | 13.569 | −0.02% |
| 250,000 × 80,000 | LM | 232.26 | 210.56 | +9.3% | 5.070 | 5.070 | −0.01% |
| 1,000,000 × 80,000 | Standard | 988.50 | 893.77 | +9.6% | 65.906 | 65.906 | 0.00% |
| 1,000,000 × 80,000 | LM | 1,273.35 | 1,120.33 | +12.0% | 26.905 | 21.931 | +18.49% |

The across-dataset summary takes the geometric mean of the nine v1.9.0/v1.8.0 ratios before converting to a percentage. The two releases were measured in separate sessions.

## Historical v1.7.0 → v1.8.0 comparison

The figure shows the published runs with GCC 13.3.0 for v1.7.0 and Clang 20.1.2 for v1.8.0. The table below compares both versions with Clang.

![Published v1.7.0 to v1.8.0 runtime and peak memory comparison](assets/turbohap_release_comparison_011226.png)

Using Clang 20.1.2 for both versions on the same nine datasets, runtime fell by **11.9% in Standard** and **9.7% in LM**. Peak memory fell by **13.7%** and **30.7%**, respectively. Within each mode, the run order was reversed for the second pair.

| Genotyped animals × loci | Mode | v1.7.0 time (s) | v1.8.0 time (s) | Time saved | v1.7.0 peak (GiB) | v1.8.0 peak (GiB) | Memory saved |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | Standard | 2.38 | 1.96 | +17.7% | 0.342 | 0.287 | +16.03% |
| 10,000 × 20,000 | LM | 3.17 | 2.60 | +17.8% | 0.263 | 0.198 | +24.73% |
| 10,000 × 80,000 | Standard | 7.03 | 6.02 | +14.4% | 0.877 | 0.765 | +12.72% |
| 10,000 × 80,000 | LM | 10.93 | 9.88 | +9.6% | 0.578 | 0.423 | +26.80% |
| 25,000 × 20,000 | Standard | 6.02 | 4.95 | +17.7% | 0.712 | 0.585 | +17.88% |
| 25,000 × 20,000 | LM | 7.19 | 6.26 | +12.9% | 0.521 | 0.364 | +30.24% |
| 25,000 × 80,000 | Standard | 17.27 | 15.04 | +12.9% | 1.879 | 1.645 | +12.45% |
| 25,000 × 80,000 | LM | 24.69 | 22.51 | +8.8% | 1.154 | 0.793 | +31.32% |
| 100,000 × 20,000 | Standard | 27.95 | 24.75 | +11.4% | 2.541 | 2.013 | +20.80% |
| 100,000 × 20,000 | LM | 32.76 | 29.45 | +10.1% | 1.783 | 1.194 | +33.07% |
| 100,000 × 80,000 | Standard | 70.48 | 62.69 | +11.1% | 6.441 | 5.762 | +10.54% |
| 100,000 × 80,000 | LM | 96.84 | 89.09 | +8.0% | 3.508 | 2.339 | +33.32% |
| 250,000 × 20,000 | Standard | 93.28 | 87.97 | +5.7% | 6.206 | 5.102 | +17.79% |
| 250,000 × 20,000 | LM | 98.59 | 90.80 | +7.9% | 4.634 | 3.088 | +33.36% |
| 250,000 × 80,000 | Standard | 184.29 | 167.46 | +9.1% | 14.875 | 13.567 | +8.80% |
| 250,000 × 80,000 | LM | 248.91 | 232.26 | +6.7% | 7.476 | 5.070 | +32.18% |
| 1,000,000 × 80,000 | Standard | 1,050.16 | 988.50 | +5.9% | 69.390 | 65.906 | +5.02% |
| 1,000,000 × 80,000 | LM | 1,333.99 | 1,273.35 | +4.5% | 38.862 | 26.905 | +30.77% |

[Individual measurements (CSV)](turbohap_benchmarks_241226.csv) · [Settings, previous measurements and file checks (JSON)](turbohap_benchmarks_241226.json) · [Published v1.9.0 results](turbohap_benchmarks_051226.md) · [Published v1.8.0 results](https://github.com/adrian-greenneuron/TurboHap/blob/v1.8.0/docs/turbohap_benchmarks_011226.md) · [Historical v1.7.0 to v1.8.0 comparison](https://github.com/adrian-greenneuron/TurboHap/blob/v1.8.0/docs/turbohap_release_comparison_011226.md) · [Performance across eleven releases](turbohap_release_history_241226.md)
