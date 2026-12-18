---
layout: default
title: Using the UDA client
nav_order: 5
has_children: true
---

# Using the UDA client
{:.no_toc}

The UDA client library is a C library (`libuda_client`). The C++ and Python wrappers, and the
`uda_cli` tool, are built on it, and everything on these pages applies to them too, under
slightly different names. Install it first: [Client installation]({{ '/client_installation/' | relative_url }}).

```sh
export UDA_HOST=uda.example.org
export UDA_PORT=56565
uda_cli -h $UDA_HOST -p $UDA_PORT --request "help::help()"
```

(Pass the server to `uda_cli` with `-h`/`--host` and `-p`/`--port`: its defaults always override `UDA_HOST` and `UDA_PORT`.)

## Contents
{:.no_toc}
1. TOC
{:toc}

## Pages

| I want to... | Page |
|:-------------|:-----|
| point the client at a server, set timeouts and logging | [Connecting]({{ '/client_usage/connecting/' | relative_url }}) |
| make a request from C and read the result | [The C API]({{ '/client_usage/c-api/' | relative_url }}) |
| change how the server or client treats my requests | [Client options]({{ '/client_usage/options/' | relative_url }}) |
| fetch several signals in one round trip | [Batch requests]({{ '/client_usage/batch/' | relative_url }}) |
| understand or switch off dimension compression | [Dimension compression]({{ '/client_usage/dimension-compression/' | relative_url }}) |
| stop a request that takes too long | [Cancelling requests]({{ '/client_usage/cancelling/' | relative_url }}) |
| use C++ or Python instead of C | [Wrappers]({{ '/wrappers/' | relative_url }}) |

## Cancelling requests

`udaCancelAPI()` aborts the whole server session of a get request in progress on another
thread or in a signal handler: the blocked request returns `UDA_REQUEST_CANCELLED` (-19000) and
the next request opens a new connection. Cancellation, including Ctrl-C, is off by default.
Details and limits: [Cancelling requests]({{ '/client_usage/cancelling/' | relative_url }}).

## Dimension compression

Evenly spaced dimensions are sent as a start value and a step and rebuilt by the client. From
protocol version 11 this is lossless and `NO_DIM_COMPRESSION` switches it off. Details:
[Dimension compression]({{ '/client_usage/dimension-compression/' | relative_url }}).

## Where each old section went

These sections moved; the old links still land on this page.

| Old section | Now |
|:--|:--|
| <a id="connection-details"></a>Connection details | [Connecting]({{ '/client_usage/connecting/' | relative_url }}) |
| <a id="authentication"></a>Authentication | [Connecting: authentication]({{ '/client_usage/connecting/#authentication' | relative_url }}) |
| <a id="configuration-flags-and-settings"></a>Configuration flags and settings | [Client options]({{ '/client_usage/options/' | relative_url }}) |
| <a id="setting-options-from-each-api"></a>Setting options from each API | [Client options]({{ '/client_usage/options/#setting-options-from-each-api' | relative_url }}) |
| <a id="available-options"></a>Available options | [Client options: available options]({{ '/client_usage/options/#available-options' | relative_url }}) |
| <a id="timeout"></a>Timeout | [Client options: timeout]({{ '/client_usage/options/#timeout' | relative_url }}) |
| <a id="type-casting-of-returned-data"></a>Type-casting of returned data | [Client options: available options]({{ '/client_usage/options/#available-options' | relative_url }}) |
| <a id="ignoring-dimension-data"></a>Ignoring dimension data | [Client options: available options]({{ '/client_usage/options/#available-options' | relative_url }}) |
| <a id="behaviour-from-protocol-version-11"></a>Behaviour from protocol version 11 | [Dimension compression]({{ '/client_usage/dimension-compression/' | relative_url }}) |
| <a id="older-clients-and-servers"></a>Older clients and servers | [Dimension compression: older clients and servers]({{ '/client_usage/dimension-compression/#older-clients-and-servers' | relative_url }}) |
| <a id="batch-requests"></a>Batch requests | [Batch requests]({{ '/client_usage/batch/' | relative_url }}) |
| <a id="what-happens-on-the-server-and-limits"></a>What happens on the server, and limits | [Cancelling requests: server side and limits]({{ '/client_usage/cancelling/#what-happens-on-the-server-and-limits' | relative_url }}) |
| <a id="todo-the-get-and-put-apis"></a>The get and put APIs | [The C API]({{ '/client_usage/c-api/' | relative_url }}) |
| <a id="todo-calling-plugin-functions"></a>Calling plugin functions | [Request syntax]({{ '/client_usage/requests/#calling-a-plugin-function' | relative_url }}) |
| <a id="todo-subsetting-syntax"></a>Subsetting syntax | [Request syntax: subsetting]({{ '/client_usage/requests/#subsetting' | relative_url }}) |
