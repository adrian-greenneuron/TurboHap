# TurboHap v1.9.1

This patch adds self-contained Linux executables and updates processor selection for native builds.

- **Linux x86-64 and Arm64 executables.** Extract the archive for your architecture and run Standard or LM. Use `bin/findhap --runtime-info` to see which engine was selected.
- **Native builds.** TurboHap checks the CPU, operating-system features and compiler support when choosing a native build configuration. Compiling on your production CPU remains the recommended route for maximum performance.

The published runtime and memory data are from v1.9.0. The inference implementation and input and output formats are shared with that release.

- [Linux installation and download checks](INSTALL.md)
- [Building on Apple silicon](../MACOS.md)
- [Published v1.9.0 benchmarks](turbohap_benchmarks_051226.md) and [prior updates](turbohap_prior_benchmarks_061226.md)

The release assets include the source ZIP, two Linux archives and SHA-256 checksums.
