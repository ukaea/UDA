"""The bearer token crosses the network once per connection, in the handshake, and a reconnect re-attaches it.

A mock issuer on a loopback port serves discovery and a JWKS and the test signs its own RS256 tokens. The server runs
once per connection (inetd style, as test/server_cache/two_sessions.py), with OIDC authentication on. One client
process makes requests as the test tells it to. Checked, from the logs and from the connections accepted:

  * three requests on one connection: one connection, one "attached authentication block" in the client log, one
    "session authenticated" in the server log, and every request served;
  * the server process is killed between requests: the next request fails, the one after it opens a second connection
    with a new handshake that carries the token again and succeeds.

usage: handshake_token.py <uda_server> <client library> <testplugin library>
"""
import ctypes
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "server_cache"))
from two_sessions import Issuer, free_port  # noqa: E402

SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)
REQUEST = "TESTPLUGIN::test1()"


def client(library, port):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    uda.getIdamServerErrorStackSize.restype = ctypes.c_int
    uda.getIdamServerErrorStackRecordMsg.argtypes = [ctypes.c_int]
    uda.getIdamServerErrorStackRecordMsg.restype = ctypes.c_char_p
    for line in sys.stdin:
        if line.strip() != "get":
            break
        handle = uda.idamGetAPIWithHost(REQUEST.encode(), b"", b"127.0.0.1", int(port))
        error = uda.getIdamErrorCode(handle) if handle >= 0 else handle
        # what the server told the client: the server error stack, as uda_connect_check prints it
        message = " | ".join((uda.getIdamServerErrorStackRecordMsg(i) or b"").decode(errors="replace")
                             for i in range(uda.getIdamServerErrorStackSize()))
        print(json.dumps({"handle": handle, "error": error, "message": message}), flush=True)


class Rig:
    def __init__(self, root, server, library, plugin, lifetime=600, skew="60", auth=True, token=None,
                 idp_tls=None, extra_server_env=None, auth_toml=None):
        self.root, self.server, self.library = root, server, library
        self.issuer = Issuer(root, tls=idp_tls)
        (root / "plugins.conf").write_text(
            f"TESTPLUGIN,function,testplugin,{Path(plugin).name},*,1,1,1,Test,TESTPLUGIN::test1()\n")
        base = {k: v for k, v in os.environ.items() if not k.startswith("UDA_") and k != "LD_PRELOAD"}
        build_root = Path(server).resolve().parents[2]
        paths = sorted({str(p.parent) for p in build_root.rglob("*.so")} |
                       {str(p.parent) for p in build_root.rglob("*.dylib")})
        base["LD_LIBRARY_PATH"] = ":".join(paths + [p for p in os.environ.get("LD_LIBRARY_PATH", "").split(":") if p])
        self.base = base
        self.server_env = dict(
            base, UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a", UDA_PLUGIN_CONFIG=str(root / "plugins.conf"),
            UDA_PLUGIN_DIR=str(Path(plugin).parent), UDA_LANDLOCK="false", UDA_SERVER_TLS_MODE="off",
            UDA_SERVER_OIDC_ISSUER=self.issuer.url,
            UDA_SERVER_OIDC_AUDIENCE="uda", UDA_SERVER_OIDC_ALLOW_HTTP="1", UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS=skew, UDA_ALLOW_TOKEN_WITHOUT_TLS="1")
        if idp_tls:
            del self.server_env["UDA_SERVER_OIDC_ALLOW_HTTP"]  # the identity provider is HTTPS: no plain-HTTP override
        if auth:
            self.server_env["UDA_SERVER_AUTHENTICATION"] = "OIDC"
        self.server_env.update(extra_server_env or {})
        if auth_toml is not None:
            # Providers from the file: the per-provider variables are a conflict with it
            for name in ("UDA_SERVER_OIDC_ISSUER", "UDA_SERVER_OIDC_AUDIENCE", "UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS"):
                self.server_env.pop(name, None)
            (root / "auth.toml").write_text(auth_toml(self.issuer.url))
            self.server_env["UDA_SERVER_AUTH_CONFIG"] = str(root / "auth.toml")
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(5)
        self.port = self.listener.getsockname()[1]
        self.servers = []
        threading.Thread(target=self.accept_loop, daemon=True).start()
        client_dir = root / "client"
        client_dir.mkdir()
        client_env = dict(base, UDA_LOG=str(client_dir) + "/", UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a",
                          UDA_CLIENT_TLS_MODE="off", UDA_ALLOW_TOKEN_WITHOUT_TLS="1",
                          UDA_AUTH_TOKEN=self.issuer.token(["g1"], lifetime) if token is None else token)
        if token == "":
            del client_env["UDA_ALLOW_TOKEN_WITHOUT_TLS"]  # an empty token is no token: nothing to refuse
        self.client_dir = client_dir
        self.client = subprocess.Popen([sys.executable, __file__, "--client", library, str(self.port)],
                                       env=client_env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def accept_loop(self):
        while True:
            try:
                connection = self.listener.accept()[0]
            except OSError:
                return
            logdir = self.root / f"server-{len(self.servers)}"
            logdir.mkdir()
            env = dict(self.server_env, UDA_LOG=str(logdir) + "/")
            self.servers.append(subprocess.Popen([self.server], env=env, stdin=connection,
                                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
            connection.close()

    def get(self):
        self.client.stdin.write("get\n")
        self.client.stdin.flush()
        return json.loads(self.client.stdout.readline())

    def kill_server(self):
        self.servers[-1].kill()
        self.servers[-1].wait()

    def client_log(self):
        return "".join(p.read_text(errors="replace") for p in sorted(self.client_dir.glob("*")) if p.is_file())

    def server_log(self, index):
        """The server's auth.log (the debug log repeats some of its lines)"""
        d = self.root / f"server-{index}"
        return "".join(p.read_text(errors="replace") for p in sorted(d.glob("auth.log")) if p.is_file())

    def close(self):
        try:
            self.client.stdin.close()
            self.client.wait(timeout=20 * SCALE)
        except Exception:
            self.client.kill()
        self.listener.close()
        for s in self.servers:
            if s.poll() is None:
                s.kill()
        self.issuer.close()


ATTACHED = "attached authentication block"
AUTHENTICATED = "session authenticated"


def integration(server, library, plugin):
    with tempfile.TemporaryDirectory(prefix="uda-handshake-token-") as temporary:
        rig = Rig(Path(temporary), server, library, plugin)
        try:
            for i in range(3):
                result = rig.get()
                assert result["error"] == 0, f"request {i} on the first connection: {result}"
            assert len(rig.servers) == 1, f"three requests opened {len(rig.servers)} connections"
            attached = rig.client_log().count(ATTACHED)
            assert attached == 1, f"the token was attached {attached} times for 3 requests on one connection"
            assert rig.server_log(0).count(AUTHENTICATED) == 1, \
                "expected one authenticated session; auth lines:\n" + "\n".join(l for l in rig.server_log(0).splitlines() if "Auth:" in l)

            rig.kill_server()
            assert rig.get()["error"] != 0, "the request after the server died should fail"
            result = rig.get()
            assert result["error"] == 0, f"the request after that should reconnect and succeed: {result}"
            assert len(rig.servers) == 2, f"expected a second connection, saw {len(rig.servers)}"
            attached = rig.client_log().count(ATTACHED)
            assert attached == 2, f"the token should be attached once per connection (2), saw {attached}"
            assert rig.server_log(1).count(AUTHENTICATED) == 1, "the second connection did not authenticate"
            result = rig.get()
            assert result["error"] == 0 and rig.client_log().count(ATTACHED) == 2
        finally:
            rig.close()

    # The token expires: the server answers the next request with 706 and closes, and the client must not write the
    # request after that to the dead socket. It opens a new connection (which the expired token cannot get past).
    with tempfile.TemporaryDirectory(prefix="uda-handshake-token-") as temporary:
        rig = Rig(Path(temporary), server, library, plugin, lifetime=3, skew="0")
        try:
            assert rig.get()["error"] == 0, "the token is valid at the start"
            time.sleep(4)
            expired = rig.get()
            assert abs(expired["error"]) == 706, f"expected 706 (token expired), got {expired}"
            again = rig.get()
            assert len(rig.servers) == 2, \
                f"after the expiry reply the client should reconnect; connections: {len(rig.servers)}, reply {again}"
        finally:
            rig.close()

    # An empty UDA_AUTH_TOKEN counts as unset: no token is attached, and on a plain connection it is not refused
    with tempfile.TemporaryDirectory(prefix="uda-handshake-token-") as temporary:
        rig = Rig(Path(temporary), server, library, plugin, auth=False, token="")
        try:
            result = rig.get()
            assert result["error"] == 0, f"an empty token should be ignored: {result}"
            assert rig.client_log().count(ATTACHED) == 0, "an empty token was attached"
        finally:
            rig.close()
    print("ok")
    return 0


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        sys.exit(integration(*sys.argv[1:4]))
