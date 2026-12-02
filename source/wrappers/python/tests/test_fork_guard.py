"""Run with pytest and PyUDA installed.

    python -m pytest source/wrappers/python/tests/test_fork_guard.py

Set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to enable the live tests.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from functools import partial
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
_START_METHODS = ('spawn', pytest.param('fork', marks=_REQUIRES_FORK))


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
        lambda: pyuda.Client.server,
        lambda: pyuda.Client.port,
        lambda: _set_endpoint('127.0.0.1', 12345),
        lambda: setattr(pyuda.Client, 'port', 12345),
        lambda: pyuda.Client.get_property(pyuda.Properties.META),
        lambda: pyuda.Client.set_property(pyuda.Properties.META, True),
        pyuda.Client.close_connection,
        pyuda.Client.reset_connection,
        cpyuda.get_server_protocol_version,
        cpyuda.get_server_uuid,
    ):
        _assert_guard(operation)
    assert cpyuda.get_build_date()


def _fork_after_initialization():
    client = pyuda.Client()
    # The endpoint getter alone must establish ownership.
    port = pyuda.Client.port
    _run_fork_worker(_check_inherited_client, client)
    assert pyuda.Client.port == port
    client.reset_connection()
    _run_fork_worker(_check_inherited_client, client)


def _check_worker_initialization(client):
    _set_endpoint('127.0.0.1', 12345)
    client.set_property(pyuda.Properties.META, True)
    assert client.get_property(pyuda.Properties.META)
    assert pyuda.Client.port == 12345
    host = os.environ.get('PYUDA_TEST_SERVER')
    port = os.environ.get('PYUDA_TEST_PORT')
    if host and port:
        client.set_property(pyuda.Properties.META, False)
        _set_endpoint(host, port)
        assert client.get('help::help()').str


def _fork_before_initialization():
    client = pyuda.Client()
    assert int(cpyuda.Handle(-1)) == -1
    _run_fork_worker(_check_worker_initialization, client)
    assert not client.get_property(pyuda.Properties.META)


class _GuardedNode:
    def name(self):
        return 'root'

    def data(self):
        return {}

    def children(self):
        # Use the real PID guard without requiring a server or a tree plugin.
        cpyuda.get_server_port()
        return []


def _check_uncached_children(tree):
    for _ in range(2):
        _assert_guard(lambda: tree.children)


def _fork_with_uncached_tree(wrapper):
    cpyuda.get_server_port()
    tree_type = {'capnp': Tree, 'structured': pyuda.StructuredData}[wrapper]
    tree = tree_type(_GuardedNode())
    _run_fork_worker(_check_uncached_children, tree)
    assert tree.children == []


def _close_connection(listener):
    with listener.accept()[0]:
        pass


@contextmanager
def _loopback_listener():
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        listener.listen()
        yield listener


def _probe_success():
    _set_endpoint(os.environ['UDA_HOST'], os.environ['UDA_PORT'])
    assert pyuda.Client.test_connection(timeout=5) is True


def _probe_closed_connection():
    with _loopback_listener() as listener, ThreadPoolExecutor(max_workers=1) as executor:
        _set_endpoint(*listener.getsockname())
        listener.settimeout(5)
        closed = executor.submit(_close_connection, listener)
        assert pyuda.Client.test_connection(timeout=5) is False
        closed.result()


def _probe_timeout():
    with _loopback_listener() as listener:
        _set_endpoint(*listener.getsockname())
        # Let the TCP handshake complete without answering any UDA requests.
        with pytest.raises(TimeoutError):
            pyuda.Client.test_connection(timeout=3)
        listener.settimeout(1)
        _close_connection(listener)


def _exit_without_result(_server, _port, _sender, *, status):
    if status != 0:
        os._exit(status)


def _probe_without_result(status):
    from pyuda import _client

    _client._send_connection_result = partial(_exit_without_result, status=int(status))
    _set_endpoint('127.0.0.1', 12345)
    assert pyuda.Client.test_connection(timeout=5) is False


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
    'fork-with-uncached-tree': _fork_with_uncached_tree,
    'probe-success': _probe_success,
    'probe-closed-connection': _probe_closed_connection,
    'probe-timeout': _probe_timeout,
    'probe-without-result': _probe_without_result,
    'query-version': _query_version,
    'query-info': _query_info,
    'live-requests': _live_requests,
}


def _run_scenario(scenario, *args, start_method=None, env=None):
    command = [sys.executable, str(Path(__file__).resolve())]
    if start_method is not None:
        command.extend(['--start-method', start_method])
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


@pytest.mark.parametrize('start_method', _START_METHODS)
@pytest.mark.parametrize('scenario', ('probe-closed-connection', 'probe-timeout'))
def test_connection_probe_failures(start_method, scenario):
    _run_scenario(scenario, start_method=start_method)


@pytest.mark.parametrize('start_method', _START_METHODS)
@pytest.mark.parametrize('status', ('0', '7'), ids=('clean-exit', 'abnormal-exit'))
def test_connection_probe_without_result(start_method, status):
    _run_scenario('probe-without-result', status, start_method=start_method)


@pytest.mark.parametrize('scenario', ('query-version', 'query-info'))
def test_class_queries_before_client_creation(scenario, live_server_env):
    _run_scenario(scenario, env=live_server_env)


def test_live_requests_and_inherited_result(live_server_env):
    _run_scenario('live-requests', env=live_server_env)


@pytest.mark.parametrize('start_method', _START_METHODS)
def test_connection_probe_success(start_method, live_server_env):
    _run_scenario('probe-success', start_method=start_method, env=live_server_env)


@pytest.mark.parametrize('mode', ('-c', '-'), ids=('command', 'stdin'))
def test_connection_probe_from_interpreter(mode, live_server_env):
    script = 'from pyuda import Client\nassert Client.test_connection(timeout=5) is True\n'
    command = [sys.executable, '-c', script] if mode == '-c' else [sys.executable, '-']
    result = subprocess.run(command, input=script if mode == '-' else None, env=live_server_env,
                            capture_output=True, text=True, timeout=10)
    assert result.returncode == 0, result.stdout + result.stderr


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--start-method', choices=multiprocessing.get_all_start_methods())
    parser.add_argument('scenario', choices=_SCENARIOS)
    parser.add_argument('args', nargs='*')
    options = parser.parse_args()

    if options.start_method is not None:
        multiprocessing.set_start_method(options.start_method)
    _SCENARIOS[options.scenario](*options.args)
    if options.start_method is not None:
        assert multiprocessing.get_start_method() == options.start_method
    assert not multiprocessing.active_children()
