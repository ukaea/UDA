"""A misspelt UDA_CLIENT_TLS_MODE or UDA_SERVER_TLS_MODE must be refused, not read as "off". So must an unrecognised
legacy UDA_SERVER_SSL_AUTHENTICATE, while a recognised one (here "off") still starts the server.

In a build without TLS the mode was only checked when it parsed to something other than off, so a typo such as
"sever" ran in the clear. The check is the same in builds with and without TLS support, so this runs in both.

usage: mode_typo.py <uda_server> <client library>
"""
import ctypes
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)
TLS_CONFIG_INVALID = 710


def clean_env(**extra):
    env = {key: value for key, value in os.environ.items() if not key.startswith("UDA_") and key != "LD_PRELOAD"}
    env.update(extra)
    return env


def client(library, port, logdir):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    handle = uda.idamGetAPIWithHost(b"HELP::ping()", b"", b"127.0.0.1", int(port))
    print(uda.getIdamErrorCode(handle), uda.getIdamErrorMsg(handle).decode())


def check_client(library, root):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        logdir = root / "client"
        logdir.mkdir()
        done = subprocess.run(
            [sys.executable, __file__, "--client", library, str(listener.getsockname()[1]), str(logdir)],
            env=clean_env(UDA_CLIENT_TLS_MODE="sever", UDA_LOG=str(logdir) + "/", UDA_LOG_LEVEL="DEBUG"),
            capture_output=True, timeout=60 * SCALE)
    text = done.stdout.decode(errors="replace") + done.stderr.decode(errors="replace")
    assert done.returncode == 0, text
    code, _, message = done.stdout.decode().strip().splitlines()[-1].partition(" ")
    assert int(code) == TLS_CONFIG_INVALID and "Invalid UDA_CLIENT_TLS_MODE" in message, text


def run_server(server, root, name, accepted=False, **env):
    """Starts the server on a connection with env set; returns its exit status and log text"""
    logdir = root / name
    logdir.mkdir()
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        peer = socket.create_connection(listener.getsockname())
        connection = listener.accept()[0]
        process = subprocess.Popen(
            [server], env=clean_env(UDA_LOG=str(logdir) + "/", UDA_LOG_LEVEL="DEBUG", UDA_LANDLOCK="false", **env),
            stdin=connection, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        connection.close()
        try:
            if accepted:
                # A valid setting: the server waits for the client's request, so close the connection and let it go
                peer.close()
            process.wait(timeout=30 * SCALE)
        finally:
            peer.close()
            if process.poll() is None:
                process.kill()
                process.wait()
    return "\n".join(path.read_text(errors="replace") for path in logdir.iterdir())


def check_server(server, root):
    logs = run_server(server, root, "server", UDA_SERVER_TLS_MODE="sever")
    assert "Invalid UDA_SERVER_TLS_MODE" in logs, logs[-2000:]
    # The legacy flag: an unrecognised value is refused, as a misspelt mode is
    logs = run_server(server, root, "legacy", UDA_SERVER_SSL_AUTHENTICATE="enable")
    assert "Invalid UDA_SERVER_SSL_AUTHENTICATE value 'enable'" in logs, logs[-2000:]
    # ... but not when the mode variable decides, and not for a recognised value
    logs = run_server(server, root, "legacy_ignored", accepted=True, UDA_SERVER_SSL_AUTHENTICATE="enable", UDA_SERVER_TLS_MODE="off")
    assert "Invalid UDA_SERVER_SSL_AUTHENTICATE" not in logs, logs[-2000:]
    logs = run_server(server, root, "legacy_off", accepted=True, UDA_SERVER_SSL_AUTHENTICATE="off")
    assert "Invalid UDA_SERVER_SSL_AUTHENTICATE" not in logs, logs[-2000:]


def main(server, library):
    with tempfile.TemporaryDirectory(prefix="uda-tls-mode-") as temporary:
        root = Path(temporary)
        check_client(library, root)
        check_server(server, root)


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        main(*sys.argv[1:3])
