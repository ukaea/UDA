"""Ctrl-C (SIGINT) and request cancellation in PyUDA. Run with pytest and PyUDA installed.

    python -m pytest source/wrappers/python/tests/test_interrupt_cancel.py

The live tests need a UDA server of this release with TESTPLUGIN (for its sleeptest
function), started per connection by xinetd or systemd: set PYUDA_TEST_SERVER and
PYUDA_TEST_PORT. Each scenario runs in a fresh interpreter, which interrupts itself.

Ctrl-C cancellation is off by default. The tests that exercise "main" mode opt in with
PYUDA_INTERRUPT_CANCEL=main; in that mode Ctrl-C only aborts a request where it would raise
KeyboardInterrupt in the requesting thread anyway, unless the application opts in to True.
"""

import json
import os
import signal
import subprocess
import sys
import textwrap

import pytest

import pyuda


_POSIX = pytest.mark.skipif(not hasattr(signal, 'SIGINT') or os.name == 'nt',
                            reason='sends SIGINT to the process')

# Prepended to every scenario: interrupt() has SIGINT sent to this process after
# `delay` seconds; report() prints the outcome as JSON.
_PRELUDE = '''
import json, os, signal, subprocess, sys, threading, time
import pyuda

pyuda.Client.server = os.environ["PYUDA_TEST_SERVER"]
pyuda.Client.port = int(os.environ["PYUDA_TEST_PORT"])
client = pyuda.Client()
out = {"handler_calls": 0}

def interrupt(delay=0.5):
    # From another process: a Python thread could not run while a request holds the GIL.
    subprocess.Popen(["sh", "-c", "sleep %s; kill -INT %d" % (delay, os.getpid())])

def fetch(seconds, **kwargs):
    start = time.monotonic()
    try:
        value = int(client.get("TESTPLUGIN::sleeptest(seconds=%d)" % seconds, "", **kwargs).data)
        outcome = "value=%d" % value
    except pyuda.CancelledException:
        outcome = "CancelledException"
    return outcome, time.monotonic() - start

def report():
    print(json.dumps(out), flush=True)
'''


def _run(scenario, timeout=60, **env):  # the calling test needs the live_server fixture
    child_env = dict(os.environ, **env)
    proc = subprocess.run([sys.executable, '-c', _PRELUDE + textwrap.dedent(scenario)],
                          capture_output=True, text=True, timeout=timeout, env=child_env)
    assert proc.returncode == 0, proc.stderr
    return json.loads(proc.stdout.strip().splitlines()[-1])


def test_mode_values():
    saved = pyuda.Client.interruptible
    try:
        for value, expected in ((False, False), ('main', 'main'), (True, True), ('off', False), ('1', True)):
            pyuda.Client.interruptible = value
            assert pyuda.Client.interruptible == expected
        with pytest.raises(ValueError):
            pyuda.Client.interruptible = 'sometimes'
    finally:
        pyuda.Client.interruptible = saved


@pytest.mark.parametrize('value, expected', [('', False), ('0', False), ('main', 'main'), ('1', True)])
def test_environment_sets_initial_mode(value, expected):
    proc = subprocess.run(
        [sys.executable, '-c', 'import pyuda; print(repr(pyuda.Client.interruptible))'],
        capture_output=True, text=True, timeout=60, env=dict(os.environ, PYUDA_INTERRUPT_CANCEL=value))
    assert proc.returncode == 0, proc.stderr
    assert proc.stdout.strip() == repr(expected)


def test_environment_invalid_value_warns_and_uses_default():
    proc = subprocess.run(
        [sys.executable, '-W', 'always', '-c', 'import pyuda; print(repr(pyuda.Client.interruptible))'],
        capture_output=True, text=True, timeout=60, env=dict(os.environ, PYUDA_INTERRUPT_CANCEL='sometimes'))
    assert proc.returncode == 0, proc.stderr
    assert proc.stdout.strip() == repr(False)
    assert 'PYUDA_INTERRUPT_CANCEL' in proc.stderr


@pytest.mark.usefixtures('live_server')
@_POSIX
def test_main_thread_default_handler_interrupts_promptly():
    out = _run('''
        interrupt()
        start = time.monotonic()
        try:
            out["outcome"], _ = fetch(30)
        except KeyboardInterrupt:
            out["outcome"] = "KeyboardInterrupt"
        out["elapsed"] = time.monotonic() - start
        out["handler_restored"] = signal.getsignal(signal.SIGINT) is signal.default_int_handler
        out["next"] = fetch(0)[0]
        report()
    ''', PYUDA_INTERRUPT_CANCEL='main')
    assert out['outcome'] == 'KeyboardInterrupt'
    assert out['elapsed'] < 10
    assert out['handler_restored']
    assert out['next'] == 'value=10'


@pytest.mark.usefixtures('live_server')
@_POSIX
@pytest.mark.parametrize('cancellable', [False, True])
def test_worker_thread_request_is_not_aborted(cancellable):
    # The main thread takes the KeyboardInterrupt and carries on; the worker's
    # request completes, as it did before Ctrl-C cancellation existed.
    out = _run('''
        result = {}
        def work():
            result["outcome"], result["elapsed"] = fetch(3, cancellable=%r)
        worker = threading.Thread(target=work)
        worker.start()
        interrupt()
        try:
            time.sleep(20)  # until the KeyboardInterrupt, which waits for the GIL
        except KeyboardInterrupt:
            out["main"] = "KeyboardInterrupt"
        worker.join()
        out.update(result)
        report()
    ''' % cancellable, PYUDA_INTERRUPT_CANCEL='main')
    assert out['main'] == 'KeyboardInterrupt'
    assert out['outcome'] == 'value=10'
    assert out['elapsed'] >= 2.5


@pytest.mark.usefixtures('live_server')
@_POSIX
def test_worker_thread_request_is_aborted_when_opted_in():
    out = _run('''
        pyuda.Client.interruptible = True
        result = {}
        def work():
            result["outcome"], result["elapsed"] = fetch(30, cancellable=True)
        worker = threading.Thread(target=work)
        worker.start()
        interrupt()
        try:
            time.sleep(20)  # until the KeyboardInterrupt, which waits for the GIL
        except KeyboardInterrupt:
            out["main"] = "KeyboardInterrupt"
        worker.join()
        out.update(result)
        report()
    ''')
    assert out['main'] == 'KeyboardInterrupt'
    assert out['outcome'] == 'CancelledException'
    assert out['elapsed'] < 10


@pytest.mark.usefixtures('live_server')
@_POSIX
def test_custom_handler_lets_the_request_complete():
    # An application's own SIGINT handler (e.g. "stop after this request") keeps
    # its meaning: the request is not aborted, and the handler runs.
    out = _run('''
        def on_sigint(signum, frame):
            out["handler_calls"] += 1
        signal.signal(signal.SIGINT, on_sigint)
        interrupt()
        out["outcome"], out["elapsed"] = fetch(3)
        report()
    ''', PYUDA_INTERRUPT_CANCEL='main')
    assert out['outcome'] == 'value=10'
    assert out['elapsed'] >= 2.5
    assert out['handler_calls'] == 1


@pytest.mark.usefixtures('live_server')
@_POSIX
def test_custom_handler_request_is_aborted_when_opted_in():
    out = _run('''
        pyuda.Client.interruptible = True
        def on_sigint(signum, frame):
            out["handler_calls"] += 1
        signal.signal(signal.SIGINT, on_sigint)
        interrupt()
        out["outcome"], out["elapsed"] = fetch(30)
        report()
    ''')
    assert out['outcome'] == 'CancelledException'
    assert out['elapsed'] < 10
    assert out['handler_calls'] == 1


@pytest.mark.usefixtures('live_server')
@_POSIX
def test_ignored_sigint_leaves_request_alone():
    out = _run('''
        pyuda.Client.interruptible = True
        signal.signal(signal.SIGINT, signal.SIG_IGN)
        interrupt()
        out["outcome"], out["elapsed"] = fetch(3)
        out["still_ignored"] = signal.getsignal(signal.SIGINT) is signal.SIG_IGN
        report()
    ''')
    assert out['outcome'] == 'value=10'
    assert out['still_ignored']


@pytest.mark.usefixtures('live_server')
@_POSIX
@pytest.mark.parametrize('mode', [None, '0', 'off'])
def test_disabled_waits_for_the_request(mode):
    out = _run('''
        interrupt()
        start = time.monotonic()
        try:
            fetch(3)
            time.sleep(0.2)
        except KeyboardInterrupt:
            # As before cancellation existed: raised once the request returns
            out["interrupted"] = True
        out["elapsed"] = time.monotonic() - start
        report()
    ''', **({} if mode is None else {'PYUDA_INTERRUPT_CANCEL': mode}))
    assert out['interrupted']
    assert out['elapsed'] >= 2.5


@pytest.mark.usefixtures('live_server')
@_POSIX
def test_cancel_in_forked_child_does_not_touch_parent_session():
    # The child inherits the parent's connection: cancel() there must not abort
    # the parent's session.
    out = _run('''
        out["before"] = fetch(0)[0]
        pid = os.fork()
        if pid == 0:
            os._exit(0 if pyuda.Client.cancel() is False else 1)
        _, status = os.waitpid(pid, 0)
        out["child_status"] = os.waitstatus_to_exitcode(status)
        out["after"] = fetch(0)[0]
        report()
    ''')
    assert out['before'] == 'value=10'
    assert out['child_status'] == 0
    assert out['after'] == 'value=10'


@pytest.mark.usefixtures('live_server')
@_POSIX
def test_fork_during_request_cannot_abort_parent_session():
    # The worker's request installs the C SIGINT handler (interruptible=True) and is
    # in flight when the main thread forks. SIGINT and cancel() in the child must
    # not reach the parent's session (the C library resets this from a pthread_atfork handler).
    out = _run('''
        import warnings
        warnings.simplefilter("ignore", DeprecationWarning)  # fork() with threads
        pyuda.Client.interruptible = True
        result = {}
        def work():
            result["outcome"], result["elapsed"] = fetch(3, cancellable=True)
        worker = threading.Thread(target=work)
        worker.start()
        time.sleep(0.5)
        pid = os.fork()
        if pid == 0:
            code = 1
            try:
                try:
                    os.kill(os.getpid(), signal.SIGINT)
                    time.sleep(1)
                except KeyboardInterrupt:
                    code = 0 if pyuda.Client.cancel() is False else 2
            finally:
                os._exit(code)
        _, status = os.waitpid(pid, 0)
        out["child_status"] = os.waitstatus_to_exitcode(status)
        worker.join()
        out.update(result)
        report()
    ''')
    assert out['child_status'] == 0
    assert out['outcome'] == 'value=10'
