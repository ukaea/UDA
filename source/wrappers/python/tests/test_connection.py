"""Client.test_connection (a real UDA request from a fresh interpreter) and Client.test_tcp_connection (TCP only).

Run with pytest and PyUDA installed; the live tests need PYUDA_TEST_SERVER and PYUDA_TEST_PORT.
"""

import json
import os
import shutil
import socket
import subprocess
import sys
import threading
import time

import pytest

import pyuda


@pytest.fixture(scope='session')
def live_server():
    # Skips unless a UDA server is configured (the same contract as the CI hardening branch's conftest.py fixture)
    host = os.environ.get('PYUDA_TEST_SERVER')
    port = os.environ.get('PYUDA_TEST_PORT')
    if not (host and port):
        pytest.skip('set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to a running UDA server')
    return host, int(port)


@pytest.fixture
def endpoint():
    """Leave the class-level server and port as they were."""
    saved = (pyuda.Client.server, pyuda.Client.port)
    yield
    pyuda.Client.server, pyuda.Client.port = saved


def free_port():
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        return sock.getsockname()[1]


def test_connection_round_trip_succeeds(live_server, endpoint):
    pyuda.Client.server, pyuda.Client.port = live_server
    assert pyuda.Client.test_connection(timeout=30) is True


def test_connection_is_a_request_not_a_tcp_check(endpoint):
    # A listener that accepts the TCP connection but never speaks UDA: the TCP check passes, the round trip must not
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        listener.listen(5)
        pyuda.Client.server, pyuda.Client.port = '127.0.0.1', listener.getsockname()[1]
        assert pyuda.Client.test_tcp_connection(timeout=5) is True
        with pytest.raises(TimeoutError, match='timed out after 3.00 seconds'):
            pyuda.Client.test_connection(timeout=3)


def test_connection_after_the_parent_used_the_native_client(live_server, endpoint):
    pyuda.Client.server, pyuda.Client.port = live_server
    assert pyuda.Client().get('help::help()', '') is not None   # the parent's native client is now in use
    assert pyuda.Client.test_connection(timeout=30) is True       # a fresh interpreter: no fork-guard problem


def test_connection_start_up_is_not_counted_against_the_timeout(live_server, endpoint, monkeypatch):
    # The helper takes 5 seconds to start; the timeout is 3 seconds, which only the request is given
    monkeypatch.setattr('pyuda._client._TEST_CONNECTION_SCRIPT',
                        'import time\ntime.sleep(5)\n' + pyuda._client._TEST_CONNECTION_SCRIPT)
    pyuda.Client.server, pyuda.Client.port = live_server
    started = time.monotonic()
    assert pyuda.Client.test_connection(timeout=3) is True
    assert time.monotonic() - started >= 5


def test_connection_finds_pyuda_made_importable_through_sys_path(live_server, tmp_path):
    # A control: the interpreter running the parent is a bare venv in which pyuda is not importable, so the helper
    # (which runs the same interpreter) finds pyuda only through the sys.path it is given. The parent gets pyuda by
    # sys.path.insert of the directory this test imported it from.
    bare = tmp_path / 'bare'
    subprocess.run([sys.executable, '-m', 'venv', '--without-pip', str(bare)], check=True)
    bare_python = bare / ('Scripts' if os.name == 'nt' else 'bin') / 'python'
    here = os.path.dirname(os.path.dirname(os.path.abspath(pyuda.__file__)))
    env = {k: v for k, v in os.environ.items() if k != 'PYTHONPATH'}
    probe = subprocess.run([str(bare_python), '-c', 'import pyuda'], env=env, capture_output=True, cwd=tmp_path)
    assert probe.returncode != 0, 'pyuda is importable in the bare venv: the control is void'
    script = ('import sys\nsys.path.insert(0, %r)\nimport pyuda\n'
              'pyuda.Client.server, pyuda.Client.port = sys.argv[1], int(sys.argv[2])\n'
              'print("RESULT", pyuda.Client.test_connection(timeout=30))\n' % here)
    result = subprocess.run([str(bare_python), '-c', script, live_server[0], str(live_server[1])], cwd=tmp_path,
                            env=env, capture_output=True, text=True, timeout=120)
    assert 'RESULT True' in result.stdout, result.stdout + result.stderr


def test_connection_does_not_reorder_sys_path_ahead_of_the_stdlib(live_server, tmp_path):
    # D holds pyuda (symlinks) and a stdlib-named queue.py that writes a marker. It is on the parent's sys.path after
    # the standard library, so the parent does not run it; the helper must not run it either.
    bare = tmp_path / 'bare'
    subprocess.run([sys.executable, '-m', 'venv', '--without-pip', str(bare)], check=True)
    bare_python = bare / ('Scripts' if os.name == 'nt' else 'bin') / 'python'
    here = os.path.dirname(os.path.dirname(os.path.abspath(pyuda.__file__)))
    d = tmp_path / 'D'
    d.mkdir()
    marker = tmp_path / 'marker'
    (d / 'queue.py').write_text('open(%r, "w").write("shadowed")\nraise ImportError("shadow")\n' % str(marker))
    (d / 'pyuda').symlink_to(os.path.join(here, 'pyuda'))
    for name in os.listdir(here):
        if name.startswith('cpyuda'):
            (d / name).symlink_to(os.path.join(here, name))
    env = {k: v for k, v in os.environ.items() if k != 'PYTHONPATH'}
    script = ('import sys\nsys.path.append(%r)\nsys.path.append(%r)\nimport pyuda\n'
              'pyuda.Client.server, pyuda.Client.port = sys.argv[1], int(sys.argv[2])\n'
              'print("RESULT", pyuda.Client.test_connection(timeout=30))\n' % (str(d), here))
    result = subprocess.run([str(bare_python), '-c', script, live_server[0], str(live_server[1])], cwd=tmp_path,
                            env=env, capture_output=True, text=True, timeout=120)
    assert 'RESULT True' in result.stdout, result.stdout + result.stderr
    assert not marker.exists()


def test_connection_in_a_frozen_application_is_false(endpoint, monkeypatch):
    monkeypatch.setattr(sys, 'frozen', True, raising=False)
    with pytest.warns(UserWarning, match='frozen'):
        assert pyuda.Client.test_connection(timeout=1) is False


def test_connection_leaves_no_open_pipe(live_server, endpoint, recwarn):
    pyuda.Client.server, pyuda.Client.port = live_server
    assert pyuda.Client.test_connection(timeout=30) is True
    import gc
    gc.collect()
    assert not [w for w in recwarn if issubclass(w.category, ResourceWarning)]


def test_connection_ignores_a_stray_cpyuda_in_the_current_directory(live_server, endpoint, tmp_path, monkeypatch):
    (tmp_path / 'cpyuda.py').write_text('raise SystemExit("the stray cpyuda was run")\n')
    monkeypatch.chdir(tmp_path)
    assert os.getcwd() not in sys.path    # the parent, like the helper, does not look in the current directory
    pyuda.Client.server, pyuda.Client.port = live_server
    assert pyuda.Client.test_connection(timeout=30) is True


def test_connection_without_a_python_interpreter_is_false(endpoint, monkeypatch):
    # A frozen or embedded host whose sys.executable is not Python
    pyuda.Client.server, pyuda.Client.port = '127.0.0.1', free_port()
    monkeypatch.setattr(sys, 'executable', '')
    with pytest.warns(UserWarning, match='needs a Python interpreter'):
        assert pyuda.Client.test_connection(timeout=1) is False
    monkeypatch.setattr(sys, 'executable', '/nonexistent/not-python')
    with pytest.warns(UserWarning, match='could not start'):
        assert pyuda.Client.test_connection(timeout=1) is False


def test_connection_helper_failure_reports_its_stderr(endpoint, monkeypatch):
    monkeypatch.setattr('pyuda._client._TEST_CONNECTION_SCRIPT', 'raise SystemExit("helper exploded")\n')
    with pytest.warns(UserWarning, match='helper exploded'):
        assert pyuda.Client.test_connection(timeout=5) is False


def test_connection_start_up_failure_is_a_timeout(monkeypatch, endpoint):
    monkeypatch.setattr('pyuda._client._TEST_CONNECTION_START_TIMEOUT', 0)
    with pytest.raises(TimeoutError, match='could not start'):
        pyuda.Client.test_connection(timeout=30)


def test_connection_server_down_is_not_success(endpoint):
    pyuda.Client.server, pyuda.Client.port = '127.0.0.1', free_port()
    try:
        assert pyuda.Client.test_connection(timeout=3) is False
    except TimeoutError:
        pass    # the native client was still retrying the refused connection


def test_tcp_connection_open_and_closed_ports(endpoint):
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        listener.listen(5)
        pyuda.Client.server, pyuda.Client.port = '127.0.0.1', listener.getsockname()[1]
        assert pyuda.Client.test_tcp_connection(timeout=5) is True
    assert pyuda.Client.test_tcp_connection(timeout=5) is False


# A get, then test_connection. The listener below closes every connection, so both fail: what counts is how they start
TLS_CLIENT = """
import json, os, sys
sys.path[:] = json.loads(sys.argv[1])
import pyuda
if sys.argv[2]:
    pyuda.Client.server = sys.argv[2]
try:
    pyuda.Client().get("help::help()", "")
except pyuda.UDAException:
    pass
print(json.dumps([pyuda.Client.server, pyuda.Client.test_connection(timeout=60)]))
"""


def start_of_connections(directory, server, entries="", variables={}):
    """What TLS_CLIENT printed, and how each of its connections started: with a TLS handshake or not"""
    certificate, key, hosts = (str(directory / name) for name in ("c.pem", "k.pem", "hosts.cfg"))
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", certificate,
                    "-days", "2", "-subj", "/CN=test"], check=True, capture_output=True)
    os.chmod(key, 0o600)
    kinds = []
    with socket.socket() as listener, socket.socket() as unused:
        for sock in (listener, unused):
            sock.bind(("127.0.0.1", 0))
        listener.listen(8)

        def accept():
            while True:
                try:
                    connection = listener.accept()[0]
                except OSError:
                    return
                with connection:
                    connection.settimeout(20)
                    kinds.append("tls" if connection.recv(1) == b"\x16" else "plain")
        threading.Thread(target=accept, daemon=True).start()
        ports = {"port": listener.getsockname()[1], "closed": unused.getsockname()[1]}
        with open(hosts, "w") as out:
            out.write(entries.format(**ports))
        env = {name: value for name, value in os.environ.items() if not name.startswith("UDA_")}
        env.update(UDA_PORT=str(ports["port"]), UDA_MAX_SOCKET_DELAY="0", UDA_MAX_SOCKET_ATTEMPTS="1",
                   UDA_CLIENT_HOSTS_CONFIG=hosts, UDA_LOG=str(directory) + "/", UDA_CLIENT_TLS_CERT=certificate,
                   UDA_CLIENT_TLS_KEY=key, UDA_CLIENT_TLS_CA_CERT=certificate)
        env.update({name: value.format(**ports) for name, value in variables.items()})
        path = json.dumps([entry or os.getcwd() for entry in sys.path])
        done = subprocess.run([sys.executable, "-c", TLS_CLIENT, path, server], env=env, timeout=120,
                              capture_output=True, text=True)
    assert done.returncode == 0, done.stdout + done.stderr
    name, answer = json.loads(done.stdout.splitlines()[-1])
    return name, answer, kinds


@pytest.fixture(scope="module")
def tls_client(tmp_path_factory):
    """Skips if the client is built without TLS: it then takes the prefix for a part of the name, and connects to nothing.

    This is asked once, with the prefix alone, and not in each case: a client with TLS that does not use it must fail there.
    """
    if shutil.which("openssl") is None:
        pytest.skip("the openssl command makes the test certificate")
    name, _, kinds = start_of_connections(tmp_path_factory.mktemp("tls_client"), "SSL://127.0.0.1")
    if name == "SSL://127.0.0.1" and not kinds:
        pytest.skip("this client is built without TLS")


@pytest.mark.parametrize("server, entries, variables", [
    ("SSL://127.0.0.1", "", {}),
    ("", "", {"UDA_HOST": "SSL://127.0.0.1"}),
    ("", "", {"UDA_HOST": "localhost", "UDA_PORT": "{closed}", "UDA_HOST2": "SSL://127.0.0.1", "UDA_PORT2": "{port}"}),
    ("SSL://other", "hostName 127.0.0.1\nhostAlias other\nport {port}\n", {}),
    ("secure", "hostName 127.0.0.1\nhostAlias open\nport {port}\nhostName SSL://127.0.0.1\nhostAlias secure\nport {port}\n",
     {}),
], ids=["prefix", "environment", "second host", "prefix and alias", "alias of the second entry for a host"])
def test_connection_asks_for_tls_when_the_client_does(tls_client, tmp_path, server, entries, variables):
    _, answer, kinds = start_of_connections(tmp_path, server, entries, variables)
    assert answer is False
    assert kinds == ["tls", "tls"]
