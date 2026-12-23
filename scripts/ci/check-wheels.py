#!/usr/bin/env python3
"""Check the Python packages built by build_wheels.yml before any of them is uploaded.

usage: check-wheels.py DIST_DIR GIT_REF [--no-arm64]

Fails if an expected file is missing, if the files do not all have one version, or if GIT_REF is a release tag
(refs/tags/X.Y.Z exactly) and that version is not X.Y.Z. --no-arm64: the Linux arm64 wheels were not built.
Writes release=true or release=false (is GIT_REF a release tag?) to $GITHUB_OUTPUT if that is set.
"""

import argparse
import os
import re
import sys

# The published set. Update it with the platforms in build_wheels.yml and the Pythons cibuildwheel builds.
PYTHONS = ["cp39-cp39", "cp310-cp310", "cp311-cp311", "cp312-cp312", "cp313-cp313", "cp314-cp314", "cp314-cp314t",
           "cp315-cp315", "cp315-cp315t"]
MANYLINUX2014_PYTHONS = PYTHONS[:5]    # newer NumPy wheels need glibc 2.28
ARM64_LINUX = "manylinux_2_28_aarch64"
PLATFORMS = ["manylinux_2_28_x86_64", ARM64_LINUX, "macosx_13_0_x86_64", "macosx_14_0_arm64", "win_amd64"]


def release_version(ref):
    """X.Y.Z if ref is the tag X.Y.Z exactly, else None (2.10.1rc1, v2.10.1, 2.10.1-test, a branch)."""
    match = re.fullmatch(r"refs/tags/([0-9]+\.[0-9]+\.[0-9]+)", ref)
    return match.group(1) if match else None


def expected_files(version, arm64=True):
    wheels = [(python, platform) for python in PYTHONS for platform in PLATFORMS if arm64 or platform != ARM64_LINUX]
    wheels += [(python, "manylinux2014_x86_64.manylinux_2_17_x86_64") for python in MANYLINUX2014_PYTHONS]
    return {f"pyuda-{version}-{python}-{platform}.whl" for python, platform in wheels} | {
        f"uda-{version}-py3-none-any.whl", f"uda-{version}.tar.gz"}


def check(files, ref, arm64=True):
    """Return (errors, unexpected files)."""
    versions = {name: name.removesuffix(".tar.gz").split("-")[1] for name in files if "-" in name}
    if not versions:
        return ["no packages found"], []
    version = release_version(ref)
    if version is None:
        if len(set(versions.values())) > 1:
            return [f"more than one version: {', '.join(sorted(set(versions.values())))}"], []
        version = next(iter(versions.values()))
    wrong = [f"version is not {version}: {name}" for name in sorted(versions) if versions[name] != version]
    if wrong:
        return wrong, []
    expected = expected_files(version, arm64)
    return [f"missing: {name}" for name in sorted(expected - set(files))], sorted(set(files) - expected)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("dist")
    parser.add_argument("ref")
    parser.add_argument("--no-arm64", action="store_true")
    args = parser.parse_args()

    files = os.listdir(args.dist)
    errors, unexpected = check(files, args.ref, not args.no_arm64)
    for name in unexpected:
        print(f"::warning::not in the expected set (scripts/ci/check-wheels.py): {name}")
    for error in errors:
        print(f"::error::{error}")
    if errors:
        return 1
    release = "true" if release_version(args.ref) else "false"
    print(f"{len(files)} files, none missing; release tag: {release}")
    if "GITHUB_OUTPUT" in os.environ:
        with open(os.environ["GITHUB_OUTPUT"], "a") as output:
            print(f"release={release}", file=output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
