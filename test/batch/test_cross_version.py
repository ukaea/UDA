"""Batch behaviour between this release and older peers (uda 2.9.x, protocol version 10 or earlier).

    UDA_NEW_INSTALL=<this release's install> UDA_OLD_INSTALL=<2.9.3 install> python -m pytest test/batch

Skipped unless both are set. Both installs need the TESTPLUGIN plugin. A server is started per connection
for each direction with test/e2e/keycloak/inetd_shim.py, and the client side of each scenario runs in a
fresh process against the libuda_client of the install under test (through ctypes, so the same code drives
2.9.3 and this release).

This needs two installed releases, so it is run by hand (or by the release harness), not by the CI jobs, which
have one build; the single-release behaviour is covered by the plugin and unit tests.

What is checked: nothing changes for peers that do not know the extended layout. The legacy layout is used
between this release and a 2.9.x peer in either direction; collect, and metadata for more than one request,
fail cleanly with UDA_BATCH_UNSUPPORTED (18006) against an old server, and leave the connection usable.
"""

import json
import os
import socket
import subprocess
import sys
import textwrap
import time
from pathlib import Path

import pytest

NEW = os.environ.get("UDA_NEW_INSTALL")
OLD = os.environ.get("UDA_OLD_INSTALL")
SHIM = Path(__file__).resolve().parents[1] / "e2e" / "keycloak" / "inetd_shim.py"
UNSUPPORTED = 18006

pytestmark = pytest.mark.skipif(not (NEW and OLD), reason="set UDA_NEW_INSTALL and UDA_OLD_INSTALL")


def _libenv(install):
    lib = os.path.join(install, "lib")
    env = dict(os.environ)
    for name in ("DYLD_LIBRARY_PATH", "LD_LIBRARY_PATH"):
        env[name] = lib + os.pathsep + os.path.join(lib, "plugins") + os.pathsep + env.get(name, "")
    return env


def _free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


@pytest.fixture
def server(request, tmp_path):
    """Start a per-connection server of the install the test names; yield its port."""
    install = request.param
    port = _free_port()
    env = _libenv(install)
    env.update(UDA_LOG=str(tmp_path), UDA_LOG_LEVEL="ERROR", UDA_LANDLOCK="false", UDA_SERVER_SSL_AUTHENTICATE="OFF")
    cfg = os.path.join(install, "etc", "udaserver.cfg")
    command = 'set +eu; source "%s" >/dev/null 2>&1; export UDA_LOG=%s; exec "%s" "$@"' % (cfg, tmp_path, sys.executable)
    proc = subprocess.Popen(["bash", "-c", command, "bash", str(SHIM), "--server",
                             os.path.join(install, "bin", "uda_server"), "--port", str(port)],
                            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(100):
        try:
            socket.create_connection(("127.0.0.1", port), timeout=0.2).close()
            break
        except OSError:
            time.sleep(0.1)
    else:
        proc.kill()
        pytest.fail("server did not start")
    yield port
    proc.terminate()
    proc.wait(timeout=10)


_CLIENT = '''
import ctypes, json, os, sys
lib = ctypes.CDLL(os.path.join(os.environ["INSTALL"], "lib", "libuda_client" + os.environ["LIBEXT"]))
STRING_LENGTH = 1024

class Err(ctypes.Structure):
    _fields_ = [("index", ctypes.c_int), ("code", ctypes.c_int), ("message", ctypes.c_char * STRING_LENGTH)]

class Item(ctypes.Structure):
    _fields_ = [("handle", ctypes.c_int), ("error", Err)]

GOOD, BAD = b"TESTPLUGIN::scalartest()", b"HELP::nosuch()"
out = {}

def set_property(name):
    # Named setIdamProperty before 2.8
    (getattr(lib, "udaSetProperty", None) or lib.setIdamProperty)(name)

def scalar():
    h = lib.idamGetAPI(GOOD, b"")
    value = -1
    if h >= 0 and lib.getIdamErrorCode(h) == 0:
        lib.getIdamData.restype = ctypes.POINTER(ctypes.c_int)
        value = lib.getIdamData(h)[0]
    return value

def batch_legacy(signals):
    n = len(signals)
    sigs = (ctypes.c_char_p * n)(*signals)
    srcs = (ctypes.c_char_p * n)(*[b""] * n)
    handles = (ctypes.c_int * n)()
    rc = lib.idamGetBatchAPI(sigs, srcs, n, handles)
    return rc, list(handles)

def batch_ex(signals, collect):
    n = len(signals)
    sigs = (ctypes.c_char_p * n)(*signals)
    srcs = (ctypes.c_char_p * n)(*[b""] * n)
    items = (Item * n)()
    failure = Err()
    rc = lib.idamGetBatchAPIEx(sigs, srcs, n, 1 if collect else 0, items, ctypes.byref(failure))
    return rc, [i.handle for i in items], failure.code, failure.index
'''


def _client(install, port, scenario):
    env = _libenv(install)
    env.update(INSTALL=install, LIBEXT=".dylib" if sys.platform == "darwin" else ".so",
               UDA_HOST="127.0.0.1", UDA_PORT=str(port), UDA_LOG_LEVEL="ERROR")
    proc = subprocess.run([sys.executable, "-c", _CLIENT + textwrap.dedent(scenario)],
                          capture_output=True, text=True, timeout=120, env=env)
    assert proc.returncode == 0, proc.stderr
    return json.loads(proc.stdout.strip().splitlines()[-1])


@pytest.mark.parametrize("server", [OLD], indirect=True)
def test_new_client_old_server(server):
    out = _client(NEW, server, '''
        # Raise mode is the legacy layout: complete when all succeed, all or nothing when one fails
        rc, handles = batch_legacy([GOOD, GOOD]); out["legacy_ok"] = [rc, [h >= 0 for h in handles]]
        rc, handles, code, index = batch_ex([GOOD, GOOD], False); out["raise_ok"] = [rc, [h >= 0 for h in handles]]
        rc, handles, code, index = batch_ex([GOOD, BAD], False); out["raise_fail"] = [rc != 0, index]
        out["after_raise"] = scalar()
        # Collect needs the extended layout: refused, cleanly
        rc, handles, code, index = batch_ex([GOOD, BAD], True); out["collect"] = [rc, code, index]
        out["after_collect"] = scalar()
        # Multi-request metadata likewise
        set_property(b"get_meta")
        rc, handles, code, index = batch_ex([GOOD, GOOD], False); out["meta_many"] = [rc, code]
        out["after_meta"] = scalar()
        # The original batch, which is what a call without a policy makes, still takes metadata for many requests
        rc, handles = batch_legacy([GOOD, GOOD]); out["legacy_meta"] = [rc, [h >= 0 for h in handles]]
        rc, handles, code, index = batch_ex([GOOD], False); out["meta_one"] = [rc, [h >= 0 for h in handles]]
        print(json.dumps(out))
    ''')
    assert out["legacy_ok"] == [0, [True, True]]
    assert out["raise_ok"] == [0, [True, True]]
    assert out["raise_fail"][0]
    assert out["after_raise"] == 10
    # The call returns -code; the code in the failure follows the error sign rule (positive: server-side)
    assert out["collect"][0] == -UNSUPPORTED and out["collect"][1] == UNSUPPORTED
    assert out["after_collect"] == 10
    assert out["meta_many"] == [-UNSUPPORTED, UNSUPPORTED]
    assert out["after_meta"] == 10
    assert out["legacy_meta"] == [0, [True, True]]
    assert out["meta_one"] == [0, [True]]


@pytest.mark.parametrize("server", [NEW], indirect=True)
def test_old_client_new_server(server):
    out = _client(OLD, server, '''
        rc, handles = batch_legacy([GOOD, GOOD, GOOD]); out["ok"] = [rc, [h >= 0 for h in handles]]
        rc, handles = batch_legacy([GOOD, BAD, GOOD]); out["fail"] = rc != 0
        out["after"] = scalar()
        set_property(b"get_meta")
        rc, handles = batch_legacy([GOOD, GOOD]); out["meta"] = [rc, [h >= 0 for h in handles]]
        print(json.dumps(out))
    ''')
    assert out["ok"] == [0, [True, True, True]]
    assert out["fail"]
    assert out["after"] == 10
    assert out["meta"] == [0, [True, True]]
