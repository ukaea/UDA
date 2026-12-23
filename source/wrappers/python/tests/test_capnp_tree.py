"""
Lifetime tests for Cap'n Proto result trees.

Set PYUDA_TEST_SERVER and PYUDA_TEST_PORT to a running UDA server with the TESTPLUGIN plugin
(built with ENABLE_CAPNP) to enable them. With PYUDA_TEST_REQUIRE_CAPNP=ON a server that cannot return
a capnp result fails the tests instead of skipping them.
"""

import gc
import os

import cpyuda
import pytest

import pyuda

REQUEST = 'TESTPLUGIN::capnp_nested()'


@pytest.fixture(scope='module')
def client(live_server):
    host, port = live_server
    pyuda.Client.server = host
    pyuda.Client.port = port
    client = pyuda.Client()
    # CI builds the server with capnp (PYUDA_TEST_REQUIRE_CAPNP=ON): there a failure is a failure, not a skip
    require = os.environ.get('PYUDA_TEST_REQUIRE_CAPNP', '').upper() in ('ON', '1', 'TRUE')
    try:
        result = cpyuda.get_data(REQUEST, '')
    except cpyuda.UDAException as error:
        if require:
            pytest.fail('server cannot return a capnp result: %s' % error)
        pytest.skip('server cannot return a capnp result: %s' % error)
    if not result.is_capnp():
        if require:
            pytest.fail('server did not return a capnp result')
        pytest.skip('server did not return a capnp result')
    return client


def snapshot(node, depth=0):
    """Walk a tree node: (name, data as a list or None, [children snapshots])."""
    data = node.data()
    return (node.name(), None if data is None else data.tolist(),
            [snapshot(child, depth + 1) for child in node.children()])


def churn(client):
    # Further requests reuse native buffers; a tree that still pointed at freed memory would show it.
    for _ in range(3):
        client.get('TESTPLUGIN::scalartest()', '')
        cpyuda.get_data('TESTPLUGIN::capnp_long()', '')
    gc.collect()


def test_nodes_remain_valid_after_the_result_is_dropped(client):
    result = cpyuda.get_data(REQUEST, '')
    root = result.capnp_tree()
    expected = snapshot(root)
    assert expected[2], 'the nested tree has children'

    del result
    gc.collect()
    churn(client)

    assert snapshot(root) == expected


def test_a_node_outlives_its_tree(client):
    result = cpyuda.get_data(REQUEST, '')
    root = result.capnp_tree()
    leaf = root
    while leaf.children():
        leaf = leaf.children()[-1]
    expected = snapshot(leaf)
    assert leaf is not root

    del result, root
    gc.collect()
    churn(client)

    assert snapshot(leaf) == expected
    assert leaf.name() == expected[0]


def test_client_get_returns_a_walkable_tree(client):
    tree = client.get(REQUEST, '')
    names = []

    def walk(node):
        names.append(node.name)
        for child in node.children:
            walk(child)

    walk(tree)
    del tree
    gc.collect()
    assert len(names) > 1
