---
layout: default
title: UDA Development
nav_order: 9
has_children: true
---

# UDA development
{:.no_toc}

This section is for people changing UDA itself. To write a plugin, see
[Creating a UDA plugin]({{ '/creating_plugins' | relative_url }}). For the design of the code, see the
[architecture explorer]({{ '/architecture/' | relative_url }}).

## Set up

1. Fork [ukaea/UDA](https://github.com/ukaea/UDA) on GitHub and clone your fork (keep the tags: `git fetch --tags`
   if the version reads `0.0.0`).
2. Build with debug symbols, into an install prefix you own:

   ```sh
   cmake -G Ninja -B build \
       -DBUILD_SHARED_LIBS=ON \
       -DCMAKE_BUILD_TYPE=Debug \
       -DCMAKE_INSTALL_PREFIX="$HOME/uda"
   cmake --build build
   cmake --install build
   ```

   The dependencies are listed in [Build the server from source]({{ '/server_installation/build' | relative_url }}).
   Leave `UDA_BUILD_TESTS` at its default (`ON`) so that you can [run the tests]({{ '/development/tests' | relative_url }}).
3. [Start a development server]({{ '/development/dev-server' | relative_url }}) from that prefix. It needs no root access.

## In this section

| To | Go to |
|---|---|
| Run a throwaway server as yourself | [Run a development server]({{ '/development/dev-server' | relative_url }}) |
| Run the unit tests and plugin tests | [Run the tests]({{ '/development/tests' | relative_url }}) |
| Step through client and server with gdb | [Debug the server]({{ '/development/debugging' | relative_url }}) |
| Cut a release or a release candidate | [Releases and release candidates]({{ '/development/releases' | relative_url }}) |
| Look up install layouts, components and consumer targets | [CMake reference]({{ '/cmake' | relative_url }}) |

## Contributing

See [CONTRIBUTING.md](https://github.com/ukaea/UDA/blob/main/CONTRIBUTING.md) for how to submit a change.

## Where each old section went
{:.no_toc}

Sections of the previous single page, for old links and bookmarks.

| Old section | Now |
|---|---|
| <span id="setting-up-a-development-environment"></span>Setting up a development environment | [#set-up](#set-up) |
| <span id="creating-a-development-build"></span>Creating a development build | [#set-up](#set-up) |
| <span id="run-the-development-server"></span>Run the development server | [development/dev-server]({{ '/development/dev-server' | relative_url }}) |
| <span id="running-a-development-server-under-xinetd"></span>Running a development server under xinetd | [development/dev-server]({{ '/development/dev-server' | relative_url }}) |
| <span id="running-a-development-server-under-launchd-macos"></span>Running a development server under launchd (MacOS) | [development/dev-server#macos]({{ '/development/dev-server#macos' | relative_url }}) |
| <span id="running-a-fat-client-client-and-server-in-one-process"></span>Running a fat client | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="running-tests"></span>Running tests | [development/tests]({{ '/development/tests' | relative_url }}) |
| <span id="server-socket-connection-is-open-and-receiving-connections"></span>Server socket connection is open | [development/dev-server#check-the-socket-alone]({{ '/development/dev-server#check-the-socket-alone' | relative_url }}) |
| <span id="client-server-communication-working-as-expected"></span>Client-server communication working as expected | [development/dev-server]({{ '/development/dev-server' | relative_url }}) |
| <span id="running-the-uda-test-suite"></span>Running the UDA test suite | [development/tests#plugin-tests-against-a-server]({{ '/development/tests#plugin-tests-against-a-server' | relative_url }}) |
| <span id="writing-new-tests"></span>Writing new tests | [development/tests#add-a-test]({{ '/development/tests#add-a-test' | relative_url }}) |
| <span id="debugging"></span>Debugging | [development/debugging]({{ '/development/debugging' | relative_url }}) |
| <span id="server-debugging-procedure"></span>Server debugging procedure | [development/debugging]({{ '/development/debugging' | relative_url }}) |
| <span id="pausing-the-client-side-execution-using-gdb"></span>Pausing the client-side execution using gdb | [development/debugging#1-pause-the-client]({{ '/development/debugging#1-pause-the-client' | relative_url }}) |
| <span id="breaking-into-the-server-process"></span>Breaking into the server process | [development/debugging#2-attach-to-the-server]({{ '/development/debugging#2-attach-to-the-server' | relative_url }}) |
| <span id="unlocking-the-client-side-process-and-debugging-the-server"></span>Unlocking the client-side process and debugging the server | [development/debugging#3-release-the-client]({{ '/development/debugging#3-release-the-client' | relative_url }}) |
| <span id="code-style-conventions"></span>Code style conventions | [.clang-format](https://github.com/ukaea/UDA/blob/main/.clang-format) in the repository root |
| <span id="package-breakdown"></span>Package breakdown | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="server"></span>Server | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="client-server"></span>Client-server | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="client"></span>Client | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="plugins"></span>Plugins | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="structures"></span>Structures | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="security"></span>Security | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="serialisation"></span>Serialisation | [architecture/]({{ '/architecture/' | relative_url }}) |
| <span id="contents"></span>Contents | (the page itself) |
