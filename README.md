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
| TurboHap | 2 min 47 s (153.5× faster) | 13.6 GiB (35.1% reduction) |
| TurboHap LM | 3 min 52 s (110.7× faster) | 5.1 GiB (75.7% reduction) |
<!-- OPENING_EXAMPLE_END -->

You can try either mode with the [bundled FindHap example](examples/README.md)
before running your own data.

## What changed in v1.8.0, v1.7.0 and v1.6.0

### v1.8.0 · Lower memory use and faster output

- Both modes store the previous stage’s haplotypes in less memory and format the haplotype library and inheritance records in parallel.
- LM also avoids making a second copy of genotyped animals’ haplotype assignments.
- Native Linux builds now prefer Clang with LLVM OpenMP when available.
- Across the nine Spark benchmarks, v1.8.0 reduced runtime by **14.9% in Standard** and **9.4% in LM** compared with the published v1.7.0 results, giving each dataset equal weight. Peak memory fell by **13.8%** and **30.8%**, respectively. The v1.7.0 benchmarks used GCC 13.3.0 and the v1.8.0 benchmarks used Clang 20.1.2. [Comparison with v1.7.0](docs/turbohap_release_comparison_011226.md) · [Full v1.8.0 release notes](docs/turbohap_release_notes_011226.md)

### v1.7.0 · Faster haplotype matching

- Both modes now screen up to 512 candidate haplotypes at a time. They examine the surviving candidates in the same order and apply the same matching rules. Existing commands and input files work as before.
- Native builds choose the scanner automatically, including on Intel and AMD servers and Apple silicon Macs.
- Across the nine Spark benchmarks, v1.7.0 used **13.1% less time in Standard** and **11.5% less in LM** than v1.6.0, giving each dataset equal weight. The largest change in mean peak memory was 0.13%. [Comparison with v1.6.0](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_release_comparison_221126.md) · [Full v1.7.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.7.0/docs/turbohap_release_notes_221126.md)

### v1.6.0 · New scientific options and lower memory use

- With X on the map, `--x-progeny=corrected` lets both parents contribute when reconstructing a male’s autosomal haplotypes from his offspring. [Illustrated X-progeny guide](docs/X_PROGENY.md)
- With `--processing-scope=chromosome`, each chromosome has its own reference eligibility, quality scores and result files. It automatically uses corrected X-progeny scoring. The default is the FindHap v3 genome-wide analysis. [Worked coverage examples](docs/PROCESSING_SCOPE.md)
- Added earlier input and capacity checks, a one-command Mac installer and automatic native processor selection. Across nine datasets, v1.6.0 ran 1.36× faster than v1.5.0 in Standard and 1.48× faster in LM, with peak memory reductions of 13% and 15%, respectively. [Full v1.6.0 release notes](https://github.com/adrian-greenneuron/TurboHap/blob/v1.6.0/docs/turbohap_release_notes_201126.md)

[Release history from v1.0.0 to v1.8.0](docs/turbohap_release_history_011226.md)

## Performance

<!-- HEADLINE_START -->
On the 250,000-animal, 20,000-locus dataset, TurboHap ran **326.5× faster** than GNU FindHap.
<!-- HEADLINE_END -->

These are the same nine simulated dairy-cattle datasets used for v1.5.0 through v1.7.0. They include uneven marker spacing, overlapping SNP panels, incomplete pedigrees, missing calls and genotyping errors.

Both TurboHap modes ran twice per dataset on an NVIDIA DGX Spark using 20 CPU threads, Clang 20.1.2 and internal NVMe storage. The tables give arithmetic means. We used GNU FindHap controls run with GNU Fortran 15.3.0 and the same inputs, settings and thread count. They have two repetitions per dataset through 100,000 animals and one for each 250,000-animal dataset. The million-animal comparison covers Standard and LM only.

![Elapsed time and peak memory by dataset and program](docs/assets/turbohap_benchmarks_011226.png)

<!-- BENCHMARK_TABLES_START -->
### Runtime

| Genotyped animals × loci | GNU FindHap | TurboHap | Speedup | TurboHap LM | Speedup |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 3m 58s | 1.96 s | 121.5× | 2.60 s | 91.2× |
| 10,000 × 80,000 | 7m 38s | 6.02 s | 76.0× | 9.88 s | 46.3× |
| 25,000 × 20,000 | 12m 44s | 4.95 s | 154.2× | 6.26 s | 122.0× |
| 25,000 × 80,000 | 21m 50s | 15.04 s | 87.1× | 22.51 s | 58.2× |
| 100,000 × 20,000 | 1h 49m 02s | 24.75 s | 264.3× | 29.45 s | 222.2× |
| 100,000 × 80,000 | 2h 3m 02s | 1m 03s | 117.8× | 1m 29s | 82.9× |
| 250,000 × 20,000 | 7h 58m 46s | 1m 28s | 326.5× | 1m 31s | 316.4× |
| 250,000 × 80,000 | 7h 8m 23s | 2m 47s | 153.5× | 3m 52s | 110.7× |
| 1,000,000 × 80,000 | Not run | 16m 28s | — | 21m 13s | — |

### Peak memory

Peak process RSS is given in GiB. Reductions are relative to GNU FindHap.

| Genotyped animals × loci | GNU FindHap | TurboHap | Reduction | TurboHap LM | Reduction |
| --- | --- | --- | --- | --- | --- |
| 10,000 × 20,000 | 2.213 | 0.287 | 87.0% | 0.198 | 91.1% |
| 10,000 × 80,000 | 8.578 | 0.765 | 91.1% | 0.423 | 95.1% |
| 25,000 × 20,000 | 2.385 | 0.585 | 75.5% | 0.364 | 84.8% |
| 25,000 × 80,000 | 9.243 | 1.645 | 82.2% | 0.793 | 91.4% |
| 100,000 × 20,000 | 3.669 | 2.013 | 45.1% | 1.194 | 67.5% |
| 100,000 × 80,000 | 12.591 | 5.762 | 54.2% | 2.339 | 81.4% |
| 250,000 × 20,000 | 8.325 | 5.102 | 38.7% | 3.088 | 62.9% |
| 250,000 × 80,000 | 20.893 | 13.567 | 35.1% | 5.070 | 75.7% |
| 1,000,000 × 80,000 | Not run | 65.906 | — | 26.905 | — |
<!-- BENCHMARK_TABLES_END -->

Both TurboHap modes matched their reference output files on all nine datasets.
In the eight comparisons with GNU FindHap, nine files matched byte for byte.
The tenth, `cross.overs`, contained the same records in a different order.
See [output compatibility](docs/COMPATIBILITY.md) for how the files were compared.

See the [full benchmark method, figures and individual observations](docs/turbohap_benchmarks_011226.md)
and [synthetic-dataset recipe](docs/SYNTHETIC_DATASETS.md).
The exact inputs for all nine benchmarks are available on Zenodo.

[![Benchmark dataset DOI 10.5281/zenodo.24144449](https://zenodo.org/badge/DOI/10.5281/zenodo.24144449.svg)](https://doi.org/10.5281/zenodo.24144449)

Runtime includes reading, computation, buffered writing and LM scratch activity;
memory is peak process RSS. Performance depends on the data, settings, storage,
hardware and competing load. Timed runs used the optional modern console mode.

## Install and run

Download the source ZIP from the v1.8.0 release’s **Assets**. Extract it and open the folder containing `CMakeLists.txt`. The source package includes the small example used to check your installation.

**Linux, including Intel, AMD and Arm servers.** On Debian or Ubuntu, install the build tools, then build on the computer that will run TurboHap.

```sh
sudo apt update
sudo apt install build-essential clang libomp-dev lld cmake python3
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
./build/findhap --help
python3 examples/check_installation.py
```

**Apple Silicon Mac.** Install Apple’s Command Line Tools and native Homebrew if needed. From the extracted folder, run:

```sh
sh tools/install-macos.sh
```

The installer builds the software, checks both modes on the example and places the programs in `~/Applications/TurboHap/bin/`. See the [Mac guide](MACOS.md) for the prerequisites and [installation guide](docs/INSTALL.md) for portable builds, Windows through WSL2 and details for other Linux distributions.

**Run an analysis.** From a writable directory containing the inputs, supply the path to the installed or built program and your thread count. For example:

```sh
/path/to/findhap 20
```

Add `--low-memory` for LM. Use separate working directories when keeping results from both modes. The [usage guide](docs/USAGE.md) explains thread selection and the two optional scientific settings.

Inputs are `findhap.options`, `pedigree.file`, `chromosome.data` and
`genotypes.txt`, plus any active prior files. Run the independent input auditor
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

The manuscript and supplement use **TurboHap v1.6.0** for all code and benchmark results. The paper describes the FindHap algorithm, the implementation and the nine-dataset study. [Manuscript (PDF)](docs/paper/v1.6.0/turbohap_manuscript_201126.pdf) · [Supplementary methods (PDF)](docs/paper/v1.6.0/turbohap_supplement_201126.pdf) · [v1.8.0 benchmarks](docs/turbohap_benchmarks_011226.md) · [Original October study](https://github.com/adrian-greenneuron/TurboHap/tree/v1.5.0/docs/paper)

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
