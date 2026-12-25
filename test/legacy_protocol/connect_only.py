"""A client that connects with protocol version 6 or older gets one warning in the server log that it is not supported.
The handshake still completes with a server block, and the server ends normally when no request follows; requests, which are
all refused, are in session_end.py. A newer client gets no warning.

The client is a script that sends only the CLIENT_BLOCK of the handshake, reads the reply, closes its sending side and
reads until the server closes: a server that writes to a client that has gone is ended by SIGPIPE. Each connection
is accepted on this test's own listener, on a port the system chose, and handed to a server process started for it.

usage: connect_only.py <uda_server>
"""
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile

SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)
MARKER = "UNSUPPORTED CLIENT PROTOCOL"


def xdr_string(text):
    return struct.pack(">I", len(text)) + text + bytes(-len(text) % 4)


def client_block(version, user):
    """docs/protocol/protocol-11.md, CLIENT_BLOCK field order, as one XDR record"""
    body = struct.pack(">iii", version, 1234, 600) + xdr_string(user)
    body += struct.pack(">Ii", 0, 0) + struct.pack(">11i", *[0] * 11)
    if version >= 5:
        body += struct.pack(">I", 0)
    if version >= 7:
        body += xdr_string(b"test") + xdr_string(b"")
    return struct.pack(">I", 0x80000000 | len(body)) + body


def start(server, logdir):
    """A server process with a connection of its own: the process and the client's socket"""
    env = {k: v for k, v in os.environ.items() if not k.startswith("UDA_") and k != "LD_PRELOAD"}
    env.update(UDA_LOG=str(logdir) + "/", UDA_LOG_LEVEL="WARN", UDA_LANDLOCK="false", UDA_SERVER_TLS_MODE="off")
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        peer = socket.create_connection(listener.getsockname())
        connection = listener.accept()[0]
    process = subprocess.Popen([server], env=env, stdin=connection, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
    connection.close()
    return process, peer


def connect(server, root, version, user=b"olduser"):
    """Returns the version in the server block that came back, and the server's log"""
    logdir = root / f"v{version}-{len(user)}"
    logdir.mkdir()
    process, peer = start(server, logdir)
    try:
        with peer:
            peer.settimeout(20 * SCALE)
            peer.sendall(client_block(version, user))
            reply = b""
            while len(reply) < 8:
                data = peer.recv(4096)
                assert data, f"version {version}: the server closed the connection without a server block"
                reply += data
            peer.shutdown(socket.SHUT_WR)
            while peer.recv(4096):
                pass
        process.wait(timeout=20 * SCALE)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
    # Below 0: a signal ended it, as when it used the request that never came
    assert process.returncode == 0, f"version {version}: the server ended with status {process.returncode}"
    log = "\n".join(p.read_text(errors="replace") for p in sorted(logdir.iterdir()))
    return struct.unpack(">i", reply[4:8])[0], log


def main(server):
    with tempfile.TemporaryDirectory(prefix="uda-legacy-protocol-") as temporary:
        root = Path(temporary)
        for version in (6, 5):
            replied, log = connect(server, root, version)
            lines = [line for line in log.splitlines() if MARKER in line]
            assert replied > 0, replied
            assert len(lines) == 1, f"version {version}: {len(lines)} warnings:\n{log}"
            for text in ("client 127.0.0.1 ", "(user olduser)", f"protocol version {version}.",
                         "not supported: rebuild the client"):
                assert text in lines[0], f"version {version}: no '{text}' in: {lines[0]}"
        # The user name is the client's own text: it cannot add a line to the log
        _, log = connect(server, root, 6, b"a\n" + MARKER.encode())
        assert sum(f">> {MARKER}: client" in line for line in log.splitlines()) == 1, log
        assert not any(line.startswith(MARKER) for line in log.splitlines()), log
        _, log = connect(server, root, 7)
        assert MARKER not in log, log
    print("ok")


if __name__ == "__main__":
    main(sys.argv[1])
