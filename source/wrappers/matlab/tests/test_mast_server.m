function tests = test_mast_server
    tests = functiontests(localfunctions);
end

function setup(testCase)
    server = getenv("MATPYUDA_MAST_HOST");
    assumeNotEmpty(testCase, server, "Set MATPYUDA_MAST_HOST to enable MAST regressions.");
    client = matpyuda.Client();
    save_client_settings(testCase, client);
    client.server = server;
    port = str2double(getenv("MATPYUDA_MAST_PORT"));
    if isnan(port)
        port = 56565;
    end
    client.port = port;
    testCase.TestData.client = client;
end

function test_get_string(testCase)
    client = testCase.TestData.client;

    s = client.get("help::help()", "");
    verifyClass(testCase, s, ?string);

end

function test_get_1d_double_signal(testCase)
    client = testCase.TestData.client;
    client.set_property("get_meta", true);

    ip = client.get("ip", "30420");
    assertClass(testCase, ip, ?matpyuda.Signal);
    verifyEqual(testCase, length(ip.data), 30000);
    verifyEqual(testCase, length(ip.dims), 1);
    verifyEqual(testCase, length(ip.dims.data), 30000);
    verifyEqual(testCase, length(ip.errors), 30000);
    verifyFalse(testCase, isequaln(ip.errors, ip.data), ...
      "Signal errors must not be populated from the signal data array.");

    verifyEqual(testCase, ip.label, "Plasma Current");
    verifyEqual(testCase, ip.units, "kA");
    verifyEqual(testCase, ip.description, "");

    assertClass(testCase, ip.meta, ?struct);
    verifyEqual(testCase, ip.meta.exp_number, int32(30420));
end


function test_get_2d_double_signal(testCase)
    client = testCase.TestData.client;
    client.set_property("get_meta", true);

    data = client.get("ayc_ne", "27999");
    assertClass(testCase, data, ?matpyuda.Signal);
    verifyEqual(testCase, size(data.data), [89, 130]);
    verifyEqual(testCase, length(data.dims), 2);
    verifyEqual(testCase, length(data.dims(1).data), 89);
    verifyEqual(testCase, length(data.dims(2).data), 130);
    verifyEqual(testCase, size(data.errors), [89, 130]);

    verifyEqual(testCase, data.label, "electron density");
    verifyEqual(testCase, data.units, "m^-3");
    verifyEqual(testCase, data.description, "");

    assertClass(testCase, data.meta, ?struct);
    verifyEqual(testCase, data.meta.exp_number, int32(27999));

end

function test_get_1d_int_signal(testCase)
  client = testCase.TestData.client;
  client.set_property("get_meta", true);
  data = client.get("EPM/OUTPUT/NUMERICALDETAILS/MAXIMUMITERATIONCOUNT", 47125);
  verifyEqual(testCase, length(data.data), 30);
  verifyEqual(testCase, data.data,int32([ 0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15, 16, ...
                                   17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29]));
end


function test_get_structured(testCase)
    client = testCase.TestData.client;
    client.set_property("get_meta", true);

    data = client.get("ane", "45125");
    verifyEqual(testCase, data.children.numEntries, 3);
    verifyEqual(testCase, length(data.children("density").data), 80000);
    verifyEqual(testCase, length(data.children("CO2").data), 80000);
    verifyEqual(testCase, length(data.children("HeNe").data), 80000);
end

function test_get_video(testCase)
    client = testCase.TestData.client;
    client.set_property("get_meta", true);
    data = client.get("NEWIPX::read(shot=47125, ipxtag=rgb, last=0)","");

    verifyEqual(testCase, size(data.frames(1).k), [480, 640]);
    verifyEqual(testCase, length(data.frame_times), 248);
    verifyEqual(testCase, data.filter, "(Da/SS)/C-CXRS/He-CXRS");
end
