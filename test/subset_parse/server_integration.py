"""A server-side subset operation that cannot be converted gets an error reply on both routes that reach its parser (the
SUBSET function of the server-side plugin, and XML subset actions), and the same connection then serves a normal request.
A supported operation still works. One server process (as under inetd) serves every request of the test.

The signal's upper and lower errors are subset with its data, on both routes that subset it, and returned for the selected
positions.

A dimension number, or an argument of a subset function, that does not fit the signal gets an error reply too, whether it
comes in the XML of a composite signal or in the SUBSET function, and those that fit still work. So does a member of a
structure that cannot be extracted.

Usage: server_integration.py <server> <client-library> <bytes-plugin-library> [<test-plugin-library> [<signals-plugin-library>]]"""
import ctypes
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

# Slow environments (sanitizers, emulation) multiply every wait by UDA_TEST_TIMEOUT_SCALE
SCALE = float(os.environ.get("UDA_TEST_TIMEOUT_SCALE") or 1)

CONTENT = bytes(range(200))


# A client's XML request. The signals, ONE (0..9 with the dimension 0..9) and SCALAR, are those of signals_plugin.cpp
def composite(signal, attributes="", inside="", after=""):
    return (f'<?xml version="1.0"?><action><signal><composite id="1" data="{signal}" file="/data/x" format="SIGNALS" {attributes}>'
            f'{inside}</composite>{after}</signal></action>')


def offset(method=0):
    return f'<time_offset id="1" method="{method}" value="5" interval="2"/>'


def replace_dim(to_dim, from_dim, signal="ONE"):
    return f'<composite_dim to_dim="{to_dim}" from_dim="{from_dim}" data="{signal}"/>'


def subsets(*operations):
    return "".join(f'<subset operation="{operation}" bound="0" dimid="0"/>' for operation in operations)


# Requests with a number or an argument that does not fit: each must get an error reply with this text
NO_TIME_DIM, NO_DIM = "no dimension with the number given for its time dimension", "no dimension with the number given by"
REFUSED = [
    *((composite("ONE", f'order="{order}"', after=offset(method)), NO_TIME_DIM) for order in (1, 100) for method in (0, 1, 2)),
    (composite("SCALAR", 'order="0"', after=offset()), NO_TIME_DIM),
    *((composite("ONE", inside=replace_dim(to_dim, from_dim)), NO_DIM)
      for to_dim, from_dim in ((1, 0), (100, 0), (0, 1), (0, 100), (1, -1), (100, -1))),
    (composite("ONE", inside=subsets("1:1", "#")), "an empty dimension has no last element"),
]

# Requests that fit, with the data and the first dimension expected
ACCEPTED = [
    (composite("ONE", 'order="0"', after=offset()), list(range(10)), list(range(5, 15))),
    (composite("ONE", 'order="0"', after=offset(1)), list(range(10)), list(range(5, 25, 2))),
    (composite("ONE", 'order="-1"', after=offset()), list(range(10)), list(range(10))),
    (composite("ONE", inside=replace_dim(0, 0)), list(range(10)), list(range(10))),
    (composite("ONE", inside=replace_dim(0, -1)), list(range(10)), list(range(10))),
    (composite("ONE", inside=replace_dim(-1, 0)), list(range(10)), list(range(10))),
    (composite("ONE", inside=subsets("1:4", "#")), [3], [3]),
    (composite("ONE", inside=subsets("1:1")), [], None),
    # a signal without data has nothing to correct or replace
    *((composite("NONE", 'order="0"', after=offset(method)), [], None) for method in (0, 1, 2)),
    (composite("NONE", inside=replace_dim(0, 0)), [], None),
    (composite("NONE", inside=replace_dim(0, -1)), [], None),
    (composite("ONE", after='<errormodel id="1" model="1"><params/></errormodel>'), list(range(10)), list(range(10))),
]


def member(signal, operation, name):
    return f'SS::SUBSET("SIGNALS::{signal}()", [{operation}], member="{name}")'


# A member of an array of structures: element k in structure j is 100 j + k, plus an offset for each member. The first
# dimension of the result is that of the structures.
NOT_NUMBERS = "only numbers and arrays of numbers"
MEMBERS_REFUSED = [(member(signal, operation, name), NOT_NUMBERS)
                   for signal in ("structs", "struct1") for operation in ("*", "0:1") for name in ("c", "p")]
# a member that the structure does not have: also in another case, or with a path
MEMBERS_REFUSED += [(member(signal, operation, name), f"no member with the name {name}")
                    for signal, operation in (("structs", "*"), ("structs", "1:3"), ("structs", "#"), ("struct1", "0"), ("struct0", "0"))
                    for name in ("x", "D", "d.d", "Members.d")]
# integers, for which these functions have no code
MEMBERS_REFUSED += [(f'SS::SUBSET("SIGNALS::structs()", [*], member="i", function="{function}")', "only on data of type float or double")
                    for function in ("minimum()", "maximum(dim_id=0)", "abs()", "const(value=1)")]
MEMBERS_REFUSED += [(f'SS::SUBSET("SIGNALS::structs()", [*], member="m", function="minimum(dim_id=2)")', "one or two dimensions")]
MEMBERS_ACCEPTED = [
    ('SS::SUBSET("SIGNALS::structs()", [*], member="i", function="count()")', [3], None),
    ('SS::SUBSET("SIGNALS::structs()", [*], member="d", function="maximum()")', [200], None),
    (member("structs", "*", "d"), [0, 100, 200], [0, 1, 2]),
    (member("structs", "1:3", "d"), [100, 200], [1, 2]),
    (member("structs", "#", "i"), [1200], [2]),
    (member("structs", "0:3:2", "f"), [2000, 2200], [0, 2]),
    (member("structs", "*", "s"), [3000 + 100 * j + k for k in range(4) for j in range(3)], [0, 1, 2]),
    (member("structs", "1:3", "s"), [3000 + 100 * j + k for k in range(4) for j in (1, 2)], [1, 2]),
    (member("structs", "*", "m"), [4000 + 100 * j + k for k in range(6) for j in range(3)], [0, 1, 2]),
    (member("struct1", "*", "i"), [1000], [0]),
    (member("struct0", "0", "i"), [1000], None),
    (member("struct0", "0", "s"), [3000, 3001, 3002, 3003], [0, 1, 2, 3]),
    # data that are not structures: there is nothing to choose
    ('SS::SUBSET("TESTPLUGIN::asymerrtest()", [1:3], member="d")', [1, 2], [1, 2]),
    (member("struct1", "*", "s"), [3000, 3001, 3002, 3003], [0]),
]

# Signals defined by the metadata plugin, whose errors are replaced: accepted with asymmetric errors, or refused
UPPER_NEEDED = "asymmetric errors need upper errors of the same type"
METADATA_REFUSED = [(name, UPPER_NEEDED) for name in ("LOWER", "MIXED", "LOWER_DIM", "MIXED_DIM")] + [
    ("NO_DIM", "no dimension with the number given by"), ("NO_DIM_LOWER", "no dimension with the number given by")]


# The same for the functions of SUBSET, on signals of the test plugin: ten values 0..9; 4 x 3 values, by columns; a scalar
def subset(signal, operation, function):
    return f'SS::SUBSET("TESTPLUGIN::{signal}()", [{operation}], function="{function}")'


FUNCTIONS_REFUSED = [
    (subset("scalartest", "0", "count(dim_id=0)"), "Function count"),
    *((subset("asymerrtest", "1:4", f"{name}({argument}{end}"), "Function count" if name == "count" else "Function Syntax Error")
      for name, argument in (("minimum", "dim_id"), ("maximum", "dim_id"), ("count", "dim_id"), ("const", "value"), ("order", "dim_id"))
      for end in ("", ")", "=0")),
    *((subset(signal, "1:1", f"{name}{arguments}"), "An empty selection has no minimum or maximum")
      for signal in ("asymerrtest", "asymerr2dtest") for name in ("minimum", "maximum") for arguments in ("(dim_id=0)", "()")),
    # a dimension that the data do not have, or that is not a number
    *((subset(signal, "1:3", f"{name}(dim_id={dim_id})"), "Function count" if name == "count" else "outside the rank bounds")
      for signal, rank in (("asymerrtest", 1), ("asymerr2dtest", 2)) for name in ("minimum", "maximum", "count")
      for dim_id in (-1, rank, 99999999999999999999)),
    *((subset("asymerr2dtest", "1:3", f"{name}(dim_id={dim_id})"), "Function count" if name == "count" else "must be the number")
      for name in ("minimum", "maximum", "count") for dim_id in ("x", "1x", "", "1.5")),
    (subset("asymerrtest", "1:4", "nonsense()"), "Unknown function"),
    *((subset("asymerrtest", "1:4", f"const(value={value})"), "value must be a number") for value in ("x", "", "1x")),
    *((subset("asymerrtest", "1:4", f"order(dim_id={dim_id})"), "dim_id must be the number") for dim_id in ("x", "", "1.5", "1", "-2")),
    # an argument that the function does not know, or without a name; the request is cut at a comma
    *((subset("asymerr2dtest", "1:3", function), "takes only the argument dim_id=number") for function in
      ("minimum(1)", "minimum(dim=1)", "minimum(axis=1, dim_id=1)", "maximum(dim=1)", "count(1)", "order(1)")),
    *((subset("asymerrtest", "1:4", f"const({argument})"), "takes only the argument value=number") for argument in ("3", "val=3")),
    (subset("asymerrtest", "1:4", "abs(1)"), "takes no argument"),
    # dim_id counts the dimensions that reform leaves
    ('SS::SUBSET("TESTPLUGIN::asymerr2dtest()", [2], reform, function="minimum(dim_id=1)")', "outside the rank bounds"),
]
FUNCTIONS_ACCEPTED = [
    *((f'SS::SUBSET("TESTPLUGIN::asymerr2dtest()", [2], reform, function="minimum{arguments}")', [2], None) for arguments in ("()", "(dim_id=0)")),
    (subset("asymerr2dtest", "1:3", "minimum(DIM_ID=1)"), [1, 2], None),
    (subset("scalartest", "0", "count()"), [1], None),
    *((subset("asymerrtest", "1:4", f"count{arguments}"), [3], None) for arguments in ("(dim_id=0)", "()", "")),
    (subset("asymerrtest", "1:1", "count(dim_id=0)"), [0], None),
    *((subset("array1dtest", "5:90", f"minimum{arguments}"), [5], None) for arguments in ("(dim_id=0)", "()", "")),
    *((subset("array1dtest", "5:90", f"maximum{arguments}"), [89], None) for arguments in ("(dim_id=0)", "()", "")),
    *((subset("asymerr2dtest", "1:3", f"minimum{arguments}"), [1, 5, 9], None) for arguments in ("(dim_id=0)", "()", "")),
    *((subset("asymerr2dtest", "1:3", f"maximum{arguments}"), [2, 6, 10], None) for arguments in ("(dim_id=0)", "()", "")),
    # the dimension that dim_id names is the one that goes: 0 is the first, which varies fastest
    *((subset("asymerr2dtest", "1:3", f"minimum(dim_id{equals}1)"), [1, 2], None) for equals in ("=", " = ", "= ")),
    (subset("asymerr2dtest", "1:3", "maximum(dim_id=1)"), [9, 10], None),
    (subset("asymerr2dtest", "1:3", "count(dim_id=0)"), [2, 2, 2], None),
    (subset("asymerr2dtest", "1:3", "count(dim_id=1)"), [3, 3], None),
    (subset("asymerr2dtest", "1:3, 1:", "minimum(dim_id=1)"), [5, 6], None),
    (subset("asymerr2dtest", "*, 1", "maximum(dim_id=0)"), [7], None),
    (subset("asymerrtest", "1:4", "const(value=1.5e3)"), [1500] * 3, [1, 2, 3]),
    (subset("asymerrtest", "1:4", "const(value=-2.5)"), [-2.5] * 3, [1, 2, 3]),
    (subset("asymerrtest", "1:4", "const()"), [0] * 3, [1, 2, 3]),
    *((subset("asymerrtest", "1:4", f"order{arguments}"), [1, 2, 3], [1, 2, 3]) for arguments in ("(dim_id=0)", "(dim_id=-1)", "()")),
]


# Two-dimensional selections that SS::SUBSET must make as the direct form does: signal()[...]
SELECTIONS = ["*,0", "*,1", "0,*", "2,1", "1:3,0:2", "1:3,1", "1:3,*", "0:4:2,1:", "-2:,-1:", "::2,::2", ":2,:2", ":,1", "1,:",
              "1:,:-1", "1:3,0:3", "*,0:9", "0:4,0:3", " 1:3 , 2 ", "*", "1:3", "2"]
SELECTIONS_REFUSED = ["*,7", "7,*", "2:1,0", "0,2:1", "*,1:x", "x,1", "1,x", "1:3:0,1", "1,0:3:0", "*,*,*", "0,0,0", "1:2,0:1,x", "0,1:2:3:4"]


def client(library, port, data_file, with_test_plugin="0", with_signals="0"):
    uda = ctypes.CDLL(library, mode=ctypes.RTLD_GLOBAL)
    uda.idamGetAPIWithHost.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    uda.getIdamDataNum.argtypes = [ctypes.c_int]
    uda.getIdamData.argtypes = [ctypes.c_int]
    uda.getIdamData.restype = ctypes.c_void_p
    uda.getIdamErrorMsg.argtypes = [ctypes.c_int]
    uda.getIdamErrorMsg.restype = ctypes.c_char_p
    uda.getIdamErrorCode.argtypes = [ctypes.c_int]
    uda.getIdamServerErrorStackSize.restype = ctypes.c_int
    uda.getIdamServerErrorStackRecordMsg.argtypes = [ctypes.c_int]
    uda.getIdamServerErrorStackRecordMsg.restype = ctypes.c_char_p
    for name in ("getIdamDataErrHi", "getIdamDataErrLo"):
        getattr(uda, name).argtypes = [ctypes.c_int]
        getattr(uda, name).restype = ctypes.c_void_p
    uda.getIdamDataErrAsymmetry.argtypes = [ctypes.c_int]
    uda.getIdamDimNum.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamRank.argtypes = [ctypes.c_int]
    uda.getIdamDataType.argtypes = [ctypes.c_int]
    uda.getIdamDimType.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamDimData.argtypes = [ctypes.c_int, ctypes.c_int]
    uda.getIdamDimData.restype = ctypes.c_void_p

    def get(signal, source=""):
        return uda.idamGetAPIWithHost(signal.encode(), source.encode(), b"127.0.0.1", int(port))

    def errors():
        records = [uda.getIdamServerErrorStackRecordMsg(i) for i in range(uda.getIdamServerErrorStackSize())]
        return [r.decode(errors="replace") for r in records if r]

    def data(handle):
        return ctypes.string_at(uda.getIdamData(handle), uda.getIdamDataNum(handle))

    def normal_request():
        handle = get(f"BYTES::read(path={data_file})")
        assert handle >= 0, errors()
        assert data(handle) == CONTENT

    subset_function = 'SS::SUBSET("BYTES::read(path=%s)", [%s])'
    xml = ('<?xml version="1.0"?><action><signal><subset data="BYTES::read(path=%s)" operation="%s" bound="0" '
           'dimid="0"/></signal></action>')

    normal_request()

    def doubles(address, count):
        return list(ctypes.cast(address, ctypes.POINTER(ctypes.c_double))[:count])

    number_types = {2: ctypes.c_short, 3: ctypes.c_int, 4: ctypes.c_uint, 6: ctypes.c_float, 7: ctypes.c_double}    # clientserver/udaTypes.h

    def values(handle):
        if uda.getIdamDataNum(handle) == 0:
            return []
        kind = number_types[uda.getIdamDataType(handle)]
        return list(ctypes.cast(uda.getIdamData(handle), ctypes.POINTER(kind))[:uda.getIdamDataNum(handle)])

    def dim_values(handle):
        kind = number_types[uda.getIdamDimType(handle, 0)]
        return list(ctypes.cast(uda.getIdamDimData(handle, 0), ctypes.POINTER(kind))[:uda.getIdamDimNum(handle, 0)])

    def check_requests(refused, accepted, source=""):
        for request, text in refused:
            assert get(request, source) < 0, f"accepted: {request}"
            assert text in " ".join(errors()), (request, errors())
            normal_request()
        for request, expected, dimension in accepted:
            handle = get(request, source)
            assert handle >= 0 and uda.getIdamErrorCode(handle) == 0, (request, errors())
            assert values(handle) == expected, (request, values(handle))
            if dimension is not None:
                assert dim_values(handle) == dimension, (request, dim_values(handle))
        normal_request()

    if with_test_plugin == "1":
        check_requests(FUNCTIONS_REFUSED, FUNCTIONS_ACCEPTED)

        # TESTPLUGIN::asymerrtest(): data i, upper errors 100 + i, lower errors 200 + i, i = 0..9
        for signal in ("TESTPLUGIN::asymerrtest()[2:8:2]", 'SS::SUBSET("TESTPLUGIN::asymerrtest()", [2:8:2])'):
            handle = get(signal)
            assert handle >= 0, (signal, errors())
            assert uda.getIdamDataNum(handle) == 3, signal
            assert uda.getIdamDataErrAsymmetry(handle) == 1, signal
            assert doubles(uda.getIdamData(handle), 3) == [2.0, 4.0, 6.0], signal
            assert doubles(uda.getIdamDataErrHi(handle), 3) == [102.0, 104.0, 106.0], signal
            assert doubles(uda.getIdamDataErrLo(handle), 3) == [202.0, 204.0, 206.0], signal
            normal_request()

        # request text that does not fit the subset: more components than dimensions, text longer than its field
        for subset in ("[" + ",".join(str(i) for i in range(9)) + "]", "[" + " " * 1500 + "5]", "[" + ",".join(["1"] * 200) + "]"):
            assert get("TESTPLUGIN::array1dtest()" + subset) < 0, f"accepted subset of {len(subset)} characters"
            normal_request()
        # [*] as a component selects the whole of its dimension, as [:] does: data, errors and dimensions whole
        def result(signal):
            handle = get(signal)
            assert handle >= 0, (signal, errors())
            n = uda.getIdamDataNum(handle)
            return (n, uda.getIdamRank(handle), [uda.getIdamDimNum(handle, d) for d in range(uda.getIdamRank(handle))],
                    doubles(uda.getIdamData(handle), n), doubles(uda.getIdamDataErrHi(handle), n),
                    doubles(uda.getIdamDataErrLo(handle), n))

        whole = result("TESTPLUGIN::asymerrtest()")
        assert whole[0] == 10 and whole[5] == [200.0 + i for i in range(10)]
        for subset in ("[*]", "[:]", "[*:*]", "[0:*]", "[*:*:1]"):
            assert result("TESTPLUGIN::asymerrtest()" + subset) == whole, subset
            assert result('SS::SUBSET("TESTPLUGIN::asymerrtest()", [%s])' % subset.strip("[]")) == whole, subset
        whole2 = result("TESTPLUGIN::asymerr2dtest()")
        assert whole2[0] == 12 and whole2[2] == [4, 3]
        for subset in ("[*]", "[*,*]", "[:,*]", "[*,:]"):
            assert result("TESTPLUGIN::asymerr2dtest()" + subset) == whole2, subset
        for star, colon in (("[*,1]", "[:,1]"), ("[1:3,*]", "[1:3,:]"), ("[*,1:3]", "[:,1:3]"), ("[2,*]", "[2,:]")):
            starred = result("TESTPLUGIN::asymerr2dtest()" + star)
            assert starred == result("TESTPLUGIN::asymerr2dtest()" + colon), star
            assert starred != whole2, star      # the other component did select
        normal_request()

        # SS::SUBSET selects in every dimension, as the direct form does; what it cannot use is refused, not ignored
        for selection in SELECTIONS:
            expected = result(f"TESTPLUGIN::asymerr2dtest()[{selection}]")
            assert result(f'SS::SUBSET("TESTPLUGIN::asymerr2dtest()", [{selection}])') == expected, selection
        assert result('SS::SUBSET("TESTPLUGIN::asymerr2dtest()", [1:3, 0:2])')[:4] == (4, 2, [2, 2], [1.0, 2.0, 5.0, 6.0])
        assert result('SS::SUBSET("TESTPLUGIN::asymerr2dtest()", [*, #])')[:4] == (4, 2, [4, 1], [8.0, 9.0, 10.0, 11.0])
        assert result('SS::SUBSET("TESTPLUGIN::asymerr2dtest()", [2, 1], reform)')[3] == [6.0]
        for selection in SELECTIONS_REFUSED + [",1", "1,", ",", "0,,1"]:      # a component must not be left out
            assert get(f'SS::SUBSET("TESTPLUGIN::asymerr2dtest()", [{selection}])') < 0, f"accepted: {selection}"
            normal_request()
        for selection in SELECTIONS_REFUSED:
            assert get(f"TESTPLUGIN::asymerr2dtest()[{selection}]") < 0, f"accepted: {selection}"
            normal_request()

        # the errors of the data are not those of their minimum or maximum
        for name in ("minimum", "maximum"):
            handle = get(f'SS::SUBSET("TESTPLUGIN::asymerr2dtest()", [*], function="{name}(dim_id=0)")')
            assert handle >= 0 and uda.getIdamDataNum(handle) == 3, errors()
            assert uda.getIdamErrorType(handle) == 0 and uda.getIdamDataErrAsymmetry(handle) == 0
        normal_request()

        # a function name longer than its field: the client sees the argument-too-long code (18000) and its text
        handle = get("TESTPLUGIN::" + "f" * 2000 + "()")
        assert uda.getIdamErrorCode(handle) == 18000, uda.getIdamErrorCode(handle)
        assert b"too long" in uda.getIdamErrorMsg(handle), uda.getIdamErrorMsg(handle)
        normal_request()
        handle = get("TESTPLUGIN::array1dtest()[" + ",".join(["0:1"] * 8) + "]")   # the most components: refused later, by rank
        normal_request()

        # No request syntax selects elements by value yet (the executor has the branch): each form is an error reply
        for operation in (">=3", "<5", "!=3", ">3.5", "<=2", "~=4"):
            for signal in (f"TESTPLUGIN::asymerrtest()[{operation}]",
                           f'SS::SUBSET("TESTPLUGIN::asymerrtest()", [{operation}])',
                           f'SS::SUBSET("TESTPLUGIN::asymerrtest()", [bound={operation}])'):
                assert get(signal) < 0, f"a value subset was accepted: {signal}"
            normal_request()

    if with_signals == "1":
        check_requests(REFUSED, ACCEPTED)
        check_requests(MEMBERS_REFUSED, MEMBERS_ACCEPTED)
        check_requests(METADATA_REFUSED, [("BOTH", list(range(10)), list(range(10))),
                                          ("BOTH_DIM", list(range(10)), list(range(10))),
                                          # their own signal, read first, holds structures or a dimension given by a model
                                          ("OF_STRUCTURES", list(range(10)), list(range(10))),
                                          ("OF_MODEL", list(range(10)), list(range(10))),
                                          ("NESTED", list(range(10)), list(range(10))),
                                          ("EMPTY", [], None), ("EMPTY_BOTH", [], None), ("EMPTY_BOTH_DIM", [], None)],
                       source="12345")
        handle = get("BOTH", "12345")
        assert uda.getIdamDataErrAsymmetry(handle) == 1
        assert doubles(uda.getIdamDataErrLo(handle), 10) == list(range(10))

    # get_asis leaves out the corrections of the signal's XML, not the selection, member, reform and function that were asked for
    def everything(signal, source=""):
        handle = get(signal, source)
        if handle < 0 or uda.getIdamErrorCode(handle) != 0:
            return errors()
        n = uda.getIdamDataNum(handle)
        rank = uda.getIdamRank(handle)
        kind = uda.getIdamErrorType(handle)
        stored = []                         # with no error type the content of the client's error arrays is not defined
        if kind in number_types:
            arrays = uda.getIdamDataErrHi(handle), uda.getIdamDataErrLo(handle)
            stored = [array and ctypes.string_at(array, n * ctypes.sizeof(number_types[kind])) for array in arrays]
        return (rank, [uda.getIdamDimNum(handle, d) for d in range(rank)], values(handle), dim_values(handle) if rank == 1 else None,
                kind, stored)

    def as_stored(signal, source=""):
        uda.udaSetProperty(b"get_asis")
        try:
            return everything(signal, source)
        finally:
            uda.udaResetProperty(b"get_asis")

    if with_test_plugin == "1":
        two = 'SS::SUBSET("TESTPLUGIN::asymerr2dtest()", '
        assert as_stored(two + "[1:3, 0:2])")[:3] == (2, [2, 2], [1.0, 2.0, 5.0, 6.0])
        assert as_stored(two + "[2, *], reform)")[:3] == (1, [3], [2.0, 6.0, 10.0])
        assert as_stored(two + '[1:3], function="maximum(dim_id=1)")')[:3] == (1, [2], [9.0, 10.0])
        for request in ("TESTPLUGIN::asymerrtest()", "TESTPLUGIN::asymerrtest()[1:3]", 'SS::SUBSET("TESTPLUGIN::asymerrtest()", [1:3])',
                        two + "[1:3, 0:2])", two + "[2, *], reform)", two + '[1:3], function="maximum(dim_id=1)")',
                        two + '[2, *], reform, function="minimum()")', two + "[70])", two + '[1:3], function="nonsense()")'):
            assert as_stored(request) == everything(request), request

    if with_signals == "1":
        for request in [item[0] for item in MEMBERS_REFUSED + MEMBERS_ACCEPTED] + [composite("ONE", after="<!-- -->")]:
            assert as_stored(request) == everything(request), request
        for name in ("BOTH", "BOTH_DIM", "LOWER", "EMPTY_BOTH"):
            assert as_stored(name, "12345") == everything(name, "12345"), name
        ten = [float(i) for i in range(10)]
        for request, stored in (("DOUBLED", ten), ('SS::SUBSET("DOUBLED", [1:3])', [1.0, 2.0]),
                                ('SS::SUBSET("DOUBLED", [1:3], function="maximum()")', [2.0])):
            assert everything(request, "12345")[2] == [2 * value for value in stored], (request, everything(request, "12345"))
            assert as_stored(request, "12345")[2] == stored, (request, as_stored(request, "12345"))
    normal_request()

    # forms the parser has no branch for, an index that does not fit, and text that is not a number
    for operation in (">=1", "<=0.5", "!=3", "=2", "abc", "99999999999999999999", "1:abc"):
        handle = get(subset_function % (data_file, operation))
        assert handle < 0, f"subset function accepted [{operation}]"
        assert errors(), f"no error stack for [{operation}]"
        normal_request()

    # text longer than the fields it is copied to, on both routes: an error reply, then the connection serves the next request
    long_text = "m" * 1100
    for form in ('SS::SUBSET("BYTES::read(path=%s)", [1:3], member="' + long_text + '")',
                 'SS::SUBSET("BYTES::read(path=%s)", [1:3], function="' + long_text + '")',
                 'SS::SUBSET("' + "s" * 1100 + '", [1:3])'):
        handle = get(form % data_file if "%s" in form else form)
        assert handle < 0 or uda.getIdamErrorCode(handle) != 0, "an over-long SS::SUBSET field was accepted"
        normal_request()
    for attribute in ("data", "member", "function"):
        document = ('<?xml version="1.0"?><action><signal><subset %s="%s" operation=":" bound="0" dimid="0"/></signal></action>'
                    % (attribute, long_text))
        handle = get(document)
        assert handle < 0 or uda.getIdamErrorCode(handle) != 0, "an over-long XML attribute was accepted: " + attribute
        normal_request()

    # more operations than a subset has dimensions, in a list
    for operation in (",".join(["0:1"] * 9), ",".join(["0:1"] * 40)):
        assert get(xml % (data_file, operation)) < 0, "XML subset with too many operations was accepted"
        assert errors()
        normal_request()

    for operation in (">=1", "&lt;=0.5", "abc", "99999999999999999999"):
        handle = get(xml % (data_file, operation))
        assert handle < 0, f"XML subset accepted [{operation}]"
        assert errors(), f"no error stack for XML [{operation}]"
        normal_request()


def integration(server, library, plugin, test_plugin=None, signals_plugin=None):
    with tempfile.TemporaryDirectory(prefix="uda-subset-parse-") as temporary:
        root = Path(temporary).resolve()
        allowed = root / "allowed"
        allowed.mkdir()
        data_file = allowed / "file.bin"
        data_file.write_bytes(CONTENT)
        configuration = root / "plugins.conf"
        configuration.write_text(f"BYTES,function,bytesPlugin,{Path(plugin).name},*,2,1,1,Bytes,BYTES::read()\n")
        plugin_dir = root / "plugins"      # the server loads every plugin library from one directory
        plugin_dir.mkdir()
        for library_file in (plugin, test_plugin, signals_plugin):
            if library_file:
                (plugin_dir / Path(library_file).name).symlink_to(Path(library_file).resolve())
        if test_plugin:
            with configuration.open("a") as lines:
                lines.write(f"TESTPLUGIN,function,testplugin,{Path(test_plugin).name},*,1,1,1,Test,testplugin::help()\n")
        if signals_plugin:
            with configuration.open("a") as lines:
                lines.write(f"SIGNALS,function,signalsPlugin,{Path(signals_plugin).name},*,1,1,1,Signals,SIGNALS::read()\n")
                lines.write(f"SIGNALSMETA,function,signalsMetadata,{Path(signals_plugin).name},*,1,1,1,Metadata,SIGNALSMETA::get()\n")

        base = {key: value for key, value in os.environ.items()
                if not key.startswith("UDA_") and key not in ("LD_PRELOAD", "EXTERNAL_USER")}
        server_env = dict(base)
        server_env.update(UDA_LOG=temporary, UDA_LOG_LEVEL="DEBUG", UDA_LOG_MODE="a",
                          UDA_PLUGIN_CONFIG=str(configuration), UDA_PLUGIN_DIR=str(plugin_dir),
                          UDA_SERVER_SSL_AUTHENTICATE="OFF", UDA_CLIENT_SSL_AUTHENTICATE="OFF", UDA_LANDLOCK="false",
                          UDA_DOWNLOADABLE_PATHS=str(allowed))
        if signals_plugin:
            server_env.update(UDA_METADATA_PLUGIN="SIGNALSMETA")
        client_env = dict(base)
        client_env.update(UDA_CLIENT_SSL_AUTHENTICATE="OFF")
        build_root = Path(server).resolve().parents[2]
        library_paths = sorted({str(path.parent) for path in list(build_root.rglob("*.so")) + list(build_root.rglob("*.dylib"))})
        library_paths += [path for path in server_env.get("LD_LIBRARY_PATH", "").split(":") if path]
        for env in (server_env, client_env):
            env["LD_LIBRARY_PATH"] = ":".join(library_paths)

        def logs():
            return "\n".join(path.read_text(errors="replace") for path in root.glob("*.log"))

        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(15 * SCALE)
            request = subprocess.Popen([sys.executable, __file__, "--client", library, str(listener.getsockname()[1]),
                                        str(data_file), "1" if test_plugin else "0", "1" if signals_plugin else "0"], env=client_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            process = None
            try:
                try:
                    connection = listener.accept()[0]
                except socket.timeout:
                    request.kill()
                    raise AssertionError("the client did not connect:\n" + request.communicate()[0].decode(errors="replace"))
                with connection:
                    process = subprocess.Popen([server], env=server_env, stdin=connection,
                                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                output, _ = request.communicate(timeout=120 * SCALE)
                process.wait(timeout=30 * SCALE)
            finally:
                for child in (request, process):
                    if child is not None and child.poll() is None:
                        child.kill()
                        child.wait()
        text = output.decode(errors="replace")
        assert request.returncode == 0, f"{text}\n{logs()}"
        assert process.returncode == 0, f"the server exited with {process.returncode}\n{logs()}"
        print("subset operations: ok")


if __name__ == "__main__":
    if sys.argv[1] == "--client":
        client(*sys.argv[2:])
    else:
        integration(*sys.argv[1:6])
