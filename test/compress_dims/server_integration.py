"""Exercise dimension compression through a real server: protocol negotiation, decoding a plugin-compressed
dimension, and the client's noDimCompression property (CLIENT_BLOCK::compressDim, protocol >= 11).

With the extra argument `nulldims` it instead checks that a plugin that fails after setting the rank, with no
dimensions allocated, gets its own error to the client and leaves the server running (single, and legacy batch).

With `silentbatch` it checks that a batch whose item fails without recording an error fails, wherever the item is.

With `zerocode` it checks that an error recorded with code 0 is reported with another code, and that the connection still
serves the next request.

With `errormodel` it checks that an error model with too many parameters fails its own request only, with an error that
says so, and that the number is sent as none where there is no error model or no data.

With `metadata` it checks that a client that asks for the metadata (get_meta) does not grow with each request."""
import ctypes
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

# Slow environments (sanitizers, emulation) multiply every wait by UDA_TEST_TIMEOUT_SCALE, which CTest sets from the
# configure-time cache variable of the same name (default 1). The Linux harness's --accept-scale also scales socket
# timeouts through a sitecustomize, so the listener wait there is scaled by both: only longer, never shorter.
SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)

EXPECTED = list(range(100))   # testplugin::array1dtest() returns an int index dimension of length 100


def null_dims_client(library, port):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.idamGetBatchAPIWithHost.argtypes = [ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_char_p),
                                            ctypes.c_int, ctypes.POINTER(ctypes.c_int), ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    uda.getIdamServerErrorStackRecordMsg.argtypes = [ctypes.c_int]
    uda.getIdamServerErrorStackRecordMsg.restype = ctypes.c_char_p
    host = b"127.0.0.1"
    good, rank2, rank1 = b"TESTPLUGIN::array1dtest()", b"TESTPLUGIN::nulldimstest()", b"TESTPLUGIN::nulldims1test()"

    def check_good():
        handle = uda.idamGetAPIWithHost(good, b"", host, int(port))
        assert handle >= 0, uda.getIdamServerErrorStackRecordMsg(0)

    def check_failed(handle):
        # a failed get reports the plugin's own error, from the server's error stack
        assert handle < 0, f"handle {handle}"
        message = uda.getIdamServerErrorStackRecordMsg(0)
        assert message is not None and b"simulated read failure" in message, message

    check_good()
    for request in (rank2, rank1):
        check_failed(uda.idamGetAPIWithHost(request, b"", host, int(port)))
        check_good()                    # the same server process is still serving this connection
    for requests in ((good, rank2), (good, rank1), (rank2, good), (rank1, good), (rank1, rank2)):
        count = len(requests)
        signals = (ctypes.c_char_p * count)(*requests)
        sources = (ctypes.c_char_p * count)(*([b""] * count))
        handles = (ctypes.c_int * count)()
        rc = uda.idamGetBatchAPIWithHost(signals, sources, count, handles, host, int(port))
        assert rc < 0, f"batch {requests}: rc {rc}"
        message = uda.getIdamServerErrorStackRecordMsg(0)
        assert message is not None and b"simulated read failure" in message, (requests, message)
        check_good()

    # A subset of a result that lacks an array is refused, and the same server process goes on
    no_values, no_data, no_dims, no_model, too_short = (
        b"subset dimension 0: it has points but no values", b"subset the data", b"without its dimensions",
        b"Unable to uncompress the dimension before subsetting", b"fewer values than its dimensions need")
    for missing, selection, expected in ((b"values", b"[1:3]", no_values), (b"values", b"[2]", no_values),
                                         (b"values", b"[::-1]", no_values), (b"data", b"[1:3]", no_data),
                                         (b"data", b"[2]", no_data), (b"dims", b"[1:3]", no_dims), (b"short", b"[1:3]", too_short),
                                         (b"short", b"[2]", too_short), (b"short", b"[::-1]", too_short),
                                         *((name, b"[1:3]", no_model) for name in (b"offs1", b"offs2", b"offs3", b"ints3"))):
        request = b"TESTPLUGIN::missingarraytest_" + missing + b"()" + selection
        for signal in (request, b'SS::SUBSET("' + request[:-len(selection)] + b'", ' + selection + b')'):
            handle = uda.idamGetAPIWithHost(signal, b"", host, int(port))
            message = uda.getIdamServerErrorStackRecordMsg(0)
            assert handle < 0 and message is not None and expected in message, (signal, handle, message)
            check_good()
    assert uda.idamGetAPIWithHost(b"TESTPLUGIN::missingarraytest_none()[1:3]", b"", host, int(port)) >= 0


def silent_batch_client(library, port):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetBatchAPIWithHost.argtypes = [ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_char_p),
                                            ctypes.c_int, ctypes.POINTER(ctypes.c_int), ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    good, silent = b"TESTPLUGIN::array1dtest()", b"TESTPLUGIN::silent_error_test()"

    def batch(*requests):
        count = len(requests)
        handles = (ctypes.c_int * count)()
        rc = uda.idamGetBatchAPIWithHost((ctypes.c_char_p * count)(*requests), (ctypes.c_char_p * count)(*([b""] * count)),
                                         count, handles, b"127.0.0.1", int(port))
        return rc, list(handles)

    for requests in ((good, silent, good), (silent, good), (good, silent)):
        rc, handles = batch(*requests)
        assert rc == -9876, f"batch {requests}: rc {rc}, handles {handles}"
        assert uda.getIdamErrorCode(rc) == 9876, uda.getIdamErrorCode(rc)
        rc, handles = batch(good, good)            # the same server process is still serving this connection
        assert rc == 0 and all(uda.getIdamErrorCode(handle) == 0 for handle in handles), (rc, handles)


def zero_code_client(library, port):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.idamGetBatchAPIWithHost.argtypes = [ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_char_p),
                                            ctypes.c_int, ctypes.POINTER(ctypes.c_int), ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    good, structure = b"TESTPLUGIN::array1dtest()", b"TESTPLUGIN::test4()"
    plain_zero, structure_zero = b"TESTPLUGIN::zero_code_error_test()", b"TESTPLUGIN::zero_code_structure_test()"

    def get(*requests):
        if len(requests) == 1:
            return uda.idamGetAPIWithHost(requests[0], b"", b"127.0.0.1", int(port))
        count = len(requests)
        return uda.idamGetBatchAPIWithHost((ctypes.c_char_p * count)(*requests), (ctypes.c_char_p * count)(*([b""] * count)),
                                           count, (ctypes.c_int * count)(), b"127.0.0.1", int(port))

    for requests in ((plain_zero,), (structure_zero,), (good, plain_zero), (structure, structure_zero), (structure_zero, structure)):
        rc = get(*requests)
        assert rc == -999, f"{requests}: rc {rc}"
        assert uda.getIdamErrorCode(rc) == 999, uda.getIdamErrorCode(rc)
        assert b"Error recorded with code 0" in uda.getIdamErrorMsg(rc), uda.getIdamErrorMsg(rc)
        for _ in range(2):              # the same server process is still serving this connection
            rc = get(structure)
            assert rc >= 0 and uda.getIdamErrorCode(rc) == 0, (requests, rc, uda.getIdamErrorMsg(rc))


class BatchError(ctypes.Structure):        # UDA_BATCH_ERROR (client/udaGetAPI.h)
    _fields_ = [("index", ctypes.c_int), ("code", ctypes.c_int), ("message", ctypes.c_char * 1024)]


class BatchItem(ctypes.Structure):         # UDA_BATCH_ITEM
    _fields_ = [("handle", ctypes.c_int), ("error", BatchError)]


def error_model_client(library, port):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    strings = ctypes.POINTER(ctypes.c_char_p)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.idamGetBatchAPIWithHost.argtypes = [strings, strings, ctypes.c_int, ctypes.POINTER(ctypes.c_int),
                                            ctypes.c_char_p, ctypes.c_int]
    uda.idamGetBatchAPIExWithHost.argtypes = [strings, strings, ctypes.c_int, ctypes.c_int, ctypes.POINTER(BatchItem),
                                              ctypes.POINTER(BatchError), ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamDataNum.argtypes = [ctypes.c_int]
    uda.getIdamServerErrorStackRecordMsg.argtypes = [ctypes.c_int]
    uda.getIdamServerErrorStackRecordMsg.restype = ctypes.c_char_p
    model = [ctypes.c_int, ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_float)]
    uda.getIdamErrorModel.argtypes = model
    uda.getIdamDimErrorModel.argtypes = model[:1] + [ctypes.c_int] + model[1:]
    host, port = b"127.0.0.1", int(port)
    invalid_model = 18009                  # UDA_INVALID_ERROR_MODEL (clientserver/udaErrors.h)

    def plugin(kind):
        return f"TESTPLUGIN::errormodeltest_{kind}()".encode()

    valid, empty = plugin("valid"), plugin("empty")

    def check_valid(handle, without=None):          # without: the one that has no model, "signal" or "dimension"
        assert handle >= 0 and uda.getIdamErrorCode(handle) == 0, uda.getIdamServerErrorStackRecordMsg(0)
        number, count, params = ctypes.c_int(), ctypes.c_int(), (ctypes.c_float * 8)()
        uda.getIdamErrorModel(handle, number, count, params)
        if without == "signal":
            assert (number.value, count.value) == (0, 0)
        else:
            assert (count.value, list(params)) == (8, [float(i + 1) for i in range(8)])
        uda.getIdamDimErrorModel(handle, 0, number, count, params)
        if without == "dimension":
            assert (number.value, count.value) == (0, 0)
        else:
            assert (count.value, list(params)) == (8, [float(100 + i) for i in range(8)])

    def check_message(message):
        assert message is not None and b"invalid error model" in message, message

    check_valid(uda.idamGetAPIWithHost(valid, b"", host, port))
    for part in ("signal", "dimension"):
        check_valid(uda.idamGetAPIWithHost(plugin(f"nomodel_{part}"), b"", host, port), without=part)
    for request in map(plugin, ("signal", "dimension", "badmodel_signal", "badmodel_dimension")):
        handle = uda.idamGetAPIWithHost(request, b"", host, port)
        assert handle == -invalid_model, (request, handle)
        check_message(uda.getIdamServerErrorStackRecordMsg(0))
        check_valid(uda.idamGetAPIWithHost(valid, b"", host, port))     # still the same server process

        signals, sources = (ctypes.c_char_p * 3)(valid, request, valid), (ctypes.c_char_p * 3)(b"", b"", b"")
        rc = uda.idamGetBatchAPIWithHost(signals, sources, 3, (ctypes.c_int * 3)(), host, port)
        assert rc < 0, rc
        check_message(uda.getIdamServerErrorStackRecordMsg(0))

        items, failure = (BatchItem * 3)(), BatchError()
        rc = uda.idamGetBatchAPIExWithHost(signals, sources, 3, 1, items, failure, host, port)     # UDA_BATCH_COLLECT
        assert rc == 0, (rc, failure.message)
        check_valid(items[0].handle)
        check_valid(items[2].handle)
        assert (items[1].handle, items[1].error.code) == (-1, invalid_model), items[1].error.code
        check_message(items[1].error.message)

    handle = uda.idamGetAPIWithHost(empty, b"", host, port)
    assert handle >= 0 and uda.getIdamErrorCode(handle) == 0, uda.getIdamServerErrorStackRecordMsg(0)
    number, count, params = ctypes.c_int(), ctypes.c_int(-1), (ctypes.c_float * 8)()
    uda.getIdamErrorModel(handle, number, count, params)
    assert (uda.getIdamDataNum(handle), count.value) == (0, 0)


def heap_in_use():
    """The bytes this process has allocated, or None where the C library cannot say."""
    libc = ctypes.CDLL(None)
    if sys.platform == "darwin":
        class Statistics(ctypes.Structure):        # malloc_statistics_t
            _fields_ = [("blocks_in_use", ctypes.c_uint), ("size_in_use", ctypes.c_size_t),
                        ("max_size_in_use", ctypes.c_size_t), ("size_allocated", ctypes.c_size_t)]
        statistics = Statistics()
        libc.malloc_zone_statistics.argtypes = [ctypes.c_void_p, ctypes.POINTER(Statistics)]
        libc.malloc_zone_statistics(None, statistics)
        return statistics.size_in_use
    for name, kind in (("mallinfo2", ctypes.c_size_t), ("mallinfo", ctypes.c_int)):
        if hasattr(libc, name):
            class Info(ctypes.Structure):          # uordblks is the eighth of ten fields
                _fields_ = [(f"field{i}", kind) for i in range(10)]
            function = getattr(libc, name)
            function.restype = Info
            return function().field7
    return None


def metadata_client(library, port):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    strings = ctypes.POINTER(ctypes.c_char_p)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.idamGetBatchAPIWithHost.argtypes = [strings, strings, ctypes.c_int, ctypes.POINTER(ctypes.c_int),
                                            ctypes.c_char_p, ctypes.c_int]
    uda.idamGetBatchAPIExWithHost.argtypes = [strings, strings, ctypes.c_int, ctypes.c_int, ctypes.POINTER(BatchItem),
                                              ctypes.POINTER(BatchError), ctypes.c_char_p, ctypes.c_int]
    uda.getIdamDataSource.argtypes = [ctypes.c_int]
    uda.getIdamDataSource.restype = ctypes.POINTER(ctypes.c_int)        # DATA_SOURCE*: leading int fields only
    uda.udaFree.argtypes = [ctypes.c_int]
    uda.udaFree.restype = None
    uda.udaSetProperty.argtypes = [ctypes.c_char_p]
    host, port = b"127.0.0.1", int(port)
    good, bad = b"TESTPLUGIN::array1dtest()", b"TESTPLUGIN::nulldimstest()"
    signals, sources = (ctypes.c_char_p * 2)(good, good), (ctypes.c_char_p * 2)(b"", b"")

    def single():
        return [uda.idamGetAPIWithHost(good, b"", host, port)]

    def refused():
        assert uda.idamGetAPIWithHost(bad, b"", host, port) < 0
        return []

    def batch():
        handles = (ctypes.c_int * 2)()
        assert uda.idamGetBatchAPIWithHost(signals, sources, 2, handles, host, port) == 0
        return list(handles)

    def policy_batch(policy):
        items = (BatchItem * 2)()
        assert uda.idamGetBatchAPIExWithHost(signals, sources, 2, policy, items, BatchError(), host, port) == 0
        return [item.handle for item in items]

    def metadata(handle):
        assert handle >= 0, handle
        return uda.getIdamDataSource(handle)[:11]

    uda.udaSetProperty(b"get_meta")
    requests = {"single": single, "refused": refused, "batch": batch, "raise": lambda: policy_batch(0),
                "collect": lambda: policy_batch(1)}
    first = single()[0]
    expected = metadata(first)
    for name, request in requests.items():
        for round in ("warm up", "measured"):
            before = heap_in_use()
            for _ in range(50):
                handles = request()
                assert all(metadata(handle) == expected for handle in handles), name
                while handles:                     # each result has metadata of its own: the others keep theirs
                    uda.udaFree(handles.pop())
                    assert all(metadata(handle) == expected for handle in handles), name
        if before is not None:
            # The metadata of one reply are about 100 kB, 5 MB for 50 replies
            growth = heap_in_use() - before
            print(name, growth)
            assert growth < 1000000, f"{name}: the client grew by {growth} bytes in 50 requests"
    assert metadata(first) == expected


# What testplugin's widedimtest_* functions hold (see do_widedimtest): a dimension of the native long types, values
# beyond 32 bits among them, that every coordinate of must arrive unchanged
WIDE = {
    "long": [1764633600000000000 + 1024 * i for i in range(6)],
    "ulong": [4294967296 + 1024 * i for i in range(6)],
    "long_small": [-5 + 3 * i for i in range(6)],        # negative, within 32 bits: keeps its type
    "long_irregular": [(1 << 40) + i if i % 2 == 0 else -(1 << 33) - i for i in range(6)],
}


# What testplugin's widedimtest_const_* functions hold: a constant dimension of six elements, per type, as
# (UDA type code, ctypes type, value). Integer ones are sent as a model with a zero step, as releases before 2.10 sent
# them (a client of those releases cannot receive a negative native long dimension any other way).
CONSTANT = {
    "char": (1, ctypes.c_int8, -7),
    "short": (2, ctypes.c_int16, -7),
    "int": (3, ctypes.c_int32, -7),
    "uint": (4, ctypes.c_uint32, 7),
    "long": (5, ctypes.c_int64, -7),
    "long_pos": (5, ctypes.c_int64, 7),
    "long_zero": (5, ctypes.c_int64, 0),
    "long_big": (5, ctypes.c_int64, 1 << 33),            # beyond 32 bits: sent as the 64-bit array
    "long_neg_big": (5, ctypes.c_int64, -(1 << 33)),
    "ulong_big": (10, ctypes.c_uint64, 1 << 33),
    "float": (6, ctypes.c_float, -2.5),
    "double": (7, ctypes.c_double, -2.5),
    "uchar": (8, ctypes.c_uint8, 7),
    "ushort": (9, ctypes.c_uint16, 7),
    "ulong": (10, ctypes.c_uint64, 7),
    "long64": (11, ctypes.c_int64, -7),
    "ulong64": (12, ctypes.c_uint64, 7),
}


def wide_dims_client(library, port):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamDimType.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamDimNum.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamDimData.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamDimData.restype = ctypes.c_void_p
    uda.getIdamDimBlock.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamDimBlock.restype = ctypes.POINTER(ctypes.c_int)      # DIMS*: leading int fields only
    uda.udaSetProperty.argtypes = [ctypes.c_char_p]
    uda.udaResetProperty.argtypes = [ctypes.c_char_p]
    # UDA_TYPE_LONG, UDA_TYPE_UNSIGNED_LONG, UDA_TYPE_LONG64, UDA_TYPE_UNSIGNED_LONG64 (clientserver/udaTypes.h)
    long_type, ulong_type, long64_type, ulong64_type = 5, 10, 11, 12
    for compression in (True, False):
        if compression:
            uda.udaResetProperty(b"noDimCompression")
        else:
            uda.udaSetProperty(b"noDimCompression")
        for name, expected in WIDE.items():
            signed = name != "ulong"
            handle = uda.idamGetAPIWithHost(f"TESTPLUGIN::widedimtest_{name}()".encode(), b"", b"127.0.0.1", int(port))
            assert handle >= 0 and uda.getIdamErrorCode(handle) == 0, (name, compression, handle)
            assert uda.getIdamDimNum(handle, 0) == len(expected)
            dim_type = uda.getIdamDimType(handle, 0)
            compressed = uda.getIdamDimBlock(handle, 0)[6]        # DIMS::compressed, as received
            fits_32 = all(-(1 << 31) <= v < (1 << 31) if signed else v < (1 << 32) for v in expected)
            if fits_32 or compressed:        # a regular dimension below 2^53 may travel as a model: its own type
                assert dim_type == (long_type if signed else ulong_type), (name, dim_type)
            else:
                assert dim_type == (long64_type if signed else ulong64_type), (name, dim_type)
            kind = ctypes.c_int64 if signed else ctypes.c_uint64
            data = ctypes.cast(uda.getIdamDimData(handle, 0), ctypes.POINTER(kind))
            values = [data[i] for i in range(len(expected))]
            assert values == expected, (name, compression, values)

        for name, (type_code, kind, value) in CONSTANT.items():
            handle = uda.idamGetAPIWithHost(f"TESTPLUGIN::widedimtest_const_{name}()".encode(), b"", b"127.0.0.1", int(port))
            assert handle >= 0 and uda.getIdamErrorCode(handle) == 0, (name, compression, handle)
            assert uda.getIdamDimNum(handle, 0) == 6
            compressed = uda.getIdamDimBlock(handle, 0)[6]
            is_integer = type_code not in (6, 7)
            wide = name in ("long_big", "long_neg_big", "ulong_big")
            if is_integer and not wide:
                # a model, or the array if the client asked for plain arrays
                assert compressed == (1 if compression else 0), (name, compression, compressed)
            if wide:
                # beyond the 32 bits a native long travels as: never a model (a client with a 4-byte long refuses it),
                # always the 64-bit array
                assert compressed == 0 and uda.getIdamDimType(handle, 0) == (12 if type_code == 10 else 11), (name, compression, compressed)
            data = ctypes.cast(uda.getIdamDimData(handle, 0), ctypes.POINTER(kind))
            values = [data[i] for i in range(6)]
            assert values == [value] * 6, (name, compression, values)
            if not compressed and not wide:
                assert uda.getIdamDimType(handle, 0) == type_code, (name, compression)


def client(library, port, mode):
    if mode == "nulldims":
        return null_dims_client(library, port)
    if mode == "widedims":
        return wide_dims_client(library, port)
    if mode == "silentbatch":
        return silent_batch_client(library, port)
    if mode == "zerocode":
        return zero_code_client(library, port)
    if mode == "errormodel":
        return error_model_client(library, port)
    if mode == "metadata":
        return metadata_client(library, port)
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    uda.getIdamDimBlock.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamDimBlock.restype = ctypes.POINTER(ctypes.c_int)    # DIMS*: leading int fields only
    uda.getIdamDimData.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamDimData.restype = ctypes.POINTER(ctypes.c_int)
    uda.udaSetProperty.argtypes = [ctypes.c_char_p]
    uda.udaGetProperty.argtypes = [ctypes.c_char_p]

    if mode == "1":
        uda.udaSetProperty(b"noDimCompression")
        assert uda.udaGetProperty(b"noDimCompression") == 1

    handle = uda.idamGetAPIWithHost(b"TESTPLUGIN::array1dtest()", b"", b"127.0.0.1", int(port))
    if handle < 0 or uda.getIdamErrorCode(handle) != 0:
        raise RuntimeError(f"request failed: handle={handle}, error={uda.getIdamErrorMsg(handle)!r}")

    dim = uda.getIdamDimBlock(handle, 0)
    dim_n, compressed = dim[5], dim[6]     # DIMS::dim_n, DIMS::compressed (as received)
    data = uda.getIdamDimData(handle, 0)
    values = [data[i] for i in range(dim_n)]
    assert values == EXPECTED, values[:10]
    expected_compressed = 0 if mode == "1" else 1
    assert compressed == expected_compressed, f"compressed on the wire: {compressed}"


def integration(server, library, plugin, modes=("0", "1")):
    with tempfile.TemporaryDirectory(prefix="uda-compress-dims-") as temporary:
        root = Path(temporary)
        configuration = root / "plugins.conf"
        configuration.write_text(
            f"TESTPLUGIN,function,testplugin,{Path(plugin).name},*,1,1,1,Test,testplugin::help()\n")
        env = {key: value for key, value in os.environ.items()
               if not key.startswith("UDA_") and key != "LD_PRELOAD"}
        env.update(UDA_LOG=temporary, UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a",
                   UDA_PLUGIN_CONFIG=str(configuration), UDA_PLUGIN_DIR=str(Path(plugin).parent),
                   UDA_SERVER_SSL_AUTHENTICATE="OFF", UDA_CLIENT_SSL_AUTHENTICATE="OFF",
                   # Not a confinement test: with Landlock on by default the server cannot read the configuration
                   # written to the scratch directory, and granting it the system paths is platform specific.
                   UDA_LANDLOCK="false")
        build_root = Path(server).resolve().parents[2]
        library_paths = sorted({str(path.parent) for path in build_root.rglob("*.so")})
        library_paths += [path for path in env.get("LD_LIBRARY_PATH", "").split(":") if path]
        env["LD_LIBRARY_PATH"] = ":".join(library_paths)

        def logs():
            return "\n".join(path.read_text(errors="replace") for path in root.glob("*.log"))

        for mode in modes:
            for path in root.glob("*.log"):
                path.unlink()
            with socket.socket() as listener:
                listener.bind(("127.0.0.1", 0))
                listener.listen(1)
                listener.settimeout(15 * SCALE)
                request = subprocess.Popen([sys.executable, __file__, "--client", library,
                                            str(listener.getsockname()[1]), mode], env=env,
                                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                process = None
                try:
                    with listener.accept()[0] as connection:
                        process = subprocess.Popen([server], env=env, stdin=connection,
                                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    output, _ = request.communicate(timeout=30 * SCALE)
                    process.wait(timeout=10 * SCALE)
                finally:
                    for child in (request, process):
                        if child is not None and child.poll() is None:
                            child.kill()
                            child.wait()
            text = output.decode(errors="replace")
            assert request.returncode == 0, f"noDimCompression={mode}:\n{text}\n{logs()}"
            assert process.returncode == 0, f"server exited {process.returncode}"
            assert "protocolVersion 11" in logs(), "protocol version 11 was not negotiated"


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        integration(*sys.argv[1:4], modes=(sys.argv[4],) if sys.argv[4:] in (["nulldims"], ["widedims"], ["silentbatch"], ["zerocode"], ["errormodel"], ["metadata"]) else ("0", "1"))
