# TurboHap v1.9.0 benchmarks with prior haplotypes

When a previous analysis has already built a haplotype reference, TurboHap can reuse it to impute a new batch of animals. On the 80,000-locus benchmark with **987,500 reference animals and 12,500 new animals**, TurboHap v1.9.0 completed the update in **70 seconds in Standard** and **74 seconds in LM**, compared with **34 min 30 s** for GNU FindHap v3. Compared with v1.8.0, runtime fell by **83.9% in Standard** and **83.4% in LM**. Peak memory fell from **41.15 to 30.64 GiB** in Standard and from **40.74 to 23.99 GiB** in LM.

Values are means of two accepted repeats at 20 threads on the DGX Spark. Both TurboHap modes use the same FindHap baseline for each workload. Bold marks the lowest measured runtime or peak memory for each workload.

## Runtime

![Update elapsed time for FindHap and three TurboHap versions, in Standard and low-memory mode](assets/turbohap_prior_benchmarks_061226_runtime.png)

The four new-animal updates show the largest gains over v1.8.0. The fifth workload also resubmits the historical genotypes. That workload reads and processes all 250,000 genotype rows and writes results for the full submitted cohort.

Wall time is in seconds. Speedup is FindHap runtime divided by TurboHap runtime.

| Reference + new animals | Loci | TurboHap mode | GNU FindHap | TurboHap v1.0.0 | Speedup | TurboHap v1.8.0 | Speedup | TurboHap v1.9.0 | Speedup |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 237,500 + 12,500 | 20,000 | Standard | 493.07 | 79.20 | 6.2× | 47.33 | 10.4× | **8.66** | 56.9× |
| 237,500 + 12,500 | 20,000 | LM | 493.07 | 85.29 | 5.8× | 48.24 | 10.2× | 9.34 | 52.8× |
| 237,500 + 12,500 | 80,000 | Standard | 811.94 | 183.13 | 4.4× | 113.65 | 7.1× | **19.11** | 42.5× |
| 237,500 + 12,500 | 80,000 | LM | 811.94 | 193.72 | 4.2× | 117.13 | 6.9× | 20.36 | 39.9× |
| 987,500 + 12,500 | 80,000 | Standard | 2,070.47 | 716.03 | 2.9× | 437.94 | 4.7× | **70.38** | 29.4× |
| 987,500 + 12,500 | 80,000 | LM | 2,070.47 | 695.43 | 3.0× | 444.92 | 4.7× | 73.75 | 28.1× |
| 950,000 + 50,000 | 80,000 | Standard | 3,309.41 | 723.13 | 4.6× | 441.46 | 7.5× | **78.76** | 42.0× |
| 950,000 + 50,000 | 80,000 | LM | 3,309.41 | 799.20 | 4.1× | 464.11 | 7.1× | 91.56 | 36.1× |
| 237,500 + 12,500 · resubmit all | 80,000 | Standard | 6,221.67 | 366.50 | 17.0× | 161.66 | 38.5× | **70.54** | 88.2× |
| 237,500 + 12,500 · resubmit all | 80,000 | LM | 6,221.67 | 529.69 | 11.7× | 217.97 | 28.5× | 129.40 | 48.1× |

## Peak memory

![Peak process memory for the five update workloads in Standard and low-memory mode](assets/turbohap_prior_benchmarks_061226_memory.png)

In both figures, large symbols show the means and horizontal marks span the two observations.

Peak process RSS is in GiB. Reductions are relative to FindHap. A negative reduction means TurboHap used more memory.

| Reference + new animals | Loci | TurboHap mode | GNU FindHap | TurboHap v1.0.0 | Reduction | TurboHap v1.8.0 | Reduction | TurboHap v1.9.0 | Reduction |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 237,500 + 12,500 | 20,000 | Standard | 8.326 | 6.904 | 17.1% | 3.587 | 56.9% | 2.789 | 66.5% |
| 237,500 + 12,500 | 20,000 | LM | 8.326 | 6.800 | 18.3% | 3.449 | 58.6% | **2.300** | 72.4% |
| 237,500 + 12,500 | 80,000 | Standard | 20.893 | 13.375 | 36.0% | 6.698 | 67.9% | 5.234 | 74.9% |
| 237,500 + 12,500 | 80,000 | LM | 20.893 | 12.930 | 38.1% | 6.278 | 70.0% | **5.006** | 76.0% |
| 987,500 + 12,500 | 80,000 | Standard | 72.179 | 61.571 | 14.7% | 41.152 | 43.0% | 30.643 | 57.5% |
| 987,500 + 12,500 | 80,000 | LM | 72.179 | 61.071 | 15.4% | 40.740 | 43.6% | **23.985** | 66.8% |
| 950,000 + 50,000 | 80,000 | Standard | 72.179 | 62.933 | 12.8% | 42.450 | 41.2% | 32.343 | 55.2% |
| 950,000 + 50,000 | 80,000 | LM | 72.179 | 61.082 | 15.4% | 40.739 | 43.6% | **24.011** | 66.7% |
| 237,500 + 12,500 · resubmit all | 80,000 | Standard | 20.893 | 21.647 | -3.6% | 13.924 | 33.4% | 13.681 | 34.5% |
| 237,500 + 12,500 · resubmit all | 80,000 | LM | 20.893 | 13.213 | 36.8% | 5.776 | 72.4% | **5.250** | 74.9% |

[Individual measurements (CSV)](turbohap_prior_benchmarks_061226.csv)

## How the benchmarks were run

The inputs derive from the [published synthetic benchmark datasets](https://doi.org/10.5281/zenodo.24144449). Animals were ranked by birth date, with ties broken by numeric ID. TurboHap v1.8.0 Standard built each reference from the older genotyped animals and their recorded ancestors. Each update used the full pedigree, the original map and settings, and the same three reference files: `hap.listpriors`, `hap.foundpriors` and `hap.Xseg`. The four new-animal updates submitted only the youngest animals' genotypes. The 250,000-animal resubmission used the same reference as its 12,500-animal update and submitted all genotype rows.

All runs used 20 CPU threads on a DGX Spark. FindHap used GNU Fortran 15.3.0. TurboHap v1.0.0 used GCC 13.3.0, and v1.8.0 used Clang 20.1.2 and v1.9.0 used Clang 22.1.8. Wall time includes reading the warmed inputs, computing and writing outputs. Reference construction, final disk flush and file verification were timed separately. The 237,500 + 12,500 update at 80,000 loci includes one earlier FindHap replicate with verified matching inputs and executable.

All ten outputs matched between TurboHap versions on every workload and repeat. FindHap matched nine files byte for byte. Its `cross.overs` file contained the same header and records, including duplicates, in a different order.

All timed v1.9.0 inputs and outputs were on the internal SSD. [Selection of the v1.9.0 repeat runs](turbohap_benchmarks_051226.md#selection-of-repeat-runs).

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

Use a separate new destination for each invocation. The script verifies parent and derived files against the [expected checksums](../examples/prior_benchmarks/checksums.json) and writes a `SHA256SUMS` file alongside each prepared workload. Use a fresh working directory for each run and copy `hap.Xseg`, which the program rewrites. [Preparation script](../examples/prior_benchmarks/prepare_priors.py) · [From-scratch benchmarks](turbohap_benchmarks_051226.md)
