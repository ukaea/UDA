"""The server cache must never answer a request for a session whose claims it did not see.

A cache entry is keyed on the request, not on the caller. Without authentication the server serves a repeated request
from memcached (the second session does not reach the plugin); with UDA_SERVER_AUTHENTICATION=OIDC it uses no cache,
so two sessions with different claims each reach the plugin.

Needs a server built with libmemcached (NO_MEMCACHE=OFF) and a memcached binary; exit status 77 (skipped) otherwise.
A mock issuer on a loopback port serves discovery and a JWKS, and the test signs its own RS256 tokens with openssl.

usage: two_sessions.py <uda_server> <client library> <testplugin library>
"""
import base64
import ctypes
import http.server
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)
REQUEST = "TESTPLUGIN::test1()"


def b64(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def free_port():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


class Issuer:
    """A loopback OIDC issuer: discovery document, JWKS, and RS256 token signing."""

    def __init__(self, root, tls=None):
        """`tls` is (certificate, key) to serve HTTPS as https://localhost:<port> instead of plain HTTP."""
        self.root = root
        self.port = free_port()
        self.url = f"https://localhost:{self.port}" if tls else f"http://127.0.0.1:{self.port}"
        subprocess.run(["openssl", "genrsa", "-out", str(root / "issuer.key"), "2048"], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        modulus = subprocess.run(["openssl", "rsa", "-in", str(root / "issuer.key"), "-noout", "-modulus"],
                                 check=True, capture_output=True).stdout.decode().strip().split("=")[1]
        jwks = {"keys": [{"kty": "RSA", "kid": "k1", "use": "sig", "alg": "RS256",
                          "n": b64(bytes.fromhex(modulus)), "e": "AQAB"}]}
        documents = {"/.well-known/openid-configuration": {"issuer": self.url, "jwks_uri": self.url + "/jwks"},
                     "/jwks": jwks}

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
        if tls:
            import ssl
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(*tls)
            self.httpd.socket = context.wrap_socket(self.httpd.socket, server_side=True)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def token(self, groups, lifetime=600):
        header = b64(json.dumps({"alg": "RS256", "typ": "JWT", "kid": "k1"}).encode())
        claims = b64(json.dumps({"iss": self.url, "aud": "uda", "sub": "user-" + groups[0], "groups": groups,
                                 "iat": int(time.time()), "exp": int(time.time()) + lifetime}).encode())
        signing_input = f"{header}.{claims}".encode()
        signature = subprocess.run(["openssl", "dgst", "-sha256", "-sign", str(self.root / "issuer.key")],
                                   input=signing_input, check=True, capture_output=True).stdout
        return f"{header}.{claims}.{b64(signature)}"

    def close(self):
        self.httpd.shutdown()


def client(library, port):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    handle = uda.idamGetAPIWithHost(REQUEST.encode(), b"", b"127.0.0.1", int(port))
    print(json.dumps({"handle": handle, "error": uda.getIdamErrorCode(handle),
                      "message": uda.getIdamErrorMsg(handle).decode()}))


def session(server, library, base_env, listener, token, logdir):
    """One client process and one server process; returns the server's debug log text."""
    env = dict(base_env, UDA_LOG=str(logdir) + "/")
    client_env = {key: value for key, value in base_env.items() if key in ("PATH", "LD_LIBRARY_PATH")}
    client_env.update(UDA_LOG=str(logdir) + "/client-", UDA_CLIENT_TLS_MODE="off", UDA_ALLOW_TOKEN_WITHOUT_TLS="1")
    if token:
        client_env["UDA_AUTH_TOKEN"] = token
    logdir.mkdir()
    request = subprocess.Popen([sys.executable, __file__, "--client", library, str(listener.getsockname()[1])],
                               env=client_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    process = None
    try:
        connection = listener.accept()[0]
        process = subprocess.Popen([server], env=env, stdin=connection, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        connection.close()
        output, _ = request.communicate(timeout=60 * SCALE)
        process.wait(timeout=30 * SCALE)
    finally:
        for child in (request, process):
            if child is not None and child.poll() is None:
                child.kill()
                child.wait()
    result = json.loads(output.decode().strip().splitlines()[-1])
    assert result["error"] == 0, f"{token and 'token' or 'no token'}: {result}"
    if os.environ.get("UDA_TEST_KEEP"): shutil.copytree(logdir, os.environ["UDA_TEST_KEEP"] + "/" + logdir.name)
    return "\n".join(path.read_text(errors="replace") for path in sorted(logdir.glob("*")) if path.is_file())


def plugin_calls(text):
    return text.count("TESTPLUGIN Plugin Selected")


def integration(server, library, plugin):
    memcached = shutil.which("memcached")
    if memcached is None or os.environ.get("UDA_TEST_NO_MEMCACHED"):
        if not os.environ.get("UDA_TEST_NO_MEMCACHED"):
            print("memcached is not available: skipping")
            return 77
    with tempfile.TemporaryDirectory(prefix="uda-server-cache-") as temporary:
        root = Path(temporary)
        cache_port = free_port()
        cache = None
        if memcached is not None and not os.environ.get("UDA_TEST_NO_MEMCACHED"):
            command = [memcached, "-l", "127.0.0.1", "-p", str(cache_port)]
            if os.geteuid() == 0:
                command += ["-u", "root"]       # memcached refuses to run as root without naming the user
            cache = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for _ in range(50):
                try:
                    socket.create_connection(("127.0.0.1", cache_port), timeout=1).close()
                    break
                except OSError:
                    time.sleep(0.1)
            else:
                raise RuntimeError("memcached did not start")
        issuer = Issuer(root)
        try:
            configuration = root / "plugins.conf"
            configuration.write_text(
                f"TESTPLUGIN,function,testplugin,{Path(plugin).name},*,1,1,1,Test,TESTPLUGIN::test1()\n")
            base = {key: value for key, value in os.environ.items()
                    if not key.startswith("UDA_") and key != "LD_PRELOAD"}
            build_root = Path(server).resolve().parents[2]
            paths = sorted({str(p.parent) for p in build_root.rglob("*.so")} |
                           {str(p.parent) for p in build_root.rglob("*.dylib")})
            base["LD_LIBRARY_PATH"] = ":".join(paths + [p for p in os.environ.get("LD_LIBRARY_PATH", "").split(":") if p])
            base.update(UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a", UDA_PLUGIN_CONFIG=str(configuration),
                        UDA_PLUGIN_DIR=str(Path(plugin).parent), UDA_LANDLOCK="false", UDA_SERVER_TLS_MODE="off",
                        UDA_CACHE_HOST="127.0.0.1", UDA_CACHE_PORT=str(cache_port))

            def run(label, extra, tokens):
                env = dict(base, **extra)
                texts = []
                with socket.socket() as listener:
                    listener.bind(("127.0.0.1", 0))
                    listener.listen(2)
                    listener.settimeout(60 * SCALE)
                    for index, token in enumerate(tokens):
                        texts.append(session(server, library, env, listener, token, root / f"{label}-{index}"))
                return texts

            if cache is not None:
                # Baseline: no authentication, the second session is served from memcached.
                first, second = run("open", {}, [None, None])
                assert plugin_calls(first) == 1 and plugin_calls(second) == 0, \
                    f"expected a cache hit without authentication: plugin calls {plugin_calls(first)}, {plugin_calls(second)}"

            auth = {"UDA_SERVER_AUTHENTICATION": "OIDC", "UDA_SERVER_OIDC_ISSUER": issuer.url,
                    "UDA_SERVER_OIDC_AUDIENCE": "uda", "UDA_SERVER_OIDC_ALLOW_HTTP": "1",
                    "UDA_ALLOW_TOKEN_WITHOUT_TLS": "1"}
            first, second = run("oidc", auth, [issuer.token(["g1"]), issuer.token(["g2"])])
            assert plugin_calls(first) == 1 and plugin_calls(second) == 1, \
                f"each OIDC session must reach the plugin: calls {plugin_calls(first)}, {plugin_calls(second)}"
            for text in (first, second):
                assert "server cache is not used" in text, "the server did not say it uses no cache"
                assert "Caching value for key" not in text, "an OIDC session wrote to the cache"
        finally:
            issuer.close()
            if cache is not None:
                cache.kill()
                cache.wait()
    print("ok")
    return 0


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        sys.exit(integration(*sys.argv[1:4]))
