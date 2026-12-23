"""The arrays of a dimension have the types the client library holds them in.

    python -m pytest source/wrappers/python/tests/test_dims.py

Needs a server of this release with TESTPLUGIN: set PYUDA_TEST_SERVER and PYUDA_TEST_PORT.
"""

import ctypes

import cpyuda
import numpy as np
import pytest

import pyuda

DATA, ERRORS = 0, 1


@pytest.fixture(scope="module", autouse=True)
def client(live_server):
    pyuda.Client.server, pyuda.Client.port = live_server
    return pyuda.Client()


def test_dimension_errors_have_their_own_type():
    result = cpyuda.get_data("TESTPLUGIN::dimerrortest()", "")
    values = result.dim(0, DATA).data()
    errors = result.dim(0, ERRORS).data()
    assert values.dtype == np.float64
    np.testing.assert_array_equal(values, [0.5, 1.5, 4.5, 9.5])
    assert errors.dtype == np.int16
    np.testing.assert_array_equal(errors, [1, 2, 3, 4])


def test_errors_the_server_did_not_send_are_zeros_of_the_dimension_type():
    result = cpyuda.get_data("TESTPLUGIN::array1dtest()", "")
    values = result.dim(0, DATA).data()
    errors = result.dim(0, ERRORS).data()
    assert errors.dtype == values.dtype
    assert not errors.any()


@pytest.mark.parametrize("function, c_type", [("widedimtest_long_small", ctypes.c_long)])
def test_a_long_has_the_width_of_the_platform(function, c_type):
    values = cpyuda.get_data("TESTPLUGIN::%s()" % function, "").dim(0, DATA).data()
    assert values.dtype == np.dtype(c_type)
