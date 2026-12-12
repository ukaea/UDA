"""Python adapter for the UDA MATLAB toolbox.

EXPERIMENTAL: this module exists to serve the MATLAB toolbox. Its interface
may change or move after UDA 2.10, so do not depend on it from other code.
"""

from ._client import Client as _Client


class Client(_Client):
    """Small adapter exposing operations that are awkward to call from MATLAB.

    The server and port are process-wide: they are stored on pyuda.Client, not
    on the instance, so the accessors below are class methods and setting them
    changes every client in the Python process.
    """

    @classmethod
    def set_port(cls, number):
        """Set the server port for the whole Python process."""
        _Client.port = number

    @classmethod
    def get_port(cls):
        """Return the server port, which is global to the Python process."""
        return _Client.port

    @classmethod
    def set_server(cls, address):
        """Set the server host for the whole Python process."""
        _Client.server = address

    @classmethod
    def get_server(cls):
        """Return the server host, which is global to the Python process."""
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
