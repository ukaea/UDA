"""Server-independent checks of the Python side of the MATLAB bridge.

These need an installed pyuda (with NumPy) but neither MATLAB nor a UDA server:

    python -m unittest discover -s source/wrappers/matlab/tests -p "test_portable_*.py"
"""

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
        with patch.object(cpyuda, "get_data_batch", return_value=[good, bad]) as batch:
            with self.assertRaisesRegex(cpyuda.ServerException, "no such signal"):
                client.get_matlab_batch(["good", "bad"], ["", ""])
        batch.assert_called_once()


if __name__ == "__main__":
    unittest.main()
