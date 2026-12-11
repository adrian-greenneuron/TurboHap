"""Compare Arm64 CMake compiler commands against a reviewed recipe table."""
import argparse
import json
from pathlib import Path
import shlex


EXPECTATIONS = (
    Path(__file__).with_name("linux_arm64_recipe_expectations.json")
)

# These settings describe the entry point, a compiler library probe or common
# TurboHap defaults. They do not select a processor's workload policy.
NON_RECIPE_DEFINITIONS = {
    "FINDHAP_ENGINE_NAMESPACE",
    "FINDHAP_ENTRY_POINT",
    "FINDHAP_HAS_FLOAT_TO_CHARS",
    "FINDHAP_INDEX_MIN_LENGTH",
    "FINDHAP_MODERN_STDOUT_DEFAULT",
}


def check_profile(name, compile_commands, expectations):
    profile = expectations["profiles"][name]
    expected_engines = expectations["engines"]
    workload = set(expectations["workloads"][profile["workload"]]) | set(profile["definitions"])
    checked = set()
    for row in json.loads(compile_commands.read_text()):
        if Path(row["file"]).name != "findhap.cpp":
            continue
        command = shlex.split(row["command"])
        namespaces = [word.partition("=")[2] for word in command
                      if word.startswith("-DFINDHAP_ENGINE_NAMESPACE=")]
        if len(namespaces) != 1 or namespaces[0] not in expected_engines or namespaces[0] in checked:
            raise ValueError(f"{name}: missing, duplicate or unknown engine namespace {namespaces}")
        engine, = namespaces
        checked.add(engine)
        target_flags = [word for word in command if word.startswith("-m")]
        if target_flags != profile["target_flags"]:
            raise ValueError(f"{name}/{engine}: target {target_flags}, expected {profile['target_flags']}")
        definitions = {word[2:] for word in command if word.startswith("-DFINDHAP_")
                       and word[2:].partition("=")[0] not in NON_RECIPE_DEFINITIONS}
        overrides = [word for word in command if word.startswith("-UFINDHAP_")]
        if overrides:
            raise ValueError(f"{name}/{engine}: unexpected macro removal {overrides}")
        expected = workload | set(expected_engines[engine])
        if definitions != expected:
            missing = ", ".join(sorted(expected - definitions)) or "none"
            extra = ", ".join(sorted(definitions - expected)) or "none"
            raise ValueError(f"{name}/{engine}: missing definitions {missing}. Unexpected definitions {extra}.")
    if checked != expected_engines.keys():
        raise ValueError(f"{name}: missing inference engines {sorted(expected_engines.keys() - checked)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle_directory", type=Path)
    args = parser.parse_args()
    expectations = json.loads(EXPECTATIONS.read_text())
    for name in expectations["profiles"]:
        try:
            check_profile(name, args.bundle_directory / name / "compile_commands.json", expectations)
        except (OSError, ValueError) as error:
            parser.exit(1, f"{error}\n")
        print(f"PASS {name} · all four inference engines")
