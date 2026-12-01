class UDAException(Exception):
    pass


class ProtocolException(UDAException):
    pass


class ServerException(UDAException):
    pass


class BatchError(ServerException):
    def __init__(self, index, signal, source, code, message):
        self.index = index
        self.signal = signal
        self.source = source
        self.code = code
        self.message = message
        super().__init__("Batch request {} ({!r}, {!r}) failed [{}]. {}".format(
            index, signal, source, code, message))


class ClientException(UDAException):
    pass


class InvalidUseException(UDAException):
    pass
