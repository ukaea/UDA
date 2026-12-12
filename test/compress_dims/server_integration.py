"""Exercise dimension compression through a real server: protocol negotiation, decoding a plugin-compressed
dimension, and the client's noDimCompression property (CLIENT_BLOCK::compressDim, protocol >= 11)."""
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


def client(library, port, disable_compression):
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

    if disable_compression == "1":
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
    expected_compressed = 0 if disable_compression == "1" else 1
    assert compressed == expected_compressed, f"compressed on the wire: {compressed}"


def integration(server, library, plugin):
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

        for disable_compression in ("0", "1"):
            for path in root.glob("*.log"):
                path.unlink()
            with socket.socket() as listener:
                listener.bind(("127.0.0.1", 0))
                listener.listen(1)
                listener.settimeout(15 * SCALE)
                request = subprocess.Popen([sys.executable, __file__, "--client", library,
                                            str(listener.getsockname()[1]), disable_compression], env=env,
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
            assert request.returncode == 0, f"noDimCompression={disable_compression}:\n{text}\n{logs()}"
            assert process.returncode == 0, f"server exited {process.returncode}"
            assert "protocolVersion 11" in logs(), "protocol version 11 was not negotiated"


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        integration(*sys.argv[1:4])
