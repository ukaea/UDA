workspace "Universal Data Access (UDA)" "Architecture of the UDA 2.10 release: develop at ece4e325, plus 2.10 branches still awaiting merge (marked Pending, Pending under repair, or Later in the 2.10 status property)." {
    model {
        user = person "Scientist or Application Developer" "Retrieves scientific data through a language API or the CLI."
        operator = person "Site Operator" "Deploys the server and configures certificates, data access, plugins, and runtime policy."
        analysisApp = softwareSystem "Scientific Analysis Application" "A notebook, script, workflow, or native program using UDA." "External"
        dataSources = softwareSystem "Scientific Data Sources" "Site-managed data files, catalogues, databases, and instrument data services." "External,Security"
        upstream = softwareSystem "Upstream UDA Endpoint" "A separately deployed UDA instance reached by the forwarding plugin." "External,Security"
        memcached = softwareSystem "Memcached" "Optional cache service for deployments with Memcached support enabled." "External,Optional"
        identityProvider = softwareSystem "OpenID Connect Provider" "Issues the access tokens that clients present, and publishes the discovery document and signing keys (JWKS) the server verifies them with." "External,Security,Optional"

        uda = softwareSystem "UDA" "Provides a uniform, plugin-driven API for reading scientific data and supports writes through plugins that implement them." {
            !docs documentation
            !adrs decisions

            interfaces = container "Language Bindings and Tools" "Expose the native API to scientific applications and command-line users. The MATLAB toolbox calls pyuda through MATLAB's Python interface." "Language wrappers / CLI" {
                properties {
                    "Source" "source/wrappers, source/wrappers/matlab, source/bin"
                }
            }

            client = container "Thin Client Library" "Builds requests, manages connections to UDA servers, and exposes results through native data handles." "C/C++ library" "Security" {
                clientApi = component "Client API" "Accepts GET, batch GET, and PUT calls and returns data handles or errors. udaCancelAPI(), or Ctrl-C when enabled, aborts the session of a GET in progress." "C/C++" {
                    properties {
                        "Source" "source/client/udaGetAPI.cpp, source/client/udaPutAPI.cpp, source/client/interruptCancel.cpp"
                        "2.10 status" "Cancellation in develop (off by default in C and C++; pyuda Ctrl-C mode opt-in). Later: batch error policies (raise with index, collect), feature/get-batch-policy-2.10, uda-8xg.21 and .48"
                    }
                }
                clientRequests = component "Request Builder" "Creates request entries from signal and source strings or PUT instructions and payload blocks." "C/C++" {
                    properties {
                        "Source" "source/client/makeClientRequestBlock.cpp"
                    }
                }
                clientConnection = component "Connection Manager" "Selects a host, opens or reuses a socket, and closes it on shutdown, failure, or cancellation. Publishes the socket to the session canceller, which sends one TCP urgent byte and shuts the socket down." "TCP" {
                    properties {
                        "Source" "source/client/connection.cpp, source/client/startup.cpp, source/clientserver/sessionCancel.h"
                    }
                }
                clientAuthentication = component "Client TLS and Bearer Token" "Applies the TLS mode (off, server-only, or mutual) with the configured CA and, for mutual TLS, certificate and key. Reads an access token from UDA_AUTH_TOKEN and sends it only over TLS with hostname verification (UDA_ALLOW_TOKEN_WITHOUT_TLS=1 is a development override)." "OpenSSL / X.509 / OAuth 2.0 bearer token" "Security,Optional" {
                    properties {
                        "Source" "source/authentication/udaClientSSL.cpp, source/client/udaClient.cpp"
                    }
                }
                clientProtocol = component "Client Protocol" "Negotiates the peer version (protocol 11 in 2.10, lower of the two peers) and exchanges request, status, and result records." "XDR records over TCP or TLS" {
                    properties {
                        "Source" "source/client/udaClient.cpp, source/clientserver/protocol2.cpp, docs/protocol/protocol-11.md"
                        "2.10 status" "Pending, under repair: lossless dimension compression (CLIENT_BLOCK compressDim at v11), bugfix/compress-dims-2.10, uda-8xg.17"
                    }
                }
                clientCache = component "Client Cache" "Implements client-side file caching and optional Memcached integration, gated by build and request settings." "Files / Memcached" "Optional" {
                    properties {
                        "Source" "source/client/udaClient.cpp, source/cache"
                    }
                }
                clientHandles = component "Data Handle Store" "Retains decoded data blocks and exposes arrays, dimensions, errors, and structured data. Freeing or reusing a handle ends access to the previous result." "C/C++" {
                    properties {
                        "Source" "source/client/accAPI.cpp"
                    }
                }

                clientApi -> clientRequests "Builds request blocks with"
                clientApi -> clientProtocol "Submits the blocks to"
                clientApi -> clientHandles "Exposes results through"
                clientProtocol -> clientCache "Looks up results and stores eligible responses when configured"
                clientProtocol -> clientConnection "Obtains and uses the connection from"
                clientConnection -> clientAuthentication "Establishes mutual TLS when enabled through" "OpenSSL" "Security"
                clientProtocol -> clientHandles "Stores decoded results in"
            }

            fatClient = container "Fat Client Library" "Embeds request processing and plugin execution in the caller's process." "C/C++ library" {
                fatApi = component "Embedded Client API" "Builds native requests, calls the embedded server, and makes results available through client data handles." "C/C++"
                fatRuntime = component "Embedded Server" "Initializes its environment and catalogue, then resolves requests and coordinates reads and processing. Reports protocol version 11, matching the 2.10 client." "C/C++" {
                    properties {
                        "Source" "source/server/fatServer.cpp"
                    }
                }
                fatProcessing = component "Embedded Processing" "Applies shared server-side processing and subsetting to local results." "C/C++" {
                    properties {
                        "Source" "source/server/serverGetData.cpp, source/server/serverProcessing.cpp, source/server/serverSubsetData.cpp"
                    }
                }
                fatApi -> fatRuntime "Calls fatServer with client state and request blocks" "In-process calls"
                fatRuntime -> fatProcessing "Applies configured transformations through"
                fatRuntime -> fatApi "Returns status and populated data blocks to" "In-process data structures"
            }

            server = container "UDA Server" "Serves the accepted connection, resolves requests, and invokes native data-access plugins." "C/C++ executable" "Security" {
                startup = component "Server Startup" "Opens logs, applies configured filesystem policy, initializes transport and plugins, arms session abort on the connection (SIGURG), then enters the request loop." "C/C++" "Security" {
                    properties {
                        "Source" "source/server/udaServer.cpp"
                        "2.10 status" "Pending: TCP_NODELAY on the inherited connection socket, bugfix/server-nodelay-2.10"
                    }
                }
                serverEndpoint = component "Server Protocol and Request Loop" "Negotiates versions, decodes XDR requests, and encodes status, metadata, and results. Holds a session abort while a request is read and, for a PUT, until its reply is sent." "TCP / XDR" "Security" {
                    properties {
                        "Source" "source/server/udaServer.cpp, source/server/writer.cpp"
                        "2.10 status" "Pending, under repair: bugfix/compress-dims-2.10 (uda-8xg.17) is intended to validate dimension models before sending and report an invalid model as a request error. Later: batch reply layout and per-request failures, feature/get-batch-policy-2.10 (uda-8xg.21, .48)"
                    }
                }
                serverAuthentication = component "Server TLS and Token Validation" "Applies the TLS mode with the server credentials, CA and optional CRL. With OIDC enabled, verifies the client's bearer token (signature against the issuer's JWKS, issuer, audience, lifetime, claim policy) and keeps the verified claims for plugins. Refusals are written to an audit log." "OpenSSL / X.509 / JWT" "Security,Optional" {
                    properties {
                        "Source" "source/authentication, source/server/handshake_auth.cpp"
                        "Build" "ENABLE_TLS, ENABLE_OIDC_AUTH (implies TLS); SSLAUTHENTICATION is the legacy name for ENABLE_OIDC_AUTH"
                    }
                }
                landlock = component "Filesystem Policy Setup" "Installs configured Linux Landlock rules for uda_server before TLS and plugin initialization." "Linux Landlock ABI 3+" "Security,Optional" {
                    properties {
                        "Source" "source/server/landlock.cpp, source/server/landlock_config.cpp"
                        "Condition" "ENABLE_LANDLOCK and runtime policy; uda_server only"
                    }
                    perspectives {
                        "Security" "The Linux kernel enforces the installed filesystem policy for the worker and its plugins." "High"
                    }
                }
                logging = component "Server Logging" "Records startup diagnostics, access events, server errors, and debug information." "C/C++ / log files"
                requestRouter = component "Request Routing" "Resolves parsed requests by protocol, format, device, extension, or configured defaults." "C/C++" {
                    properties {
                        "Source" "source/server/serverPlugin.cpp, source/clientserver/makeRequestBlock.cpp"
                    }
                }
                requestProcessor = component "Data Retrieval and Processing" "Coordinates cache access, retrieval, derived signal evaluation, subsetting, and requested result conversions." "C/C++" {
                    properties {
                        "Source" "source/server/udaServer.cpp, source/server/serverGetData.cpp, source/server/serverProcessing.cpp, source/server/serverSubsetData.cpp"
                    }
                }
                genericResolver = component "Generic Signal Resolver" "Uses the configured metadata plugin to map generic signal names to signal and data-source records." "C/C++" {
                    properties {
                        "Configuration" "UDA_METADATA_PLUGIN"
                        "Source" "source/server/serverGetData.cpp, source/server/serverPlugin.cpp"
                    }
                }
                pluginRegistry = component "Plugin Registry" "Reads the catalogue, registers built-in and external plugins, and keeps operational status, cache policy, handles, and entry points. A plugin whose library failed to load is reported as an error when requested." "In-memory registry" {
                    properties {
                        "Source" "source/server/initPluginList.cpp"
                    }
                }
                pluginLoader = component "Dynamic Library Loader" "Opens selected shared libraries and resolves configured entry-point symbols." "dlopen / dlsym or platform equivalent" "Security" {
                    properties {
                        "Source" "source/server/getPluginAddress.cpp"
                        "2.10 status" "Pending: lazy loading at first use, opt-in with UDA_PLUGIN_LAZY_LOAD=1 (feature/lazy-plugin-loading-2.10, uda-8xg.26); refusal of libraries without this release's plugin ABI stamp, not on Windows (feature/plugin-abi-stamp-2.10)"
                    }
                }
                pluginDispatcher = component "Plugin Invocation" "Checks plugin visibility and availability, negotiates the interface version (the lower of the registered version and the host's), calls the entry point, and collects its result, errors, and log output." "C ABI / function pointers" "Security" {
                    properties {
                        "Source" "source/server/serverGetData.cpp, source/server/serverPlugin.cpp"
                    }
                }
                serverCache = component "Server Cache" "Looks up and stores eligible data blocks through the optional Memcached backend." "Memcached" "Optional"

                startup -> logging "Opens logs and records diagnostics"
                startup -> landlock "Applies configured policy before TLS and plugin initialization" "Linux kernel API" "Security"
                startup -> serverAuthentication "Starts mutual TLS on the accepted socket when enabled" "TLS" "Security"
                startup -> serverEndpoint "Initializes XDR streams and enters the request loop" "In-process calls" "Security"
                startup -> pluginRegistry "Initializes once per server process"
                serverEndpoint -> logging "Writes request and error information to"
                serverEndpoint -> requestRouter "Passes parsed request entries to"
                requestRouter -> pluginRegistry "Resolves configured plugins through"
                serverEndpoint -> requestProcessor "Retrieves and processes the routed requests through"
                requestProcessor -> serverCache "Looks up and writes eligible data blocks through"
                requestProcessor -> genericResolver "Resolves generic signal names through"
                genericResolver -> pluginRegistry "Finds the configured metadata plugin and checks its eligibility"
                requestProcessor -> pluginDispatcher "Invokes the selected plugin on a cache miss through"
                pluginDispatcher -> pluginRegistry "Checks visibility and obtains the operational entry point from"
                requestProcessor -> serverEndpoint "Supplies response data or errors to"
                pluginRegistry -> pluginLoader "Resolves configured libraries and symbols through"
            }

            plugins = container "Plugin Libraries" "Native modules loaded into the server or embedded caller to access data or perform site-specific operations." "C/C++ shared libraries" "Security" {
                pluginAbi = component "Plugin ABI and Helpers" "Defines the versioned entry-point contract (interface v2: verified claims, then the host log sink) and helpers that report through the plugin's diagnostics. The deprecated API is kept in libuda_plugins_legacy. Out-of-tree builds use the installed uda_plugin() and UDA::plugins, or pkg-config uda-plugins." "C ABI / C++ helpers" {
                    properties {
                        "Source" "source/plugins/pluginStructs.h, source/plugins/udaPlugin.h, source/plugins/legacy, source/clientserver/udaDiagnostics.h, cmake/plugins.cmake"
                    }
                }
                pluginModules = component "Data Access and Utility Plugins" "Perform file reads, utility calls, and site-specific access or writes where implemented." "C/C++ entry points" "Security" {
                    properties {
                        "Default local modules" "bytes, help, template, testplugin"
                        "Optional source modules" "hdf5, keyvalue, viewport; selected with BUILD_PLUGINS"
                    }
                }
                forwardingPlugin = component "UDA Forwarding Plugin" "Uses the thin-client API to retrieve data from a separate UDA endpoint." "C/C++ entry point" "Security" {
                    properties {
                        "Source" "source/plugins/uda/uda_plugin.cpp"
                        "Condition" "Default build unless BUILD_PLUGINS overrides selection; routing must select it"
                    }
                }
                pluginModules -> pluginAbi "Uses request, result, and error helpers from"
                forwardingPlugin -> pluginAbi "Uses the invocation contract and result helpers from"
            }

            runtimeConfiguration = container "Runtime Configuration" "Installed configuration files for startup, site overrides, policy, and plugin registration." "Shell fragments and CSV" "Configuration,Security" {
                coreConfig = component "Core Server Settings" "Sets defaults for startup, logging, cache, TLS, sandboxing, and catalogue location." "udaserver.cfg" "Configuration"
                machineConfig = component "Machine-specific Settings" "Applies matching host or DNS-domain settings." "machine.d/<host-or-domain>.cfg" "Configuration"
                pluginEnvironmentConfig = component "Plugin Environment Fragments" "Sourced after machine configuration and can extend or override earlier settings." "plugins.d/*.cfg" "Configuration"
                pluginCatalogue = component "Plugin Catalogue" "Registers plugin protocol or format, class, symbol, library, method, ABI version, cache policy, visibility, and examples." "udaPlugins.conf CSV" "Configuration"

                coreConfig -> machineConfig "Is sourced before a matching override in" "Shell"
                machineConfig -> pluginEnvironmentConfig "Is sourced before site and plugin fragments in" "Shell"
                pluginEnvironmentConfig -> pluginCatalogue "Can override the path of" "UDA_PLUGIN_CONFIG"
            }

            interfaces -> client "Calls the native API in thin-client builds" "Native library API"
            interfaces -> fatClient "Calls the native API in embedded builds" "Native library API"
            client -> server "Exchanges request, status, and result records with" "XDR over TCP or TLS" "Security" {
                perspectives {
                    "Security" "Crosses the network boundary. TLS encrypts the connection and authenticates the server (and, in mutual mode, the client); with OIDC enabled, the bearer token authenticates the caller." "High"
                }
            }
            clientProtocol -> server "Exchanges versioned XDR records with" "TCP / TLS" "Security"
            client -> serverEndpoint "Sends XDR request records to" "TCP / TLS" "Security"
            client -> serverAuthentication "Presents a bearer token in the CLIENT_BLOCK AUTHENTICATION_BLOCK when configured" "Protocol 11 / TLS" "Security"
            clientConnection -> startup "Aborts the session of a request in progress with one TCP urgent byte" "TCP out-of-band data"
            serverEndpoint -> client "Returns server status and, on success, result records to" "XDR over TCP or TLS"
            fatRuntime -> runtimeConfiguration "Reads process environment and the selected catalogue from"
            fatRuntime -> plugins "Loads and invokes selected plugins in" "In-process plugin ABI"
            startup -> runtimeConfiguration "Uses the environment inherited from the launcher and configuration files in"
            landlock -> runtimeConfiguration "Reads filesystem policy settings from" "Environment variables" "Security"
            serverAuthentication -> runtimeConfiguration "Reads TLS settings originating in" "Environment variables" "Security"
            pluginRegistry -> runtimeConfiguration "Reads the configured catalogue and environment from"
            pluginRegistry -> pluginCatalogue "Parses plugin descriptors from" "CSV"
            genericResolver -> plugins "Calls the configured metadata plugin in" "IDAM_PLUGIN_INTERFACE v1 or v2"
            pluginLoader -> plugins "Loads libraries and resolves entry points from" "Dynamic library calls" "Security"
            pluginDispatcher -> plugins "Invokes the selected entry point in" "IDAM_PLUGIN_INTERFACE v1 or v2" "Security" {
                perspectives {
                    "Security" "Native plugin code executes with the host process's authority, subject to its runtime policy." "High"
                }
            }
            pluginDispatcher -> pluginModules "Calls data access and utility entry points in" "IDAM_PLUGIN_INTERFACE v1 or v2" "Security"
            pluginDispatcher -> forwardingPlugin "Calls the forwarding entry point in" "IDAM_PLUGIN_INTERFACE v1 or v2" "Security"
            server -> pluginModules "Runs the selected data access or utility plugin in-process" "Native plugin ABI" "Security"
            server -> forwardingPlugin "Runs the forwarding plugin for routed requests" "Native plugin ABI" "Security"
            forwardingPlugin -> upstream "Retrieves data through the thin-client API from" "UDA XDR over TCP or TLS" "Security"
            pluginModules -> dataSources "Reads data or applies plugin-specific writes to" "Filesystem, library, database, or service API" "Security"
            serverAuthentication -> identityProvider "Fetches discovery and signing keys (JWKS) from" "HTTPS" "Security"
            clientCache -> memcached "Reads and stores cached data when configured using" "Memcached protocol"
            serverCache -> memcached "Reads and stores cached data when configured using" "Memcached protocol"
        }

        user -> analysisApp "Uses for scientific analysis"
        user -> interfaces "Runs tools and calls bindings through" "CLI or language API"
        analysisApp -> interfaces "Submits scientific data requests through" "Language API"
        analysisApp -> client "Can call the native API directly in" "C API"
        user -> identityProvider "Obtains an access token from, outside UDA" "OAuth 2.0"
        operator -> runtimeConfiguration "Maintains installed configuration and runtime policy in" "Files and environment" "Security"

        thinClientEnvironment = deploymentEnvironment "Thin Client" {
            deploymentNode "Client Host" "Workstation or application host." {
                deploymentNode "Analysis or CLI Process" "Hosts the thin client and any language binding in use." "OS process" {
                    containerInstance interfaces
                    thinClientInstance = containerInstance client
                }
                fileCache = infrastructureNode "Local File Cache" "Optional client-side cache directory." "Filesystem" "Optional"
            }
            deploymentNode "Server Host" "Host serving socket-activated requests." {
                socketActivator = infrastructureNode "Socket Activation Service" "Accepts connections on the configured port (56565 by default)." "systemd, xinetd, or launchd" {
                    properties {
                        "systemd template" "All IPv4 interfaces; 100 total connections; 30 per source"
                        "xinetd template" "IPv4; 100 instances; 30 per source"
                        "launchd template" "Localhost; inetd-compatible per-connection activation"
                        "Exit status" "0 for a normal close; 128 + SIGURG (151 on Linux) for a session the client aborted, listed in SuccessExitStatus of uda@.service"
                    }
                }
                launcher = infrastructureNode "Server Launcher" "Loads core, machine, and plugin configuration before starting the server for the accepted connection." "udaserver.sh"
                deploymentNode "Connection-scoped Server Process" "Serves one accepted connection until shutdown, timeout, or a client abort. It leads its own process group so that an abort also stops child processes its plugins started." "OS process" {
                    instances "0..N"
                    thinServerInstance = containerInstance server
                    containerInstance plugins
                }
                configurationInstance = containerInstance runtimeConfiguration
                serverState = infrastructureNode "Logs and Scratch" "Startup and server logs, plugin output capture, and work files. Paths depend on the install layout and site configuration." "Filesystem"
            }
            deploymentNode "Site Data Infrastructure" {
                softwareSystemInstance dataSources
                softwareSystemInstance upstream
                softwareSystemInstance memcached
                softwareSystemInstance identityProvider
            }

            thinClientInstance -> socketActivator "Opens a connection to" "TCP"
            thinClientInstance -> fileCache "Reads and writes when enabled" "Filesystem"
            socketActivator -> launcher "Starts a worker with the accepted socket" "Socket activation"
            launcher -> configurationInstance "Sources configuration from" "Shell"
            launcher -> thinServerInstance "Starts the server with the connected socket" "Inherited standard input"
            launcher -> serverState "Writes startup and redirected server output to" "Filesystem"
            thinServerInstance -> serverState "Writes logs and work files to" "Filesystem"
        }

        fatClientEnvironment = deploymentEnvironment "Fat Client" {
            deploymentNode "Application Host" "Runs the analysis application or CLI." {
                deploymentNode "Analysis or CLI Process" "Hosts the binding, embedded server code, and loaded native plugins in one process." "OS process" {
                    containerInstance interfaces
                    containerInstance fatClient
                    containerInstance plugins
                }
                containerInstance runtimeConfiguration
            }
            deploymentNode "Site Data Infrastructure" {
                softwareSystemInstance dataSources
                softwareSystemInstance upstream
            }
        }
    }

    views {
        systemContext uda "SystemContext" "People and external systems that interact with UDA." {
            include *
            autoLayout lr
        }

        container uda "Containers" "Native libraries, server, plugins, and configuration across thin and embedded use." {
            include *
            autoLayout lr
        }

        component client "ThinClientComponents" "Request construction, connection state, protocol, caching, and result handles." {
            include *
            autoLayout lr
        }

        component fatClient "FatClientComponents" "Request and plugin execution within the application process." {
            include *
            autoLayout lr
        }

        component server "ServerComponents" "Startup, request routing, retrieval, native plugin dispatch, and response encoding." {
            include *
            autoLayout lr
        }

        component plugins "PluginComponents" "Native ABI, local plugin modules, and UDA forwarding." {
            include *
            autoLayout lr
        }

        component runtimeConfiguration "ConfigurationComponents" "Configuration sources and their startup precedence." {
            include *
            autoLayout lr
        }

        component server "ServerSecurityBase" {
            include *
        }
        filtered ServerSecurityBase include "Security" "ServerSecurity" "Network, mutual TLS, Linux filesystem policy, and native plugin invocation."

        component plugins "PluginSecurityBase" {
            include *
        }
        filtered PluginSecurityBase include "Security" "PluginSecurity" "Native invocation and access to scientific data sources."

        dynamic uda "RemoteDataRequest" "A GET or batch GET through a thin client and remote server, illustrated on a cache miss." {
            user -> interfaces "Requests one signal or a batch of signals"
            interfaces -> client "Calls the thin-client GET API"
            client -> server "Negotiates the protocol on a new connection and sends the request entries"
            server -> plugins "Invokes the selected plugin for an uncached request"
            plugins -> dataSources "Obtains source-specific data"
            server -> client "Returns server status and, on success, data blocks"
            autoLayout lr
        }

        dynamic uda "ConnectionLifecycle" "One thin-client connection carrying two requests before explicit shutdown." {
            client -> server "Opens TCP, establishes TLS if configured, and sends the initial CLIENT_BLOCK (from protocol 11 with the bearer token when configured)"
            server -> client "Returns the initial SERVER_BLOCK so the peers can select their common protocol version"
            client -> server "Sends client properties and the first request on the established connection"
            server -> client "Returns status and the successful result"
            client -> server "Reuses the socket for a second request"
            server -> client "Returns a SERVER_BLOCK with a nonfatal request error and omits the result records"
            client -> server "Sends a CLIENT_BLOCK with CLOSEDOWN and closes the connection"
            autoLayout lr
        }

        dynamic uda "WireExchange" "A successful remote GET with optional metadata and a legacy compound result." {
            client -> server "Sends CLIENT_BLOCK with request options (from protocol 11 an optional AUTHENTICATION_BLOCK) and REQUEST_BLOCK with the signal and source entries"
            server -> client "Sends SERVER_BLOCK with the status and error stack"
            server -> client "Sends metadata records when the client requested metadata"
            server -> client "Sends DATA_BLOCK_LIST with typed data blocks, dimensions, and data errors"
            server -> client "Sends follow-on records for applicable compound results"
            autoLayout lr
        }

        dynamic client "ThinClientGet" "Request construction, network exchange, and native handle storage for an uncached GET." {
            clientApi -> clientRequests "Builds one request entry per signal and source pair"
            clientApi -> clientProtocol "Submits the request block"
            clientProtocol -> clientCache "Checks configured caches when the lookup code is enabled"
            clientProtocol -> clientConnection "Opens or reuses a connection for a network request"
            clientProtocol -> server "Sends CLIENT_BLOCK and REQUEST_BLOCK and receives status and results"
            clientProtocol -> clientHandles "Stores decoded DATA_BLOCKs and associates them with native handles"
            clientApi -> clientHandles "Exposes results and their dimensions through the handles"
            autoLayout lr
        }

        dynamic server "ServerGet" "Server-side handling of routed GET entries, including one representative cache miss." {
            serverEndpoint -> requestRouter "Routes each decoded request entry"
            requestRouter -> pluginRegistry "Resolves its source and plugin type"
            serverEndpoint -> requestProcessor "Passes routed requests for data retrieval"
            requestProcessor -> serverCache "Checks Memcached when configured"
            requestProcessor -> pluginDispatcher "Retrieves the result on a cache miss"
            pluginDispatcher -> plugins "Calls the selected entry point with request and result structures"
            requestProcessor -> serverCache "Writes an eligible result when caching is available"
            requestProcessor -> serverEndpoint "Supplies processed results or errors"
            serverEndpoint -> client "Sends SERVER_BLOCK, followed by result records on success"
            autoLayout lr
        }

        dynamic uda "AuthenticatedRemoteRequest" "A fresh remote connection using TLS and, with OIDC enabled, a bearer token." {
            user -> identityProvider "Obtains an access token outside UDA and exports it as UDA_AUTH_TOKEN"
            user -> interfaces "Requests scientific data"
            interfaces -> client "Calls the thin-client API with the TLS mode and token configured"
            client -> server "Establishes TLS (server-only or mutual) and sends the token in the initial CLIENT_BLOCK"
            server -> identityProvider "Fetches discovery and the JWKS when not already cached"
            server -> client "Refuses an invalid token with a distinct error, or accepts the session"
            server -> plugins "Dispatches requests with the verified claims on the plugin interface (v2)"
            server -> client "Returns the response over the established TLS connection"
            autoLayout lr
        }

        dynamic uda "CancelledRequest" "A client aborts the server session of a long-running GET; the next request opens a new connection." {
            interfaces -> client "Calls GET; another thread calls udaCancelAPI(), or Ctrl-C arrives with cancellation enabled"
            client -> server "Sends one TCP urgent byte and shuts the socket down"
            server -> plugins "SIGURG: stops child processes in the server's group and exits at once with 128 + SIGURG (151 on Linux, 144 on macOS), even inside a plugin; the abort is deferred while a request is being read and, for a PUT, until its reply has been sent"
            client -> server "Opens a new connection for the next request, after the cancelled call returned UDA_REQUEST_CANCELLED"
            autoLayout lr
        }

        dynamic uda "FatClientRequest" "A GET processed by plugins in the caller's process." {
            user -> interfaces "Requests scientific data"
            interfaces -> fatClient "Calls the embedded client API"
            fatClient -> plugins "Resolves and calls the selected plugin in-process"
            plugins -> dataSources "Obtains data accessible from the application host"
            autoLayout lr
        }

        dynamic fatClient "EmbeddedGet" "Native request and result structures cross the embedded client/server boundary." {
            fatApi -> fatRuntime "Calls fatServer with CLIENT_BLOCK and REQUEST_BLOCK"
            fatRuntime -> plugins "Initializes the catalogue as needed and dispatches the request"
            fatRuntime -> fatProcessing "Applies requested server-side transformations"
            fatRuntime -> fatApi "Returns SERVER_BLOCK and DATA_BLOCK_LIST for native handle storage"
            autoLayout lr
        }

        dynamic uda "ForwardedGet" "An original server delegates a GET to a separately deployed UDA endpoint." {
            interfaces -> client "Calls GET for a routed source"
            client -> server "Sends the original request"
            server -> plugins "Dispatches to the uda plugin"
            plugins -> upstream "Uses the native thin-client API to open or reuse a second connection and retrieve the result"
            server -> client "Returns the forwarded result or error over the original connection"
            autoLayout lr
        }

        dynamic uda "RemotePut" "A PUT to a plugin that implements the requested operation." {
            interfaces -> client "Calls the native PUT API with an instruction and payload"
            client -> server "Sends CLIENT_BLOCK, REQUEST_BLOCK, and the PUTDATA_BLOCK_LIST record"
            server -> plugins "Passes the PUT instruction and payload through the plugin ABI"
            plugins -> dataSources "Performs the plugin-defined write when the destination is external"
            server -> client "Returns server status and any result data"
            autoLayout lr
        }

        dynamic server "ServerStartup" "Startup inside uda_server after the launcher has sourced configuration and passed the socket." {
            startup -> runtimeConfiguration "Uses the process environment inherited from udaserver.sh"
            startup -> logging "Opens server logs"
            startup -> landlock "Applies configured filesystem policy before TLS or plugin loading"
            startup -> serverAuthentication "Establishes TLS on the connected socket if configured"
            startup -> serverEndpoint "Creates XDR streams"
            startup -> pluginRegistry "Initializes the process-local plugin registry"
            startup -> serverEndpoint "Runs the XDR handshake and negotiates the protocol version"
            serverEndpoint -> client "Acknowledges the initial CLIENT_BLOCK with SERVER_BLOCK"
            startup -> serverEndpoint "Enters the request loop after a successful handshake"
            autoLayout lr
        }

        dynamic server "PluginInitialisation" "Discovery and dynamic library initialization during server startup." {
            startup -> pluginRegistry "Initializes the process-local registry"
            pluginRegistry -> runtimeConfiguration "Reads the selected catalogue and environment"
            pluginRegistry -> pluginLoader "Requests configured shared libraries and entry points (pending: deferred to first use with UDA_PLUGIN_LAZY_LOAD=1)"
            pluginLoader -> plugins "Opens libraries and resolves configured symbols (pending: refuses a library without this release's ABI stamp)"
            autoLayout lr
        }

        dynamic server "PluginRequestDispatch" "Selection and invocation of an operational plugin for a parsed request." {
            requestRouter -> pluginRegistry "Resolves the requested source against the catalogue"
            requestProcessor -> pluginDispatcher "Passes request and result structures"
            pluginDispatcher -> pluginRegistry "Checks visibility for external-user mode and looks up the operational entry point"
            pluginDispatcher -> plugins "Calls it through IDAM_PLUGIN_INTERFACE at the negotiated version and collects the result, errors, and log output"
            autoLayout lr
        }

        dynamic server "GenericSignalGet" "A generic GET resolves a signal through the metadata catalogue before reading its data." {
            serverEndpoint -> requestRouter "Classifies the decoded request as a generic signal"
            serverEndpoint -> requestProcessor "Retrieves the generic signal after a cache miss"
            requestProcessor -> genericResolver "Resolves the signal and its data source"
            genericResolver -> pluginRegistry "Finds UDA_METADATA_PLUGIN and checks availability and visibility"
            genericResolver -> plugins "Calls the metadata plugin for signal and data-source records"
            requestProcessor -> pluginDispatcher "Uses the resolved format or rebuilt request to select the reader"
            pluginDispatcher -> pluginRegistry "Checks visibility and finds the operational reader"
            pluginDispatcher -> plugins "Reads the resolved data source"
            requestProcessor -> serverEndpoint "Supplies the result or reports a lookup or read error"
            autoLayout lr
        }

        deployment * thinClientEnvironment "ThinClientDeployment" "Socket-activated server with one worker per active connection." {
            include *
            exclude "thinClientInstance -> thinServerInstance"
            exclude "thinServerInstance -> thinClientInstance"
            autoLayout lr
        }

        deployment * fatClientEnvironment "FatClientDeployment" "Embedded server and plugins in the analysis or CLI process." {
            include *
            autoLayout lr
        }

        image clientHandles "RequestAndResultCode" {
            image diagrams/request-and-result.svg
            title "Request, response, and client handle structures"
        }

        image pluginDispatcher "PluginInvocationCode" {
            image diagrams/plugin-invocation.svg
            title "Plugin registration and invocation structures"
        }

        styles {
            element "Person" {
                shape person
                background #08427b
                color #ffffff
            }
            element "Software System" {
                background #1168bd
                color #ffffff
            }
            element "Container" {
                background #438dd5
                color #000000
            }
            element "Component" {
                background #85bbf0
                color #000000
            }
            element "External" {
                background #e5e7eb
                color #111827
            }
            element "Infrastructure Node" {
                shape roundedbox
                background #e5e7eb
                color #111827
            }
            element "Configuration" {
                background #fef3c7
                color #422006
            }
            element "Optional" {
                border dashed
            }
            relationship "Security" {
                color #9f1239
                thickness 3
            }
        }
    }

    configuration {
        scope softwaresystem
    }
}
