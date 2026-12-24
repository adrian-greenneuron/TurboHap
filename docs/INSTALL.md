# Installing TurboHap

## Self-contained Linux executable

Download the archive for the architecture reported by `uname -m` and its SHA-256 file from the release assets. Choose `linux-arm64` for `aarch64` and `linux-x86_64` for `x86_64`. Both packages contain Standard and LM, examples and documentation. From your downloads directory, run the following commands, substituting your architecture in the archive name.

```sh
sha256sum -c TurboHap-v1.10.0-linux-arm64.tar.gz.sha256
tar -xzf TurboHap-v1.10.0-linux-arm64.tar.gz
cd TurboHap-v1.10.0-linux-arm64
sha256sum -c SHA256SUMS
./bin/findhap --runtime-info
python3 examples/check_installation.py --binary "$PWD/bin/findhap"
```

Use the absolute path to `bin/findhap` in your normal run directory. The launcher needs Linux permission to execute its selected engine from a memory-backed file. On a cluster that restricts this operation, use a native source build. Python is needed for the installation check.


The build installs three programs. `findhap` runs Standard or low-memory (LM) inference, `turbohap-validate-inputs` audits your input files, and `turbohap-build-info` identifies the compiler and processor settings in your executable. All three run on the CPU. They require neither Python nor a Fortran compiler for routine use.

Download the v1.10.0 source ZIP from the release’s **Assets**, extract it and open the folder containing `CMakeLists.txt`. Keep the `cmake/`, `src/`, `tools/` and `examples/` directories together. Use a fresh build directory when upgrading or changing CPUs, compilers or OpenMP runtimes. Native builds target the machine on which you compile them.

## Linux

Use `cat /etc/os-release` to identify your distribution and major version. Install the build tools for your system, then [build and check TurboHap](#build-and-check-on-linux). Under WSL2, follow the instructions for your installed Linux distribution. Native Windows builds are unsupported.

**Recommended Linux compilers.** For production builds of Standard and LM, the recommended compilers, in order of preference, are **Clang 22, Clang 21, Clang 20, GCC 16 and GCC 15**. Use LLVM OpenMP with Clang. Older compilers can still be used if they pass the build checks. APT and DNF install the version supplied by your distribution. A fresh Linux build selects the first usable recommendation it finds. For explicit selection, see [Choosing a compiler](#choosing-a-compiler).

### Debian-family Linux

On Debian and Ubuntu, install the build tools with APT.

```sh
sudo apt update
sudo apt install build-essential clang libomp-dev lld cmake python3
```

Continue to [Build and check on Linux](#build-and-check-on-linux).

### Red Hat-family Linux

Choose the DNF command for your distribution and major version.

**RHEL 9 and 10, AlmaLinux 9 and 10, Rocky Linux 9 and 10, Oracle Linux 9 and 10, CentOS Stream 9 and 10, and Fedora.** Install Clang, the LLVM OpenMP development files, the C++ standard library and the build tools.

```sh
sudo dnf install clang libomp-devel lld gcc-c++ cmake make python3
```

**Enterprise Linux 8** (RHEL, AlmaLinux, Rocky Linux and Oracle Linux). On an updated 8.10 system, install Clang, LLVM OpenMP and Python 3.11. Leave `CXX` unset for automatic selection in a fresh build directory.

```sh
sudo dnf install clang libomp-devel lld gcc-c++ cmake make python3.11
```

**Optional GCC fallback on Enterprise Linux 8.** If you choose GCC, use GCC Toolset 16 where available. The example below selects Toolset 13 explicitly on systems that provide it. Run these commands in the same Bash shell you will use to configure a fresh build directory. [Red Hat GCC Toolset guide](https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/8/html/developing_c_and_cpp_applications_in_rhel_8/additional-toolsets-for-development_developing-applications)

```sh
sudo dnf install gcc-toolset-13-gcc-c++ cmake make python3.11
source /opt/rh/gcc-toolset-13/enable
export CXX=g++
g++ --version
```

**Amazon Linux 2023.** Install Clang 22 with its matching LLVM OpenMP and linker packages. The `gcc-c++` package provides the C++ standard library headers that Clang uses. Leave `CXX` unset and configure a fresh build directory for automatic selection.

```sh
sudo dnf install clang22 libomp22-devel lld22 gcc-c++ cmake make python3
```

On Amazon Linux 2023.12 arm64, CMake selected Clang 22.1.8 automatically and the installed executable passed all 60 example checks.

**GCC fallback on Amazon Linux 2023, Enterprise Linux 9/10 and Fedora.** If the Clang toolchain is unavailable, install GCC with its GNU OpenMP runtime.

```sh
sudo dnf install gcc-c++ cmake make python3
```

If DNF cannot find a package, check `dnf repolist` or ask your administrator about your distribution’s development repositories. Once the tools are available, continue to [Build and check on Linux](#build-and-check-on-linux).

### Other Linux distributions and managed clusters

Use your distribution’s package manager or your cluster’s software modules to obtain a C++17 compiler with OpenMP, CMake 3.16 or newer, Make and Python 3.7 or newer for the example check. On a cluster, load the compiler and its matching OpenMP runtime when building and running TurboHap. Compile on a compute node of the type that will run your analyses. A login node may have a different CPU. If you need one executable for several CPU types of the same architecture, follow the [portable build instructions](#processor-support).

### Build and check on Linux

For production, use the native Release build below. From the extracted source directory, build both modes as your normal user and inspect the selected compiler and OpenMP runtime.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
./build/turbohap-build-info --build-info
```

Read `compiler` in the build report to see which version built TurboHap, and `openmp_libraries` for its runtime. For example, a report showing `Clang 21.1.8` means that TurboHap was built with Clang 21. The `--parallel 2` option controls compilation. Choose your analysis thread count when running `findhap`.

Run the bundled example. If you followed the Enterprise Linux 8 recipe, use `python3.11` in this command.

```sh
python3 examples/check_installation.py --binary ./build/findhap
```

Success ends with **all 60 output checks matched** across Standard and LM. You can then [install the programs in your account](#install-into-your-account).

#### Choosing a compiler

CMake checks each driver’s actual version and tests whether it can compile, link and run a C++17 program with OpenMP and link-time optimisation. CMake ranks the installed drivers by their reported compiler family and version. It tries the latest installed minor and patch release within each eligible major first.

| Order on a fresh Linux build | Compiler versions tried |
| --- | --- |
| 1. Explicit choice | The compiler specified with `CXX`, `CMAKE_CXX_COMPILER` or a toolchain file |
| 2. Recommended Clang | 22, then 21, then 20 |
| 3. Recommended GCC | 16, then 15 |
| 4. Older compilers | Clang 19 and earlier, then GCC 14 and earlier, in descending order within each family |
| 5. Distribution default | Used if automatic selection finds no usable compiler in the ranges above |

For example, with GCC 16 and Clang 19 installed, a fresh automatic build selects GCC 16 if it passes the build checks. On a cluster, load the module for the chosen version first. For example, to select GCC 16 explicitly for a fresh build:

```sh
g++-16 --version
cmake -S . -B build-gcc16 -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++-16
cmake --build build-gcc16 --parallel 2
./build-gcc16/turbohap-build-info --build-info
```

To choose a newer major explicitly, use its driver in a fresh build directory. An absolute path to the driver also works. For builds using LLVM’s linker, you can pass `-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld` when configuring.

**Automatic selection.** On fresh Linux builds, CMake checks the compiler drivers on your `PATH`, in CMake program and prefix paths, and in standard installation directories, including the Red Hat GCC Toolsets. It tries both compiler families in the order above. If none works, it uses the distribution’s default C++ compiler (normally `/usr/bin/c++`). If none of the five recommended compilers is usable, CMake issues a warning listing them in preference order and continues with the fallback. The warning gives the selected compiler, full version and executable path. An explicit `CXX`, `CMAKE_CXX_COMPILER` or toolchain file takes precedence. An existing build directory keeps its compiler.

### Docker and Apptainer

**Native Docker image for production.** From the extracted v1.10.0 release, build with Clang 22 on a Docker builder with the same CPU type as your production nodes. Use a separate image tag and SIF filename for each CPU type if you build for several. Rebuild without the cache when changing CPUs.

```sh
docker build --no-cache --build-arg TURBOHAP_CPU=native -t turbohap:1.10.0-native .
docker run --rm turbohap:1.10.0-native turbohap-build-info --build-info
docker run --rm turbohap:1.10.0-native python3 /usr/local/share/doc/turbohap/examples/check_installation.py --binary /usr/local/bin/findhap
```

To run an analysis, start in a writable directory containing your inputs. This command runs LM with eight threads and writes output files under your own user ID. Omit `--low-memory` for Standard.

```sh
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD:/work" turbohap:1.10.0-native findhap 8 --low-memory
```

**Native Apptainer image for production.** Save the native Docker image. On the cluster, convert the tar file to SIF once. Conversion preserves the CPU target chosen during the Docker build.

```sh
docker save -o turbohap-1.10.0-native.tar turbohap:1.10.0-native
```

Copy the tar file to the cluster and run this command in the directory containing it.

```sh
apptainer build turbohap-1.10.0-native.sif "docker-archive:$PWD/turbohap-1.10.0-native.tar"
```

Request a compute node with the matching CPU type and set `image` to the absolute SIF path. Run the following commands from the directory containing your inputs. For LM, place that directory on node-local SSD scratch with space for the workspace and outputs, then copy your results back to persistent storage.

```sh
image=/absolute/path/to/turbohap-1.10.0-native.sif
apptainer exec "$image" turbohap-build-info --build-info
apptainer exec --bind "$PWD:/work" --pwd /work "$image" findhap 8 --low-memory
```

**Portable image for mixed clusters.** Use this option when one image must run on different CPU models within Linux x86-64 or within Linux Arm64. Build a separate image for each architecture. The Dockerfile defaults to portable. A portable build can take longer and use more memory than a native build.

```sh
docker build -t turbohap:1.10.0-portable .
docker run --rm turbohap:1.10.0-portable turbohap-build-info --build-info
docker run --rm turbohap:1.10.0-portable python3 /usr/local/share/doc/turbohap/examples/check_installation.py --binary /usr/local/bin/findhap
docker save -o turbohap-1.10.0-portable.tar turbohap:1.10.0-portable
```

For Apptainer, copy the portable tar file to the cluster, convert it there, and use the resulting SIF for jobs across those CPU models.

```sh
apptainer build turbohap-1.10.0-portable.sif "docker-archive:$PWD/turbohap-1.10.0-portable.tar"
image=/absolute/path/to/turbohap-1.10.0-portable.sif
apptainer exec --bind "$PWD:/work" --pwd /work "$image" findhap 8 --low-memory
```

## macOS, Apple Silicon

Install Apple’s Command Line Tools and native Homebrew. From the extracted source folder run:

```sh
sh tools/install-macos.sh
```

The installer builds with Apple Clang and Homebrew’s OpenMP runtime, checks both modes, and makes the programs available under `~/Applications/TurboHap/bin/`. [Mac installation and troubleshooting](../MACOS.md)

## Processor support

Build on the machine that will run the analysis so TurboHap can select settings for its processor. The [illustrated processor guide](PROCESSORS.md) lists the optimised generations, explains the fallback for an unfamiliar CPU and shows how to inspect your build.

On a mixed cluster, a native Release build for each compute-node CPU type can reduce runtime and peak memory compared with a portable build. Use the portable build when sharing one executable across CPU types. A native executable may stop with an illegal-instruction error on an incompatible node, even when requesting CPU information.

To share one executable between machines of the **same architecture**, use a portable build in a fresh directory.

```sh
cmake -S . -B build-portable -DCMAKE_BUILD_TYPE=Release -DFINDHAP_PORTABLE_BUILD=ON
cmake --build build-portable --parallel 2
./build-portable/turbohap-build-info --build-info
python3 examples/check_installation.py --binary build-portable/findhap
```

On each destination, run the last two commands from the extracted source folder, using the paths to the executables you copied. The first prints the compiler, OpenMP runtime and processor settings. The second checks whether the portable build reproduces the example on that computer.

## Check the build

The installation check runs the bundled USDA example in Standard and LM at one, two and four threads. It checks all ten outputs from each run against their original FindHap sizes and SHA-256 digests, giving 60 comparisons. To check an executable in another location, supply its path with `--binary`. [Worked example](../examples/README.md)

## Install into your account

You can run the programs directly under `build/` or install them in your home directory:

```sh
cmake --install build --prefix "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
command -v findhap
turbohap-build-info --version
```

Check the path if you already have the original FindHap executable installed.

## Validate inputs and run

In a writable directory containing `findhap.options`, `pedigree.file`, `chromosome.data` and `genotypes.txt`, run:

```sh
/absolute/path/to/build/turbohap-validate-inputs --directory .
/absolute/path/to/build/findhap 10
```

To use LM, add `--low-memory`. To save progress, add `--stdout=modern > run.log 2> diagnostics.log`. Use separate directories when keeping more than one result set. [Options and science settings](USAGE.md) · [Understanding the audit report](INPUT_VALIDATION.md)

## Storage for LM

Allow space for final output and the two scratch areas on the **run directory’s filesystem**. Setting `TMPDIR` elsewhere does not redirect them. Use a disk-backed filesystem, preferably a local SSD.

For normally packed data the raw genotype cache needs about one byte per four recorded loci, summed over chip widths. The expanded workspace needs another byte per four full-map loci per genotype record, rounded at segment boundaries. For example, one million records with 80,000 assayed loci each need about 40 GB (37 GiB) for those two areas **before** rounding and output files. Other accepted genotype codes can require one byte per recorded locus in the raw cache. For a prior update whose segments partition the map, LM keeps a stage’s packed expanded workspace in RAM if it fits within 256 MiB. Larger stages use disk. The raw genotype cache still uses scratch space. TurboHap rejects [imported priors](REUSING_PRIORS.md#do-i-need-to-rebuild-my-library) with overlapping segments within a step.
