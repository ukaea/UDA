#cython: language_level=3

import os
import signal as py_signal
import threading
import warnings

import numpy as np
cimport uda
cimport numpy as np
from cpython.version cimport PY_MAJOR_VERSION
from libc cimport string
from libc.limits cimport INT_MAX
from libc.stdlib cimport malloc, free
from libc.string cimport strlen
from cpython.exc cimport PyErr_CheckSignals


_properties = {
    "get_datadble": ("GET_DATA_DOUBLE", False),
    "get_dimdble": ("GET_DIM_DOUBLE", False),
    "get_timedble": ("GET_TIME_DOUBLE", False),
    "get_bytes": ("GET_BYTES", False),
    "get_bad": ("GET_BAD", False),
    "get_asis": ("GET_AS_IS", False),
    "get_uncal": ("GET_UNCALIBRATED", False),
    "get_notoff": ("GET_NOT_OFFSET", False),
    "get_synthetic": ("GET_SYNTHETIC", False),
    "get_scalar": ("GET_SCALAR", False),
    "get_nodimdata": ("GET_NO_DIM_DATA", False),
    "get_meta": ("META", False),
    "timeout": ("TIMEOUT", True),
    "verbose": ("VERBOSE", False),
    "debug": ("DEBUG", False),
    "altdata": ("ALT_DATA", False),
    "altrank": ("ALT_RANK", True),
    "reuselasthandle": ("REUSE_LAST_HANDLE", False),
    "freeandreuselasthandle": ("FREE_AND_REUSE_LAST_HANDLE", False),
    "filecache": ("FILE_CACHE", False),
    "dbonly": ("DB_ONLY", False),
    "idletimeout": ("IDLE_TIMEOUT", False),
    "nodimcompression": ("NO_DIM_COMPRESSION", False),
}

if PY_MAJOR_VERSION >= 3.0:
    Properties = type('Properties', (), {v[0]:k for k,v in _properties.items()})
else:
    Properties = type(b'Properties', (), {v[0]:k for k,v in _properties.items()})


def set_property(prop_name, value):
    name = prop_name.lower()
    if name not in _properties:
        raise ValueError('invalid property ' + prop_name)
    if _properties[name][1]:
        if value is None or value is False:
            # C ignores 'name=False'; reset is how a value property is cleared.
            # (udaResetProperty has no 'timeout' handler, so for timeout this is a no-op.)
            uda.udaResetProperty(name.encode())
        else:
            prop_string = name + '=' + str(int(value))
            uda.udaSetProperty(prop_string.encode())
    elif value:
        uda.udaSetProperty(name.encode())
    else:
        uda.udaResetProperty(name.encode())


def get_property(prop_name):
    name = prop_name.lower()
    if name not in _properties:
        raise ValueError('invalid property ' + prop_name)
    prop = uda.udaGetProperty(name.encode())
    if _properties[name][1]:
        return prop
    else:
        return bool(prop)


def get_server_host_name():
    return uda.getIdamServerHost().decode()


def get_server_port():
    return uda.getIdamServerPort()


def get_server_for_new_process():
    """(host, port) with which a client in another process connects as this one does, with TLS if this one uses it"""
    cdef char host[1024]
    cdef int port = 0
    if uda.udaServerForNewProcess(host, sizeof(host), &port) != 0:
        raise ClientException("the server in use could not be determined")
    return (<bytes>host).decode(), port


def get_build_version():
    return uda.getUdaBuildVersion()


def get_build_date():
    return uda.getUdaBuildDate()


def set_server_host_name(host_name):
    uda.putIdamServerHost(host_name.encode())


def set_server_port(port):
    uda.putIdamServerPort(port)


def close_connection():
    check_client_pid()
    uda.closeAllConnections()


def get_server_protocol_version():
    check_client_pid()
    return uda.getIdamServerVersion()


def get_server_uuid():
    check_client_pid()
    return uda.getIdamServerDOI().decode()


cdef _raise_request_error(int rc):
    cdef const char* err_msg = uda.getIdamErrorMsg(rc)
    cdef int err_code = uda.getIdamErrorCode(rc)
    if rc == uda.UDA_REQUEST_CANCELLED or err_code == uda.UDA_REQUEST_CANCELLED:
        # If Ctrl-C caused the abort, run Python's SIGINT handler now (main thread
        # only) so that KeyboardInterrupt or the application's handler takes precedence.
        PyErr_CheckSignals()
        raise CancelledException(err_msg.decode() if err_msg != NULL else "request cancelled")
    if err_msg == NULL or string.strlen(err_msg) == 0:
        raise UDAException("unknown error occured")
    elif err_code < 0:
        raise ClientException(err_msg.decode())
    else:
        raise ServerException(err_msg.decode())


# Ctrl-C handling (see set_interrupt_cancel). The C client's process-wide setting
# stays off; pyuda decides per request, on the requesting thread.

def _parse_interrupt_mode(value):
    if value is True or value is False or value == "main":
        return value
    if isinstance(value, str):
        text = value.strip().lower()
        if text == "main":
            return "main"
        if text in ("1", "true", "on", "yes", "any"):
            return True
        if text in ("0", "false", "off", "no"):
            return False
    raise ValueError("interrupt mode must be False, 'main' or True, not %r" % (value,))


def _interrupt_mode_from_environment():
    value = os.environ.get("PYUDA_INTERRUPT_CANCEL")
    if value is None or value.strip() == "":
        return False
    try:
        return _parse_interrupt_mode(value)
    except ValueError:
        warnings.warn("ignoring PYUDA_INTERRUPT_CANCEL=%r: use 0, main or 1" % value)
        return False


_interrupt_mode = _interrupt_mode_from_environment()


def set_interrupt_cancel(mode):
    """
    Choose when Ctrl-C aborts a blocked request instead of waiting for it to finish.

    - False (default): never; Ctrl-C takes effect after the request completes.
    - "main": only for requests on the main thread while SIGINT has
      Python's default handler, i.e. when Ctrl-C would raise KeyboardInterrupt
      in the requesting thread anyway. KeyboardInterrupt is then raised promptly.
    - True: for requests on any thread, whatever Python handler is installed
      (the handler still runs). Requests on other threads raise CancelledException.

    The environment variable PYUDA_INTERRUPT_CANCEL (0, main or 1) sets the
    initial mode; PYUDA_INTERRUPT_CANCEL=main is the usual opt-in. Nothing is done while SIGINT is ignored.
    """
    global _interrupt_mode
    _interrupt_mode = _parse_interrupt_mode(mode)


def get_interrupt_cancel():
    return _interrupt_mode


cdef int _interrupt_setting() except -1:
    # 1 if Ctrl-C may abort a request made now on this thread, else 0.
    if _interrupt_mode is False:
        return 0
    if _interrupt_mode is True:
        return 1
    if threading.current_thread() is not threading.main_thread():
        return 0  # Python delivers KeyboardInterrupt to the main thread only
    if py_signal.getsignal(py_signal.SIGINT) is not py_signal.default_int_handler:
        return 0  # the application handles Ctrl-C its own way: leave requests alone
    return 1


def cancel():
    """
    Abort the server session that a cancellable request in another thread is using.

    The request raises CancelledException and the next request reconnects.
    A request whose reply had already been read when the cancel arrived returns its data.
    Returns 1 if the abort was initiated, 0 if there was nothing to abort, and
    -1 if this build does not support cancellation.
    """
    # In a forked child the C library has already forgotten the parent's connection (pthread_atfork).
    return uda.udaCancelAPI()


def get_data(signal, source, cancellable=False):
    """
    :param cancellable: release the GIL while the request runs, so that another
        thread can call cancel(). While a cancellable request is in flight, other
        threads must not use any pyuda function other than cancel().
    """
    check_client_pid()
    signal_bytes = signal.encode()
    source_bytes = source.encode()
    cdef const char* c_signal = signal_bytes
    cdef const char* c_source = source_bytes
    cdef int handle
    uda.udaSetThreadInterruptCancel(_interrupt_setting())
    if cancellable:
        _nogil_enter()
        try:
            with nogil:
                handle = uda.idamGetAPI(c_signal, c_source)
        finally:
            _nogil_exit()
    else:
        handle = uda.idamGetAPI(c_signal, c_source)
    uda.udaSetThreadInterruptCancel(-1)
    if handle < 0:
        _raise_request_error(handle)
    return Result(Handle(handle))


def _get_data_batch_legacy(signals, sources, cancellable=False):
    """
    :param cancellable: see get_data(); cancel() aborts the whole batch.
    """
    check_client_pid()
    assert len(signals) == len(sources)
    cdef int count = len(signals)
    cdef int rc
    cdef const char** signals_array = <const char**>malloc(count * sizeof(char*))
    cdef const char** sources_array = <const char**>malloc(count * sizeof(char*))
    cdef int* handles = <int*>malloc(count * sizeof(int))
    signal_bytes = []
    source_bytes = []
    try:
        for i, signal in enumerate(signals):
            bytes = signal.encode()
            signal_bytes.append(bytes)
            signals_array[i] = bytes
        for i, source in enumerate(sources):
            bytes = source.encode()
            source_bytes.append(bytes)
            sources_array[i] = bytes
        uda.udaSetThreadInterruptCancel(_interrupt_setting())
        if cancellable:
            _nogil_enter()
            try:
                with nogil:
                    rc = uda.idamGetBatchAPI(signals_array, sources_array, count, handles)
            finally:
                _nogil_exit()
        else:
            rc = uda.idamGetBatchAPI(signals_array, sources_array, count, handles)
        uda.udaSetThreadInterruptCancel(-1)
        if rc < 0:
            _raise_request_error(rc)
        results = []
        for i in range(count):
            results.append(Result(Handle(handles[i])))
        return results
    finally:
        free(signals_array)
        free(sources_array)
        free(handles)


def get_data_batch(signals, sources, collect=None, cancellable=False):
    """
    Get several signals in one request.

    :param collect: None (default): the original all-or-nothing batch, with the original reply layout and exceptions,
        which works with any server. False (raise): all or nothing; a failed request raises BatchServerError or BatchClientError,
        derived from ServerException and ClientException. True (collect): the list holds, for each request, a Result
        or, for a failed one, the exception that raise would have raised (not raised). Collecting needs protocol
        version 11 or later on both sides. The choice applies to this call only.
    :param cancellable: see get_data(); cancel() aborts the whole batch, whichever the policy.
    :return: a list with an item per request, in order
    """
    if collect is None:
        return _get_data_batch_legacy(signals, sources, cancellable)
    check_client_pid()
    assert len(signals) == len(sources)
    cdef int count = len(signals)
    cdef int rc
    cdef int i
    if count == 0:
        return []
    cdef uda.UDA_BATCH_ERROR_POLICY policy = uda.UDA_BATCH_COLLECT if collect else uda.UDA_BATCH_RAISE
    cdef uda.UDA_BATCH_ERROR failure
    cdef const char** signals_array = <const char**>malloc(count * sizeof(char*))
    cdef const char** sources_array = <const char**>malloc(count * sizeof(char*))
    cdef uda.UDA_BATCH_ITEM* items = <uda.UDA_BATCH_ITEM*>malloc(count * sizeof(uda.UDA_BATCH_ITEM))
    cdef bint have_handles = False
    signal_bytes = []
    source_bytes = []
    try:
        if signals_array == NULL or sources_array == NULL or items == NULL:
            raise MemoryError()
        for i, signal in enumerate(signals):
            bytes = signal.encode()
            signal_bytes.append(bytes)
            signals_array[i] = bytes
        for i, source in enumerate(sources):
            bytes = source.encode()
            source_bytes.append(bytes)
            sources_array[i] = bytes
        uda.udaSetThreadInterruptCancel(_interrupt_setting())
        if cancellable:
            _nogil_enter()
            try:
                with nogil:
                    rc = uda.idamGetBatchAPIEx(signals_array, sources_array, count, policy, items, &failure)
            finally:
                _nogil_exit()
        else:
            rc = uda.idamGetBatchAPIEx(signals_array, sources_array, count, policy, items, &failure)
        uda.udaSetThreadInterruptCancel(-1)
        if rc != 0:
            if failure.index >= 0 and failure.code != uda.UDA_REQUEST_CANCELLED:
                raise _batch_error(failure.index, signals[failure.index], sources[failure.index], failure.code,
                                   failure.message)
            # A failure of the whole call is described as for any other request
            _raise_request_error(rc)
        have_handles = True
        results = []
        for i in range(count):
            if items[i].handle >= 0:
                handle = Handle(items[i].handle)
                items[i].handle = -1  # now owned by the Handle
                results.append(Result(handle))
            else:
                results.append(_batch_error(i, signals[i], sources[i], items[i].error.code, items[i].error.message))
        return results
    finally:
        if have_handles:
            for i in range(count):
                if items[i].handle >= 0:
                    free_handle(items[i].handle)  # an exception above left it unclaimed
        free(signals_array)
        free(sources_array)
        free(items)


cdef _batch_error(int index, signal, source, int code, const char* message):
    text = message.decode(errors="replace")
    if code < 0:
        return BatchClientError(index, signal, source, code, text)
    return BatchServerError(index, signal, source, code, text)


cdef put_nothing(const char* instruction):
    cdef int handle = uda.idamPutAPI(instruction, NULL)
    return Result(Handle(handle))


cdef int UDA_TYPE_UNKNOWN = 0,
cdef int UDA_TYPE_CHAR = 1,
cdef int UDA_TYPE_SHORT = 2,
cdef int UDA_TYPE_INT = 3,
cdef int UDA_TYPE_UNSIGNED_INT = 4,
cdef int UDA_TYPE_LONG = 5,
cdef int UDA_TYPE_FLOAT = 6,
cdef int UDA_TYPE_DOUBLE = 7,
cdef int UDA_TYPE_UNSIGNED_CHAR = 8,
cdef int UDA_TYPE_UNSIGNED_SHORT = 9,
cdef int UDA_TYPE_UNSIGNED_LONG = 10,
cdef int UDA_TYPE_LONG64 = 11,
cdef int UDA_TYPE_UNSIGNED_LONG64 = 12,
cdef int UDA_TYPE_COMPLEX = 13,
cdef int UDA_TYPE_DCOMPLEX = 14,
cdef int UDA_TYPE_UNDEFINED = 15,
cdef int UDA_TYPE_VLEN = 16,
cdef int UDA_TYPE_STRING = 17,
cdef int UDA_TYPE_COMPOUND = 18,
cdef int UDA_TYPE_OPAQUE = 19,
cdef int UDA_TYPE_ENUM = 20,
cdef int UDA_TYPE_VOID  = 21,
cdef int UDA_TYPE_STRING2 = 99

numpy2uda_type_map = {
    np.NPY_BOOL: UDA_TYPE_INT,
    np.NPY_BYTE: UDA_TYPE_CHAR,
    np.NPY_UBYTE: UDA_TYPE_UNSIGNED_CHAR,
    np.NPY_SHORT: UDA_TYPE_SHORT,
    np.NPY_USHORT: UDA_TYPE_UNSIGNED_SHORT,
    np.NPY_INT: UDA_TYPE_INT,
    np.NPY_UINT: UDA_TYPE_UNSIGNED_INT,
    # UDA's long types carry 32 bits whatever the width of a C long: a 64-bit long goes as the 64-bit type
    np.NPY_LONG: UDA_TYPE_LONG64 if sizeof(long) == 8 else UDA_TYPE_LONG,
    np.NPY_ULONG: UDA_TYPE_UNSIGNED_LONG64 if sizeof(long) == 8 else UDA_TYPE_UNSIGNED_LONG,
    np.NPY_LONGLONG: UDA_TYPE_LONG64,
    np.NPY_ULONGLONG: UDA_TYPE_UNSIGNED_LONG64,
    np.NPY_FLOAT: UDA_TYPE_FLOAT,
    np.NPY_DOUBLE: UDA_TYPE_DOUBLE,
    np.NPY_LONGDOUBLE: UDA_TYPE_UNKNOWN,
    np.NPY_CFLOAT: UDA_TYPE_COMPLEX,
    np.NPY_CDOUBLE: UDA_TYPE_DCOMPLEX,
    np.NPY_CLONGDOUBLE: UDA_TYPE_UNKNOWN,
    np.NPY_OBJECT: UDA_TYPE_UNKNOWN,
    np.NPY_STRING: UDA_TYPE_STRING,
    np.NPY_UNICODE: UDA_TYPE_STRING,
    np.NPY_VOID: UDA_TYPE_UNKNOWN,
}


cdef int numpy_type_to_UDA_type(np.dtype dtype) except -1:
    cdef int uda_type = numpy2uda_type_map.get(dtype.num, UDA_TYPE_UNKNOWN)
    if uda_type == UDA_TYPE_UNKNOWN:
        raise UDAException("Data of type %s cannot be put to the server" % dtype)
    return uda_type


# A put describes its data with int counts and extents
cdef check_put_size(object count, object shape=()):
    if count > INT_MAX or max(shape, default=0) > INT_MAX:
        raise UDAException("The data are too large to be put to the server: a put holds at most %d elements" % INT_MAX)


cdef check_not_masked(object data):
    if np.ma.is_masked(data):
        raise UDAException("Data with masked elements cannot be put to the server: fill or remove them first")


cdef bytes_to_put(object text):
    encoded = text.encode() if isinstance(text, str) else bytes(text)
    if b"\0" in encoded:
        raise UDAException("A string that contains a null character cannot be put to the server")
    return encoded


cdef put_ndarray_string(const char* instruction, np.ndarray data):
    cdef int rank = np.PyArray_NDIM(data)

    check_not_masked(data)
    if rank == 0:
        return put_string(instruction, bytes_to_put((<object>data).item()))

    if rank > 1:
        raise UDAException("String arrays with more than 1 dimension are not supported for putting to the server")

    cdef uda.PUTDATA_BLOCK put_data
    uda.initIdamPutDataBlock(&put_data)

    size = np.PyArray_SIZE(data)
    check_put_size(size)
    if size == 0:
        raise UDAException("An empty string array cannot be put to the server")
    max_str_len = max(len(s) for s in data)
    check_put_size(size * (max_str_len + 1))

    fixed_len_array = np.zeros(size, dtype='S'+str(max_str_len+1))
    for sind, s in enumerate(data):
        bytes_to_put(s)
        fixed_len_array[sind] = s
    text = bytearray(fixed_len_array).decode().encode()

    cdef int[2] shape = [size, max_str_len]
    put_data.data_type = UDA_TYPE_STRING
    put_data.rank = 2
    put_data.count = size * (max_str_len + 1)
    put_data.shape = shape
    put_data.data = text

    cdef int handle = uda.idamPutAPI(instruction, &put_data)
    return Result(Handle(handle))


cdef put_ndarray(const char* instruction, np.ndarray data):
    cdef uda.PUTDATA_BLOCK put_data
    uda.initIdamPutDataBlock(&put_data)

    put_data.data_type = numpy_type_to_UDA_type(data.dtype)
    check_put_size(np.PyArray_SIZE(data), (<object>data).shape)
    check_not_masked(data)

    # The client library reads count consecutive elements of the C type that data_type names: a view that is not
    # contiguous, another byte order, and a bool (sent as an int) need a converted copy.
    dtype = np.dtype(np.intc) if data.dtype.num == np.NPY_BOOL else data.dtype.newbyteorder('=')
    cdef np.ndarray buffer = np.asarray(data, dtype=dtype, order='C')

    cdef int rank = np.PyArray_NDIM(buffer)
    cdef np.npy_intp* shape = np.PyArray_DIMS(buffer)

    put_data.rank = rank
    put_data.count = np.PyArray_SIZE(buffer)
    if rank > 0:
        put_data.shape = <int *> malloc(rank * sizeof(int))
        if put_data.shape == NULL:
            raise MemoryError()
    cdef int i = 0
    while i < rank:
        put_data.shape[i] = shape[i]
        i += 1
    put_data.data = np.PyArray_BYTES(buffer)

    cdef int handle = uda.idamPutAPI(instruction, &put_data)
    free(put_data.shape)
    return Result(Handle(handle))


cdef put_string(const char* instruction, bytes text):
    check_put_size(len(text) + 1)
    cdef const char* data = text
    cdef Py_ssize_t length = len(text)
    cdef uda.PUTDATA_BLOCK put_data
    uda.initIdamPutDataBlock(&put_data)

    cdef int string_length = strlen(data)
    if string_length != length:
        raise UDAException("A string that contains a null character cannot be put to the server")

    put_data.data_type = 17 # UDA_TYPE_STRING
    put_data.rank = 0
    put_data.count = string_length + 1
    put_data.shape = NULL
    put_data.data = data

    cdef int handle = uda.idamPutAPI(instruction, &put_data)
    return Result(Handle(handle))


cdef put_int(const char* instruction, object data):
    for dtype in (np.int64, np.uint64):
        if np.iinfo(dtype).min <= data <= np.iinfo(dtype).max:
            return put_ndarray(instruction, np.array(data, dtype=dtype))
    raise UDAException("An integer that does not fit in 64 bits cannot be put to the server")


def put_data(instruction, data=None):
    """Sends data with a request. None sends the request alone. An array, a NumPy scalar, bool (as an int), int (as a 64-bit
    integer), float, complex, str or bytes is sent as the UDA type that holds it exactly; anything else raises UDAException."""
    check_client_pid()
    if isinstance(data, np.ndarray):
        if np.PyArray_TYPE(data) not in (np.NPY_STRING, np.NPY_UNICODE):
            return put_ndarray(instruction, data)
        else:
            return put_ndarray_string(instruction, data)
    elif isinstance(data, bytes):
        return put_string(instruction, bytes(data))
    elif isinstance(data, str):
        return put_string(instruction, data.encode())
    elif np.PyArray_CheckScalar(data):
        return put_ndarray(instruction, np.asarray(data))
    elif isinstance(data, bool):
        return put_ndarray(instruction, np.array(data, dtype=np.bool_))
    elif isinstance(data, int):
        return put_int(instruction, data)
    elif isinstance(data, float):
        return put_ndarray(instruction, np.array(data, dtype=np.float64))
    elif isinstance(data, complex):
        return put_ndarray(instruction, np.array(data, dtype=np.complex128))
    elif data is None:
        return put_nothing(instruction)
    else:
        raise UDAException("Data of type %s cannot be put to the server: convert them to a NumPy array" % type(data).__name__)

