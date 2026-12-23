// Lazy plugin loading (uda-8xg.26): with UDA_PLUGIN_LAZY_LOAD=1 the server registers external plugins at start and
// opens their libraries at first use. Uses the real HELP, LEGACYTEST and TESTPLUGIN libraries of this build.

#include <catch2/catch_test_macros.hpp>

#include <dlfcn.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <common/uda_env_options.hpp>
#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaDiagnostics.h>
#include <plugins/udaPlugin.h>
#include <server/getPluginAddress.h>
#include <server/initPluginList.h>
#include <server/pluginInterface.h>
#include <server/pluginLoader.h>
#include <server/pluginLoaderCore.h>
#include <server/serverPlugin.h>

void resetPlugins(const PLUGINLIST* plugin_list);

// macOS AddressSanitizer cannot run this test (uda-r3c.52). The test dlopens and dlcloses plugin libraries, and on macOS
// ASan leaves the shadow of an unloaded image poisoned. A later dlopen that maps a library over that address range then
// faults inside ASan's own registration of the new image's globals (strcmp in getsectiondata, or a memset in a static
// initialiser), at a point that moves from run to run. A 6-line instrumented dylib that is dlopen()ed and dlclose()ed in
// a loop fails the same way, and the test passes with RTLD_NODELETE: it is an ASan artefact, not a loader bug, and Linux
// ASan, which does not have the problem, runs the whole test.
#ifndef __has_feature
#define __has_feature(x) 0
#endif
#if defined(__APPLE__) && (defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer))
#define LAZY_PLUGINS_SKIP_ASAN_MACOS 1
#endif

#ifdef LAZY_PLUGINS_SKIP_ASAN_MACOS

TEST_CASE( "Lazy plugin loading is not run under macOS AddressSanitizer (uda-r3c.52)", "[lazy_plugins]" )
{
    SKIP( "dlopen/dlclose under macOS ASan faults in ASan's own image registration; see the comment at the top" );
}

#else

namespace {

// Frees the data a plugin returned in a DATA_BLOCK, also when a REQUIRE throws
struct DataBlockGuard {
    DATA_BLOCK* block;
    ~DataBlockGuard() { freeDataBlock(block); }
};

const std::string kHelp = HELP_PLUGIN_LIB;
const std::string kLegacy = LEGACYTEST_PLUGIN_LIB;
const std::string kTest = TESTPLUGIN_PLUGIN_LIB;
const std::string kMissing = "/nonexistent-dir/libmissing_plugin.so";

bool mapped(const std::string& lib)
{
    void* handle = dlopen(lib.c_str(), RTLD_NOLOAD | RTLD_LAZY);
    if (handle != nullptr) {
        dlclose(handle);
    }
    return handle != nullptr;
}

// Why a library will not load, from a plain dlopen (empty if it does), for the message of a failed REQUIRE
std::string dlopen_reason(const std::string& lib)
{
    void* handle = dlopen(lib.c_str(), RTLD_LAZY | RTLD_LOCAL);
    if (handle == nullptr) {
        const char* reason = dlerror();
        return reason != nullptr ? reason : "dlopen failed";
    }
    dlclose(handle);
    return "";
}

struct Errors {
    std::vector<std::string> messages;
    std::string log;      // the loader's log: the dlopen/dlsym reason of a failed load, shown with a failed REQUIRE
    static void log_sink(void* context, int, const char*, int, const char* message)
    {
        static_cast<Errors*>(context)->log += std::string(message) + "\n";
    }
    static int sink(void* context, int, const char*, int, const char* message)
    {
        static_cast<Errors*>(context)->messages.emplace_back(message);
        return 0;
    }
    UDA_DIAGNOSTICS diag()
    {
        UDA_DIAGNOSTICS d = {};
        d.error_function = sink;
        d.error_context = this;
        d.log_function = log_sink;
        d.log_context = this;
        d.log_level = UDA_LOG_ERROR;
        return d;
    }
};

// Collects log messages, as the server's log does
struct LogCollector {
    std::string text;
    static void sink(void* context, int, const char*, int, const char* message)
    {
        static_cast<LogCollector*>(context)->text += message;
    }
};

struct EnvVar {
    std::string name;
    EnvVar(const char* n, const char* value) : name(n)
    {
        if (value != nullptr) setenv(n, value, 1); else unsetenv(n);
    }
    ~EnvVar() { unsetenv(name.c_str()); }
};

// A server plugin list read from a registration file, as the server does at start
struct Registered {
    std::string conf = "/tmp/uda_lazy_plugins_XXXXXX";
    ENVIRONMENT environment = {};
    PLUGINLIST list = {};
    std::unique_ptr<EnvVar> config;

    explicit Registered(const std::string& extra = "")
    {
        int fd = mkstemp(conf.data());
        close(fd);
        std::ofstream out(conf);
        out << "HELP,function,helpPlugin," << kHelp << ",*,2,1,1,Service Discovery,HELP::services()\n"
            << "LEGACYTEST,function,legacyTestPlugin," << kLegacy << ",*,1,1,1,Legacy API test,LEGACYTEST::raise()\n"
            << "TESTPLUGIN,function,testplugin," << kTest << ",*,2,1,1,Test plugin,TESTPLUGIN::plugin()\n"
            << "MISSING,function,missingPlugin," << kMissing << ",*,2,1,1,A library that is not there,MISSING::fn()\n"
            << "NOSYMBOL,function,noSuchSymbol," << kHelp << ",*,2,1,1,A symbol that is not there,NOSYMBOL::fn()\n"
            << extra;
        out.close();
        config = std::make_unique<EnvVar>("UDA_PLUGIN_CONFIG", conf.c_str());
        strcpy(environment.api_delim, "::");
        initPluginList(&list, &environment);
    }
    ~Registered()
    {
        // Close each entry's own handle (one dlopen each), so that no library stays mapped into the next test case
        for (int i = 0; i < list.count; ++i) {
            if (list.plugin[i].pluginHandle != nullptr) {
                dlclose(list.plugin[i].pluginHandle);
            }
        }
        free(list.plugin);
        unlink(conf.c_str());
    }

    PLUGIN_DATA* find(const char* format)
    {
        for (int i = 0; i < list.count; ++i) {
            if (strcmp(list.plugin[i].format, format) == 0) return &list.plugin[i];
        }
        FAIL("plugin not registered: " << format);
        return nullptr;
    }
};

bool is_loaded(const PLUGIN_DATA* p) { return p->idamPlugin != nullptr && p->pluginHandle != nullptr; }

} // namespace

// Lazy cases come first: they check that libraries are not mapped yet, which later cases would spoil.

TEST_CASE( "Lazy: external plugins are registered but not loaded", "[lazy_plugins]" )
{
    REQUIRE_FALSE( mapped(kHelp) );
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;

    for (const char* name : {"HELP", "LEGACYTEST", "TESTPLUGIN", "MISSING", "NOSYMBOL"}) {
        const PLUGIN_DATA* p = r.find(name);
        INFO( name );
        REQUIRE( p->status == UDA_PLUGIN_OPERATIONAL );
        REQUIRE( p->idamPlugin == nullptr );
        REQUIRE( p->pluginHandle == nullptr );
    }
    REQUIRE_FALSE( mapped(kHelp) );
    REQUIRE_FALSE( mapped(kLegacy) );
    REQUIRE_FALSE( mapped(kTest) );
}

TEST_CASE( "Lazy: the first use loads only that plugin", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;
    Errors errors;
    UDA_DIAGNOSTICS diag = errors.diag();

    const int rc = udaEnsurePluginLoaded(r.find("LEGACYTEST"), &diag);
    INFO( errors.log );
    REQUIRE( rc == 0 );
    REQUIRE( is_loaded(r.find("LEGACYTEST")) );
    REQUIRE( mapped(kLegacy) );
    REQUIRE_FALSE( mapped(kTest) );
    REQUIRE( r.find("TESTPLUGIN")->idamPlugin == nullptr );

    // already loaded: nothing happens, with no error
    PLUGINFUNP first = r.find("LEGACYTEST")->idamPlugin;
    REQUIRE( udaEnsurePluginLoaded(r.find("LEGACYTEST"), &diag) == 0 );
    REQUIRE( r.find("LEGACYTEST")->idamPlugin == first );
    REQUIRE( errors.messages.empty() );
}

TEST_CASE( "Lazy: a load error is reported at first use, with eager's message, and is final", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;

    for (const char* name : {"MISSING", "NOSYMBOL"}) {
        PLUGIN_DATA* p = r.find(name);
        INFO( name );
        Errors errors;
        UDA_DIAGNOSTICS diag = errors.diag();

        REQUIRE( udaEnsurePluginLoaded(p, &diag) == 999 );
        REQUIRE( p->status == UDA_PLUGIN_NOT_OPERATIONAL );
        REQUIRE( p->idamPlugin == nullptr );
        REQUIRE( errors.messages.size() == 1 );
        REQUIRE( errors.messages[0] == pluginLoadFailure(p) );                  // what a client of an eager server sees
        REQUIRE( errors.messages[0].find("/nonexistent-dir") == std::string::npos );    // no server paths
        REQUIRE( errors.messages[0].find(kHelp.substr(0, kHelp.rfind('/'))) == std::string::npos );

        // no retry, no repeated error records
        errors.messages.clear();
        REQUIRE( udaEnsurePluginLoaded(p, &diag) == 0 );
        REQUIRE( errors.messages.empty() );
    }
}

TEST_CASE( "Lazy: a plugin calling a plugin that is not loaded yet loads it", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;

    auto parent = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    REQUEST_DATA request = {};
    initRequestData(&request);
    udaInitHostPluginInterface(parent.get());
    parent->request_data = &request;
    parent->environment = &r.environment;
    parent->pluginList = &r.list;

    closeUdaError();      // nothing left on the server's global stack by an earlier case
    REQUIRE_FALSE( is_loaded(r.find("LEGACYTEST")) );
    REQUIRE( udaCallPlugin(parent.get(), "LEGACYTEST::raise()") != 0 );          // the child raises "legacy raise"
    INFO( dlopen_reason(kLegacy) );
    REQUIRE( is_loaded(r.find("LEGACYTEST")) );
    // Where the deprecated API's record is depends on how the plugin's addIdamError() was bound. With
    // libuda_plugins_legacy it is collected onto the parent's stack when the call ends (macOS, Windows). On ELF the
    // plugin's addIdamError() binds to the server library's own, which the test links as a shared library as the server
    // does, so the record is on the server's global stack and the server collects it (concatUdaError) at the end of the
    // request. Either reaches the client: look in both.
    auto server_stack = std::make_unique<UDA_ERROR_STACK>();
    server_stack->nerrors = 0;
    concatUdaError(server_stack.get());
    closeUdaError();
    int raised = 0;
    const UDA_ERROR_STACK* stacks[] = {&parent->error_stack, server_stack.get()};
    for (const UDA_ERROR_STACK* stack : stacks) {
        for (unsigned i = 0; i < stack->nerrors; ++i) {
            raised += std::string(stack->idamerror[i].msg) == "legacy raise" ? 1 : 0;
        }
    }
    REQUIRE( raised == 1 );      // reported once: not lost, not duplicated
    REQUIRE_FALSE( is_loaded(r.find("TESTPLUGIN")) );

    SECTION( "a plugin that cannot be loaded is an error on the caller's stack" ) {
        parent->error_stack.nerrors = 0;
        REQUIRE( udaCallPlugin(parent.get(), "MISSING::fn()") != 0 );
        bool reported = false;
        for (unsigned i = 0; i < parent->error_stack.nerrors; ++i) {
            reported = reported || std::string(parent->error_stack.idamerror[i].msg) == pluginLoadFailure(r.find("MISSING"));
        }
        REQUIRE( reported );
    }

    SECTION( "a plugin that failed to load is not tried again, and fails the same way" ) {
        LogCollector log;
        parent->log_function = LogCollector::sink;
        parent->log_context = &log;
        parent->log_level = UDA_LOG_DEBUG;

        for (const char* name : {"MISSING", "NOSYMBOL"}) {
            INFO( name );
            log.text.clear();
            const std::string call = std::string(name) + "::fn()";
            PLUGIN_DATA* p = r.find(name);

            parent->error_stack.nerrors = 0;
            const int first = udaCallPlugin(parent.get(), call.c_str());
            REQUIRE( first != 0 );
            const unsigned first_records = parent->error_stack.nerrors;
            const std::string first_message = parent->error_stack.idamerror[first_records - 1].msg;
            REQUIRE( first_message == pluginLoadFailure(p) );
            REQUIRE( p->status == UDA_PLUGIN_NOT_OPERATIONAL );
            REQUIRE( log.text.find("Cannot ") != std::string::npos );     // the loader logged why, once

            // the second dispatch: the same error, one record, and the loader is not run again (it would log again)
            parent->error_stack.nerrors = 0;
            log.text.clear();
            REQUIRE( udaCallPlugin(parent.get(), call.c_str()) == first );
            REQUIRE( parent->error_stack.nerrors == 1 );
            REQUIRE( std::string(parent->error_stack.idamerror[0].msg) == first_message );
            REQUIRE( parent->error_stack.idamerror[0].code == 999 );
            REQUIRE( log.text.find("Cannot ") == std::string::npos );
        }
    }
}

TEST_CASE( "Lazy: the metadata plugin is loaded when it is selected", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    EnvVar metadata("UDA_METADATA_PLUGIN", "LEGACYTEST");
    Registered r;
    REQUIRE_FALSE( is_loaded(r.find("LEGACYTEST")) );

    const int id = udaServerMetaDataPluginId(&r.list, &r.environment);
    INFO( dlopen_reason(kLegacy) );
    REQUIRE( id >= 0 );
    REQUIRE( strcmp(r.list.plugin[id].format, "LEGACYTEST") == 0 );
    REQUIRE( is_loaded(r.find("LEGACYTEST")) );
}

TEST_CASE( "Lazy: reset calls only the plugins that are loaded", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;
    Errors errors;
    UDA_DIAGNOSTICS diag = errors.diag();
    REQUIRE( udaEnsurePluginLoaded(r.find("HELP"), &diag) == 0 );

    resetPlugins(&r.list);

    REQUIRE( is_loaded(r.find("HELP")) );
    for (const char* name : {"LEGACYTEST", "TESTPLUGIN", "MISSING", "NOSYMBOL"}) {
        INFO( name );
        REQUIRE( r.find(name)->idamPlugin == nullptr );      // a reset did not load them
        REQUIRE( r.find(name)->pluginHandle == nullptr );
    }
    REQUIRE( r.find("MISSING")->status == UDA_PLUGIN_OPERATIONAL );    // and did not try
}

TEST_CASE( "Lazy: HELP::services lists registered plugins that are not loaded yet", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;
    Errors errors;
    UDA_DIAGNOSTICS diag = errors.diag();
    REQUIRE( udaEnsurePluginLoaded(r.find("HELP"), &diag) == 0 );

    auto iface = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    REQUEST_DATA request = {};
    initRequestData(&request);
    strcpy(request.function, "services");
    DATA_BLOCK data_block = {};
    initDataBlock(&data_block);
    DataBlockGuard data_block_guard{&data_block};
    udaInitHostPluginInterface(iface.get());
    iface->request_data = &request;
    iface->environment = &r.environment;
    iface->pluginList = &r.list;
    iface->data_block = &data_block;

    REQUIRE( udaInvokePlugin(iface.get(), r.find("HELP")) == 0 );
    REQUIRE( data_block.data != nullptr );
    const std::string listing(data_block.data);
    REQUIRE( listing.find("LEGACYTEST") != std::string::npos );      // registered, not tried yet
    REQUIRE( listing.find("TESTPLUGIN") != std::string::npos );
    REQUIRE_FALSE( is_loaded(r.find("LEGACYTEST")) );
}

TEST_CASE( "Eager is unchanged: every plugin is loaded at start and a failure is final at start", "[lazy_plugins]" )
{
    EnvVar eager("UDA_PLUGIN_LAZY_LOAD", nullptr);
    Registered r;

    for (const char* name : {"HELP", "LEGACYTEST", "TESTPLUGIN"}) {
        INFO( name );
        INFO( std::string("dlopen of LEGACYTEST: ") + dlopen_reason(kLegacy) );
        REQUIRE( r.find(name)->status == UDA_PLUGIN_OPERATIONAL );
        REQUIRE( is_loaded(r.find(name)) );
    }
    for (const char* name : {"MISSING", "NOSYMBOL"}) {
        INFO( name );
        REQUIRE( r.find(name)->status == UDA_PLUGIN_NOT_OPERATIONAL );
        REQUIRE( r.find(name)->idamPlugin == nullptr );
    }

    // ensure is a no-op on eager entries, loaded or failed
    Errors errors;
    UDA_DIAGNOSTICS diag = errors.diag();
    PLUGINFUNP before = r.find("HELP")->idamPlugin;
    REQUIRE( udaEnsurePluginLoaded(r.find("HELP"), &diag) == 0 );
    REQUIRE( r.find("HELP")->idamPlugin == before );
    REQUIRE( udaEnsurePluginLoaded(r.find("MISSING"), &diag) == 0 );
    REQUIRE( errors.messages.empty() );
}

TEST_CASE( "UDA_PLUGIN_LAZY_LOAD spellings", "[lazy_plugins]" )
{
    for (const char* on : {"1", "true", "TRUE", "yes", "on"}) {
        EnvVar v("UDA_PLUGIN_LAZY_LOAD", on);
        INFO( on );
        Registered r;
        REQUIRE( r.find("HELP")->idamPlugin == nullptr );
    }
    for (const char* off : {"0", "false", "no", "off", "", "banana"}) {      // an unknown value stays eager
        EnvVar v("UDA_PLUGIN_LAZY_LOAD", off);
        INFO( off );
        Registered r;
        REQUIRE( is_loaded(r.find("HELP")) );
    }
}

TEST_CASE( "Lazy: with UDA_PLUGIN_FAIL_ON_LOAD set a missing library is not fatal at start, and is reported at first use",
           "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    EnvVar fail("UDA_PLUGIN_FAIL_ON_LOAD", "1");
    uda::common::env_config::reset_plugin_fail_on_load();    // read once per process: read it again with this value
    Registered r;        // MISSING is registered, though eager mode would exit here
    REQUIRE( r.find("MISSING")->status == UDA_PLUGIN_OPERATIONAL );

    Errors errors;
    UDA_DIAGNOSTICS diag = errors.diag();
    REQUIRE( udaEnsurePluginLoaded(r.find("MISSING"), &diag) == 999 );    // reported, and not fatal
    REQUIRE( r.find("MISSING")->status == UDA_PLUGIN_NOT_OPERATIONAL );
    uda::common::env_config::reset_plugin_fail_on_load();    // and do not leave the value behind for other cases
}

TEST_CASE( "Lazy: a plugin is opened once however often it is used", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;
    Errors errors;
    UDA_DIAGNOSTICS diag = errors.diag();

    PLUGIN_DATA* p = r.find("HELP");
    REQUIRE( udaEnsurePluginLoaded(p, &diag) == 0 );
    void* handle = p->pluginHandle;
    PLUGINFUNP funp = p->idamPlugin;
    for (int i = 0; i < 3; ++i) {
        REQUIRE( udaEnsurePluginLoaded(p, &diag) == 0 );
    }
    REQUIRE( p->pluginHandle == handle );       // no further dlopen: a second one would return a new reference
    REQUIRE( p->idamPlugin == funp );
    REQUIRE( dlclose(handle) == 0 );             // one reference is ours to drop; the test's own close follows
    p->pluginHandle = dlopen(kHelp.c_str(), RTLD_LAZY);
    REQUIRE( p->pluginHandle != nullptr );
}

TEST_CASE( "Lazy: a library whose symbol is missing is not left mapped", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;
    REQUIRE_FALSE( mapped(kHelp) );
    Errors errors;
    UDA_DIAGNOSTICS diag = errors.diag();

    REQUIRE( udaEnsurePluginLoaded(r.find("NOSYMBOL"), &diag) == 999 );
    REQUIRE_FALSE( mapped(kHelp) );              // opened for the symbol lookup, and closed again
    REQUIRE( r.find("NOSYMBOL")->pluginHandle == nullptr );
}

TEST_CASE( "Lazy: the library path and dlerror reach the log of a version 1 caller", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;

    auto parent = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    REQUEST_DATA request = {};
    initRequestData(&request);
    udaInitHostPluginInterface(parent.get());
    LogCollector log;
    parent->log_function = LogCollector::sink;
    parent->log_context = &log;
    parent->log_level = 0;
    parent->interfaceVersion = 1;        // a plugin of the first interface version calling another plugin
    parent->request_data = &request;
    parent->environment = &r.environment;
    parent->pluginList = &r.list;

    REQUIRE( udaCallPlugin(parent.get(), "MISSING::fn()") != 0 );
    REQUIRE( log.text.find(kMissing) != std::string::npos );

    // the second request for the failed plugin reports the same message as the first and as a data request does
    parent->error_stack.nerrors = 0;
    REQUIRE( udaCallPlugin(parent.get(), "MISSING::fn()") != 0 );
    bool reported = false;
    for (unsigned i = 0; i < parent->error_stack.nerrors; ++i) {
        reported = reported || std::string(parent->error_stack.idamerror[i].msg) == pluginLoadFailure(r.find("MISSING"));
    }
    REQUIRE( reported );
}

TEST_CASE( "Lazy: udaDispatchPlugin loads a plugin that is not loaded yet", "[lazy_plugins]" )
{
    EnvVar lazy("UDA_PLUGIN_LAZY_LOAD", "1");
    Registered r;

    auto parent = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    auto child = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    REQUEST_DATA request = {};
    initRequestData(&request);
    udaInitHostPluginInterface(parent.get());
    udaInitHostPluginInterface(child.get());
    parent->request_data = &request;
    parent->environment = &r.environment;
    parent->pluginList = &r.list;
    child->request_data = &request;
    child->environment = &r.environment;
    child->pluginList = &r.list;
    DATA_BLOCK data_block = {};
    initDataBlock(&data_block);
    DataBlockGuard data_block_guard{&data_block};
    child->data_block = &data_block;
    strcpy(request.function, "services");

    REQUIRE_FALSE( is_loaded(r.find("HELP")) );
    REQUIRE( udaDispatchPlugin(parent.get(), r.find("HELP"), child.get()) == 0 );
    REQUIRE( is_loaded(r.find("HELP")) );

    parent->error_stack.nerrors = 0;
    REQUIRE( udaDispatchPlugin(parent.get(), r.find("MISSING"), child.get()) != 0 );
    REQUIRE( parent->error_stack.nerrors > 0 );
}

TEST_CASE( "Eager: a plugin calling a plugin that failed to load at start gets the registered-but-not-loaded error",
           "[lazy_plugins]" )
{
    EnvVar eager("UDA_PLUGIN_LAZY_LOAD", nullptr);
    Registered r;
    REQUIRE( r.find("MISSING")->status == UDA_PLUGIN_NOT_OPERATIONAL );

    auto parent = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    REQUEST_DATA request = {};
    initRequestData(&request);
    udaInitHostPluginInterface(parent.get());
    parent->request_data = &request;
    parent->environment = &r.environment;
    parent->pluginList = &r.list;

    REQUIRE( udaCallPlugin(parent.get(), "MISSING::fn()") != 0 );
    bool reported = false;
    for (unsigned i = 0; i < parent->error_stack.nerrors; ++i) {
        reported = reported || std::string(parent->error_stack.idamerror[i].msg) == pluginLoadFailure(r.find("MISSING"));
    }
    REQUIRE( reported );
}

#endif // LAZY_PLUGINS_SKIP_ASAN_MACOS
