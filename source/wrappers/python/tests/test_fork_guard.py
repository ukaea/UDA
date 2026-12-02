"""Run with PyUDA installed. Set PYUDA_TEST_SERVER and PYUDA_TEST_PORT for live tests."""

from concurrent.futures import ThreadPoolExecutor
import multiprocessing
import os
from pathlib import Path
import socket
import subprocess
import sys
import unittest

import cpyuda
import pyuda


def _set_endpoint(server, port):
    pyuda.Client.server = server
    pyuda.Client.port = int(port)


def _assert_guard(operation):
    with unittest.TestCase().assertRaisesRegex(pyuda.ClientException, "'spawn'.*'fork'"):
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
    _run_fork_worker(_check_worker_initialization, client)
    assert not client.get_property(pyuda.Properties.META)


def _worker_exit(server, port, sender):
    os._exit(int(port))


def _close_connection(listener):
    with listener.accept()[0]:
        pass


def _probe(default_method, outcome, *endpoint):
    multiprocessing.set_start_method(default_method)
    if outcome == 'success':
        _set_endpoint(*endpoint)
        assert pyuda.Client.test_connection(timeout=5) is True
    elif outcome == 'exit':
        from pyuda import _client

        _client._send_connection_result = _worker_exit
        for status in (0, 7):
            _set_endpoint('127.0.0.1', status)
            assert pyuda.Client.test_connection(timeout=5) is False
    else:
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            listener.listen()
            _set_endpoint(*listener.getsockname())
            if outcome == 'timeout':
                # Accept the TCP handshake without answering any UDA requests.
                with unittest.TestCase().assertRaises(TimeoutError):
                    pyuda.Client.test_connection(timeout=3)
                listener.settimeout(1)
                _close_connection(listener)
            else:
                listener.settimeout(5)
                with ThreadPoolExecutor(max_workers=1) as executor:
                    closed = executor.submit(_close_connection, listener)
                    assert pyuda.Client.test_connection(timeout=5) is False
                    closed.result()
    assert multiprocessing.get_start_method() == default_method
    assert not multiprocessing.active_children()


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
    if 'fork' in multiprocessing.get_all_start_methods():
        _run_fork_worker(_release_inherited_result)
    assert _live_result.str


class ForkGuardTests(unittest.TestCase):
    def run_scenario(self, scenario, *args, env=None):
        result = subprocess.run(
            [sys.executable, str(Path(__file__).resolve()), '--scenario', scenario.__name__, *args],
            env=env, capture_output=True, text=True, timeout=25,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    @unittest.skipUnless('fork' in multiprocessing.get_all_start_methods(), 'requires fork')
    def test_fork_after_initialization(self):
        self.run_scenario(_fork_after_initialization)

    @unittest.skipUnless('fork' in multiprocessing.get_all_start_methods(), 'requires fork')
    def test_fork_before_initialization(self):
        self.run_scenario(_fork_before_initialization)

    def test_connection_probe_failures(self):
        for method in ('spawn', 'fork'):
            if method not in multiprocessing.get_all_start_methods():
                continue
            for outcome in ('closed', 'timeout', 'exit'):
                with self.subTest(method=method, outcome=outcome):
                    self.run_scenario(_probe, method, outcome)

    def test_live_server(self):
        host = os.environ.get('PYUDA_TEST_SERVER')
        port = os.environ.get('PYUDA_TEST_PORT')
        if not (host and port):
            self.skipTest('set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to a running UDA server')
        env = dict(os.environ, UDA_HOST=host, UDA_PORT=port)
        for scenario in (_query_version, _query_info, _live_requests):
            with self.subTest(scenario=scenario.__name__):
                self.run_scenario(scenario, env=env)
        for method in ('spawn', 'fork'):
            if method in multiprocessing.get_all_start_methods():
                with self.subTest(method=method):
                    self.run_scenario(_probe, method, 'success', host, port)
        for code in ('-c', '-'):
            with self.subTest(interactive=code):
                script = 'from pyuda import Client\nassert Client.test_connection(timeout=5) is True\n'
                args = ['-c', script] if code == '-c' else ['-']
                result = subprocess.run([sys.executable, *args], input=script if code == '-' else None,
                                        env=env, capture_output=True, text=True, timeout=10)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    if sys.argv[1:2] == ['--scenario']:
        globals()[sys.argv[2]](*sys.argv[3:])
    else:
        unittest.main()
