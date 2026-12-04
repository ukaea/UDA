import pyuda


class Client(pyuda.Client):
    """Small adapter exposing operations that are awkward to call from MATLAB."""

    def set_port(self, number):
        pyuda.Client.port = number

    def get_port(self):
        return pyuda.Client.port

    def set_server(self, address):
        pyuda.Client.server = address

    def get_server(self):
        return pyuda.Client.server

    def get_matlab_batch(self, signals, sources):
        signals = [signals] if isinstance(signals, str) else list(signals)
        if not isinstance(sources, str):
            sources = list(sources)
            if len(signals) != len(sources):
                raise ValueError("signals and sources must have the same number of elements")
        if not signals:
            return []
        return self.get_batch(signals, sources)
