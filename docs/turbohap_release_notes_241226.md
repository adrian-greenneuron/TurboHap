# TurboHap v1.10.0

This release speeds up population matching and updates the checks for existing haplotype libraries.

## Changes since v1.9.1

- **Faster population matching.** Standard and LM use complete masks for short segments and successive screening panels for longer segments. The full comparison checks the candidates that pass screening.

- **Lower peak memory in some long Linux LM runs.** LM releases old library pages after copying them for the next step. The benefit depends on the workload.

- **Corrected repeated matching when a genotype conflicts with an accepted haplotype.** Previous versions could continue treating that SNP as missing in later iterations. Standard and Low Memory now reconsider the original call on each pass, following FindHap v3. Affected runs can produce different imputed genotypes, haplotypes, frequencies and crossover records.

- **Kept the search index in step with the library.** A sparse search could move a newly added haplotype before the index included it. TurboHap now updates the index before the move. We reproduced the stale index in a controlled test. We have not attributed an existing benchmark output difference to this separate issue.

- **Fixed reuse of one-step haplotype libraries.** Standard and Low Memory (LM) now write both header lines at the start of `hap.found`. In v1.9.0 and v1.9.1, a one-step run could write assignments for ungenotyped ancestors before the header. The run could finish normally but a later update could fail when reading that file as `hap.foundpriors`. This fix changes the position of the header and leaves the inferred assignments unchanged.

- **Prevented output path collisions.** A result file now fails safely if its path points to a different input, another result or the optional event stream, including through a symbolic or hard link. `TURBOHAP_REPORT_EVENTS` cannot use a result filename. A successful update writes its own `hap.Xseg` while preserving any separately linked prior summary.

- **Rejected overlapping or gapped imported prior segments.** Within each step, prior segments must cover every locus on each chromosome exactly once. GNU FindHap and earlier TurboHap builds could accept an overlap and then produce worker-dependent assignments or fill an uncovered locus from a previous animal. The inference program now stops with the step, chromosome, segment and affected loci in its error; the standalone input auditor also reports the defect. Regenerate affected priors with the matching map and settings. Segments from different steps can still cover the same loci.

- **Reject damaged prior records and protect existing results.** A missing or misplaced step separator could silently discard an assignment. Embedded NUL bytes, extra assignment fields and malformed `hap.Xseg` counts could also be misread. TurboHap validates the records as it reads them and only replaces final results after validation succeeds. A malformed record leaves existing outputs and prior inputs, including a saved `hap.Xseg` reached through a link, intact. The standalone validator reports the same input defects.

- **Accepted valid no-X priors in input validation.** The standalone `turbohap-validate-inputs` tool now accepts the locus-count value in `hap.Xseg` that TurboHap writes when the map has no X chromosome. The inference engine already accepted that value.

- **Stopped unsafe one-marker non-X layouts before writing results.** With male animals, a whole-genome no-X run whose step gives every marker one segment, or a chromosome-scope run with a non-X chromosome split into one-marker segments, could apply male-X handling to an autosome. The new error identifies the affected step, chromosome and segment. Other layouts retain FindHap-compatible behaviour. `--x-corrections` does not bypass the guard; a full fix is planned for v1.11.0.

- **Fixed two output edge cases.** `hap.list` now handles segments longer than any individual input chip. In chromosome scope, `hapout=2` retains its documented empty `haplotypes.txt` without accessing an unallocated output buffer.

- **Added a correction for [male X inheritance](X_ORIENTATION.md).** When two different X-specific assignments both match a male's dam, `--x-orientation=corrected` uses the dam for both comparisons during final ordering and processes every separated ambiguous group. This can change assignment order and inheritance codes. The whole-genome default, `--x-orientation=legacy`, retains the sire comparison and first-group-only behaviour, and safely treats an unknown sire as a non-match. In whole-genome runs you can choose either correction independently in Standard and LM, with or without priors.

- **Enable both X corrections with one option.** `--x-corrections` is equivalent to `--x-orientation=corrected --x-progeny=corrected`. An explicit legacy setting for either option conflicts with this shortcut in both processing scopes.

- **Chromosome scope now enables both X corrections automatically.** `--processing-scope=chromosome` adds corrected male X ordering to the existing correction for progeny scoring. Unless you also specify `--x-corrections`, TurboHap overrides each individual legacy setting and reports it at startup.

**Using an existing haplotype library?** [Check whether you need to rebuild it](REUSING_PRIORS.md#do-i-need-to-rebuild-my-library) or follow the [worked example](REUSING_PRIORS.md#try-the-small-example) to update it with new animals.

## Benchmark results

Across the nine Spark benchmarks, v1.10.0 reduced runtime by **12.9% in Standard** and **12.0% in LM** compared with the published v1.9.0 results, giving each dataset equal weight. Peak memory rose by **0.6% in Standard** and **1.0% in LM**. On the 250,000-animal, 20,000-locus dataset, TurboHap ran **447.6× faster** than GNU FindHap.

All ten outputs matched their references in both modes on every dataset and repeat (**360/360**). [Measurements and figures](turbohap_benchmarks_241226.md) · [Comparison with v1.9.0](turbohap_release_comparison_241226.md) · [Performance across eleven releases](turbohap_release_history_241226.md)

At 80,000 loci, adding 12,500 animals to a reference of 987,500 took **69 s in Standard** and **70 s in LM**. Compared with v1.9.0, runtime fell by **2.0% in Standard** and **4.9% in LM**. [Prior benchmarks](turbohap_prior_benchmarks_241226.md)

- [Linux installation and download checks](INSTALL.md)
- [Building on Apple silicon](../MACOS.md)
- [Published v1.10.0 benchmarks](turbohap_benchmarks_241226.md) and [prior updates](turbohap_prior_benchmarks_241226.md)

The release assets include the source ZIP, two Linux archives, the runtime sources and relinking kit, and SHA-256 checksums.
