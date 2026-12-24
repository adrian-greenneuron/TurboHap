# Output compatibility

TurboHap’s default genome-wide analysis uses FindHap v3’s scientific settings, including its X-dependent progeny scoring and male X ordering. Use this default to reproduce an existing FindHap analysis. Standard and LM accept the same inputs and produce the same enabled result files for a given analysis.

| Analysis requested | Effective X-progeny scoring | Results to compare |
| --- | --- | --- |
| No scientific option, or `--processing-scope=legacy` | Legacy | One genome-wide result set, comparable with FindHap v3. |
| Genome-wide with `--x-progeny=corrected` | Corrected | One genome-wide result set. Calls for an inferred male and derived outputs can change when the marker map includes X-specific segments. |
| Genome-wide with `--x-orientation=corrected` | Legacy unless corrected scoring is also requested | One genome-wide result set. Male X assignments and inheritance codes can change. |
| Genome-wide with `--x-corrections` | Corrected | One genome-wide result set with both X corrections. |
| `--processing-scope=chromosome` | Corrected, including when legacy scoring was requested explicitly | One result set per chromosome, with its own reference eligibility and quality cutoffs. Compare a chromosome with a standalone run on that same map using `--x-corrections`. |

The [illustrated guide to X-progeny scoring](X_PROGENY.md) follows one cattle family and shows why corrected genome-wide scoring can change an autosomal call. The [illustrated guide to male X ordering](X_ORIENTATION.md) explains the separate correction to assignment order.

For an example of which animals qualify for matching and which appear in the genotype files, follow the same cow under both processing scopes. [Illustrated guide to chromosome scope](PROCESSING_SCOPE.md)

## What the release benchmarks checked

On all nine release datasets, v1.10.0 produced **360/360 exact file matches** against the same references used to check v1.9.0. Each mode has two selected runs per dataset. Every completed file was checked in raw bytes by size and SHA-256. The GNU Fortran 15.3.0 FindHap controls provide 14 runs on eight of those datasets. Of their 140 file comparisons, **126 matched byte for byte**. In 14 `cross.overs` files the header and complete records matched, including duplicate records, after allowing for record order. Multithreaded GNU FindHap can write its crossover records in a different order. The million-animal dataset has a TurboHap reference only. [Measurements and checks](turbohap_benchmarks_241226.md)

All nine benchmark maps contain autosomes only. The chromosome and X choices have separate evidence from the earlier release. On a cohort with an X-specific map, the ten files for chromosome 1 and the ten files for X each matched the corresponding standalone corrected run in Standard and LM. These checks included the inferred calls, per-animal quality scores, and which animals passed or failed the output filters. Together these comparisons gave **40/40 exact file matches**.

For v1.6.0 we also checked the haplotype lookup for reconstructed ancestors against the preceding implementation. The checks covered an ordinary pedigree and a case where the algorithm accepted a match with a nonzero conflict. All ten files matched in each case in both Standard and LM (**40/40**).

The [five prior benchmarks](turbohap_prior_benchmarks_241226.md) include 90 update runs across releases. All ten files matched byte for byte in every run of TurboHap v1.0.0, v1.8.0, v1.9.0 and v1.10.0. For each of the ten GNU FindHap runs, nine files matched byte for byte. The header and all records in `cross.overs` matched after accounting for record order.

## Comparing your results

With an error tolerance that permits conflicts, earlier versions could treat a conflicting genotype as missing on a later pass. The correction can change results. See [reusing priors after the conflict correction](REUSING_PRIORS.md#reusing-priors-after-the-conflict-correction).

Use the same input files, options, processing scope and X settings in fresh run directories. A result file that receives no records under the original genome-wide options can retain its previous contents. Check completion before comparing files and include only the files your options enable. With `hapout=2`, the original empty-write behaviour is retained.

To verify exact matches, compare the raw byte length and SHA-256 of each enabled output against its trusted reference. The record-order allowance above applies specifically to GNU FindHap’s `cross.overs` control. Console timestamps, CPU placement messages and elapsed times are diagnostics. Choosing `--stdout=modern` changes their presentation and leaves the scientific choices intact. [Options and output files](USAGE.md)

## The executable used for the benchmarks

All 36 from-scratch and 20 prior-update TurboHap v1.10.0 measurements used the same executable built on the DGX Spark with Clang 22.1.8. It was 2,559,656 bytes with SHA-256 `6acaa65f1ebe9e4ae6fe3e918fc39719210eeb68eb7208d8b27f66797296b210`. This identifies the benchmark executable. For a build on your own computer, use the example below to check the results.

## Installation checks

From the extracted source folder, run:

```sh
python3 examples/check_installation.py --binary build/findhap
```

Use `build-macos/findhap` for the manual Mac build. The checker runs the small USDA example in Standard and LM at one, two and four threads. It compares each output’s size and SHA-256 with the original Fortran reference. All six runs can be checked using just Python, the compiled program and the supplied example. [Worked example](../examples/README.md)
