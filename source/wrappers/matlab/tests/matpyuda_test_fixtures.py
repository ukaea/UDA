"""Small server-independent fixtures using the pyuda return types."""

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


class BatchClient(Client):
    def get_batch(self, signals, sources):
        if isinstance(sources, str):
            sources = [sources] * len(signals)
        return [
            scalar_signal() if signal == "scalar" else String(Result(f"{signal}|{source}"))
            for signal, source in zip(signals, sources)
        ]


def array_signal():
    data = np.arange(1, 7, dtype=np.float32).reshape(2, 3)
    return pyuda.Signal(Result(data, data + 6, {"signal_name": b"fixture", "exp_number": 42}))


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
