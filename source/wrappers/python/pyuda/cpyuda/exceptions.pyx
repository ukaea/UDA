class UDAException(Exception):
    pass


class ProtocolException(UDAException):
    pass


class ServerException(UDAException):
    pass


class ClientException(UDAException):
    pass


class BatchError(UDAException):
    """
    A request of a get_batch that failed: which one, and why. Never raised itself, only its subclasses, which are
    also a ServerException or a ClientException as the same failure of get() would have been, so existing handlers
    still catch them. str() is the message of the failure, as for get().
    """
    def __init__(self, index, signal, source, code, message):
        super().__init__(message)
        self.index = index
        self.signal = signal
        self.source = source
        self.code = code
        self.message = message

    def __reduce__(self):
        return type(self), (self.index, self.signal, self.source, self.code, self.message)


class BatchServerError(BatchError, ServerException):
    pass


class BatchClientError(BatchError, ClientException):
    pass


class CancelledException(ClientException):
    """Raised by a cancellable request whose session was aborted with cancel()."""
    pass


class FieldNotReceivedError(UDAException, AttributeError):
    """
    Raised on reading a field of a structure whose type UDA does not transfer: the field exists on the server and has no
    value here. It is an AttributeError so that hasattr() is False for such a field, and getattr() takes a default.
    """
    pass


class InvalidUseException(UDAException):
    pass
