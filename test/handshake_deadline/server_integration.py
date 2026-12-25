"""The handshake deadline (UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS): a peer has that long, from when the server starts, to
be sent the server block, whatever it does in the meantime.

Each cell gives one server process one connection, inetd style, with a short deadline:

  * a peer that sends nothing, one that stops part-way and one that sends a byte at a time are all dropped at the
    deadline, neither before it nor (much) after: on plain TCP in the client block, and on TLS both in the TLS handshake
    and in the client block that follows it;
  * the real client, slowed down but inside the deadline, is served, and its connection still works after it has been
    idle for longer than the deadline;
  * with --oidc, an identity provider that does not answer does not hold the server past the deadline;
  * with --stalled-lookup, nor does a name lookup that does not end: libcurl is told not to wait for it, and where that is
    not possible (--no-quick-exit: libcurl before 7.87) SIGALRM ends the server a little later;
  * a value that is not a whole number of seconds in range is reported in the log, and the default is used.

usage: server_integration.py <uda_server> <client library> <testplugin library> [--tls] [--oidc]
                             [--stalled-lookup=<preload library>] [--no-quick-exit]
--tls and --oidc say what the server was built with. Exit status 77 (skipped) when --tls is given but there is no
openssl command to make the test certificates.
"""
import base64
import ctypes
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time

SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)
VARIABLE = "UDA_SERVER_HANDSHAKE_TIMEOUT_SECONDS"
DEADLINE = int(2 * SCALE)       # for the peers that must be dropped
SLOW_DEADLINE = int(6 * SCALE)  # for the slow client, which must not be
MARGIN = 3 * SCALE              # how late the server may exit
BACKSTOP = 2                    # HANDSHAKE_BACKSTOP_SECONDS in source/server/handshake_deadline.h
BACKSTOP_EXIT = 128 + signal.SIGALRM


def client(library, port):
    """The client process: one request per line on stdin, one JSON result per line on stdout."""
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    for _ in sys.stdin:
        handle = uda.idamGetAPIWithHost(b"TESTPLUGIN::test1()", b"", b"127.0.0.1", int(port))
        error = uda.getIdamErrorCode(handle) if handle >= 0 else handle
        message = (uda.getIdamErrorMsg(handle) or b"").decode(errors="replace") if handle >= 0 else ""
        print(json.dumps({"handle": handle, "error": error, "message": message}), flush=True)


def make_certificate(root):
    (root / "san.cnf").write_text("[req]\ndistinguished_name=dn\nx509_extensions=ext\n[dn]\n[ext]\n"
                                  "subjectAltName=DNS:localhost,IP:127.0.0.1\nbasicConstraints=critical,CA:true\n")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "srv.key", "-out", "srv.pem",
                    "-days", "2", "-subj", "/CN=localhost", "-config", "san.cnf"], cwd=root, check=True,
                   capture_output=True)


class Bench:
    def __init__(self, root, server, library, plugin):
        self.root, self.server, self.library = root, server, library
        self.cells = 0
        (root / "plugins.conf").write_text(
            f"TESTPLUGIN,function,testplugin,{Path(plugin).name},*,1,1,1,Test,TESTPLUGIN::test1()\n")
        self.base = {k: v for k, v in os.environ.items() if not k.startswith("UDA_") and k != "LD_PRELOAD"}
        build_root = Path(server).resolve().parents[2]
        paths = sorted({str(p.parent) for p in build_root.rglob("*.so")} |
                       {str(p.parent) for p in build_root.rglob("*.dylib")})
        self.base["LD_LIBRARY_PATH"] = ":".join(
            paths + [p for p in os.environ.get("LD_LIBRARY_PATH", "").split(":") if p])
        self.server_env = dict(self.base, UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a", UDA_LANDLOCK="false",
                               UDA_PLUGIN_CONFIG=str(root / "plugins.conf"), UDA_PLUGIN_DIR=str(Path(plugin).parent))

    def mode_env(self, tls):
        if not tls:
            return {"UDA_SERVER_TLS_MODE": "off"}
        return {"UDA_SERVER_TLS_MODE": "server", "UDA_SERVER_TLS_CERT": str(self.root / "srv.pem"),
                "UDA_SERVER_TLS_KEY": str(self.root / "srv.key")}

    def start(self, connection, tls, **env):
        """Start a server on a connection; returns the process and its log directory"""
        logdir = self.root / f"server-{self.cells}"
        self.cells += 1
        logdir.mkdir()
        with open(logdir / "stderr", "w") as stderr:
            process = subprocess.Popen(
                [self.server], stdin=connection, stdout=subprocess.DEVNULL, stderr=stderr,
                env=dict(self.server_env, UDA_LOG=str(logdir) + "/", **self.mode_env(tls), **env))
        connection.close()
        return process, logdir


def connected_pair():
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        peer = socket.create_connection(listener.getsockname())
        return peer, listener.accept()[0]


def logs(logdir):
    return "\n".join(p.read_text(errors="replace") for p in sorted(logdir.iterdir()))


def refusals(logdir):
    path = logdir / "refused_requests.log"
    return [json.loads(line) for line in path.read_text().splitlines()] if path.exists() else []


class TlsPeer:
    """A TLS client whose encrypted bytes the test sends itself, so that it can stop or dawdle anywhere in them"""

    def __init__(self, peer):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE
        self.peer, self.incoming, self.outgoing = peer, ssl.MemoryBIO(), ssl.MemoryBIO()
        self.tls = context.wrap_bio(self.incoming, self.outgoing)

    def step(self):
        """Advance the handshake; returns the bytes to send, and whether the handshake is complete"""
        try:
            self.tls.do_handshake()
            return self.outgoing.read(), True
        except ssl.SSLWantReadError:
            return self.outgoing.read(), False

    def handshake(self):
        done = False
        while not done:
            data, done = self.step()
            self.peer.sendall(data)
            if not done:
                self.incoming.write(self.peer.recv(65536))

    def encrypt(self, data):
        self.tls.write(data)
        return self.outgoing.read()


# What a peer sends. Each takes the connected socket and returns what it sends at once, and the pieces it then sends
# one by one, slowly.

CLIENT_BLOCK_START = (0x80000000 | 400).to_bytes(4, "big")  # an XDR record mark: the last fragment, 400 bytes long


def one_by_one(data):
    return [data[i:i + 1] for i in range(len(data))]


def silent(_peer):
    return b"", []


def block_stall(_peer):
    return CLIENT_BLOCK_START + bytes(40), []


def block_drip(_peer):
    return b"", one_by_one(CLIENT_BLOCK_START + bytes(400))


def hello_stall(peer):
    hello, _ = TlsPeer(peer).step()
    return hello[:len(hello) // 2], []


def hello_drip(peer):
    return b"", one_by_one(TlsPeer(peer).step()[0])


def hello_only(peer):
    return TlsPeer(peer).step()[0], []


def tls_then_silent(peer):
    TlsPeer(peer).handshake()
    return b"", []


def tls_block_stall(peer):
    tls = TlsPeer(peer)
    tls.handshake()
    record = tls.encrypt(CLIENT_BLOCK_START + bytes(400))
    return record[:len(record) // 2], []     # half a TLS record: the server has bytes but nothing to decrypt


def tls_block_drip(peer):
    tls = TlsPeer(peer)
    tls.handshake()
    return b"", one_by_one(tls.encrypt(CLIENT_BLOCK_START + bytes(400)))


def tls_block_drip_records(peer):
    tls = TlsPeer(peer)
    tls.handshake()
    return b"", [tls.encrypt(byte) for byte in one_by_one(CLIENT_BLOCK_START + bytes(400))]     # every read succeeds


def dropped(bench, behaviour, tls, stage):
    """The server must exit at the deadline, say why, and record the refusal"""
    name = f"{'tls' if tls else 'plain'} {behaviour.__name__}"
    peer, connection = connected_pair()
    begun = time.monotonic()
    process, logdir = bench.start(connection, tls, **{VARIABLE: str(DEADLINE)})
    try:
        at_once, slowly = behaviour(peer)
        peer.sendall(at_once)
        sent = 0
        while process.poll() is None and time.monotonic() - begun < DEADLINE + MARGIN:
            if sent < len(slowly):
                try:
                    peer.sendall(slowly[sent])
                    sent += 1
                except OSError:
                    pass        # the server has closed the connection and is exiting
            time.sleep(0.05 * SCALE)
        elapsed = time.monotonic() - begun
        assert process.poll() is not None, f"{name}: the server still holds the connection after {elapsed:.1f} s"
        assert elapsed >= DEADLINE, f"{name}: dropped after {elapsed:.2f} s, before the {DEADLINE} s deadline"
        assert not slowly or 10 < sent < len(slowly), f"{name}: sent {sent} of {len(slowly)} pieces: not a slow drip"
    finally:
        peer.close()
        if process.poll() is None:
            process.kill()
            process.wait()
    check_timeout_reported(name, logdir, stage)
    print(f"ok: {name}: dropped after {elapsed:.1f} s")


def check_timeout_reported(name, logdir, stage):
    text = logs(logdir)
    assert f"handshake not completed within {DEADLINE} s" in text, f"{name}: no timeout in the log:\n{text[-3000:]}"
    if OPTIONS & {"--tls", "--oidc"}:       # the refusal log is compiled in only with TLS or OIDC
        records = refusals(logdir)
        assert [(r["reason_code"], r["stage"]) for r in records] == [("HANDSHAKE_TIMEOUT", stage)], \
            f"{name}: {records}"


class SlowProxy:
    """Accepts the client's connections and starts a server for each, passing the client's first bytes on slowly"""

    def __init__(self, bench, tls, deadline):
        self.bench, self.tls, self.deadline = bench, tls, deadline
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(5)
        self.port = self.listener.getsockname()[1]
        self.servers = []
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                outer = self.listener.accept()[0]
            except OSError:
                return
            inner, connection = connected_pair()
            self.servers.append(self.bench.start(connection, self.tls, **{VARIABLE: str(self.deadline)}))
            started = time.monotonic()
            threading.Thread(target=self.forward, args=(outer, inner, started), daemon=True).start()
            threading.Thread(target=self.forward, args=(inner, outer, None), daemon=True).start()

    def forward(self, source, target, slow_since):
        try:
            if slow_since is not None:
                time.sleep(1 * SCALE)
            while True:
                data = source.recv(65536)
                if not data:
                    break
                while slow_since is not None and data and time.monotonic() - slow_since < self.deadline / 2:
                    target.sendall(data[:64])
                    data = data[64:]
                    time.sleep(0.02)
                target.sendall(data)
        except OSError:
            pass
        for end in (source, target):
            try:
                end.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass


def start_client(bench, port, name, **env):
    logdir = bench.root / f"client-{name}"
    logdir.mkdir()
    return subprocess.Popen([sys.executable, __file__, "--client", bench.library, str(port)],
                            env=dict(bench.base, UDA_LOG=str(logdir) + "/", UDA_LOG_LEVEL="DEBUG", **env),
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)


def request(process):
    process.stdin.write("get\n")
    process.stdin.flush()
    return json.loads(process.stdout.readline())


def slow_client(bench, tls):
    name = "tls" if tls else "plain"
    proxy = SlowProxy(bench, tls, SLOW_DEADLINE)
    env = {"UDA_CLIENT_TLS_MODE": "server", "UDA_CLIENT_TLS_CA_CERT": str(bench.root / "srv.pem")} if tls else \
          {"UDA_CLIENT_TLS_MODE": "off"}
    process = start_client(bench, proxy.port, name, **env)
    try:
        begun = time.monotonic()
        first = request(process)
        assert first["error"] == 0, f"{name}: the slow client was not served: {first}\n{logs(proxy.servers[0][1])[-3000:]}"
        assert time.monotonic() - begun >= 1 * SCALE, f"{name}: the client was not slowed down"
        time.sleep(SLOW_DEADLINE + 1)
        second = request(process)
        assert second["error"] == 0, f"{name}: the idle session did not survive the deadline: {second}"
        assert len(proxy.servers) == 1, f"{name}: {len(proxy.servers)} connections: the session did not survive"
        assert not refusals(proxy.servers[0][1]), refusals(proxy.servers[0][1])
    finally:
        process.stdin.close()
        try:
            process.wait(timeout=20 * SCALE)
        except subprocess.TimeoutExpired:
            process.kill()
        proxy.listener.close()
        for server, _ in proxy.servers:
            try:
                server.wait(timeout=10 * SCALE)
            except subprocess.TimeoutExpired:
                server.kill()
    print(f"ok: {name}: slow client served, and again after {SLOW_DEADLINE + 1} s idle")


def server_with_token(bench, issuer, **env):
    """Start a server that needs a token, give it a client that has one, and wait for the server to end. Returns how long
    it took, its exit status and its log directory."""
    def part(value):
        return base64.urlsafe_b64encode(json.dumps(value).encode()).rstrip(b"=").decode()

    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(5)
        token = ".".join([part({"alg": "RS256", "typ": "JWT", "kid": "k"}),
                          part({"iss": issuer, "aud": "uda", "sub": "a", "exp": int(time.time()) + 600}), "c2ln"])
        process = start_client(bench, listener.getsockname()[1], f"oidc-{bench.cells}", UDA_CLIENT_TLS_MODE="off",
                               UDA_AUTH_TOKEN=token, UDA_ALLOW_TOKEN_WITHOUT_TLS="1")
        server = None
        try:
            process.stdin.write("get\n")
            process.stdin.flush()
            connection = listener.accept()[0]
            begun = time.monotonic()
            server, logdir = bench.start(
                connection, False, UDA_SERVER_AUTHENTICATION="OIDC", UDA_SERVER_OIDC_ISSUER=issuer,
                UDA_SERVER_OIDC_AUDIENCE="uda", UDA_SERVER_OIDC_ALLOW_HTTP="1", UDA_ALLOW_TOKEN_WITHOUT_TLS="1",
                NO_PROXY="*", no_proxy="*", **{VARIABLE: str(DEADLINE)}, **env)
            server.wait(timeout=20 * SCALE)
            return time.monotonic() - begun, server.returncode, logdir
        finally:
            process.kill()
            process.wait()
            if server is not None and server.poll() is None:
                server.kill()
                server.wait()


def silent_identity_provider(bench):
    """The provider accepts the connection and never answers. Its own timeout is 5 s; the deadline comes first."""
    with socket.socket() as provider:
        provider.bind(("127.0.0.1", 0))
        provider.listen(5)
        elapsed, _, logdir = server_with_token(bench, f"http://127.0.0.1:{provider.getsockname()[1]}")
    assert DEADLINE <= elapsed < DEADLINE + 2 * SCALE, f"oidc: ended after {elapsed:.2f} s"
    check_timeout_reported("oidc", logdir, "oidc_auth")
    print(f"ok: silent identity provider: dropped after {elapsed:.1f} s")


PRELOAD = "DYLD_INSERT_LIBRARIES" if sys.platform == "darwin" else "LD_PRELOAD"


def preload_not_inherited(library, program):
    """What the server starts must not load the library (see stalled_lookup.c)."""
    done = subprocess.run([program], env={**os.environ, PRELOAD: library}, capture_output=True, text=True, timeout=20 * SCALE)
    assert done.returncode == 0, f"exit status {done.returncode}: {done.stderr}"
    print("ok: programs started by the server do not inherit the preloaded library")


def stalled_lookup(bench, library, wait):
    """The provider's name takes far longer than the deadline to look up. `wait`: libcurl waits for the lookup to end."""
    name = "stalled lookup, " + ("backstop only" if wait else "libcurl as it is")
    env = {PRELOAD: library,
           "STALLED_LOOKUP_HOST": "stalled.invalid", "STALLED_LOOKUP_SECONDS": str(int(12 * SCALE))}
    if wait:
        env["STALLED_LOOKUP_WAIT"] = "1"
    elapsed, status, logdir = server_with_token(bench, "http://stalled.invalid", **env)
    assert elapsed >= DEADLINE, f"{name}: ended after {elapsed:.2f} s: was the lookup stalled?\n{logs(logdir)[-3000:]}"
    ended_by_backstop = status == BACKSTOP_EXIT
    if wait:
        assert ended_by_backstop, f"{name}: exit status {status} after {elapsed:.1f} s"
    elif "--no-quick-exit" not in OPTIONS:
        assert not ended_by_backstop, f"{name}: ended by the backstop after {elapsed:.1f} s"
    if ended_by_backstop:
        assert DEADLINE + BACKSTOP - 0.1 <= elapsed < DEADLINE + BACKSTOP + 2 * SCALE, f"{name}: {elapsed:.2f} s"
        text = (logdir / "stderr").read_text()
        assert f"handshake not completed within {DEADLINE} s" in text, f"{name}: standard error: {text}"
    else:
        assert elapsed < DEADLINE + 2 * SCALE, f"{name}: ended after {elapsed:.2f} s"
        check_timeout_reported(name, logdir, "oidc_auth")
    print(f"ok: {name}: ended {'by the backstop ' if ended_by_backstop else ''}after {elapsed:.1f} s")


def invalid_setting(bench):
    for value in ("banana", "0", "-5", "30s", "99999"):
        peer, connection = connected_pair()
        process, logdir = bench.start(connection, False, **{VARIABLE: value})
        peer.close()
        try:
            process.wait(timeout=20 * SCALE)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
        text = logs(logdir)
        assert f"{VARIABLE}={value} is not " in text and "using 30" in text, f"{value}: {text[-2000:]}"
    print("ok: invalid settings are reported and the default used")


def integration(server, library, plugin):
    if "--tls" in OPTIONS and shutil.which("openssl") is None:
        print("openssl is not available: skipping")
        return 77
    with tempfile.TemporaryDirectory(prefix="uda-handshake-deadline-") as temporary:
        bench = Bench(Path(temporary), server, library, plugin)
        invalid_setting(bench)
        for behaviour in (silent, block_stall, block_drip):
            dropped(bench, behaviour, False, "client_block")
        slow_client(bench, False)
        if "--tls" in OPTIONS:
            make_certificate(bench.root)
            for behaviour in (silent, hello_stall, hello_drip, hello_only):
                dropped(bench, behaviour, True, "tls_handshake")
            for behaviour in (tls_then_silent, tls_block_stall, tls_block_drip, tls_block_drip_records):
                dropped(bench, behaviour, True, "client_block")
            slow_client(bench, True)
        if "--oidc" in OPTIONS:
            silent_identity_provider(bench)
            files = dict(option.split("=", 1) for option in OPTIONS if "=" in option)
            if "--stalled-lookup" in files:
                preload_not_inherited(files["--stalled-lookup"], files["--preload-child"])
                for wait in (False, True):
                    stalled_lookup(bench, files["--stalled-lookup"], wait)
    return 0


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        OPTIONS = set(sys.argv[4:])
        sys.exit(integration(*sys.argv[1:4]))
