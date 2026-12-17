"""Authentication end to end over TLS, with none of the plaintext overrides.

One path, joined up: a bearer token sent by the client over a server-only TLS connection, verified by the server
against an HTTPS identity provider (a mock issuer with a private test CA, discovery and JWKS), and its claims read by a
plugin. Neither UDA_ALLOW_TOKEN_WITHOUT_TLS nor UDA_SERVER_OIDC_ALLOW_HTTP is set anywhere.

The plugin is TESTPLUGIN::authorise(), which posts the verified claims to a policy decision point. A mock decision
point on a loopback port records what it was sent, so "the plugin saw these claims" is a fact read off the wire, not
an inference from a successful reply.

Cells (each is one client connection to a server started for it, inetd style):

  * RS256, ES256, ES384 and ES512 tokens are accepted over TLS (the server's auth.log records the handshake), and the
    decision point receives the seven claims named in the cell (iss aud sub email groups realm_access exp) as signed;
  * a claim policy (UDA_SERVER_OIDC_REQUIRED_CLAIMS) that the token meets is accepted, one it does not meet is refused
    with 705 and the plugin never runs;
  * three requests on one TLS connection: one connection, the token attached once, the plugin ran three times;
  * refused, and the plugin never runs: a bad signature (right kid, wrong key), an expired token, a wrong issuer, a
    wrong audience, an unknown kid, no token at all;
  * the overrides really are not needed and really are not implied: a plain-TCP client holding a token is refused
    by the client with 710 (the client may open the TCP connection, which TLS setup follows; it never sends the token,
    and no server log records one); a plain-HTTP issuer is refused by the server.

Not exercised: UDA_LANDLOCK=false here, so the Linux default of a Landlock sandbox plus a CA bundle that must be on the
read-only list (authentication.md) is not covered.

Logs are read only after the client has been closed and every server process has exited (Rig.quiesce), so a log or the
server list is never read while a server is still starting or writing.

The environment is scrubbed for every process the rig starts (UDA_*, proxies, SSL_CERT_*, HOME), so the caller's
settings cannot turn a pass into a failure or the reverse.

usage: e2e_tls.py <uda_server> <client library> <testplugin library>
"""
import base64
import ctypes
import http.server
import json
import os
from pathlib import Path
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time

SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)
REQUEST = "TESTPLUGIN::authorise()"
AUDIENCE = "uda"
RIGS = []  # every rig made, newest last, so that a failure can print the logs of the cell that failed
SCRUBBED = {"http_proxy", "https_proxy", "all_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "no_proxy", "NO_PROXY",
            "SSL_CERT_FILE", "SSL_CERT_DIR", "CURL_CA_BUNDLE", "REQUESTS_CA_BUNDLE", "HOME", "XDG_CONFIG_HOME"}
EC = {"ES256": ("prime256v1", "P-256", "sha256", 32),
      "ES384": ("secp384r1", "P-384", "sha384", 48),
      "ES512": ("secp521r1", "P-521", "sha512", 66)}


def b64(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def openssl(*args, cwd=None, data=None):
    return subprocess.run(["openssl", *args], cwd=cwd, input=data, check=True, capture_output=True).stdout


def der_signature_to_jws(der, size):
    """An ECDSA signature as DER SEQUENCE { INTEGER r, INTEGER s } to the fixed-width r||s that a JWS carries."""
    assert der[0] == 0x30
    pos = 2 if der[1] < 0x80 else 2 + (der[1] & 0x7F)
    parts = []
    for _ in range(2):
        assert der[pos] == 0x02
        length = der[pos + 1]
        value = der[pos + 2:pos + 2 + length]
        pos += 2 + length
        parts.append(int.from_bytes(value, "big").to_bytes(size, "big"))
    return b"".join(parts)


class Keys:
    """The issuer's signing keys: one RSA key, and one EC key per ES algorithm, plus a rogue RSA key that is never
    published (a token signed with it must not verify under the kid of a published key)."""

    def __init__(self, root):
        self.root = root
        openssl("genrsa", "-out", str(root / "rs256.key"), "2048")
        openssl("genrsa", "-out", str(root / "rogue.key"), "2048")
        modulus = openssl("rsa", "-in", str(root / "rs256.key"), "-noout", "-modulus").decode().strip().split("=")[1]
        self.jwks = [{"kty": "RSA", "kid": "k-RS256", "use": "sig", "alg": "RS256",
                      "n": b64(bytes.fromhex(modulus)), "e": "AQAB"}]
        for alg, (curve, crv, _, size) in EC.items():
            key = root / f"{alg}.key"
            openssl("ecparam", "-name", curve, "-genkey", "-noout", "-out", str(key))
            spki = openssl("ec", "-in", str(key), "-pubout", "-outform", "DER")
            point = spki[-(1 + 2 * size):]
            assert point[0] == 0x04, f"{alg}: expected an uncompressed point"
            self.jwks.append({"kty": "EC", "crv": crv, "kid": f"k-{alg}", "use": "sig", "alg": alg,
                              "x": b64(point[1:1 + size]), "y": b64(point[1 + size:])})

    def sign(self, alg, kid, claims, rogue=False):
        header = b64(json.dumps({"alg": alg, "typ": "JWT", "kid": kid}).encode())
        payload = b64(json.dumps(claims).encode())
        signing_input = f"{header}.{payload}".encode()
        if alg == "RS256":
            key = self.root / ("rogue.key" if rogue else "rs256.key")
            signature = openssl("dgst", "-sha256", "-sign", str(key), data=signing_input)
        else:
            _, _, digest, size = EC[alg]
            if rogue:  # a fresh EC key of the same curve that the issuer never published
                key = self.root / f"rogue-{alg}.key"
                if not key.exists():
                    openssl("ecparam", "-name", EC[alg][0], "-genkey", "-noout", "-out", str(key))
            else:
                key = self.root / f"{alg}.key"
            signature = der_signature_to_jws(openssl("dgst", f"-{digest}", "-sign", str(key), data=signing_input), size)
        return f"{header}.{payload}.{b64(signature)}"


class Issuer:
    """A mock OpenID provider on https://localhost:<port> with a certificate signed by the test CA."""

    def __init__(self, root, keys, cert, key, scheme="https"):
        self.keys = keys
        documents = {}

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(handler):
                body = json.dumps(documents.get(handler.path, {})).encode()
                handler.send_response(200 if handler.path in documents else 404)
                handler.send_header("Content-Type", "application/json")
                handler.send_header("Content-Length", str(len(body)))
                handler.end_headers()
                handler.wfile.write(body)

            def log_message(handler, *args):
                pass

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)  # port 0: no probe-then-rebind race
        self.port = self.httpd.server_address[1]
        self.url = f"{scheme}://localhost:{self.port}"
        documents.update({"/.well-known/openid-configuration": {"issuer": self.url, "jwks_uri": self.url + "/jwks"},
                          "/jwks": {"keys": keys.jwks}})
        if scheme == "https":
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(cert, key)
            self.httpd.socket = context.wrap_socket(self.httpd.socket, server_side=True)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def claims(self, **override):
        now = int(time.time())
        claims = {"iss": self.url, "aud": AUDIENCE, "sub": "alice", "email": "alice@example.org",
                  "groups": ["fusion", "ops"], "realm_access": {"roles": ["reader"]}, "iat": now, "exp": now + 600}
        claims.update(override)
        return claims

    def close(self):
        self.httpd.shutdown()


class DecisionPoint:
    """A mock policy decision point: records every request body, always permits."""

    def __init__(self):
        self.requests = []
        outer = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_POST(handler):
                length = int(handler.headers.get("Content-Length", 0))
                outer.requests.append(json.loads(handler.rfile.read(length)))
                body = b'{"decision": true}'
                handler.send_response(200)
                handler.send_header("Content-Type", "application/json")
                handler.send_header("Content-Length", str(len(body)))
                handler.end_headers()
                handler.wfile.write(body)

            def log_message(handler, *args):
                pass

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.httpd.server_address[1]
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def close(self):
        self.httpd.shutdown()


def client(library, port):
    """The client process: one request per line on stdin, one JSON result per line on stdout."""
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    uda.getIdamData.argtypes = [ctypes.c_int]
    uda.getIdamData.restype = ctypes.c_char_p
    uda.getIdamServerErrorStackSize.restype = ctypes.c_int
    uda.getIdamServerErrorStackRecordMsg.argtypes = [ctypes.c_int]
    uda.getIdamServerErrorStackRecordMsg.restype = ctypes.c_char_p
    for line in sys.stdin:
        if line.strip() != "get":
            break
        handle = uda.idamGetAPIWithHost(REQUEST.encode(), b"", b"localhost", int(port))
        error = uda.getIdamErrorCode(handle) if handle >= 0 else handle
        message = " | ".join((uda.getIdamServerErrorStackRecordMsg(i) or b"").decode(errors="replace")
                             for i in range(uda.getIdamServerErrorStackSize()))
        data = ""
        if handle >= 0 and error == 0:
            data = (uda.getIdamData(handle) or b"").decode(errors="replace")
        print(json.dumps({"handle": handle, "error": error, "message": message, "data": data}), flush=True)


class Rig:
    """TLS server per connection + client process, an HTTPS issuer and a decision point."""

    def __init__(self, root, certs, keys, server, library, plugin, make_token, client_tls="server",
                 issuer_scheme="https", ca_bundle=True, extra_env=None):
        self.root, self.server = root, server
        ca, srv_cert, srv_key, idp_cert, idp_key = certs
        self.issuer = Issuer(root, keys, idp_cert, idp_key, scheme=issuer_scheme)
        self.pdp = DecisionPoint()
        (root / "plugins.conf").write_text(
            f"TESTPLUGIN,function,testplugin,{Path(plugin).name},*,2,1,1,Test,TESTPLUGIN::authorise()\n")
        RIGS.append(self)
        (root / "home").mkdir()  # an empty HOME: no ~/.uda/hosts.cfg of the caller's can alias localhost
        base = {k: v for k, v in os.environ.items()
                if not k.startswith("UDA_") and k != "LD_PRELOAD" and k not in SCRUBBED}
        base.update(HOME=str(root / "home"), NO_PROXY="localhost,127.0.0.1", no_proxy="localhost,127.0.0.1")
        build_root = Path(server).resolve().parents[2]
        paths = sorted({str(p.parent) for p in build_root.rglob("*.so")} |
                       {str(p.parent) for p in build_root.rglob("*.dylib")})
        base["LD_LIBRARY_PATH"] = ":".join(paths + [p for p in os.environ.get("LD_LIBRARY_PATH", "").split(":") if p])
        # Interface version 2 is what carries the claims to the plugin; at 1 the plugin sees none (udaPlugin.h).
        self.server_env = dict(
            base, UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a", UDA_PLUGIN_CONFIG=str(root / "plugins.conf"),
            UDA_PLUGIN_DIR=str(Path(plugin).parent), UDA_LANDLOCK="false",
            UDA_SERVER_TLS_MODE="server", UDA_SERVER_TLS_CERT=srv_cert, UDA_SERVER_TLS_KEY=srv_key,
            UDA_SERVER_AUTHENTICATION="OIDC", UDA_SERVER_OIDC_ISSUER=self.issuer.url, UDA_SERVER_OIDC_AUDIENCE=AUDIENCE,
            UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS="0",
            UDA_TESTPLUGIN_AUTHZ_URL=f"http://127.0.0.1:{self.pdp.port}", UDA_TESTPLUGIN_AUTHZ_CLAIM="sub",
            # The documented default is RS256 only; the ES cells need the whitelist widened (docs/authentication.md).
            UDA_SERVER_OIDC_ALLOWED_ALGS="RS256,ES256,ES384,ES512")
        if ca_bundle:
            self.server_env["UDA_SERVER_OIDC_CA_BUNDLE"] = str(ca)
        for name, value in (extra_env or {}).items():  # None removes a variable the rig would otherwise set
            if value is None:
                self.server_env.pop(name, None)
            else:
                self.server_env[name] = value
        for forbidden in ("UDA_ALLOW_TOKEN_WITHOUT_TLS", "UDA_SERVER_OIDC_ALLOW_HTTP"):
            assert forbidden not in self.server_env
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(5)
        self.port = self.listener.getsockname()[1]
        self.servers = []
        self.peers = []  # the client address of every connection accepted and handled, in order
        threading.Thread(target=self.accept_loop, daemon=True).start()
        client_dir = root / "client"
        client_dir.mkdir()
        client_env = dict(base, UDA_LOG=str(client_dir) + "/", UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a",
                          UDA_CLIENT_TLS_MODE=client_tls, UDA_CLIENT_TLS_CA_CERT=str(ca))
        for forbidden in ("UDA_ALLOW_TOKEN_WITHOUT_TLS", "UDA_SERVER_OIDC_ALLOW_HTTP"):
            assert forbidden not in client_env
        self.token = make_token(self.issuer)  # the claims name the issuer, which exists only now
        if self.token:
            client_env["UDA_AUTH_TOKEN"] = self.token
        self.client_dir = client_dir
        self.client = subprocess.Popen([sys.executable, __file__, "--client", library, str(self.port)],
                                       env=client_env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def accept_loop(self):
        while True:
            try:
                connection, peer = self.listener.accept()
            except OSError:
                return
            logdir = self.root / f"server-{len(self.servers)}"
            logdir.mkdir()
            env = dict(self.server_env, UDA_LOG=str(logdir) + "/")
            self.servers.append(subprocess.Popen([self.server], env=env, stdin=connection,
                                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
            connection.close()
            self.peers.append(peer)

    def get(self):
        self.client.stdin.write("get\n")
        self.client.stdin.flush()
        return json.loads(self.client.stdout.readline())

    def quiesce(self):
        """Close the client, then wait until every connection it made has been handed to a server process and every
        server process has exited, so that the logs are complete. The accept loop is sequential: once a connection of
        ours made after the client has gone has been handled, so has everything the client opened."""
        try:
            self.client.stdin.close()
            self.client.wait(timeout=20 * SCALE)
        except Exception:
            self.client.kill()
        with socket.create_connection(("127.0.0.1", self.port)) as barrier:
            marker = barrier.getsockname()
            deadline = time.monotonic() + 20 * SCALE
            while marker not in self.peers:
                assert time.monotonic() < deadline, "the accept loop did not handle the barrier connection"
                time.sleep(0.01)
        # the barrier's own server is the last one started; it is not the client's, so it leaves the list
        self.barrier_server = self.servers.pop()
        for server in list(self.servers) + [self.barrier_server]:
            try:
                server.wait(timeout=20 * SCALE)
            except subprocess.TimeoutExpired:
                raise AssertionError("a server process did not exit after the client closed")
        # Only now, when that server has exited and so has opened and closed its logs, is its log directory renamed out of
        # the server-* pattern (renaming earlier lets a server that had not opened its logs yet recreate the old name).
        (self.root / f"server-{len(self.servers)}").rename(self.root / "barrier")

    def client_log(self):
        return "".join(p.read_text(errors="replace") for p in sorted(self.client_dir.glob("*")) if p.is_file())

    def server_logs(self, name=None):
        """The server logs; `name` restricts to one file (AUTH_LOG writes a line to auth.log and to the debug log)."""
        return "".join(p.read_text(errors="replace") for d in sorted(self.root.glob("server-*"))
                       for p in sorted(d.glob(name or "*")) if p.is_file())

    def close(self):
        try:
            self.client.stdin.close()
            self.client.wait(timeout=20 * SCALE)
        except Exception:
            self.client.kill()
        self.listener.close()
        for s in self.servers + [getattr(self, "barrier_server", None)]:
            if s is None:
                continue
            if s.poll() is None:
                s.kill()
        self.issuer.close()
        self.pdp.close()


def make_certs(root):
    def run(*args):
        openssl(*args, cwd=root)

    run("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "ca.key", "-out", "ca.pem", "-days", "2",
        "-subj", "/CN=uda-e2e-ca")
    (root / "san.cnf").write_text("subjectAltName=DNS:localhost,IP:127.0.0.1\n")
    for name in ("srv", "idp"):
        run("req", "-newkey", "rsa:2048", "-nodes", "-keyout", f"{name}.key", "-out", f"{name}.csr",
            "-subj", "/CN=localhost")
        run("x509", "-req", "-in", f"{name}.csr", "-CA", "ca.pem", "-CAkey", "ca.key", "-CAcreateserial",
            "-out", f"{name}.pem", "-days", "2", "-extfile", "san.cnf")
    return tuple(str(root / f) for f in ("ca.pem", "srv.pem", "srv.key", "idp.pem", "idp.key"))


def dump_logs():
    """On a failure: the server's auth.log and the end of its debug log, and the client's log, for the newest rig."""
    if not RIGS:
        return
    rig = RIGS[-1]
    print(f"--- logs of the failing cell ({rig.root.name}); issuer {rig.issuer.url}", file=sys.stderr)
    for d in sorted(rig.root.glob("server-*")):
        for p in sorted(d.glob("*")):
            lines = p.read_text(errors="replace").splitlines()
            print(f"--- {d.name}/{p.name} ({len(lines)} lines{', last 40' if p.name != 'auth.log' else ''})", file=sys.stderr)
            print("\n".join(lines if p.name == "auth.log" else lines[-40:]), file=sys.stderr)
    print("--- client log (last 40)\n" + "\n".join(rig.client_log().splitlines()[-40:]), file=sys.stderr)


ATTACHED = "attached authentication block"
HANDSHAKE = "TLS handshake succeeded"
NOT_SENT = "the token was not sent"
AUTHENTICATED = "session authenticated"


def integration(server, library, plugin):
    with tempfile.TemporaryDirectory(prefix="uda-auth-e2e-") as temporary:
        try:
            base = Path(temporary)
            certs = make_certs(base)
            keys = Keys(base)

            def run_cell(name, claims=None, alg="RS256", kid=None, rogue=False, token="make", requests=1, **options):
                """One rig; returns (rig, the results of `requests` requests, the claims that were signed)."""
                signed = {}

                def make_token(issuer):
                    if token is None:
                        return None
                    if token != "make":
                        return token
                    signed.update(issuer.claims(**(claims or {})))
                    return keys.sign(alg, kid or f"k-{alg}", signed, rogue=rogue)

                work = base / name
                work.mkdir()
                rig = Rig(work, certs, keys, server, library, plugin, make_token, **options)
                try:
                    return rig, [rig.get() for _ in range(requests)], signed
                except BaseException:
                    rig.close()
                    raise

            # Accepted: every algorithm the code advertises, and the plugin sees the claims
            for alg in ("RS256", "ES256", "ES384", "ES512"):
                rig, results, claims = run_cell(f"ok-{alg}", alg=alg)
                try:
                    assert results[0]["error"] == 0, f"{alg}: expected success, got {results[0]}"
                    rig.quiesce()
                    assert results[0]["data"] == "authorised", f"{alg}: the plugin did not report a decision: {results[0]}"
                    assert rig.server_logs("auth.log").count(HANDSHAKE) == 1, f"{alg}: no TLS handshake recorded in auth.log"
                    assert len(rig.pdp.requests) == 1, f"{alg}: the plugin should have asked the decision point once"
                    seen = rig.pdp.requests[0]
                    assert seen["subject"]["id"] == "alice", f"{alg}: the plugin read sub={seen['subject']}"
                    for claim in ("iss", "aud", "sub", "email", "groups", "realm_access", "exp"):
                        assert seen["context"]["claims"].get(claim) == claims[claim], \
                            f"{alg}: claim {claim}: signed {claims[claim]!r}, plugin saw {seen['context']['claims'].get(claim)!r}"
                finally:
                    rig.close()
                print(f"ok {alg}")

            # One TLS connection, three requests: one handshake, the token sent once, the plugin run three times
            rig, results, _ = run_cell("one-connection", requests=3)
            try:
                assert all(r["error"] == 0 for r in results), f"three requests: {results}"
                rig.quiesce()
                assert len(rig.servers) == 1, f"three requests opened {len(rig.servers)} connections"
                attached = rig.client_log().count(ATTACHED)
                assert attached == 1, f"the token was attached {attached} times for 3 requests on one connection"
                assert len(rig.pdp.requests) == 3, f"plugin ran {len(rig.pdp.requests)} times, expected 3"
                assert rig.server_logs("auth.log").count(AUTHENTICATED) == 1, "expected one authenticated session in auth.log"
                assert rig.server_logs("auth.log").count(HANDSHAKE) == 1, "expected one TLS handshake for the one connection"
            finally:
                rig.close()
            print("ok one connection")

            # Refused, and the plugin never runs
            # The codes are the documented ones (docs/authentication.md, udaErrors.h), not whatever a run prints.
            now = int(time.time())
            refusals = [
                ("bad-signature", dict(rogue=True), {704}),
                ("expired", dict(claims={"iat": now - 7200, "exp": now - 3600}), {706}),
                ("wrong-issuer", dict(claims={"iss": "https://other.example"}), {707}),
                ("wrong-audience", dict(claims={"aud": "someone-else"}), {708}),
                ("unknown-kid", dict(kid="no-such-key"), {704}),
            ]
            for name, options, codes in refusals:
                rig, results, _ = run_cell(f"refused-{name}", **options)
                try:
                    got = abs(results[0]["error"])
                    assert got in codes, f"{name}: expected one of {sorted(codes)}, got {results[0]}"
                    assert not rig.pdp.requests, f"{name}: the plugin ran for a refused token: {rig.pdp.requests}"
                finally:
                    rig.close()
                print(f"ok refused {name} -> {got}")

            rig, results, _ = run_cell("refused-no-token", token=None)
            try:
                assert abs(results[0]["error"]) == 700, f"no token: expected 700, got {results[0]}"
                assert not rig.pdp.requests, "no token: the plugin ran"
            finally:
                rig.close()
            print("ok refused no token -> 700")

            # Claim policy: the token's groups are ["fusion", "ops"]
            rig, results, _ = run_cell("policy-met", extra_env={"UDA_SERVER_OIDC_REQUIRED_CLAIMS": "groups:contains:fusion"})
            try:
                assert results[0]["error"] == 0 and results[0]["data"] == "authorised", f"policy met: {results[0]}"
                assert len(rig.pdp.requests) == 1, "policy met: the plugin should have run once"
            finally:
                rig.close()
            print("ok claim policy met")
            rig, results, _ = run_cell("policy-unmet", extra_env={"UDA_SERVER_OIDC_REQUIRED_CLAIMS": "groups:contains:admins"})
            try:
                assert abs(results[0]["error"]) == 705, f"policy not met: expected 705, got {results[0]}"
                assert not rig.pdp.requests, "policy not met: the plugin ran"
            finally:
                rig.close()
            print("ok claim policy not met -> 705")

            # A claim policy that is only separators or blanks is no policy: with no audience either, the configuration is
            # refused (701) rather than every validly signed token being accepted (uda-8xg.77, e8217682)
            for index, empty in enumerate((";", " ", " ; ")):
                rig, results, _ = run_cell(f"policy-empty-{index}", extra_env={"UDA_SERVER_OIDC_REQUIRED_CLAIMS": empty,
                                                                               "UDA_SERVER_OIDC_AUDIENCE": None})
                try:
                    assert abs(results[0]["error"]) == 701, \
                        f"required claims {empty!r} and no audience must be refused with 701: {results[0]}"
                    assert not rig.pdp.requests, f"the plugin ran under a configuration with no claim policy ({empty!r})"
                finally:
                    rig.close()
                print(f"ok rule-less claim policy {empty!r} and no audience refused -> 701")

            # The overrides are not implied: a plain-TCP client holding a token does not send it. The client opens the TCP
            # connection first (TLS mode is resolved after it), then refuses before it builds the handshake block. This
            # cell's server runs with TLS off too, and neither side has an override, so a token that did leave the client
            # would reach the server's handshake code and be logged there. What each assertion proves:
            #   710 and the client's own "token was not sent" message: the refusal came from the client, not the server;
            #   ATTACHED absent from the client log: the client never built the authentication block;
            #   no marker in any server log: no server saw a token, a handshake or a session.
            # Whether a server process was started is not asserted.
            rig, results, _ = run_cell("plain-client", client_tls="off", extra_env={"UDA_SERVER_TLS_MODE": "off"})
            try:
                assert abs(results[0]["error"]) == 710, f"a token over plain TCP: the client must refuse with 710: {results[0]}"
                rig.quiesce()
                assert not rig.pdp.requests, "the plugin ran for a token sent without TLS"
                client_log = rig.client_log()
                assert ATTACHED not in client_log, "the client attached a token to a plain-TCP connection"
                assert NOT_SENT in client_log, "the 710 did not come from the client's own refusal (no 'token was not sent')"
                logs = rig.server_logs()
                for marker in (HANDSHAKE, AUTHENTICATED, "authentication block", "token validation started"):
                    assert marker not in logs, f"a server recorded {marker!r} for the plain-TCP client"
            finally:
                rig.close()
            print("ok token not sent over plain TCP")

            # An HTTPS issuer whose CA the server does not trust (no UDA_SERVER_OIDC_CA_BUNDLE): 702, documented for exactly this
            rig, results, _ = run_cell("untrusted-issuer-ca", ca_bundle=False)
            try:
                assert abs(results[0]["error"]) == 702, f"an issuer with an untrusted certificate must be refused with 702: {results[0]}"
                assert not rig.pdp.requests, "the plugin ran although the issuer's certificate is not trusted"
            finally:
                rig.close()
            print("ok untrusted issuer certificate refused -> 702")

            # A plain-HTTP issuer is refused by the server without the HTTP override
            rig, results, _ = run_cell("http-issuer", issuer_scheme="http", ca_bundle=False)
            try:
                assert abs(results[0]["error"]) == 701, f"a plain-HTTP issuer must be refused with 701 (authentication.md): {results[0]}"
                assert not rig.pdp.requests, "the plugin ran with a plain-HTTP issuer"
            finally:
                rig.close()
            print("ok http issuer refused")
        except BaseException:
            dump_logs()
            raise
    print("ok")
    return 0


if __name__ == "__main__":
    if sys.argv[1] != "--client" and shutil.which("openssl") is None:
        print("SKIP: the openssl command line tool is needed to make the test CA and keys")
        sys.exit(77)
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        sys.exit(integration(*sys.argv[1:4]))
