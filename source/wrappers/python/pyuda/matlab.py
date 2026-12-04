"""Python adapter for the UDA MATLAB toolbox."""

from ._client import Client as _Client


class Client(_Client):
    """Small adapter exposing operations that are awkward to call from MATLAB."""

    def set_port(self, number):
        _Client.port = number

    def get_port(self):
        return _Client.port

    def set_server(self, address):
        _Client.server = address

    def get_server(self):
        return _Client.server

    def get_matlab_batch(self, signals, sources):
        signals = [signals] if isinstance(signals, str) else list(signals)
        if not isinstance(sources, str):
            sources = list(sources)
            if len(signals) != len(sources):
                raise ValueError("signals and sources must have the same number of elements")
        if not signals:
            return []
        return self.get_batch(signals, sources)
