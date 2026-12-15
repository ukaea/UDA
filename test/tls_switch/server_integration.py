"""Switching between two TLS servers in one client process must keep each request on the server it was addressed to.

The client alternates A, B, A, B, A through idamGetAPIWithHost. Each server writes its own Access.log, and the test
asserts on those logs, not just on the client's results: with the shared TLS state of the old client the third request
went to B over B's connection, and with plugins registered on both servers it came back as a success.

Plain TCP keeps one connection per server (the test counts the connections each server accepted: a parked plain
connection must not be closed by a visit to another server); TLS makes a new one at every switch.

Scenarios: server-only and mutual TLS (and plain TCP as the control), each with distinct plugins on the two servers
(a misrouted request fails) and with shared plugins (a misrouted request silently succeeds).

usage: server_integration.py <uda_server> <client library> <testplugin library>
Exit status 77 (skipped) when the openssl command is not available to make the test certificates.
"""
import ctypes
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import threading

SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)
SEQUENCE = ["A", "B", "A", "B", "A"]


def client(library, ports, request_a, request_b, host_a, host_b):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    port = dict(zip("AB", (int(p) for p in ports.split(","))))
    request = {"A": request_a, "B": request_b}
    host = {"A": host_a, "B": host_b}
    results = []
    for name in SEQUENCE:
        handle = uda.idamGetAPIWithHost(request[name].encode(), b"", host[name].encode(), port[name])
        results.append({"server": name, "handle": handle,
                        "error": uda.getIdamErrorCode(handle), "message": uda.getIdamErrorMsg(handle).decode()})
    print(json.dumps(results))


def make_certificates(root):
    def run(*args):
        subprocess.run(["openssl", *args], cwd=root, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    run("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "ca.key", "-out", "ca.pem", "-days", "2",
        "-subj", "/CN=uda-test-ca")
    (root / "san.cnf").write_text("subjectAltName=DNS:localhost,IP:127.0.0.1\n")
    for name in ("srv", "cli"):
        run("req", "-newkey", "rsa:2048", "-nodes", "-keyout", f"{name}.key", "-out", f"{name}.csr",
            "-subj", f"/CN={name}")
        run("x509", "-req", "-in", f"{name}.csr", "-CA", "ca.pem", "-CAkey", "ca.key", "-CAcreateserial",
            "-out", f"{name}.pem", "-days", "2", "-extfile", "san.cnf")


class Endpoint:
    """A listening port that starts one server process per accepted connection, as inetd does."""

    def __init__(self, server, env):
        self.server, self.env = server, env
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(8)
        self.port = self.listener.getsockname()[1]
        self.processes = []
        self.connections = 0
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        while True:
            try:
                connection = self.listener.accept()[0]
            except OSError:
                return
            self.connections += 1
            self.processes.append(subprocess.Popen([self.server], env=self.env, stdin=connection,
                                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
            connection.close()

    def finish(self):
        self.listener.close()
        for process in self.processes:
            try:
                process.wait(timeout=15 * SCALE)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def served(logdir):
    log = Path(logdir) / "Access.log"
    return sum(1 for line in log.read_text(errors="replace").splitlines() if "test1()" in line) if log.exists() else 0


def scenario(server, library, plugin, root, name, server_modes, client_mode, hosts, shared, connections=None):
    plugin_dir, plugin_name = str(Path(plugin).parent), Path(plugin).name
    base = {key: value for key, value in os.environ.items()
            if not key.startswith("UDA_") and key != "LD_PRELOAD"}
    base.update(UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a", UDA_PLUGIN_DIR=plugin_dir, UDA_LANDLOCK="false")
    build_root = Path(server).resolve().parents[2]
    library_paths = sorted({str(path.parent) for path in build_root.rglob("*.so")} |
                           {str(path.parent) for path in build_root.rglob("*.dylib")})
    library_paths += [path for path in os.environ.get("LD_LIBRARY_PATH", "").split(":") if path]
    base["LD_LIBRARY_PATH"] = ":".join(library_paths)
    base["DYLD_LIBRARY_PATH"] = base["LD_LIBRARY_PATH"]

    def line(name):
        return f"{name},function,testplugin,{plugin_name},*,1,1,1,Test,{name}::test1()\n"

    endpoints = {}
    for server_name, plugin_names in (("A", ["TESTPLUGIN"]), ("B", ["TESTPLUGIN"] if shared else ["TESTB"])):
        logdir = root / f"{name}-{server_name}"
        logdir.mkdir()
        configuration = logdir / "plugins.conf"
        configuration.write_text("".join(line(n) for n in plugin_names))
        env = dict(base, UDA_LOG=str(logdir) + "/", UDA_PLUGIN_CONFIG=str(configuration))
        tls_mode = server_modes[server_name]
        if tls_mode != "off":
            env.update(UDA_SERVER_TLS_MODE=tls_mode, UDA_SERVER_TLS_CERT=str(root / "srv.pem"),
                       UDA_SERVER_TLS_KEY=str(root / "srv.key"))
            if tls_mode == "mutual":
                env["UDA_SERVER_TLS_CA_CERT"] = str(root / "ca.pem")
        else:
            env["UDA_SERVER_TLS_MODE"] = "off"
        endpoints[server_name] = Endpoint(server, env)

    client_env = dict(base, UDA_LOG=str(root / f"{name}-client") + "/")
    # The client runs in a process that dlopens libuda_client (Python/ctypes). Under ASan, libasan's own xdrrec_create
    # interceptor then forwards to glibc's xdrrec_create unless libtirpc is already in scope, so the record stream is built
    # with glibc's layout and flushed by libtirpc: a jump into the heap at the first request. The ASan lane preloads
    # libasan, libubsan and libtirpc.so.3 for exactly this reason, so the client keeps the preload. The servers are
    # ordinary executables linked against libtirpc and must not have it, which is why `base` drops it.
    if "LD_PRELOAD" in os.environ:
        client_env["LD_PRELOAD"] = os.environ["LD_PRELOAD"]
    if client_mode is not None:
        client_env["UDA_CLIENT_TLS_MODE"] = client_mode
    (root / f"{name}-client").mkdir()
    if any(mode != "off" for mode in server_modes.values()):
        client_env["UDA_CLIENT_TLS_CA_CERT"] = str(root / "ca.pem")
    if "mutual" in server_modes.values() or client_mode == "mutual":
        client_env.update(UDA_CLIENT_TLS_CERT=str(root / "cli.pem"), UDA_CLIENT_TLS_KEY=str(root / "cli.key"))
    ports = ",".join(str(endpoints[n].port) for n in "AB")
    try:
        done = subprocess.run([sys.executable, __file__, "--client", library, ports, "TESTPLUGIN::test1()",
                               "TESTPLUGIN::test1()" if shared else "TESTB::test1()", hosts["A"], hosts["B"]],
                              env=client_env, capture_output=True, timeout=60 * SCALE)
    finally:
        for endpoint in endpoints.values():
            endpoint.finish()
    output = done.stdout.decode(errors="replace") + done.stderr.decode(errors="replace")
    assert done.returncode == 0, f"{name}: client failed:\n{output}"
    results = json.loads(done.stdout.decode().strip().splitlines()[-1])
    counts = {n: served(root / f"{name}-{n}") for n in "AB"}
    expected = {n: SEQUENCE.count(n) for n in "AB"}
    assert counts == expected, f"{name}: requests served per server {counts}, expected {expected}; client saw {results}"
    for result in results:
        assert result["error"] == 0, f"{name}: {result}"
    if connections is not None:
        accepted = {n: endpoints[n].connections for n in "AB"}
        assert accepted == connections, f"{name}: connections accepted {accepted}, expected {connections}"


def integration(server, library, plugin):
    if shutil.which("openssl") is None:
        print("openssl is not available: skipping")
        return 77
    with tempfile.TemporaryDirectory(prefix="uda-tls-switch-") as temporary:
        root = Path(temporary)
        make_certificates(root)
        plain = {"A": "127.0.0.1", "B": "127.0.0.1"}
        for tls_mode in ("off", "server", "mutual"):
            for shared in (False, True):
                name = f"{tls_mode}-{'shared' if shared else 'distinct'}"
                # Plain TCP keeps one connection to each server; TLS makes a new one at every switch.
                connections = {"A": 1, "B": 1} if tls_mode == "off" else {"A": 3, "B": 2}
                scenario(server, library, plugin, root, name, {"A": tls_mode, "B": tls_mode}, tls_mode, plain, shared,
                         connections)
                print(f"ok: {tls_mode}, {'shared' if shared else 'distinct'} plugins")
        # One client can mix plain and TLS servers: with UDA_CLIENT_TLS_MODE unset, an SSL:// host name selects
        # mutual TLS for that connection alone.
        for first, second in (("off", "mutual"), ("mutual", "off")):
            for shared in (False, True):
                name = f"mixed-{first}-{second}-{'shared' if shared else 'distinct'}"
                hosts = {n: ("SSL://127.0.0.1" if mode == "mutual" else "127.0.0.1")
                         for n, mode in zip("AB", (first, second))}
                scenario(server, library, plugin, root, name, {"A": first, "B": second}, None, hosts, shared)
                print(f"ok: A {first}, B {second}, {'shared' if shared else 'distinct'} plugins")
    return 0


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        sys.exit(integration(*sys.argv[1:4]))
