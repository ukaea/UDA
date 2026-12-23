---
layout: default
title: Run the tests
parent: UDA Development
nav_order: 2
---

# Run the tests
{:.no_toc}

The tests are built with the rest of UDA unless you configured with `-DUDA_BUILD_TESTS=OFF`. They use
[Catch2](https://github.com/catchorg/Catch2), which CMake downloads while it configures.

## Contents
{:.no_toc}
1. TOC
{:toc}

## Unit tests (no server)

```sh
cd <uda source dir>
ctest --test-dir build/test/unit_tests --output-on-failure
```

## Plugin tests (against a server)

Each plugin test is a Catch2 program that sends requests to a running server. It is built into
`build/test/plugins` as `plugin_test_<plugin>` (`plugin_test_testplugin`, `plugin_test_help`, ...).

The tests of `TESTPLUGIN` and the other test plugins need a server that has them registered, and the default
registry does not register them. Point the server at the test registry in `udaserver.cfg`:

```sh
echo 'export UDA_PLUGIN_CONFIG=<install-prefix>/etc/plugins/udaPlugins.test.conf' >> <install-prefix>/etc/udaserver.cfg
```

Start a [development server]({{ '/development/dev-server' | relative_url }}), then run a test with the server's
host and port:

```sh
cd <uda source dir>/build/test/plugins
export UDA_HOST=localhost
export UDA_PORT=56565
./plugin_test_testplugin
```

Without the test registry most of `plugin_test_testplugin` fails with `Error locating data plugin`; with it,
the suite passes. The server reads `udaserver.cfg` for every connection, so you do not need to restart it after
editing the file. With a packaged install the registry is `/etc/uda/plugins/udaPlugins.test.conf`.

`plugin_test_cancel` and `plugin_test_token` are not run this way: they need servers that `ctest` sets up itself.
Run them with `ctest --test-dir build/test -R SessionCancel` (and `-R AuthTokenNotKept` in a build with TLS).

## Add a test

- A plugin test is a file `test/plugins/test_<plugin>.cpp`. CMake builds it as `plugin_test_<plugin>` when the
  target `<plugin>_plugin` exists.
- Unit tests live in subdirectories of `test/unit_tests`, one per area (`client`, `server`, `authentication`,
  and so on), each with its own `CMakeLists.txt`.
