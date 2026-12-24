"""The idle limit the client asks for (UDA_TIMEOUT), when the client stops part of the way through a request, with the real
client and server on plain connections and (with --tls) on TLS, where that is part of the way through a record.

  * a client that stops there is disconnected at its limit, like one that sends nothing;
  * one that only pauses there, for less than the limit, is served.

usage: server_integration.py <uda_server> <client library> <testplugin library> [--tls]
Exit status 77 (skipped) when --tls is given but there is no openssl command to make the test certificates.
"""
import json
from pathlib import Path
import select
import shutil
import socket
import sys
import tempfile
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "handshake_deadline"))
from server_integration import SCALE, Bench, connected_pair, logs, make_certificate, start_client  # noqa: E402

LIMIT = int(4 * SCALE)      # the client reconnects by itself 2 s before it, so the second request must come at once
MARGIN = 2 * SCALE
STEP = 20 * SCALE           # the longest that any one step may take
ATTEMPTS = 3                # on a busy machine the second request may come too late


class Reconnected(Exception):
    """The client opened a new connection before its second request, which so is not on the connection under test"""


class Proxy:
    """Joins one client to one server. Once `cut` is set, only that many bytes of the next request are passed on, and
    the rest after `pause` seconds (None: never). A second connection is closed at once, and sets `reconnected`"""

    def __init__(self, bench, tls):
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(5)
        self.listener.settimeout(0.1)
        self.port = self.listener.getsockname()[1]
        self.cut = self.pause = self.stopped_at = self.server = None
        self.logdir = None
        self.reconnected = self.closed = False
        self.sockets = []
        self.acceptor = threading.Thread(target=self.serve, args=(bench, tls), daemon=True)
        self.acceptor.start()

    def accept(self):
        """The next connection, or None once the proxy is closed"""
        while not self.closed:
            try:
                return self.listener.accept()[0]
            except socket.timeout:
                pass
        return None

    def serve(self, bench, tls):
        outer = self.accept()
        if outer is None:
            return
        inner, connection = connected_pair()
        self.sockets = [outer, inner]
        self.server, self.logdir = bench.start(connection, tls)
        threading.Thread(target=self.forward, args=(outer, inner, True), daemon=True).start()
        threading.Thread(target=self.forward, args=(inner, outer, False), daemon=True).start()
        second = self.accept()
        if second is not None:
            self.reconnected = True
            second.close()

    def forward(self, source, target, requests):
        try:
            while True:
                data = source.recv(65536)
                if not data:
                    break
                if requests and self.cut is not None and self.stopped_at is None:
                    target.sendall(data[:self.cut])
                    self.stopped_at = time.monotonic()
                    if self.pause is None:
                        return      # both ends stay open
                    time.sleep(self.pause)
                    data = data[self.cut:]
                target.sendall(data)
        except OSError:
            pass
        for end in (source, target):
            try:
                end.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def wait(self, done, seconds, what):
        """Wait until done() is true, for at most `seconds`; return whether it is or, with `what`, fail if it is not"""
        end = time.monotonic() + seconds
        while not done():
            if self.reconnected:
                raise Reconnected
            if time.monotonic() >= end:
                assert what is None, f"{what}: nothing after {seconds:.0f} s\n{self.log()}"
                return False
            time.sleep(0.01)
        return True

    def log(self):
        return logs(self.logdir)[-3000:] if self.logdir is not None else "the client has not connected"

    def close(self):
        self.closed = True
        self.acceptor.join(STEP)
        self.listener.close()
        for s in self.sockets:
            s.close()
        if self.server is not None:
            if self.server.poll() is None:
                self.server.kill()
            self.server.wait(STEP)


def request(process, proxy, name):
    process.stdin.write("get\n")
    process.stdin.flush()
    proxy.wait(lambda: select.select([process.stdout], [], [], 0)[0], STEP, f"{name}: waiting for the client's result")
    line = process.stdout.readline()
    assert line, f"{name}: the client ended without a result\n{proxy.log()}"
    return json.loads(line)


def partial_request(bench, tls, cut, pause):
    name = f"{'tls' if tls else 'plain'}, {cut} bytes, {'stopped' if pause is None else 'paused'}"
    for attempt in range(1, ATTEMPTS + 1):
        try:
            return attempt_partial_request(bench, tls, cut, pause, name)
        except Reconnected:
            print(f"{name}: attempt {attempt} of {ATTEMPTS}: the client opened a new connection before its "
                  "second request")
    raise AssertionError(f"{name}: in each of {ATTEMPTS} attempts the client opened a new connection before its second "
                         f"request. It does so when its connection is about {LIMIT - 2} s old: is this machine too busy?")


def attempt_partial_request(bench, tls, cut, pause, name):
    proxy = Proxy(bench, tls)
    env = {"UDA_CLIENT_TLS_MODE": "server", "UDA_CLIENT_TLS_CA_CERT": str(bench.root / "srv.pem")} if tls else \
          {"UDA_CLIENT_TLS_MODE": "off"}
    process = start_client(bench, proxy.port, f"idle-{bench.cells}-{cut}-{pause}", UDA_TIMEOUT=str(LIMIT), **env)
    try:
        first = request(process, proxy, name)
        assert first["error"] == 0, f"{name}: {first}"
        proxy.cut, proxy.pause = cut, pause
        if pause is not None:
            second = request(process, proxy, name)
            if proxy.reconnected:
                raise Reconnected
            assert second["error"] == 0, f"{name}: a pause of {pause} s: {second}\n{proxy.log()}"
            assert proxy.server.poll() is None, f"{name}: the server ended"
            print(f"ok: {name}: a client that paused for {pause} s was served")
            return
        process.stdin.write("get\n")
        process.stdin.flush()
        proxy.wait(lambda: proxy.stopped_at is not None, STEP, f"{name}: waiting for the second request")
        ended = proxy.wait(lambda: proxy.server.poll() is not None, LIMIT + MARGIN, None)
        elapsed = time.monotonic() - proxy.stopped_at
        assert ended, f"{name}: the server is still there after {elapsed:.1f} s\n{proxy.log()}"
        assert elapsed >= LIMIT - 0.2, f"{name}: ended after {elapsed:.2f} s\n{proxy.log()}"
        assert "Server Shutting Down" in logs(proxy.logdir), f"{name}: not the ordinary close path\n{proxy.log()}"
        print(f"ok: {name}: a client that stopped was disconnected after {elapsed:.1f} s")
    finally:
        process.kill()
        process.wait(STEP)
        proxy.close()


def integration(server, library, plugin, tls):
    if tls and shutil.which("openssl") is None:
        print("openssl is not available: skipping")
        return 77
    with tempfile.TemporaryDirectory(prefix="uda-idle-limit-") as temporary:
        bench = Bench(Path(temporary), server, library, plugin)
        if tls:
            make_certificate(bench.root)
        for mode in (False, True) if tls else (False,):
            for cut in (3, 20):     # less than the header of a TLS record, and the header with some of the contents
                partial_request(bench, mode, cut, None)
                partial_request(bench, mode, cut, LIMIT / 2)
    return 0


if __name__ == "__main__":
    sys.stdout.reconfigure(line_buffering=True)     # so that what was done is seen if the test is ended from outside
    sys.exit(integration(*sys.argv[1:4], tls="--tls" in sys.argv[4:]))
