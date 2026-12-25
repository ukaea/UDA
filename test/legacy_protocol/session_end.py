"""The server refuses every request of a client of protocol version 6 or older, and closes the connection when that client's
session ends: a request of a current client that follows on the same connection gets no reply. The first request on a
connection from a client of versions 7 to 11 does get one (here an error, as the server has no plugins).

This program is the client. It does not end its own side: the server must close by itself.

usage: session_end.py <uda_server>
"""
from pathlib import Path
import re
import struct
import sys
import tempfile

from connect_only import SCALE, client_block, start, xdr_string

CLOSEDOWN, SLEEP, UNKNOWN = 13, 14, 99
CLIENT_CLOSEDOWN = 8    # flag of a current client
REFUSAL = b"Protocol 1 Error (Receiving Client Request)"


def record(body):
    return struct.pack(">I", 0x80000000 | len(body)) + body


def number(value):
    return record(struct.pack(">i", value))


def block(version, flags=0):
    """The body of a client block, with the field that version 11 adds"""
    body = client_block(version, b"tester")[4:]
    at = 12 + len(xdr_string(b"tester"))
    body = body[:at] + struct.pack(">I", flags) + body[at + 4:]
    return body + (struct.pack(">i", 1) if version >= 11 else b"")


def request(version):
    """docs/protocol/protocol-11.md: a client block and one request, as one record"""
    body = block(version) + (struct.pack(">i", 1) if version >= 8 else b"")
    body += struct.pack(">3i", 20, 0, -1) + xdr_string(b"") * 7
    body += xdr_string(b"NOPLUGIN::none()") + xdr_string(b"") + xdr_string(b"::") + struct.pack(">i", 0)
    return record(body)


def reply(peer):
    """The next record, or None if the server has closed the connection"""
    def exactly(count):
        data = b""
        while len(data) < count:
            try:
                chunk = peer.recv(count - len(data))
            except ConnectionResetError:    # it closed with something of ours unread
                chunk = b""
            if not chunk:
                return None
            data += chunk
        return data

    body, last = b"", False
    while not last:
        mark = exactly(4)
        if mark is None:
            return None
        length, = struct.unpack(">I", mark)
        body += exactly(length & 0x7fffffff)
        last = bool(length & 0x80000000)
    return body


def session(server, root, talk):
    """Runs talk(peer), checks that the server then ends normally, and returns its error log"""
    logs = Path(tempfile.mkdtemp(dir=root))
    process, peer = start(server, logs)
    try:
        with peer:
            peer.settimeout(20 * SCALE)
            talk(peer)
            assert reply(peer) is None, "a reply after the end of the session"
            status = process.wait(timeout=20 * SCALE)
            assert status == 0, f"the server ended with status {status}"
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
    log = logs / "Error.log"
    return log.read_text(errors="replace") if log.exists() else ""


def old_client(version, ending, echo):
    def talk(peer):
        peer.sendall(client_block(version, b"olduser"))
        assert reply(peer), "no server block"
        peer.sendall(record(bytes(80)))    # a request: its content is not looked at
        refusal = reply(peer)
        assert refusal, "no refusal"
        assert struct.unpack_from(">iI", refusal, 4) == (1, 1) and refusal.count(REFUSAL) == 2, refusal
        # In one piece, so that the request is there before the server can have closed
        peer.sendall(ending + request(11))
        if echo is not None:
            assert reply(peer) == struct.pack(">i", echo)
    return talk


def current_client(version):
    def talk(peer):
        peer.sendall(record(block(version)))
        assert reply(peer), "no server block"
        for _ in range(2):
            peer.sendall(request(version))
            answer = reply(peer)
            assert answer and REFUSAL not in answer, answer
        peer.sendall(record(block(version, CLIENT_CLOSEDOWN)))
    return talk


def main(server):
    with tempfile.TemporaryDirectory(prefix="uda-legacy-end-") as root:
        failures = []

        def check(name, talk, logged):
            try:
                log = session(server, root, talk)
                found = len(re.findall(r"^1 olduser .* 1 \[legacyServer\] \[" + re.escape(REFUSAL.decode()), log, re.M))
                assert found == logged, log
                print(f"ok: {name}")
            except AssertionError as error:
                failures.append(f"{name}: {error}")

        for version in (6, 5):
            check(f"version {version}, closedown", old_client(version, number(CLOSEDOWN), None), 1)
            # Anything but a wake-up ends a session that sleeps; the server repeats the number first
            check(f"version {version}, unknown wake-up", old_client(version, number(SLEEP) + number(UNKNOWN), UNKNOWN), 1)
        for version in range(7, 12):
            check(f"version {version}", current_client(version), 0)
        assert not failures, "\n".join(failures)


if __name__ == "__main__":
    main(sys.argv[1])
