#include <catch2/catch_test_macros.hpp>

#include "server/oldAbiHint.h"

TEST_CASE("Old-ABI hint: a core library named by its pre-2.10 SONAME", "[old_abi_hint]")
{
    // glibc: the missing dependency is the whole message's subject
    CHECK(uda_names_pre_2_10_library("libuda_client.so.2: cannot open shared object file: No such file or directory"));
    CHECK(uda_names_pre_2_10_library("libuda_plugins.so.2: cannot open shared object file: No such file or directory"));
    CHECK(uda_names_pre_2_10_library("libuda_plugins_legacy.so.2: cannot open shared object file"));
    CHECK(uda_names_pre_2_10_library("libfatuda_client2.so.2: cannot open shared object file"));
    // macOS
    CHECK(uda_names_pre_2_10_library(
        "dlopen(/p/libx.so, 0x0005): Library not loaded: @rpath/libuda_client.2.dylib\n  Referenced from: /p/libx.so"));
    CHECK(uda_names_pre_2_10_library("Library not loaded: /opt/uda/lib/libuda_server.2.dylib"));
}

TEST_CASE("Old-ABI hint: what it must not match", "[old_abi_hint]")
{
    CHECK_FALSE(uda_names_pre_2_10_library(nullptr));
    CHECK_FALSE(uda_names_pre_2_10_library("libuda_client.so.2.10: cannot open shared object file"));   // the new name
    CHECK_FALSE(uda_names_pre_2_10_library("libuda_client.so.2.9.3: cannot open shared object file"));
    CHECK_FALSE(uda_names_pre_2_10_library("libuda_client.so.20: cannot open shared object file"));
    CHECK_FALSE(uda_names_pre_2_10_library("@rpath/libuda_client.2.10.dylib: image not found"));
    CHECK_FALSE(uda_names_pre_2_10_library("libuda_client.so.3: cannot open shared object file"));
    CHECK_FALSE(uda_names_pre_2_10_library("libfoo.so.2: cannot open shared object file"));
    CHECK_FALSE(uda_names_pre_2_10_library("xlibuda_client.so.2: cannot open shared object file"));
    CHECK_FALSE(uda_names_pre_2_10_library("libuda_fatclient.so.2: cannot open shared object file"));
    CHECK_FALSE(uda_names_pre_2_10_library("libfatuda_server.so.2: cannot open shared object file"));
}

TEST_CASE("Old-ABI hint: the plugin's own path is not a UDA library", "[old_abi_hint]")
{
    // a plugin that is itself called libuda_x_plugin.so.2 and cannot be found
    CHECK_FALSE(uda_names_pre_2_10_library("/plugins/libuda_x_plugin.so.2: cannot open shared object file",
                                           "/plugins/libuda_x_plugin.so.2"));
    // even if it were named like a core library, it is the plugin that is missing
    CHECK_FALSE(uda_names_pre_2_10_library("/plugins/libuda_client.so.2: cannot open shared object file",
                                           "/plugins/libuda_client.so.2"));
    // but a dependency of that plugin is
    CHECK(uda_names_pre_2_10_library("libuda_client.so.2: cannot open shared object file",
                                     "/plugins/libuda_x_plugin.so.2"));
}
