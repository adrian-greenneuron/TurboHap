#!/usr/bin/env python3
"""Rebuild the TurboHap prior benchmarks from one published synthetic dataset."""

import argparse
import errno
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile
from contextlib import ExitStack


INPUTS = ("chromosome.data", "findhap.options", "genotypes.txt", "pedigree.file")
PRIORS = {"hap.list": "hap.listpriors", "hap.found": "hap.foundpriors", "hap.Xseg": "hap.Xseg"}
MANIFEST = Path(__file__).resolve().with_name("checksums.json")


def verify_size(path, expected):
    size = path.stat().st_size
    if size != expected["size"]:
        raise ValueError(f"{path}: expected {expected['size']} bytes, found {size}")


def verify_digest(path, digest, expected):
    if digest.hexdigest() != expected["sha256"]:
        raise ValueError(f"{path}: SHA-256 differs from the published checksum")


def verify_file(path, expected):
    verify_size(path, expected)
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(4 * 1024**2), b""):
            digest.update(block)
    verify_digest(path, digest, expected)


def open_source(source, scratch, datasets):
    zipped = source.is_file()
    size = (source if zipped else source / "genotypes.txt").stat().st_size
    matches = [d for d in datasets.values()
               if (d["archive_identity"] if zipped else d["source"]["genotypes.txt"])["size"] == size]
    if len(matches) != 1:
        raise ValueError("Expected a published parent dataset listed in checksums.json")
    entry = matches[0]
    if zipped:
        verify_file(source, entry["archive_identity"])
        extracted = scratch / "archive"
        extracted.mkdir()
        prefix = Path(entry["archive"]).stem
        with zipfile.ZipFile(source) as archive:
            for name in INPUTS:
                member = archive.getinfo(f"{prefix}/{name}")
                if member.file_size != entry["source"][name]["size"]:
                    raise ValueError(f"{source}: wrong member size for {name}")
                with archive.open(member) as reader, (extracted / name).open("xb") as writer:
                    shutil.copyfileobj(reader, writer, 4 * 1024**2)
        source = extracted
    return source, entry


def split_animals(source, entry, seed, update):
    """Keep source row order and include recorded ancestors in the seed pedigree."""
    pedigree_path = source / "pedigree.file"
    pedigree = {}
    with pedigree_path.open("rb") as stream:
        for row in stream:
            _, animal, sire, dam, birth, *_ = row.split()
            pedigree[int(animal)] = (int(birth), int(sire), int(dam))

    genotypes = source / "genotypes.txt"
    expected = entry["source"]["genotypes.txt"]
    verify_size(genotypes, expected)
    digest = hashlib.sha256()
    animals = set()
    with genotypes.open("rb") as stream:
        for row in stream:
            digest.update(row)
            animals.add(int(row[:10]))
    verify_digest(genotypes, digest, expected)
    if len(animals) != entry["animals"]:
        raise ValueError("Unexpected number of genotyped animals")

    ordered = sorted(animals, key=lambda animal: (pedigree[animal][0], animal))
    new = set(ordered[-entry["new_animals"]:])
    ancestors = animals - new
    pending = list(ancestors)
    while pending:
        for parent in pedigree[pending.pop()][1:]:
            if parent in pedigree and parent not in ancestors:
                ancestors.add(parent)
                pending.append(parent)
    with pedigree_path.open("rb") as reader, (seed / "pedigree.file").open("xb") as writer:
        for row in reader:
            if int(row.split(None, 2)[1]) in ancestors:
                writer.write(row)
    with ExitStack() as stack:
        historical = stack.enter_context((seed / "genotypes.txt").open("xb"))
        delta = stack.enter_context((update / "genotypes.txt").open("xb"))
        with genotypes.open("rb") as reader:
            for row in reader:
                animal = int(row[:10])
                (delta if animal in new else historical).write(row)


def build_reference(seed, source, executable, threads):
    shutil.copyfile(source / "chromosome.data", seed / "chromosome.data")
    options = (source / "findhap.options").read_bytes().splitlines(keepends=True)
    fields = options[0].split()
    fields[6:8] = [b"0", b"0"]  # Omit the large haplotype and genotype text exports during seeding.
    options[0] = b" ".join(fields) + b"\n"
    (seed / "findhap.options").write_bytes(b"".join(options))
    log = seed / "reference.log"
    with log.open("wb") as stream:
        subprocess.run([executable, str(threads), "--stdout=modern"], cwd=seed,
                       env=dict(os.environ, LC_ALL="C", OMP_DYNAMIC="FALSE", OMP_NUM_THREADS=str(threads)),
                       stdout=stream, stderr=subprocess.STDOUT, check=True)
    with log.open("rb") as stream:
        if not any(b"Program findhap completed normally" in line for line in stream):
            raise ValueError(f"Reference did not finish normally. See {log}")


def share_input(source, dest):
    try:
        os.link(source, dest)
    except OSError as exc:
        if exc.errno not in (errno.EPERM, errno.EACCES, errno.ENOTSUP, errno.ENOSYS, errno.EXDEV, errno.EMLINK):
            raise
        shutil.copyfile(source, dest)


def prepare(source, output, scratch, executable, threads, new_animals):
    datasets = json.loads(MANIFEST.read_text())["datasets"]
    source, entry = open_source(source, scratch, datasets)
    if new_animals is not None and new_animals != entry["new_animals"]:
        if str(new_animals) not in entry.get("alternate_updates", {}):
            raise ValueError(f"No verified {new_animals:,}-animal update for this parent dataset")
        entry = {**entry, **entry["alternate_updates"][str(new_animals)]}
    print(f"Checking inputs for {entry['animals']:,} animals × {entry['loci']:,} loci", flush=True)
    for name in ("pedigree.file", "chromosome.data", "findhap.options"):
        verify_file(source / name, entry["source"][name])
    ready = scratch / "ready"
    ready.mkdir()
    seed = scratch / "seed"
    seed.mkdir()
    update = ready / "update"
    update.mkdir()
    cases = [update]
    derived = entry["derived"]
    split_animals(source, entry, seed, update)
    for name in ("genotypes.txt", "pedigree.file"):
        verify_file(seed / name, derived[f"seed/{name}"])
    if "resubmit-all" in entry["workloads"]:
        refresh = ready / "resubmit-all"
        refresh.mkdir()
        shutil.copyfile(source / "genotypes.txt", refresh / "genotypes.txt")
        cases.append(refresh)

    print("Building the historical reference in Standard mode", flush=True)
    build_reference(seed, source, executable, threads)
    for original, carried in PRIORS.items():
        (seed / original).rename(update / carried)
    for name in ("findhap.options", "chromosome.data", "pedigree.file"):
        shutil.copyfile(source / name, update / name)
    checks = {}
    for case in cases:
        expected = dict(entry["source"])
        if case.name != "resubmit-all":
            expected["genotypes.txt"] = derived[f"{case.name}/genotypes.txt"]
        expected.update({name: derived[f"priors/{name}"] for name in PRIORS.values()})
        for name, record in sorted(expected.items()):
            path = case / name
            if case != update and name != "genotypes.txt":
                if name == "hap.Xseg":  # TurboHap rewrites this file during an update.
                    shutil.copyfile(update / name, path)
                else:
                    share_input(update / name, path)
            stat = path.stat()
            identity = (stat.st_dev, stat.st_ino)
            if checks.get(identity) != record or not stat.st_ino:
                verify_file(path, record)
                checks[identity] = record
        listing = "".join(f"{v['sha256']}  {k}\n" for k, v in sorted(expected.items())).encode("ascii")
        checksum_file = case / "SHA256SUMS"
        checksum_file.write_bytes(listing)
        verify_file(checksum_file, entry["workloads"][case.name]["SHA256SUMS"])
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"Output already exists: {output}")
    ready.rename(output)
    print(f"Verified seven inputs per workload in {output} ({', '.join(p.name for p in cases)})", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Zenodo benchmark ZIP or extracted directory containing the four inputs")
    parser.add_argument("output", type=Path, help="new directory for the verified benchmark inputs")
    parser.add_argument("--turbohap", required=True, help="public TurboHap v1.8.0 findhap executable for reference generation")
    parser.add_argument("--threads", type=int, default=20, help="workers for the one-off reference build (default: 20)")
    parser.add_argument("--new-animals", type=int, help="select the 12,500-animal alternate update for the million-animal dataset")
    args = parser.parse_args()
    executable = shutil.which(args.turbohap)
    if not executable or args.threads < 1:
        parser.error("supply an executable TurboHap path and a positive number of threads")
    output = args.output.absolute()
    if output.exists() or output.is_symlink():
        parser.error(f"output already exists: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    scratch = Path(tempfile.mkdtemp(prefix=f".{output.name}-", dir=output.parent))
    try:
        prepare(args.source.resolve(strict=True), output, scratch, str(Path(executable).resolve()),
                args.threads, args.new_animals)
    except (OSError, ValueError, KeyError, zipfile.BadZipFile, subprocess.CalledProcessError, KeyboardInterrupt) as exc:
        print(f"Preparation failed: {exc}\nWorking files retained in {scratch}", file=sys.stderr)
        return 1
    shutil.rmtree(scratch)
    return 0


if __name__ == "__main__":
    sys.exit(main())
