#!/usr/bin/env python3
"""Check the Python packages built by build_wheels.yml before any of them is uploaded.

usage: check-wheels.py DIST_DIR GIT_REF [--no-arm64]

Fails if an expected file is missing, if the files do not all have one version, or if GIT_REF is the tag of a release
(X.Y.Z exactly) or a release candidate (X.Y.ZrcN or X.Y.Z-rcN) and that is not the version of the files.
--no-arm64: the Linux arm64 wheels were not built.
A wheel may also be tagged for an older manylinux or macOS than expected (auditwheel adds such tags when a wheel
qualifies), but each expected wheel needs a file of its own.

Writes to $GITHUB_OUTPUT, if that is set, true or false for
  release   GIT_REF is a release tag: upload to PyPI
  testpypi  upload to TestPyPI: a release or release candidate tag, or a branch build of anything but a release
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


def is_release(version):
    return re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version) is not None


def tag_version(ref):
    """The Python version a release or release candidate tag stands for, else None (v2.10.1, 2.10.1-test, a branch)."""
    match = re.fullmatch(r"refs/tags/([0-9]+\.[0-9]+\.[0-9]+)(?:-?(rc[0-9]+))?", ref)
    return match.group(1) + (match.group(2) or "") if match else None


def upload_to_pypi(ref):
    return is_release(tag_version(ref) or "")


def upload_to_testpypi(ref, version):
    """A branch build on a tagged commit has the version of the tag. For a release candidate that is the same package, but
    only the release tag may upload a release: files already on TestPyPI are kept, so its own would be dropped."""
    return tag_version(ref) is not None or (ref.startswith("refs/heads/") and not is_release(version))


def parse(name):
    """Split a wheel name into what must match exactly and the oldest OS version among its platform tags."""
    prefix, _, platforms = name.removesuffix(".whl").rpartition("-")
    for alias, policy in (("manylinux1_", "manylinux_2_5_"), ("manylinux2010_", "manylinux_2_12_"),
                          ("manylinux2014_", "manylinux_2_17_")):
        platforms = platforms.replace(alias, policy)
    tags = [re.fullmatch(r"(manylinux|macosx)_(\d+)_(\d+)_(\w+)", tag) for tag in platforms.split(".")]
    if not name.endswith(".whl") or not all(tags):
        return name, (0, 0)
    systems = sorted({f"{tag[1]}_{tag[4]}" for tag in tags})
    return (prefix, *systems), min((int(tag[2]), int(tag[3])) for tag in tags)


def match_files(expected, files):
    """Return (expected names without a file, files that match none)."""
    # Oldest first on both sides, so a file that would do for two expected wheels is used for the stricter one
    unused = sorted(files, key=lambda name: (parse(name)[1], name))
    missing = []
    for name in sorted(expected, key=lambda name: (parse(name)[1], name)):
        key, newest = parse(name)
        found = next((file for file in unused if parse(file)[0] == key and parse(file)[1] <= newest), None)
        if found:
            unused.remove(found)
        else:
            missing.append(name)
    return sorted(missing), sorted(unused)


def expected_files(version, arm64=True):
    wheels = [(python, platform) for python in PYTHONS for platform in PLATFORMS if arm64 or platform != ARM64_LINUX]
    wheels += [(python, "manylinux2014_x86_64.manylinux_2_17_x86_64") for python in MANYLINUX2014_PYTHONS]
    return {f"pyuda-{version}-{python}-{platform}.whl" for python, platform in wheels} | {
        f"uda-{version}-py3-none-any.whl", f"uda-{version}.tar.gz"}


def check(files, ref, arm64=True):
    """Return (errors, unexpected files, version)."""
    versions = {name: name.removesuffix(".tar.gz").split("-")[1] for name in files if "-" in name}
    if not versions:
        return ["no packages found"], [], None
    version = tag_version(ref)
    if version is None:
        if len(set(versions.values())) > 1:
            return [f"more than one version: {', '.join(sorted(set(versions.values())))}"], [], None
        version = next(iter(versions.values()))
    wrong = [f"version is not {version}: {name}" for name in sorted(versions) if versions[name] != version]
    if wrong:
        return wrong, [], version
    missing, unexpected = match_files(expected_files(version, arm64), files)
    return [f"missing: {name}" for name in missing], unexpected, version


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("dist")
    parser.add_argument("ref")
    parser.add_argument("--no-arm64", action="store_true")
    args = parser.parse_args()

    files = os.listdir(args.dist)
    errors, unexpected, version = check(files, args.ref, not args.no_arm64)
    for name in unexpected:
        print(f"::warning::not in the expected set (scripts/ci/check-wheels.py): {name}")
    for error in errors:
        print(f"::error::{error}")
    if errors:
        return 1
    release = upload_to_pypi(args.ref)
    testpypi = upload_to_testpypi(args.ref, version)
    print(f"{len(files)} files, none missing; version {version}; PyPI: {release}; TestPyPI: {testpypi}")
    if args.ref.startswith("refs/heads/") and not testpypi:
        print(f"::notice::TestPyPI upload skipped: {version} is a release, and only the tag {version} may upload it")
    elif args.ref.startswith("refs/tags/") and not testpypi:
        print(f"::notice::nothing is uploaded: {args.ref} is not a release (X.Y.Z) or release candidate (X.Y.ZrcN) tag")
    if "GITHUB_OUTPUT" in os.environ:
        with open(os.environ["GITHUB_OUTPUT"], "a") as output:
            print(f"release={str(release).lower()}\ntestpypi={str(testpypi).lower()}", file=output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
