# Reusing haplotype libraries

A haplotype is a sequence of alleles inherited together. For each segment of a chromosome, TurboHap builds a library of these sequences and records which ones it assigned to each animal. When another batch arrives, TurboHap can use these saved results as **priors**. It matches the animals' observed markers to the library and uses the matching haplotypes and family relationships to infer missing genotypes.

> **Updates are not automatically cumulative.** If you use a reference of 237,500 animals to process 12,500 new animals, submitting only the new genotypes does **not** produce a 250,000-animal reference. To [maintain a cumulative reference](#maintain-a-cumulative-reference), submit the observed genotypes of all 250,000 animals.

![At 80,000 loci, the same 237,500-animal reference supports two updates. Submitting 12,500 new animals produces 12,500 genotype records. Submitting all 250,000 animals produces 250,705 records, including 705 inferred ancestors.](assets/reusing_priors.svg)

[Check an older library](#do-i-need-to-rebuild-my-library) · [Try the small example](#try-the-small-example) · [Understand the five benchmarks](#what-the-five-benchmarks-measure)

## Build a reference

Start in a fresh directory with the four ordinary [input files](USAGE.md#input-files). If you already have a compatible reference, skip to [setting up an update](#set-up-an-update).

| Required file | For the reference run | For the update |
| --- | --- | --- |
| `findhap.options` | Set the segment lengths, number of steps, error tolerance and output options. Use **`listout=1`** to save every step. | Keep the reference's segment schedule, X settings and error tolerance. Allow enough `maxhap` capacity for existing and new haplotypes. |
| `chromosome.data` | Define the marker order, chromosomes, positions and chip layouts. | Use the same map. Segment coordinates refer to marker rows, so matching the number of loci alone is insufficient. |
| `pedigree.file` | Include the reference animals and their recorded ancestors, in birth-date order. | Supply the full pedigree, including the new animals and their relatives. Keep the original animal IDs. |
| `genotypes.txt` | Supply the reference animals' observed genotypes. | Supply either the new batch or the combined cohort. Use the original observations, one row per animal in ascending numeric ID order. Keep `genotypes.filled` separate. |

Run `findhap 20` for Standard or `findhap 20 --low-memory` for LM, adjusting the thread count for your machine. Check for `Program findhap completed normally`. Keep the original inputs, options and results together.

If you only want to build the library, `hapout=0` and `genout=0` save space by suppressing the two large per-locus text exports. Keep `listout=1`. A value of `0` suppresses the named library files and `-1` writes only the final step. A multi-step update needs the earlier steps too.

## Set up an update

Put the four update inputs in a **new directory**. Copy the following three outputs from one successful reference run into it. The three files are optional for a fresh analysis and required together for an update.

| Reference output | Name in the update directory | What TurboHap reads |
| --- | --- | --- |
| `hap.list` | `hap.listpriors` | The segment boundaries, haplotype IDs, allele sequences and frequencies for each step. |
| `hap.found` | `hap.foundpriors` | Each animal's two parental assignments by step and segment. Positive IDs refer to that segment's library. Zero means unknown. |
| `hap.Xseg` | `hap.Xseg` | The high-density reference count and the start of the X-specific region. This file is required even on a map without X. |

**The filename `hap.listpriors` activates the update.** There is no extra command-line switch. If it is absent, TurboHap runs from scratch even if the other two files are present. If it is present, both companions must be readable.

**Copy `hap.Xseg` before each run.** TurboHap reads the copy and writes a new summary under the same name. Keep the original reference separate. For a second run, including a comparison of Standard and LM, make another working directory from the original seven inputs.

For a multi-chromosome library, use the default genome-wide scope. [Chromosome scope](USAGE.md#processing-each-chromosome-independently) requires a separate single-chromosome input set and matching priors for each chromosome.

## Try the small example

The [bundled example](../examples/README.md) has 321 genotype rows, 325 pedigree animals and 5,000 loci. This exercise keeps the full pedigree in both runs, builds a reference from the first 300 genotype rows and holds back the last 21 for the update.

Run this from the extracted Linux package. For a source build, change the first line to `exe="$PWD/build/findhap"` or use the absolute path to your installed executable. Choose a clean directory containing `examples/small/` so that `reference/` and `update/` are new.

```sh
exe="$PWD/bin/findhap"
(
  set -e
  mkdir reference
  cp examples/small/findhap.options examples/small/chromosome.data \
     examples/small/pedigree.file reference/
  head -n 300 examples/small/genotypes.txt > reference/genotypes.txt
  (cd reference && "$exe" 4 --stdout=modern)

  mkdir update
  cp reference/findhap.options reference/chromosome.data reference/pedigree.file update/
  tail -n +301 examples/small/genotypes.txt > update/genotypes.txt
  cp reference/hap.list  update/hap.listpriors
  cp reference/hap.found update/hap.foundpriors
  cp reference/hap.Xseg  update/hap.Xseg
  (cd update && "$exe" 4 --stdout=modern)
  wc -l update/genotypes.filled
)
```

Expect **21 rows** in `update/genotypes.filled`. The update log counts **600 parental records** at the first step, two for each of the 300 reference animals. In `update/hap.filled`, animal 10305 has 1,650 observed markers and a reported total of 4,910 filled SNPs.

To try LM, add `--low-memory` to the update command in a fresh copy of the example. To try resubmitting all 321 animals, replace the `tail` command with `cp examples/small/genotypes.txt update/genotypes.txt`. Keep the same three priors.

## What TurboHap does with the priors

1. **Load the saved state for each step.** TurboHap reads that step's library and connects assignments to animals by ID. A haplotype ID only has meaning within its step and segment.
2. **Match the submitted genotypes.** With priors, TurboHap starts at the final iteration of each step. With four iterations and three steps, the update runs iteration 4 at each of the three lengths. It can add new haplotypes to the library.
3. **Check inheritance across the pedigree.** TurboHap can use a parent's stored assignments even when the parent's genotype was omitted from the new batch. It checks the full pedigree for inheritance and offspring evidence. A small batch can therefore involve a large pedigree.
4. **Write the results.** Quality checks and the output settings determine which animals appear in each file. In the figure, all 250,000 submitted animals qualified in the second run. With `damout=1`, another 705 female ancestors qualified through inference.

### What the update writes

The benchmarks enable [all ten outputs](USAGE.md#output-files). The main files to inspect depend on your question.

| What do you want to see? | Files |
| --- | --- |
| Imputed genotypes and phased alleles | `genotypes.filled` and `haplotypes.txt`, controlled by `genout` and `hapout`. |
| Coverage and estimated quality | `hap.filled` summarises the calls. `do_not_distrib` records submitted animals below the reporting threshold. |
| Inheritance and recombination | `hap.inherit` gives inheritance codes. `cross.overs` records inferred crossovers and can include relatives outside the submitted batch. |
| Marker statistics | `allele.frequency` reports allele frequencies and missingness. |
| Library and assignments | `hap.list` and `hap.found` follow `listout`. `hap.Xseg` contains the updated reference summary. |

## Maintain a cumulative reference

The figure above counts rows in `genotypes.filled`. To see which animals have saved haplotype assignments for the next update, check **`hap.found` at every step**. Here is what we found in the two 80,000-locus runs using the same priors and full pedigree.

| Genotypes submitted | Original animals at every step | New animals at every step | Total genotyped animals covered |
| --- | ---: | ---: | ---: |
| New batch only | 0 | 12,500 | 12,500 |
| Original and new animals | 237,500 | 12,500 | 250,000 |

The second run also inferred genotypes for 705 ancestors. They account for the extra rows in `genotypes.filled` (250,705 in total) and appear only at the final step of `hap.found`.

**If you want to keep using a fixed reference**, save the original three files and start each new batch from those same files. Animals submitted in an earlier batch will not automatically join the reference.

**If you want the reference to grow with each batch**, keep the original observed genotypes for every animal and follow these steps.

1. **Prepare the combined cohort.** In a new directory, supply the full updated pedigree, the same map and a `genotypes.txt` containing all 237,500 original animals plus the 12,500 new ones. Use one row per animal in ascending numeric ID order. Keep `listout=1` to save every step.
2. **Choose how to process all 250,000 animals.** For an [update with priors](#set-up-an-update), copy the three files from the original 237,500-animal reference. If you already ran the new batch alone, go back to that original reference. Alternatively, [rebuild from scratch](#build-a-reference) with all 250,000 observed genotypes and no prior files. The two approaches can produce different assignments.
3. **Save the complete reference.** After a successful run, check that each submitted ID has both parental records at every step in `hap.found`. Keep `hap.list`, `hap.found` and `hap.Xseg` from that run together. Use copies of this set for the next update. To grow the reference again by 12,500 animals, submit all 262,500 observed genotypes.

**Keep the historical genotypes.** TurboHap v1.10.0 cannot build a cumulative reference from the three prior files and the new batch alone. Never concatenate two `hap.found` files. Haplotype IDs refer to entries in that run's `hap.list` and can change between runs.

## What the five benchmarks measure

The [Spark benchmarks](turbohap_prior_benchmarks_241226.md) split each synthetic cohort by birth date, breaking ties by numeric ID. The youngest genotyped animals form the new batch. TurboHap v1.8.0 Standard built the reference from the older genotyped animals and their recorded ancestors. Every version and mode then received the same saved priors for each comparison.

| Reference animals | New animals | Loci | Rows in `genotypes.txt` | `maxhap` |
| ---: | ---: | ---: | ---: | ---: |
| 237,500 | 12,500 | 20,000 | 12,500 | 130,000 |
| 237,500 | 12,500 | 80,000 | 12,500 | 60,000 |
| 987,500 | 12,500 | 80,000 | 12,500 | 170,000 |
| 950,000 | 50,000 | 80,000 | 50,000 | 170,000 |
| 237,500 | 12,500 | 80,000 | 250,000 | 60,000 |

The second and fifth rows are the two runs in the figure. They use the same reference, full pedigree, map and settings. Only `genotypes.txt` changes. The fifth run still loads the priors, even though it receives the entire cohort.

All five updates used 20 threads, `iters=4`, `Xchrom=0`, three steps at 100, 71 and 50 loci, and `errate=0.004`. The reference build set `hapout` and `genout` to 0. The timed updates set all four output options to 1. Each workload ran twice in Standard and twice in LM, giving 20 runs and 200 output checks for v1.10.0.

The reported times include reading warmed inputs, matching and writing results. Building the reference, flushing the final writes to disk and verifying the files were timed separately. [Recreate the seven inputs](turbohap_prior_benchmarks_241226.md#recreate-the-inputs) · [Individual measurements](turbohap_prior_benchmarks_241226.csv)

## Do I need to rebuild my library?

| What you have | What to do |
| --- | --- |
| A v1.9.0 or v1.9.1 one-step export with inferred ancestors | [Check the first two lines](#checking-an-existing-one-step-library) before reuse. Rebuild if assignments precede the header. |
| An earlier run that could accept a conflict | [Check the error tolerance](#reusing-priors-after-the-conflict-correction). Rebuild if you need the results of the corrected analysis. |
| A compatible library unaffected by either issue | Reuse the three files together. Upgrading alone does not require a rebuild. |
| Incomplete records, gaps or overlaps within a step, or a different marker map | Restore an intact matched set or rebuild from the original data with compatible settings. |

The optional [standalone input validator](INPUT_VALIDATION.md) checks the seven files together. With a native installation, run `turbohap-validate-inputs --directory update` before inference. Within each step, segments must cover each chromosome exactly once. Different steps can cover the same loci. Structural checks cannot tell whether an earlier run accepted a conflict.

### Checking an existing one-step library

In v1.9.0 and v1.9.1, a one-step export could put assignments for ungenotyped ancestors before the header. Equal `maxlen` and `minlen` force one step even when `steps` is greater than one. Multiple iterations at one length still count as one step. Multi-step exports are unaffected by this header issue.

The first two lines of a one-step `hap.found` or `hap.foundpriors` should look like this, allowing for spacing.

```text
            1 steps
  animal  pnt step segments haplotypes
```

If animal records come first, regenerate the reference with v1.10.0 using the original inputs and settings. Take all three files from that run. A correctly placed header needs no action for this issue.

### Reusing priors after the conflict correction

Earlier versions could treat a conflicting SNP as missing when searching the same genotype again. v1.10.0 rechecks the original call. Loading a saved library starts from its existing assignments and cannot retroactively repeat the original search.

At `errate=0.004`, a comparison needs at least 250 **checkable** sites to permit one conflict. The benchmark schedule of 100, 71 and 50 loci cannot trigger this particular issue. A run at 600, 212 and 75 loci can trigger it during the first step. Higher error rates can also affect shorter segments.

If you need to reproduce the corrected results of a potentially affected run, rebuild from the original inputs and options with v1.10.0. Repeat any dependent updates in order, keeping the three files from each generation together.
