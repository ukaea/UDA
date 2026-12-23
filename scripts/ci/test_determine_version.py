"""Tests of cmake/DetermineVersion.cmake in a temporary git repository, and of how the Python versions sort.

Run: python3 scripts/ci/test_determine_version.py (needs git, cmake and the Python package "packaging")
"""

import io
import os
import pathlib
import re
import subprocess
import tarfile
import tempfile
import unittest

from packaging.version import Version

SOURCE = pathlib.Path(__file__).resolve().parents[2]
MODULE = SOURCE / "cmake" / "DetermineVersion.cmake"
PLACEHOLDER = re.search(r"GIT_ARCHIVE_DESCRIBE \[\[(.*)\]\]", (SOURCE / "CMakeLists.txt").read_text()).group(1)


class DetermineVersion(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.repository = temporary.name
        self.git("init", "-q")
        self.commit()

    def git(self, *args, date=None):
        subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@example.org", "-c", "commit.gpgsign=false",
                        "-c", "tag.gpgsign=false", *args], cwd=self.repository, check=True,
                       stdout=subprocess.DEVNULL, env={**os.environ, **({"GIT_COMMITTER_DATE": date} if date else {})})

    def commit(self, count=1):
        for _ in range(count):
            self.git("commit", "-q", "--allow-empty", "-m", "commit")

    def version(self, describe=PLACEHOLDER):
        """Return (VERSION, UDA_VERSION_PRERELEASE, UDA_PYTHON_VERSION)."""
        with tempfile.NamedTemporaryFile("w", suffix=".cmake") as script:
            script.write(f'set( GIT_ARCHIVE_DESCRIBE [[{describe}]] )\ninclude( "{MODULE}" )\n'
                         'message( "<${VERSION}|${UDA_VERSION_PRERELEASE}|${UDA_PYTHON_VERSION}>" )\n')
            script.flush()
            result = subprocess.run(["cmake", "-P", script.name], cwd=self.repository, check=True, text=True,
                                    capture_output=True)
        return tuple(re.search("<(.*)>", result.stderr).group(1).split("|"))

    def test_versions_sort_in_release_order(self):
        steps = [("2.10.0", 0, "2.10.0"), (None, 5, r"2\.10\.0\.post5\.dev\d+"), ("2.10.1rc1", 0, "2.10.1rc1"),
                 (None, 3, r"2\.10\.1rc1\.post3\.dev\d+"), ("2.10.1-rc2", 0, "2.10.1rc2"),
                 (None, 1, r"2\.10\.1rc2\.post1\.dev\d+"), ("2.10.1", 0, "2.10.1")]
        versions = []
        for tag, commits, expected in steps:
            self.commit(commits)
            if tag:
                self.git("tag", tag)
            versions.append(self.version()[2])
            self.assertRegex(versions[-1], f"^{expected}$")
            self.assertEqual(str(Version(versions[-1])), versions[-1], "not in normal form")
        parsed = [Version(version) for version in versions]
        self.assertTrue(all(a < b for a, b in zip(parsed, parsed[1:])), versions)

    def test_project_version_is_numeric(self):
        self.git("tag", "2.10.1rc1")
        self.assertEqual(self.version(), ("2.10.1", "rc1", "2.10.1rc1"))
        self.commit(3)
        self.assertEqual(self.version()[:2], ("2.10.1.3", "rc1"))

    def test_highest_tag_on_the_commit_wins(self):
        for options in ([], ["-a", "-m", "annotated"]):
            for order in (("2.11.0rc9", "2.11.0rc10", "2.11.0"), ("2.11.0", "2.11.0rc10", "2.11.0rc9")):
                for tag in order:
                    self.git("tag", *options, tag)
                self.assertEqual(self.version()[2], "2.11.0")
                self.git("tag", "-d", "2.11.0")
                self.assertEqual(self.version()[2], "2.11.0rc10")
                self.git("tag", "-d", "2.11.0rc9", "2.11.0rc10")

    def archived(self):
        """What git archive puts in place of the placeholder in CMakeLists.txt."""
        archive = subprocess.run(["git", "archive", "HEAD", "version"], cwd=self.repository, check=True,
                                 capture_output=True).stdout
        with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
            return tar.extractfile("version").read().decode()

    def test_git_archive(self):
        # tags on one commit (annotated or not), and what the archive records
        cases = [
            ({"2.10.1": False}, "2.10.1"),
            ({"2.10.1": True}, "2.10.1"),
            ({"2.10.1rc1": False}, "2.10.1rc1"),
            ({"2.10.1rc1": True}, "2.10.1rc1"),
            ({"2.10.1rc1": False, "2.10.1": False}, "2.10.1"),
            ({"2.10.1rc1": False, "2.10.1": True}, "2.10.1"),
            ({"2.10.1rc1": True, "2.10.1": True}, "2.10.1"),
            # git prefers an annotated tag and records only one, so this archive cannot tell that it is the release.
            # Hence the rule to annotate release tags, and the check of the tag in build_wheels.yml.
            ({"2.10.1rc1": True, "2.10.1": False}, "2.10.1rc1"),
        ]
        pathlib.Path(self.repository, ".gitattributes").write_text("version export-subst\n")
        pathlib.Path(self.repository, "version").write_text(PLACEHOLDER)
        self.git("add", ".")
        self.commit()
        self.git("tag", "-a", "-m", "previous release", "2.10.0")
        for tags, expected in cases:
            self.commit()
            for second, (tag, annotated) in enumerate(tags.items()):
                self.git("tag", *(["-a", "-m", tag] if annotated else []), tag, date=f"2026-01-01T00:00:0{second}")
            with self.subTest(tags):
                self.assertEqual(self.archived(), expected)
                self.assertEqual(self.version(self.archived())[2], expected)
            self.git("tag", "-d", *tags)
        self.git("tag", "2.10.1")
        self.commit(2)
        self.assertRegex(self.archived(), "^2.10.1-2-g[0-9a-f]+$")
        self.assertRegex(self.version(self.archived())[2], r"^2\.10\.1\.post2\.dev\d+$")

    def test_archive_without_a_version_is_refused(self):
        for describe in ("", PLACEHOLDER.replace("$Format:", "").rstrip("$")):    # no tag, git before 2.35
            with self.assertRaises(subprocess.CalledProcessError) as error:
                self.version(describe)
            self.assertIn("does not record its UDA version", error.exception.stderr)

    def test_archive_text(self):
        self.assertEqual(self.version("2.10.1-rc1"), ("2.10.1", "rc1", "2.10.1rc1"))
        self.assertEqual(self.version("2.10.0-5-g0000001f"), ("2.10.0.5", "", "2.10.0.post5.dev31"))
        self.assertEqual(self.version("2.10.0-5-g" + "f" * 40)[2], f"2.10.0.post5.dev{16 ** 15 - 1}")

    def test_other_suffixes_are_not_release_candidates(self):
        for tag in ("2.10.1rc", "2.10.1rc1-test", "2.10.1-beta1"):
            self.assertEqual(self.version(tag), ("2.10.1", "", "2.10.1"), tag)

    def test_no_tag(self):
        self.assertEqual(self.version(), ("0.0.0", "", "0.0.0"))


if __name__ == "__main__":
    unittest.main()
