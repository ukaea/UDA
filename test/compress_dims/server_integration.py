"""Exercise dimension compression through a real server: protocol negotiation, decoding a plugin-compressed
dimension, and the client's noDimCompression property (CLIENT_BLOCK::compressDim, protocol >= 11).

With the extra argument `nulldims` it instead checks that a plugin that fails after setting the rank, with no
dimensions allocated, gets its own error to the client and leaves the server running (single, and legacy batch)."""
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


# What testplugin's widedimtest_* functions hold (see do_widedimtest): a dimension of the native long types, values
# beyond 32 bits among them, that every coordinate of must arrive unchanged
WIDE = {
    "long": [1764633600000000000 + 1024 * i for i in range(6)],
    "ulong": [4294967296 + 1024 * i for i in range(6)],
    "long_small": [-5 + 3 * i for i in range(6)],        # negative, within 32 bits: keeps its type
    "long_irregular": [(1 << 40) + i if i % 2 == 0 else -(1 << 33) - i for i in range(6)],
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


def client(library, port, mode):
    if mode == "nulldims":
        return null_dims_client(library, port)
    if mode == "widedims":
        return wide_dims_client(library, port)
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
        integration(*sys.argv[1:4], modes=(sys.argv[4],) if sys.argv[4:] in (["nulldims"], ["widedims"]) else ("0", "1"))
