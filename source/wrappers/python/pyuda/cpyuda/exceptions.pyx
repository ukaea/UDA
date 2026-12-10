class UDAException(Exception):
    pass


class ProtocolException(UDAException):
    pass


class ServerException(UDAException):
    pass


class ClientException(UDAException):
    pass


class CancelledException(ClientException):
    """Raised by a cancellable request whose session was aborted with cancel()."""
    pass


class InvalidUseException(UDAException):
    pass
