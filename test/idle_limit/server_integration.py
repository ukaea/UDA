"""The idle limit the client asks for (UDA_TIMEOUT), when the client stops part of the way through a request, with the real
client and server on plain connections and (with --tls) on TLS, where that is part of the way through a record.

  * a client that stops there is disconnected at its limit, like one that sends nothing;
  * one that only pauses there, for less than the limit, is served.

usage: server_integration.py <uda_server> <client library> <testplugin library> [--tls]
Exit status 77 (skipped) when --tls is given but there is no openssl command to make the test certificates.
"""
from pathlib import Path
import shutil
import socket
import sys
import tempfile
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "handshake_deadline"))
from server_integration import (SCALE, Bench, connected_pair, logs, make_certificate, request,  # noqa: E402
                                start_client)

LIMIT = int(4 * SCALE)      # the client reconnects by itself 2 s before it, so the second request must come at once
MARGIN = 2 * SCALE


class Proxy:
    """Joins one client to one server. Once `cut` is set, only that many bytes of the next request are passed on, and the
    rest after `pause` seconds (None: never)"""

    def __init__(self, bench, tls):
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(1)
        self.port = self.listener.getsockname()[1]
        self.cut = self.pause = self.stopped_at = self.server = None
        self.sockets = []
        threading.Thread(target=self.serve, args=(bench, tls), daemon=True).start()

    def serve(self, bench, tls):
        try:
            outer = self.listener.accept()[0]
        except OSError:
            return
        inner, connection = connected_pair()
        self.sockets = [outer, inner]
        self.server, self.logdir = bench.start(connection, tls)
        threading.Thread(target=self.forward, args=(outer, inner, True), daemon=True).start()
        threading.Thread(target=self.forward, args=(inner, outer, False), daemon=True).start()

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

    def close(self):
        self.listener.close()
        for s in self.sockets:
            s.close()
        if self.server is not None:
            if self.server.poll() is None:
                self.server.kill()
            self.server.wait()


def partial_request(bench, tls, cut, pause):
    name = f"{'tls' if tls else 'plain'}, {cut} bytes"
    proxy = Proxy(bench, tls)
    env = {"UDA_CLIENT_TLS_MODE": "server", "UDA_CLIENT_TLS_CA_CERT": str(bench.root / "srv.pem")} if tls else \
          {"UDA_CLIENT_TLS_MODE": "off"}
    process = start_client(bench, proxy.port, f"idle-{bench.cells}-{cut}-{pause}", UDA_TIMEOUT=str(LIMIT), **env)
    try:
        first = request(process)
        assert first["error"] == 0, f"{name}: {first}"
        proxy.cut, proxy.pause = cut, pause
        if pause is not None:
            second = request(process)
            assert second["error"] == 0, f"{name}: a pause of {pause} s: {second}\n{logs(proxy.logdir)[-3000:]}"
            assert proxy.server.poll() is None, f"{name}: the server ended"
            print(f"ok: {name}: a client that paused for {pause} s was served")
            return
        process.stdin.write("get\n")
        process.stdin.flush()
        while proxy.stopped_at is None:
            time.sleep(0.01)
        while proxy.server.poll() is None and time.monotonic() - proxy.stopped_at < LIMIT + MARGIN:
            time.sleep(0.01)
        elapsed = time.monotonic() - proxy.stopped_at
        assert proxy.server.poll() is not None, f"{name}: the server is still there after {elapsed:.1f} s"
        assert elapsed >= LIMIT - 0.2, f"{name}: ended after {elapsed:.2f} s\n{logs(proxy.logdir)[-3000:]}"
        assert "Server Shutting Down" in logs(proxy.logdir), f"{name}: not the ordinary close path"
        print(f"ok: {name}: a client that stopped was disconnected after {elapsed:.1f} s")
    finally:
        process.kill()
        process.wait()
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
    sys.exit(integration(*sys.argv[1:4], tls="--tls" in sys.argv[4:]))
