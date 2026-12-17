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
    time.sleep(0.5)  # let the request reach the server
    earlier.clear()
    assert _state() == (1, 3)
    assert pyuda.Client.cancel() == 1
    thread.join()
    assert isinstance(outcomes[0], pyuda.CancelledException)
    assert _state() == (0, 0)
    assert client.get(GOOD, '') is not None  # the client still works


def test_free_deferred_then_performed_on_exception(client):
    earlier = client.get(GOOD, '')
    outcomes = []
    thread = _start(client, BAD, outcomes)
    thread.join()
    assert isinstance(outcomes[0], Exception)
    assert _state() == (0, 0)
    del earlier
    assert _state() == (0, 0)


def test_overlapping_requests_use_a_counter(client):
    earlier = client.get(GOOD, '')
    first, second = [], []
    t1 = _start(client, SLEEP % 3, first)
    _wait_for(lambda: _state()[0] == 1)
    t2 = _start(client, SLEEP % 1, second)  # waits for the client's mutex, with the GIL released
    _wait_for(lambda: _state()[0] == 2)
    del earlier
    assert _state() == (2, 1)
    t1.join()
    t2.join()
    assert _state() == (0, 0)


def test_batch_defers_too(client):
    earlier = client.get(GOOD, '')
    outcomes = []

    def run():
        try:
            outcomes.append(client.get_batch([SLEEP % 2, GOOD], ['', ''], cancellable=True))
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
    threads = [_start(client, SLEEP % 1, outcomes) for _ in range(2)]
    while results:
        results.pop()
        time.sleep(0.005)
    for thread in threads:
        thread.join()
    assert all(not isinstance(o, Exception) for o in outcomes)
    assert _state() == (0, 0)
