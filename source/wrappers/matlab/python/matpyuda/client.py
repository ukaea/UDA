import pyuda


def void_display(*args, **kwargs):
    pass


# MATLAB introspection cannot parse pyuda's rich structured-data display.
pyuda.StructuredData._display = void_display


class Client(pyuda.Client):
    """Small adapter exposing operations that are awkward to call from MATLAB."""

    def __init__(self):
        pyuda.Client.__init__(self)

    def set_port(self, number):
        pyuda.Client.port = number

    def get_port(self):
        return pyuda.Client.port

    def set_server(self, address):
        pyuda.Client.server = address

    def get_server(self):
        return pyuda.Client.server

    def get_matlab_batch(self, signals_mstring, sources_mstring):
        signals = self._normalise_batch_argument(signals_mstring)
        sources = self._normalise_batch_argument(sources_mstring)
        return super().get_batch(signals, sources)

    @staticmethod
    def _normalise_batch_argument(value):
        if isinstance(value, str):
            return [item.strip() for item in value.split(",")]
        return list(value)
