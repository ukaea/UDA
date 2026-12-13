"""Client.get_batch error policies in PyUDA. Run with pytest and PyUDA installed.

    python -m pytest source/wrappers/python/tests/test_get_batch.py

The live tests need a UDA server of this release with TESTPLUGIN: set PYUDA_TEST_SERVER and
PYUDA_TEST_PORT. A server started per connection (xinetd or systemd) is needed for the cancel
tests. The default, errors=None, is the behaviour get_batch always had, with the original reply layout;
errors="raise" and errors="collect" are the opt-ins.
"""

import json
import os
import pickle
import subprocess
import sys
import textwrap

import pytest

import pyuda

GOOD = "TESTPLUGIN::scalartest()"
OTHER = "TESTPLUGIN::test0()"
BAD = "HELP::nosuch()"
BARE = "TESTPLUGIN::unknown_batch_function()"


@pytest.fixture(scope="module")
def client():
    host = os.environ.get("PYUDA_TEST_SERVER")
    port = os.environ.get("PYUDA_TEST_PORT")
    if not host or not port:
        pytest.skip("set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to a running UDA server")
    pyuda.Client.server = host
    pyuda.Client.port = int(port)
    return pyuda.Client()


def test_exports():
    for name in ("BatchError", "BatchServerError", "BatchClientError", "BatchItem"):
        assert hasattr(pyuda, name)
    assert issubclass(pyuda.BatchServerError, pyuda.ServerException)
    item = pyuda.BatchItem(None, None)
    assert item._fields == ("data", "error")
    assert issubclass(pyuda.BatchServerError, pyuda.BatchError)
    assert issubclass(pyuda.BatchClientError, pyuda.ClientException)
    assert not issubclass(pyuda.BatchServerError, pyuda.ClientException)


def test_a_request_that_fails_locally_reports_its_own_error():
    """The client's own checks (here, arguments too long to send) need no server. A request's error is its own, not the
    one of an earlier failed call in the process."""
    client = pyuda.Client()
    long_source = "x" * 1100                   # SOURCE_ARG_TOO_LONG, 18001
    long_signal = "S" * (10 * 1024 + 1)         # SIGNAL_ARG_TOO_LONG, 18000

    for _ in range(2):
        with pytest.raises(pyuda.BatchServerError) as other:
            client.get_batch([long_signal], "", errors="raise")
        assert other.value.code == 18000

        items = client.get_batch([GOOD], long_source, errors="collect")
        assert items[0].data is None
        assert items[0].error.code == 18001
        assert "too long" in str(items[0].error)

        with pytest.raises(pyuda.BatchServerError) as raised:
            client.get_batch([GOOD], long_source, errors="raise")
        assert raised.value.code == 18001
        assert "too long" in str(raised.value)


def test_invalid_policy_is_rejected(client):
    for errors in ("sometimes", True, False, "Raise"):
        with pytest.raises(ValueError):
            client.get_batch([GOOD], "", errors=errors)


def test_batch_error_pickles():
    error = pyuda.BatchServerError(2, "SIG", "SRC", 999, "failed")
    copy = pickle.loads(pickle.dumps(error))
    assert type(copy) is pyuda.BatchServerError
    assert (copy.index, copy.signal, copy.source, copy.code, str(copy)) == (2, "SIG", "SRC", 999, "failed")


@pytest.fixture
def metadata(client):
    client.set_property(pyuda.Properties.META, True)
    yield
    client.set_property(pyuda.Properties.META, False)


def test_default_is_the_original_batch(client):
    results = client.get_batch([GOOD, GOOD, "TESTPLUGIN::test12()"], "")
    assert len(results) == 3
    assert int(results[0].data) == 10
    assert int(client.get_batch([GOOD, GOOD], "", errors="raise")[1].data) == 10
    # All or nothing, with the exception types it always had, and no index (it is not asked for)
    with pytest.raises(pyuda.ServerException) as caught:
        client.get_batch([GOOD, BAD], "")
    assert not isinstance(caught.value, pyuda.BatchError)
    assert int(client.get(GOOD, "").data) == 10


def test_default_with_metadata_is_the_original_layout(client, metadata):
    # The original layout sends one set of metadata, which every result of the batch carries: that of the last
    # request. A default call that sent the extended layout would give each result its own.
    last = client.get(GOOD, "").meta
    first = client.get(OTHER, "").meta
    assert last["signal_name"] != first["signal_name"]
    results = client.get_batch([OTHER, GOOD], "")
    assert results[0].meta == last and results[1].meta == last
    # ... whereas the explicit policies give each its own
    for errors in ("raise", "collect"):
        batch = client.get_batch([OTHER, GOOD], "", errors=errors)
        data = [item.data for item in batch] if errors == "collect" else batch
        assert data[0].meta == first and data[1].meta == last


@pytest.mark.parametrize("failed", [0, 1, 2])
def test_raise_policy_identifies_the_failed_request_and_keeps_the_connection(client, failed):
    signals = [GOOD] * 3
    signals[failed] = BAD
    with pytest.raises(pyuda.BatchServerError) as caught:
        client.get_batch(signals, "", errors="raise")
    error = caught.value
    assert error.index == failed
    assert error.signal == BAD
    assert error.source == ""
    assert error.code != 0
    assert str(error)
    # Existing handlers still catch it, as the type get() would have raised
    assert isinstance(error, pyuda.ServerException)
    with pytest.raises(pyuda.ServerException):
        client.get(BAD, "")
    # Usable afterwards, without reconnecting
    assert int(client.get(GOOD, "").data) == 10


def test_collect_mixed_success(client):
    batch = client.get_batch([GOOD, BAD, "TESTPLUGIN::test12()", BARE, GOOD], "", errors="collect")
    assert len(batch) == 5
    assert [item.error is None for item in batch] == [True, False, True, False, True]
    assert batch[0].data is not None and batch[1].data is None
    for index in (1, 3):
        error = batch[index].error
        assert isinstance(error, pyuda.BatchServerError)
        assert error.index == index
        assert error.code != 0
        assert str(error)
    assert batch[1].error.signal == BAD
    assert int(batch[0].data.data) == 10
    assert int(batch[4].data.data) == 10
    assert int(client.get(GOOD, "").data) == 10


def test_collect_all_failed_and_per_call_policy(client):
    batch = client.get_batch([BAD, BAD], "", errors="collect")
    assert [item.error.index for item in batch] == [0, 1]
    # The policy is not sticky: the next call without one is all or nothing, as it always was
    with pytest.raises(pyuda.ServerException) as caught:
        client.get_batch([GOOD, BAD], "")
    assert not isinstance(caught.value, pyuda.BatchError)
    assert len(client.get_batch([GOOD, GOOD], "")) == 2


def test_collect_metadata_belongs_to_each_request(client, metadata):
    expected = {sig: client.get(sig, "").meta for sig in (GOOD, OTHER)}
    assert expected[GOOD]["signal_name"] != expected[OTHER]["signal_name"]
    batch = client.get_batch([GOOD, BAD, OTHER], "", errors="collect")
    assert batch[0].data.meta == expected[GOOD]
    assert batch[1].data is None and batch[1].error is not None
    assert batch[2].data.meta == expected[OTHER]


_PRELUDE = '''
import json, os, threading, time
import pyuda
pyuda.Client.server = os.environ["PYUDA_TEST_SERVER"]
pyuda.Client.port = int(os.environ["PYUDA_TEST_PORT"])
client = pyuda.Client()
out = {}
'''


def _run(scenario, timeout=60):
    host = os.environ.get("PYUDA_TEST_SERVER")
    port = os.environ.get("PYUDA_TEST_PORT")
    if not host or not port:
        pytest.skip("set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to a running UDA server")
    proc = subprocess.run([sys.executable, "-c", _PRELUDE + textwrap.dedent(scenario)],
                          capture_output=True, text=True, timeout=timeout)
    assert proc.returncode == 0, proc.stderr
    return json.loads(proc.stdout.strip().splitlines()[-1])


@pytest.mark.skipif(os.name == "nt", reason="uses a per-connection server")
@pytest.mark.parametrize("errors", ["raise", "collect"])
def test_cancel_mid_batch_fails_the_whole_call(errors):
    # The cancel is never a request's error, in either mode, and the next request reconnects.
    signals = [GOOD, "TESTPLUGIN::sleeptest(seconds=30)", BAD] if errors == "raise" else \
        [GOOD, BAD, "TESTPLUGIN::sleeptest(seconds=30)"]
    out = _run('''
        def cancel():
            time.sleep(0.5)
            for _ in range(200):
                if pyuda.Client.cancel():
                    return
                time.sleep(0.02)
        thread = threading.Thread(target=cancel)
        thread.start()
        start = time.monotonic()
        try:
            client.get_batch(%r, "", errors=%r, cancellable=True)
            out["outcome"] = "returned"
        except pyuda.CancelledException:
            out["outcome"] = "CancelledException"
        except pyuda.BatchError:
            out["outcome"] = "BatchError"
        thread.join()
        out["elapsed"] = time.monotonic() - start
        out["next"] = int(client.get("TESTPLUGIN::scalartest()", "").data)
        print(json.dumps(out), flush=True)
    ''' % (signals, errors))
    assert out["outcome"] == "CancelledException"
    assert out["elapsed"] < 10
    assert out["next"] == 10
