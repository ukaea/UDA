"""Server-independent checks of the Python side of the MATLAB bridge.

These need an installed pyuda (with NumPy) but neither MATLAB nor a UDA server:

    python -m unittest discover -s source/wrappers/matlab/tests -p "test_*.py"
"""

import inspect
import unittest
from unittest.mock import patch

import cpyuda
import numpy as np
import pyuda

import matpyuda_test_fixtures as fixtures
from pyuda.matlab import Client


class ClientPropertyTests(unittest.TestCase):
    def tearDown(self):
        for name in ("get_meta", "get_bad"):
            Client.set_property(name, False)

    def test_bool_properties_round_trip(self):
        Client.set_property("get_meta", True)
        self.assertTrue(Client.get_property("get_meta"))
        Client.set_property("get_meta", False)
        self.assertFalse(Client.get_property("get_meta"))

    def test_integer_property_round_trips(self):
        saved = Client.get_property("timeout")
        self.addCleanup(Client.set_property, "timeout", saved)
        Client.set_property("timeout", 25)
        self.assertEqual(Client.get_property("timeout"), 25)

    def test_server_and_port_round_trip_through_the_adapter(self):
        client = Client()
        saved = (client.get_server(), client.get_port())
        self.addCleanup(client.set_server, saved[0])
        self.addCleanup(client.set_port, saved[1])
        client.set_server("unused.example")
        client.set_port(12345)
        self.assertEqual(client.get_server(), "unused.example")
        self.assertEqual(client.get_port(), 12345)


class BatchTests(unittest.TestCase):
    """Batches go through pyuda's real get_batch; only the native call is faked."""

    def setUp(self):
        self.client = fixtures.BatchClient()

    def test_mixed_batch_keeps_order_and_types(self):
        results = self.client.get_matlab_batch(["plugin::read(x=1,y=2)", "scalar", "other"],
                                               ["12345", "", "run"])
        self.assertIsInstance(results, list)
        self.assertEqual(len(results), 3)
        self.assertEqual(str(results[0]), "plugin::read(x=1,y=2)|12345")
        self.assertIsInstance(results[1], pyuda.Signal)
        self.assertEqual(results[1].data, 10)
        self.assertEqual(str(results[2]), "other|run")

    def test_scalar_source_applies_to_the_whole_batch(self):
        results = self.client.get_matlab_batch(["a", "b"], "7")
        self.assertEqual([str(r) for r in results], ["a|7", "b|7"])

    def test_cancellable_is_not_exposed(self):
        with self.assertRaises(TypeError):
            self.client.get_matlab_batch(["a"], "", cancellable=True)

    def test_failing_item_follows_the_default_get_batch_policy(self):
        """One failing request in a batch, through the real get_batch/_unpack.

        This pins today's pyuda behaviour: any server error raises ServerException
        and the other results are not returned. It must be revisited if the
        get_batch failure policy changes.
        """
        good = fixtures.Result(np.arange(3, dtype=np.float64))
        bad = fixtures.Result(np.zeros(1))
        bad.error_code = lambda: 3
        bad.error_message = lambda: b"no such signal"

        client = Client()
        batch = fixtures.batch_returning([good, bad])
        with patch.object(cpyuda, "get_data_batch", batch):
            with self.assertRaisesRegex(cpyuda.ServerException, "no such signal"):
                client.get_matlab_batch(["good", "bad"], ["", ""])
        self.assertEqual(len(batch.calls), 1)


class AdapterForwardingTests(unittest.TestCase):
    """get_matlab_batch's own argument handling, with pyuda's get_batch replaced (autospec: the call must fit it)."""

    def setUp(self):
        self.client = Client()

    def test_complete_query_and_scalar_source_are_forwarded(self):
        with patch.object(pyuda.Client, "get_batch", autospec=True, return_value=["value"]) as get:
            result = self.client.get_matlab_batch("PLUGIN::read(x=1,y=2)", "42")

        get.assert_called_once_with(self.client, ["PLUGIN::read(x=1,y=2)"], "42")
        self.assertEqual(result, ["value"])

    def test_parallel_source_lists_are_forwarded_in_order(self):
        with patch.object(pyuda.Client, "get_batch", autospec=True, return_value=[1, 2]) as get:
            result = self.client.get_matlab_batch(("a", "b"), ("", "source"))

        get.assert_called_once_with(self.client, ["a", "b"], ["", "source"])
        self.assertEqual(result, [1, 2])

    def test_empty_and_invalid_batches_do_not_call_pyuda(self):
        with patch.object(pyuda.Client, "get_batch", autospec=True) as get:
            self.assertEqual(self.client.get_matlab_batch([], ""), [])
            with self.assertRaisesRegex(ValueError, "same number"):
                self.client.get_matlab_batch(["a", "b"], ["one"])

        get.assert_not_called()


def public_methods(cls):
    return {name for name in dir(cls) if not name.startswith("_") and callable(getattr(cls, name))}


class FakeContractTests(unittest.TestCase):
    """The fakes must not drift from the native types they stand in for."""

    def test_batch_fake_has_the_signature_of_the_native_call(self):
        self.assertEqual(inspect.signature(fixtures.fake_get_data_batch), inspect.signature(cpyuda.get_data_batch))
        self.assertEqual(inspect.signature(fixtures.batch_returning([])), inspect.signature(cpyuda.get_data_batch))

    def test_result_fakes_only_have_methods_the_native_result_has(self):
        for fake in (fixtures.Result, fixtures.TextResult):
            self.assertLessEqual(public_methods(fake), public_methods(cpyuda.Result), fake.__name__)

    def test_node_fake_only_has_methods_the_native_node_has(self):
        self.assertLessEqual(public_methods(fixtures.Node), public_methods(cpyuda.TreeNode))


if __name__ == "__main__":
    unittest.main()
