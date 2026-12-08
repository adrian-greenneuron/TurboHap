# TurboHap v1.9.0 release notes

## What changed

- **Faster updates with prior haplotypes.** On the 80,000-locus update with **987,500 reference animals and 12,500 new animals**, v1.9.0 took **70 s in Standard** and **74 s in LM**. Compared with v1.8.0, runtime fell by **83.9% in Standard** and **83.4% in LM**. Peak memory fell by **25.5% in Standard** and **41.1% in LM**. Across five update benchmarks, all ten output files matched between TurboHap versions. [Prior benchmark results and dataset recipe](turbohap_prior_benchmarks_061226.md)
- **Faster pedigree matching.** Both modes recognise single-crossover matches directly during pedigree matching, preserving the existing scoring and choice of haplotype.
- **Lower peak memory on large LM runs.** LM can store haplotype identifiers in three bytes when two bytes are too few. Its population-matching index grows with the number of candidates, up to the configured haplotype capacity.
- **Lower memory use on Linux.** On Linux, Standard and LM request small pages for sparsely used haplotype tables in from-scratch runs. This reduces peak memory on systems that otherwise allocate huge pages for those tables.
- **Lower inheritance-table memory.** Standard and LM now store both parental inheritance codes in one byte per pedigree animal and segment by default, including in portable builds.
- **Closing output files.** TurboHap checks the length of regular output files before trimming them. On XFS this can avoid waiting for pending writes when the file already has the correct length.
- **Spark worker placement.** On the DGX Spark, automatic CPU placement now keeps all workers on the selected cores in two-thread runs. [Processor support and build information](PROCESSORS.md)
- **Linux compiler selection.** Fresh Linux builds try five recommended compilers in order of preference: Clang 22, Clang 21, Clang 20, GCC 16 and GCC 15. If none is usable, CMake warns and continues with a fallback. An explicit compiler choice takes precedence.

## Benchmark results

Across the nine Spark benchmarks, v1.9.0 reduced runtime by **12.8% in Standard** and **11.7% in LM** compared with the published v1.8.0 results, giving each dataset equal weight. Peak memory changed by less than **0.1% in Standard** and fell by **3.0% in LM**. v1.8.0 used Clang 20.1.2 and v1.9.0 used Clang 22.1.8. On the 250,000-animal, 20,000-locus dataset, TurboHap ran **367.9× faster** than GNU FindHap.

All ten outputs matched their references in both modes on every dataset and repeat (**360/360**). [Measurements and figures](turbohap_benchmarks_051226.md) · [Comparison with v1.8.0](turbohap_release_comparison_051226.md) · [Performance across ten releases](turbohap_release_history_051226.md)

## Upgrading from v1.8.0

Build in a fresh directory and run the bundled installation check. Both versions accept the same commands, inputs and scientific options. The default genome-wide analysis retains FindHap v3 scoring. [Install](INSTALL.md) · [Check your results](COMPATIBILITY.md)

v1.6.0 introduced optional corrected X-progeny scoring and independent chromosome processing. Its manuscript and supplement report measurements made with **v1.6.0**. [v1.6.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.6.0/docs/turbohap_release_notes_201126.md) · [Manuscript and supplement](paper/README.md)

[How the v1.9.0 runs were selected](turbohap_benchmarks_051226.md#selection-of-repeat-runs)
