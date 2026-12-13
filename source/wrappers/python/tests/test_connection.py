"""Client.test_connection (a real UDA request from a fresh interpreter) and Client.test_tcp_connection (TCP only).

Run with pytest and PyUDA installed; the live tests need PYUDA_TEST_SERVER and PYUDA_TEST_PORT (see conftest.py).
"""

import os
import socket
import time

import pytest

import pyuda


@pytest.fixture(scope='session')
def live_server():
    # Same contract as the live_server fixture of the CI hardening branch's conftest.py (this base has none yet)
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


def test_connection_start_up_is_not_counted_against_the_timeout(live_server, endpoint, tmp_path, monkeypatch):
    # Make the helper interpreter take 5 seconds to start; the timeout is 3 seconds, which only the request is given
    (tmp_path / 'sitecustomize.py').write_text('import time\ntime.sleep(5)\n')
    existing = os.environ.get('PYTHONPATH')
    monkeypatch.setenv('PYTHONPATH', str(tmp_path) + (os.pathsep + existing if existing else ''))
    pyuda.Client.server, pyuda.Client.port = live_server
    started = time.monotonic()
    assert pyuda.Client.test_connection(timeout=3) is True
    assert time.monotonic() - started >= 5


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
