function tests = test_local_server
    tests = functiontests(localfunctions);
end

function setup(testCase)
    host = getenv("MATPYUDA_TEST_HOST");
    assumeNotEmpty(testCase, host, "Set MATPYUDA_TEST_HOST to enable the local server tests.");
    port = str2double(getenv("MATPYUDA_TEST_PORT"));
    assertTrue(testCase, isfinite(port), "Set MATPYUDA_TEST_PORT to the UDA port.");
    client = matpyuda.Client();
    save_client_settings(testCase, client);
    client.server = host;
    client.port = port;
    testCase.TestData.client = client;
end

function test_get_and_batch(testCase)
    client = testCase.TestData.client;
    client.set_property("get_meta", false);
    text = client.get("HELP::HELP()");
    verifyClass(testCase, text, "string");
    verifyGreaterThan(testCase, strlength(text), 0);

    results = client.get_batch(["HELP::HELP()", "TESTPLUGIN::scalartest()"]);
    verifyEqual(testCase, results{1}, text);
    verifyEqual(testCase, double(results{2}.data), 10);
    % The native client synthesizes zeros for this signal's error data.
    verifyEqual(testCase, double(results{2}.errors), 0);
    verifyEqual(testCase, results{2}.meta, struct);
    verifyError(testCase, @() client.get("TESTPLUGIN::matpyuda_missing_function()"), ...
        "MATLAB:Python:PyException");
end

function test_file_operations(testCase)
    fixture = getenv("MATPYUDA_TEST_FILE");
    assumeNotEmpty(testCase, fixture, "Set MATPYUDA_TEST_FILE to a server-readable text fixture.");
    client = testCase.TestData.client;
    filename = string(tempname);
    addTeardown(testCase, @delete_if_present, filename);
    text = client.get_text(fixture);
    verifyGreaterThan(testCase, strlength(text), 0);
    client.get_file(fixture, filename);
    verifyEqual(testCase, string(fileread(filename)), text);
end

function delete_if_present(filename)
    if isfile(filename)
        delete(filename);
    end
end
