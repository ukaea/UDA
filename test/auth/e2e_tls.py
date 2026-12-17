"""Authentication end to end over TLS, with none of the plaintext overrides.

One path, joined up: a bearer token sent by the client over a server-only TLS connection, verified by the server
against an HTTPS identity provider (a mock issuer with a private test CA, discovery and JWKS), and its claims read by a
plugin. Neither UDA_ALLOW_TOKEN_WITHOUT_TLS nor UDA_SERVER_OIDC_ALLOW_HTTP is set anywhere.

The plugin is TESTPLUGIN::authorise(), which posts the verified claims to a policy decision point. A mock decision
point on a loopback port records what it was sent, so "the plugin saw these claims" is a fact read off the wire, not
an inference from a successful reply.

Cells (each is one client connection to a server started for it, inetd style):

  * RS256, ES256, ES384 and ES512 tokens are accepted, and the decision point receives exactly the claims signed;
  * three requests on one TLS connection: one connection, the token attached once, the plugin ran three times;
  * refused, and the plugin never runs: a bad signature (right kid, wrong key), an expired token, a wrong issuer, a
    wrong audience, an unknown kid, no token at all;
  * the overrides really are not needed and really are not implied: a plain-TCP client holding a token is refused
    by the client; a plain-HTTP issuer is refused by the server.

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
EC = {"ES256": ("prime256v1", "P-256", "sha256", 32),
      "ES384": ("secp384r1", "P-384", "sha384", 48),
      "ES512": ("secp521r1", "P-521", "sha512", 66)}


def b64(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def openssl(*args, cwd=None, data=None):
    return subprocess.run(["openssl", *args], cwd=cwd, input=data, check=True, capture_output=True).stdout


def free_port():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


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
        self.port = free_port()
        self.url = f"{scheme}://localhost:{self.port}"
        self.keys = keys
        documents = {"/.well-known/openid-configuration": {"issuer": self.url, "jwks_uri": self.url + "/jwks"},
                     "/jwks": {"keys": keys.jwks}}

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

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", self.port), Handler)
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
        self.port = free_port()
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

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", self.port), Handler)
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
                 issuer_scheme="https", ca_bundle=True):
        self.root, self.server = root, server
        ca, srv_cert, srv_key, idp_cert, idp_key = certs
        self.issuer = Issuer(root, keys, idp_cert, idp_key, scheme=issuer_scheme)
        self.pdp = DecisionPoint()
        (root / "plugins.conf").write_text(
            f"TESTPLUGIN,function,testplugin,{Path(plugin).name},*,2,1,1,Test,TESTPLUGIN::authorise()\n")
        base = {k: v for k, v in os.environ.items() if not k.startswith("UDA_") and k != "LD_PRELOAD"}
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
        for forbidden in ("UDA_ALLOW_TOKEN_WITHOUT_TLS", "UDA_SERVER_OIDC_ALLOW_HTTP"):
            assert forbidden not in self.server_env
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(5)
        self.port = self.listener.getsockname()[1]
        self.servers = []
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
        for s in self.servers:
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


ATTACHED = "attached authentication block"
AUTHENTICATED = "session authenticated"


def integration(server, library, plugin):
    with tempfile.TemporaryDirectory(prefix="uda-auth-e2e-") as temporary:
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
                assert results[0]["data"] == "authorised", f"{alg}: the plugin did not report a decision: {results[0]}"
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
            assert len(rig.servers) == 1, f"three requests opened {len(rig.servers)} connections"
            attached = rig.client_log().count(ATTACHED)
            assert attached == 1, f"the token was attached {attached} times for 3 requests on one connection"
            assert len(rig.pdp.requests) == 3, f"plugin ran {len(rig.pdp.requests)} times, expected 3"
            assert rig.server_logs("auth.log").count(AUTHENTICATED) == 1, "expected one authenticated session in auth.log"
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

        # The overrides are not implied: a plain-TCP client holding a token does not send it
        rig, results, _ = run_cell("plain-client", client_tls="off")
        try:
            assert results[0]["error"] != 0, f"a token over plain TCP must be refused: {results[0]}"
            assert not rig.pdp.requests, "the plugin ran for a token sent without TLS"
            assert ATTACHED not in rig.client_log(), "the client attached a token to a plain-TCP connection"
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
