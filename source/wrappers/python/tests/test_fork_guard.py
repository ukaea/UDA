"""Run with pytest and PyUDA installed.

    python -m pytest source/wrappers/python/tests/test_fork_guard.py

Set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to enable the live tests.
"""

import argparse
import multiprocessing
import os
from pathlib import Path
import socket
import subprocess
import sys

import cpyuda
import pytest

import pyuda
from pyuda._tree import Tree


_HAS_FORK = 'fork' in multiprocessing.get_all_start_methods()
_REQUIRES_FORK = pytest.mark.skipif(not _HAS_FORK, reason='requires fork')


def _set_endpoint(server, port):
    pyuda.Client.server = server
    pyuda.Client.port = int(port)


def _assert_guard(operation):
    with pytest.raises(pyuda.ClientException, match="'spawn'.*'fork'"):
        operation()


def _run_fork_worker(target, *args):
    worker = multiprocessing.get_context('fork').Process(target=target, args=args)
    worker.start()
    try:
        worker.join(10)
        assert worker.exitcode == 0, f'Forked worker exit status: {worker.exitcode}'
    finally:
        if worker.is_alive():
            worker.kill()
            worker.join()
        worker.close()


def _check_inherited_client(inherited):
    new = pyuda.Client()
    for client in (inherited, new):
        _assert_guard(lambda: client.get('help::help()'))
        _assert_guard(lambda: client.get_batch(['help::help()'], ''))
    for operation in (
        lambda: cpyuda.put_data(b'help::help()'),
        pyuda.Client.close_connection,
        pyuda.Client.reset_connection,
        cpyuda.get_server_protocol_version,
        cpyuda.get_server_uuid,
    ):
        _assert_guard(operation)
    assert cpyuda.get_build_date()
    # Configuration does not touch the connection, so it stays available in the child.
    _set_endpoint('127.0.0.1', 12345)
    assert pyuda.Client.port == 12345
    pyuda.Client.set_property(pyuda.Properties.META, True)
    assert pyuda.Client.get_property(pyuda.Properties.META)
    pyuda.Client.set_property(pyuda.Properties.META, False)


def _fork_after_initialization():
    client = pyuda.Client()
    # Closing connections uses the native client, so it establishes ownership (no server needed).
    pyuda.Client.close_connection()
    port = pyuda.Client.port
    _run_fork_worker(_check_inherited_client, client)
    assert pyuda.Client.port == port
    client.reset_connection()
    _run_fork_worker(_check_inherited_client, client)


def _check_worker_initialization(client):
    # Configuration made in the parent is visible, and the worker may reconfigure it.
    assert pyuda.Client.port == 12345
    assert client.get_property(pyuda.Properties.META)
    client.set_property(pyuda.Properties.META, False)
    _set_endpoint('127.0.0.1', 23456)
    assert pyuda.Client.port == 23456
    # The first connection-using call claims ownership for this worker.
    pyuda.Client.close_connection()
    host = os.environ.get('PYUDA_TEST_SERVER')
    port = os.environ.get('PYUDA_TEST_PORT')
    if host and port:
        _set_endpoint(host, port)
        assert client.get('help::help()').str


def _fork_before_initialization():
    # Configure in the parent, then fork: workers connect, the parent never has.
    _set_endpoint('127.0.0.1', 12345)
    client = pyuda.Client()
    client.set_property(pyuda.Properties.META, True)
    assert int(cpyuda.Handle(-1)) == -1
    _run_fork_worker(_check_worker_initialization, client)
    assert client.get_property(pyuda.Properties.META)
    assert pyuda.Client.port == 12345


def _check_pool_worker(_):
    assert pyuda.Client.port == 12345
    pyuda.Client.close_connection()
    return os.getpid()


def _fork_pool_configured_in_parent():
    _set_endpoint('127.0.0.1', 12345)
    with multiprocessing.get_context('fork').Pool(2) as pool:
        assert len(set(pool.map(_check_pool_worker, range(4)))) >= 1
    # The parent was never an owner, so it can still connect after the pool is gone.
    pyuda.Client.close_connection()


class _GuardedNode:
    def name(self):
        return 'root'

    def data(self):
        return {}

    def children(self):
        # Use the real PID guard without requiring a server or a tree plugin.
        cpyuda.get_server_protocol_version()
        return []


def _check_uncached_children(tree):
    for _ in range(2):
        _assert_guard(lambda: tree.children)


def _fork_with_uncached_tree(wrapper):
    cpyuda.get_server_protocol_version()
    tree_type = {'capnp': Tree, 'structured': pyuda.StructuredData}[wrapper]
    tree = tree_type(_GuardedNode())
    _run_fork_worker(_check_uncached_children, tree)
    assert tree.children == []


def _probe_success():
    _set_endpoint(os.environ['UDA_HOST'], os.environ['UDA_PORT'])
    assert pyuda.Client.test_connection(timeout=5) is True


def _probe_closed_port():
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        host, port = sock.getsockname()
    # Nothing listens on the port now: connection refused
    _set_endpoint(host, port)
    assert pyuda.Client.test_tcp_connection(timeout=5) is False


def _query_version():
    assert pyuda.Client.query_server_version()


def _query_info():
    info = pyuda.Client.query_server_info()
    assert info['software_version']
    assert info['protocol_version'] > 0
    assert info['server'] == os.environ['UDA_HOST']
    assert info['port'] == int(os.environ['UDA_PORT'])


_live_result = None


def _release_inherited_result():
    global _live_result
    _assert_guard(lambda: _live_result.str)
    unraisable = []
    sys.unraisablehook = unraisable.append
    _live_result = None
    assert not unraisable


def _live_requests():
    global _live_result
    first = pyuda.Client()
    second = pyuda.Client()
    _live_result = first.get('help::help()')
    assert second.get_batch(['help::help()'], '')[0].str
    if _HAS_FORK:
        _run_fork_worker(_release_inherited_result)
    assert _live_result.str


_SCENARIOS = {
    'fork-after-initialization': _fork_after_initialization,
    'fork-before-initialization': _fork_before_initialization,
    'fork-pool-configured-in-parent': _fork_pool_configured_in_parent,
    'fork-with-uncached-tree': _fork_with_uncached_tree,
    'probe-success': _probe_success,
    'probe-closed-port': _probe_closed_port,
    'query-version': _query_version,
    'query-info': _query_info,
    'live-requests': _live_requests,
}


def _run_scenario(scenario, *args, env=None):
    command = [sys.executable, str(Path(__file__).resolve())]
    command.extend([scenario, *args])
    result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=25)
    assert result.returncode == 0, result.stdout + result.stderr


@pytest.fixture
def live_server_env():
    host = os.environ.get('PYUDA_TEST_SERVER')
    port = os.environ.get('PYUDA_TEST_PORT')
    if not (host and port):
        pytest.skip('set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to a running UDA server')
    return dict(os.environ, UDA_HOST=host, UDA_PORT=port)


@_REQUIRES_FORK
def test_fork_after_initialization():
    _run_scenario('fork-after-initialization')


@_REQUIRES_FORK
def test_fork_before_initialization():
    _run_scenario('fork-before-initialization')


@_REQUIRES_FORK
@pytest.mark.parametrize('wrapper', ('capnp', 'structured'))
def test_inherited_tree_children_remain_guarded(wrapper):
    _run_scenario('fork-with-uncached-tree', wrapper)


@_REQUIRES_FORK
def test_fork_pool_configured_in_parent():
    _run_scenario('fork-pool-configured-in-parent')


def test_connection_probe_closed_port():
    _run_scenario('probe-closed-port')


def test_connection_probe_timeout(monkeypatch):
    def black_hole(address, timeout=None):
        raise socket.timeout('timed out')

    monkeypatch.setattr(socket, 'create_connection', black_hole)
    with pytest.raises(TimeoutError, match='timed out after 2.00 seconds'):
        pyuda.Client.test_tcp_connection(timeout=2)


@pytest.mark.parametrize('scenario', ('query-version', 'query-info'))
def test_class_queries_before_client_creation(scenario, live_server_env):
    _run_scenario(scenario, env=live_server_env)


def test_live_requests_and_inherited_result(live_server_env):
    _run_scenario('live-requests', env=live_server_env)


def test_connection_probe_success(live_server_env):
    _run_scenario('probe-success', env=live_server_env)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('scenario', choices=_SCENARIOS)
    parser.add_argument('args', nargs='*')
    options = parser.parse_args()

    _SCENARIOS[options.scenario](*options.args)
    assert not multiprocessing.active_children()
