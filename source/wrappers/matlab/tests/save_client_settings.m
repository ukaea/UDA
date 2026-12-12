function save_client_settings(testCase, client)
% pyuda stores these settings for the entire MATLAB Python process.
  addTeardown(testCase, @restore, client, client.server, client.port, ...
    client.get_property("get_meta"), client.get_property("timeout"));
end

function restore(client, server, port, get_meta, timeout)
  client.reset_connection();
  client.server = server;
  client.port = port;
  client.set_property("get_meta", get_meta);
  client.set_property("timeout", timeout);
end
