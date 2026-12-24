"""Fields of a structure whose type UDA does not transfer: reading one raises, and nothing else does."""

import copy
import json
import pickle

import cpyuda
import pytest

import pyuda
from pyuda._structured import StructuredData

REASON = 'Field count has type long. UDA does not transfer this type in structures: the server plugin should use long long'


class Node:
    """What cpyuda.TreeNode gives, for a structure with an int, a long and a structure with the same fields"""

    def __init__(self, name='data', depth=1, not_received=(('count', REASON),)):
        self._name = name
        self._children = [Node('inner', depth - 1, not_received)] if depth else []
        self._data = cpyuda.NodeData()
        self._data['value'] = 42
        self._data.not_received.update(not_received)

    def name(self):
        return self._name

    def children(self):
        return self._children

    def data(self):
        return self._data


def copies():
    return [
        StructuredData(Node()),
        StructuredData(Node()).clone(),
        copy.deepcopy(StructuredData(Node()).clone()),
        pickle.loads(pickle.dumps(StructuredData(Node()))),
        pickle.loads(pickle.dumps(StructuredData(Node()).clone())),
    ]


@pytest.mark.parametrize('data', copies(), ids=['received', 'clone', 'clone of clone', 'pickled', 'pickled clone'])
def test_only_reading_the_field_raises(data):
    for node in (data, data.children[0]):
        assert node.value == 42
        with pytest.raises(pyuda.FieldNotReceivedError) as error:
            node.count
        assert str(error.value) == REASON
        assert isinstance(error.value, pyuda.UDAException)
        assert not hasattr(node, 'count')
        assert getattr(node, 'count', None) is None
        with pytest.raises(AttributeError) as error:
            node.other
        assert not isinstance(error.value, pyuda.UDAException)


def test_ignoring_the_field_raises_nothing(capsys):
    data = StructuredData(Node())
    assert json.loads(data.jsonify()) == {'value': 42, 'children': [{'value': 42}]}
    data.display()
    shown = capsys.readouterr().out
    assert shown.count('count (not received)') == 2
    assert shown.count('value\n') == 2
    assert 'data' in repr(data)
    assert data['inner'].value == 42
    assert dir(data)


def test_a_field_named_as_a_member_is_renamed_as_any_other():
    data = StructuredData(Node(not_received=(('name', REASON), ('a b', REASON))))
    assert data.name == 'data'
    for attribute in ('name_', 'a_b'):
        with pytest.raises(pyuda.FieldNotReceivedError):
            getattr(data, attribute)


def test_node_data():
    data = Node().data()
    assert dict(data) == {'value': 42}
    assert 'count' not in data and data.get('count') is None
    with pytest.raises(pyuda.FieldNotReceivedError):
        data['count']
    with pytest.raises(KeyError):
        data['other']


def test_a_structure_with_every_field_pickles_as_before():
    _, args = StructuredData(Node(not_received=())).__reduce__()
    assert len(args) == 3
