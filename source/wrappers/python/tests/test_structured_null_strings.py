"""Null strings in structured data read as None.

Needs a UDA server with TESTPLUGIN: set PYUDA_TEST_SERVER and PYUDA_TEST_PORT.
"""

import copy
import json
import pickle

import pytest

import pyuda

FIELDS = ['before', 'none', 'text', 'list', 'no_list', 'fixed', 'after']


@pytest.fixture
def node(live_server):
    pyuda.Client.server, pyuda.Client.port = live_server
    return pyuda.Client().get('TESTPLUGIN::nullstrings()', '')


def check(node):
    assert (node.before, node.after) == (1, 2)
    assert node.none is None
    assert node.text == 'text'
    assert node.list == ['first', None, 'third']
    assert node.no_list == []
    assert node.fixed == [None, 'second']


def test_read(node):
    check(node)
    assert node._imported_attrs == FIELDS


@pytest.mark.parametrize('copied', [copy.deepcopy, lambda n: n.clone(), lambda n: pickle.loads(pickle.dumps(n))])
def test_copies(node, copied):
    check(copied(node))


def test_jsonify(node):
    values = json.loads(node.jsonify())
    assert list(values) == FIELDS
    assert values['none'] is None
    assert values['list'] == ['first', None, 'third']


def test_display(node, capsys):
    node.display()
    assert '-> none\n' in capsys.readouterr().out
