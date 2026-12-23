"""Data put to the server arrive with the type, shape and values they have in the client.

    python -m pytest source/wrappers/python/tests/test_put.py

The live tests need a server of this release with TESTPLUGIN: set PYUDA_TEST_SERVER and PYUDA_TEST_PORT.
"""

import cpyuda
import numpy as np
import pytest

import pyuda


@pytest.fixture(scope="module")
def echo(live_server):
    pyuda.Client.server, pyuda.Client.port = live_server
    pyuda.Client()
    return lambda data: cpyuda.put_data(b"TESTPLUGIN::putecho()", data).data()


def check(echo, data, dtype=None):
    received = echo(data)
    expected = np.asarray(data, dtype=dtype)
    assert received.dtype == expected.dtype
    assert received.shape == expected.shape
    np.testing.assert_array_equal(received, expected)


INTEGERS = [np.int8, np.uint8, np.int16, np.uint16, np.int32, np.uint32, np.int64, np.uint64, np.longlong, np.ulonglong]
OTHERS = [np.float32, np.float64, np.complex64, np.complex128]


@pytest.mark.parametrize("dtype", INTEGERS)
def test_integers_keep_their_whole_range(echo, dtype):
    limits = np.iinfo(dtype)
    check(echo, np.array([limits.min, 0, 1, limits.max], dtype=dtype))
    for value in (limits.min, limits.max):
        assert echo(dtype(value)) == value


@pytest.mark.parametrize("dtype", INTEGERS + OTHERS)
@pytest.mark.parametrize("shape", [(3,), (2, 3), (2, 3, 4), (1,) * 12])
def test_shapes(echo, dtype, shape):
    check(echo, np.arange(np.prod(shape)).reshape(shape).astype(dtype))


def test_bools_are_sent_as_ints(echo):
    check(echo, np.array([True, False, True, True, False]), np.int32)
    assert echo(np.bool_(True)) == 1
    assert echo(np.bool_(False)) == 0


@pytest.mark.parametrize("view", [lambda a: a[::2], lambda a: a[::-1], lambda a: a.T, lambda a: a[:, 1:3],
                                  np.asfortranarray, lambda a: a.astype(a.dtype.newbyteorder())])
def test_views_and_other_byte_orders(echo, view):
    data = view(np.arange(24, dtype=np.float64).reshape(4, 6))
    check(echo, data, np.float64)


@pytest.mark.parametrize("text", ["some text", b"some text", np.bytes_(b"some text"), np.str_("some text")])
def test_strings(echo, text):
    assert echo(text).rstrip("\0") == "some text"


def test_a_string_is_sent_as_utf8(echo):
    assert echo("\u00b5 \u03b1").rstrip("\0") == "\u00b5 \u03b1"


@pytest.mark.parametrize("text", ["a\0b", b"a\0b"])
def test_a_string_that_would_be_cut_is_refused(text):
    with pytest.raises(cpyuda.UDAException, match="null character"):
        cpyuda.put_data(b"TESTPLUGIN::putecho()", text)


@pytest.mark.parametrize("value", [True, False, 0, -2**63, 2**63 - 1, 2**63, 2**64 - 1, 0.1, float("inf"), 1.5 - 2j])
def test_python_scalars(echo, value):
    assert echo(value) == value


@pytest.mark.parametrize("value", [2**64, -2**63 - 1])
def test_an_integer_beyond_64_bits_is_refused(value):
    with pytest.raises(cpyuda.UDAException, match="64 bits"):
        cpyuda.put_data(b"TESTPLUGIN::putecho()", value)


@pytest.mark.parametrize("value", [[1, 2], (1,), {}, object(), bytearray(b"x")])
def test_other_python_objects_are_refused(value):
    with pytest.raises(cpyuda.UDAException, match="cannot be put"):
        cpyuda.put_data(b"TESTPLUGIN::putecho()", value)


@pytest.mark.parametrize("arguments", [(), (None,)])
def test_none_is_a_put_without_data(echo, arguments):
    result = cpyuda.put_data(b"TESTPLUGIN::putecho()", *arguments)
    assert b"no data were put" in result.error_message()


@pytest.mark.parametrize("data", [np.zeros(3, dtype=np.float16), np.array([object()]), np.zeros(2, dtype="i4,f8"),
                                  np.zeros(2, dtype="i4,f8")[0], np.datetime64("2020-01-01")])
def test_a_type_that_cannot_be_sent_is_refused(data):
    with pytest.raises(cpyuda.UDAException, match="cannot be put"):
        cpyuda.put_data(b"TESTPLUGIN::putecho()", data)
