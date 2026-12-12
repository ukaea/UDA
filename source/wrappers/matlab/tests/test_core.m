function tests = test_core
    tests = functiontests(localfunctions);
end

function setupOnce(testCase)
    folder = string(fileparts(mfilename('fullpath')));
    % Bind the list first: MATLAB does not allow dot indexing into py.sys.path directly.
    search_path = py.sys.path;
    search_path.insert(int32(0), folder);
    addTeardown(testCase, @remove_python_path, folder);
    testCase.TestData.fixtures = py.importlib.import_module("matpyuda_test_fixtures");
end

function remove_python_path(folder)
    search_path = py.sys.path;
    search_path.remove(folder);
end

function test_client_properties(testCase)
    client = matpyuda.Client();
    save_client_settings(testCase, client);
    client.port = 12345;
    client.server = 'unused.example';
    verifyEqual(testCase, client.port, int32(12345));
    verifyEqual(testCase, client.server, "unused.example");

    client.set_property("get_meta", false);
    verifyEqual(testCase, client.get_property("get_meta"), false);
    client.set_property("get_meta", true);
    verifyEqual(testCase, client.get_property("get_meta"), true);
    client.set_property("timeout", 60);
    verifyEqual(testCase, client.get_property("timeout"), int64(60));
end

function test_batch(testCase)
    client = matpyuda.Client(testCase.TestData.fixtures.BatchClient());
    result = client.get_batch(["plugin::read(x=1,y=2)"; "scalar"], 12345);
    assertSize(testCase, result, [1, 2]);
    verifyEqual(testCase, result{1}, "plugin::read(x=1,y=2)|12345");
    verifyEqual(testCase, result{2}.data, int64(10));

    result = client.get_batch({'hello', 'other'}, ["", "run"]);
    verifyEqual(testCase, result, {"hello|", "other|run"});
    verifyEqual(testCase, client.get_batch(strings(0, 1)), cell(1, 0));
    verifyError(testCase, @() client.get_batch("a", ["b", "c"]), ...
        "matpyuda:BatchLengthMismatch");
end

function test_signal(testCase)
    signal = matpyuda.get_signal(testCase.TestData.fixtures.array_signal());
    verifyEqual(testCase, signal.data, single([1, 2, 3; 4, 5, 6]));
    verifyEqual(testCase, signal.errors, single([7, 8, 9; 10, 11, 12]));
    verifyEqual(testCase, signal.dims(1).data, [0, 1]);
    verifyEqual(testCase, signal.dims(2).data, [0, 1, 2]);
    verifyEqual(testCase, signal.meta.exp_number, int64(42));
    verifyEqual(testCase, signal.meta.signal_name, uint8('fixture'));
    verifyEqual(testCase, signal.signal_name, "fixture");

    scalar = matpyuda.get_signal(testCase.TestData.fixtures.scalar_signal());
    verifyEqual(testCase, scalar.data, int64(10));
    verifyEmpty(testCase, scalar.errors);
    verifyEmpty(testCase, scalar.dims);
    verifyEqual(testCase, scalar.meta, struct);
end

function test_child_names_are_made_valid_and_unique(testCase)
    client = matpyuda.Client(testCase.TestData.fixtures.BatchClient());
    tree = client.convert_pyuda_obj_to_matlab_type(testCase.TestData.fixtures.awkward_tree());
    verifyEqual(testCase, fieldnames(tree.children)', ...
        {'x1st_child', 'x1st_child_1', 'a_b', 'a_b_1'});
    verifyEqual(testCase, tree.child_names, ["1st-child", "1st_child", "a-b", "a_b"]);
    verifyEqual(testCase, tree.children.x1st_child.data, int32(1));
    verifyEqual(testCase, tree.children.x1st_child_1.data, int32(2));
    verifyEqual(testCase, tree.children.a_b_1.data, int32(4));
    verifyEmpty(testCase, tree.children.x1st_child.children);
    verifyEqual(testCase, tree.children.x1st_child.child_names, strings(1, 0));
end

function test_python_integers_are_int64(testCase)
    verifyEqual(testCase, matpyuda.get_attribute_value(py.int(7)), int64(7));
    verifyEqual(testCase, matpyuda.get_attribute_value(py.list({int64(1), py.int("1099511627776")})), ...
        int64([1, 1099511627776]));
    verifyEqual(testCase, matpyuda.get_attribute_value(py.int("9223372036854775808")), uint64(9223372036854775808));
    verifyError(testCase, @() matpyuda.get_attribute_value(py.int("18446744073709551616")), ...
        "matpyuda:IntegerOutOfRange");
end

function test_asymmetric_3d_signal_without_swapped_axes(testCase)
    signal = matpyuda.get_signal(testCase.TestData.fixtures.cube_signal());
    [i, j, k] = ndgrid(0:1, 0:2, 0:3);
    expected = double(i * 12 + j * 4 + k);
    verifyEqual(testCase, signal.data, expected);
    verifyEqual(testCase, signal.errors, expected + 100);
    verifyEqual(testCase, arrayfun(@(d) numel(d.data), signal.dims), [2, 3, 4]);
end

function test_missing_errors_are_empty(testCase)
    signal = matpyuda.get_signal(testCase.TestData.fixtures.no_error_signal());
    verifyEqual(testCase, signal.data, single([1, 2, 3]));
    verifyEmpty(testCase, signal.errors);
end

function test_array_conversion(testCase)
    arrays = testCase.TestData.fixtures.arrays();
    verifyEqual(testCase, matpyuda.get_np_data(arrays{1}), single([1, 2, 3]));
    verifyEqual(testCase, matpyuda.get_np_data(arrays{2}), ...
        intmax("int64") - int64([1, 0]));
    verifyEqual(testCase, matpyuda.get_np_data(arrays{3}), ...
        intmax("uint64") - uint64([1, 0]));
    expected = cat(3, [0, 4, 8; 12, 16, 20], [1, 5, 9; 13, 17, 21], ...
        [2, 6, 10; 14, 18, 22], [3, 7, 11; 15, 19, 23]);
    verifyEqual(testCase, matpyuda.get_np_data(arrays{4}), expected);
    verifyEqual(testCase, matpyuda.get_np_data(arrays{5}), ...
        complex(single([1, 3]), single([2, 4])));
    verifySize(testCase, matpyuda.get_np_data(arrays{6}), [0, 3]);
end

function test_structured_and_video(testCase)
    fixtures = testCase.TestData.fixtures;
    client = matpyuda.Client(fixtures.BatchClient());
    tree = client.convert_pyuda_obj_to_matlab_type(fixtures.tree());
    verifyEqual(testCase, fieldnames(tree.children)', {'item', 'item_1'});
    verifyEqual(testCase, tree.children.item.data, int32(1));
    verifyEqual(testCase, tree.children.item_1.data, int32(2));
    verifyEqual(testCase, tree.child_names, ["item", "item"]);

    video = client.convert_pyuda_obj_to_matlab_type(fixtures.video());
    verifyEqual(testCase, video.frames(1).k, uint8([1, 2, 3; 4, 5, 6]));
    verifyEqual(testCase, video.frame_times, 0.5);
    verifyError(testCase, @() client.convert_pyuda_obj_to_matlab_type(py.object()), ...
        "matpyuda:UnsupportedResult");
end
