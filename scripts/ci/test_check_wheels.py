"""Tests of check-wheels.py. Run: python3 scripts/ci/test_check_wheels.py"""

import importlib.util
import pathlib
import unittest

spec = importlib.util.spec_from_file_location("check_wheels", pathlib.Path(__file__).with_name("check-wheels.py"))
check_wheels = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check_wheels)

TAG = "refs/tags/2.10.1"
BRANCH = "refs/heads/develop"
DEV = "2.9.3.post105.dev45170780152506"


class CheckWheels(unittest.TestCase):
    def test_only_an_exact_version_tag_is_a_release(self):
        self.assertEqual(check_wheels.release_version(TAG), "2.10.1")
        for ref in ("refs/tags/2.10.1rc1", "refs/tags/v2.10.1", "refs/tags/2.10.1-test", "refs/tags/2.10",
                    "refs/tags/2.10.1.1", "refs/tags/x/2.10.1", "refs/tags/2.10.1\n", "refs/heads/2.10.1", BRANCH):
            self.assertIsNone(check_wheels.release_version(ref), ref)

    def test_full_set_passes(self):
        self.assertEqual(check_wheels.check(check_wheels.expected_files("2.10.1"), TAG), ([], [], "2.10.1"))
        self.assertEqual(check_wheels.check(check_wheels.expected_files(DEV), BRANCH), ([], [], DEV))

    def test_missing_file_is_named(self):
        for name in ("pyuda-2.10.1-cp312-cp312-manylinux_2_28_aarch64.whl", "uda-2.10.1.tar.gz"):
            files = check_wheels.expected_files("2.10.1") - {name}
            self.assertEqual(check_wheels.check(files, TAG)[0], [f"missing: {name}"])

    def test_arm64_is_required_unless_excluded(self):
        files = check_wheels.expected_files(DEV, arm64=False)
        self.assertEqual(len(check_wheels.check(files, BRANCH)[0]), len(check_wheels.PYTHONS))
        self.assertEqual(check_wheels.check(files, BRANCH, arm64=False), ([], [], DEV))

    def test_wrong_version_fails(self):
        files = check_wheels.expected_files("2.10.0")
        self.assertEqual(len(check_wheels.check(files, TAG)[0]), len(files))
        mixed = check_wheels.expected_files(DEV) | {"pyuda-2.10.0-cp39-cp39-win_amd64.whl"}
        self.assertIn("more than one version", check_wheels.check(mixed, BRANCH)[0][0])

    def test_empty_fails_and_extra_is_reported(self):
        self.assertTrue(check_wheels.check([], TAG)[0])
        extra = "pyuda-2.10.1-cp316-cp316-win_amd64.whl"
        self.assertEqual(check_wheels.check(check_wheels.expected_files("2.10.1") | {extra}, TAG),
                         ([], [extra], "2.10.1"))

    def test_testpypi_takes_a_plain_version_only_from_its_tag(self):
        self.assertTrue(check_wheels.upload_to_testpypi(TAG, "2.10.1"))
        self.assertTrue(check_wheels.upload_to_testpypi(BRANCH, DEV))
        for ref in ("refs/heads/release/2.10.1", "refs/heads/main", "refs/tags/2.10.1rc1"):
            self.assertFalse(check_wheels.upload_to_testpypi(ref, "2.10.1"), ref)
        self.assertFalse(check_wheels.upload_to_testpypi("refs/tags/2.10.1rc1", DEV))

    def rename(self, old, new):
        files = check_wheels.expected_files("2.10.1")
        old = f"pyuda-2.10.1-cp312-cp312-{old}.whl"
        self.assertIn(old, files)
        return files - {old} | ({f"pyuda-2.10.1-cp312-cp312-{new}.whl"} if new else set())

    def test_older_platform_tags_are_accepted(self):
        for old, new in (
                ("manylinux_2_28_x86_64", "manylinux_2_27_x86_64.manylinux_2_28_x86_64"),
                ("manylinux_2_28_aarch64", "manylinux_2_26_aarch64.manylinux_2_28_aarch64"),
                ("manylinux_2_28_x86_64", "manylinux2014_x86_64.manylinux_2_17_x86_64.manylinux_2_28_x86_64"),
                ("manylinux2014_x86_64.manylinux_2_17_x86_64", "manylinux_2_17_x86_64.manylinux2014_x86_64"),
                ("manylinux2014_x86_64.manylinux_2_17_x86_64", "manylinux2010_x86_64.manylinux_2_12_x86_64")):
            self.assertEqual(check_wheels.check(self.rename(old, new), TAG), ([], [], "2.10.1"), new)

    def test_newer_or_other_platform_is_missing(self):
        for old, new in (("manylinux_2_28_x86_64", "manylinux_2_31_x86_64"),
                         ("manylinux_2_28_aarch64", "manylinux_2_27_x86_64"),
                         ("manylinux2014_x86_64.manylinux_2_17_x86_64", "manylinux_2_24_x86_64"),
                         ("macosx_13_0_x86_64", "macosx_15_0_x86_64")):
            self.assertEqual(check_wheels.check(self.rename(old, new), TAG)[0],
                             [f"missing: pyuda-2.10.1-cp312-cp312-{old}.whl"], new)

    def test_both_manylinux_builds_are_required(self):
        # The remaining x86_64 wheel satisfies either expectation, or only the 2_28 one, but never both
        for old in ("manylinux_2_28_x86_64", "manylinux2014_x86_64.manylinux_2_17_x86_64"):
            self.assertEqual(check_wheels.check(self.rename(old, None), TAG)[0],
                             [f"missing: pyuda-2.10.1-cp312-cp312-{old}.whl"])


if __name__ == "__main__":
    unittest.main()
