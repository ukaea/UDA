"""Frees of earlier results are deferred while a cancellable request is in flight.

    python -m pytest source/wrappers/python/tests/test_deferred_free.py

Needs a UDA server with TESTPLUGIN: set PYUDA_TEST_SERVER and PYUDA_TEST_PORT.
Uses the private cpyuda._deferred_free_state() hook: (nogil calls in flight, handles queued).
"""

import threading
import time

import cpyuda
import pytest

import pyuda

GOOD = "TESTPLUGIN::scalartest()"
SLEEP = "TESTPLUGIN::sleeptest(seconds=%d)"
BAD = "HELP::nosuch()"
ARRAY = "TESTPLUGIN::array1dtest()"

pytestmark = pytest.mark.usefixtures('live_server')


@pytest.fixture
def client(live_server):
    pyuda.Client.server, pyuda.Client.port = live_server
    return pyuda.Client()


def _state():
    return cpyuda._deferred_free_state()


def _wait_for(predicate, timeout=20):
    deadline = time.monotonic() + timeout
    while not predicate():
        assert time.monotonic() < deadline, 'timed out; state %r' % (_state(),)
        time.sleep(0.01)


def _start(client, signal, outcomes):
    def run():
        try:
            outcomes.append(client.get(signal, '', cancellable=True))
        except Exception as exc:
            outcomes.append(exc)
    thread = threading.Thread(target=run)
    thread.start()
    return thread


def test_idle_state(client):
    assert _state() == (0, 0)
    client.get(GOOD, '')
    assert _state() == (0, 0)


def test_non_cancellable_frees_immediately(client):
    result = client.get(GOOD, '')
    del result
    assert _state() == (0, 0)


def test_free_deferred_then_performed_on_return(client):
    earlier = client.get(GOOD, '')
    outcomes = []
    thread = _start(client, SLEEP % 2, outcomes)
    _wait_for(lambda: _state()[0] == 1)
    del earlier  # last reference, from another thread than the request's
    assert _state() == (1, 1)
    thread.join()
    assert not isinstance(outcomes[0], Exception)
    assert _state() == (0, 0)


def test_free_deferred_then_performed_on_cancel(client):
    earlier = [client.get(GOOD, '') for _ in range(3)]
    outcomes = []
    thread = _start(client, SLEEP % 30, outcomes)
    _wait_for(lambda: _state()[0] == 1)
    earlier.clear()
    assert _state() == (1, 3)
    _wait_for(lambda: pyuda.Client.cancel() == 1)  # 0 until the request has a session to abort
    thread.join()
    assert isinstance(outcomes[0], pyuda.CancelledException)
    assert _state() == (0, 0)
    assert client.get(GOOD, '') is not None  # the client still works


def test_counter_balanced_when_request_raises(client):
    earlier = client.get(GOOD, '')
    outcomes = []
    thread = _start(client, BAD, outcomes)
    thread.join()
    assert isinstance(outcomes[0], Exception)
    assert _state() == (0, 0)
    del earlier
    assert _state() == (0, 0)


@pytest.mark.parametrize('errors', [None, 'raise', 'collect'])
def test_batch_defers_too(client, errors):
    earlier = client.get(GOOD, '')
    outcomes = []

    def run():
        try:
            outcomes.append(client.get_batch([SLEEP % 2, GOOD], ['', ''], cancellable=True, errors=errors))
        except Exception as exc:
            outcomes.append(exc)
    thread = threading.Thread(target=run)
    thread.start()
    _wait_for(lambda: _state()[0] == 1)
    del earlier
    assert _state() == (1, 1)
    thread.join()
    assert not isinstance(outcomes[0], Exception)
    assert _state() == (0, 0)


def test_stress_drops_during_requests(client):
    results = [client.get(GOOD, '') for _ in range(200)]
    outcomes = []
    threads = [_start(client, SLEEP % 1, outcomes)]
    while results:
        results.pop()
        time.sleep(0.005)
    for thread in threads:
        thread.join()
    assert all(not isinstance(o, Exception) for o in outcomes)
    assert _state() == (0, 0)


def _readers(result, dim):
    return [result.data, result.label, result.units, result.description, result.shape,
            result.rank, result.error_code, result.error_message, result.is_string, result.is_capnp,
            result.tree, result.has_time_dim, result.time_order, result.data_block_size,
            dim.label, dim.units, dim.type, dim.data, dim.bytes]


def test_reads_refused_while_request_in_flight(client):
    result = cpyuda.get_data(ARRAY, '')
    dim = result.dim(0, cpyuda.DATA)
    array = result.data()
    expected = (array.copy(), result.label(), result.shape().tolist(), dim.label())
    outcomes = []
    thread = _start(client, SLEEP % 2, outcomes)
    _wait_for(lambda: _state()[0] == 1)
    try:
        for read in _readers(result, dim) + [result.errors]:
            with pytest.raises(pyuda.ClientException, match='cancellable request is in flight'):
                read()
        assert (array == expected[0]).all()  # arrays already obtained stay usable
        del result, dim  # `array` still owns the handle; dropping references never raises
        assert _state()[0] == 1
    finally:
        thread.join()
    assert _state() == (0, 0)
    assert (array == expected[0]).all()


def test_reads_succeed_after_request_returns(client):
    result = cpyuda.get_data(ARRAY, '')
    dim = result.dim(0, cpyuda.DATA)
    outcomes = []
    _start(client, SLEEP % 1, outcomes).join()
    assert (result.data() == result.data()).all()
    assert result.label() is not None and dim.label() is not None
    for read in _readers(result, dim):
        read()


def test_requesting_threads_own_result_is_readable(client):
    result = client.get(GOOD, '', cancellable=True)
    assert result.data is not None
    batch = client.get_batch([GOOD, GOOD], ['', ''], cancellable=True)
    assert [b.data for b in batch]
    for errors in ('raise', 'collect'):
        batch = client.get_batch([GOOD, GOOD], ['', ''], cancellable=True, errors=errors)
        for item in batch:
            signal = item.data if errors == 'collect' else item
            assert signal.data is not None
    assert _state() == (0, 0)
