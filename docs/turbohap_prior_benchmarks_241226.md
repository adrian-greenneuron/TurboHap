# TurboHap v1.10.0 benchmarks with prior haplotypes

When a previous analysis has already built a haplotype reference, TurboHap can reuse it to impute a new batch of animals. On the 80,000-locus benchmark with **987,500 reference animals and 12,500 new animals**, TurboHap v1.10.0 completed the update in **69 seconds in Standard** and **70 seconds in LM**, compared with **34 min 30 s** for GNU FindHap v3. Compared with v1.9.0, runtime fell by **2.0% in Standard** and **4.9% in LM**. Peak memory fell from **30.64 to 30.63 GiB** in Standard and from **23.99 to 23.89 GiB** in LM.

Values are means of two accepted repeats at 20 threads on the DGX Spark. Both TurboHap modes use the same FindHap baseline for each workload. Bold marks the lowest measured runtime or peak memory for each workload.

## Runtime

![Update elapsed time for FindHap and three TurboHap versions, in Standard and low-memory mode](assets/turbohap_prior_benchmarks_241226_runtime.png)

The first four workloads submit only the new animals. The fifth workload also resubmits the historical genotypes. That workload reads and processes all 250,000 genotype rows and writes results for the full submitted cohort.

Wall time is in seconds. Speedup is FindHap runtime divided by TurboHap runtime.

| Reference + new animals | Loci | TurboHap mode | GNU FindHap | TurboHap v1.0.0 | Speedup | TurboHap v1.9.0 | Speedup | TurboHap v1.10.0 | Speedup |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 237,500 + 12,500 | 20,000 | Standard | 493.07 | 79.20 | 6.2× | 8.66 | 56.9× | **8.62** | 57.2× |
| 237,500 + 12,500 | 20,000 | LM | 493.07 | 85.29 | 5.8× | 9.34 | 52.8× | 8.98 | 54.9× |
| 237,500 + 12,500 | 80,000 | Standard | 811.94 | 183.13 | 4.4× | **19.11** | 42.5× | 19.53 | 41.6× |
| 237,500 + 12,500 | 80,000 | LM | 811.94 | 193.72 | 4.2× | 20.36 | 39.9× | 19.57 | 41.5× |
| 987,500 + 12,500 | 80,000 | Standard | 2,070.47 | 716.03 | 2.9× | 70.38 | 29.4× | **68.98** | 30.0× |
| 987,500 + 12,500 | 80,000 | LM | 2,070.47 | 695.43 | 3.0× | 73.75 | 28.1× | 70.13 | 29.5× |
| 950,000 + 50,000 | 80,000 | Standard | 3,309.41 | 723.13 | 4.6× | 78.76 | 42.0× | **78.54** | 42.1× |
| 950,000 + 50,000 | 80,000 | LM | 3,309.41 | 799.20 | 4.1× | 91.56 | 36.1× | 91.44 | 36.2× |
| 237,500 + 12,500 · resubmit all | 80,000 | Standard | 6,221.67 | 366.50 | 17.0× | 70.54 | 88.2× | **65.71** | 94.7× |
| 237,500 + 12,500 · resubmit all | 80,000 | LM | 6,221.67 | 529.69 | 11.7× | 129.40 | 48.1× | 118.12 | 52.7× |

## Peak memory

![Peak process memory for the five update workloads in Standard and low-memory mode](assets/turbohap_prior_benchmarks_241226_memory.png)

In both figures, large symbols show the means and horizontal marks span the two observations.

Peak process RSS is in GiB. Reductions are relative to FindHap. A negative reduction means TurboHap used more memory.

| Reference + new animals | Loci | TurboHap mode | GNU FindHap | TurboHap v1.0.0 | Reduction | TurboHap v1.9.0 | Reduction | TurboHap v1.10.0 | Reduction |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 237,500 + 12,500 | 20,000 | Standard | 8.326 | 6.904 | 17.1% | 2.789 | 66.5% | 2.799 | 66.4% |
| 237,500 + 12,500 | 20,000 | LM | 8.326 | 6.800 | 18.3% | 2.300 | 72.4% | **2.229** | 73.2% |
| 237,500 + 12,500 | 80,000 | Standard | 20.893 | 13.375 | 36.0% | 5.234 | 74.9% | 5.233 | 75.0% |
| 237,500 + 12,500 | 80,000 | LM | 20.893 | 12.930 | 38.1% | 5.006 | 76.0% | **4.972** | 76.2% |
| 987,500 + 12,500 | 80,000 | Standard | 72.179 | 61.571 | 14.7% | 30.643 | 57.5% | 30.627 | 57.6% |
| 987,500 + 12,500 | 80,000 | LM | 72.179 | 61.071 | 15.4% | 23.985 | 66.8% | **23.886** | 66.9% |
| 950,000 + 50,000 | 80,000 | Standard | 72.179 | 62.933 | 12.8% | 32.343 | 55.2% | 32.345 | 55.2% |
| 950,000 + 50,000 | 80,000 | LM | 72.179 | 61.082 | 15.4% | 24.011 | 66.7% | **23.915** | 66.9% |
| 237,500 + 12,500 · resubmit all | 80,000 | Standard | 20.893 | 21.647 | -3.6% | 13.681 | 34.5% | 13.708 | 34.4% |
| 237,500 + 12,500 · resubmit all | 80,000 | LM | 20.893 | 13.213 | 36.8% | 5.250 | 74.9% | **5.216** | 75.0% |

[Individual measurements (CSV)](turbohap_prior_benchmarks_241226.csv) · [Earlier comparison with v1.8.0](turbohap_prior_benchmarks_061226.md)

## How the benchmarks were run

[How the seven input files work together](REUSING_PRIORS.md) · [Why the two 250,000-animal runs differ](REUSING_PRIORS.md#what-the-five-benchmarks-measure)

The inputs derive from the [published synthetic benchmark datasets](https://doi.org/10.5281/zenodo.24144449). Animals were ranked by birth date, with ties broken by numeric ID. TurboHap v1.8.0 Standard built each reference from the older genotyped animals and their recorded ancestors. Each update used the full pedigree, the original map and settings, and the same three reference files: `hap.listpriors`, `hap.foundpriors` and `hap.Xseg`. The four new-animal updates submitted only the youngest animals' genotypes. The 250,000-animal resubmission used the same reference as its 12,500-animal update and submitted all genotype rows.

All runs used 20 CPU threads on a DGX Spark. FindHap used GNU Fortran 15.3.0. TurboHap v1.0.0 used GCC 13.3.0, v1.8.0 used Clang 20.1.2, and v1.9.0 and v1.10.0 used Clang 22.1.8. Wall time includes reading the warmed inputs, computing and writing outputs. Reference construction, final disk flush and file verification were timed separately. The 237,500 + 12,500 update at 80,000 loci includes one earlier FindHap replicate with verified matching inputs and executable.

All ten outputs matched between TurboHap versions on every workload and repeat. FindHap matched nine files byte for byte. Its `cross.overs` file contained the same header and records, including duplicates, in a different order.

All timed v1.10.0 inputs and outputs were on the internal SSD. [Selection of the v1.10.0 repeat runs](turbohap_benchmarks_241226.md#selection-of-repeat-runs).

For the **950,000 + 50,000** update, the initial v1.10.0 pairs averaged 95.66 s in Standard and 114.91 s in LM. We investigated the longer prior-loading times by repeating this workload after rebooting the Spark. We warmed the same inputs without locking them in memory and alternated the order of the two versions. The table uses the first two v1.10.0 runs per mode after reboot (78.54 s and 91.44 s). The v1.9.0 figures remain the published values. The small differences between versions on this workload are within the variation we observed between runs.

## Recreate the inputs

Download the three parent archives below, or use their extracted four-file input directories. The preparation script uses Python 3 and a built [TurboHap v1.8.0](https://github.com/adrian-greenneuron/TurboHap/releases/tag/v1.8.0) executable. Run from the TurboHap source directory.

| Parent archive | Prepared workload |
| --- | --- |
| `turbohap_n250000_m20000_111126.zip` | 237,500 + 12,500 at 20,000 loci |
| `turbohap_n250000_m80000_111126.zip` | 237,500 + 12,500 at 80,000 loci, both new animals only and all genotypes resubmitted |
| `turbohap_n1000000_m80000_111126.zip` | 950,000 + 50,000 by default, or 987,500 + 12,500 with `--new-animals 12500` |

```bash
python3 examples/prior_benchmarks/prepare_priors.py /path/to/parent-inputs /path/to/new-workloads \
  --turbohap /path/to/v1.8.0/findhap --threads 20
```

Use a separate new destination for each invocation. The script verifies parent and derived files against the [expected checksums](../examples/prior_benchmarks/checksums.json) and writes a `SHA256SUMS` file alongside each prepared workload. Use a fresh working directory for each run and copy `hap.Xseg`, which the program rewrites. [Preparation script](../examples/prior_benchmarks/prepare_priors.py) · [From-scratch benchmarks](turbohap_benchmarks_241226.md)
