// The plugin ABI: the layout of the structures shared with separately built plugins (test_plugin_abi), and the server's
// check of a plugin library's ABI stamp.

#include <catch2/catch_test_macros.hpp>

#include <dlfcn.h>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>

#include <clientserver/initStructs.h>
#include <clientserver/udaStructs.h>
#include <plugins/udaPlugin.h>
#include <plugins/pluginAbiCheck.h>
#include <plugins/pluginStructs.h>
#include <server/getPluginAddress.h>
#include <server/pluginInterface.h>
#include <server/pluginLoaderCore.h>

#ifndef ABI_FIXTURE_SUFFIX
#  error ABI_FIXTURE_SUFFIX must be the shared library suffix
#endif
#ifndef ABI_FIXTURE_DIR
#  error ABI_FIXTURE_DIR must name the directory holding the fixture plugin libraries
#endif

// ---------------------------------------------------------------------------------------------------------------------
// Layout pin. A plugin compiled against one layout and run against another reads and writes these structures at the
// wrong offsets (this is what 2.9.x plugins do on a 2.10 server). If this fails you have changed the layout of a
// structure that plugins share: bump UDA_PLUGIN_ABI_VERSION in pluginStructs.h, update this table and the version
// asserted in it, and say so in docs/api_changes.md. Do not just edit the numbers.
// LP64 layouts only (64-bit Unix): the 32-bit and Windows (LLP64, 32-bit long) layouts differ. The test skips elsewhere.

#define PIN_SIZE(T, N) STATIC_REQUIRE(sizeof(T) == (N))
#define PIN_OFFSET(T, M, N) STATIC_REQUIRE(offsetof(T, M) == (N))

TEST_CASE("plugin ABI layout is pinned", "[plugin_abi]")
{
    STATIC_REQUIRE(UDA_PLUGIN_ABI_VERSION == 2);

#if !(defined(__LP64__) || defined(_LP64))
    // Not an if constexpr: STATIC_REQUIRE on the pinned sizes is checked at compile time even in a dead branch
    SKIP("the layouts are pinned for LP64 (64-bit Unix) only");
#else
    {
        PIN_SIZE(CLIENT_BLOCK, 4240);
        PIN_SIZE(DATA_BLOCK, 8520);
        PIN_OFFSET(DATA_BLOCK, client_block, 4256);
        PIN_OFFSET(DATA_BLOCK, opaque_type, 8496);
        PIN_OFFSET(DATA_BLOCK, opaque_count, 8500);
        PIN_OFFSET(DATA_BLOCK, opaque_block, 8504);
        PIN_OFFSET(DATA_BLOCK, totalDataBlockSize, 8512);
        PIN_OFFSET(DATA_BLOCK, cachePermission, 8516);
        PIN_SIZE(DATA_BLOCK_LIST, 16);

        PIN_SIZE(IDAM_PLUGIN_INTERFACE, 61832);
        PIN_OFFSET(IDAM_PLUGIN_INTERFACE, data_block, 32);
        PIN_OFFSET(IDAM_PLUGIN_INTERFACE, request_data, 40);
        PIN_OFFSET(IDAM_PLUGIN_INTERFACE, client_block, 48);
        PIN_OFFSET(IDAM_PLUGIN_INTERFACE, error_stack, 112);
        PIN_OFFSET(IDAM_PLUGIN_INTERFACE, auth_payload, 61800);
        PIN_OFFSET(IDAM_PLUGIN_INTERFACE, log_level, 61824);

        PIN_SIZE(REQUEST_DATA, 33328);
        PIN_SIZE(ENVIRONMENT, 14396);
        PIN_SIZE(UDA_ERROR_STACK, 61684);
        PIN_SIZE(UDA_ERROR, 2056);

        // The structures a plugin fills in or reads through the interface
        PIN_SIZE(DATA_SOURCE, 40032);
        PIN_SIZE(SIGNAL_DESC, 17476);
        PIN_SIZE(SIGNAL, 20548);
        PIN_SIZE(DIMS, 2192);
        PIN_SIZE(PUTDATA_BLOCK, 64);
        PIN_SIZE(PUTDATA_BLOCK_LIST, 16);
        PIN_SIZE(NAMEVALUE, 24);
        PIN_SIZE(NAMEVALUELIST, 16);
        PIN_SIZE(USERDEFINEDTYPE, 552);
        PIN_SIZE(COMPOUNDFIELD, 808);
        PIN_SIZE(USERDEFINEDTYPELIST, 16);
        PIN_SIZE(LOGMALLOCLIST, 16);
        PIN_SIZE(SERVER_BLOCK, 64824);

        PIN_SIZE(PLUGIN_DATA, 10272);
        PIN_OFFSET(PLUGIN_DATA, interfaceVersion, 10254);
        PIN_OFFSET(PLUGIN_DATA, pluginHandle, 10256);
        PIN_OFFSET(PLUGIN_DATA, idamPlugin, 10264);
        PIN_SIZE(PLUGINLIST, 16);
    }
#endif
}

// ---------------------------------------------------------------------------------------------------------------------
// The ABI check. Each fixture library exports abi_fixture_entry.

namespace {

struct Library {
    void* handle = nullptr;
    const void* entry = nullptr;

    explicit Library(const char* name)
    {
        const std::string path = std::string(ABI_FIXTURE_DIR) + "/" + name + ABI_FIXTURE_SUFFIX;
        handle = dlopen(path.c_str(), RTLD_LOCAL | RTLD_LAZY);
        INFO(path);
        REQUIRE(handle != nullptr);
        entry = dlsym(handle, "abi_fixture_entry");
        REQUIRE(entry != nullptr);
    }
    ~Library()
    {
        if (handle != nullptr) {
            dlclose(handle);
        }
    }
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;
};

}

TEST_CASE("a plugin stamped by including the header is accepted", "[plugin_abi]")
{
    // In C too: the stamp is a weak definition, not a C++17 inline variable
    for (const char* name : {"libabi_fixture_auto", "libabi_fixture_c"}) {
        DYNAMIC_SECTION(name) {
            Library lib(name);
            CHECK(udaPluginAbiStamp(lib.handle, lib.entry) == UDA_PLUGIN_ABI_VERSION);
        }
    }
}

TEST_CASE("a plugin whose only stamp is in a library it depends on is refused", "[plugin_abi]")
{
    // The fixture links libabi_fixture_dep, which is stamped: dlsym() on the plugin's handle finds that one
    Library lib("libabi_fixture_none");
    const void* dependency_stamp = dlsym(lib.handle, UDA_PLUGIN_ABI_SYMBOL);
    REQUIRE(dependency_stamp != nullptr);   // visible through the handle
    CHECK(*static_cast<const unsigned int*>(dependency_stamp) == UDA_PLUGIN_ABI_VERSION);
    CHECK(udaPluginAbiStamp(lib.handle, lib.entry) == 0);
}

TEST_CASE("a plugin stamped with another ABI version is refused", "[plugin_abi]")
{
    Library lib("libabi_fixture_wrong");
    CHECK(udaPluginAbiStamp(lib.handle, lib.entry) == 1);    // the stamp the fixture is built with
}

// ---------------------------------------------------------------------------------------------------------------------
// getPluginAddress(): the server's loader.

namespace {

struct PluginDir {
    PluginDir() { setenv("UDA_PLUGIN_DIR", ABI_FIXTURE_DIR, 1); }
    ~PluginDir() { unsetenv("UDA_PLUGIN_DIR"); }
};

std::string lib_file(const char* name)
{
    return std::string(name) + ABI_FIXTURE_SUFFIX;
}

}

TEST_CASE("getPluginAddress loads a stamped plugin and refuses the others", "[plugin_abi]")
{
    PluginDir dir;

    SECTION("stamped") {
        void* handle = nullptr;
        PLUGINFUNP fn = nullptr;
        REQUIRE(getPluginAddress(&handle, lib_file("libabi_fixture_auto").c_str(), "abi_fixture_entry", &fn) == 0);
        CHECK(handle != nullptr);
        CHECK(fn != nullptr);
        dlclose(handle);
    }

    for (const char* name : {"libabi_fixture_none", "libabi_fixture_wrong"}) {
        DYNAMIC_SECTION(name) {
            void* handle = nullptr;
            PLUGINFUNP fn = nullptr;
            CHECK(getPluginAddress(&handle, lib_file(name).c_str(), "abi_fixture_entry", &fn) == UDA_PLUGIN_ABI_REFUSED);
            CHECK(fn == nullptr);        // nothing from the library is callable
            CHECK(handle == nullptr);    // and the library has been closed
        }
    }
}

TEST_CASE("the refusal message says what to do and does not show server paths", "[plugin_abi]")
{
    PLUGIN_DATA plugin = {};
    strcpy(plugin.format, "OLDPLUGIN");
    strcpy(plugin.library, "/srv/uda/plugins/libold_plugin.so");
    strcpy(plugin.symbol, "oldPlugin");

    plugin.status = UDA_PLUGIN_ABI_REFUSED;
    const std::string msg = pluginLoadFailure(&plugin);
    CHECK(msg.find("Plugin OLDPLUGIN (libold_plugin.so) was not built for this server's plugin ABI") != std::string::npos);
    CHECK(msg.find("rebuild it") != std::string::npos);
    CHECK(msg.find("/srv") == std::string::npos);

    plugin.status = UDA_PLUGIN_NOT_OPERATIONAL;
    CHECK(pluginLoadFailure(&plugin).find("could not be loaded") != std::string::npos);
}

TEST_CASE("a nested call to a refused plugin says to rebuild it", "[plugin_abi]")
{
    ENVIRONMENT environment = {};
    strcpy(environment.api_delim, "::");
    PLUGIN_DATA plugins[1] = {};
    strcpy(plugins[0].format, "OLDPLUGIN");
    strcpy(plugins[0].library, "/srv/uda/plugins/libold_plugin.so");
    strcpy(plugins[0].symbol, "oldPlugin");
    plugins[0].external = UDA_PLUGIN_EXTERNAL;
    plugins[0].request = 1000;
    plugins[0].plugin_class = UDA_PLUGIN_CLASS_FUNCTION;
    plugins[0].status = UDA_PLUGIN_ABI_REFUSED;     // refused at load: no entry point
    PLUGINLIST plugin_list = {};
    plugin_list.count = 1;
    plugin_list.plugin = plugins;

    REQUEST_DATA request = {};
    initRequestData(&request);
    auto parent = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    udaInitHostPluginInterface(parent.get());
    parent->request_data = &request;
    parent->environment = &environment;
    parent->pluginList = &plugin_list;

    CHECK(udaCallPlugin(parent.get(), "OLDPLUGIN::fn()") != 0);
    REQUIRE(parent->error_stack.nerrors >= 1);
    const std::string msg = parent->error_stack.idamerror[0].msg;
    CHECK(msg.find("Plugin OLDPLUGIN (libold_plugin.so) was not built for this server's plugin ABI") != std::string::npos);
    CHECK(msg.find("/srv") == std::string::npos);
}

TEST_CASE("a plugin refused for its ABI is not tried again", "[plugin_abi]")
{
    PluginDir dir;
    const std::string load_file = std::string(ABI_FIXTURE_DIR) + "/counted_loads.txt";
    std::remove(load_file.c_str());
    setenv("ABI_FIXTURE_LOAD_FILE", load_file.c_str(), 1);
    const auto loads = [&] {
        std::ifstream in(load_file);
        int n = 0;
        for (std::string line; std::getline(in, line);) {
            ++n;
        }
        return n;
    };

    // Registered, not loaded, as at start with UDA_PLUGIN_LAZY_LOAD=1: two names for the one library
    PLUGIN_DATA plugins[2] = {};
    for (int i = 0; i < 2; ++i) {
        strcpy(plugins[i].format, i == 0 ? "COUNTEDA" : "COUNTEDB");
        strcpy(plugins[i].library, lib_file("libabi_fixture_counted").c_str());
        strcpy(plugins[i].symbol, "abi_fixture_entry");
        plugins[i].external = UDA_PLUGIN_EXTERNAL;
        plugins[i].plugin_class = UDA_PLUGIN_CLASS_FUNCTION;
        plugins[i].status = UDA_PLUGIN_OPERATIONAL;
    }

    std::string log;
    UDA_DIAGNOSTICS diag = {};
    diag.log_function = [](void* context, int, const char*, int, const char* message) {
        *static_cast<std::string*>(context) += std::string(message) + "\n";
    };
    diag.log_context = &log;
    diag.log_level = UDA_LOG_ERROR;
    diag.error_function = [](void*, int, const char*, int, const char*) { return 0; };

    CHECK(udaEnsurePluginLoaded(&plugins[0], &diag) != 0);
    CHECK(plugins[0].status == UDA_PLUGIN_ABI_REFUSED);
    CHECK(plugins[0].idamPlugin == nullptr);
    CHECK(loads() == 1);

    // Later uses: nothing more is opened and nothing more is logged
    CHECK(udaEnsurePluginLoaded(&plugins[0], &diag) == 0);    // not "registered, not loaded" any more
    CHECK(plugins[0].idamPlugin == nullptr);
    CHECK(loads() == 1);

    // The same library under another name: refused again (it is a separate registration), but logged once
    CHECK(udaEnsurePluginLoaded(&plugins[1], &diag) != 0);
    CHECK(plugins[1].status == UDA_PLUGIN_ABI_REFUSED);
    CHECK(loads() == 2);
    int lines = 0;
    for (size_t at = log.find("Refusing plugin library"); at != std::string::npos;
         at = log.find("Refusing plugin library", at + 1)) {
        ++lines;
    }
    INFO(log);
    CHECK(lines == 1);

    unsetenv("ABI_FIXTURE_LOAD_FILE");
}
