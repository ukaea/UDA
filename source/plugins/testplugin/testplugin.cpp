/*---------------------------------------------------------------
 * Test UDA Plugin: Test regular and structured data passing middleware
 *
 * Input Arguments:    IDAM_PLUGIN_INTERFACE *plugin_interface
 *
 * Returns:        testplugin    0 if read was successful
 *                    otherwise a Error Code is returned
 *            DATA_BLOCK    Structure with Data from the File
 *
 * Calls        freeDataBlock    to free Heap memory if an Error Occurs
 *
 * Notes:     All memory required to hold data is allocated dynamically
 *        in heap storage. Pointers to these areas of memory are held
 *        by the passed DATA_BLOCK structure. Local memory allocations
 *        are freed on exit. However, the blocks reserved for data are
 *        not and MUST BE FREED by the calling routine.
 *
 *---------------------------------------------------------------------------------------------------------------*/

#include "testplugin.h"

#include <chrono>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#endif
#include <vector>

#ifdef __GNUC__
#include <strings.h>
#endif

#include <clientserver/initStructs.h>
#include <server/pluginLoader.h>
#include <clientserver/makeRequestBlock.h>
#include <clientserver/printStructs.h>
#include <clientserver/stringUtils.h>
#include <fmt/format.h>
#include <serialisation/capnp_serialisation.h>
#include <structures/accessors.h>
#include <structures/struct.h>

#include "teststructs.h"
#ifdef OIDCAUTHENTICATION
#include "testplugin_authz.h"
#endif

#ifdef PUTDATAENABLED
#include <structures/accessors.h>
#endif // PUTDATAENABLED

#ifdef TESTUDT
#include <netdb.h>
#endif // TESTUDT

static int do_help(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test0(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test2(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test4(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test5(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test6(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test7(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test8(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test9(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test9A(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test10(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test11(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test12(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test13(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test14(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test15(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test16(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test18(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test19(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test20(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test21(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test22(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test23(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test24(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test25(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test26(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test27(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test28(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test30(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test31(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test32(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test33(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test34(IDAM_PLUGIN_INTERFACE* plugin_interface);

#ifdef PUTDATAENABLED
static int do_test40(IDAM_PLUGIN_INTERFACE* plugin_interface);
#endif // PUTDATAENABLED

static int do_test50(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_samename(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test60(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test61(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_test62(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_plugin(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_errortest(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_scalartest(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_putechotest(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_sleeptest(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_nullstrings(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_puttest(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_workerstart(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_putecho(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_dimerrortest(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_readtest(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_array1dtest(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_asymerrtest(IDAM_PLUGIN_INTERFACE* plugin_interface, int rank);

static int do_widedimtest(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* kind);
static int do_baddimtest(IDAM_PLUGIN_INTERFACE* plugin_interface, int method);
static int do_nulldimstest(IDAM_PLUGIN_INTERFACE* plugin_interface, unsigned int rank);
static int do_errormodeltest(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* kind);

static int do_call_plugin_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_call_plugin_test_index(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_call_plugin_test_slice(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_call_plugin_test_stride(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_silent_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_zero_code_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_zero_code_structure_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_detailed_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_call_plugin_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_call_plugin_silent_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_call_legacy_raise(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_call_legacy_log(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_call_plugin_error_subset_test(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_missingarraytest(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* missing);
static int do_emptytest(IDAM_PLUGIN_INTERFACE* plugin_interface);
static int do_authtoken(IDAM_PLUGIN_INTERFACE* plugin_interface);

#ifdef CAPNP_ENABLED
static int do_capnp_test(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_capnp_complex_test(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_nested_capnp_test(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_long_capnp_test(IDAM_PLUGIN_INTERFACE* plugin_interface);

static int do_large_capnp_test(IDAM_PLUGIN_INTERFACE* plugin_interface);
#endif // CAPNP_ENABLED

#ifdef TESTUDT
static int do_testudt(IDAM_PLUGIN_INTERFACE* plugin_interface);
#endif // TESTUDT

extern int testplugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    int err = 0;
    static short init = 0;

    //----------------------------------------------------------------------------------------
    // Standard v1 Plugin Interface

    REQUEST_DATA* request;

    unsigned short housekeeping;

    if (plugin_interface->interfaceVersion >= 1) {
        plugin_interface->pluginVersion = 1;
        request = plugin_interface->request_data;
        housekeeping = plugin_interface->housekeeping;
    } else {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Plugin Interface Version is Not Known: Unable to execute the request!");
    }

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "Interface exchanged on entry\n");

    //----------------------------------------------------------------------------------------
    // Heap Housekeeping

    // Plugin must maintain a list of open file handles and sockets: loop over and close all files and sockets
    // Plugin must maintain a list of plugin functions called: loop over and reset state and free heap.
    // Plugin must maintain a list of calls to other plugins: loop over and call each plugin with the housekeeping
    // request Plugin must destroy lists at end of housekeeping

    if (housekeeping || STR_IEQUALS(request->function, "reset")) {
        if (!init)
            return 0; // Not previously initialised: Nothing to do!
        init = 0;
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "reset function executed\n");
        return 0;
    }

    //----------------------------------------------------------------------------------------
    // Initialise

    if (!init || STR_IEQUALS(request->function, "init") || STR_IEQUALS(request->function, "initialise")) {
        init = 1;
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "plugin initialised\n");
        if (STR_IEQUALS(request->function, "init")
            || STR_IEQUALS(request->function, "initialise")) {
            return 0;
        }
    }

    if (!STR_IEQUALS(request->function, "test50")
        && plugin_interface->userdefinedtypelist == nullptr) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Unable to define Data Structures - nullptr list!");
    }

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "entering init_structure_definitions\n");

    init_structure_definitions(plugin_interface);

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "return from init_structure_definitions\n");

    //----------------------------------------------------------------------------------------
    // Plugin Functions
    //----------------------------------------------------------------------------------------

    if (STR_IEQUALS(request->function, "help")) {
        err = do_help(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test0") || STR_IEQUALS(request->function, "test1")) {
        // Single String - not a Structure
        //      test0: passed as a char/byte array
        //      test1: passed as type STRING
        err = do_test0(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test2") || STR_IEQUALS(request->function, "test3")) {
        // Array of Strings - not a Structure
        //      test2: as a rank 2 char/byte array
        //      test3: as an array of type STRING
        err = do_test2(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test4")) { // Simple Structure
        err = do_test4(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test5")) { // Simple Structure with String Array
        err = do_test5(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test6")) { // Simple Structure with String Array
        err = do_test6(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test7")) { // Simple Structure with String Array
        err = do_test7(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test8")) { // Simple Structure with String Array
        err = do_test8(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test9")) { // Array of Structures with various String types
        err = do_test9(plugin_interface);
    } else if (STR_IEQUALS(request->function, "test9A")) { // Array of Structures with string sub structures
        err = do_test9A(plugin_interface);
    } else

        //=========================================================================================================
        // Integer Tests

        if (STR_IEQUALS(request->function, "test10")) { // Single Integer
            err = do_test10(plugin_interface);
        } else if (STR_IEQUALS(request->function, "test11")) { // Simple Structure
            err = do_test11(plugin_interface);
        } else if (STR_IEQUALS(request->function, "test12")) { // Simple Structure
            err = do_test12(plugin_interface);
        } else if (STR_IEQUALS(request->function, "test13")) { // Simple Structure
            err = do_test13(plugin_interface);
        } else if (STR_IEQUALS(request->function, "test14")) { // Simple Structure
            err = do_test14(plugin_interface);
        } else if (STR_IEQUALS(request->function, "test15")) { // Simple Structure
            err = do_test15(plugin_interface);
        } else if (STR_IEQUALS(request->function, "test16")) { // Simple Structure
            err = do_test16(plugin_interface);
        } else if (STR_IEQUALS(request->function, "test18")) { // array of multi-typed Structures
            err = do_test18(plugin_interface);
        } else if (STR_IEQUALS(request->function, "test19")) { // array of multi-typed Structures
            err = do_test19(plugin_interface);
        } else

            //=========================================================================================================
            // Short Integer Tests

            if (STR_IEQUALS(request->function, "test20")) { // Single Short Integer
                err = do_test20(plugin_interface);
            } else if (STR_IEQUALS(request->function, "test21")) { // Simple Structure
                err = do_test21(plugin_interface);
            } else if (STR_IEQUALS(request->function, "test22")) { // Simple Structure
                err = do_test22(plugin_interface);
            } else if (STR_IEQUALS(request->function, "test23")) { // Simple Structure
                err = do_test23(plugin_interface);
            } else if (STR_IEQUALS(request->function, "test24")) { // Simple Structure
                err = do_test24(plugin_interface);
            } else if (STR_IEQUALS(request->function, "test25")) { // Simple Structure
                err = do_test25(plugin_interface);
            } else if (STR_IEQUALS(request->function, "test26")) { // Simple Structure
                err = do_test26(plugin_interface);
            } else if (STR_IEQUALS(request->function, "test27")) { // Simple Structure
                err = do_test27(plugin_interface);
            } else if (STR_IEQUALS(request->function, "test28")) { // Simple Structure
                err = do_test28(plugin_interface);
            } else

                //=====================================================================================================
                // Doubles

                if (STR_IEQUALS(request->function, "test30")) { // Simple Structure
                    err = do_test30(plugin_interface);
                } else if (STR_IEQUALS(request->function, "test31")) { // Rank 2 Array of Structures
                    err = do_test31(plugin_interface);
                } else if (STR_IEQUALS(request->function, "test32")) { // Compound Structure
                    err = do_test32(plugin_interface);
                } else if (STR_IEQUALS(request->function, "test33")) { // Compound Structure
                    err = do_test33(plugin_interface);
                } else if (STR_IEQUALS(request->function, "test34")) { // Compound Structure
                    err = do_test34(plugin_interface);
#ifdef PUTDATAENABLED
                } else if (STR_IEQUALS(request_block->function, "test40")) {
                    err = do_test40(plugin_interface);
#endif

                    //=====================================================================================================
                    // Misc

    } else if (STR_IEQUALS(request->function, "plugin")) {
        err = do_plugin(plugin_interface);
    } else if (STR_IEQUALS(request->function, "errortest")) {
        err = do_errortest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "scalartest")) {
        err = do_scalartest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "putechotest")) {
        err = do_putechotest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "nullstrings")) {
        err = do_nullstrings(plugin_interface);
    } else if (STR_IEQUALS(request->function, "sleeptest")) {
        err = do_sleeptest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "puttest")) {
        err = do_puttest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "putecho")) {
        err = do_putecho(plugin_interface);
    } else if (STR_IEQUALS(request->function, "dimerrortest")) {
        err = do_dimerrortest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "readtest")) {
        err = do_readtest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "workerstart")) {
        err = do_workerstart(plugin_interface);
    } else if (STR_IEQUALS(request->function, "array1dtest")) {
        err = do_array1dtest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "asymerrtest")) {
        err = do_asymerrtest(plugin_interface, 1);
    } else if (STR_IEQUALS(request->function, "asymerr2dtest")) {
        err = do_asymerrtest(plugin_interface, 2);
    } else if (STR_IEQUALS(request->function, "widedimtest_long") || STR_IEQUALS(request->function, "widedimtest_ulong") ||
               STR_IEQUALS(request->function, "widedimtest_long_small") ||
               STR_IEQUALS(request->function, "widedimtest_long_irregular") ||
               strncasecmp(request->function, "widedimtest_const_", strlen("widedimtest_const_")) == 0) {
        err = do_widedimtest(plugin_interface, request->function + strlen("widedimtest_"));
    } else if (STR_IEQUALS(request->function, "baddimtest")) {
        err = do_baddimtest(plugin_interface, 3); // method 3 without its offs/ints arrays: invalid model (44)
    } else if (STR_IEQUALS(request->function, "baddimmethodtest")) {
        err = do_baddimtest(plugin_interface, 99); // unknown method (45)
    } else if (strncasecmp(request->function, "missingarraytest_", strlen("missingarraytest_")) == 0) {
        err = do_missingarraytest(plugin_interface, request->function + strlen("missingarraytest_"));
    } else if (STR_IEQUALS(request->function, "nulldimstest")) {
        err = do_nulldimstest(plugin_interface, 2);
    } else if (STR_IEQUALS(request->function, "nulldims1test")) {
        err = do_nulldimstest(plugin_interface, 1);
    } else if (strncasecmp(request->function, "errormodeltest_", strlen("errormodeltest_")) == 0) {
        err = do_errormodeltest(plugin_interface, request->function + strlen("errormodeltest_"));
    } else if (STR_IEQUALS(request->function, "call_plugin_test")) {
        err = do_call_plugin_test(plugin_interface);
    } else if (STR_IEQUALS(request->function, "silent_error_test")) {
        err = do_silent_error_test(plugin_interface);
    } else if (STR_IEQUALS(request->function, "zero_code_error_test")) {
        err = do_zero_code_error_test(plugin_interface);
    } else if (STR_IEQUALS(request->function, "zero_code_structure_test")) {
        err = do_zero_code_structure_test(plugin_interface);
    } else if (STR_IEQUALS(request->function, "detailed_error_test")) {
        err = do_detailed_error_test(plugin_interface);
    } else if (STR_IEQUALS(request->function, "call_plugin_error_test")) {
        err = do_call_plugin_error_test(plugin_interface);
    } else if (STR_IEQUALS(request->function, "call_plugin_silent_error_test")) {
        err = do_call_plugin_silent_error_test(plugin_interface);
    } else if (STR_IEQUALS(request->function, "call_legacy_raise")) {
        err = do_call_legacy_raise(plugin_interface);
    } else if (STR_IEQUALS(request->function, "call_legacy_log")) {
        err = do_call_legacy_log(plugin_interface);
    } else if (STR_IEQUALS(request->function, "call_plugin_error_subset_test")) {
        err = do_call_plugin_error_subset_test(plugin_interface);
    } else if (STR_IEQUALS(request->function, "call_plugin_test_index")) {
        err = do_call_plugin_test_index(plugin_interface);
    } else if (STR_IEQUALS(request->function, "call_plugin_test_slice")) {
        err = do_call_plugin_test_slice(plugin_interface);
    } else if (STR_IEQUALS(request->function, "call_plugin_test_stride")) {
        err = do_call_plugin_test_stride(plugin_interface);
    } else if (STR_IEQUALS(request->function, "emptytest")) {
        err = do_emptytest(plugin_interface);
    } else if (STR_IEQUALS(request->function, "authtoken")) {
        err = do_authtoken(plugin_interface);
#ifdef OIDCAUTHENTICATION
    } else if (STR_IEQUALS(request->function, "authorise")) {
        err = testplugin_authorise(plugin_interface);
#endif
#ifdef TESTUDT
                } else if (STR_IEQUALS(request_block->function, "test40")) {
                    err = do_testudt(plugin_interface);
#endif
                } else if (STR_IEQUALS(request->function, "test50")) {
                    err = do_test50(plugin_interface);
                } else if (STR_IEQUALS(request->function, "samename")) {
                    err = do_samename(plugin_interface);
                } else if (STR_IEQUALS(request->function, "test60")) { // ENUM Type Data tests
                    err = do_test60(plugin_interface);
                } else if (STR_IEQUALS(request->function, "test61")) {
                    err = do_test61(plugin_interface);
                } else if (STR_IEQUALS(request->function, "test62")) {
                    err = do_test62(plugin_interface);
#ifdef CAPNP_ENABLED
                } else if (STR_IEQUALS(request->function, "capnp")) {
                    err = do_capnp_test(plugin_interface);
                } else if (STR_IEQUALS(request->function, "capnp_complex")) {
                    err = do_capnp_complex_test(plugin_interface);
                } else if (STR_IEQUALS(request->function, "capnp_nested")) {
                    err = do_nested_capnp_test(plugin_interface);
                } else if (STR_IEQUALS(request->function, "capnp_long")) {
                    err = do_long_capnp_test(plugin_interface);
                } else if (STR_IEQUALS(request->function, "capnp_large")) {
                    err = do_large_capnp_test(plugin_interface);
#endif // CAPNP_ENABLED
    } else {
        err = 999;
        udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, "testplugin", err, "Unknown function requested!");
    }

    return err;
}

void testError1(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    // Test of Error Management within Plugins
    int err = 9991;
    udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, "testplugin", err, "Test #1 of Error State Management");
}

void testError2(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    // Test of Error Management within Plugins
    int err = 9992;
    udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, "testplugin", err, "Test #2 of Error State Management");
}

static int do_help(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "help function called\n");

    const char* help = "\nTestplugin: Functions Names and Test Descriptions/n/n"
                       "test0-test9: String passing tests\n"
                       "\ttest0: single string as a char array\n"
                       "\ttest1: single string\n"
                       "\ttest2: multiple strings as a 2D array of chars\n"
                       "\ttest3: array of strings\n"
                       "\ttest4: data structure with a fixed length single string\n"
                       "\ttest5: data structure with a fixed length multiple string\n"
                       "\ttest6: data structure with an arbitrary length single string\n"
                       "\ttest7: data structure with a fixed number of arbitrary length strings\n"
                       "\ttest8: data structure with an arbitrary number of arbitrary length strings\n\n"
                       "\ttest9: array of data structures with a variety of string types\n\n"
                       "\ttest9A: array of data structures with a variety of string types and single sub structure\n\n"

                       "***test10-test18: Integer passing tests\n"
                       "\ttest10: single integer\n"
                       "\ttest11: fixed number (rank 1 array) of integers\n"
                       "\ttest12: arbitrary number (rank 1 array) of integers\n"
                       "\ttest13: fixed length rank 2 array of integers\n"
                       "\ttest14: arbitrary length rank 2 array of integers\n"
                       "\ttest15: data structure with a single integer\n"
                       "\ttest16: data structure with a fixed number of integers\n"
                       "\ttest17: data structure with a arbitrary number of integers\n"
                       "\ttest18: array of data structures with a variety of integer types\n\n"

                       "***test20-test28: Short Integer passing tests\n"
                       "\ttest20: single integer\n"
                       "\ttest21: fixed number (rank 1 array) of integers\n"
                       "\ttest22: arbitrary number (rank 1 array) of integers\n"
                       "\ttest23: fixed length rank 2 array of integers\n"
                       "\ttest24: arbitrary length rank 2 array of integers\n"
                       "\ttest25: data structure with a single integer\n"
                       "\ttest26: data structure with a fixed number of integers\n"
                       "\ttest27: data structure with a arbitrary number of integers\n"
                       "\ttest28: array of data structures with a variety of integer types\n\n"

                       "***test30-test32: double passing tests\n"
                       "\ttest30: pair of doubles (Coordinate)\n"

                       "***test40-test40: put data block receiving tests\n"

                       "\ttest50: Passing parameters into plugins via the source argument\n"

                       "\ttest60-62: ENUMLIST structures\n\n"

                       "plugin: test calling other plugins\n"

                       "error: Error reporting and server termination tests\n";

    initDataBlock(data_block);

    data_block->rank = 1;
    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));

    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    data_block->data_type = UDA_TYPE_STRING;
    strcpy(data_block->data_desc, "testplugins: help = description of this plugin");

    data_block->data = strdup(help);

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = (int)strlen(help) + 1;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    data_block->data_n = data_block->dims[0].dim_n;

    strcpy(data_block->data_label, "");
    strcpy(data_block->data_units, "");

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "help function completed\n");

    return 0;
}

static int do_test0(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    REQUEST_DATA* request = plugin_interface->request_data;

    const char* help = "Hello World!";

    initDataBlock(data_block);

    data_block->rank = 1;
    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));

    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    if (STR_IEQUALS(request->function, "test0")) {
        data_block->data_type = UDA_TYPE_CHAR;
        strcpy(data_block->data_desc, "testplugins: test0 = single string as a char array");
    } else {
        data_block->data_type = UDA_TYPE_STRING;
        strcpy(data_block->data_desc, "testplugins: test1 = single string");
    }

    data_block->data = strdup(help);

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = (int)strlen(help) + 1;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    data_block->data_n = data_block->dims[0].dim_n;

    strcpy(data_block->data_label, "");
    strcpy(data_block->data_units, "");

    return 0;
}

static int do_test2(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    REQUEST_DATA* request = plugin_interface->request_data;

    // An array of strings can be formed in two distinct ways.
    // 1> A fixed block of contiguous memory with each string beginning at a well defined regular location - as if each
    //    string were the same length.
    // 2> An array of string pointers: each string has its own length. Memory is not contiguous. This is the normal
    //    representation of string arrays.

    // To pass back the data as a block of chars/bytes or as type STRING, model 1 must be adopted - its how the
    // middleware operates. By labeling the type as STRING, we can convert the data within the client to the correct
    // type

    // create original data using model 2

    int sCount = 3;
    char** sarr = (char**)malloc(sCount * sizeof(char*));

    {
        for (int i = 0; i < sCount; i++) {
            sarr[i] = (char*)malloc(30 * sizeof(char));
        }
    }

    strcpy(sarr[0], "Hello World!");
    strcpy(sarr[1], "Qwerty keyboard");
    strcpy(sarr[2], "MAST Upgrade");

    // Maximum size of any individual string

    int sMax = 0;
    {
        for (int i = 0; i < sCount; i++) {
            int sLen;
            if ((sLen = (int)strlen(sarr[i]) + 1) > sMax) {
                sMax = sLen;
            }
        }
    }

    // Create a block of contigous memory and assign all bytes to nullptr character

    char* p = (char*)malloc(sMax * sCount * sizeof(char));
    memset(p, '\0', sMax * sCount);

    // Copy string data into the block positioned at regular intervals

    {
        for (int i = 0; i < sCount; i++) {
            strcpy(&p[i * sMax], sarr[i]);
        }
    }

    // Free original data

    {
        for (int i = 0; i < sCount; i++) {
            free(sarr[i]);
        }
    }
    free(sarr);

    initDataBlock(data_block);

    data_block->rank = 2;
    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));
    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    if (STR_IEQUALS(request->function, "test2")) {
        data_block->data_type = UDA_TYPE_CHAR;
        strcpy(data_block->data_desc, "testplugins: test2 = 2D array of chars");
    } else {
        data_block->data_type = UDA_TYPE_STRING;
        strcpy(data_block->data_desc, "testplugins: test3 = array of strings");
    }

    data_block->data = p;

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = sMax;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    data_block->dims[1].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[1].dim_n = sCount;
    data_block->dims[1].compressed = 1;
    data_block->dims[1].dim0 = 0.0;
    data_block->dims[1].diff = 1.0;
    data_block->dims[1].method = 0;

    data_block->data_n = data_block->dims[0].dim_n * data_block->dims[1].dim_n;

    strcpy(data_block->data_label, "");
    strcpy(data_block->data_units, "");

    return 0;
}

static int do_test4(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test4 {
        char value[56];
    } TEST4;

    TEST4* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST4");
    strcpy(usertype.source, "Test #4");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST4); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING"); // convert atomic type to a string label
    strcpy(field.desc, "string structure element: value[56]");

    field.pointer = 0;
    field.count = 56;
    field.rank = 1;

    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = field.count;

    field.size = field.count * sizeof(char);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST4*)malloc(sizeof(TEST4)); // Structured Data Must be a heap variable
    strcpy(data->value, "012345678901234567890");
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST4), "TEST4");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #4");
    strcpy(data_block->data_label, "Values: 012345678901234567890");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST4", 0);

    return 0;
}

static int do_test5(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test5 {
        char value[3][56];
    } TEST5;

    TEST5* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST5");
    strcpy(usertype.source, "Test #5");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST5); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING"); // convert atomic type to a string label
    strcpy(field.desc, "string structure element: value[3][56]");

    field.pointer = 0;
    field.count = 3 * 56;
    field.rank = 2;

    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = 56;
    field.shape[1] = 3;

    field.size = field.count * sizeof(char);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST5*)malloc(sizeof(TEST5)); // Structured Data Must be a heap variable
    strcpy(data->value[0], "012345678901234567890");
    strcpy(data->value[1], "QWERTY KEYBOARD");
    strcpy(data->value[2], "MAST TOKAMAK");
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST5), "TEST5");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #5");
    strcpy(data_block->data_label, "Values: 012345678901234567890, QWERTY KEYBOARD, MAST TOKAMAK");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST5", 0);

    return 0;
}

static int do_test6(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test6 {
        char* value;
    } TEST6;

    TEST6* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST6");
    strcpy(usertype.source, "Test #6");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST6); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING"); // convert atomic type to a string label
    strcpy(field.desc, "string structure element: *value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr;

    field.size = field.count * sizeof(char*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST6*)malloc(sizeof(TEST6)); // Structured Data Must be a heap variable
    data->value = (char*)malloc(56 * sizeof(char));
    strcpy(data->value, "PI=3.1415927");
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST6), "TEST6");
    addMalloc(plugin_interface->logmalloclist, (void*)data->value, 1, 56 * sizeof(char), "char");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #6");
    strcpy(data_block->data_label, "Value: PI=3.1415927");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST6", 0);

    return 0;
}

static int do_test7(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test7 {
        char* value[3]; // 3 strings of arbitrary length
    } TEST7;

    TEST7* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST7");
    strcpy(usertype.source, "Test #7");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST7); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING *"); // Array of String pointers
    strcpy(field.desc, "string structure element: *value[3]");

    field.pointer = 0;
    field.count = 3;
    field.rank = 1;

    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = 3;

    field.size = field.count * sizeof(char*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST7*)malloc(sizeof(TEST7)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST7), "TEST7");

    data->value[0] = (char*)malloc(56 * sizeof(char));
    data->value[1] = (char*)malloc(55 * sizeof(char));
    data->value[2] = (char*)malloc(54 * sizeof(char));

    addMalloc(plugin_interface->logmalloclist, (void*)data->value[0], 56, sizeof(char), "char");
    addMalloc(plugin_interface->logmalloclist, (void*)data->value[1], 55, sizeof(char), "char");
    addMalloc(plugin_interface->logmalloclist, (void*)data->value[2], 54, sizeof(char), "char");

    strcpy(data->value[0], "012345678901234567890");
    strcpy(data->value[1], "QWERTY KEYBOARD");
    strcpy(data->value[2], "MAST TOKAMAK");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #7");
    strcpy(data_block->data_label, "Values: 012345678901234567890, QWERTY KEYBOARD, MAST TOKAMAK");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST7", 0);

    return 0;
}

static int do_test8(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test8 {
        char** value; // arbitrary number of strings of arbitrary length
    } TEST8;

    TEST8* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST8");
    strcpy(usertype.source, "Test #8");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST8); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING *"); // Array of String pointers
    strcpy(field.desc, "string structure element: **value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr;

    field.size = field.count * sizeof(char**);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST8*)malloc(sizeof(TEST8)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST8), "TEST8");

    data->value = (char**)malloc(3 * sizeof(char*));
    addMalloc(plugin_interface->logmalloclist, (void*)data->value, 3, sizeof(char*), "STRING *");

    data->value[0] = (char*)malloc(56 * sizeof(char));
    data->value[1] = (char*)malloc(55 * sizeof(char));
    data->value[2] = (char*)malloc(54 * sizeof(char));

    addMalloc(plugin_interface->logmalloclist, (void*)data->value[0], 56, sizeof(char), "char");
    addMalloc(plugin_interface->logmalloclist, (void*)data->value[1], 55, sizeof(char), "char");
    addMalloc(plugin_interface->logmalloclist, (void*)data->value[2], 54, sizeof(char), "char");

    strcpy(data->value[0], "012345678901234567890");
    strcpy(data->value[1], "QWERTY KEYBOARD");
    strcpy(data->value[2], "MAST TOKAMAK");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #8");
    strcpy(data_block->data_label, "Values: 012345678901234567890, QWERTY KEYBOARD, MAST TOKAMAK");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST8", 0);

    return 0;
}

static int do_test9(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    // Create Data

    TEST9* data = (TEST9*)malloc(4 * sizeof(TEST9)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 4, sizeof(TEST9), "TEST9");

    {
        for (int i = 0; i < 4; i++) {
            strcpy(data[i].v1, "123212321232123212321");
            strcpy(data[i].v2[0], "012345678901234567890");
            strcpy(data[i].v2[1], "QWERTY KEYBOARD");
            strcpy(data[i].v2[2], "MAST TOKAMAK");

            data[i].v3 = (char*)malloc(56 * sizeof(char));
            strcpy(data[i].v3, "PI=3.1415927");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v3, 1, 56 * sizeof(char), "char");

            data[i].v4[0] = (char*)malloc(56 * sizeof(char));
            data[i].v4[1] = (char*)malloc(55 * sizeof(char));
            data[i].v4[2] = (char*)malloc(54 * sizeof(char));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v4[0], 56, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v4[1], 55, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v4[2], 54, sizeof(char), "char");
            strcpy(data[i].v4[0], "012345678901234567890");
            strcpy(data[i].v4[1], "QWERTY KEYBOARD");
            strcpy(data[i].v4[2], "MAST TOKAMAK");

            data[i].v5 = (char**)malloc(3 * sizeof(char*));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v5, 3, sizeof(char*), "STRING *");
            data[i].v5[0] = (char*)malloc(56 * sizeof(char));
            data[i].v5[1] = (char*)malloc(55 * sizeof(char));
            data[i].v5[2] = (char*)malloc(54 * sizeof(char));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v5[0], 56, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v5[1], 55, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v5[2], 54, sizeof(char), "char");
            strcpy(data[i].v5[0], "012345678901234567890");
            strcpy(data[i].v5[1], "QWERTY KEYBOARD");
            strcpy(data[i].v5[2], "MAST TOKAMAK");
        }
    }

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 1;
    data_block->data_n = 4;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #9");
    strcpy(data_block->data_label, "Multiple test results");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST9", 0);

    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));

    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = data_block->data_n;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    return 0;
}

static int do_test9A(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    // Create Data

    TEST9A* data = (TEST9A*)malloc(4 * sizeof(TEST9A)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 4, sizeof(TEST9A), "TEST9A");

    {
        for (int i = 0; i < 4; i++) {
            strcpy(data[i].v1, "123212321232123212321");
            strcpy(data[i].v2[0], "012345678901234567890");
            strcpy(data[i].v2[1], "QWERTY KEYBOARD");
            strcpy(data[i].v2[2], "MAST TOKAMAK");

            data[i].v3 = (char*)malloc(56 * sizeof(char));
            strcpy(data[i].v3, "PI=3.1415927");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v3, 1, 56 * sizeof(char), "char");

            data[i].v4[0] = (char*)malloc(56 * sizeof(char));
            data[i].v4[1] = (char*)malloc(55 * sizeof(char));
            data[i].v4[2] = (char*)malloc(54 * sizeof(char));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v4[0], 56, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v4[1], 55, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v4[2], 54, sizeof(char), "char");
            strcpy(data[i].v4[0], "012345678901234567890");
            strcpy(data[i].v4[1], "QWERTY KEYBOARD");
            strcpy(data[i].v4[2], "MAST TOKAMAK");

            data[i].v5 = (char**)malloc(3 * sizeof(char*));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v5, 3, sizeof(char*), "STRING *");
            data[i].v5[0] = (char*)malloc(56 * sizeof(char));
            data[i].v5[1] = (char*)malloc(55 * sizeof(char));
            data[i].v5[2] = (char*)malloc(54 * sizeof(char));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v5[0], 56, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v5[1], 55, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v5[2], 54, sizeof(char), "char");
            strcpy(data[i].v5[0], "012345678901234567890");
            strcpy(data[i].v5[1], "QWERTY KEYBOARD");
            strcpy(data[i].v5[2], "MAST TOKAMAK");

            strcpy(data[i].v6.v1, "123212321232123212321");
            strcpy(data[i].v6.v2[0], "012345678901234567890");
            strcpy(data[i].v6.v2[1], "QWERTY KEYBOARD");
            strcpy(data[i].v6.v2[2], "MAST TOKAMAK");

            data[i].v6.v3 = (char*)malloc(56 * sizeof(char));
            strcpy(data[i].v6.v3, "PI=3.1415927");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v6.v3, 1, 56 * sizeof(char), "char");

            data[i].v6.v4[0] = (char*)malloc(56 * sizeof(char));
            data[i].v6.v4[1] = (char*)malloc(55 * sizeof(char));
            data[i].v6.v4[2] = (char*)malloc(54 * sizeof(char));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v6.v4[0], 56, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v6.v4[1], 55, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v6.v4[2], 54, sizeof(char), "char");
            strcpy(data[i].v6.v4[0], "012345678901234567890");
            strcpy(data[i].v6.v4[1], "QWERTY KEYBOARD");
            strcpy(data[i].v6.v4[2], "MAST TOKAMAK");

            data[i].v6.v5 = (char**)malloc(3 * sizeof(char*));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v6.v5, 3, sizeof(char*), "STRING *");
            data[i].v6.v5[0] = (char*)malloc(56 * sizeof(char));
            data[i].v6.v5[1] = (char*)malloc(55 * sizeof(char));
            data[i].v6.v5[2] = (char*)malloc(54 * sizeof(char));
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v6.v5[0], 56, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v6.v5[1], 55, sizeof(char), "char");
            addMalloc(plugin_interface->logmalloclist, (void*)data[i].v6.v5[2], 54, sizeof(char), "char");
            strcpy(data[i].v6.v5[0], "012345678901234567890");
            strcpy(data[i].v6.v5[1], "QWERTY KEYBOARD");
            strcpy(data[i].v6.v5[2], "MAST TOKAMAK");
        }
    }

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 1;
    data_block->data_n = 4;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #9A");
    strcpy(data_block->data_label, "Multiple test results");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST9A", 0);

    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));
    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = data_block->data_n;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    return 0;
}

static int do_test10(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    // Create Data

    int* data = (int*)malloc(sizeof(int));
    data[0] = 7;

    // Pass Data

    data_block->data_type = UDA_TYPE_INT;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #10");
    strcpy(data_block->data_label, "Value: 7");
    strcpy(data_block->data_units, "");

    return 0;
}

static int do_test11(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test11 {
        int value;
    } TEST11;

    TEST11* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST11");
    strcpy(usertype.source, "Test #11");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST11); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int"); // convert atomic type to a string label
    strcpy(field.desc, "single integer structure element: value");

    field.pointer = 0;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr; // Needed when rank >= 1

    field.size = field.count * sizeof(int);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST11*)malloc(sizeof(TEST11)); // Structured Data Must be a heap variable
    data[0].value = 11;
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST11), "TEST11");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #11");
    strcpy(data_block->data_label, "Value: 11");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST11", 0);

    return 0;
}

static int do_test12(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test12 {
        int value[3];
    } TEST12;

    TEST12* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST12");
    strcpy(usertype.source, "Test #12");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST12); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int"); // convert atomic type to a string label
    strcpy(field.desc, "single integer structure element: value");

    field.pointer = 0;
    field.count = 3;
    field.rank = 1;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = field.count;

    field.size = field.count * sizeof(int);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST12*)malloc(sizeof(TEST12)); // Structured Data Must be a heap variable
    data[0].value[0] = 10;
    data[0].value[1] = 11;
    data[0].value[2] = 12;
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST12), "TEST12");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #12");
    strcpy(data_block->data_label, "Values: 10,11,12");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST12", 0);

    return 0;
}

static int do_test13(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test13 {
        int value[2][3];
    } TEST13;

    TEST13* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST13");
    strcpy(usertype.source, "Test #13");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST13); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int"); // convert atomic type to a string label
    strcpy(field.desc, "single integer structure element: value");

    field.pointer = 0;
    field.count = 6;
    field.rank = 2;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = 2;
    field.shape[1] = 3; // Reversed ... Fortran/IDL like

    field.size = field.count * sizeof(int);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST13*)malloc(sizeof(TEST13)); // Structured Data Must be a heap variable
    data[0].value[0][0] = 0;
    data[0].value[0][1] = 1;
    data[0].value[0][2] = 2;
    data[0].value[1][0] = 10;
    data[0].value[1][1] = 11;
    data[0].value[1][2] = 12;
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST13), "TEST13");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #13");
    strcpy(data_block->data_label, "Values: {0,1,2},{10,11,12}");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST13", 0);

    return 0;
}

static int do_test14(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test14 {
        int* value;
    } TEST14;

    TEST14* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST14");
    strcpy(usertype.source, "Test #14");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST14); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int"); // convert atomic type to a string label
    strcpy(field.desc, "single integer structure element: int *value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr; // Needed when rank >= 1

    field.size = field.count * sizeof(int*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST14*)malloc(sizeof(TEST14)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST14), "TEST14");

    data[0].value = (int*)malloc(sizeof(int));
    addMalloc(plugin_interface->logmalloclist, (void*)data[0].value, 1, sizeof(int), "int");

    data[0].value[0] = 14;

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #14");
    strcpy(data_block->data_label, "int *value: 14");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST14", 0);

    return 0;
}

static int do_test15(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test15 {
        int* value;
    } TEST15;

    TEST15* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST15");
    strcpy(usertype.source, "Test #15");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST15); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int"); // convert atomic type to a string label
    strcpy(field.desc, "single integer structure element: value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;

    field.size = field.count * sizeof(int*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST15*)malloc(sizeof(TEST15)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST15), "TEST15");

    data[0].value = (int*)malloc(3 * sizeof(int));
    int shape[] = {3};
    addMalloc2(plugin_interface->logmalloclist, (void*)data[0].value, 3, sizeof(int), "int", 1, shape);

    data[0].value[0] = 13;
    data[0].value[1] = 14;
    data[0].value[2] = 15;

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #15");
    strcpy(data_block->data_label, "Values: 13,14,15");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST15", 0);

    return 0;
}

static int do_test16(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test16 {
        int* value;
    } TEST16;

    TEST16* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST16");
    strcpy(usertype.source, "Test #16");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST16); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int"); // convert atomic type to a string label
    strcpy(field.desc, "single integer structure element: value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;

    field.size = field.count * sizeof(int*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST16*)malloc(sizeof(TEST16)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST16), "TEST16");

    int* shape = (int*)malloc(2 * sizeof(int));
    shape[0] = 2;
    shape[1] = 3;
    int count = shape[0] * shape[1];
    int rank = 2;
    data[0].value = (int*)malloc(count * sizeof(int));
    addMalloc2(plugin_interface->logmalloclist, (void*)data[0].value, count, sizeof(int), "int", rank, shape);

    data[0].value[0] = 0;
    data[0].value[1] = 1;
    data[0].value[2] = 2;
    data[0].value[3] = 10;
    data[0].value[4] = 11;
    data[0].value[5] = 12;

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #16");
    strcpy(data_block->data_label, "Values: {0,1,2},{10,11,12}");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST16", 0);

    return 0;
}

static int do_test18(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test18 {
        int value;
    } TEST18;

    TEST18* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST18");
    strcpy(usertype.source, "Test #18");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST18); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int"); // convert atomic type to a string label
    strcpy(field.desc, "single integer structure element: value");

    field.pointer = 0;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr; // Needed when rank >= 1

    field.size = field.count * sizeof(int);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data_block->data_n = 100000;
    data = (TEST18*)malloc(data_block->data_n * sizeof(TEST18)); // Structured Data Must be a heap variable

    {
        for (int i = 0; i < data_block->data_n; i++) {
            data[i].value = i;
        }
    }
    addMalloc(plugin_interface->logmalloclist, (void*)data, data_block->data_n, sizeof(TEST18), "TEST18");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Array Integer Data Test #18");
    strcpy(data_block->data_label, "100000 Values: i 0, 100000");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST18", 0);

    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));
    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = data_block->data_n;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    return 0;
}

static int do_test19(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test19A {
        int value;
    } TEST19A;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST19A");
    strcpy(usertype.source, "Test #19");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST19A); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int");
    strcpy(field.desc, "integer structure element");

    field.pointer = 0;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr; // Needed when rank >= 1

    field.size = field.count * sizeof(int);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    typedef struct Test19 {
        int value;
        TEST19A vals[7];
    } TEST19;

    TEST19* data;

    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST19");
    strcpy(usertype.source, "Test #19");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST19); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;

    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_INT;
    strcpy(field.type, "int");
    strcpy(field.desc, "integer");

    field.pointer = 0;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr; // Needed when rank >= 1

    field.size = field.count * sizeof(int);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    offset = field.offset + field.size; // Next Offset
    addCompoundField(&usertype, field); // Single Structure element

    initCompoundField(&field);

    strcpy(field.name, "vals");
    field.atomictype = UDA_TYPE_UNKNOWN;
    strcpy(field.type, "TEST19A");
    strcpy(field.desc, "structure TEST19A");

    field.pointer = 0;
    field.count = 7;
    field.rank = 1;

    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = 7;

    field.size = field.count * sizeof(TEST19A);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data_block->data_n = 3;
    data = (TEST19*)malloc(data_block->data_n * sizeof(TEST19)); // Structured Data Must be a heap variable

    {
        for (int i = 0; i < data_block->data_n; i++) {
            data[i].value = 3 + i;
            for (int j = 0; j < 7; j++) {
                data[i].vals[j].value = 10 * i + j;
            }
        }
    }
    addMalloc(plugin_interface->logmalloclist, (void*)data, data_block->data_n, sizeof(TEST19), "TEST19");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Test #19");
    strcpy(data_block->data_label, "Values: ");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST19", 0);

    data_block->dims = (DIMS*)malloc(data_block->rank * sizeof(DIMS));
    for (unsigned int i = 0; i < data_block->rank; i++) {
        initDimBlock(&data_block->dims[i]);
    }

    data_block->dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    data_block->dims[0].dim_n = data_block->data_n;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0.0;
    data_block->dims[0].diff = 1.0;
    data_block->dims[0].method = 0;

    return 0;
}

static int do_test20(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    // Create Data

    short* data = (short*)malloc(sizeof(short));
    data[0] = 7;

    // Pass Data

    data_block->data_type = UDA_TYPE_SHORT;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #20");
    strcpy(data_block->data_label, "Short Value: 7");
    strcpy(data_block->data_units, "");

    return 0;
}

static int do_test21(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test21 {
        short value;
    } TEST21;

    TEST21* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST21");
    strcpy(usertype.source, "Test #21");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST21); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_SHORT;
    strcpy(field.type, "short"); // convert atomic type to a string label
    strcpy(field.desc, "single short integer structure element: value");

    field.pointer = 0;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr; // Needed when rank >= 1

    field.size = field.count * sizeof(short);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST21*)malloc(sizeof(TEST21)); // Structured Data Must be a heap variable
    data[0].value = 21;
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST21), "TEST21");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #21");
    strcpy(data_block->data_label, "Short Value: 21");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST21", 0);

    return 0;
}

static int do_test22(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test22 {
        short value[3];
    } TEST22;

    TEST22* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST22");
    strcpy(usertype.source, "Test #22");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST22); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_SHORT;
    strcpy(field.type, "short"); // convert atomic type to a string label
    strcpy(field.desc, "single short integer structure element: value");

    field.pointer = 0;
    field.count = 3;
    field.rank = 1;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = field.count;

    field.size = field.count * sizeof(short);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST22*)malloc(sizeof(TEST22)); // Structured Data Must be a heap variable
    data[0].value[0] = 20;
    data[0].value[1] = 21;
    data[0].value[2] = 22;
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST22), "TEST22");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #22");
    strcpy(data_block->data_label, "Short Array Values: 20,21,22");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST22", 0);

    return 0;
}

static int do_test23(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test23 {
        short value[2][3];
    } TEST23;

    TEST23* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST23");
    strcpy(usertype.source, "Test #23");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST23); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_SHORT;
    strcpy(field.type, "short"); // convert atomic type to a string label
    strcpy(field.desc, "short integer array: value");

    field.pointer = 0;
    field.count = 6;
    field.rank = 2;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = 3;
    field.shape[1] = 2;

    field.size = field.count * sizeof(short);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST23*)malloc(sizeof(TEST23)); // Structured Data Must be a heap variable
    data[0].value[0][0] = 0;
    data[0].value[0][1] = 1;
    data[0].value[0][2] = 2;
    data[0].value[1][0] = 10;
    data[0].value[1][1] = 11;
    data[0].value[1][2] = 12;
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST23), "TEST23");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #23");
    strcpy(data_block->data_label, "Values: {0,1,2},{10,11,12}");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST23", 0);

    return 0;
}

static int do_test24(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test24 {
        short* value;
    } TEST24;

    TEST24* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST24");
    strcpy(usertype.source, "Test #24");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST24); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_SHORT;
    strcpy(field.type, "short"); // convert atomic type to a string label
    strcpy(field.desc, "short *value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;

    field.shape = nullptr; // Needed when rank >= 1

    field.size = field.count * sizeof(short*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST24*)malloc(sizeof(TEST24)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST24), "TEST24");

    data[0].value = (short*)malloc(sizeof(short));
    addMalloc(plugin_interface->logmalloclist, (void*)data[0].value, 1, sizeof(short), "short");

    data[0].value[0] = 24;

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #24");
    strcpy(data_block->data_label, "short *value: 14");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST24", 0);

    return 0;
}

static int do_test25(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test25 {
        short* value;
    } TEST25;

    TEST25* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST25");
    strcpy(usertype.source, "Test #25");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST25); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_SHORT;
    strcpy(field.type, "short"); // convert atomic type to a string label
    strcpy(field.desc, "short *value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;

    field.size = field.count * sizeof(short*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST25*)malloc(sizeof(TEST25)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST25), "TEST25");

    data[0].value = (short*)malloc(3 * sizeof(short));
    int shape[] = {3};
    addMalloc2(plugin_interface->logmalloclist, (void*)data[0].value, 3, sizeof(short), "short", 1, shape);

    data[0].value[0] = 13;
    data[0].value[1] = 14;
    data[0].value[2] = 15;

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #25");
    strcpy(data_block->data_label, "Short Values: 13,14,15");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST25", 0);

    return 0;
}

static int do_test26(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test26 {
        short* value;
    } TEST26;

    TEST26* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST26");
    strcpy(usertype.source, "Test #26");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST26); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_SHORT;
    strcpy(field.type, "short"); // convert atomic type to a string label
    strcpy(field.desc, "short *value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;

    field.size = field.count * sizeof(short*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data Structure

    data = (TEST26*)malloc(sizeof(TEST26)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST26), "TEST26");

    // Data is a compact Fortran like rank 2 array

    data[0].value = (short*)malloc(6 * sizeof(short));
    int* shape = (int*)malloc(2 * sizeof(int));
    shape[0] = 3;
    shape[1] = 2;
    addMalloc2(plugin_interface->logmalloclist, (void*)data[0].value, 6, sizeof(short), "short", 2, shape);

    data[0].value[0] = 13;
    data[0].value[1] = 14;
    data[0].value[2] = 15;

    data[0].value[3] = 23;
    data[0].value[4] = 24;
    data[0].value[5] = 25;

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #26");
    strcpy(data_block->data_label, "Short Values: 13,14,15   23,24,25");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST26", 0);

    return 0;
}

static int do_test27(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test27 {
        short value[2][3][4];
    } TEST27;

    TEST27* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST27");
    strcpy(usertype.source, "Test #27");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST27); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_SHORT;
    strcpy(field.type, "short"); // convert atomic type to a string label
    strcpy(field.desc, "short integer array: value");

    field.pointer = 0;
    field.count = 24;
    field.rank = 3;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = 4;
    field.shape[1] = 3;
    field.shape[2] = 2;

    field.size = field.count * sizeof(short);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST27*)malloc(sizeof(TEST27)); // Structured Data Must be a heap variable

    data[0].value[0][0][0] = 0;
    data[0].value[0][0][1] = 1;
    data[0].value[0][0][2] = 2;
    data[0].value[0][0][3] = 3;
    data[0].value[0][1][0] = 10;
    data[0].value[0][1][1] = 11;
    data[0].value[0][1][2] = 12;
    data[0].value[0][1][3] = 13;
    data[0].value[0][2][0] = 20;
    data[0].value[0][2][1] = 21;
    data[0].value[0][2][2] = 22;
    data[0].value[0][2][3] = 23;

    data[0].value[1][0][0] = 100;
    data[0].value[1][0][1] = 101;
    data[0].value[1][0][2] = 102;
    data[0].value[1][0][3] = 103;
    data[0].value[1][1][0] = 110;
    data[0].value[1][1][1] = 111;
    data[0].value[1][1][2] = 112;
    data[0].value[1][1][3] = 113;
    data[0].value[1][2][0] = 120;
    data[0].value[1][2][1] = 121;
    data[0].value[1][2][2] = 122;
    data[0].value[1][2][3] = 123;

    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST27), "TEST27");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #27");
    strcpy(data_block->data_label, "Values: {0,1,2,3},{10,11,12,13},...");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST27", 0);

    return 0;
}

static int do_test28(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test28 {
        short* value;
    } TEST28;

    TEST28* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST28");
    strcpy(usertype.source, "Test #28");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST28); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    strcpy(field.name, "value");
    field.atomictype = UDA_TYPE_SHORT;
    strcpy(field.type, "short"); // convert atomic type to a string label
    strcpy(field.desc, "short *value");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;

    field.size = field.count * sizeof(short*);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data Structure

    data = (TEST28*)malloc(sizeof(TEST28)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST28), "TEST28");

    // Data is a compact Fortran like rank 3 array

    data[0].value = (short*)malloc(24 * sizeof(short));
    int* shape = (int*)malloc(3 * sizeof(int));
    shape[0] = 4;
    shape[1] = 3;
    shape[2] = 2;
    addMalloc2(plugin_interface->logmalloclist, (void*)data[0].value, 24, sizeof(short), "short", 3, shape);

    int index = 0;
    data[0].value[index++] = 0;
    data[0].value[index++] = 1;
    data[0].value[index++] = 2;
    data[0].value[index++] = 3;
    data[0].value[index++] = 10;
    data[0].value[index++] = 11;
    data[0].value[index++] = 12;
    data[0].value[index++] = 13;
    data[0].value[index++] = 20;
    data[0].value[index++] = 21;
    data[0].value[index++] = 22;
    data[0].value[index++] = 23;
    data[0].value[index++] = 100;
    data[0].value[index++] = 101;
    data[0].value[index++] = 102;
    data[0].value[index++] = 103;
    data[0].value[index++] = 110;
    data[0].value[index++] = 111;
    data[0].value[index++] = 112;
    data[0].value[index++] = 113;
    data[0].value[index++] = 120;
    data[0].value[index++] = 121;
    data[0].value[index++] = 122;
    data[0].value[index] = 123;

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #28");
    strcpy(data_block->data_label, "Short Values: 13,14,15   23,24,25");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST28", 0);

    return 0;
}

static int do_test30(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test30 {
        double R;
        double Z;
    } TEST30;

    TEST30* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST30");
    strcpy(usertype.source, "Test #30");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST30); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;

    initCompoundField(&field);
    defineField(&field, "R", "double structure element", &offset, SCALARDOUBLE);

    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "Z", "double structure element", &offset, SCALARDOUBLE);

    addCompoundField(&usertype, field);

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data = (TEST30*)malloc(sizeof(TEST30)); // Structured Data Must be a heap variable
    data[0].R = 1.0;
    data[0].Z = 2.0;
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST30), "TEST30");

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #30");
    strcpy(data_block->data_label, "Double Values: (1, 2)");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST30", 0);

    return 0;
}

static int do_test31(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test30 {
        double R;
        double Z;
    } TEST30;

    TEST30* data;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST30");
    strcpy(usertype.source, "Test #31");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST30); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;

    initCompoundField(&field);
    defineField(&field, "R", "double structure element", &offset, SCALARDOUBLE);

    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "Z", "double structure element", &offset, SCALARDOUBLE);

    addCompoundField(&usertype, field);

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    int count = 100;
    data = (TEST30*)malloc(count * sizeof(TEST30)); // Structured Data Must be a heap variable

    offset = 0;

    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < 20; j++) {
            data[offset].R = (double)offset;
            data[offset].Z = 10.0 * (double)offset;
            offset++;
        }
    }

    int rank = 2;
    int* shape = (int*)malloc(2 * sizeof(int));
    shape[0] = 5;
    shape[1] = 20;

    addMalloc2(plugin_interface->logmalloclist, (void*)data, count, sizeof(TEST30), "TEST30", rank, shape);

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #30");
    strcpy(data_block->data_label, "Double Values [5, 20] : (1*, 10*)");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST30", 0);

    return 0;
}

static int do_test32(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test32A {
        double R;
        double Z;
    } TEST32A;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST32A");
    strcpy(usertype.source, "Test #32");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST32A); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;

    initCompoundField(&field);
    defineField(&field, "R", "double structure element", &offset, SCALARDOUBLE);

    addCompoundField(&usertype, field); // Single Structure element

    initCompoundField(&field);
    defineField(&field, "Z", "double structure element", &offset, SCALARDOUBLE);

    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    typedef struct Test32 {
        int count;
        TEST32A coords[100];
    } TEST32;

    TEST32* data;

    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST32");
    strcpy(usertype.source, "Test #32");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST32); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;

    initCompoundField(&field);
    defineField(&field, "count", "int structure element", &offset, SCALARINT);

    addCompoundField(&usertype, field); // Single Structure element

    initCompoundField(&field);

    strcpy(field.name, "coords");
    field.atomictype = UDA_TYPE_UNKNOWN;
    strcpy(field.type, "TEST32A");
    strcpy(field.desc, "structure TEST32A");

    field.pointer = 0;
    field.count = 100;
    field.rank = 1;

    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = field.count;

    field.size = field.count * sizeof(TEST32A);
    field.offset = offsetof(TEST32, coords);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);

    addCompoundField(&usertype, field); // Single Structure element

    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data_block->data_n = 1;
    data = (TEST32*)malloc(data_block->data_n * sizeof(TEST32)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, data_block->data_n, sizeof(TEST32), "TEST32");

    data[0].count = field.count;

    for (int i = 0; i < field.count; i++) {
        data[0].coords[i].R = 1.0 * i;
        data[0].coords[i].Z = 10.0 * i;
    }

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #32");
    strcpy(data_block->data_label, "Double Values [5, 20] : (1*, 10*)");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST32", 0);

    return 0;
}

static int do_test33(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test33A {
        double R;
        double Z;
    } TEST33A;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST33A");
    strcpy(usertype.source, "Test #33");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST33A); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;

    initCompoundField(&field);
    defineField(&field, "R", "double structure element", &offset, SCALARDOUBLE);

    addCompoundField(&usertype, field); // Single Structure element

    initCompoundField(&field);
    defineField(&field, "Z", "double structure element", &offset, SCALARDOUBLE);

    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    typedef struct Test33 {
        int count;
        TEST33A* coords;
    } TEST33;

    TEST33* data;

    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST33");
    strcpy(usertype.source, "Test #33");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST33); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;

    initCompoundField(&field);
    defineField(&field, "count", "int structure element", &offset, SCALARINT);

    addCompoundField(&usertype, field); // Single Structure element

    initCompoundField(&field);

    strcpy(field.name, "coords");
    field.atomictype = UDA_TYPE_UNKNOWN;
    strcpy(field.type, "TEST33A");
    strcpy(field.desc, "structure TEST33A");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;

    field.size = field.count * sizeof(TEST33A*);
    field.offset = offsetof(TEST33, coords);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);

    addCompoundField(&usertype, field); // Single Structure element

    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data_block->data_n = 1;
    data = (TEST33*)malloc(data_block->data_n * sizeof(TEST33)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, data_block->data_n, sizeof(TEST33), "TEST33");

    data->count = 100;
    data->coords = (TEST33A*)malloc(data->count * sizeof(TEST33A));

    int rank = 2;
    auto shape = (int*)malloc(2 * sizeof(int));
    shape[0] = 5;
    shape[1] = 20;

    addMalloc2(plugin_interface->logmalloclist, (void*)data->coords, data->count, sizeof(TEST33A), "TEST33A", rank,
               shape);

    for (int i = 0; i < data->count; i++) {
        data->coords[i].R = 1.0 * i;
        data->coords[i].Z = 10.0 * i;
    }

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #33");
    strcpy(data_block->data_label, "Double Values [5, 20] : (1*, 10*)");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST33", 0);

    return 0;
}

static int do_test34(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    typedef struct Test33A {
        unsigned char* R;
        unsigned char* Z;
    } TEST33A;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST33A");
    strcpy(usertype.source, "Test #33");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST33A); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;

    initCompoundField(&field);
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;
    defineField(&field, "R", "unsigned char structure element", &offset, ARRAYUCHAR);

    addCompoundField(&usertype, field); // Single Structure element

    initCompoundField(&field);
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;
    defineField(&field, "Z", "unsigned char structure element", &offset, ARRAYUCHAR);

    addCompoundField(&usertype, field); // Single Structure element

    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;
    addUserDefinedType(userdefinedtypelist, usertype);

    typedef struct Test33 {
        int count;
        TEST33A* coords;
    } TEST33;

    TEST33* data;

    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST33");
    strcpy(usertype.source, "Test #33");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST33); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;

    initCompoundField(&field);
    defineField(&field, "count", "int structure element", &offset, SCALARINT);

    addCompoundField(&usertype, field); // Single Structure element

    initCompoundField(&field);

    strcpy(field.name, "coords");
    field.atomictype = UDA_TYPE_UNKNOWN;
    strcpy(field.type, "TEST33A");
    strcpy(field.desc, "structure TEST33A");

    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;

    field.size = field.count * sizeof(TEST33A*);
    field.offset = (int)offsetof(TEST33, coords);
    field.offpad = (int)padding((size_t)offset, field.type);
    field.alignment = getalignmentof(field.type);

    addCompoundField(&usertype, field); // Single Structure element

    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    data_block->data_n = 1;
    data = (TEST33*)malloc(data_block->data_n * sizeof(TEST33)); // Structured Data Must be a heap variable
    addMalloc(plugin_interface->logmalloclist, (void*)data, data_block->data_n, sizeof(TEST33), "TEST33");

    data->count = 100;
    data->coords = (TEST33A*)malloc(data->count * sizeof(TEST33A));

    int rank = 2;
    int* shape = (int*)malloc(2 * sizeof(int));
    shape[0] = 5;
    shape[1] = 20;

    addMalloc2(plugin_interface->logmalloclist, (void*)data->coords, data->count, sizeof(TEST33A), "TEST33A", rank,
               shape);

    for (int i = 0; i < data->count; i++) {
        data->coords[i].R = (unsigned char*)malloc(10 * sizeof(unsigned char));
        data->coords[i].Z = (unsigned char*)malloc(10 * sizeof(unsigned char));

        addMalloc(plugin_interface->logmalloclist, (void*)data->coords[i].R, 10, sizeof(unsigned char),
                  "unsigned char *");
        addMalloc(plugin_interface->logmalloclist, (void*)data->coords[i].Z, 10, sizeof(unsigned char),
                  "unsigned char *");

        for (int j = 0; j < 10; ++j) {
            data->coords[i].R[j] = (unsigned char)(1 * i);
            data->coords[i].Z[j] = (unsigned char)(10 * i);
        }

        //        data->coords[i].R = 1 * i;
        //        data->coords[i].Z = 10 * i;
    }

    // Pass Data

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Structure Data Test #33");
    strcpy(data_block->data_label, "Double Values [5, 20] : (1*, 10*)");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST33", 0);

    return 0;
}

#ifdef PUTDATAENABLED
//======================================================================================
// Receiving Put Data Blocks - structured data as arguments to a plugin
// Echo passed data back as an array of structures
// The library won't build if the server version is not OK for this functionality
// If the client cannot pass putdata blocks then no data will appear here to process.
static int do_test40(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    typedef struct Test40 {
        unsigned int dataCount;
        void* data;
    } TEST40;

    typedef struct Test41 {
        int count;
        TEST40* blocks;
    } TEST41;

    int err = 0;

    DATA_BLOCKX* data_block = plugin_interface->data_block;
    REQUEST_BLOCK* request_block = plugin_interface->request_block;

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST40");
    strcpy(usertype.source, "Test #40");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST40); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    int offset = 0;

    COMPOUNDFIELD field;
    initCompoundField(&field);

    // The number of data blocks is given by: request_block->putDataBlockList.blockCount
    // For this test, all blocks must be of the same type: request_block->putDataBlockList.putDataBlock[0].data_type;
    // Repeat call with changing types may cause client side issues!

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "Number of PutData Blocks: %d\n", request_block->putDataBlockList.blockCount);

    if (request_block->putDataBlockList.blockCount == 0) {
        err = 999;
        UDA_PLUGIN_ADD_ERROR(plugin_interface, err, "No Put Data Blocks to process!");
        return err;
    }

    defineField(&field, "dataCount", "the number of data array elements", &offset, SCALARUINT);

    switch (request_block->putDataBlockList.putDataBlock[0].data_type) {
        case UDA_TYPE_INT:
            defineField(&field, "data", "the block data array", &offset, ARRAYINT);
            break;
        case UDA_TYPE_FLOAT:
            defineField(&field, "data", "the block data array", &offset, ARRAYFLOAT);
            break;
        case UDA_TYPE_DOUBLE:
            defineField(&field, "data", "the block data array", &offset, ARRAYDOUBLE);
            break;
    }

    addUserDefinedType(userdefinedtypelist, usertype);

    initUserDefinedType(&usertype); // New structure definition

    strcpy(usertype.name, "TEST41");
    strcpy(usertype.source, "Test #41");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(TEST41); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;
    initCompoundField(&field);

    defineField(&field, "count", "the number of data blocks", &offset, SCALARUINT);

    strcpy(field.name, "blocks");
    field.atomictype = UDA_TYPE_UNKNOWN;
    strcpy(field.type, "TEST40");
    strcpy(field.desc, "Array of Block Data");

    field.pointer = 0;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr; // Needed when rank >= 1

    field.size = field.count * sizeof(TEST40);
    field.offset = newoffset(offset, field.type);
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    offset = field.offset + field.size; // Next Offset
    addCompoundField(&usertype, field); // Single Structure element

    addUserDefinedType(userdefinedtypelist, usertype);

    // Create Data

    TEST41* data = (TEST41*)malloc(sizeof(TEST41));
    TEST40* blocks = (TEST40*)malloc(request_block->putDataBlockList.blockCount * sizeof(TEST40));

    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(TEST41), "TEST41");
    addMalloc(plugin_interface->logmalloclist, (void*)blocks, request_block->putDataBlockList.blockCount,
              sizeof(TEST40), "TEST40");

    data->count = request_block->putDataBlockList.blockCount;

    for (int i = 0; i < request_block->putDataBlockList.blockCount; i++) {
        blocks[i].dataCount = request_block->putDataBlockList.putDataBlock[i].count;
        blocks[i].data = (void*)request_block->putDataBlockList.putDataBlock[i].data;

        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "data type : %d\n", request_block->putDataBlockList.putDataBlock[0].data_type);
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "data count: %d\n", request_block->putDataBlockList.putDataBlock[0].count);

        // Data blocks already allocated and will be freed by a separate process so use addNonMalloc instead of
        // addMalloc

        switch (request_block->putDataBlockList.putDataBlock[0].data_type) {
            case UDA_TYPE_INT:
                addNonMalloc(blocks[i].data, blocks[i].dataCount, sizeof(int), "int");
                break;
            case UDA_TYPE_FLOAT:
                addNonMalloc(blocks[i].data, blocks[i].dataCount, sizeof(float), "float");
                float* f = (float*)blocks[i].data;
                break;
            case UDA_TYPE_DOUBLE:
                addNonMalloc(blocks[i].data, blocks[i].dataCount, sizeof(double), "double");
                break;
        }
    }

    // Pass Data back

    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;

    strcpy(data_block->data_desc, "Test of receiving passed data blocks #40");
    strcpy(data_block->data_label, "Data type TEST41 with array of TEST40");
    strcpy(data_block->data_units, "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "TEST41", 0);

    return 0;
}
#endif // PUTDATAENABLED

// One of three layouts that have the same structure name: samename(layout=0|1|2)
static int do_samename(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    int layout = 0;
    FIND_INT_VALUE(plugin_interface->request_data->nameValueList, layout);
    if (layout < 0 || layout > 2) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "samename: the layout is 0, 1 or 2");
    }

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype);
    strcpy(usertype.name, "SAMENAME");
    strcpy(usertype.source, "Same name");
    usertype.idamclass = UDA_TYPE_COMPOUND;

    // The value of each field is its position in this list, from 1
    static const std::vector<std::pair<const char*, int>> layouts[] = {
        {{"a", SCALARINT}, {"b", SCALARINT}},
        {{"b", SCALARDOUBLE}, {"c", SCALARINT}, {"a", SCALARINT}},
        {{"c", SCALARFLOAT}, {"a", SCALARFLOAT}, {"d", SCALARDOUBLE}, {"b", SCALARINT}, {"e", SCALARINT}},
    };
    char* data = (char*)calloc(1, 64);
    int offset = 0;
    int value = 0;
    for (const auto& item : layouts[layout]) {
        COMPOUNDFIELD field;
        initCompoundField(&field);
        defineField(&field, item.first, "a value", &offset, item.second);
        addCompoundField(&usertype, field);
        ++value;
        if (item.second == SCALARINT) {
            *(int*)&data[field.offset] = value;
        } else if (item.second == SCALARFLOAT) {
            *(float*)&data[field.offset] = (float)value;
        } else {
            *(double*)&data[field.offset] = value;
        }
    }
    usertype.size = offset;
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, usertype.size, usertype.name);
    addUserDefinedType(plugin_interface->userdefinedtypelist, usertype);

    DATA_BLOCK* data_block = plugin_interface->data_block;
    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = data;
    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(plugin_interface->userdefinedtypelist, "SAMENAME", 0);
    return 0;
}

//======================================================================================
// Passing parameters into plugins using placeholders and substitution
// Shot number passed via request_block->exp_number
// Placeholder values passed via request_block->tpass

static int do_test50(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    REQUEST_DATA* request = plugin_interface->request_data;

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "TESTPLUGIN test50\n");
    UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
    udaPrintRequestData(&diag, *request);

    // Return an array of strings with all passed parameters and substitutions

    std::string work = "test50 passed parameters and substitutions\n";
    work += fmt::format("Shot number: {}\n", request->exp_number);
    work += fmt::format("Pass number: {}\n", request->pass);
    work += fmt::format("substitution parameters: {}\n", request->tpass);
    work += fmt::format("Number of name-value pairs: {}\n", request->nameValueList.pairCount);
    for (int i = 0; i < request->nameValueList.pairCount; i++) {
        work += fmt::format("name: {}, value: {}\n", request->nameValueList.nameValue[i].name,
                            request->nameValueList.nameValue[i].value);
    }

    UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "test50: %s\n", work.c_str());

    initDataBlock(data_block);

    data_block->rank = 0;
    data_block->data_n = work.size();
    data_block->data_type = UDA_TYPE_STRING;
    strcpy(data_block->data_desc, "testplugins:test50 = passing placeholders and substitution values to plugins");

    data_block->data = strdup(work.c_str());

    strcpy(data_block->data_label, "");
    strcpy(data_block->data_units, "");

    return 0;
}

//======================================================================================
// Returning ENUM data: Values with labels
//
// Unless the ENUM structures are defined when the ENUM data are accessed, the integer type cannot be pre-specified.
// A void pointer type is used as the placeholder in the structure
// When the type is known the structure definition can be created with the correct type
// otherwise, an unsigned long long array can be returned as this will provide for all integer types. The application
// will have to deal with the type conversion.

typedef struct EnumMember60 {
    char name[MAXELEMENTNAME]; // The Enumeration member name
    long long value;           // The value of the member
} ENUMMEMBER60;

typedef struct EnumList60 {
    char name[MAXELEMENTNAME]; // The Enumeration name
    int type;                  // The original integer base type
    int count;                 // The number of members of this enumeration class
    ENUMMEMBER60* enummember;  // Array of enum members
    void* arraydata;           // Generalised data pointer for all integer type arrays
    int arraydata_rank;
    int arraydata_count;
    int* arraydata_shape;
} ENUMLIST60;

static int do_test60(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    auto enumlist = (ENUMLIST60*)malloc(sizeof(ENUMLIST60));
    strcpy(enumlist->name, "TEST60 ENUM of type unsigned short");
    enumlist->type = UDA_TYPE_UNSIGNED_SHORT;
    enumlist->count = 3;
    enumlist->enummember = (ENUMMEMBER60*)malloc(enumlist->count * sizeof(ENUMMEMBER60));
    strcpy(enumlist->enummember[0].name, "ENUM Value 1");
    strcpy(enumlist->enummember[1].name, "ENUM Value 2");
    strcpy(enumlist->enummember[2].name, "ENUM Value 3");
    enumlist->enummember[0].value = (long long)1;
    enumlist->enummember[1].value = (long long)2;
    enumlist->enummember[2].value = (long long)3;
    addMalloc(plugin_interface->logmalloclist, (void*)enumlist, 1, sizeof(ENUMLIST60), "ENUMLIST60");
    addMalloc(plugin_interface->logmalloclist, (void*)enumlist->enummember, enumlist->count, sizeof(ENUMMEMBER60),
              "ENUMMEMBER60");

    int count = 10;
    auto data = (unsigned short*)malloc(count * sizeof(unsigned short));
    data[0] = 3;
    data[1] = 2;
    data[2] = 1;
    data[3] = 2;
    data[4] = 3;
    data[5] = 2;
    data[6] = 1;
    data[7] = 2;
    data[8] = 3;
    data[9] = 2;
    enumlist->arraydata = (void*)data;
    enumlist->arraydata_rank = 1;
    enumlist->arraydata_count = count;
    enumlist->arraydata_shape = (int*)malloc(sizeof(int));
    enumlist->arraydata_shape[0] = count;

    addMalloc(plugin_interface->logmalloclist, (void*)enumlist->arraydata, count, sizeof(unsigned short),
              "unsigned short");

    count = 1;
    int rank = 1;
    int shape[] = {1}; // Shape of the shape array!
    addMalloc2(plugin_interface->logmalloclist, (void*)enumlist->arraydata_shape, count, sizeof(int), "int", rank,
               shape);

    USERDEFINEDTYPE usertype;
    int offset;
    COMPOUNDFIELD field;
    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;

    initUserDefinedType(&usertype); // New structure definition
    strcpy(usertype.name, "ENUMMEMBER60");
    strcpy(usertype.source, "Test #60 ENUMMEMBER structure");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(ENUMMEMBER60); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;

    initCompoundField(&field);
    strcpy(field.name, "name");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING"); // convert atomic type to a string label
    strcpy(field.desc, "The ENUM label");
    field.pointer = 0;
    field.count = MAXELEMENTNAME;
    field.rank = 1;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = field.count;
    field.size = field.count * sizeof(char);
    field.offset = offsetof(ENUMMEMBER60, name);
    offset = field.offset + field.size;
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "value", "The ENUM value", &offset, SCALARLONG64);
    addCompoundField(&usertype, field);

    addUserDefinedType(userdefinedtypelist, usertype);

    initUserDefinedType(&usertype); // New structure definition
    strcpy(usertype.name, "ENUMLIST60");
    strcpy(usertype.source, "Test #60 ENUMLIST structure");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(ENUMLIST60); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;

    initCompoundField(&field);
    strcpy(field.name, "name");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING"); // convert atomic type to a string label
    strcpy(field.desc, "The ENUM name");
    field.pointer = 0;
    field.count = MAXELEMENTNAME;
    field.rank = 1;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = field.count;
    field.size = field.count * sizeof(char);
    field.offset = offsetof(ENUMLIST60, name);
    offset = field.offset + field.size;
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "type", "The ENUM base integer atomic type", &offset, SCALARINT);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "count", "The number of ENUM values", &offset, SCALARINT);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    strcpy(field.name, "enummember");
    field.atomictype = UDA_TYPE_UNKNOWN;
    strcpy(field.type, "ENUMMEMBER60");
    strcpy(field.desc, "The ENUM list members: labels and value");
    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;
    field.size = sizeof(ENUMMEMBER60*);
    field.offset = offsetof(ENUMLIST60, enummember); // Different to newoffset
    offset = field.offset + field.size;
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    switch (enumlist->type) {
        case (UDA_TYPE_UNSIGNED_SHORT): {
            defineField(&field, "arraydata", "The array of values defined by the ENUM", &offset, ARRAYUSHORT);
            break;
        }
        case (UDA_TYPE_SHORT): {
            defineField(&field, "arraydata", "The array of values defined by the ENUM", &offset, ARRAYSHORT);
            break;
        }
        case (UDA_TYPE_UNSIGNED_INT): {
            defineField(&field, "arraydata", "The array of values defined by the ENUM", &offset, ARRAYUINT);
            break;
        }
        case (UDA_TYPE_INT): {
            defineField(&field, "arraydata", "The array of values defined by the ENUM", &offset, ARRAYINT);
            break;
        }
        case (UDA_TYPE_UNSIGNED_LONG64): {
            defineField(&field, "arraydata", "The array of values defined by the ENUM", &offset, ARRAYULONG64);
            break;
        }
        case (UDA_TYPE_LONG64): {
            defineField(&field, "arraydata", "The array of values defined by the ENUM", &offset, ARRAYLONG64);
            break;
        }
    }
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "arraydata_rank", "The rank of arraydata", &offset, SCALARINT);
    addCompoundField(&usertype, field);
    initCompoundField(&field);
    defineField(&field, "arraydata_count", "The count of arraydata", &offset, SCALARINT);
    addCompoundField(&usertype, field);
    initCompoundField(&field);
    defineField(&field, "arraydata_shape", "The shape of arraydata", &offset, ARRAYINT);
    addCompoundField(&usertype, field);

    addUserDefinedType(userdefinedtypelist, usertype);

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data_type = UDA_TYPE_COMPOUND;
    strcpy(data_block->data_desc, "testplugins:test60 = ENUM Values");

    data_block->data = (char*)enumlist;

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "ENUMLIST60", 0);

    return 0;
}

static int do_test61(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    auto enumlist = (ENUMLIST60*)malloc(sizeof(ENUMLIST60));
    strcpy(enumlist->name, "TEST61 ENUM of type unsigned long long");
    enumlist->type = UDA_TYPE_UNSIGNED_SHORT;
    enumlist->count = 3;
    enumlist->enummember = (ENUMMEMBER60*)malloc(enumlist->count * sizeof(ENUMMEMBER60));
    strcpy(enumlist->enummember[0].name, "ENUM Value 1");
    strcpy(enumlist->enummember[1].name, "ENUM Value 2");
    strcpy(enumlist->enummember[2].name, "ENUM Value 3");
    enumlist->enummember[0].value = (long long)1;
    enumlist->enummember[1].value = (long long)2;
    enumlist->enummember[2].value = (long long)3;
    addMalloc(plugin_interface->logmalloclist, (void*)enumlist, 1, sizeof(ENUMLIST60), "ENUMLIST60");
    addMalloc(plugin_interface->logmalloclist, (void*)enumlist->enummember, enumlist->count, sizeof(ENUMMEMBER60),
              "ENUMMEMBER60");

    int count = 10;
    auto data = (unsigned long long*)malloc(count * sizeof(unsigned long long));
    data[0] = 3;
    data[1] = 2;
    data[2] = 1;
    data[3] = 2;
    data[4] = 3;
    data[5] = 2;
    data[6] = 1;
    data[7] = 2;
    data[8] = 3;
    data[9] = 2;
    enumlist->arraydata = (void*)data;
    enumlist->arraydata_rank = 1;
    enumlist->arraydata_count = count;
    enumlist->arraydata_shape = (int*)malloc(sizeof(int));
    enumlist->arraydata_shape[0] = count;

    addMalloc(plugin_interface->logmalloclist, (void*)enumlist->arraydata, count, sizeof(unsigned long long),
              "unsigned long long");

    count = 1;
    int rank = 1;
    int shape[] = {1}; // Shape of the shape array!
    addMalloc2(plugin_interface->logmalloclist, (void*)enumlist->arraydata_shape, count, sizeof(int), "int", rank,
               shape);

    USERDEFINEDTYPE usertype;
    int offset;
    COMPOUNDFIELD field;
    USERDEFINEDTYPELIST* userdefinedtypelist = plugin_interface->userdefinedtypelist;

    initUserDefinedType(&usertype); // New structure definition
    strcpy(usertype.name, "ENUMMEMBER60");
    strcpy(usertype.source, "Test #61 ENUMMEMBER structure");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(ENUMMEMBER60); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;

    initCompoundField(&field);
    strcpy(field.name, "name");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING"); // convert atomic type to a string label
    strcpy(field.desc, "The ENUM label");
    field.pointer = 0;
    field.count = MAXELEMENTNAME;
    field.rank = 1;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = field.count;
    field.size = field.count * sizeof(char);
    field.offset = offsetof(ENUMMEMBER60, name);
    offset = field.offset + field.size;
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "value", "The ENUM value", &offset, SCALARLONG64);
    addCompoundField(&usertype, field);

    addUserDefinedType(userdefinedtypelist, usertype);

    initUserDefinedType(&usertype); // New structure definition
    strcpy(usertype.name, "ENUMLIST60");
    strcpy(usertype.source, "Test #61 ENUMLIST structure");
    usertype.ref_id = 0;
    usertype.imagecount = 0; // No Structure Image data
    usertype.image = nullptr;
    usertype.size = sizeof(ENUMLIST60); // Structure size
    usertype.idamclass = UDA_TYPE_COMPOUND;

    offset = 0;

    initCompoundField(&field);
    strcpy(field.name, "name");
    field.atomictype = UDA_TYPE_STRING;
    strcpy(field.type, "STRING"); // convert atomic type to a string label
    strcpy(field.desc, "The ENUM name");
    field.pointer = 0;
    field.count = MAXELEMENTNAME;
    field.rank = 1;
    field.shape = (int*)malloc(field.rank * sizeof(int)); // Needed when rank >= 1
    field.shape[0] = field.count;
    field.size = field.count * sizeof(char);
    field.offset = offsetof(ENUMLIST60, name);
    offset = field.offset + field.size;
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "type", "The ENUM base integer atomic type", &offset, SCALARINT);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "count", "The number of ENUM values", &offset, SCALARINT);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    strcpy(field.name, "enummember");
    field.atomictype = UDA_TYPE_UNKNOWN;
    strcpy(field.type, "ENUMMEMBER60");
    strcpy(field.desc, "The ENUM list members: labels and value");
    field.pointer = 1;
    field.count = 1;
    field.rank = 0;
    field.shape = nullptr;
    field.size = sizeof(ENUMMEMBER60*);
    field.offset = offsetof(ENUMLIST60, enummember); // Different to newoffset
    offset = field.offset + field.size;
    field.offpad = padding(offset, field.type);
    field.alignment = getalignmentof(field.type);
    addCompoundField(&usertype, field);

    initCompoundField(&field);
    defineField(&field, "arraydata", "Data with this enumerated type", &offset,
                ARRAYULONG64); // Data need to be converted to this type
    addCompoundField(&usertype, field);
    initCompoundField(&field);
    defineField(&field, "arraydata_rank", "The rank of arraydata", &offset, SCALARINT);
    addCompoundField(&usertype, field);
    initCompoundField(&field);
    defineField(&field, "arraydata_count", "The count of arraydata", &offset, SCALARINT);
    addCompoundField(&usertype, field);
    initCompoundField(&field);
    defineField(&field, "arraydata_shape", "The shape of arraydata", &offset, ARRAYINT);
    addCompoundField(&usertype, field);

    addUserDefinedType(userdefinedtypelist, usertype);

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data_type = UDA_TYPE_COMPOUND;
    strcpy(data_block->data_desc, "testplugins:test61 = ENUM Values");

    data_block->data = (char*)enumlist;

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(userdefinedtypelist, "ENUMLIST60", 0);

    return 0;
}

static int do_test62(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    auto* enumlist = (ENUMLIST*)malloc(sizeof(ENUMLIST));
    strcpy(enumlist->name, "TEST62 ENUM of type unsigned long long");
    enumlist->type = UDA_TYPE_UNSIGNED_SHORT;
    enumlist->count = 3;
    enumlist->enummember = (ENUMMEMBER*)malloc(enumlist->count * sizeof(ENUMMEMBER));
    strcpy(enumlist->enummember[0].name, "ENUM Value 1");
    strcpy(enumlist->enummember[1].name, "ENUM Value 2");
    strcpy(enumlist->enummember[2].name, "ENUM Value 3");
    enumlist->enummember[0].value = (long long)1;
    enumlist->enummember[1].value = (long long)2;
    enumlist->enummember[2].value = (long long)3;
    addMalloc(plugin_interface->logmalloclist, (void*)enumlist, 1, sizeof(ENUMLIST), "ENUMLIST");
    addMalloc(plugin_interface->logmalloclist, (void*)enumlist->enummember, enumlist->count, sizeof(ENUMMEMBER),
              "ENUMMEMBER");

    int count = 10;
    auto data = (unsigned long long*)malloc(count * sizeof(unsigned long long));
    data[0] = 3;
    data[1] = 2;
    data[2] = 1;
    data[3] = 2;
    data[4] = 3;
    data[5] = 2;
    data[6] = 1;
    data[7] = 2;
    data[8] = 3;
    data[9] = 2;
    enumlist->enumarray = data;
    enumlist->enumarray_rank = 1;
    enumlist->enumarray_count = count;
    enumlist->enumarray_shape = (int*)malloc(sizeof(int));
    enumlist->enumarray_shape[0] = count;

    addMalloc(plugin_interface->logmalloclist, (void*)enumlist->enumarray, count, sizeof(unsigned long long),
              "unsigned long long");

    // count = 1;
    // int rank = 1;
    // int shape[] = {1};        // Shape of the shape array!
    addMalloc(plugin_interface->logmalloclist, (void*)enumlist->enumarray_shape, 1, sizeof(int), "int");

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data_type = UDA_TYPE_COMPOUND;
    strcpy(data_block->data_desc, "testplugins:test62 = ENUM Values");

    data_block->data = (char*)enumlist;

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(plugin_interface->userdefinedtypelist, "ENUMLIST", 0);

    /*
    int id = findUserDefinedTypeId(userdefinedtypelist, "ENUMLIST");
    changeUserDefinedTypeElementProperty(userdefinedtypelist, id, "data", "name", (void *)"arraydata");
    int value = UDA_TYPE_UNSIGNED_LONG64;
    changeUserDefinedTypeElementProperty(userdefinedtypelist, id, "arraydata", "atomictype", (void *)&value);
    changeUserDefinedTypeElementProperty(userdefinedtypelist, id, "arraydata", "type", (void *)"unsigned long long");
    */
    return 0;
}

//======================================================================================
// Test direct calling of plugins from this plugin
// A plugin only has a single instance on a server. For multiple instances, multiple servers are needed.
// Plugins can maintain state so recursive calls (on the same server) must respect this.
// If the housekeeping action is requested, this must be also applied to all plugins called.
// A list must be maintained to register these plugin calls to manage housekeeping.
// Calls to plugins must also respect access policy and user authentication policy
static int do_plugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    REQUEST_DATA* request = plugin_interface->request_data;

    int err = 0;

    IDAM_PLUGIN_INTERFACE next_plugin_interface;
    REQUEST_DATA next_request = {0};

    const PLUGINLIST* pluginList = plugin_interface->pluginList;

    if (pluginList == nullptr) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "No plugins available for this data request");
    }

    // Test specifics

    const char* signal = nullptr;
    const char* source = nullptr;

    UDA_PLUGIN_FIND_REQUIRED_VALUE(plugin_interface, request->nameValueList, signal, String);
    UDA_PLUGIN_FIND_REQUIRED_VALUE(plugin_interface, request->nameValueList, source, String);

    if (signal != nullptr || source != nullptr) { // Identify the plugin to test

        next_plugin_interface = *plugin_interface;    // New plugin interface
        next_plugin_interface.error_stack.nerrors = 0;  // Only the child's own errors are merged back below

        next_plugin_interface.request_data = &next_request;
        strcpy(next_request.api_delim, request->api_delim);

        strcpy(next_request.signal, signal);
        strcpy(next_request.source, source);

        UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
        udaMakeRequestData(&diag, &next_request, *pluginList, plugin_interface->environment);

        for (int i = 0; i < pluginList->count; i++) {
            if (next_request.request == pluginList->plugin[i].request) {
                // With lazy loading (UDA_PLUGIN_LAZY_LOAD) the plugin may not be loaded yet: load it, as the server does
                // before it calls a plugin. The list never moves, so the entry stays valid.
                if (udaEnsurePluginLoaded(&const_cast<PLUGINLIST*>(pluginList)->plugin[i], &diag) != 0) {
                    err = 999;
                    break;
                }
                // Never offer the child a newer interface than it is registered for, or than this plugin was given
                unsigned short version =
                    udaNegotiatePluginInterfaceVersion(&pluginList->plugin[i], plugin_interface->interfaceVersion);
                if (pluginList->plugin[i].idamPlugin != nullptr && version != 0) {
                    next_plugin_interface.interfaceVersion = version;
                    err = udaDispatchPlugin(plugin_interface, &pluginList->plugin[i], &next_plugin_interface); // Call the data reader
                    udaAppendErrorStack(&plugin_interface->error_stack, &next_plugin_interface.error_stack);
                } else {
                    err = 999;
                    UDA_PLUGIN_ADD_ERROR(plugin_interface, err, "No Data Access plugin available for this data request");
                }
                break;
            }
        }

        freeNameValueList(&next_request.nameValueList);
    }

    return err;
}

//======================================================================================
// Test error condition passing...

// Errors are recorded directly on the plugin interface's error stack, which the server collects after the call.
// No library-global error state is involved, so each error is reported exactly once.
static int do_errortest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    int err = 0;
    int test = 0;

    REQUEST_DATA* request = plugin_interface->request_data;

    UDA_PLUGIN_FIND_REQUIRED_VALUE(plugin_interface, request->nameValueList, test, Int);

    switch (test) {
        case 1:
            testError1(plugin_interface);
            return err;
        case 2:
            testError2(plugin_interface);
            return err;
        case 3: {
            const char* p = "crash!"; // force a server crash! (write to read-only memory)
            *const_cast<char*>(p) = '*';

            p = nullptr;
            free(const_cast<void*>(reinterpret_cast<const void*>(p)));

            int* p2 = nullptr;
            *p2 = 1;
        }
    }

    UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, 9990 + test, "Test of Error State Management");
}

// The number of blocks that were put with this request, then the values of each (just 0 for a get). A block holds integers
// or a structure of type PUTECHO
static int do_putechotest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const PUTDATA_BLOCK_LIST& list = plugin_interface->request_data->putDataBlockList;
    std::vector<int> values = {static_cast<int>(list.blockCount)};
    for (unsigned int i = 0; i < list.blockCount; ++i) {
        const PUTDATA_BLOCK& block = list.putDataBlock[i];
        if (block.data_type == UDA_TYPE_COMPOUND && block.data != nullptr) {
            struct PutEcho
            {
                int b;
                unsigned char a;
                int c;
            };
            auto tree = (NTREE*)((const DATA_BLOCK*)block.data)->data;
            if (tree == nullptr || tree->branches != 1 || tree->children[0]->data == nullptr ||
                !STR_EQUALS(tree->children[0]->userdefinedtype->name, "PUTECHO") ||
                tree->children[0]->userdefinedtype->size != sizeof(PutEcho)) {
                UDA_PLUGIN_RAISE_ERROR(plugin_interface, "putechotest: the structure put must be a PUTECHO");
            }
            auto echo = (const PutEcho*)tree->children[0]->data;
            values.insert(values.end(), {echo->b, echo->a, echo->c});
            continue;
        }
        if (block.data_type != UDA_TYPE_INT) {
            UDA_PLUGIN_RAISE_ERROR(plugin_interface, "putechotest: the data put must be integers or a structure");
        }
        auto data = reinterpret_cast<const int*>(block.data);
        values.insert(values.end(), data, data + block.count);
    }

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);
    auto p = (int*)malloc(values.size() * sizeof(int));
    if (p == nullptr) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "putechotest: unable to allocate the reply");
    }
    memcpy(p, values.data(), values.size() * sizeof(int));
    data_block->data = (char*)p;
    data_block->data_n = static_cast<int>(values.size());
    data_block->data_type = UDA_TYPE_INT;
    return 0;
}

static int do_scalartest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    initDataBlock(data_block);

    auto p = (int*)malloc(sizeof(int));
    *p = 10;
    data_block->data = (char*)p;
    data_block->data_n = 1;
    data_block->data_type = UDA_TYPE_INT;

    return 0;
}

// A structure whose strings, and elements of whose string arrays, are null pointers
static int do_nullstrings(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    struct NULLSTRINGS {
        int before;
        char* none;
        char* text;
        char** list;
        char** no_list;
        char* fixed[2];
        int after;
    };

    USERDEFINEDTYPE usertype;
    initUserDefinedType(&usertype);
    strcpy(usertype.name, "NULLSTRINGS");
    strcpy(usertype.source, "Null strings");
    usertype.size = sizeof(NULLSTRINGS);
    usertype.idamclass = UDA_TYPE_COMPOUND;

    auto add = [&usertype](const char* name, const char* type, UDA_TYPE atomictype, int pointer, int count, size_t size,
                           size_t offset) {
        COMPOUNDFIELD field;
        initCompoundField(&field);
        strcpy(field.name, name);
        strcpy(field.type, type);
        field.atomictype = atomictype;
        field.pointer = pointer;
        field.count = count;
        if (count > 1) {
            field.rank = 1;
            field.shape = (int*)malloc(sizeof(int));
            field.shape[0] = count;
        }
        field.size = (int)size;
        field.offset = (int)offset;
        field.alignment = getalignmentof(field.type);
        addCompoundField(&usertype, field);
    };
    add("before", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(NULLSTRINGS, before));
    add("none", "STRING", UDA_TYPE_STRING, 1, 1, sizeof(char*), offsetof(NULLSTRINGS, none));
    add("text", "STRING", UDA_TYPE_STRING, 1, 1, sizeof(char*), offsetof(NULLSTRINGS, text));
    add("list", "STRING *", UDA_TYPE_STRING, 1, 1, sizeof(char**), offsetof(NULLSTRINGS, list));
    add("no_list", "STRING *", UDA_TYPE_STRING, 1, 1, sizeof(char**), offsetof(NULLSTRINGS, no_list));
    add("fixed", "STRING *", UDA_TYPE_STRING, 0, 2, 2 * sizeof(char*), offsetof(NULLSTRINGS, fixed));
    add("after", "int", UDA_TYPE_INT, 0, 1, sizeof(int), offsetof(NULLSTRINGS, after));
    addUserDefinedType(plugin_interface->userdefinedtypelist, usertype);

    auto text = [plugin_interface](const char* value, const char* type) {
        char* copy = strdup(value);
        addMalloc(plugin_interface->logmalloclist, (void*)copy, (int)strlen(value) + 1, sizeof(char), type);
        return copy;
    };
    auto data = (NULLSTRINGS*)calloc(1, sizeof(NULLSTRINGS));
    addMalloc(plugin_interface->logmalloclist, (void*)data, 1, sizeof(NULLSTRINGS), "NULLSTRINGS");
    data->before = 1;
    data->text = strdup("text");
    addMalloc(plugin_interface->logmalloclist, (void*)data->text, 1, sizeof("text"), "STRING"); // one string of this size
    data->list = (char**)calloc(3, sizeof(char*));
    addMalloc(plugin_interface->logmalloclist, (void*)data->list, 3, sizeof(char*), "STRING *");
    data->list[0] = text("first", "char");
    data->list[2] = text("third", "char");
    data->fixed[1] = text("second", "STRING");
    data->after = 2;

    DATA_BLOCK* data_block = plugin_interface->data_block;
    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = (char*)data;
    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = (void*)findUserDefinedType(plugin_interface->userdefinedtypelist, "NULLSTRINGS", 0);
    return 0;
}

// Block for `seconds` (default 1) before returning the scalar 10: a long-running
// request for the cancellation tests. With `subprocess`, block in a child process
// instead, reading its output through popen() as some data plugins run dump tools.
static int do_sleeptest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    REQUEST_DATA* request = plugin_interface->request_data;

    int seconds = 1;
    FIND_INT_VALUE(request->nameValueList, seconds);
#ifndef _WIN32
    if (findValue(&request->nameValueList, "subprocess")) {
        const std::string command = fmt::format("sleep {}", seconds);
        FILE* child = popen(command.c_str(), "r");
        if (child == nullptr) {
            UDA_PLUGIN_RAISE_ERROR(plugin_interface, "sleeptest: popen failed");
        }
        char buffer[64];
        while (fread(buffer, 1, sizeof(buffer), child) > 0) {
        }
        pclose(child);
        return do_scalartest(plugin_interface);
    }
#endif
    std::this_thread::sleep_for(std::chrono::seconds(seconds));

    return do_scalartest(plugin_interface);
}

#ifndef _WIN32
// The thread of workerstart(): a thread of the plugin's own, which does not block SIGURG
static pthread_t g_worker_thread;
static bool g_worker_started = false;
#endif

// readtest(): a thread of the plugin blocks in read() on a pipe, is sent SIGURG (the session-abort signal), and the pipe
// is then written: the read must complete (SA_RESTART), not fail with EINTR. Returns the scalar 10 if it did.
static int do_readtest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
#ifndef _WIN32
    int fds[2];
    if (pipe(fds) != 0) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "readtest: pipe failed");
    }
    ssize_t got = -2;
    int read_errno = 0;
    std::thread reader([&] {
        // A thread started during a put inherits the server's block on SIGURG; one started earlier (workerstart) does not
        sigset_t urg;
        sigemptyset(&urg);
        sigaddset(&urg, SIGURG);
        pthread_sigmask(SIG_UNBLOCK, &urg, nullptr);
        char c;
        got = read(fds[0], &c, 1);
        read_errno = errno;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // let it block in read()
    pthread_kill(reader.native_handle(), SIGURG);
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // let the signal be handled
    const char byte = 'x';
    ssize_t written = write(fds[1], &byte, 1);
    reader.join();
    close(fds[0]);
    close(fds[1]);
    if (written != 1 || got != 1) {
        const std::string message = fmt::format("readtest: read returned {} (errno {}) after SIGURG", got, read_errno);
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, message.c_str());
    }
#endif
    return do_scalartest(plugin_interface);
}

// workerstart(): start a thread of the plugin's own, once, that stays for the life of the server process. For the
// session-abort tests: a later puttest(..., killworker=1) signals it.
static int do_workerstart(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
#ifndef _WIN32
    if (!g_worker_started) {
        std::thread worker([] {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        });
        g_worker_thread = worker.native_handle();
        worker.detach();
        g_worker_started = true;
    }
#endif
    return do_scalartest(plugin_interface);
}

#ifndef _WIN32
// Open <path> for writing for puttest, only if it is a file directly in the directory named by the server's UDA_PUT_DIR:
// the plugin would otherwise let any client truncate any file the server user can write. The directory part of the path,
// resolved with realpath (so ".." and symlinked directories lead nowhere), must be that directory itself; the name is
// opened relative to the directory opened once (O_DIRECTORY | O_NOFOLLOW) without O_TRUNC (and O_NONBLOCK, so that a FIFO
// without a reader fails with ENXIO instead of blocking), and refused unless it is a
// regular file with a single link (a hard link could be a file elsewhere); only then is it truncated.
// Returns nullptr with a reason.
static FILE* puttest_open(const std::string& path, const char** reason)
{
    const char* put_dir = std::getenv("UDA_PUT_DIR");
    if (put_dir == nullptr || *put_dir == '\0') {
        *reason = "puttest is disabled: UDA_PUT_DIR is not set on the server";
        return nullptr;
    }
    char root[PATH_MAX];
    if (realpath(put_dir, root) == nullptr) {
        *reason = "puttest: UDA_PUT_DIR is not a directory that can be resolved";
        return nullptr;
    }
    const auto slash = path.rfind('/');
    const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    const std::string parent = slash == std::string::npos ? "." : (slash == 0 ? "/" : path.substr(0, slash));
    if (name.empty() || name == "." || name == ".." || name.find('/') != std::string::npos) {
        *reason = "puttest: the path does not name a file";
        return nullptr;
    }
    char resolved[PATH_MAX];
    if (realpath(parent.c_str(), resolved) == nullptr || std::string(resolved) != std::string(root)) {
        *reason = "puttest: the path is not directly in UDA_PUT_DIR";
        return nullptr;
    }
    const int root_fd = open(root, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (root_fd < 0) {
        *reason = "puttest: unable to open UDA_PUT_DIR";
        return nullptr;
    }
    const int fd = openat(root_fd, name.c_str(), O_WRONLY | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0644);
    close(root_fd);
    if (fd < 0) {
        *reason = "puttest: unable to open the output file";
        return nullptr;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_nlink > 1 || ftruncate(fd, 0) != 0) {
        close(fd);
        *reason = "puttest: the output file is not a plain file with a single link";
        return nullptr;
    }
    FILE* file = fdopen(fd, "w");
    if (file == nullptr) {
        close(fd);
        *reason = "puttest: unable to open the output file";
    }
    return file;
}
#endif

// puttest(path=<file>, seconds=N): a put that takes N seconds to write <file> in two halves,
// and records its process id in <file>.pid first, for the session-abort tests (an abort that
// arrives during the put must leave <file> complete). With killworker, the thread started by
// workerstart() is sent SIGURG between the halves: the server's abort must still wait for the put.
static int do_puttest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    REQUEST_DATA* request = plugin_interface->request_data;

    const char* path = nullptr;
    int seconds = 1;
    UDA_PLUGIN_FIND_REQUIRED_VALUE(plugin_interface, request->nameValueList, path, String);
    FIND_INT_VALUE(request->nameValueList, seconds);

    FILE* file = nullptr;
#ifdef _WIN32
    UDA_PLUGIN_RAISE_ERROR(plugin_interface, "puttest is not available on Windows");
#else
    const char* reason = nullptr;
    file = puttest_open(path, &reason);
    if (file == nullptr) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, reason != nullptr ? reason : "puttest: unable to open the output file");
    }
    if (FILE* pid_file = puttest_open(std::string(path) + ".pid", &reason)) {
        fprintf(pid_file, "%d\n", static_cast<int>(getpid()));
        fclose(pid_file);
    }
#endif
    fputs("first half\n", file);
    fflush(file);
#ifndef _WIN32
    if (findValue(&request->nameValueList, "killworker")) {
        if (!g_worker_started) {
            fclose(file);
            UDA_PLUGIN_RAISE_ERROR(plugin_interface, "puttest: killworker needs workerstart() first");
        }
        pthread_kill(g_worker_thread, SIGURG);
    }
#endif
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    fputs("second half\n", file);
    fclose(file);

    return do_scalartest(plugin_interface);
}

// putecho(): returns the first data block of a put as the server received it, with its type and shape
static int do_putecho(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const PUTDATA_BLOCK_LIST& blocks = plugin_interface->request_data->putDataBlockList;
    if (blocks.blockCount < 1 || blocks.putDataBlock[0].data == nullptr) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "putecho: no data were put");
    }
    const PUTDATA_BLOCK& block = blocks.putDataBlock[0];
    const auto type = static_cast<UDA_TYPE>(block.data_type);

    // The dimensions of a reply are numbered from the fastest varying one
    std::vector<int> shape;
    for (int i = static_cast<int>(block.rank) - 1; i >= 0; --i) {
        shape.push_back(block.shape[i]);
    }
    return setReturnData(plugin_interface->data_block, (void*)block.data, block.count * getSizeOf(type), type,
                         static_cast<int>(shape.size()), shape.data(), "the data that were put");
}

// dimerrortest(): a float array whose dimension is doubles with short errors
static int do_dimerrortest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    constexpr int N = 4;
    float data[N] = {};
    const int shape[] = {N};
    int err = setReturnData(data_block, data, sizeof(data), UDA_TYPE_FLOAT, 1, shape, nullptr);
    if (err != 0) {
        return err;
    }

    auto values = (double*)malloc(N * sizeof(double));
    auto errors = (short*)malloc(N * sizeof(short));
    for (int i = 0; i < N; ++i) {
        values[i] = i * i + 0.5;
        errors[i] = static_cast<short>(i + 1);
    }
    DIMS* dim = &data_block->dims[0];
    dim->data_type = UDA_TYPE_DOUBLE;
    dim->compressed = 0;
    dim->dim = (char*)values;
    dim->error_type = UDA_TYPE_SHORT;
    dim->errhi = (char*)errors;
    return 0;
}

int do_array1dtest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    initDataBlock(data_block);

    constexpr int N = 100;
    auto p = (double*)malloc(N * sizeof(double));
    for (int i = 0; i < N; ++i) {
        p[i] = i;
    }
    data_block->data = (char*)p;
    data_block->data_n = 100;
    data_block->data_type = UDA_TYPE_DOUBLE;
    data_block->rank = 1;
    data_block->dims = (DIMS*)malloc(sizeof(DIMS));

    initDimBlock(data_block->dims);
    data_block->dims[0].dim_n = 100;
    data_block->dims[0].data_type = UDA_TYPE_INT;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].dim0 = 0;
    data_block->dims[0].diff = 1;

    return 0;
}

// Values with different upper and lower errors, each identifying its position: data i, upper errors 100 + i and
// lower errors 200 + i (rank 1: ten values, rank 2: four by three). The dimensions have no errors of their own.
int do_asymerrtest(IDAM_PLUGIN_INTERFACE* plugin_interface, int rank)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    initDataBlock(data_block);

    // rank 1: 10 values; rank 2: 4 x 3 values, the first dimension the fast one
    const int lengths[2] = { rank == 1 ? 10 : 4, 3 };
    const int N = rank == 1 ? 10 : 12;
    auto data = (double*)malloc(N * sizeof(double));
    auto errhi = (double*)malloc(N * sizeof(double));
    auto errlo = (double*)malloc(N * sizeof(double));
    for (int i = 0; i < N; ++i) {
        data[i] = i;
        errhi[i] = 100 + i;
        errlo[i] = 200 + i;
    }
    data_block->data = (char*)data;
    data_block->data_n = N;
    data_block->data_type = UDA_TYPE_DOUBLE;
    data_block->error_type = UDA_TYPE_DOUBLE;
    data_block->errasymmetry = 1;
    data_block->errhi = (char*)errhi;
    data_block->errlo = (char*)errlo;
    data_block->rank = rank;
    data_block->dims = (DIMS*)malloc(rank * sizeof(DIMS));

    for (int d = 0; d < rank; ++d) {
        initDimBlock(&data_block->dims[d]);
        data_block->dims[d].dim_n = lengths[d];
        data_block->dims[d].data_type = UDA_TYPE_INT;
        data_block->dims[d].compressed = 1;
        data_block->dims[d].dim0 = 0;
        data_block->dims[d].diff = 1;
    }

    return 0;
}

// A constant dimension of the given type (negative where the type is signed), uncompressed
template <typename T>
static void fill_constant_dim(DIMS* dim, int n, int type, T value)
{
    auto values = (T*)malloc(n * sizeof(T));
    for (int i = 0; i < n; ++i) {
        values[i] = value;
    }
    dim->data_type = type;
    dim->dim = (char*)values;
}

static bool constant_dim(DIMS* dim, int n, const char* kind)
{
    if (STR_IEQUALS(kind, "const_short"))         { fill_constant_dim<short>(dim, n, UDA_TYPE_SHORT, -7); }
    else if (STR_IEQUALS(kind, "const_int"))      { fill_constant_dim<int>(dim, n, UDA_TYPE_INT, -7); }
    else if (STR_IEQUALS(kind, "const_long"))     { fill_constant_dim<long>(dim, n, UDA_TYPE_LONG, -7); }
    else if (STR_IEQUALS(kind, "const_long_pos")) { fill_constant_dim<long>(dim, n, UDA_TYPE_LONG, 7); }
    else if (STR_IEQUALS(kind, "const_long_zero")) { fill_constant_dim<long>(dim, n, UDA_TYPE_LONG, 0); }
    // beyond 32 bits: needs an 8-byte long, so it is only a meaningful case where long is 8 bytes
    else if (STR_IEQUALS(kind, "const_long_big")) { fill_constant_dim<long>(dim, n, UDA_TYPE_LONG, static_cast<long>(1LL << 33)); }
    else if (STR_IEQUALS(kind, "const_long_neg_big")) { fill_constant_dim<long>(dim, n, UDA_TYPE_LONG, static_cast<long>(-(1LL << 33))); }
    else if (STR_IEQUALS(kind, "const_ulong_big")) { fill_constant_dim<unsigned long>(dim, n, UDA_TYPE_UNSIGNED_LONG, static_cast<unsigned long>(1ULL << 33)); }
    else if (STR_IEQUALS(kind, "const_long64"))   { fill_constant_dim<int64_t>(dim, n, UDA_TYPE_LONG64, -7); }
    else if (STR_IEQUALS(kind, "const_ushort"))   { fill_constant_dim<unsigned short>(dim, n, UDA_TYPE_UNSIGNED_SHORT, 7); }
    else if (STR_IEQUALS(kind, "const_uint"))     { fill_constant_dim<unsigned int>(dim, n, UDA_TYPE_UNSIGNED_INT, 7); }
    else if (STR_IEQUALS(kind, "const_ulong"))    { fill_constant_dim<unsigned long>(dim, n, UDA_TYPE_UNSIGNED_LONG, 7); }
    else if (STR_IEQUALS(kind, "const_ulong64"))  { fill_constant_dim<uint64_t>(dim, n, UDA_TYPE_UNSIGNED_LONG64, 7); }
    else if (STR_IEQUALS(kind, "const_char"))     { fill_constant_dim<signed char>(dim, n, UDA_TYPE_CHAR, -7); }
    else if (STR_IEQUALS(kind, "const_uchar"))    { fill_constant_dim<unsigned char>(dim, n, UDA_TYPE_UNSIGNED_CHAR, 7); }
    else if (STR_IEQUALS(kind, "const_float"))    { fill_constant_dim<float>(dim, n, UDA_TYPE_FLOAT, -2.5f); }
    else if (STR_IEQUALS(kind, "const_double"))   { fill_constant_dim<double>(dim, n, UDA_TYPE_DOUBLE, -2.5); }
    else { return false; }
    return true;
}

// A dimension of the native long types, uncompressed (a plugin may hand it over compressed or not): the values the
// client must receive are in test/compress_dims/server_integration.py
int do_widedimtest(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* kind)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    initDataBlock(data_block);

    constexpr int N = 6;
    auto data = (int*)malloc(N * sizeof(int));
    for (int i = 0; i < N; ++i) {
        data[i] = i;
    }
    data_block->data = (char*)data;
    data_block->data_n = N;
    data_block->data_type = UDA_TYPE_INT;
    data_block->rank = 1;
    data_block->dims = (DIMS*)malloc(sizeof(DIMS));
    initDimBlock(&data_block->dims[0]);
    DIMS* dim = &data_block->dims[0];
    dim->dim_n = N;
    dim->compressed = 0;

    if (strncasecmp(kind, "const_", 6) == 0) {
        if (!constant_dim(dim, N, kind)) {
            UDA_PLUGIN_RAISE_ERROR(plugin_interface, "unknown constant dimension kind");
        }
    } else if (STR_IEQUALS(kind, "ulong")) {
        auto values = (unsigned long*)malloc(N * sizeof(unsigned long));
        for (int i = 0; i < N; ++i) {
            values[i] = static_cast<unsigned long>(4294967296ULL + 1024ULL * i);   // 2^32 and up
        }
        dim->data_type = UDA_TYPE_UNSIGNED_LONG;
        dim->dim = (char*)values;
    } else {
        auto values = (long*)malloc(N * sizeof(long));
        for (int i = 0; i < N; ++i) {
            if (STR_IEQUALS(kind, "long_small")) {
                values[i] = -5 + 3L * i;                                    // negative and within 32 bits
            } else if (STR_IEQUALS(kind, "long_irregular")) {
                values[i] = static_cast<long>(i % 2 == 0 ? (1LL << 40) + i : -(1LL << 33) - i);
            } else {
                values[i] = static_cast<long>(1764633600000000000LL + 1024LL * i);              // nanosecond epoch time: above 2^53
            }
        }
        dim->data_type = UDA_TYPE_LONG;
        dim->dim = (char*)values;
    }
    return 0;
}

// Data with a compressed dimension whose model is inconsistent: the server must report it as an error for this
// request (UNCOMPRESS_INVALID_MODEL or UNCOMPRESS_UNKNOWN_METHOD), never send it
static int do_baddimtest(IDAM_PLUGIN_INTERFACE* plugin_interface, int method)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;

    initDataBlock(data_block);

    constexpr int N = 10;
    auto p = (double*)malloc(N * sizeof(double));
    for (int i = 0; i < N; ++i) {
        p[i] = i;
    }
    data_block->data = (char*)p;
    data_block->data_n = N;
    data_block->data_type = UDA_TYPE_DOUBLE;
    data_block->rank = 1;
    data_block->order = 0; // the time dimension, so that get_timedble reaches this dimension too
    data_block->dims = (DIMS*)malloc(sizeof(DIMS));

    initDimBlock(data_block->dims);
    data_block->dims[0].dim_n = N;
    data_block->dims[0].data_type = UDA_TYPE_INT;
    data_block->dims[0].compressed = 1;
    data_block->dims[0].method = method;
    data_block->dims[0].udoms = 1;

    return 0;
}

// A read that fails after setting the rank and before allocating the dimensions (as readHDF5Att does): the server must
// report the plugin's own error, not dereference the missing dimensions
static int do_nulldimstest(IDAM_PLUGIN_INTERFACE* plugin_interface, unsigned int rank)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);
    data_block->rank = rank;
    UDA_PLUGIN_RAISE_ERROR(plugin_interface, "simulated read failure after the rank was set");
}

// An error model for the signal and for its dimension, with the maximum number of parameters or, as `kind` says, one more
// for the signal, for the dimension, or for a signal without data. "nomodel_" and "badmodel_" before signal or dimension
// also give that one no model, as a plugin that leaves the count unset does, or a number that is not a model.
static int do_errormodeltest(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* kind)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);
    data_block->error_model = ERROR_MODEL_DEFAULT;
    data_block->error_param_n = MAXERRPARAMS;
    if (STR_IEQUALS(kind, "empty")) {
        data_block->error_param_n = MAXERRPARAMS + 1;
        return 0;
    }

    constexpr int N = 3;
    auto data = (int*)malloc(N * sizeof(int));
    auto coordinates = (int*)malloc(N * sizeof(int));
    for (int i = 0; i < N; ++i) {
        data[i] = 10 * (i + 1);
        coordinates[i] = i * i;
    }
    data_block->data = (char*)data;
    data_block->data_n = N;
    data_block->data_type = UDA_TYPE_INT;
    data_block->rank = 1;
    data_block->dims = (DIMS*)malloc(sizeof(DIMS));

    DIMS* dim = data_block->dims;
    initDimBlock(dim);
    dim->dim = (char*)coordinates;
    dim->dim_n = N;
    dim->data_type = UDA_TYPE_INT;
    dim->error_model = ERROR_MODEL_DEFAULT;
    dim->error_param_n = MAXERRPARAMS;
    for (int i = 0; i < MAXERRPARAMS; ++i) {
        data_block->errparams[i] = (float)(i + 1);
        dim->errparams[i] = (float)(100 + i);
    }

    int model = ERROR_MODEL_DEFAULT;
    int count = MAXERRPARAMS + 1;
    if (strncasecmp(kind, "nomodel_", strlen("nomodel_")) == 0) {
        kind += strlen("nomodel_");
        model = ERROR_MODEL_UNKNOWN;
        count = 1000000;
    } else if (strncasecmp(kind, "badmodel_", strlen("badmodel_")) == 0) {
        kind += strlen("badmodel_");
        model = ERROR_MODEL_UNDEFINED;
    }
    if (STR_IEQUALS(kind, "signal")) {
        data_block->error_model = model;
        data_block->error_param_n = count;
    } else if (STR_IEQUALS(kind, "dimension")) {
        dim->error_model = model;
        dim->error_param_n = count;
    }
    return 0;
}

// A faulty plugin: three doubles 0, 1, 2 with a dimension "time" of the same, of which one array is missing: data, values
// or dims (or none, for comparison), or with short only two data values. With offs1, offs2, offs3 or ints3 it is one of a compressed dimension of that method
static int do_missingarraytest(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* missing)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);
    auto array = [=](const char* name) -> char* {
        if (STR_IEQUALS(name, missing)) {
            return nullptr;
        }
        auto values = (double*)malloc(3 * sizeof(double));
        for (int i = 0; i < 3; ++i) {
            values[i] = i;
        }
        return (char*)values;
    };
    data_block->data_type = UDA_TYPE_DOUBLE;
    data_block->data_n = STR_IEQUALS(missing, "short") ? 2 : 3;
    data_block->data = array("data");
    data_block->rank = 1;
    data_block->order = 0;
    if (!STR_IEQUALS(missing, "dims")) {
        data_block->dims = (DIMS*)malloc(sizeof(DIMS));
        initDimBlock(data_block->dims);
        strcpy(data_block->dims[0].dim_label, "time");
        data_block->dims[0].data_type = UDA_TYPE_DOUBLE;
        data_block->dims[0].dim_n = 3;
        const bool compressed = strncasecmp(missing, "offs", 4) == 0 || strncasecmp(missing, "ints", 4) == 0;
        if (compressed) {
            const int method = missing[4] - '0';
            data_block->dims[0].compressed = 1;
            data_block->dims[0].method = method;
            data_block->dims[0].udoms = 3;
            data_block->dims[0].sams = method == 1 ? (int*)calloc(3, sizeof(int)) : nullptr;
            data_block->dims[0].offs = strncasecmp(missing, "offs", 4) == 0 ? nullptr : array("offs");
            data_block->dims[0].ints = strncasecmp(missing, "ints", 4) == 0 ? nullptr : array("ints");
        } else {
            data_block->dims[0].dim = array("values");
        }
    }
    return 0;
}

int do_emptytest(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);
    return 0;
}

// The length of the bearer token the plugin can read from the client block, 0 if it finds none: a server without
// authentication must not hand the client's token to plugins
int do_authtoken(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const AUTHENTICATION_BLOCK& auth = plugin_interface->client_block->authenticationBlock;

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    auto p = (int*)malloc(sizeof(int));
    *p = (auth.payload != nullptr) ? (int)auth.payload_length : 0;
    data_block->data = (char*)p;
    data_block->data_n = 1;
    data_block->data_type = UDA_TYPE_INT;

    return 0;
}

int do_call_plugin_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return callPlugin(plugin_interface->pluginList, "TESTPLUGIN::array1dtest()", plugin_interface);
}

int do_call_plugin_test_index(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return callPlugin(plugin_interface->pluginList, "TESTPLUGIN::array1dtest()[25]", plugin_interface);
}

int do_call_plugin_test_slice(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return callPlugin(plugin_interface->pluginList, "TESTPLUGIN::array1dtest()[10:20]", plugin_interface);
}

int do_call_plugin_test_stride(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return callPlugin(plugin_interface->pluginList, "TESTPLUGIN::array1dtest()[::2]", plugin_interface);
}

// Fails without recording any error: the server must still report the failure with this code
int do_silent_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return 9876;
}

// Records an error whose code is 0 and returns success: the server must still report the request as failed
int do_zero_code_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    udaPluginAddError(plugin_interface, UDA_CODE_ERROR_TYPE, __func__, 0, "Error recorded with code 0");
    return 0;
}

// The same with structured data, which the server must then not send
int do_zero_code_structure_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const int err = do_test4(plugin_interface);
    return err != 0 ? err : do_zero_code_error_test(plugin_interface);
}

// Fails with a detailed error record
int do_detailed_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    UDA_PLUGIN_RAISE_ERROR_CODE(plugin_interface, 9877, "Detailed error from the child plugin");
}

// The child's detailed error must arrive exactly once, before the parent's context
int do_call_plugin_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    CALL_PLUGIN(plugin_interface, "%s", "TESTPLUGIN::detailed_error_test()");
    return 0;
}

// A silent child failure must still carry its code
int do_call_plugin_silent_error_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return udaCallPlugin(plugin_interface, "TESTPLUGIN::silent_error_test()");
}

// Calls into a plugin that uses the deprecated API (LEGACYTEST), by each of the two ways of calling a plugin
int do_call_legacy_raise(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return udaCallPlugin(plugin_interface, "LEGACYTEST::raise()");
}

int do_call_legacy_log(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return callPlugin(plugin_interface->pluginList, "LEGACYTEST::log()", plugin_interface);
}

// A child failure must be returned rather than replaced by the result of subsetting
int do_call_plugin_error_subset_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    return callPlugin(plugin_interface->pluginList, "TESTPLUGIN::detailed_error_test()[0:5]", plugin_interface);
}

#ifdef CAPNP_ENABLED
using CapnpTreeBuilder = std::unique_ptr<TreeBuilder, decltype(&uda_capnp_free_tree_builder)>;

int do_capnp_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    CapnpTreeBuilder tree{uda_capnp_new_tree(), uda_capnp_free_tree_builder};
    auto root = uda_capnp_get_root(tree.get());
    uda_capnp_set_node_name(root, "root");
    uda_capnp_add_children(root, 3);

    auto child = uda_capnp_get_child(tree.get(), root, 0);
    uda_capnp_set_node_name(child, "double_array");

    std::vector<double> vec(30);
    for (int i = 0; i < 30; ++i) {
        vec[i] = i / 10.0;
    }
    uda_capnp_add_array_f64(child, vec.data(), vec.size());

    child = uda_capnp_get_child(tree.get(), root, 1);
    uda_capnp_set_node_name(child, "i32_array");

    std::vector<int32_t> ivec(100);
    for (int i = 0; i < 100; ++i) {
        ivec[i] = i;
    }
    uda_capnp_add_array_i32(child, ivec.data(), ivec.size());

    child = uda_capnp_get_child(tree.get(), root, 2);
    uda_capnp_set_node_name(child, "i64_scalar");

    uda_capnp_add_i64(child, 999);

    auto buffer = uda_capnp_serialise(tree.get());

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->data_n = static_cast<int>(buffer.size);
    data_block->data = buffer.data;
    data_block->dims = nullptr;
    data_block->data_type = UDA_TYPE_CAPNP;

    return 0;
}

int do_capnp_complex_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    CapnpTreeBuilder tree{uda_capnp_new_tree(), uda_capnp_free_tree_builder};
    auto root = uda_capnp_get_root(tree.get());
    uda_capnp_set_node_name(root, "root");
    uda_capnp_add_children(root, 3);

    auto child = uda_capnp_get_child(tree.get(), root, 0);
    uda_capnp_set_node_name(child, "complex_array");

    std::vector<COMPLEX> complex_vec(30);
    for (float i = 0; i < 30; ++i) {
        complex_vec[i] = COMPLEX{i / 10.0f, i - 10.0f};
    }
    uda_capnp_add_array_complex(child, complex_vec.data(), complex_vec.size());

    child = uda_capnp_get_child(tree.get(), root, 1);
    uda_capnp_set_node_name(child, "dcomplex_array");

    std::vector<DCOMPLEX> dcomplex_vec(100);
    for (double i = 0; i < 100; ++i) {
        dcomplex_vec[i] = DCOMPLEX{i / 3, i / 5};
    }
    uda_capnp_add_array_dcomplex(child, dcomplex_vec.data(), dcomplex_vec.size());

    child = uda_capnp_get_child(tree.get(), root, 2);
    uda_capnp_set_node_name(child, "complex_scalar");

    uda_capnp_add_complex(child, COMPLEX{5, 3});

    auto buffer = uda_capnp_serialise(tree.get());

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->data_n = static_cast<int>(buffer.size);
    data_block->data = buffer.data;
    data_block->dims = nullptr;
    data_block->data_type = UDA_TYPE_CAPNP;

    return 0;
}

int do_nested_capnp_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    CapnpTreeBuilder tree{uda_capnp_new_tree(), uda_capnp_free_tree_builder};
    auto root = uda_capnp_get_root(tree.get());
    uda_capnp_set_node_name(root, "a");
    uda_capnp_add_children(root, 2);

    auto child_b = uda_capnp_get_child(tree.get(), root, 0);
    uda_capnp_set_node_name(child_b, "b");

    uda_capnp_add_children(child_b, 4);

    auto child_c = uda_capnp_get_child(tree.get(), root, 1);
    uda_capnp_set_node_name(child_c, "c");

    std::vector<double> vec(30);
    for (int i = 0; i < 30; ++i) {
        vec[i] = i / 10.0;
    }
    uda_capnp_add_array_f64(child_c, vec.data(), vec.size());

    auto child_d = uda_capnp_get_child(tree.get(), child_b, 0);
    uda_capnp_set_node_name(child_d, "d");

    auto child_e1 = uda_capnp_get_child(tree.get(), child_b, 1);
    uda_capnp_set_node_name(child_e1, "e");

    auto child_e2 = uda_capnp_get_child(tree.get(), child_b, 2);
    uda_capnp_set_node_name(child_e2, "e");

    auto child_e3 = uda_capnp_get_child(tree.get(), child_b, 3);
    uda_capnp_set_node_name(child_e3, "e");

    std::vector<int32_t> ivec(100);
    for (int i = 0; i < 100; ++i) {
        ivec[i] = i;
    }
    uda_capnp_add_array_i32(child_d, ivec.data(), ivec.size());

    uda_capnp_add_i64(child_e1, 100);
    uda_capnp_add_i64(child_e2, 200);
    uda_capnp_add_i64(child_e3, 300);

    auto buffer = uda_capnp_serialise(tree.get());

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->data_n = static_cast<int>(buffer.size);
    data_block->data = buffer.data;
    data_block->dims = nullptr;
    data_block->data_type = UDA_TYPE_CAPNP;

    return 0;
}

int do_long_capnp_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    CapnpTreeBuilder tree{uda_capnp_new_tree(), uda_capnp_free_tree_builder};
    auto root = uda_capnp_get_root(tree.get());
    uda_capnp_set_node_name(root, "root");

    constexpr int N = 1000;
    uda_capnp_add_children(root, N);

    for (int i = 0; i < N; ++i) {
        std::string name = "node/" + std::to_string(i);
        auto child = uda_capnp_get_child(tree.get(), root, i);
        uda_capnp_set_node_name(child, name.c_str());

        uda_capnp_add_children(child, 2);

        auto shape = uda_capnp_get_child(tree.get(), child, 0);
        uda_capnp_set_node_name(shape, "shape");
        std::vector<int> vals(0);
        uda_capnp_add_array_i32(shape, vals.data(), vals.size());

        auto data = uda_capnp_get_child(tree.get(), child, 1);
        uda_capnp_set_node_name(data, "data");
        uda_capnp_add_i32(data, i + 1);
    }

    auto buffer = uda_capnp_serialise(tree.get());

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->data_n = static_cast<int>(buffer.size);
    data_block->data = buffer.data;
    data_block->dims = nullptr;
    data_block->data_type = UDA_TYPE_CAPNP;

    return 0;
}

int do_large_capnp_test(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    CapnpTreeBuilder tree{uda_capnp_new_tree(), uda_capnp_free_tree_builder};
    auto root = uda_capnp_get_root(tree.get());
    uda_capnp_set_node_name(root, "root");
    uda_capnp_add_children(root, 1);

    auto child = uda_capnp_get_child(tree.get(), root, 0);
    uda_capnp_set_node_name(child, "double_array");

    constexpr size_t N = 134'217'728; // 1GB worth of doubles
    std::vector<double> vec(N);
    for (size_t i = 0; i < N; ++i) {
        vec[i] = i / 10.0;
    }
    uda_capnp_add_array_f64(child, vec.data(), vec.size());

    auto buffer = uda_capnp_serialise(tree.get());

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);

    data_block->data_n = static_cast<int>(buffer.size);
    data_block->data = buffer.data;
    data_block->dims = nullptr;
    data_block->data_type = UDA_TYPE_CAPNP;

    return 0;
}
#endif // CAPNP_ENABLED

#ifdef TESTUDT

// rendezvous == false is default
int createUDTSocket(int* usock, int port, int rendezvous)
{
    struct addrinfo hints;
    struct addrinfo* res;
    memset(&hints, 0, sizeof(struct addrinfo));
    hints.ai_flags = AI_PASSIVE;
    hints.ai_family = g_IP_Version;
    hints.ai_socktype = g_Socket_Type;

    char service[16];
    sprintf(service, "%d", port);

    if (0 != getaddrinfo(nullptr, service, &hints, &res)) {
        int err = 9991;
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:createUDTSocket", err, "Illegal port number or port is busy");
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:createUDTSocket", err, (char*)udt_getlasterror_desc());
        return -1;
    }

    *usock = udt_socket(res->ai_family, res->ai_socktype,
                        res->ai_protocol); // AF_INET, SOCK_STREAM, default protocol

    // since we will start a lot of connections, we set the buffer size to smaller value.

    // UDT buffer size limit (default 10MB)
    int snd_buf = 16000;
    int rcv_buf = 16000;
    udt_setsockopt(*usock, 0, UDT_UDT_SNDBUF, &snd_buf, sizeof(int));
    udt_setsockopt(*usock, 0, UDT_UDT_RCVBUF, &rcv_buf, sizeof(int));

    // UDP buffer size limit (default 1MB)
    snd_buf = 8192;
    rcv_buf = 8192;
    udt_setsockopt(*usock, 0, UDT_UDP_SNDBUF, &snd_buf, sizeof(int));
    udt_setsockopt(*usock, 0, UDT_UDP_RCVBUF, &rcv_buf, sizeof(int));

    // Maximum window size (packets) (default 25600) *** change with care!
    int fc = 16;
    udt_setsockopt(*usock, 0, UDT_UDT_FC, &fc, sizeof(int));

    // Reuse an existing address or create a new one (default true)
    bool reuse = 1;
    udt_setsockopt(*usock, 0, UDT_UDT_REUSEADDR, &reuse, sizeof(bool));

    // Rendezvous connection setup (default false)
    udt_setsockopt(*usock, 0, UDT_UDT_RENDEZVOUS, &rendezvous, sizeof(bool));

    // Bind socket to port
    int err;
    udt_bind(*usock, res->ai_addr, res->ai_addrlen);
    /*
       if((err= udt_bind(*usock, res->ai_addr, res->ai_addrlen)) != UDT_SUCCESS){
          fprintf(stderr, "UDT bind: [%s]\n",udt_getlasterror_desc());
          return -1;
       }
    */
    freeaddrinfo(res);
    return 0;
}

// rendezvous = false is default
// port = 0 is default
int createTCPSocket(SYSSOCKET* ssock, int port, bool rendezvous)
{
    struct addrinfo hints;
    struct addrinfo* res;
    memset(&hints, 0, sizeof(struct addrinfo));
    hints.ai_flags = AI_PASSIVE;
    hints.ai_family = g_IP_Version;
    hints.ai_socktype = g_Socket_Type;

    char service[16];
    sprintf(service, "%d", port);

    if (0 != getaddrinfo(nullptr, service, &hints, &res)) {
        int err = 999;
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:createTCPSocket", err, "Illegal port number or port is busy");
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:createTCPSocket", err, (char*)udt_getlasterror_desc());
        return -1;
    }

    *ssock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);

    if (bind(*ssock, res->ai_addr, res->ai_addrlen) != 0) {
        int err = 999;
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:createTCPSocket", err, "Socket Bind error");
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:createTCPSocket", err, (char*)udt_getlasterror_desc());
        return -1;
    }

    freeaddrinfo(res);
    return 0;
}

// connect conflicts with system function
int c_connect(UDTSOCKET* usock, int port)
{
    struct addrinfo hints, *peer;
    memset(&hints, 0, sizeof(struct addrinfo));
    hints.ai_flags = AI_PASSIVE;
    hints.ai_family = g_IP_Version;
    hints.ai_socktype = g_Socket_Type;

    char buffer[16];
    sprintf(buffer, "%d", port);

    if (0 != getaddrinfo(g_Localhost, buffer, &hints, &peer)) {
        int err = 999;
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:c_connect", err, "Socket Connect error");
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:c_connect", err, (char*)udt_getlasterror_desc());
        return -1;
    }

    udt_connect(*usock, peer->ai_addr, peer->ai_addrlen);

    freeaddrinfo(peer);
    return 0;
}

int tcp_connect(SYSSOCKET* ssock, int port)
{
    struct addrinfo hints, *peer;
    memset(&hints, 0, sizeof(struct addrinfo));
    hints.ai_flags = AI_PASSIVE;
    hints.ai_family = g_IP_Version;
    hints.ai_socktype = g_Socket_Type;

    char buffer[16];
    sprintf(buffer, "%d", port);

    if (0 != getaddrinfo(g_Localhost, buffer, &hints, &peer)) {
        int err = 999;
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:tcp_connect", err, "Socket Connect error");
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:tcp_connect", err, (char*)udt_getlasterror_desc());
        return -1;
    }

    connect(*ssock, peer->ai_addr, peer->ai_addrlen);

    freeaddrinfo(peer);
    return 0;
}

//======================================================================================
// Test UDT (UDP/IP) Communication: data transfer from server to client

// The IDAM server uses a regular TCP socket to instance the server via XINETD
// TCP has performance issues in high bandwidth high latency (RTT) networks
// UDP has better performance but data packets may get lost - it is not reliable
// UDT is an application level protocol, based on UDP, that is reliable and has the performance of UDP
// The IDAM server acts as a UDT client and the IDAM client acts as the UDT server!
static int do_testudt(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    // Start a mini server loop and create a separate communiation channel with the client bye-passing the TCP socket

    int client; // listening socket id
    int false = 0;
    int err = 0;

    // Create a UDT socket without specifying the port number

    if (createUDTSocket(&client, 0, false) < 0) {
        ;
        err = 9990;
        addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:udt", err, "Unable to create a UDT Socket");
        return err;
    }

    // Connect to the IDAM client on a specific port
    // Client and server sockets are connected

    c_connect(&client, g_Server_Port);

    // Create data to send

    int32_t buffer[g_TotalNum];
    int32_t sum = 0;
    for (int i = 0; i < g_TotalNum; ++i) {
        buffer[i] = i;
        sum += buffer[i];
    }

    // Send the data (*** NOT Architecture independent ***)

    struct timeval tm1, tm2;
    gettimeofday(&tm1, nullptr);

    time_t ticks = time(nullptr);
    char sendBuff[1025];
    snprintf(sendBuff, sizeof(sendBuff), "%.24s", ctime(&ticks));
    int tosend = strlen(sendBuff) + 1;
    int sent = udt_send(client, sendBuff, tosend, 0);

    tosend = g_TotalNum * sizeof(int32_t);
    while (tosend > 0) {
        int sent = udt_send(client, (char*)buffer + g_TotalNum * sizeof(int32_t) - tosend, tosend, 0);
        if (sent < 0) {
            err = 9990;
            addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:udt", err, "Unable to Send Data");
            addIdamError(UDA_CODE_ERROR_TYPE, "testplugin:udt", err, (char*)udt_getlasterror_desc());
            break;
        }
        tosend -= sent;
    }

    gettimeofday(&tm2, nullptr);
    int dsecs = (int)(tm2.tv_sec - tm1.tv_sec);
    int dmics = (int)(tm2.tv_usec - tm1.tv_usec);

    buffer[0] = dsecs;
    buffer[1] = dmics;
    tosend = 2 * sizeof(int32_t);
    sent = udt_send(client, (char*)buffer, tosend, 0);

    ticks = time(nullptr);
    snprintf(sendBuff, sizeof(sendBuff), "%.24s", ctime(&ticks));
    tosend = (int)strlen(sendBuff) + 1;
    sent = udt_send(client, sendBuff, tosend, 0);

    // Close the connection

    udt_close(client);

    // Return IDAM status

    initDataBlock(data_block);

    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data_type = UDA_TYPE_INT;

    int* status = (int*)malloc(sizeof(int));
    status[0] = 0;
    data_block->data = (char*)status;

    strcpy(data_block->data_desc, "testplugins:udt status");
    strcpy(data_block->data_label, "");
    strcpy(data_block->data_units, "");

    return err;
}

#endif // TESTUDT
