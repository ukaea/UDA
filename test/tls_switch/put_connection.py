"""A put goes to the server that was set last, and so does the next request of its thread.

The client process takes one step at a time from the test, so that servers can be ended in between. Each request has a number of
its own, and the Access.log of each server tells which requests it served: a request that went to the wrong server succeeds.

usage: put_connection.py <uda_server> <client library> <testplugin library> <1 if built with TLS, else 0>
Exit status 77 (skipped) when the openssl command is not available to make the test certificates.
"""
import ctypes
import json
import os
from pathlib import Path
import queue
import re
import shutil
import subprocess
import sys
import tempfile
import threading

from server_integration import Endpoint, SCALE, make_certificates


class PutDataBlock(ctypes.Structure):
    _fields_ = [("data_type", ctypes.c_int), ("rank", ctypes.c_uint), ("count", ctypes.c_uint),
                ("shape", ctypes.POINTER(ctypes.c_int)), ("data", ctypes.c_void_p), ("opaque_type", ctypes.c_int),
                ("opaque_count", ctypes.c_int), ("opaque_block", ctypes.c_void_p), ("name_length", ctypes.c_uint),
                ("name", ctypes.c_char_p)]


class PutDataBlockList(ctypes.Structure):
    _fields_ = [("count", ctypes.c_uint), ("size", ctypes.c_uint), ("blocks", ctypes.POINTER(PutDataBlock))]


def client(library, ports):
    """Does the steps that it reads, each in the thread it names, and answers each with the error of its request."""
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamClientFileAPI.argtypes = [ctypes.c_char_p] * 3
    uda.idamGetAPI.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    uda.idamClientAPI.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int]
    uda.idamPutAPI.argtypes = [ctypes.c_char_p, ctypes.POINTER(PutDataBlock)]
    uda.idamPutListAPI.argtypes = [ctypes.c_char_p, ctypes.POINTER(PutDataBlockList)]
    uda.putIdamServer.argtypes = [ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    port = dict(zip("AB", (int(p) for p in ports.split(","))))
    sockets = {"none": 12345}
    values = (ctypes.c_int * 3)(1, 2, 3)

    def block():
        put = PutDataBlock()
        uda.initIdamPutDataBlock(ctypes.byref(put))
        put.data_type, put.count, put.data = 3, 3, ctypes.addressof(values)    # UDA_TYPE_INT
        return put

    def request(kind, number):
        signal = f"TESTPLUGIN::test1(request={number})".encode()
        echo = f"TESTPLUGIN::putechotest(request={number})".encode()
        if kind == "get":
            handle = uda.idamGetAPI(signal, b"")
        elif kind == "put":
            handle = uda.idamPutAPI(echo, ctypes.byref(block()))
        elif kind == "put list":
            put = block()
            handle = uda.idamPutListAPI(echo, ctypes.byref(PutDataBlockList(1, 1, ctypes.pointer(put))))
        elif kind == "failing put":
            handle = uda.idamPutAPI(f"TESTPLUGIN::nofunction(request={number})".encode(), ctypes.byref(block()))
        elif kind == "unsent put":
            handle = uda.idamPutAPI(b"x" * 20000, ctypes.byref(block()))
        elif kind == "client":
            handle = uda.idamClientAPI(b"", signal, -1, 0)
        elif kind == "client file":
            handle = uda.idamClientFileAPI(b"", signal, b"")
        else:
            raise ValueError(kind)
        error = handle if handle < 0 else uda.getIdamErrorCode(handle)
        message = uda.getIdamErrorMsg(handle).decode(errors="replace")
        if handle >= 0:
            uda.udaFree(handle)
        return {"error": error, "message": message}

    def work(steps):
        while True:
            kind, argument = steps.get()
            if kind == "set":
                uda.putIdamServer(b"127.0.0.1", port[argument])
                answers.put({"error": 0})
            elif kind == "select and get":    # one after the other, while another thread makes requests of its own
                barrier.wait()
                failed = []
                for name, number in argument:
                    uda.putIdamServerSocket(sockets[name])
                    answer = request("get", number)
                    if answer["error"] != 0:
                        failed.append(answer)
                answers.put(failed[0] if failed else {"error": 0})
            elif kind in ("lock", "unlock"):
                (uda.udaLockThread if kind == "lock" else uda.udaUnlockThread)()
                answers.put({"error": 0})
            elif kind == "note":    # the connection of the last request
                sockets[argument] = uda.getIdamServerSocket()
                answers.put({"error": 0})
            elif kind == "select":
                uda.putIdamServerSocket(sockets[argument])
                answers.put({"error": 0})
            elif kind == "together":    # the requests of one thread, while another makes its own
                barrier.wait()
                failed = [answer for answer in (request(*item) for item in argument) if answer["error"] != 0]
                answers.put(failed[0] if failed else {"error": 0})
            else:
                answers.put(request(kind, argument))

    answers, threads, barrier = queue.Queue(), {}, threading.Barrier(2)
    for line in sys.stdin:
        orders = json.loads(line)
        for thread, kind, argument in orders:
            if thread not in threads:
                threads[thread] = queue.Queue()
                threading.Thread(target=work, args=(threads[thread],), daemon=True).start()
            threads[thread].put((kind, argument))
        print(json.dumps([answers.get() for _ in orders]), flush=True)


class Session:
    """Two servers, and a client process that uses both."""

    def __init__(self, server, library, plugin, root, name, tls):
        self.root = root / name
        self.root.mkdir()
        base = {key: value for key, value in os.environ.items() if not key.startswith("UDA_") and key != "LD_PRELOAD"}
        base.update(UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a", UDA_PLUGIN_DIR=str(Path(plugin).parent), UDA_LANDLOCK="false")
        libraries = sorted({str(path.parent) for kind in ("*.so", "*.dylib")
                            for path in Path(server).resolve().parents[2].rglob(kind)})
        base["LD_LIBRARY_PATH"] = ":".join(libraries + [p for p in os.environ.get("LD_LIBRARY_PATH", "").split(":") if p])
        base["DYLD_LIBRARY_PATH"] = base["LD_LIBRARY_PATH"]
        configuration = self.root / "plugins.conf"
        configuration.write_text(f"TESTPLUGIN,function,testplugin,{Path(plugin).name},*,1,1,1,Test,TESTPLUGIN::test1()\n")
        self.endpoints = {}
        for which in "AB":
            (self.root / which).mkdir()
            env = dict(base, UDA_LOG=str(self.root / which) + "/", UDA_PLUGIN_CONFIG=str(configuration),
                       UDA_SERVER_TLS_MODE="server" if tls else "off")
            if tls:
                env.update(UDA_SERVER_TLS_CERT=str(root / "srv.pem"), UDA_SERVER_TLS_KEY=str(root / "srv.key"))
            self.endpoints[which] = Endpoint(server, env)
        (self.root / "client").mkdir()
        env = dict(base, UDA_LOG=str(self.root / "client") + "/", UDA_CLIENT_TLS_MODE="server" if tls else "off")
        if "LD_PRELOAD" in os.environ:    # see server_integration.py
            env["LD_PRELOAD"] = os.environ["LD_PRELOAD"]
        if tls:
            env["UDA_CLIENT_TLS_CA_CERT"] = str(root / "ca.pem")
        self.requests = 0
        self.unlogged = set()    # requests that fail and need not reach a server
        self.expected = {}
        self.errors = (self.root / "client.err").open("w+")
        self.process = subprocess.Popen(
            [sys.executable, __file__, "--client", library, ",".join(str(self.endpoints[n].port) for n in "AB")], env=env,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.errors, text=True)
        self.watchdog = threading.Timer(30 * SCALE, self.process.kill)
        self.watchdog.start()

    def orders(self, *orders):
        self.process.stdin.write(json.dumps(orders) + "\n")
        self.process.stdin.flush()
        answer = self.process.stdout.readline()
        if not answer:
            self.errors.seek(0)
            raise AssertionError(f"the client ended at {orders[0][:2]} {self.errors.read()[-500:]}")
        return json.loads(answer)

    def number(self, server):
        """The number of a request that server is to serve"""
        self.requests += 1
        self.expected[self.requests] = server
        return self.requests

    def set(self, server, thread="main"):
        self.orders((thread, "set", server))

    def request(self, kind, server, thread="main"):
        fails = kind in ("failing put", "unsent put")
        number = self.number(server)
        if fails:
            self.unlogged.add(number)
        answer = self.orders((thread, kind, number))[0]
        assert (answer["error"] != 0) == fails, f"{kind} to {server} in thread {thread}: {answer}"

    def end_server(self, which):
        endpoint = self.endpoints[which]
        endpoint.listener.close()
        for process in endpoint.processes:
            process.kill()
            process.wait()

    def finish(self):
        """Ends the session, and checks which server each request reached"""
        try:
            self.process.stdin.close()
        except BrokenPipeError:
            pass
        self.process.wait()
        self.watchdog.cancel()
        served = {}
        for which, endpoint in self.endpoints.items():
            endpoint.finish()
            log = self.root / which / "Access.log"
            for number in re.findall(r"request=(\d+)", log.read_text(errors="replace") if log.exists() else ""):
                served[int(number)] = which
        wrong = {n: (served[n], server) for n, server in self.expected.items() if n in served and served[n] != server}
        assert not wrong, f"requests that went to another server (request: reached, set) {wrong}"
        missing = set(self.expected) - set(served) - self.unlogged
        assert not missing, f"requests that no server has logged: {sorted(missing)}"


def two_threads(session, tls):
    session.set("A", "one")
    session.request("get", "A", "one")
    session.set("B", "two")
    session.request("put", "B", "two")
    # Each thread stays with its server. With TLS, where there is one connection at a time, both go to the one set last
    first = "B" if tls else "A"
    for _ in range(3):
        session.request("get", first, "one")
        session.request("get", "B", "two")
        session.request("put", first, "one")
        session.request("put", "B", "two")
    session.orders(("one", "together", [("get", session.number(first)) for _ in range(100)]),
                   ("two", "together", [("put", session.number("B")) for _ in range(100)]))


def after_a_get(kind, ended=False):
    def steps(session, tls):
        session.set("A")
        session.request("get", "A")
        session.set("B")
        session.request(kind, "B")
        if ended:
            session.end_server("A")
        session.request("get", "B")
        session.request("get", "B")
    return steps


def with_the_lock(session, tls):
    """The program holds the lock itself. A call that waits for it never returns: the client is then ended (watchdog)."""
    for kind in ("put", "put list", "unsent put", "client", "client file"):
        session.set("A")
        session.request("get", "A")
        session.orders(("main", "lock", None))
        session.set("B")
        session.request(kind, "B")
        session.request("put", "B")
        session.orders(("main", "unlock", None))
        session.request("get", "B")
        session.request("get", "B", "other")    # the lock is free again
        session.request("put", "B")


def put_first(session, tls):
    session.set("A")
    session.request("put", "A")
    session.set("B")
    session.request("get", "B")
    session.set("A")
    session.request("put", "A")
    session.request("get", "A")


def select(kind):
    def steps(session, tls):
        if tls:    # nothing to choose: the first connection is closed when the second is made
            return
        for server in "AB":
            session.set(server)
            session.request("get", server)
            session.orders(("main", "note", server))
        for server in "ABA":
            session.orders(("main", "select", server))
            session.request(kind, server)
            session.request("get", server)
            session.request("put", server)
        session.orders(("main", "lock", None))
        session.orders(("main", "select", "B"))
        session.request("put", "B")
        session.orders(("main", "unlock", None))
        session.request("get", "B")
    return steps


def select_none(session, tls):
    session.set("A")
    session.request("get", "A")
    session.orders(("main", "select", "none"))
    number = session.number("A")
    session.unlogged.add(number)
    answer = session.orders(("main", "get", number))[0]
    assert "does not exist" in answer["message"], answer
    session.request("get", "A")


def select_in_two_threads(session, tls):
    if tls:
        return
    for server in "AB":
        session.set(server)
        session.request("get", server)
        session.orders(("main", "note", server))
    together = [(thread, "select and get", [(server, session.number(server)) for _ in range(100)])
                for thread, server in (("one", "A"), ("two", "B"))]
    for answer in session.orders(*together):
        assert answer["error"] == 0, answer


CASES = {
    "a put, then a get": after_a_get("put"),
    "a put, then a get when the first server has gone": after_a_get("put", ended=True),
    "a put of a list, then a get": after_a_get("put list"),
    "a put that fails, then a get": after_a_get("failing put"),
    "a put that is not sent, then a get": after_a_get("unsent put"),
    "idamClientAPI, then a get": after_a_get("client"),
    "idamClientFileAPI, then a get": after_a_get("client file"),
    "a put before any get": put_first,
    "a put in one thread, a get in another": two_threads,
    "puts while the program holds the lock": with_the_lock,
    "a connection chosen by its socket, then a put": select("put"),
    "a connection chosen by its socket, then a get": select("get"),
    "a connection chosen by its socket that is not open": select_none,
    "connections chosen by their sockets in two threads": select_in_two_threads,
}


def integration(server, library, plugin, tls_built):
    failures = []
    if tls_built == "1" and shutil.which("openssl") is None:
        print("openssl is not available: skipping")
        return 77
    with tempfile.TemporaryDirectory(prefix="uda-put-connection-") as temporary:
        root = Path(temporary)
        if tls_built == "1":
            make_certificates(root)
        for tls in (False, True) if tls_built == "1" else (False,):
            for number, (name, steps) in enumerate(CASES.items()):
                session = Session(server, library, plugin, root, f"{'tls' if tls else 'plain'}-{number}", tls)
                try:
                    try:
                        steps(session, tls)
                    except AssertionError as failure:
                        failures.append(name)
                        print(f"FAILED: {'TLS' if tls else 'plain'}, {name}: {failure}")
                    session.finish()
                    if name not in failures:
                        print(f"ok: {'TLS' if tls else 'plain'}, {name}")
                except (AssertionError, BrokenPipeError) as failure:
                    failures.append(name)
                    print(f"FAILED: {'TLS' if tls else 'plain'}, {name}: {failure}")
    return 1 if failures else 0


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        sys.exit(integration(*sys.argv[1:5]))
