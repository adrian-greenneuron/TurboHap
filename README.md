# TurboHap

<p align="center">
  <img src="docs/assets/turbohap-logo.png" alt="TurboHap" width="820">
</p>

TurboHap phases haplotypes and imputes missing genotypes using the FindHap v3 method.
If you already use FindHap, you can keep your input files and analysis settings.
The default analysis follows FindHap v3. On the eight benchmark datasets with
a FindHap control, both programs produced the same result records. Crossover
records can appear in a different order.

Choose **TurboHap** for the quickest run, or **TurboHap LM** if RAM is limited.
LM uses temporary disk space to keep memory use down, so it usually takes a little longer.

<!-- OPENING_EXAMPLE_START -->
Here’s what that choice looked like on a simulated dairy cattle dataset with **250,000 genotyped animals and 80,000 loci**. We ran the same analysis using 20 CPU threads on an NVIDIA DGX Spark.

| Program | Run time | Peak memory |
| --- | --- | --- |
| GNU FindHap | 7 h 8 min | 20.9 GiB |
| TurboHap | 2 min 09 s (199.6× faster) | 13.6 GiB (34.9% reduction) |
| TurboHap LM | 3 min 15 s (132.1× faster) | 5.1 GiB (75.6% reduction) |
<!-- OPENING_EXAMPLE_END -->

You can try either mode with the [bundled FindHap example](examples/README.md)
before running your own data.

## What changed in v1.10.0, v1.9.1, v1.9.0, v1.8.0, v1.7.0 and v1.6.0

### v1.10.0 · Faster population matching and prior validation

- Across the nine Spark benchmarks, v1.10.0 reduced runtime by **12.9% in Standard** and **12.0% in LM** compared with the published v1.9.0 results, giving each dataset equal weight. Peak memory rose by **0.6% in Standard** and **1.0% in LM**. [Comparison with v1.9.0](docs/turbohap_release_comparison_241226.md) · [Full v1.10.0 release notes](docs/turbohap_release_notes_241226.md)
- **Updates with prior haplotypes.** At 80,000 loci, adding 12,500 animals to a reference of 987,500 took **69 s in Standard** and **70 s in LM**. Compared with v1.9.0, runtime fell by **2.0% in Standard** and **4.9% in LM**. [Benchmarks with prior haplotypes](docs/turbohap_prior_benchmarks_241226.md)
- `--x-orientation=corrected` corrects male X ordering. Use `--x-corrections` for both X corrections. Chromosome scope enables both automatically. [Illustrated X-orientation guide](docs/X_ORIENTATION.md)
- Both modes use complete masks for short segments and successive screening panels for longer segments.
- TurboHap now rechecks the original genotype after accepting a conflict, fixes the header in one-step haplotype libraries and checks imported priors. [Reusing existing libraries](docs/REUSING_PRIORS.md)

### v1.9.1 · Linux executables and native builds

- **Self-contained Linux downloads.** Choose x86-64 or Arm64. The executable selects an engine at startup and runs Standard and LM without installing a compiler or OpenMP runtime.
- **Native processor selection.** The source build checks the processor features available to TurboHap and the targets supported by the compiler. Compile on the target machine for the highest performance.

The v1.9.1 release used the published v1.9.0 measurements. [v1.9.1 release notes](docs/turbohap_release_notes_111226.md)

### v1.9.0 · Faster pedigree matching and lower memory use in LM

- Both modes recognise single-crossover matches directly during pedigree matching, preserving the existing scoring and choice of haplotype.
- LM can store haplotype identifiers in three bytes when two bytes are too few. Its population-matching index grows with the number of candidates, up to the configured haplotype capacity.
- Standard and LM now store both parental inheritance codes in one byte per pedigree animal and segment by default, including in portable builds.
- Across the nine Spark benchmarks, v1.9.0 reduced runtime by **12.8% in Standard** and **11.7% in LM** compared with the published v1.8.0 results, giving each dataset equal weight. Peak memory changed by less than **0.1% in Standard** and fell by **3.0% in LM**. [Comparison with v1.8.0](docs/turbohap_release_comparison_051226.md) · [Full v1.9.0 release notes](docs/turbohap_release_notes_051226.md)
- **Faster updates with prior haplotypes.** At 80,000 loci, adding 12,500 animals to a reference of 987,500 took **70 s in Standard** and **74 s in LM**. Compared with v1.8.0, runtime fell by **83.9% in Standard** and **83.4% in LM**. [Benchmarks with prior haplotypes](docs/turbohap_prior_benchmarks_061226.md)

### v1.8.0 · Lower memory use and faster output

- Both modes store the previous stage’s haplotypes in less memory and format the haplotype library and inheritance records in parallel.
- LM also avoids making a second copy of genotyped animals’ haplotype assignments.
- Native Linux builds now prefer Clang with LLVM OpenMP when available.
- Across the nine Spark benchmarks, v1.8.0 reduced runtime by **14.9% in Standard** and **9.4% in LM** compared with the published v1.7.0 results, giving each dataset equal weight. Peak memory fell by **13.8%** and **30.8%**, respectively. The v1.7.0 benchmarks used GCC 13.3.0 and the v1.8.0 benchmarks used Clang 20.1.2. [Comparison with v1.7.0](https://github.com/adrian-greenneuron/TurboHap/blob/v1.8.0/docs/turbohap_release_comparison_011226.md) · [Full v1.8.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.8.0/docs/turbohap_release_notes_011226.md)

### v1.7.0 · Faster haplotype matching

- Both modes now screen up to 512 candidate haplotypes at a time. They examine the surviving candidates in the same order and apply the same matching rules. Existing commands and input files work as before.
- Native builds choose the scanner automatically, including on Intel and AMD servers and Apple silicon Macs.
- Across the nine Spark benchmarks, v1.7.0 used **13.1% less time in Standard** and **11.5% less in LM** than v1.6.0, giving each dataset equal weight. The largest change in mean peak memory was 0.13%. [Comparison with v1.6.0](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_release_comparison_221126.md) · [Full v1.7.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_release_notes_221126.md)

### v1.6.0 · New scientific options and lower memory use

- With X on the map, `--x-progeny=corrected` lets both parents contribute when reconstructing a male’s autosomal haplotypes from his offspring. [Illustrated X-progeny guide](docs/X_PROGENY.md)
- With `--processing-scope=chromosome`, each chromosome has its own reference eligibility, quality scores and result files. It automatically uses corrected X-progeny scoring. The default is the FindHap v3 genome-wide analysis. [Worked coverage examples](docs/PROCESSING_SCOPE.md)
- Added earlier input and capacity checks, a one-command Mac installer and automatic native processor selection. Across nine datasets, v1.6.0 ran 1.36× faster than v1.5.0 in Standard and 1.48× faster in LM, with peak memory reductions of 13% and 15%, respectively. [Full v1.6.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.6.0/docs/turbohap_release_notes_201126.md)

[Release history from v1.0.0 to v1.10.0](docs/turbohap_release_history_241226.md)

## Performance

<!-- HEADLINE_START -->
On the 250,000-animal, 20,000-locus dataset, TurboHap ran **447.6× faster** than GNU FindHap.
<!-- HEADLINE_END -->

These are the same nine simulated dairy-cattle datasets used for v1.5.0 through v1.9.1. They include uneven marker spacing, overlapping SNP panels, incomplete pedigrees, missing calls and genotyping errors.

Both TurboHap modes have two accepted runs per dataset on an NVIDIA DGX Spark using 20 CPU threads, Clang 22.1.8 and internal NVMe storage. The tables give arithmetic means. We used GNU FindHap controls run with GNU Fortran 15.3.0 and the same inputs, settings and thread count. They have two repetitions per dataset through 100,000 animals and one for each 250,000-animal dataset. The million-animal comparison covers Standard and LM only.

![Elapsed time and peak memory by dataset and program](docs/assets/turbohap_benchmarks_241226.png)

<!-- BENCHMARK_TABLES_START -->
### Runtime

| Genotyped animals × loci | GNU FindHap | TurboHap | Speedup | TurboHap LM | Speedup |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 3m 58s | 1.42 s | 167.3× | 1.92 s | 123.4× |
| 10,000 × 80,000 | 7m 38s | 4.71 s | 97.1× | 8.06 s | 56.8× |
| 25,000 × 20,000 | 12m 44s | 3.80 s | 200.7× | 4.74 s | 161.1× |
| 25,000 × 80,000 | 21m 50s | 11.41 s | 114.8× | 18.55 s | 70.6× |
| 100,000 × 20,000 | 1h 49m 02s | 18.16 s | 360.2× | 21.72 s | 301.2× |
| 100,000 × 80,000 | 2h 3m 02s | 48.23 s | 153.1× | 1m 12s | 102.3× |
| 250,000 × 20,000 | 7h 58m 46s | 1m 04s | 447.6× | 1m 05s | 442.5× |
| 250,000 × 80,000 | 7h 8m 23s | 2m 09s | 199.6× | 3m 15s | 132.1× |
| 1,000,000 × 80,000 | Not run | 13m 10s | — | 16m 16s | — |

### Peak memory

Peak process RSS is given in GiB. Reductions are relative to GNU FindHap.

| Genotyped animals × loci | GNU FindHap | TurboHap | Reduction | TurboHap LM | Reduction |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 2.213 | 0.291 | 86.8% | 0.201 | 90.9% |
| 10,000 × 80,000 | 8.578 | 0.768 | 91.0% | 0.427 | 95.0% |
| 25,000 × 20,000 | 2.385 | 0.591 | 75.2% | 0.372 | 84.4% |
| 25,000 × 80,000 | 9.243 | 1.651 | 82.1% | 0.797 | 91.4% |
| 100,000 × 20,000 | 3.669 | 2.054 | 44.0% | 1.223 | 66.7% |
| 100,000 × 80,000 | 12.591 | 5.778 | 54.1% | 2.353 | 81.3% |
| 250,000 × 20,000 | 8.325 | 5.139 | 38.3% | 2.865 | 65.6% |
| 250,000 × 80,000 | 20.893 | 13.597 | 34.9% | 5.100 | 75.6% |
| 1,000,000 × 80,000 | Not run | 65.952 | — | 22.038 | — |
<!-- BENCHMARK_TABLES_END -->

Both TurboHap modes matched their reference output files on all nine datasets.
In the eight comparisons with GNU FindHap, nine files matched byte for byte.
The tenth, `cross.overs`, contained the same records in a different order.
See [output compatibility](docs/COMPATIBILITY.md) for how the files were compared.

See the [full benchmark method, figures and individual observations](docs/turbohap_benchmarks_241226.md)
and [synthetic-dataset recipe](docs/SYNTHETIC_DATASETS.md).
The exact inputs for all nine benchmarks are available on Zenodo.

[Benchmarks with prior haplotypes](docs/turbohap_prior_benchmarks_241226.md)

[![Benchmark dataset DOI 10.5281/zenodo.24144449](https://zenodo.org/badge/DOI/10.5281/zenodo.24144449.svg)](https://doi.org/10.5281/zenodo.24144449)

Runtime includes reading, computation, buffered writing and LM scratch activity;
memory is peak process RSS. Performance depends on the data, settings, storage,
hardware and competing load. Timed runs used the optional modern console mode.

## Install and run

On Linux, you can download a [self-contained executable](docs/INSTALL.md#self-contained-linux-executable). For a native build, download the source ZIP from the v1.10.0 release’s **Assets**. Extract it and open the folder containing `CMakeLists.txt`. The source package includes the small example used to check your installation.

**For production, use a native Release build.** Build on the same CPU type that will run your analyses. On a mixed HPC cluster, build once per compute-node CPU type and run each build on matching nodes. If you need one executable across different CPU models of the same architecture, use a [portable build](docs/INSTALL.md#processor-support). It can take longer and use more memory.

| System | Installation instructions |
| --- | --- |
| Debian-family Linux | [Debian and Ubuntu](docs/INSTALL.md#debian-family-linux) |
| Red Hat-family Linux | [RHEL, AlmaLinux, Rocky Linux, Oracle Linux, CentOS Stream, Fedora and Amazon Linux](docs/INSTALL.md#red-hat-family-linux) |
| Docker and Apptainer | [Container build and cluster example](docs/INSTALL.md#docker-and-apptainer) |
| Other Linux distributions and managed clusters | [Build prerequisites and cluster modules](docs/INSTALL.md#other-linux-distributions-and-managed-clusters) |
| macOS on Apple silicon | [Mac installer and example check](MACOS.md#install) |
| Windows with WSL2 | [Follow the guide for your Linux distribution](docs/INSTALL.md#linux) |

**Linux compiler selection.** Fresh Linux builds try five recommended compilers in order of preference: Clang 22, Clang 21, Clang 20, GCC 16 and GCC 15. If none is usable, CMake warns and continues with a fallback. An explicit compiler choice takes precedence. [Choose and check your compiler](docs/INSTALL.md#choosing-a-compiler).

**Run an analysis.** From a writable directory containing the inputs, supply the path to the installed or built program and your thread count. For example:

```sh
/path/to/findhap 20
```

Add `--low-memory` for LM. Use separate working directories when keeping results from both modes. The [usage guide](docs/USAGE.md) explains thread selection and the optional scientific settings.

Inputs are `findhap.options`, `pedigree.file`, `chromosome.data` and
`genotypes.txt`, plus any [active prior files](docs/REUSING_PRIORS.md#set-up-an-update). Run the independent input auditor
before inference if you want a detailed report:

```sh
/path/to/TurboHap/build/turbohap-validate-inputs --directory /path/to/inputs
```

To save the optional improved console output and diagnostics separately:

```sh
/path/to/TurboHap/build/findhap 20 --stdout=modern > run.log 2> diagnostics.log
```

Legacy STDOUT is the default. The console selection does not change result-file
formats. See [console output and run logs](docs/USAGE.md#console-output-and-run-logs).

- [Installation and platform instructions](docs/INSTALL.md)
- [Inputs, outputs, CPU policies and options](docs/USAGE.md)
- [Standalone input validator](docs/INPUT_VALIDATION.md)
- [Output compatibility and verification results](docs/COMPATIBILITY.md)
- [Small installation example](examples/README.md)

## Manuscript

The manuscript and supplement use **TurboHap v1.6.0** for all code and benchmark results. The paper describes the FindHap algorithm, the implementation and the nine-dataset study. [Manuscript (PDF)](docs/paper/v1.6.0/turbohap_manuscript_201126.pdf) · [Supplementary methods (PDF)](docs/paper/v1.6.0/turbohap_supplement_201126.pdf) · [v1.10.0 benchmarks](docs/turbohap_benchmarks_241226.md) · [Original October study](https://github.com/adrian-greenneuron/TurboHap/tree/v1.5.0/docs/paper)

## Licence and commercial use

**Free for non-commercial academic research and teaching. Commercial use
requires a paid licence.** This includes paid imputation, genetic evaluation
and consultancy delivered by universities, charities or government
institutions, even when charges only recover costs. Ordinary research grants
do not by themselves make academic research commercial.

The source code is available under the **TurboHap Academic Research Licence**,
issued by Green Neuron Ltd, trading as Green Neuron AI.
Using TurboHap gives us no ownership of your data or results. Publications
must acknowledge TurboHap and the original FindHap method. See the
[licence](LICENSE), [citation](CITATION.cff) and
[credits](docs/ACKNOWLEDGEMENTS.md), or contact
[Adrian Carr](mailto:adrian.carr@greenneuron.ai) for commercial licensing.

The original FindHap algorithm and Fortran program were developed by
Paul M. VanRaden at USDA. Original attribution and licence notices are retained.
