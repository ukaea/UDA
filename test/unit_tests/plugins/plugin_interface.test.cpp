// Unit tests for plugin-interface error delivery, nested calls and version negotiation

#include <catch2/catch_test_macros.hpp>

#include <climits>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <clientserver/errorLog.h>
#include <clientserver/initStructs.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/udaTypes.h>
#include <server/serverSubsetData.h>
#include <structures/struct.h>
#include <plugins/udaPlugin.h>
#include <server/pluginInterface.h>

namespace {

int g_calls = 0;
int g_seen_version = 0;

int ok_plugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    ++g_calls;
    g_seen_version = plugin_interface->interfaceVersion;
    REQUIRE( plugin_interface->error_stack.nerrors == 0 );     // child starts with an empty stack
    return 0;
}

int failing_plugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    ++g_calls;
    UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, 4242, "child detail");
}

std::string g_seen_pairs;

int args_plugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    ++g_calls;
    g_seen_pairs.clear();
    const NAMEVALUELIST& list = plugin_interface->request_data->nameValueList;
    for (int i = 0; i < list.pairCount; ++i) {
        g_seen_pairs += std::string(list.nameValue[i].name) + "=" + (list.nameValue[i].value ? list.nameValue[i].value : "") + ";";
    }
    return 0;
}

int silent_plugin(IDAM_PLUGIN_INTERFACE*)
{
    ++g_calls;
    return 4343;
}

struct Fixture {
    ENVIRONMENT environment = {};
    PLUGINLIST plugin_list = {};
    PLUGIN_DATA plugins[5] = {};
    REQUEST_DATA request = {};
    std::unique_ptr<IDAM_PLUGIN_INTERFACE> parent = std::make_unique<IDAM_PLUGIN_INTERFACE>();

    Fixture()
    {
        strcpy(environment.api_delim, "::");
        add(0, "OKPLUGIN", ok_plugin, 1);
        add(1, "FAILPLUGIN", failing_plugin, 2);
        add(2, "SILENTPLUGIN", silent_plugin, 2);
        add(3, "FUTUREPLUGIN", ok_plugin, 99);
        add(4, "ARGSPLUGIN", args_plugin, 2);
        plugin_list.count = 5;
        plugin_list.plugin = plugins;

        initRequestData(&request);
        udaInitHostPluginInterface(parent.get());   // parent given the host's version (2)
        parent->request_data = &request;
        parent->environment = &environment;
        parent->pluginList = &plugin_list;
        g_calls = 0;
        g_seen_version = 0;
    }

    void add(int i, const char* format, PLUGINFUNP entry, unsigned short version)
    {
        strcpy(plugins[i].format, format);
        plugins[i].request = 1000 + i;
        plugins[i].plugin_class = UDA_PLUGIN_CLASS_FUNCTION;
        plugins[i].idamPlugin = entry;
        plugins[i].interfaceVersion = version;
    }
};

} // namespace

TEST_CASE( "udaAddErrorToStack keeps the earliest records and terminates strings", "[plugin_interface]" )
{
    auto stack = std::make_unique<UDA_ERROR_STACK>();
    stack->nerrors = 0;

    std::string long_msg(STRING_LENGTH * 2, 'x');
    REQUIRE( udaAddErrorToStack(stack.get(), UDA_CODE_ERROR_TYPE, "here", 1, long_msg.c_str()) == 0 );
    REQUIRE( strlen(stack->idamerror[0].msg) == STRING_LENGTH - 1 );

    for (int i = 1; i < UDA_MAX_ERRORS; ++i) {
        REQUIRE( udaAddErrorToStack(stack.get(), UDA_CODE_ERROR_TYPE, "here", i + 1, "msg") == 0 );
    }
    REQUIRE( udaAddErrorToStack(stack.get(), UDA_CODE_ERROR_TYPE, "here", 999, "dropped") == 1 );
    REQUIRE( stack->nerrors == UDA_MAX_ERRORS );
    REQUIRE( stack->idamerror[0].code == 1 );

    REQUIRE( udaAddErrorToStack(nullptr, UDA_CODE_ERROR_TYPE, "here", 1, "msg") == -1 );

    auto fresh = std::make_unique<UDA_ERROR_STACK>();
    fresh->nerrors = 0;
    REQUIRE( udaAddErrorToStack(fresh.get(), UDA_CODE_ERROR_TYPE, nullptr, 1, nullptr) == 0 );
    REQUIRE( fresh->idamerror[0].location[0] == '\0' );
    REQUIRE( fresh->idamerror[0].msg[0] == '\0' );
}

TEST_CASE( "udaEnsureErrorRecorded adds a fallback only for an empty failed stack", "[plugin_interface]" )
{
    auto stack = std::make_unique<UDA_ERROR_STACK>();
    stack->nerrors = 0;

    REQUIRE( udaEnsureErrorRecorded(stack.get(), 0, "loc") == 0 );
    REQUIRE( stack->nerrors == 0 );

    REQUIRE( udaEnsureErrorRecorded(stack.get(), 123, "loc") == 1 );
    REQUIRE( stack->nerrors == 1 );
    REQUIRE( stack->idamerror[0].code == 123 );
    REQUIRE( std::string(stack->idamerror[0].msg).find("error code 123") != std::string::npos );

    REQUIRE( udaEnsureErrorRecorded(stack.get(), 456, "loc") == 0 );
    REQUIRE( stack->nerrors == 1 );
}

TEST_CASE( "Interface version negotiation gives min(registered, caller)", "[plugin_interface]" )
{
    PLUGIN_DATA plugin = {};

    plugin.interfaceVersion = 0;        // missing registration column => 1
    REQUIRE( udaNegotiatePluginInterfaceVersion(&plugin, UDA_PLUGIN_INTERFACE_VERSION) == 1 );

    plugin.interfaceVersion = 2;
    REQUIRE( udaNegotiatePluginInterfaceVersion(&plugin, UDA_PLUGIN_INTERFACE_VERSION) == 2 );
    REQUIRE( udaNegotiatePluginInterfaceVersion(&plugin, 1) == 1 );

    plugin.interfaceVersion = 99;       // newer than this host
    REQUIRE( udaNegotiatePluginInterfaceVersion(&plugin, UDA_PLUGIN_INTERFACE_VERSION) == 0 );
}

TEST_CASE( "udaInvokePlugin negotiates the version, calls the plugin and collects its errors", "[plugin_interface]" )
{
    Fixture f;
    closeUdaError();

    REQUIRE( f.parent->interfaceVersion == UDA_PLUGIN_INTERFACE_VERSION );
    REQUIRE( f.parent->log_function != nullptr );

    REQUIRE( udaInvokePlugin(f.parent.get(), &f.plugins[0]) == 0 );     // OKPLUGIN, registered for version 1
    REQUIRE( g_seen_version == 1 );
    REQUIRE( std::string(static_cast<const char*>(f.parent->log_context)) == "OKPLUGIN" );

    REQUIRE( udaInvokePlugin(f.parent.get(), &f.plugins[1]) == 4242 );  // FAILPLUGIN
    REQUIRE( f.parent->error_stack.nerrors == 0 );                      // moved to the server error stack
    REQUIRE( udaNumErrors() == 1 );
    closeUdaError();

    REQUIRE( udaInvokePlugin(f.parent.get(), &f.plugins[3]) == 999 );   // FUTUREPLUGIN: never called
    REQUIRE( g_calls == 2 );
    REQUIRE( udaNumErrors() == 1 );
    closeUdaError();
}

TEST_CASE( "Nested call: child gets its registered version and an empty stack", "[plugin_interface]" )
{
    Fixture f;
    REQUIRE( udaCallPlugin(f.parent.get(), "OKPLUGIN::fn()") == 0 );
    REQUIRE( g_calls == 1 );
    REQUIRE( g_seen_version == 1 );
    REQUIRE( f.parent->error_stack.nerrors == 0 );
}

TEST_CASE( "Nested call: child error is merged into the parent exactly once", "[plugin_interface]" )
{
    Fixture f;
    REQUIRE( udaCallPlugin(f.parent.get(), "FAILPLUGIN::fn()") == 4242 );
    REQUIRE( f.parent->error_stack.nerrors == 1 );
    REQUIRE( f.parent->error_stack.idamerror[0].code == 4242 );
    REQUIRE( std::string(f.parent->error_stack.idamerror[0].msg) == "child detail" );
}

TEST_CASE( "Nested call: silent child failure still carries its code", "[plugin_interface]" )
{
    Fixture f;
    // An unrelated earlier record on the parent must not suppress the child's fallback record
    udaPluginAddError(f.parent.get(), UDA_CODE_ERROR_TYPE, "parent", 1, "earlier parent record");
    REQUIRE( udaCallPlugin(f.parent.get(), "SILENTPLUGIN::fn()") == 4343 );
    REQUIRE( f.parent->error_stack.nerrors == 2 );
    REQUIRE( f.parent->error_stack.idamerror[1].code == 4343 );
}

TEST_CASE( "Nested call: registration above the host version is rejected before the entry point", "[plugin_interface]" )
{
    Fixture f;
    REQUIRE( udaCallPlugin(f.parent.get(), "FUTUREPLUGIN::fn()") == 999 );
    REQUIRE( g_calls == 0 );
    REQUIRE( f.parent->error_stack.nerrors == 1 );
    REQUIRE( std::string(f.parent->error_stack.idamerror[0].msg).find("interface version 99") != std::string::npos );
}

TEST_CASE( "Nested call: unknown plugin is reported on the parent", "[plugin_interface]" )
{
    Fixture f;
    REQUIRE( udaCallPlugin(f.parent.get(), "NOSUCHPLUGIN::fn()") != 0 );
    REQUIRE( g_calls == 0 );
    REQUIRE( f.parent->error_stack.nerrors >= 1 );
}

namespace {

struct CapturedLog {
    int count = 0;
    int level = 0;
    std::string message;
};

void capture_log(void* context, int level, const char*, int, const char* message)
{
    auto captured = static_cast<CapturedLog*>(context);
    ++captured->count;
    captured->level = level;
    captured->message = message;
}

} // namespace

TEST_CASE( "udaPluginDiagnostics records on the interface and logs through the host", "[plugin_interface][diagnostics]" )
{
    Fixture f;
    CapturedLog captured;
    f.parent->log_function = capture_log;
    f.parent->log_context = &captured;
    f.parent->log_level = UDA_LOG_INFO;

    UDA_DIAGNOSTICS diag = udaPluginDiagnostics(f.parent.get());
    UDA_DIAG_ADD_ERROR(&diag, 77, "helper failed");
    UDA_DIAG_LOG(&diag, UDA_LOG_DEBUG, "below the host level %d\n", 1);
    UDA_DIAG_LOG(&diag, UDA_LOG_WARN, "trace %d\n", 5);

    REQUIRE( f.parent->error_stack.nerrors == 1 );
    REQUIRE( f.parent->error_stack.idamerror[0].code == 77 );
    REQUIRE( std::string(f.parent->error_stack.idamerror[0].msg) == "helper failed" );
    REQUIRE( captured.count == 1 );
    REQUIRE( captured.level == UDA_LOG_WARN );
    REQUIRE( captured.message == "trace 5" );    // sinks receive messages without the trailing newline

    SECTION( "a version 1 interface has no host log sink" ) {
        f.parent->interfaceVersion = 1;
        UDA_DIAGNOSTICS v1 = udaPluginDiagnostics(f.parent.get());
        UDA_DIAG_LOG(&v1, UDA_LOG_ERROR, "not delivered\n");
        REQUIRE( captured.count == 1 );
        UDA_DIAG_ADD_ERROR(&v1, 78, "still recorded");
        REQUIRE( f.parent->error_stack.nerrors == 2 );
    }
}

TEST_CASE( "A null diagnostics context discards output", "[plugin_interface][diagnostics]" )
{
    REQUIRE( udaDiagAddError(nullptr, UDA_CODE_ERROR_TYPE, "here", 1, "dropped") != 0 );
    REQUIRE( udaDiagLogEnabled(nullptr, UDA_LOG_ERROR) == 0 );
    UDA_DIAG_LOG((const UDA_DIAGNOSTICS*)nullptr, UDA_LOG_ERROR, "dropped\n");
}

TEST_CASE( "udaGlobalDiagnostics forwards to the library error stack", "[plugin_interface][diagnostics]" )
{
    int before = udaNumErrors();
    UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    UDA_DIAG_ADD_ERROR(&diag, 79, "global record");
    REQUIRE( udaNumErrors() == before + 1 );
    closeUdaError();
}

TEST_CASE( "Nested call: request parse errors reach the parent, not global state", "[plugin_interface][diagnostics]" )
{
    Fixture f;
    int global_before = udaNumErrors();

    // An empty request is rejected by udaMakeRequestData()
    REQUIRE( udaCallPlugin(f.parent.get(), "") != 0 );
    REQUIRE( g_calls == 0 );
    REQUIRE( udaNumErrors() == global_before );
    REQUIRE( f.parent->error_stack.nerrors >= 2 );
    REQUIRE( std::string(f.parent->error_stack.idamerror[0].msg) == "Neither Data Object nor Source specified!" );
    unsigned int last = f.parent->error_stack.nerrors - 1;
    REQUIRE( std::string(f.parent->error_stack.idamerror[last].msg).find("Unable to parse plugin call request")
             != std::string::npos );
}

TEST_CASE( "Nested call: a successful parse leaves no records behind", "[plugin_interface][diagnostics]" )
{
    Fixture f;
    REQUIRE( udaCallPlugin(f.parent.get(), "OKPLUGIN::fn(a=1, b=two)") == 0 );
    REQUIRE( g_calls == 1 );
    REQUIRE( f.parent->error_stack.nerrors == 0 );
}

TEST_CASE( "Nested call: the child gets its own name-value pairs and the caller's are untouched", "[plugin_interface]" )
{
    Fixture f;
    UDA_DIAGNOSTICS diag = {};
    REQUIRE( udaNameValuePairs(&diag, "a=1, b=2", &f.request.nameValueList, 1) == 2 );

    REQUIRE( udaCallPlugin(f.parent.get(), "ARGSPLUGIN::fn(c=3)") == 0 );
    REQUIRE( g_seen_pairs == "c=3;" );                  // not the caller's a and b

    const NAMEVALUELIST& list = f.request.nameValueList;
    REQUIRE( list.pairCount == 2 );
    REQUIRE( std::string(list.nameValue[0].name) == "a" );
    REQUIRE( std::string(list.nameValue[1].name) == "b" );
    REQUIRE( std::string(list.nameValue[1].value) == "2" );

    freeNameValueList(&f.request.nameValueList);
}

TEST_CASE( "Nested call with no arguments inherits a copy of the caller's name-value pairs", "[plugin_interface]" )
{
    Fixture f;
    UDA_DIAGNOSTICS diag = {};
    REQUIRE( udaNameValuePairs(&diag, "a=1, b=2", &f.request.nameValueList, 1) == 2 );
    const NAMEVALUE* original = f.request.nameValueList.nameValue;

    REQUIRE( udaCallPlugin(f.parent.get(), "ARGSPLUGIN::fn()") == 0 );
    REQUIRE( g_seen_pairs == "a=1;b=2;" );

    const NAMEVALUELIST& list = f.request.nameValueList;     // the caller's own list is untouched
    REQUIRE( list.nameValue == original );
    REQUIRE( list.pairCount == 2 );
    REQUIRE( std::string(list.nameValue[0].name) == "a" );
    REQUIRE( std::string(list.nameValue[1].value) == "2" );

    // and a second call still sees them: the first call's copy was freed, not handed over
    REQUIRE( udaCallPlugin(f.parent.get(), "ARGSPLUGIN::fn()") == 0 );
    REQUIRE( g_seen_pairs == "a=1;b=2;" );

    // other spellings of "no arguments". Without parentheses ("ARGSPLUGIN::fn") the request is not a plugin request at
    // all, with or without pairs to inherit, so there is nothing to inherit into: it fails as an unknown plugin.
    REQUIRE( udaCallPlugin(f.parent.get(), "ARGSPLUGIN::fn") != 0 );
    f.parent->error_stack.nerrors = 0;
    for (const char* request : {"ARGSPLUGIN::fn( )"}) {
        g_seen_pairs.clear();
        INFO( request );
        const int rc = udaCallPlugin(f.parent.get(), request);
        INFO( std::string(f.parent->error_stack.nerrors > 0 ? f.parent->error_stack.idamerror[f.parent->error_stack.nerrors - 1].msg : "no error") );
        REQUIRE( rc == 0 );
        REQUIRE( g_seen_pairs == "a=1;b=2;" );
        REQUIRE( f.request.nameValueList.nameValue == original );
    }

    freeNameValueList(&f.request.nameValueList);
}

namespace {

bool has_error(const UDA_ERROR_STACK& stack, const std::string& text)
{
    for (unsigned int i = 0; i < stack.nerrors; ++i) {
        if (std::string(stack.idamerror[i].msg).find(text) != std::string::npos) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE( "Subset parse errors fail the request", "[plugin_interface][subset]" )
{
    Fixture f;

    SECTION( "too many elements" ) {
        REQUIRE( udaCallPlugin(f.parent.get(), "OKPLUGIN::fn()[1:2:3:4]") != 0 );
        REQUIRE( has_error(f.parent->error_stack, "Invalid number of elements in subset operation") );
    }

    SECTION( "a non-integer index is reported, not thrown" ) {
        REQUIRE( udaCallPlugin(f.parent.get(), "OKPLUGIN::fn()[abc]") != 0 );
        REQUIRE( has_error(f.parent->error_stack, "Invalid integer in subset operation: abc") );
    }

    SECTION( "an out of range index is reported, not thrown" ) {
        REQUIRE( udaCallPlugin(f.parent.get(), "OKPLUGIN::fn()[99999999999999999999]") != 0 );
        REQUIRE( has_error(f.parent->error_stack, "Integer out of range in subset operation") );
    }

    REQUIRE( g_calls == 0 );
    REQUIRE( has_error(f.parent->error_stack, "Subset operation is incorrect!") );
}

TEST_CASE( "Subset wildcards and padded indices parse", "[plugin_interface][subset]" )
{
    // Parsed directly: a successful nested call would go on to subset the (absent) fixture data block
    Fixture f;
    UDA_DIAGNOSTICS diag = udaPluginDiagnostics(f.parent.get());

    REQUEST_DATA request = {};
    initRequestData(&request);
    strcpy(request.signal, "OKPLUGIN::fn()[*]");
    REQUIRE( udaMakeRequestData(&diag, &request, f.plugin_list, &f.environment) == 0 );
    REQUIRE( request.datasubset.nbound == 1 );
    REQUIRE( !request.datasubset.lbindex[0].init );

    initRequestData(&request);
    strcpy(request.signal, "OKPLUGIN::fn()[2:*, 0:10:2 ]");
    REQUIRE( udaMakeRequestData(&diag, &request, f.plugin_list, &f.environment) == 0 );
    REQUIRE( request.datasubset.nbound == 2 );
    REQUIRE( request.datasubset.lbindex[0].value == 2 );
    REQUIRE( !request.datasubset.ubindex[0].init );
    REQUIRE( request.datasubset.ubindex[1].value == 10 );
    REQUIRE( request.datasubset.stride[1].value == 2 );

    REQUIRE( f.parent->error_stack.nerrors == 0 );
}

//--------------------------------------------------------------------------------------------------------------------
// Index-range subsetting ([start:end:stride]) applied to a data block

namespace {

// A rank 1 int data block holding 0..n-1, with a double dimension holding the same values
struct SubsetFixture {
    DATA_BLOCK data_block = {};
    LOGMALLOCLIST logmalloclist = {};
    UDA_ERROR_STACK errors = {};
    UDA_DIAGNOSTICS diag = {};

    explicit SubsetFixture(int n)
    {
        initDataBlock(&data_block);
        initLogMallocList(&logmalloclist);
        data_block.rank = 1;
        data_block.order = -1;
        data_block.data_n = n;
        data_block.data_type = UDA_TYPE_INT;
        auto data = (int*)malloc(n * sizeof(int));
        auto dim = (double*)malloc(n * sizeof(double));
        for (int i = 0; i < n; ++i) {
            data[i] = i;
            dim[i] = i;
        }
        data_block.data = (char*)data;
        data_block.dims = (DIMS*)malloc(sizeof(DIMS));
        initDimBlock(&data_block.dims[0]);
        data_block.dims[0].dim_n = n;
        data_block.dims[0].data_type = UDA_TYPE_DOUBLE;
        data_block.dims[0].dim = (char*)dim;
        diag.error_function = udaErrorStackSink;
        diag.error_context = &errors;
    }

    ~SubsetFixture()
    {
        freeDataBlock(&data_block);
        freeMallocLogList(&logmalloclist);
    }

    // Apply [start:end:stride] to dimension 0; an unset bound is given as INT_MIN
    int subset(long start, long end, long stride)
    {
        ACTION action = {};
        initAction(&action);
        action.actionType = UDA_SUBSET_TYPE;
        SUBSET& subset = action.subset;
        subset.nbound = 1;
        subset.dimid[0] = 0;
        subset.isindex[0] = true;
        strcpy(subset.operation[0], ":");
        subset.lbindex[0] = { start != INT_MIN, start };
        subset.ubindex[0] = { end != INT_MIN, end };
        subset.stride[0] = { stride != INT_MIN, stride };
        return udaServerSubsetData(&diag, &data_block, action, &logmalloclist);
    }

    std::vector<int> values() const
    {
        auto data = (const int*)data_block.data;
        return std::vector<int>(data, data + data_block.data_n);
    }
};

} // namespace

TEST_CASE( "Index-range subsetting selects the expected elements", "[plugin_interface][subset]" )
{
    SECTION( "a stride that does not divide the range keeps the last partial step" ) {
        SubsetFixture f(10);
        REQUIRE( f.subset(0, 10, 3) == 0 );
        REQUIRE( f.values() == std::vector<int>{ 0, 3, 6, 9 } );
        REQUIRE( f.data_block.dims[0].dim_n == 4 );
    }

    SECTION( "an end beyond the dimension is clamped to it" ) {
        SubsetFixture f(10);
        REQUIRE( f.subset(7, 20, INT_MIN) == 0 );
        REQUIRE( f.values() == std::vector<int>{ 7, 8, 9 } );
    }

    SECTION( "a negative start counts from the end" ) {
        SubsetFixture f(10);
        REQUIRE( f.subset(-2, INT_MIN, INT_MIN) == 0 );
        REQUIRE( f.values() == std::vector<int>{ 8, 9 } );
    }
}

TEST_CASE( "Invalid index ranges fail with an error instead of being misread", "[plugin_interface][subset]" )
{
    SubsetFixture f(10);

    SECTION( "zero stride" ) {
        REQUIRE( f.subset(0, 10, 0) == 999 );
        REQUIRE( has_error(f.errors, "stride must not be zero") );
    }

    SECTION( "start beyond the dimension" ) {
        REQUIRE( f.subset(12, INT_MIN, INT_MIN) == 999 );
        REQUIRE( has_error(f.errors, "start is outside the dimension") );
    }

    SECTION( "start after end" ) {
        REQUIRE( f.subset(5, 2, INT_MIN) == 999 );
        REQUIRE( has_error(f.errors, "start must be before end") );
    }
}

struct HostInterface {
    const IDAM_PLUGIN_INTERFACE* previous;
    explicit HostInterface(const IDAM_PLUGIN_INTERFACE* interface) : previous(udaPluginSetHostInterface(interface)) {}
    ~HostInterface() { udaPluginSetHostInterface(previous); }
};

// The warning is once per plugin for the life of the process: each case starts by forgetting earlier ones, and none has
// sections (which would run the body again).
TEST_CASE( "A version 1 plugin using the logging API is warned about once", "[plugin_interface][diagnostics]" )
{
    Fixture f;
    udaPluginResetVersionWarnings();
    CapturedLog captured;
    f.parent->log_function = capture_log;
    f.parent->log_context = &captured;
    f.parent->log_level = UDA_LOG_DEBUG;
    f.parent->interfaceVersion = 1;
    f.request.request = f.plugins[4].request;   // ARGSPLUGIN is the plugin being called
    HostInterface host(f.parent.get());

    UDA_PLUGIN_LOG(f.parent.get(), UDA_LOG_INFO, "first %d\n", 1);
    REQUIRE( captured.count == 1 );
    REQUIRE( captured.level == UDA_LOG_WARN );
    REQUIRE( captured.message.find("ARGSPLUGIN") != std::string::npos );
    REQUIRE( captured.message.find("interface version 1") != std::string::npos );

    UDA_PLUGIN_LOG(f.parent.get(), UDA_LOG_INFO, "second %d\n", 2);
    REQUIRE( authPayloadValue("sub", f.parent.get()) == nullptr );
    REQUIRE( captured.count == 1 );
}

TEST_CASE( "A version 1 plugin using the claims API is warned about, naming the claims API", "[plugin_interface][diagnostics]" )
{
    Fixture f;
    udaPluginResetVersionWarnings();
    CapturedLog captured;
    f.parent->log_function = capture_log;
    f.parent->log_context = &captured;
    f.parent->interfaceVersion = 1;
    f.request.request = f.plugins[1].request;   // FAILPLUGIN
    HostInterface host(f.parent.get());

    REQUIRE( authPayloadValue("sub", f.parent.get()) == nullptr );
    REQUIRE( captured.count == 1 );
    REQUIRE( captured.message.find("FAILPLUGIN") != std::string::npos );
    REQUIRE( captured.message.find("claims") != std::string::npos );
}

TEST_CASE( "A version 2 plugin is not warned", "[plugin_interface][diagnostics]" )
{
    Fixture f;
    udaPluginResetVersionWarnings();
    CapturedLog captured;
    f.parent->log_function = capture_log;
    f.parent->log_context = &captured;
    f.parent->log_level = UDA_LOG_DEBUG;
    f.request.request = f.plugins[2].request;

    UDA_PLUGIN_LOG(f.parent.get(), UDA_LOG_INFO, "v2 %d\n", 3);
    REQUIRE( captured.count == 1 );
    REQUIRE( captured.message == "v2 3" );
}

TEST_CASE( "A version 1 interface the host did not hand out is never read for the warning", "[plugin_interface][diagnostics]" )
{
    Fixture f;
    udaPluginResetVersionWarnings();
    f.parent->interfaceVersion = 1;
    f.parent->log_function = reinterpret_cast<UDA_LOG_SINK_FUNCTION>(0x1);    // garbage, as in a struct a plugin built
    f.request.request = f.plugins[4].request;

    // Not registered as the host's interface: the call must not reach the "sink"
    UDA_PLUGIN_LOG(f.parent.get(), UDA_LOG_INFO, "no sink %d\n", 1);
    REQUIRE( authPayloadValue("sub", f.parent.get()) == nullptr );
}

TEST_CASE( "The warning is once per invocation, then once per plugin", "[plugin_interface][diagnostics]" )
{
    Fixture f;
    udaPluginResetVersionWarnings();
    CapturedLog captured;
    f.parent->log_function = capture_log;
    f.parent->log_context = &captured;
    f.parent->log_level = UDA_LOG_DEBUG;
    f.parent->interfaceVersion = 1;
    f.request.request = f.plugins[0].request;
    {
        HostInterface host(f.parent.get());
        UDA_PLUGIN_LOG(f.parent.get(), UDA_LOG_INFO, "a %d\n", 1);
        UDA_PLUGIN_LOG(f.parent.get(), UDA_LOG_INFO, "b %d\n", 2);
    }
    REQUIRE( captured.count == 1 );
    {
        HostInterface host(f.parent.get());     // the same plugin's next request
        UDA_PLUGIN_LOG(f.parent.get(), UDA_LOG_INFO, "c %d\n", 3);
    }
    REQUIRE( captured.count == 1 );
    udaPluginResetVersionWarnings();            // forgotten: the next request warns again
    {
        HostInterface host(f.parent.get());
        UDA_PLUGIN_LOG(f.parent.get(), UDA_LOG_INFO, "d %d\n", 4);
    }
    REQUIRE( captured.count == 2 );
}

TEST_CASE( "setReturnData counts the elements of every dimension, and a scalar as one", "[plugin-interface]" )
{
    int values[24] = {};
    for (int i = 0; i < 24; ++i) values[i] = i;
    char text[] = "text";
    const int shape[] = {2, 3, 4};
    DATA_BLOCK block;
    auto release = [&block] { free(block.data); free(block.dims); };

    for (const int rank : {1, 2, 3}) {
        const int count = rank == 1 ? 2 : rank == 2 ? 6 : 24;
        INFO( "rank " << rank );
        REQUIRE( setReturnData(&block, values, count * sizeof(int), UDA_TYPE_INT, rank, shape, "array") == 0 );
        CHECK( block.data_n == count );
        REQUIRE( block.rank == static_cast<unsigned int>(rank) );
        for (int i = 0; i < rank; ++i) CHECK( block.dims[i].dim_n == shape[i] );
        CHECK( reinterpret_cast<int*>(block.data)[count - 1] == count - 1 );
        release();
    }

    REQUIRE( setReturnData(&block, &values[5], sizeof(int), UDA_TYPE_INT, 0, nullptr, "scalar") == 0 );
    CHECK( block.rank == 0 );
    CHECK( block.data_n == 1 );
    CHECK( block.dims == nullptr );
    CHECK( *reinterpret_cast<int*>(block.data) == 5 );
    release();

    REQUIRE( setReturnData(&block, text, sizeof(text), UDA_TYPE_STRING, 0, nullptr, "string") == 0 );
    CHECK( block.data_n == static_cast<int>(sizeof(text)) );
    release();

    const int too_many[] = {1 << 20, 1 << 20};
    CHECK( setReturnData(&block, values, sizeof(values), UDA_TYPE_INT, 2, too_many, nullptr) != 0 );
}

TEST_CASE( "setReturnData refuses a size that does not match the rank and shape", "[plugin-interface]" )
{
    int values[6] = {};
    char text[8] = "text";
    const int shape[] = {2, 3};
    const int negative[] = {0, -1};
    DATA_BLOCK block;
    Fixture f;
    HostInterface host(f.parent.get());
    auto refused = [&](size_t size, UDA_TYPE type, int rank, const int* extents) {
        f.parent->error_stack.nerrors = 0;
        const int rc = setReturnData(&block, values, size, type, rank, extents, nullptr);
        CHECK( block.data == nullptr );
        return rc == 999 && f.parent->error_stack.nerrors == 1;
    };

    CHECK( refused(sizeof(values) - 1, UDA_TYPE_INT, 2, shape) );
    CHECK( refused(2 * sizeof(int), UDA_TYPE_INT, 2, shape) );
    CHECK( refused(5, UDA_TYPE_STRING, 2, shape) );
    CHECK( refused(sizeof(values), UDA_TYPE_INT, -1, shape) );
    CHECK( refused(sizeof(values), UDA_TYPE_INT, 2, negative) );
    CHECK( refused(2, UDA_TYPE_INT, 0, nullptr) );

    // an array passed as a scalar: the message says what to do
    CHECK( refused(sizeof(values), UDA_TYPE_INT, 0, nullptr) );
    REQUIRE( f.parent->error_stack.nerrors == 1 );
    CHECK( std::string(f.parent->error_stack.idamerror[0].msg).find("rank and shape") != std::string::npos );

    // a buffer larger than the shape needs, a table of strings, and a type of unknown size are accepted
    REQUIRE( setReturnData(&block, values, sizeof(values), UDA_TYPE_INT, 1, shape, nullptr) == 0 );
    CHECK( block.data_n == 2 );
    free(block.data); free(block.dims);
    const int strings[] = {4, 2};
    REQUIRE( setReturnData(&block, text, sizeof(text), UDA_TYPE_STRING, 2, strings, nullptr) == 0 );
    CHECK( block.data_n == 8 );
    free(block.data); free(block.dims);
    REQUIRE( setReturnData(&block, values, sizeof(values), UDA_TYPE_COMPOUND, 0, nullptr, nullptr) == 0 );
    CHECK( block.data_n == 1 );
    free(block.data);
}
