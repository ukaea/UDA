---
layout: default
title: Releases and release candidates
parent: UDA Development
nav_order: 4
---

# Releases and release candidates

This page is for maintainers. Versions come from git tags, and the
[wheel workflow](https://github.com/ukaea/UDA/blob/main/.github/workflows/build_wheels.yml) decides from the tag or
branch where the Python packages go:

| Trigger | TestPyPI | PyPI |
|---|---|---|
| Push to `develop`, `main` or `release/*` | development version, such as `2.10.0.post5.dev…` | never |
| Tag `X.Y.ZrcN` (or `X.Y.Z-rcN`) | `X.Y.ZrcN` | never |
| Tag `X.Y.Z` | `X.Y.Z` | `X.Y.Z` |
| Any other tag, a pull request, a run started by hand | no | never |

Nothing is uploaded unless every expected wheel was built with the right version. A run started by hand from the
Actions page builds every platform and publishes nothing, so it can rehearse a release.

## Cut a release candidate

1. On the release branch, check that CI passes.
2. Tag the commit with an annotated tag and push only that tag:

   ```sh
   git tag -a 2.10.1rc1 -m "UDA 2.10.1rc1"
   git push origin 2.10.1rc1
   ```

3. When the wheel workflow has finished, ask testers to
   [install the candidate from TestPyPI]({{ '/client_installation/python#test-a-release-candidate' | relative_url }}).
   The `.deb`, `.rpm` and MATLAB toolbox are artifacts of the tag's other workflow runs.
4. Fix what they find on the release branch and tag the next candidate, `2.10.1rc2`. Do not move or reuse a tag:
   TestPyPI keeps the files it already has.

Commits after a candidate get versions such as `2.10.1rc1.post3.dev…`, which sort before `2.10.1rc2` and `2.10.1`, so
testers move on to the next candidate and to the release.

A tag does not create a GitHub release. If you make one for a candidate, mark it as a pre-release, so that it does not
become the latest release.

## Release

Tag the commit `X.Y.Z` in the same way. It can be the commit of the last candidate: the release tag then takes
precedence. This publishes to PyPI, where a version can never be replaced.
