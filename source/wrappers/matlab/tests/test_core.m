function tests = test_core
    tests = functiontests(localfunctions);
end

function setupOnce(testCase)
    folder = string(fileparts(mfilename('fullpath')));
    py.sys.path.insert(int32(0), folder);
    addTeardown(testCase, @remove_python_path, folder);
    testCase.TestData.fixtures = py.importlib.import_module("matpyuda_test_fixtures");
end

function remove_python_path(folder)
    py.sys.path.remove(folder);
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
    verifyEqual(testCase, client.get_property("timeout"), int32(60));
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
    verifyEqual(testCase, signal.meta.exp_number, int32(42));
    verifyEqual(testCase, signal.meta.signal_name, uint8('fixture'));
    verifyEqual(testCase, signal.signal_name, "fixture");

    scalar = matpyuda.get_signal(testCase.TestData.fixtures.scalar_signal());
    verifyEqual(testCase, scalar.data, int64(10));
    verifyEmpty(testCase, scalar.errors);
    verifyEmpty(testCase, scalar.dims);
    verifyEqual(testCase, scalar.meta, struct);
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
    verifyEqual(testCase, tree.children("item").data, int32(1));
    verifyEqual(testCase, tree.children("item_2").data, int32(2));

    video = client.convert_pyuda_obj_to_matlab_type(fixtures.video());
    verifyEqual(testCase, video.frames(1).k, uint8([1, 2, 3; 4, 5, 6]));
    verifyEqual(testCase, video.frame_times, 0.5);
    verifyError(testCase, @() client.convert_pyuda_obj_to_matlab_type(py.object()), ...
        "matpyuda:UnsupportedResult");
end
