"""A client that asked for TLS keeps using it for every connection it opens to that server, until it sets a host again.

Each scenario is a list of steps for one client process and a plan for the connections it makes: every connection is
either given to a real server, or its first byte is recorded and it is closed. A TLS connection starts with a handshake
record (0x16); a plain one starts with the length of an XDR record.

usage: reconnect.py <uda_server> <client library> <testplugin library>
Exit status 77 (skipped) when the openssl command is not available to make the test certificates.
"""
from concurrent.futures import ThreadPoolExecutor
import ctypes
import itertools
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

from server_integration import make_certificates

SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)
REQUEST = "TESTPLUGIN::test1()"
HOST, TLS_HOST = "127.0.0.1", "SSL://127.0.0.1"
EXPIRED = ("sleep", 2.2)    # the client takes a connection to be dead 2 seconds before its timeout of 4
SERVE, RECORD = "serve", "record"


def client(library, steps):
    """Carries out the steps, and prints the error code of each get and each name reported by the host accessor"""
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPI.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    uda.putIdamServerHost.argtypes = [ctypes.c_char_p]
    uda.putIdamServer.argtypes = [ctypes.c_char_p, ctypes.c_int]
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamServerHost.restype = ctypes.c_char_p
    results = []
    other_thread = ThreadPoolExecutor(1)

    def get():
        handle = uda.idamGetAPI(REQUEST.encode(), b"")
        return 0 if handle >= 0 and uda.getIdamErrorCode(handle) == 0 else 1
    for step, *arguments in json.loads(steps):
        if step == "get":
            results.append(get())
        elif step == "get in the other thread":
            results.append(other_thread.submit(get).result())
        elif step == "open files":    # they take the numbers of closed sockets
            files = [os.open(f"{arguments[0]}-{i}", os.O_RDWR | os.O_CREAT) for i in range(16)]
        elif step == "bytes in the files":
            results.append(sum(os.fstat(file).st_size for file in files))
        elif step == "host":
            uda.putIdamServerHost(arguments[0].encode())
        elif step == "port":
            uda.putIdamServerPort(arguments[0])
        elif step == "server":
            uda.putIdamServer(arguments[0].encode(), arguments[1])
        elif step == "name":
            results.append(uda.getIdamServerHost().decode())
        elif step == "close":
            uda.closeAllConnections()
        elif step == "sleep":
            time.sleep(arguments[0])
        elif step == "set the host during the next get":
            delay, name, port = arguments
            threading.Timer(delay, lambda: uda.putIdamServer(name.encode(), port)).start()
        elif step == "gets while the host is set":
            count, *names = arguments
            done = threading.Event()

            def keep_setting():
                while not done.is_set():
                    for name in names:
                        uda.putIdamServerHost(name.encode())
            setter = threading.Thread(target=keep_setting)
            setter.start()
            for _ in range(count):
                uda.idamGetAPI(REQUEST.encode(), b"")
            done.set()
            setter.join()
    print(json.dumps(results))


class Endpoint:
    """A port that treats its connections as planned, the last way for all that follow. `kinds` says what each one was"""

    def __init__(self, server, env, plan, bound=None):
        self.server, self.env, self.plan = server, env, plan
        self.listener = bound or socket.socket()
        if bound is None:
            self.listener.bind((HOST, 0))
        self.listener.listen(8)
        self.port = self.listener.getsockname()[1]
        self.processes, self.kinds = [], []
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                connection = self.listener.accept()[0]
            except OSError:
                return
            with connection:
                connection.settimeout(20 * SCALE)
                try:
                    first = connection.recv(1, socket.MSG_PEEK)
                except OSError:
                    first = b""
                action = self.plan[min(len(self.kinds), len(self.plan) - 1)]
                self.kinds.append("none" if not first else "tls" if first == b"\x16" else "plain")
                if action == SERVE:
                    self.processes.append(subprocess.Popen([self.server], env=self.env, stdin=connection,
                                                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))

    def stop_listening(self):
        try:
            self.listener.shutdown(socket.SHUT_RDWR)    # on Linux this ends the accept() in progress
        except OSError:
            pass
        self.listener.close()

    def finish(self):
        self.stop_listening()
        for process in self.processes:
            try:
                process.wait(timeout=15 * SCALE)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def closed_port():
    """A port on which nothing listens: bound for as long as the returned socket is open"""
    holder = socket.socket()
    holder.bind((HOST, 0))
    return holder, holder.getsockname()[1]


class Site:
    def __init__(self, server, library, plugin, root):
        self.server, self.library, self.root = server, library, root
        self.base = {key: value for key, value in os.environ.items()
                     if not key.startswith("UDA_") and key != "LD_PRELOAD"}
        paths = sorted({str(path.parent) for path in Path(server).resolve().parents[2].rglob("*.so")})
        self.base["LD_LIBRARY_PATH"] = ":".join(paths + [p for p in os.environ.get("LD_LIBRARY_PATH", "").split(":") if p])
        configuration = root / "plugins.conf"
        configuration.write_text(f"TESTPLUGIN,function,testplugin,{Path(plugin).name},*,1,1,1,Test,TESTPLUGIN::test1()\n")
        self.base.update(UDA_LOG_LEVEL="ERROR", UDA_LOG_MODE="a", UDA_LANDLOCK="false", UDA_LOG=str(root) + "/")
        self.server_env = dict(self.base, UDA_PLUGIN_DIR=str(Path(plugin).parent), UDA_PLUGIN_CONFIG=str(configuration))
        self.tls_env = dict(self.server_env, UDA_SERVER_TLS_MODE="mutual", UDA_SERVER_TLS_CERT=str(root / "srv.pem"),
                            UDA_SERVER_TLS_KEY=str(root / "srv.key"), UDA_SERVER_TLS_CA_CERT=str(root / "ca.pem"))
        self.certificates = {"UDA_CLIENT_TLS_CERT": str(root / "cli.pem"), "UDA_CLIENT_TLS_KEY": str(root / "cli.key"),
                             "UDA_CLIENT_TLS_CA_CERT": str(root / "ca.pem")}

    def tls(self, *plan):
        return Endpoint(self.server, self.tls_env, plan or (SERVE,))

    def plain(self, *plan):
        return Endpoint(self.server, self.server_env, plan or (SERVE,))

    def run(self, steps, certificates=True, **env):
        full = dict(self.base, UDA_TIMEOUT="4", UDA_MAX_SOCKET_DELAY="0", UDA_MAX_SOCKET_ATTEMPTS="1",
                    UDA_CLIENT_HOSTS_CONFIG=str(self.root / "no-hosts.cfg"))
        full.update(self.certificates if certificates else {})
        if "LD_PRELOAD" in os.environ:    # see server_integration.py
            full["LD_PRELOAD"] = os.environ["LD_PRELOAD"]
        full.update({key: str(value) for key, value in env.items()})
        done = subprocess.run([sys.executable, __file__, "--client", self.library, json.dumps(steps)], env=full,
                              capture_output=True, text=True, timeout=90 * SCALE)
        assert done.returncode == 0, done.stdout + done.stderr
        return json.loads(done.stdout.strip().splitlines()[-1])


# Each scenario returns (what the client saw, what it should have seen), (the connections made, those expected), ...

def expired(site):
    end = site.tls()
    seen = site.run([("host", TLS_HOST), ("port", end.port), ("get",), ("name",), EXPIRED, ("get",), ("name",)])
    return [end], (seen, [0, HOST, 0, HOST]), (end.kinds, ["tls", "tls"])


def expired_plain_listener(site):
    end = site.tls(SERVE, RECORD)
    seen = site.run([("host", TLS_HOST), ("port", end.port), ("get",), EXPIRED, ("get",), ("get",)])
    return [end], (seen, [0, 1, 1]), (end.kinds, ["tls", "tls", "tls"])


def host_from_environment(site):
    end = site.tls(SERVE, RECORD)
    seen = site.run([("get",), EXPIRED, ("get",)], UDA_HOST=TLS_HOST, UDA_PORT=end.port)
    return [end], (seen, [0, 1]), (end.kinds, ["tls", "tls"])


def failed_first_connection(site):
    end = site.tls(RECORD)
    seen = site.run([("server", TLS_HOST, end.port), ("get",), ("get",)])
    return [end], (seen, [1, 1]), (end.kinds, ["tls", "tls"])


def closed_by_the_client(site):
    end = site.tls(SERVE, SERVE, RECORD)
    seen = site.run([("host", TLS_HOST), ("port", end.port), ("get",), ("close",), ("get",), ("close",), ("get",)])
    return [end], (seen, [0, 0, 1]), (end.kinds, ["tls", "tls", "tls"])


def only_the_port_changes(site):
    first, second = site.tls(), site.tls(RECORD)
    seen = site.run([("host", TLS_HOST), ("port", first.port), ("get",), ("port", second.port), ("get",)])
    return [first, second], (seen, [0, 1]), (first.kinds, ["tls"]), (second.kinds, ["tls"])


def host_list(site):
    """The entry is used again, with its port and certificates, after the connection has expired"""
    end = site.tls(SERVE, SERVE)
    hosts = site.root / "hosts.cfg"
    hosts.write_text(f"hostName {HOST}\nhostAlias secure\nport {end.port}\ncertificate {site.root / 'cli.pem'}\n"
                     f"privateKey {site.root / 'cli.key'}\nCA-Certificate {site.root / 'ca.pem'}\n")
    seen = site.run([("host", "secure"), ("get",), EXPIRED, ("get",)], certificates=False, UDA_CLIENT_HOSTS_CONFIG=hosts)
    return [end], (seen, [0, 0]), (end.kinds, ["tls", "tls"])


def host_list_with_two_entries(site):
    """Two entries for one address: the plain one, listed first, must not take over from the one that was chosen"""
    plain, end = site.plain(RECORD), site.tls(SERVE, RECORD)
    hosts = site.root / "two-hosts.cfg"
    hosts.write_text(f"hostName {HOST}\nhostAlias open\nport {plain.port}\n"
                     f"hostName SSL://{HOST}\nhostAlias secure\nport {end.port}\n")
    seen = site.run([("host", "secure"), ("get",), EXPIRED, ("get",)], UDA_CLIENT_HOSTS_CONFIG=hosts)
    return [plain, end], (seen, [0, 1]), (plain.kinds, []), (end.kinds, ["tls", "tls"])


def second_host(site):
    end = site.tls(SERVE, RECORD)
    holder, port = closed_port()
    with holder:
        seen = site.run([("get",), ("name",), EXPIRED, ("get",)], UDA_HOST="localhost", UDA_PORT=port, UDA_HOST2=TLS_HOST,
                        UDA_PORT2=end.port)
    return [end], (seen, [0, HOST, 1]), (end.kinds, ["tls", "tls"])


def hosts_change_places(site):
    """When the second host answers, the two change places: what was asked for each goes with it"""
    second = site.plain()
    holder, port = closed_port()
    ends = []

    def swap():    # once the second host has answered, stop it and start the first
        while not second.processes:
            time.sleep(0.05)
        second.stop_listening()
        ends.append(Endpoint(site.server, site.tls_env, (RECORD,), bound=holder))
    thread = threading.Thread(target=swap)
    thread.start()
    seen = site.run([("get",), EXPIRED, ("get",)], UDA_HOST=TLS_HOST, UDA_PORT=port, UDA_HOST2="localhost",
                    UDA_PORT2=second.port)
    thread.join()
    return [second, *ends], (seen, [0, 1]), (second.kinds, ["plain"]), (ends[0].kinds, ["tls"])


def listed_host_after_a_failure(site):
    """The name may be written in another case than in the list"""
    end = site.tls(RECORD)
    hosts = site.root / "case-hosts.cfg"
    hosts.write_text(f"hostName SSL://localhost\nport {end.port}\n")
    seen = site.run([("host", "LocalHost"), ("get",), ("get",)], UDA_CLIENT_HOSTS_CONFIG=hosts)
    return [end], (seen, [1, 1]), (end.kinds, ["tls", "tls"])


def listed_host_set_again(site):
    """Setting the same listed host before every request does not cost a connection each time"""
    end = site.tls()
    hosts = site.root / "again-hosts.cfg"
    hosts.write_text(f"hostName SSL://{HOST}\nport {end.port}\n")
    seen = site.run([("host", HOST), ("get",), ("host", HOST), ("get",), ("server", HOST, end.port), ("get",)],
                    UDA_CLIENT_HOSTS_CONFIG=hosts)
    return [end], (seen, [0, 0, 0]), (end.kinds, ["tls"])


def set_again_without(site):
    """Setting the host again without the prefix drops the request, for another port and for the same one"""
    first, second = site.tls(SERVE), site.plain()
    seen = site.run([("host", TLS_HOST), ("port", first.port), ("get",), ("host", HOST), ("port", second.port), ("get",),
                     EXPIRED, ("get",)])
    third = site.tls(SERVE, RECORD)
    also = site.run([("host", TLS_HOST), ("port", third.port), ("get",), ("host", HOST), ("get",)])
    return ([first, second, third], (seen, [0, 0, 0]), (first.kinds, ["tls"]), (second.kinds, ["plain", "plain"]),
            (also, [0, 1]), (third.kinds, ["tls", "plain"]))


def back_and_forth(site):
    tls, plain = site.tls(), site.plain()
    to_tls, to_plain = [("server", TLS_HOST, tls.port), ("get",)], [("server", HOST, plain.port), ("get",)]
    seen = site.run(to_plain + to_tls + to_plain + to_tls + [("close",)] + to_plain + [("close",)] + to_tls)
    return [tls, plain], (seen, [0] * 6), (tls.kinds, ["tls"] * 3), (plain.kinds, ["plain"] * 3)


def open_plain_connection_is_not_used(site):
    """A connection opened in plain earlier is not one to use when TLS was asked for, though the address is the same"""
    end = site.plain(SERVE, RECORD)
    holder, port = closed_port()
    with holder:
        seen = site.run([("server", HOST, end.port), ("get",), ("server", TLS_HOST, port), ("get",), ("port", end.port),
                         ("get",)])
    return [end], (seen, [0, 1, 1]), (end.kinds, ["plain", "tls"])


def every_way_to_ask(site):
    """Each way to ask for TLS, for the first and the second host, after a failure and after a session that expired"""
    ways = {"prefix": (TLS_HOST, None), "listed by name": (HOST, HOST), "listed by alias": ("secure", HOST),
            "listed with the prefix": (HOST, TLS_HOST)}

    def run(case):
        way, position, event = case
        name, listed = ways[way]
        end = site.tls(RECORD if event == "failure" else SERVE)
        hosts = site.root / ("-".join(case).replace(" ", "-") + ".cfg")
        # The port and the certificates come from the list too, when there is an entry
        hosts.write_text("" if listed is None else
                         f"hostName {listed}\nhostAlias secure\nport {end.port}\n"
                         f"certificate {site.root / 'cli.pem'}\nprivateKey {site.root / 'cli.key'}\n"
                         f"CA-Certificate {site.root / 'ca.pem'}\n")
        holder, closed = closed_port()
        with holder:
            port = end.port if listed is None else closed
            where = {"UDA_HOST": name, "UDA_PORT": port}
            if position == "second host":
                where = {"UDA_HOST": "localhost", "UDA_PORT": closed, "UDA_HOST2": name, "UDA_PORT2": port}
            steps = [("get",), ("get",), ("get",)] if event == "failure" else [("get",), EXPIRED, ("get",)]
            seen = site.run(steps, certificates=listed is None, UDA_CLIENT_HOSTS_CONFIG=hosts, **where)
        wanted = [1, 1, 1] if event == "failure" else [0, 0]
        return end, ((case, seen, end.kinds), (case, wanted, ["tls"] * len(wanted)))

    cases = itertools.product(ways, ("first host", "second host"), ("failure", "expiry"))
    with ThreadPoolExecutor(8) as pool:    # most of the time is spent waiting
        ends, checks = zip(*pool.map(run, cases))
    return [ends, *checks]


def listed_plain_host(site):
    """The alias and the port of an entry without TLS hold after a session has ended too"""
    end = site.plain()
    hosts = site.root / "plain-hosts.cfg"
    hosts.write_text(f"hostName localhost\nhostAlias open\nport {end.port}\n")
    seen = site.run([("host", "open"), ("get",), EXPIRED, ("get",), ("host", "open"), ("get",)],
                    UDA_CLIENT_HOSTS_CONFIG=hosts, UDA_CLIENT_TLS_MODE="off")
    return [end], (seen, [0, 0, 0]), (end.kinds, ["plain"] * 3)


def set_by_another_thread(site):
    """Another thread sets the host, always with the prefix, while connections are opened: none of them is plain"""
    end = site.tls(RECORD)
    site.run([("server", TLS_HOST, end.port), ("gets while the host is set", 300, TLS_HOST, TLS_HOST.lower())])
    return [end], (sorted(set(end.kinds)), ["tls"]), (len(end.kinds), 300)


def set_during_the_change_to_the_second_host(site):
    """A host set while the client is still trying the first one is used next, and does not become the second host"""
    second, new = site.plain(), site.tls()
    holder, port = closed_port()
    with holder:
        # With a delay of up to 2 seconds, the 15 attempts at the first host take longer than the timer
        seen = site.run([("set the host during the next get", 0.5, TLS_HOST, new.port), ("get",), ("get",)],
                        UDA_HOST="localhost", UDA_PORT=port, UDA_HOST2=HOST, UDA_PORT2=second.port,
                        UDA_MAX_SOCKET_DELAY="2", UDA_MAX_SOCKET_ATTEMPTS="15")
    return [second, new], (seen, [0, 0]), (second.kinds, ["plain"]), (new.kinds, ["tls"])


def closed_socket_is_not_written_to(site):
    """The number of a socket that closeAllConnections() has closed may be that of a file of the program by the next get"""
    ends, checks = [], []
    for name, make, kind in ((TLS_HOST, site.tls, "tls"), (HOST, site.plain, "plain")):
        for then in ([EXPIRED], [], ["other host"], ["other host", EXPIRED]):
            end, other = make(), site.plain()
            ends += [end, other]
            steps = [("server", "localhost", other.port) if step == "other host" else step for step in then]
            seen = site.run([("server", name, end.port), ("get",), ("close",), ("open files", str(site.root / f"file-{len(ends)}")),
                             *steps, ("get",), ("bytes in the files",)])
            moved = "other host" in then
            checks.append(((kind, then, seen, end.kinds, other.kinds),
                           (kind, then, [0, 0, 0], [kind] * (1 if moved else 2), ["plain"] if moved else [])))
    return [ends, *checks]


def no_return_to_the_previous_server(site):
    """After TLS is asked for, no request of any thread is answered by the server before it, also if the new one fails"""
    ends, checks = [], []
    here, there = ("get",), ("get in the other thread",)
    for before, after in (([here], [here, here]), ([here, there], [there, here, here]), ([there, here], [here, there, here])):
        for action, result in ((RECORD, 1), (SERVE, 0)):
            old, new = site.plain(), site.tls(action)
            ends += [old, new]
            seen = site.run([("server", HOST, old.port), *before, ("server", TLS_HOST, new.port), *after])
            case = (action, before, after)
            checks.append(((case, seen, len(old.kinds), set(new.kinds)),
                           (case, [0] * len(before) + [result] * len(after), 1, {"tls"})))
    return [ends, *checks]


def threads_keep_their_plain_servers(site):
    """Without TLS, two threads that have each used a server of their own go on with it, on the same connections"""
    first, second = site.plain(), site.plain()
    here, there = [("get",), ("name",)], [("get in the other thread",), ("name",)]
    seen = site.run([("server", HOST, first.port), *here, ("server", "localhost", second.port), *there, *here, *there, *here])
    return ([first, second], (seen, [0, HOST, 0, "localhost", 0, HOST, 0, "localhost", 0, HOST]), (first.kinds, ["plain"]),
            (second.kinds, ["plain"]))


SCENARIOS = [expired, expired_plain_listener, host_from_environment, failed_first_connection, closed_by_the_client,
             only_the_port_changes, host_list, host_list_with_two_entries, listed_host_after_a_failure,
             listed_host_set_again, second_host, hosts_change_places, set_again_without, back_and_forth,
             open_plain_connection_is_not_used, every_way_to_ask, listed_plain_host,
             set_by_another_thread, set_during_the_change_to_the_second_host,
             closed_socket_is_not_written_to, no_return_to_the_previous_server,
             threads_keep_their_plain_servers]


def main(server, library, plugin, *names):
    if shutil.which("openssl") is None:
        print("openssl is not available: skipping")
        return 77
    failures = 0
    with tempfile.TemporaryDirectory(prefix="uda-tls-reconnect-") as temporary:
        root = Path(temporary)
        make_certificates(root)
        site = Site(server, library, plugin, root)
        for scenario in SCENARIOS:
            if names and scenario.__name__ not in names:
                continue
            endpoints, *checks = scenario(site)
            for endpoint in endpoints:
                endpoint.finish()
            wrong = [f"got {got}, expected {wanted}" for got, wanted in checks if got != wanted]
            failures += bool(wrong)
            print(f"{'FAILED' if wrong else 'ok'}: {scenario.__name__.replace('_', ' ')}", *wrong, sep="\n    ", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        sys.exit(main(*sys.argv[1:]))
