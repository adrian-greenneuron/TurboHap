# TurboHap v1.8.0 release notes

## Lower memory use and faster output in Standard and LM

At each segment-length stage, both modes store four previous-stage haplotype calls per byte. Native x86 builds can unpack these calls using AVX2 or AVX-512BW. LM also reads the previous assignments for genotyped animals in place, avoiding a second copy. It closes the expanded-genotype temporary file after final matching so its disk space can be reused while results are written.

Both modes can format the haplotype library and inheritance records in parallel and write them in the original order. With `--stdout=modern`, they skip the genome-wide genotype tally used only for the legacy console table. Native Linux builds prefer Clang with LLVM OpenMP when available and otherwise use GCC. [Processor support and build information](PROCESSORS.md)

## Benchmark results

Across the nine Spark benchmarks, v1.8.0 reduced runtime by **14.9% in Standard** and **9.4% in LM** compared with the published v1.7.0 results, giving each dataset equal weight. Peak memory fell by **13.8%** and **30.8%**, respectively. The v1.7.0 benchmarks used GCC 13.3.0 and the v1.8.0 benchmarks used Clang 20.1.2. On the 250,000-animal, 20,000-locus dataset, TurboHap ran **326.5× faster** than GNU FindHap.

All ten outputs matched their references in both modes on every dataset and repeat (**360/360**). [Measurements and figures](turbohap_benchmarks_011226.md) · [Comparison with v1.7.0](turbohap_release_comparison_011226.md) · [Performance across nine releases](turbohap_release_history_011226.md)

## Upgrading from v1.7.0

Build in a fresh directory and run the bundled installation check. Both versions accept the same commands, inputs and scientific options. The default genome-wide analysis retains FindHap v3 scoring. [Install](INSTALL.md) · [Check your results](COMPATIBILITY.md)

v1.6.0 introduced optional corrected X-progeny scoring and independent chromosome processing. Its manuscript and supplement report measurements made with **v1.6.0**. [v1.6.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.6.0/docs/turbohap_release_notes_201126.md) · [Manuscript and supplement](paper/README.md)
