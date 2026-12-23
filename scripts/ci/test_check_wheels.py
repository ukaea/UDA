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
        self.assertEqual(check_wheels.check(check_wheels.expected_files("2.10.1"), TAG), ([], []))
        self.assertEqual(check_wheels.check(check_wheels.expected_files(DEV), BRANCH), ([], []))

    def test_missing_file_is_named(self):
        for name in ("pyuda-2.10.1-cp312-cp312-manylinux_2_28_aarch64.whl", "uda-2.10.1.tar.gz"):
            files = check_wheels.expected_files("2.10.1") - {name}
            self.assertEqual(check_wheels.check(files, TAG)[0], [f"missing: {name}"])

    def test_arm64_is_required_unless_excluded(self):
        files = check_wheels.expected_files(DEV, arm64=False)
        self.assertEqual(len(check_wheels.check(files, BRANCH)[0]), len(check_wheels.PYTHONS))
        self.assertEqual(check_wheels.check(files, BRANCH, arm64=False), ([], []))

    def test_wrong_version_fails(self):
        files = check_wheels.expected_files("2.10.0")
        self.assertEqual(len(check_wheels.check(files, TAG)[0]), len(files))
        mixed = check_wheels.expected_files(DEV) | {"pyuda-2.10.0-cp39-cp39-win_amd64.whl"}
        self.assertIn("more than one version", check_wheels.check(mixed, BRANCH)[0][0])

    def test_empty_fails_and_extra_is_reported(self):
        self.assertTrue(check_wheels.check([], TAG)[0])
        extra = "pyuda-2.10.1-cp316-cp316-win_amd64.whl"
        self.assertEqual(check_wheels.check(check_wheels.expected_files("2.10.1") | {extra}, TAG), ([], [extra]))


if __name__ == "__main__":
    unittest.main()
