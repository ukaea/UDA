"""Small server-independent fixtures using the pyuda return types."""

from unittest.mock import patch

import cpyuda
import numpy as np
import pyuda
from pyuda._string import String
from pyuda._video import Frame
from pyuda.matlab import Client


class Dimension:
    def __init__(self, length):
        self.length = length

    def data(self):
        return np.arange(self.length, dtype=np.float64)

    def label(self):
        return "axis"

    def units(self):
        return None


class Result:
    def __init__(self, data, errors=None, meta=None):
        self.value = data
        self.error_value = errors
        self.metadata = meta or {}

    def data(self):
        return self.value

    def errors(self):
        return self.error_value

    def rank(self):
        return self.value.ndim

    def is_string(self):
        return False

    def error_code(self):
        return 0

    def error_message(self):
        return b""

    def is_tree(self):
        return False

    def is_capnp(self):
        return False

    def dim(self, axis, _data_type):
        return Dimension(self.value.shape[::-1][axis])

    def label(self):
        return "Example"

    def units(self):
        return "A"

    def description(self):
        return ""

    def meta(self):
        return self.metadata


class Node:
    def __init__(self, name, attributes, children=()):
        self.node_name = name
        self.attributes = attributes
        self.items = children

    def name(self):
        return self.node_name

    def data(self):
        return self.attributes

    def children(self):
        return self.items


class TextResult(Result):
    def __init__(self, text):
        super().__init__(np.array([text]))
        self.text = text

    def data(self):
        return self.text

    def rank(self):
        return 1

    def is_string(self):
        return True


def fake_get_data_batch(signals, sources, collect=None, cancellable=False):
    """Stand-in for the native batch call; pyuda's own get_batch does the rest.

    The signature is spelled out, not **kwargs, and test_portable_fixtures compares it with the real
    cpyuda.get_data_batch (mock's autospec cannot introspect a Cython function), so a change to the real call
    fails loudly instead of being swallowed here.
    """
    return [
        Result(np.int64(10)) if signal == "scalar" else TextResult(f"{signal}|{source}")
        for signal, source in zip(signals, sources)
    ]


def batch_returning(results):
    """A fake of the native batch call, with the real signature, that returns `results` and records its calls."""
    calls = []

    def fake(signals, sources, collect=None, cancellable=False):
        calls.append((signals, sources, collect, cancellable))
        return results

    fake.calls = calls
    return fake


class BatchClient(Client):
    """A real pyuda client whose native batch call is replaced by a fake."""

    def get_batch(self, signals, sources, **kwargs):
        with patch.object(cpyuda, "get_data_batch", fake_get_data_batch):
            return super().get_batch(signals, sources, **kwargs)


def awkward_tree():
    """Children whose names need mangling: a leading digit, dashes, and names that collide once mangled."""
    names = ("1st-child", "1st_child", "a-b", "a_b")
    children = tuple(Node(name, {"data": np.int32(index + 1)}) for index, name in enumerate(names))
    return pyuda.StructuredData(Node("root", {}, children))


def array_signal():
    data = np.arange(1, 7, dtype=np.float32).reshape(2, 3)
    return pyuda.Signal(Result(data, data + 6, {"signal_name": b"fixture", "exp_number": 42}))


def cube_signal():
    """Asymmetric 3-D signal (2, 3, 4) with errors distinct from the data."""
    data = np.arange(24, dtype=np.float64).reshape(2, 3, 4)
    return pyuda.Signal(Result(data, data + 100.0, {"signal_name": b"cube"}))


def no_error_signal():
    return pyuda.Signal(Result(np.arange(1, 4, dtype=np.float32), None))


def scalar_signal():
    return pyuda.Signal(Result(np.int64(10)))


def arrays():
    return (
        np.array([1, 2, 3], dtype=np.float32),
        np.array([2**63 - 2, 2**63 - 1], dtype=np.int64),
        np.array([2**64 - 2, 2**64 - 1], dtype=np.uint64),
        np.arange(24, dtype=">f8").reshape(2, 3, 4),
        np.array([1 + 2j, 3 + 4j], dtype=np.complex64),
        np.empty((0, 3), dtype=np.float64),
    )


def tree():
    first = Node("item", {"data": np.int32(1)})
    second = Node("item", {"data": np.int32(2), "extra": "second"})
    return pyuda.StructuredData(Node("root", {}, (first, second)))


def video():
    frame = Frame.__new__(Frame)
    frame.k = np.arange(1, 7, dtype=np.uint8).reshape(2, 3)
    result = pyuda.Video.__new__(pyuda.Video)
    result.frames = [frame]
    result.frame_times = np.array([0.5])
    return result
