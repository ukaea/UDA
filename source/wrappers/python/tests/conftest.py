"""Shared fixtures for the pyuda tests.

The live tests need a running UDA server with the TESTPLUGIN plugin: set PYUDA_TEST_SERVER and PYUDA_TEST_PORT.
Without them every test that uses the `live_server` fixture (or is marked `usefixtures('live_server')`) is skipped.
"""

import os

import pytest


@pytest.fixture(scope='session')
def live_server():
    """(host, port) of the UDA server to test against; skips the test when none is configured."""
    host = os.environ.get('PYUDA_TEST_SERVER')
    port = os.environ.get('PYUDA_TEST_PORT')
    if not host or not port:
        pytest.skip('set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to a running UDA server')
    return host, int(port)
