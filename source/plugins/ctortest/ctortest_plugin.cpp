#include <cstdio>
#include <cstring>

#include <clientserver/export.h>
#include <plugins/udaPlugin.h>

extern "C" LIBRARY_API int ctorTestPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface);

namespace {

int constructor_runs = 0;

// Runs when the library is loaded. With UDA_PLUGIN_LAZY_LOAD that is inside the server's PluginOutputCapture. In eager
// mode (the default) plugins are loaded at start, outside any capture, and output like this reaches stdout: if the server
// binary is started directly with the connection on stdout (inetd style; the shipped udaserver.sh sends it to a log
// file) that is the client's socket. A known limitation of eager loading, and why this plugin is not registered by
// default. Any byte of this on the protocol stream is a protocol error for the client.
__attribute__((constructor)) void chatty_constructor()
{
    ++constructor_runs;
    std::fputs("CTORTEST: this library writes to stdout when it is loaded\n", stdout);
    std::fputs("CTORTEST: and to stderr\n", stderr);
    std::fprintf(stdout, "CTORTEST: %s", "unterminated stdout text, never flushed by the plugin");
}

} // namespace

int ctorTestPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    if (plugin_interface->housekeeping) {
        return 0;
    }
    const char* function = plugin_interface->request_data->function;
    if (strcasecmp(function, "get") == 0) {
        return setReturnDataIntScalar(plugin_interface->data_block, 42, "Value from CTORTEST");
    } else if (strcasecmp(function, "runs") == 0) {
        // How often the constructor has run in this server process: once, however many requests are made
        return setReturnDataIntScalar(plugin_interface->data_block, constructor_runs, "Constructor runs");
    }
    UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Unknown function requested!");
}
