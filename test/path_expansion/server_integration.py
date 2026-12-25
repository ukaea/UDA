"""Server-side expansion of $NAME in the path of a BYTES request, through a real server (one server process per
connection, as under inetd).

  - $VAR/sub/file, with VAR set only in the server's environment, returns the file's bytes
  - a path that would not fit once expanded gets an error and the server process exits cleanly
  - a path outside the downloadable directories is refused, and the refusal does not contain the expanded path
  - the same refusal for the path of a request for a file format (FORMAT::$VAR/..., a plugin registered as a file
    format): that route expands the path in the request builder, not in a plugin
  - a path that would not fit once the server has replaced its start (UDA_PRIVATE_PATH_TARGET) gets an error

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

CONTENT = bytes(range(256)) * 3 + b"end of file"
SECRET = b"not for download"
OVER_LONG = 1100                      # characters in the value of the long variable: more than a path can hold


def client(library, port, scenario):
    """Runs in its own process: the variables are not set here, only in the server's environment"""
    assert "UDA_TEST_DATA" not in os.environ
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
    uda.getIdamServerErrorStackRecordCode.argtypes = [ctypes.c_int]

    def get(request, source=""):
        return uda.idamGetAPIWithHost(request.encode(), source.encode(), b"127.0.0.1", int(port))

    def error_text():
        """Everything the client is told about the failure"""
        count = uda.getIdamServerErrorStackSize()
        records = [uda.getIdamServerErrorStackRecordMsg(i) for i in range(count)]
        return [r.decode(errors="replace") for r in records if r], [uda.getIdamServerErrorStackRecordCode(i) for i in range(count)]

    if scenario == "read":
        for request, expect in (("BYTES::read(path=$UDA_TEST_DATA/sub/file.bin)", CONTENT),
                                ("BYTES::read(path=$UDA_TEST_DATA/sub/file.bin, offset=10, max_bytes=20)", CONTENT[10:30])):
            handle = get(request)
            assert handle >= 0, (request, error_text())
            data = ctypes.string_at(uda.getIdamData(handle), uda.getIdamDataNum(handle))
            assert data == expect, (request, len(data))
        size = get("BYTES::size(path=$UDA_TEST_DATA/sub/file.bin)")
        assert size >= 0, error_text()
        assert ctypes.c_long.from_address(uda.getIdamData(size)).value == len(CONTENT)
    elif scenario == "toolong":
        # fits in the request, but not once the variable is expanded
        handle = get("BYTES::read(path=$UDA_TEST_LONG/x)")
        assert handle < 0, "an over-long path was accepted"
        messages, codes = error_text()
        assert messages, "no error from the server"
        assert any("too long" in m for m in messages), messages
        assert not any("vvvvvvvv" in m for m in messages), "the error carries the expanded path"
        assert 18001 in codes, codes
        # nothing follows the variable name, and it is unset: left as written
        handle = get("BYTES::read(path=/a/$UDA_TEST_UNSET)")
        assert handle < 0
        messages, _ = error_text()
        assert any("Provided File Path Not Found!" in m for m in messages), messages
        assert not any("too long" in m for m in messages), messages
        # the same server process still answers
        handle = get("BYTES::read(path=$UDA_TEST_DATA/sub/file.bin)")
        assert handle >= 0, error_text()
    elif scenario == "fileformat":
        # a file format request: the path follows the delimiter and is expanded by the server when the request is built
        handle = get("signal", "UDAFILE::$UDA_TEST_LONG/x.dat")
        assert handle < 0, "an over-long path was accepted"
        messages, codes = error_text()
        assert any("too long after expanding" in m for m in messages), messages
        assert not any("vvvvvvvv" in m for m in messages), "the error carries the expanded path"
        assert 18001 in codes, codes
        # the same server process still answers
        handle = get("BYTES::read(path=$UDA_TEST_DATA/sub/file.bin)")
        assert handle >= 0, error_text()
    elif scenario == "replaced":
        # the path itself fits
        path = "/" + "/".join(["p" * 99] * 10) + "/x.dat"
        assert len(path) < 1024
        handle = get("signal", "UDAFILE::" + path)
        assert handle < 0, "an over-long path was accepted"
        messages, codes = error_text()
        assert any("too long after replacing" in m for m in messages), messages
        assert not any("pppppppp" in m or "ssssssss" in m for m in messages), "the error carries the path"
        assert 18001 in codes, codes
        # the same server process still answers
        handle = get("BYTES::read(path=$UDA_TEST_DATA/sub/file.bin)")
        assert handle >= 0, error_text()
    elif scenario == "refused":
        handle = get("BYTES::read(path=$UDA_TEST_OUTSIDE/secret.bin)")
        assert handle < 0, "a file outside the downloadable directories was served"
        messages, _ = error_text()
        text = " ".join(messages) + " " + (uda.getIdamErrorMsg(handle) or b"").decode(errors="replace")
        assert "Bad Path Provided $UDA_TEST_OUTSIDE/secret.bin" in text, text
        outside = os.environ["UDA_TEST_OUTSIDE_VALUE"]
        assert outside not in text, f"the refusal contains the expanded path: {text}"
        assert SECRET.decode() not in text
    else:
        raise SystemExit(f"unknown scenario {scenario}")


def integration(server, library, plugin):
    with tempfile.TemporaryDirectory(prefix="uda-path-expansion-") as temporary:
        root = Path(temporary).resolve()
        allowed, outside = root / "allowed", root / "outside"
        (allowed / "sub").mkdir(parents=True)
        outside.mkdir()
        (allowed / "sub" / "file.bin").write_bytes(CONTENT)
        (outside / "secret.bin").write_bytes(SECRET)
        configuration = root / "plugins.conf"
        # UDAFILE is a file format: the request builder expands the path that follows the delimiter. The refusal comes
        # before any plugin is called, so which plugin it names does not matter
        configuration.write_text(f"BYTES,function,bytesPlugin,{Path(plugin).name},*,2,1,1,Bytes,BYTES::read()\n"
                                 f"UDAFILE,file,bytesPlugin,{Path(plugin).name},.dat,2,1,1,Bytes,UDAFILE::file.dat\n")

        base = {key: value for key, value in os.environ.items()
                if not key.startswith("UDA_") and key not in ("LD_PRELOAD", "EXTERNAL_USER")}
        server_env = dict(base)
        server_env.update(UDA_LOG=temporary, UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a",
                          UDA_PLUGIN_CONFIG=str(configuration), UDA_PLUGIN_DIR=str(Path(plugin).parent),
                          UDA_SERVER_SSL_AUTHENTICATE="OFF", UDA_CLIENT_SSL_AUTHENTICATE="OFF", UDA_LANDLOCK="false",
                          UDA_DOWNLOADABLE_PATHS=str(allowed),
                          UDA_TEST_DATA=str(allowed), UDA_TEST_OUTSIDE=str(outside),
                          UDA_TEST_LONG="v" * OVER_LONG)
        client_env = dict(base)
        client_env.update(UDA_CLIENT_SSL_AUTHENTICATE="OFF", UDA_TEST_OUTSIDE_VALUE=str(outside))
        build_root = Path(server).resolve().parents[2]
        library_paths = sorted({str(path.parent) for path in list(build_root.rglob("*.so")) + list(build_root.rglob("*.dylib"))})
        library_paths += [path for path in server_env.get("LD_LIBRARY_PATH", "").split(":") if path]
        for env in (server_env, client_env):
            env["LD_LIBRARY_PATH"] = ":".join(library_paths)

        def logs():
            return "\n".join(path.read_text(errors="replace") for path in root.glob("*.log"))

        for scenario in ("read", "toolong", "fileformat", "replaced", "refused"):
            for path in root.glob("*.log"):
                path.unlink()
            env = dict(server_env)
            if scenario == "replaced":
                env.update(UDA_PRIVATE_PATH_TARGET="*", UDA_PRIVATE_PATH_SUBSTITUTE="/" + "s" * 900)
            with socket.socket() as listener:
                listener.bind(("127.0.0.1", 0))
                listener.listen(1)
                listener.settimeout(15 * SCALE)
                request = subprocess.Popen([sys.executable, __file__, "--client", library,
                                            str(listener.getsockname()[1]), scenario], env=client_env,
                                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                process = None
                try:
                    try:
                        connection = listener.accept()[0]
                    except socket.timeout:
                        request.kill()
                        raise AssertionError(f"{scenario}: the client did not connect:\n"
                                             + request.communicate()[0].decode(errors="replace"))
                    with connection:
                        process = subprocess.Popen([server], env=env, stdin=connection,
                                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    output, _ = request.communicate(timeout=60 * SCALE)
                    process.wait(timeout=20 * SCALE)
                finally:
                    for child in (request, process):
                        if child is not None and child.poll() is None:
                            child.kill()
                            child.wait()
            text = output.decode(errors="replace")
            assert request.returncode == 0, f"{scenario}:\n{text}\n{logs()}"
            assert process.returncode == 0, f"{scenario}: the server exited with {process.returncode}\n{logs()}"
            print(f"{scenario}: ok")


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        integration(*sys.argv[1:4])
