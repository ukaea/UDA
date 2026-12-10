"""Client property handling, which needs no server.

    python -m pytest source/wrappers/python/tests/test_client_properties.py
"""

import cpyuda
import pytest

# Properties that are bare flags (set true or reset) and those that take a value
FLAG_PROPERTIES = ['reuselasthandle', 'freeandreuselasthandle', 'filecache', 'dbonly', 'idletimeout']


def _reset_all():
    for name in FLAG_PROPERTIES + ['get_bad', 'get_meta', 'altdata']:
        cpyuda.set_property(name, False)
    cpyuda.set_property('altrank', 0)


@pytest.fixture(autouse=True)
def reset_properties():
    # Reset before as well as after, so a failure in one test cannot leak into the next
    _reset_all()
    yield
    _reset_all()


def test_altrank_takes_a_value():
    # altrank is registered as a value-taking property, so it is sent as 'altrank=N'
    assert cpyuda.get_property('altrank') == 0
    cpyuda.set_property('altrank', 3)
    assert cpyuda.get_property('altrank') == 3
    cpyuda.set_property('altrank', 0)
    assert cpyuda.get_property('altrank') == 0


def test_altrank_does_not_disturb_flags():
    cpyuda.set_property('filecache', True)
    cpyuda.set_property('altrank', 2)
    assert cpyuda.get_property('filecache')
    assert cpyuda.get_property('altrank') == 2


@pytest.mark.parametrize('name', FLAG_PROPERTIES)
def test_clearing_one_flag_leaves_the_others(name):
    # Setting a flag property to False resets it in the client: that must not clear any other flag
    for flag in FLAG_PROPERTIES:
        cpyuda.set_property(flag, True)
        assert cpyuda.get_property(flag)
    cpyuda.set_property('get_bad', True)

    cpyuda.set_property(name, False)

    for flag in FLAG_PROPERTIES:
        assert cpyuda.get_property(flag) == (flag != name), flag
    assert cpyuda.get_property('get_bad')


def test_altdata_is_a_flag():
    # altdata is a bare flag: the C client only recognises 'altData', not 'altdata=1'
    assert not cpyuda.get_property('altdata')
    cpyuda.set_property('altdata', True)
    assert cpyuda.get_property('altdata')
    cpyuda.set_property('altdata', False)
    assert not cpyuda.get_property('altdata')


@pytest.mark.parametrize('name', ['FileCache', 'FILECACHE', 'fileCache'])
def test_property_names_are_case_insensitive(name):
    cpyuda.set_property(name, True)
    assert cpyuda.get_property(name)
    assert cpyuda.get_property('filecache')
    cpyuda.set_property(name, False)
    assert not cpyuda.get_property(name)


def test_mixed_case_value_property():
    cpyuda.set_property('AltRank', 4)
    assert cpyuda.get_property('ALTRANK') == 4


def test_unknown_property_is_rejected():
    with pytest.raises(ValueError):
        cpyuda.set_property('NoSuchProperty', True)
    with pytest.raises(ValueError):
        cpyuda.get_property('NoSuchProperty')


@pytest.mark.parametrize('clear', [False, None])
def test_altrank_is_cleared_by_false_or_none(clear):
    cpyuda.set_property('altrank', 3)
    assert cpyuda.get_property('altrank') == 3
    cpyuda.set_property('altrank', clear)
    assert cpyuda.get_property('altrank') == 0


def test_timeout_false_or_none_is_harmless():
    # The C client has no reset for timeout, so clearing it leaves the value unchanged
    before = cpyuda.get_property('timeout')
    cpyuda.set_property('timeout', None)
    cpyuda.set_property('timeout', False)
    assert cpyuda.get_property('timeout') == before
