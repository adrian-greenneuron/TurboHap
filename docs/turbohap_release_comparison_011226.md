# TurboHap v1.8.0 compared with v1.7.0

![Elapsed time and peak memory saved in Standard and LM for all nine datasets](assets/turbohap_release_comparison_011226.png)

Across the nine Spark benchmarks, v1.8.0 reduced runtime by **14.9% in Standard** and **9.4% in LM** compared with the published v1.7.0 results, giving each dataset equal weight. Peak memory fell by **13.8%** and **30.8%**, respectively. The v1.7.0 benchmarks used GCC 13.3.0 and the v1.8.0 benchmarks used Clang 20.1.2.

All 18 dataset–mode combinations finished sooner.

Each row compares the mean of two runs per release, using the same mode, input files, settings and 20 CPU threads on the same DGX Spark. The figure and table use the same sign convention. Positive percentages mean less time or memory than v1.7.0. A negative value means v1.8.0 used more.

| Genotyped animals × loci | Mode | v1.7.0 time (s) | v1.8.0 time (s) | Time saved | v1.7.0 peak (GiB) | v1.8.0 peak (GiB) | Memory saved |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | Standard | 2.38 | 1.96 | +17.7% | 0.340 | 0.287 | +15.63% |
| 10,000 × 20,000 | LM | 2.90 | 2.60 | +10.2% | 0.262 | 0.198 | +24.56% |
| 10,000 × 80,000 | Standard | 7.47 | 6.02 | +19.4% | 0.875 | 0.765 | +12.50% |
| 10,000 × 80,000 | LM | 10.48 | 9.88 | +5.8% | 0.577 | 0.423 | +26.61% |
| 25,000 × 20,000 | Standard | 5.96 | 4.95 | +17.0% | 0.724 | 0.585 | +19.26% |
| 25,000 × 20,000 | LM | 7.00 | 6.26 | +10.5% | 0.530 | 0.364 | +31.33% |
| 25,000 × 80,000 | Standard | 17.89 | 15.04 | +16.0% | 1.877 | 1.645 | +12.36% |
| 25,000 × 80,000 | LM | 24.89 | 22.51 | +9.6% | 1.153 | 0.793 | +31.26% |
| 100,000 × 20,000 | Standard | 28.61 | 24.75 | +13.5% | 2.547 | 2.013 | +20.99% |
| 100,000 × 20,000 | LM | 32.92 | 29.45 | +10.6% | 1.792 | 1.194 | +33.38% |
| 100,000 × 80,000 | Standard | 75.41 | 62.69 | +16.9% | 6.443 | 5.762 | +10.57% |
| 100,000 × 80,000 | LM | 98.34 | 89.09 | +9.4% | 3.509 | 2.339 | +33.35% |
| 250,000 × 20,000 | Standard | 94.90 | 87.97 | +7.3% | 6.205 | 5.102 | +17.77% |
| 250,000 × 20,000 | LM | 101.07 | 90.80 | +10.2% | 4.631 | 3.088 | +33.31% |
| 250,000 × 80,000 | Standard | 199.05 | 167.46 | +15.9% | 14.887 | 13.567 | +8.87% |
| 250,000 × 80,000 | LM | 259.71 | 232.26 | +10.6% | 7.482 | 5.070 | +32.24% |
| 1,000,000 × 80,000 | Standard | 1,092.97 | 988.50 | +9.6% | 69.386 | 65.906 | +5.02% |
| 1,000,000 × 80,000 | LM | 1,376.93 | 1,273.35 | +7.5% | 38.889 | 26.905 | +30.82% |

The across-dataset summary takes the geometric mean of the nine v1.8.0/v1.7.0 ratios before converting to a percentage. The published releases were measured in separate sessions.

## Comparing both versions with Clang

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

[Individual measurements (CSV)](turbohap_benchmarks_011226.csv) · [Settings, previous measurements and file checks (JSON)](turbohap_benchmarks_011226.json) · [Published v1.7.0 results](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_benchmarks_221126.md) · [Performance across nine releases](turbohap_release_history_011226.md)
