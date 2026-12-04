import unittest
from unittest.mock import patch

import pyuda

ORIGINAL_DISPLAY = pyuda.StructuredData._display


class BatchTests(unittest.TestCase):
    def setUp(self):
        from pyuda.matlab import Client

        self.client = Client()

    def test_complete_query_and_scalar_source_are_forwarded(self):
        with patch.object(pyuda.Client, "get_batch", return_value=["value"]) as get:
            result = self.client.get_matlab_batch("PLUGIN::read(x=1,y=2)", "42")

        get.assert_called_once_with(["PLUGIN::read(x=1,y=2)"], "42")
        self.assertEqual(result, ["value"])

    def test_parallel_source_lists_are_forwarded_in_order(self):
        with patch.object(pyuda.Client, "get_batch", return_value=[1, 2]) as get:
            result = self.client.get_matlab_batch(("a", "b"), ("", "source"))

        get.assert_called_once_with(["a", "b"], ["", "source"])
        self.assertEqual(result, [1, 2])

    def test_empty_and_invalid_batches_do_not_call_pyuda(self):
        with patch.object(pyuda.Client, "get_batch") as get:
            self.assertEqual(self.client.get_matlab_batch([], ""), [])
            with self.assertRaisesRegex(ValueError, "same number"):
                self.client.get_matlab_batch(["a", "b"], ["one"])

        get.assert_not_called()

    def test_import_leaves_structured_display_alone(self):
        self.assertIs(pyuda.StructuredData._display, ORIGINAL_DISPLAY)
