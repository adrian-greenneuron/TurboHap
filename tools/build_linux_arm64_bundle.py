#!/usr/bin/env python3
"""Build the self-contained Linux Arm64 executable."""
import argparse
import hashlib
import json
import platform
from pathlib import Path
import re
import shlex
import subprocess

from check_linux_arm64_recipes import EXPECTATIONS, check_profile


SOURCE = Path(__file__).resolve().parents[1]
RELEASE = ("-O3", "-funroll-loops", "-flto", "-ffp-contract=off")
SVE2 = "-march=armv8-a+lse+sve2"
PROFILES = {
    "baseline": ("-march=armv8-a",),
    "lse": ("-march=armv8-a+lse",),
    "sve2": ("-march=armv8-a+sve2+nolse",),
    "sve2_lse": (SVE2,),
    "gb10": (SVE2, "-mtune=generic", "-DFINDHAP_NATIVE_GB10=1", "-DFINDHAP_WORKLOAD_OPTIMISATIONS=1"),
    "axion": (SVE2, "-mtune=neoverse-v2"),
    "axion_n3": (SVE2, "-mtune=neoverse-n3"),
    "orin": ("-march=armv8-a+lse", "-mtune=cortex-a78ae"),
}
LINUX_ARM_PROFILES = {
    **dict.fromkeys(("baseline", "lse", "sve2", "sve2_lse"), "FINDHAP_GENERIC_ARM_NEON=1"),
    "axion": "FINDHAP_NATIVE_NEOVERSE_V2=1",
    "axion_n3": "FINDHAP_NATIVE_NEOVERSE_N3=1",
    "orin": "FINDHAP_NATIVE_TEGRA234=1",
}


def execute(command, directory, log):
    with log.open("w") as stream:
        subprocess.run(command, cwd=directory, stdout=stream, stderr=subprocess.STDOUT, check=True)


def static_elf(binary, receipt):
    info = subprocess.check_output(["readelf", "-h", "-l", "-d", binary], text=True)
    receipt.write_text(info)
    if not re.search(r"Machine:\s+AArch64\b", info) or re.search(r"\bINTERP\b|\(NEEDED\)", info):
        raise ValueError(f"{binary} must be an AArch64 ELF without a dynamic loader or shared dependencies")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def build(args):
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    archive = args.openmp.resolve(strict=True)
    if archive.suffix != ".a" or not (archive.parent / "omp.h").is_file():
        raise ValueError("Supply a static LLVM OpenMP archive with omp.h in the same directory")
    gcc = f"--gcc-install-dir={args.gcc_install_dir.resolve(strict=True)}"
    lld = f"--ld-path={args.linker.absolute()}"
    compiler = str(args.compiler.absolute())
    expectations = json.loads(EXPECTATIONS.read_text())
    if PROFILES.keys() != expectations["profiles"].keys():
        raise ValueError("Bundle profiles differ from the reviewed Arm64 recipe table")
    manifest = {
        "compiler": subprocess.check_output([compiler, gcc, "--version"], text=True).splitlines()[0],
        "gcc_install_dir": str(args.gcc_install_dir),
        "openmp_sha256": digest(archive),
        "profiles": {},
    }
    assembly = ['.section .rodata']
    for name, flags in PROFILES.items():
        engine = out / name
        print(f"Building {name}", flush=True)
        profile = LINUX_ARM_PROFILES.get(name)
        options = []
        if profile:
            # The native workload defaults read CMake directory definitions.
            # Supply the same marker there so the bundle shares those defaults.
            profile_file = out / f"{name}-profile.cmake"
            profile_file.write_text(f"add_compile_definitions({profile})\n")
            options = [f"-DCMAKE_PROJECT_INCLUDE={profile_file}"]
        execute(["cmake", "-S", SOURCE, "-B", engine, "-DCMAKE_BUILD_TYPE=Release",
                 "-DBUILD_TESTING=OFF", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
                 f"-DCMAKE_CXX_COMPILER={compiler}", f"-DCMAKE_CXX_FLAGS={shlex.quote(gcc)} -DTURBOHAP_SELF_CONTAINED_ENGINE=1",
                 f"-DCMAKE_EXE_LINKER_FLAGS={shlex.join(('-static', lld))}",
                 f"-DFINDHAP_RELEASE_FLAGS={shlex.join((*RELEASE, *flags))}",
                 "-DFINDHAP_PORTABLE_BUILD=OFF", "-DFINDHAP_TRY_CPU_PROFILE=OFF",
                 "-DOpenMP_CXX_FLAGS=" + shlex.join(("-fopenmp=libomp", f"-I{archive.parent}")),
                 "-DOpenMP_CXX_LIB_NAMES=omp", f"-DOpenMP_omp_LIBRARY={archive}", *options],
                out, out / f"{name}-configure.log")
        check_profile(name, engine / "compile_commands.json", expectations)
        execute(["cmake", "--build", engine, "--parallel", str(args.jobs), "--target", "findhap"],
                out, out / f"{name}-build.log")
        binary = engine / "findhap"
        static_elf(binary, out / f"{name}-elf.txt")
        if name == "baseline":
            execute([binary, "1", "--cpu-info"], out, out / "baseline-startup.log")
        manifest["profiles"][name] = {"flags": list(flags), "sha256": digest(binary)}
        if profile:
            manifest["profiles"][name]["cmake_definition"] = profile
        assembly.extend((".balign 16", f".global {name}_begin, {name}_end",
                         f".hidden {name}_begin, {name}_end", f"{name}_begin:",
                         f'.incbin "{name}/findhap"', f"{name}_end:"))
    assembly.append('.section .note.GNU-stack,"",%progbits')
    (out / "embedded_engines.S").write_text("\n".join(assembly) + "\n")
    temporary = out / "findhap.new"
    execute([compiler, gcc, lld, "-static", "-std=c++17", "-O2", "-march=armv8-a", "-mno-outline-atomics",
             "-Wall", "-Wextra", "-I", SOURCE, SOURCE / "tools/linux_arm64_bundle_launcher.cpp",
             "embedded_engines.S", "-o", temporary], out, out / "launcher-build.log")
    static_elf(temporary, out / "launcher-elf.txt")
    manifest["bundle_sha256"] = digest(temporary)
    temporary.replace(out / "findhap")
    (out / "bundle.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Built {out / 'findhap'}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, required=True, help="Path to clang++")
    parser.add_argument("--linker", type=Path, required=True, help="Path to ld.lld")
    parser.add_argument("--gcc-install-dir", type=Path, required=True)
    parser.add_argument("--openmp", type=Path, required=True, help="Path to static libomp.a")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if platform.system() != "Linux" or platform.machine() != "aarch64":
        parser.error("Build this executable on Linux Arm64")
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    build(args)
