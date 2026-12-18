---
layout: default
title: Client installation
nav_order: 3
has_children: true
---

# UDA client installation
{:.no_toc}

To read data from a site that runs a UDA server you only need the UDA client on your own machine. The client
works on Linux, macOS and Windows.

## Quick start

For Python, install the pyuda wheel:

```sh
# Ubuntu: sudo apt install python3-venv python3-pip
python3 -m venv venv
source venv/bin/activate
python -m pip install pyuda
```

then check that it loads, and point it at a server:

```python
import pyuda

print(pyuda.__version__)

pyuda.Client.server = "uda.example.org"   # your server
pyuda.Client.port = 56565                 # or the server's port
client = pyuda.Client()
print(client.get("help::help()", ""))     # prints the HELP plugin's function list
```

The last call needs a reachable server. Use the host and port your site gives you.

## Pick a route

| You want | Go to |
|---|---|
| Python, on Linux, macOS or Windows | [Python (pip)]({{ '/client_installation/python' | relative_url }}) |
| The C and C++ libraries, or `uda_cli`, on Linux | [Build on Linux]({{ '/client_installation/linux' | relative_url }}) |
| The same on macOS | [Build on macOS]({{ '/client_installation/macos' | relative_url }}) |
| The same on Windows (MSVC or MinGW) | [Build on Windows]({{ '/client_installation/windows' | relative_url }}) |
| A container image | [Docker]({{ '/client_installation/docker' | relative_url }}) |
| Your own program linked against an installed client | [Use the installed client]({{ '/client_installation/consume' | relative_url }}) |
| The C++ or IDL wrapper built on its own | [Build the wrappers separately]({{ '/client_installation/build-wrappers' | relative_url }}) |
| The `.deb` or `.rpm` (client, server and tools together) | [Linux packages]({{ '/server_installation/packages' | relative_url }}) |

The client is a C library with a C API. The wrappers (Python, C++, IDL) are layers on top of it; see
[Wrappers]({{ '/wrappers' | relative_url }}). A source build compiles the library, the C++ wrapper and `uda_cli`
together; the Python wrapper is then built from the installed sources with pip.

## Connecting to an authenticated server

If the server requires TLS client certificates or OIDC tokens, the client must be built with TLS support
(`-DENABLE_TLS=ON`, or `-DENABLE_OIDC_AUTH=ON` for tokens; the pyuda wheels are built with both) and given its
credentials at run time. For mutual TLS with a certificate bundle, set these before each client session:

```sh
SSL_HOME="<certificate_install_dir>/.uda"

export UDA_CLIENT_TLS_MODE=mutual
export UDA_CLIENT_TLS_KEY="${SSL_HOME}/keys/<username>.key.pem"
export UDA_CLIENT_TLS_CERT="${SSL_HOME}/certs/<username>.cert.pem"
export UDA_CLIENT_TLS_CA_CERT="${SSL_HOME}/certs/uda-ca.cert.pem"
```

See [Authentication]({{ '/authentication' | relative_url }}) for the other modes, tokens, the older `UDA_CLIENT_SSL_*`
names and error codes.

## Something missing?

Open an [issue](https://github.com/ukaea/uda/issues) to ask for another wrapper language, or another platform
for the Python wheels or the Docker images.

## Where each old section went
{:.no_toc}

Sections of the previous single page, for old links and bookmarks.

| Old section | Now |
|---|---|
| <span id="installing-the-python-pyuda-client-from-pypi"></span>Installing the python pyuda client from pypi | [client_installation/python]({{ '/client_installation/python' | relative_url }}) |
| <span id="installing-the-linux-packages"></span>Installing the Linux packages | [server_installation/packages]({{ '/server_installation/packages' | relative_url }}) |
| <span id="building-a-docker-image"></span>Building a docker image | [client_installation/docker]({{ '/client_installation/docker' | relative_url }}) |
| <span id="building-the-client-from-source"></span>Building the client from source | [client_installation/linux]({{ '/client_installation/linux' | relative_url }}) |
| <span id="ubuntu"></span>Ubuntu | [client_installation/linux]({{ '/client_installation/linux' | relative_url }}) |
| <span id="alma"></span>Alma | [client_installation/linux]({{ '/client_installation/linux' | relative_url }}) |
| <span id="centos-7"></span>Centos-7 (no longer documented) | [client_installation/linux]({{ '/client_installation/linux' | relative_url }}) |
| <span id="macos"></span>MacOS | [client_installation/macos]({{ '/client_installation/macos' | relative_url }}) |
| <span id="windows-msvc"></span>Windows (MSVC) | [client_installation/windows#msvc]({{ '/client_installation/windows#msvc' | relative_url }}) |
| <span id="windows-mingw"></span>Windows (MinGW) | [client_installation/windows#mingw]({{ '/client_installation/windows#mingw' | relative_url }}) |
| <span id="testing-client-build-using-the-uda-cli"></span>Testing client build using the UDA CLI | [client_installation/linux#4-check-it]({{ '/client_installation/linux#4-check-it' | relative_url }}) |
| <span id="consuming-the-installed-client-from-cmake"></span>Consuming the installed client from CMake | [client_installation/consume]({{ '/client_installation/consume' | relative_url }}) |
| <span id="building-the-c-wrapper-against-an-installed-client"></span>Building the C++ wrapper against an installed client | [client_installation/build-wrappers#c-wrapper]({{ '/client_installation/build-wrappers#c-wrapper' | relative_url }}) |
| <span id="legacy-pkg-config-integrations"></span>Legacy pkg-config integrations | [cmake#pkg-config]({{ '/cmake#pkg-config' | relative_url }}) |
| <span id="building-the-pyuda-python-wrapper"></span>Building the pyuda python wrapper | [client_installation/python#build-from-the-installed-sources]({{ '/client_installation/python#build-from-the-installed-sources' | relative_url }}) |
| <span id="building-the-idl-wrapper-against-an-installed-client"></span>Building the IDL wrapper against an installed client | [client_installation/build-wrappers#idl-wrapper]({{ '/client_installation/build-wrappers#idl-wrapper' | relative_url }}) |
| <span id="configuring-an-authenticated-client-connection"></span>Configuring an authenticated client connection | [#connecting-to-an-authenticated-server](#connecting-to-an-authenticated-server) |
| <span id="contents"></span>Contents | (the page itself) |
