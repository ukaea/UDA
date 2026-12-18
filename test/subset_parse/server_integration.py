"""A server-side subset operation that cannot be converted gets an error reply on both routes that reach its parser (the
SUBSET function of the server-side plugin, and XML subset actions), and the same connection then serves a normal request.
A supported operation still works. One server process (as under inetd) serves every request of the test.

Usage: server_integration.py <server> <client-library> <bytes-plugin-library>"""
import ctypes
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

# Slow environments (sanitizers, emulation) multiply every wait by UDA_TEST_TIMEOUT_SCALE
SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)

CONTENT = bytes(range(200))


def client(library, port, data_file):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamDataNum.argtypes = [ctypes.c_int]
    uda.getIdamData.argtypes = [ctypes.c_int]
    uda.getIdamData.restype = ctypes.c_void_p
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    uda.getIdamServerErrorStackSize.restype = ctypes.c_int
    uda.getIdamServerErrorStackRecordMsg.argtypes = [ctypes.c_int]
    uda.getIdamServerErrorStackRecordMsg.restype = ctypes.c_char_p

    def get(signal, source=""):
        return uda.idamGetAPIWithHost(signal.encode(), source.encode(), b"127.0.0.1", int(port))

    def errors():
        records = [uda.getIdamServerErrorStackRecordMsg(i) for i in range(uda.getIdamServerErrorStackSize())]
        return [r.decode(errors="replace") for r in records if r]

    def data(handle):
        return ctypes.string_at(uda.getIdamData(handle), uda.getIdamDataNum(handle))

    def normal_request():
        handle = get(f"BYTES::read(path={data_file})")
        assert handle >= 0, errors()
        assert data(handle) == CONTENT

    subset_function = 'SS::SUBSET("BYTES::read(path=%s)", [%s])'
    xml = ('<?xml version="1.0"?><action><signal><subset data="BYTES::read(path=%s)" operation="%s" bound="0" '
           'dimid="0"/></signal></action>')

    normal_request()

    # forms the parser has no branch for, an index that does not fit, and text that is not a number
    for operation in (">=1", "<=0.5", "!=3", "=2", "abc", "99999999999999999999", "1:abc"):
        handle = get(subset_function % (data_file, operation))
        assert handle < 0, f"subset function accepted [{operation}]"
        assert errors(), f"no error stack for [{operation}]"
        normal_request()

    for operation in (">=1", "&lt;=0.5", "abc", "99999999999999999999"):
        handle = get(xml % (data_file, operation))
        assert handle < 0, f"XML subset accepted [{operation}]"
        assert errors(), f"no error stack for XML [{operation}]"
        normal_request()


def integration(server, library, plugin):
    with tempfile.TemporaryDirectory(prefix="uda-subset-parse-") as temporary:
        root = Path(temporary).resolve()
        allowed = root / "allowed"
        allowed.mkdir()
        data_file = allowed / "file.bin"
        data_file.write_bytes(CONTENT)
        configuration = root / "plugins.conf"
        configuration.write_text(f"BYTES,function,bytesPlugin,{Path(plugin).name},*,2,1,1,Bytes,BYTES::read()\n")

        base = {key: value for key, value in os.environ.items()
                if not key.startswith("UDA_") and key not in ("LD_PRELOAD", "EXTERNAL_USER")}
        server_env = dict(base)
        server_env.update(UDA_LOG=temporary, UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a",
                          UDA_PLUGIN_CONFIG=str(configuration), UDA_PLUGIN_DIR=str(Path(plugin).parent),
                          UDA_SERVER_SSL_AUTHENTICATE="OFF", UDA_CLIENT_SSL_AUTHENTICATE="OFF", UDA_LANDLOCK="false",
                          UDA_DOWNLOADABLE_PATHS=str(allowed))
        client_env = dict(base)
        client_env.update(UDA_CLIENT_SSL_AUTHENTICATE="OFF")
        build_root = Path(server).resolve().parents[2]
        library_paths = sorted({str(path.parent) for path in list(build_root.rglob("*.so")) + list(build_root.rglob("*.dylib"))})
        library_paths += [path for path in server_env.get("LD_LIBRARY_PATH", "").split(":") if path]
        for env in (server_env, client_env):
            env["LD_LIBRARY_PATH"] = ":".join(library_paths)

        def logs():
            return "\n".join(path.read_text(errors="replace") for path in root.glob("*.log"))

        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(15 * SCALE)
            request = subprocess.Popen([sys.executable, __file__, "--client", library, str(listener.getsockname()[1]),
                                        str(data_file)], env=client_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            process = None
            try:
                try:
                    connection = listener.accept()[0]
                except socket.timeout:
                    request.kill()
                    raise AssertionError("the client did not connect:\n" + request.communicate()[0].decode(errors="replace"))
                with connection:
                    process = subprocess.Popen([server], env=server_env, stdin=connection,
                                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                output, _ = request.communicate(timeout=120 * SCALE)
                process.wait(timeout=30 * SCALE)
            finally:
                for child in (request, process):
                    if child is not None and child.poll() is None:
                        child.kill()
                        child.wait()
        text = output.decode(errors="replace")
        assert request.returncode == 0, f"{text}\n{logs()}"
        assert process.returncode == 0, f"the server exited with {process.returncode}\n{logs()}"
        print("subset operations: ok")


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        integration(*sys.argv[1:4])
