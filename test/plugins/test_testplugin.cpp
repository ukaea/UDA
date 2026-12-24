#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include <algorithm>
#include <cstdlib>

#include <c++/UDA.hpp>
#include <client/accAPI.h>
#include <client/udaGetAPI.h>
#include <clientserver/udaErrors.h>
#include <serialisation/capnp_serialisation.h>

namespace {
// A compressed dimension whose model is inconsistent (testplugin): the server cannot send it
const char* const BADDIM = "TESTPLUGIN::baddimtest()";            // UNCOMPRESS_INVALID_MODEL (44)
const char* const BADDIM_METHOD = "TESTPLUGIN::baddimmethodtest()"; // UNCOMPRESS_UNKNOWN_METHOD (45)

struct ResetDimProcessing {
    ~ResetDimProcessing()
    {
        uda::Client::setProperty(uda::PROP_DIMDBLE, false);
        uda::Client::setProperty(uda::PROP_TIMEDBLE, false);
        uda::Client::setProperty(uda::PROP_SCALAR, false);
    }
};
} // namespace

#ifndef FATCLIENT
// Batch requests with an error policy (needs the network client and a server of protocol version 11 or later)

namespace {

const char* const GOOD = "TESTPLUGIN::test0()";
const char* const BAD = "HELP::nosuch()";
// Fails with a bare error code and no message on the server's error stack
const char* const BARE = "TESTPLUGIN::unknown_batch_function()";

struct ResetMetadata {
    explicit ResetMetadata(bool on) { uda::Client::setProperty(uda::PROP_META, on); }
    ~ResetMetadata() { uda::Client::setProperty(uda::PROP_META, false); }
};

} // namespace

TEST_CASE( "Collected batch: successes and failures in input order, with each request's own metadata", "[plugins][TESTPLUGIN][batch]" )
{
#include "setup.inc"

    uda::Client client;
    ResetMetadata metadata(true);

    const std::vector<std::pair<std::string, std::string>> requests{
        {GOOD, "1001"}, {BAD, ""}, {"TESTPLUGIN::test12()", ""}, {GOOD, "1001"}, {GOOD, "1002"}, {"TESTPLUGIN::emptytest()", ""},
    };
    const auto expected_first = client.get(requests[0].first, requests[0].second).meta();
    const auto expected_third = client.get(requests[2].first, requests[2].second).meta();
    REQUIRE( expected_first.at("signal_name") != expected_third.at("signal_name") );

    const auto batch = client.get_batch(requests, uda::BatchErrorPolicy::Collect);
    REQUIRE( batch.size() == requests.size() );
    REQUIRE( batch[0].result != nullptr );
    CHECK( batch[0].result->meta() == expected_first );
    REQUIRE( batch[1].error );
    CHECK( batch[1].result == nullptr );
    CHECK( batch[1].error->index == 1 );
    CHECK( batch[1].error->signal == requests[1].first );
    CHECK( batch[1].error->source == requests[1].second );
    CHECK( batch[1].error->code != 0 );
    CHECK( !batch[1].error->message.empty() );
    REQUIRE( batch[2].result != nullptr );
    CHECK( batch[2].result->isTree() );
    CHECK( batch[2].result->meta() == expected_third );
    REQUIRE( batch[3].result != nullptr );
    CHECK( batch[3].result != batch[0].result );
    CHECK( batch[3].result->meta() == expected_first );
    REQUIRE( batch[4].result != nullptr );
    CHECK( batch[4].result->meta().at("exp_number") == "1002" );
    REQUIRE( batch[5].result != nullptr );
    CHECK( batch[5].result->size() == 0 );

    // Raise mode gives each result its own metadata too
    const auto strict = client.get_batch({requests[0], requests[2]}, uda::BatchErrorPolicy::Raise);
    REQUIRE( strict.size() == 2 );
    CHECK( strict[0].result->meta() == expected_first );
    CHECK( strict[1].result->meta() == expected_third );
}

TEST_CASE( "Batch without a policy keeps the original reply: the metadata of the last request for every result", "[plugins][TESTPLUGIN][batch]" )
{
#include "setup.inc"

    uda::Client client;
    ResetMetadata metadata(true);

    const auto first = client.get("TESTPLUGIN::test12()", "").meta();
    const auto last = client.get(GOOD, "").meta();
    REQUIRE( first.at("signal_name") != last.at("signal_name") );

    // The original layout sends one set of metadata, which the client gives to every result; the extended layout,
    // which only the policy overloads ask for, gives each its own. Both being right means the default asks for neither.
    const auto results = client.get_batch({"TESTPLUGIN::test12()", GOOD}, "");
    REQUIRE( results.handles().size() == 2 );
    for (int handle : results.handles()) {
        CHECK( results.at(handle).meta() == last );
    }

    const auto each = client.get_batch({"TESTPLUGIN::test12()", GOOD}, "", uda::BatchErrorPolicy::Raise);
    CHECK( each[0].result->meta() == first );
    CHECK( each[1].result->meta() == last );
}

TEST_CASE( "Collected batch: every request failing is a complete reply, and the policy is per call", "[plugins][TESTPLUGIN][batch]" )
{
#include "setup.inc"

    uda::Client client;
    const auto all_failed = client.get_batch({BAD, BAD}, "", uda::BatchErrorPolicy::Collect);
    REQUIRE( all_failed.size() == 2 );
    for (size_t i = 0; i < all_failed.size(); ++i) {
        REQUIRE( all_failed[i].error );
        CHECK( all_failed[i].error->index == i );
        CHECK( all_failed[i].result == nullptr );
    }

    // Collect left nothing behind: the next batch, with no policy, fails as a whole as it always has
    CHECK_THROWS_AS( client.get_batch({GOOD, BAD}, ""), uda::ServerException );
    CHECK( client.get_batch({GOOD, GOOD}, "").handles().size() == 2 );

    // A plugin that fails without saying why is still reported, as that request
    const auto bare = client.get_batch({GOOD, BARE, GOOD}, "", uda::BatchErrorPolicy::Collect);
    REQUIRE( bare.size() == 3 );
    CHECK( bare[0].result != nullptr );
    REQUIRE( bare[1].error );
    CHECK( !bare[1].error->message.empty() );
    CHECK( bare[2].result != nullptr );

    // A plugin that records an error with code 0 and returns success has still failed
    const auto zero = client.get_batch({GOOD, "TESTPLUGIN::zero_code_error_test()", GOOD}, "", uda::BatchErrorPolicy::Collect);
    REQUIRE( zero.size() == 3 );
    CHECK( zero[0].result != nullptr );
    CHECK( zero[1].result == nullptr );
    REQUIRE( zero[1].error );
    CHECK( zero[1].error->code != 0 );
    CHECK( zero[1].error->message.find("code 0") != std::string::npos );
    CHECK( zero[2].result != nullptr );

    // A request that cannot even be built fails that request only
    const auto mixed = client.get_batch({GOOD, std::string(11000, 'x'), GOOD}, "", uda::BatchErrorPolicy::Collect);
    REQUIRE( mixed.size() == 3 );
    REQUIRE( mixed[0].result != nullptr );
    REQUIRE( mixed[1].error );
    CHECK( mixed[1].error->index == 1 );
    REQUIRE( mixed[2].result != nullptr );
    CHECK( client.get(GOOD, "").errorCode() == 0 );
}

TEST_CASE( "Collected batch: a request whose dimension model is invalid fails alone", "[plugins][TESTPLUGIN][batch][dims]" )
{
#include "setup.inc"

    uda::Client client;
    const auto batch = client.get_batch({GOOD, BADDIM, "TESTPLUGIN::array1dtest()", BADDIM_METHOD, GOOD}, "",
                                        uda::BatchErrorPolicy::Collect);
    REQUIRE( batch.size() == 5 );
    CHECK( batch[0].result != nullptr );
    REQUIRE( batch[1].error );
    CHECK( batch[1].result == nullptr );
    CHECK( batch[1].error->index == 1 );
    CHECK( batch[1].error->code == 44 );
    CHECK( !batch[1].error->message.empty() );
    REQUIRE( batch[2].result != nullptr ); // a valid compressed dimension in the same reply is unaffected
    CHECK( batch[2].result->errorCode() == 0 );
    const auto dim = batch[2].result->dim(0, uda::Result::DataType::DATA);
    REQUIRE( dim.size() == 100 );
    CHECK( dim.at<int>(0) == 0 );
    CHECK( dim.at<int>(99) == 99 );
    REQUIRE( batch[3].error );
    CHECK( batch[3].error->code == 45 );
    REQUIRE( batch[4].result != nullptr );

    // Nothing was left on the connection's error state, and a request repeated (not served from the cache) fails again
    CHECK( client.get(GOOD, "").errorCode() == 0 );
    const auto again = client.get_batch({BADDIM, GOOD}, "", uda::BatchErrorPolicy::Collect);
    REQUIRE( again.size() == 2 );
    REQUIRE( again[0].error );
    CHECK( again[0].error->code == 44 );
    CHECK( again[1].result != nullptr );
}

TEST_CASE( "Collected batch: invalid dimension models around a valid request, with metadata", "[plugins][TESTPLUGIN][batch][dims]" )
{
#include "setup.inc"

    ResetMetadata meta( true );
    uda::Client client;
    const auto batch = client.get_batch({BADDIM, GOOD, BADDIM}, "", uda::BatchErrorPolicy::Collect);
    REQUIRE( batch.size() == 3 );
    REQUIRE( batch[0].error );
    REQUIRE( batch[1].result != nullptr );
    CHECK( !batch[1].result->meta().empty() );
    REQUIRE( batch[2].error );
    CHECK( batch[2].error->index == 2 );
}

TEST_CASE( "Collected batch: an invalid dimension model with server-side dimension casting", "[plugins][TESTPLUGIN][batch][dims]" )
{
#include "setup.inc"

    ResetDimProcessing reset;
    uda::Client client;
    for (auto property : {uda::PROP_DIMDBLE, uda::PROP_TIMEDBLE}) {
        uda::Client::setProperty(uda::PROP_DIMDBLE, false);
        uda::Client::setProperty(uda::PROP_TIMEDBLE, false);
        uda::Client::setProperty(property, true);

        const auto batch = client.get_batch({"TESTPLUGIN::array1dtest()", BADDIM, GOOD}, "", uda::BatchErrorPolicy::Collect);
        REQUIRE( batch.size() == 3 );
        REQUIRE( batch[0].result != nullptr );
        const auto dim = batch[0].result->dim(0, uda::Result::DataType::DATA);
        REQUIRE( dim.size() == 100 );
        const bool as_double = dim.type() == typeid(double); // the element type depends on the cast
        CHECK( (as_double ? dim.at<double>(0) : dim.at<int>(0)) == Approx(0.0) );
        CHECK( (as_double ? dim.at<double>(99) : dim.at<int>(99)) == Approx(99.0) );
        REQUIRE( batch[1].error );
        CHECK( batch[1].error->code == 44 );
        CHECK( batch[2].result != nullptr );
        CHECK( client.get(GOOD, "").errorCode() == 0 ); // and the connection is still usable
    }
}

TEST_CASE( "Strict batch and single requests with an invalid dimension model", "[plugins][TESTPLUGIN][batch][dims]" )
{
#include "setup.inc"

    uda::Client client;
    try {
        client.get_batch({GOOD, BADDIM, GOOD}, "", uda::BatchErrorPolicy::Raise);
        FAIL( "The strict batch should have thrown" );
    } catch (const uda::BatchServerException& error) {
        CHECK( error.error().index == 1 );
        CHECK( error.error().code == 44 );
    }
    CHECK_THROWS_AS( client.get_batch({GOOD, BADDIM}, ""), uda::UDAException ); // no policy: all or nothing
    CHECK_THROWS_AS( client.get(BADDIM, ""), uda::ServerException );          // unchanged for a single request
    CHECK( client.get(GOOD, "").errorCode() == 0 );
}

TEST_CASE( "Strict batch: the failed request is identified, as the exception type get() would throw, and the connection is usable",
           "[plugins][TESTPLUGIN][batch]" )
{
#include "setup.inc"

    uda::Client client;
    for (size_t index = 0; index < 3; ++index) {
        std::vector<std::string> signals(3, GOOD);
        signals[index] = BAD;
        SECTION( "failed request " + std::to_string(index) ) {
            try {
                client.get_batch(signals, "", uda::BatchErrorPolicy::Raise);
                FAIL("The strict batch should have thrown");
            } catch (const uda::BatchServerException& error) {
                CHECK( error.error().index == index );
                CHECK( error.error().signal == BAD );
                CHECK( error.error().code != 0 );
                // Still what a handler written before batch policies catches
                const uda::ServerException& as_server = error;
                CHECK( std::string(as_server.what()).size() > 0 );
            }
            // The strict error leaves the connection usable: no reconnect is needed for the next request
            CHECK( client.get(GOOD, "").errorCode() == 0 );
            CHECK( client.get_batch({GOOD, GOOD}, "", uda::BatchErrorPolicy::Collect).size() == 2 );
        }
    }
    // Without a policy the batch is as it always was, and fails as a whole
    CHECK_THROWS_AS( client.get_batch({GOOD, BAD, GOOD}, ""), uda::UDAException );
    CHECK( client.get(GOOD, "").errorCode() == 0 );
}
#endif

#ifndef FATCLIENT
// (The fat client is left out: its structured results do not complete in this test even without a batch, as "Run
// test12" shows, so a fat batch cannot pass here. The fat server gives each request its own types in the same
// way, see source/server/requestTypes.h.)
// A structured result holds a pointer to its type definition, and a plugin adds types to the server's list on each
// request, which can move the list. The reply is built once every request has run, so a structure returned early in a
// batch must still describe itself correctly afterwards (under ASan this was a heap-use-after-free on the server).
// Without ASan, a server that overwrites what it frees (MALLOC_PERTURB_, MallocScribble) makes the stale read visible.
TEST_CASE( "Batch: a structure returned before a later request adds types is still sent with its definition", "[plugins][TESTPLUGIN][batch]" )
{
#include "setup.inc"

    uda::Client client;

    const auto check_ping = [](const uda::Result& result) {
        REQUIRE( result.errorCode() == 0 );
        REQUIRE( result.isTree() );
        uda::TreeNode tree = result.tree();
        REQUIRE( tree.numChildren() == 1 );
        uda::TreeNode child = tree.child(0);
        REQUIRE( child.atomicCount() == 2 );
        CHECK( child.atomicNames()[0] == "seconds" );
        CHECK( child.atomicNames()[1] == "microseconds" );
    };
    const auto check_test12 = [](const uda::Result& result) {
        REQUIRE( result.errorCode() == 0 );
        REQUIRE( result.isTree() );
        uda::TreeNode tree = result.tree();
        REQUIRE( tree.numChildren() == 1 );
        uda::TreeNode child = tree.child(0);
        REQUIRE( child.atomicCount() == 1 );
        CHECK( child.atomicNames()[0] == "value" );
        CHECK( child.atomicTypes()[0] == "int" );
    };

    SECTION( "the original reply layout, two requests that each add a type" ) {
        const auto results = client.get_batch({"HELP::ping()", "HELP::ping()"}, "");
        REQUIRE( results.handles().size() == 2 );
        for (int handle : results.handles()) {
            check_ping(results.at(handle));
        }
    }

    SECTION( "the original reply layout, a structure then a request whose plugin adds types" ) {
        const auto results = client.get_batch({"TESTPLUGIN::test12()", "TESTPLUGIN::test0()"}, "");
        // The handles are handed out in request order (ascending, unless CLIENTFLAG_REUSELASTHANDLE is set, which
        // this test does not); the list does not promise to give them back in it
        auto handles = results.handles();
        REQUIRE( handles.size() == 2 );
        std::sort(handles.begin(), handles.end());
        check_test12(results.at(handles[0]));
    }

    SECTION( "the original reply layout, the same structure repeated" ) {
        const auto results = client.get_batch({"TESTPLUGIN::test12()", "TESTPLUGIN::test12()", "TESTPLUGIN::test12()"}, "");
        REQUIRE( results.handles().size() == 3 );
        for (int handle : results.handles()) {
            check_test12(results.at(handle));
        }
    }

    SECTION( "the batch reply layout, two requests that each add a type" ) {
        const auto results = client.get_batch({"HELP::ping()", "HELP::ping()"}, "", uda::BatchErrorPolicy::Raise);
        REQUIRE( results.size() == 2 );
        for (size_t i = 0; i < results.size(); ++i) {
            REQUIRE( results[i].result != nullptr );
            check_ping(*results[i].result);
        }
    }

    SECTION( "the batch reply layout, a structure then a request whose plugin adds types" ) {
        const auto results = client.get_batch({"TESTPLUGIN::test12()", "TESTPLUGIN::test0()"}, "", uda::BatchErrorPolicy::Collect);
        REQUIRE( results.size() == 2 );
        REQUIRE( results[0].result != nullptr );
        check_test12(*results[0].result);
        REQUIRE( results[1].result != nullptr );
        CHECK( results[1].result->errorCode() == 0 );
    }

    SECTION( "the batch reply layout, the same structure repeated" ) {
        const auto results = client.get_batch({"TESTPLUGIN::test12()", "TESTPLUGIN::test12()", "TESTPLUGIN::test12()"}, "",
                                              uda::BatchErrorPolicy::Raise);
        REQUIRE( results.size() == 3 );
        for (size_t i = 0; i < results.size(); ++i) {
            REQUIRE( results[i].result != nullptr );
            check_test12(*results[i].result);
        }
    }
}

// Plugins may give one structure name to different layouts. Each request of a batch is sent with its own
TEST_CASE( "Batch: structures with the same name and different layouts", "[plugins][TESTPLUGIN][batch]" )
{
#include "setup.inc"

    uda::Client client;

    const std::vector<std::vector<std::string>> fields = {{"a", "b"}, {"b", "c", "a"}, {"c", "a", "d", "b", "e"}};
    const auto check = [&](const uda::Result& result, int layout) {
        CAPTURE( layout );
        REQUIRE( result.errorCode() == 0 );
        REQUIRE( result.isTree() );
        uda::TreeNode node = result.tree().child(0);
        REQUIRE( node.atomicNames() == fields[layout] );
        for (size_t i = 0; i < fields[layout].size(); ++i) {
            CAPTURE( fields[layout][i] );
            const uda::Scalar value = node.atomicScalar(fields[layout][i]);
            const std::string type = node.atomicTypes()[i];
            const double number = type == "int" ? value.as<int>() : type == "float" ? value.as<float>() : value.as<double>();
            CHECK( number == static_cast<double>(i + 1) );
        }
    };

    for (const std::vector<int>& layouts : std::vector<std::vector<int>>{{0, 1}, {1, 0}, {0, 1, 2}, {2, 1, 0, 1, 2}}) {
        std::vector<std::string> signals;
        for (int layout : layouts) {
            signals.push_back("TESTPLUGIN::samename(layout=" + std::to_string(layout) + ")");
        }
        const auto results = client.get_batch(signals, "");
        auto handles = results.handles();
        REQUIRE( handles.size() == layouts.size() );
        std::sort(handles.begin(), handles.end());    // request order
        for (size_t i = 0; i < layouts.size(); ++i) {
            check(results.at(handles[i]), layouts[i]);
        }

        const auto raising = client.get_batch(signals, "", uda::BatchErrorPolicy::Raise);
        for (size_t i = 0; i < layouts.size(); ++i) {
            REQUIRE( raising[i].result != nullptr );
            check(*raising[i].result, layouts[i]);
        }

        signals.insert(signals.begin() + 1, "TESTPLUGIN::samename(layout=9)");    // a request that fails
        const auto collected = client.get_batch(signals, "", uda::BatchErrorPolicy::Collect);
        REQUIRE( collected.size() == signals.size() );
        CHECK( collected[1].result == nullptr );
        for (size_t i = 0; i < layouts.size(); ++i) {
            const auto& item = collected[i == 0 ? 0 : i + 1];
            REQUIRE( item.result != nullptr );
            check(*item.result, layouts[i]);
        }
    }
}
#endif

#ifdef FATCLIENT
// The fat client has no server to ask for the extended batch reply: the policy functions say so, and the original
// all-or-nothing batch still works.
TEST_CASE( "Fat client: batch error policies are unsupported, the original batch works", "[plugins][TESTPLUGIN][batch]" )
{
#include "setup.inc"

    const char* signals[] = {"TESTPLUGIN::test0()", "TESTPLUGIN::test0()"};
    const char* sources[] = {"", ""};
    for (auto policy : {UDA_BATCH_RAISE, UDA_BATCH_COLLECT}) {
        UDA_BATCH_ITEM items[2];
        UDA_BATCH_ERROR failure;
        CHECK( idamGetBatchAPIEx(signals, sources, 2, policy, items, &failure) == -UDA_BATCH_UNSUPPORTED );
        CHECK( std::abs(failure.code) == UDA_BATCH_UNSUPPORTED );
        CHECK( items[0].handle == -1 );
        CHECK( items[1].handle == -1 );
    }
    int handles[2] = {-1, -1};
    REQUIRE( idamGetBatchAPI(signals, sources, 2, handles) == 0 );
    udaFree(handles[0]);
    udaFree(handles[1]);
}
#endif

TEST_CASE( "Test help function", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::help()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(char*).name() );

    auto str = dynamic_cast<uda::String*>(data);

    REQUIRE( str != nullptr );

    std::string expected = "\nTestplugin: Functions Names and Test Descriptions/n/n"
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

    REQUIRE( str->str() == expected );
}

TEST_CASE( "Run test0 - pass string as char array", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test0()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(char).name() );

    auto array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    std::string str = array->as<char>().data();

    std::string expected = "Hello World!";

    REQUIRE( str == expected );
}

TEST_CASE( "Run test1 - pass string as string scalar", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test1()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(char*).name() );

    auto str = dynamic_cast<uda::String*>(data);

    REQUIRE( str != nullptr );

    std::string expected = "Hello World!";

    REQUIRE( str->str() == expected );
}

TEST_CASE( "Run test2 - pass string list as 2D char array", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test2()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(char).name() );

    auto array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    std::vector<uda::Dim> dims = array->dims();

    REQUIRE( dims.size() == 2 );

    REQUIRE( dims[0].size() == 16 );
    REQUIRE( dims[1].size() == 3 );

    std::vector<char> vec = array->as<char>();

    std::vector<std::string> strings;
    strings.emplace_back(std::string(vec.data() + 0 * dims[0].size(), strlen(vec.data() + 0 * dims[0].size())));
    strings.emplace_back(std::string(vec.data() + 1 * dims[0].size(), strlen(vec.data() + 1 * dims[0].size())));
    strings.emplace_back(std::string(vec.data() + 2 * dims[0].size(), strlen(vec.data() + 2 * dims[0].size())));

    std::vector<std::string> expected;
    expected.emplace_back("Hello World!");
    expected.emplace_back("Qwerty keyboard");
    expected.emplace_back("MAST Upgrade");

    REQUIRE( strings == expected );
}

TEST_CASE( "Run test3 - pass string list as array of strings", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test3()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( std::string(data->type().name()) == typeid(std::string).name() );

    auto array = dynamic_cast<uda::Array*>(data);

    REQUIRE(array != nullptr );

    std::vector<uda::Dim> dims = array->dims();

    REQUIRE( dims.size() == 1 );

    REQUIRE( dims[0].size() == 3 );

    std::vector<std::string> strings = array->as<std::string>();

    std::vector<std::string> expected;
    expected.emplace_back("Hello World!");
    expected.emplace_back("Qwerty keyboard");
    expected.emplace_back("MAST Upgrade");

    REQUIRE( strings == expected );
}

TEST_CASE( "Run test4 - pass struct containing char array", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test4()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    child.printUserDefinedTypeTable();
    child.printStructureNames();

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );

    uda::Scalar value = child.atomicScalar("value");

    REQUIRE( value.type().name() == typeid(char*).name() );

    std::string str(value.as<char*>());
    REQUIRE( str == "012345678901234567890" );

    uda::Array characters = child.atomicArray("value");    // the text by character
    REQUIRE( characters.type() == typeid(char) );
    REQUIRE( characters.size() == child.atomicShape()[0][0] );
    REQUIRE( characters.byte_length() == characters.size() );
    REQUIRE( std::string(characters.as<char>().data()) == "012345678901234567890" );
}

TEST_CASE( "Run test5 - pass struct containing array of strings", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test5()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "STRING" );
    REQUIRE( child.atomicRank()[0] == 2 );
    std::vector<size_t> shape;
    shape.push_back(56);
    shape.push_back(3);
    REQUIRE( child.atomicShape()[0] == shape );

    uda::Vector value = child.atomicVector("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(char*).name() );
    REQUIRE( value.size() == 3 );

    std::vector<char*> vec = value.as<char*>();

    REQUIRE( std::string(vec.at(0)) == "012345678901234567890" );
    REQUIRE( std::string(vec.at(1)) == "QWERTY KEYBOARD" );
    REQUIRE( std::string(vec.at(2)) == "MAST TOKAMAK" );

    uda::Array characters = child.atomicArray("value");
    REQUIRE( characters.type() == typeid(char) );
    REQUIRE( characters.size() == 56 * 3 );
    REQUIRE( std::string(&characters.as<char>()[2 * 56]) == "MAST TOKAMAK" );
}

TEST_CASE( "Run test6 - pass struct containing string", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test6()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    child.printUserDefinedTypeTable();
    child.printStructureNames();

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );

    uda::Scalar value = child.atomicScalar("value");

    REQUIRE( value.type().name() == typeid(char*).name() );

    std::string str(value.as<char*>());
    REQUIRE( str == "PI=3.1415927" );
}

TEST_CASE( "Run test7 - pass struct containing array of strings", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test7()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "STRING *" );
    REQUIRE( child.atomicRank()[0] == 1 );
    std::vector<size_t> shape;
    shape.push_back(3);
    REQUIRE( child.atomicShape()[0] == shape );

    uda::Vector value = child.atomicVector("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(char*).name() );
    REQUIRE( value.size() == 3 );

    std::vector<char*> vec = value.as<char*>();

    REQUIRE( std::string(vec.at(0)) == "012345678901234567890" );
    REQUIRE( std::string(vec.at(1)) == "QWERTY KEYBOARD" );
    REQUIRE( std::string(vec.at(2)) == "MAST TOKAMAK" );
}

TEST_CASE( "Run test8 - pass struct containing array of string pointers", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test8()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == true );
    REQUIRE( child.atomicTypes()[0] == "STRING *" );
    REQUIRE( child.atomicRank()[0] == 0 );

    uda::Vector value = child.atomicVector("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(char*).name() );
    REQUIRE( value.size() == 3 );

    std::vector<char*> vec = value.as<char*>();

    REQUIRE( std::string(vec.at(0)) == "012345678901234567890" );
    REQUIRE( std::string(vec.at(1)) == "QWERTY KEYBOARD" );
    REQUIRE( std::string(vec.at(2)) == "MAST TOKAMAK" );
}

TEST_CASE( "Run test9 - pass 4 structs containing multiple types of string arrays", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test9()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 4 );

    for (int i = 0; i < 4; ++i)
    {
        uda::TreeNode child = tree.child(i);

        REQUIRE( child.name() == "data" );
        REQUIRE( child.numChildren() == 0 );
        REQUIRE( child.atomicCount() == 5 );

        std::vector<std::string> expected_names;
        expected_names.emplace_back("v1");
        expected_names.emplace_back("v2");
        expected_names.emplace_back("v3");
        expected_names.emplace_back("v4");
        expected_names.emplace_back("v5");
        REQUIRE( child.atomicNames() == expected_names );

        std::vector<bool> expected_ptrs;
        expected_ptrs.push_back(false);
        expected_ptrs.push_back(false);
        expected_ptrs.push_back(true);
        expected_ptrs.push_back(false);
        expected_ptrs.push_back(true);
        REQUIRE( child.atomicPointers() == expected_ptrs );

        std::vector<std::string> expected_types;
        expected_types.emplace_back("STRING");
        expected_types.emplace_back("STRING");
        expected_types.emplace_back("STRING");
        expected_types.emplace_back("STRING *");
        expected_types.emplace_back("STRING *");
        REQUIRE( child.atomicTypes() == expected_types );

        std::vector<size_t> expected_ranks;
        expected_ranks.push_back(1);
        expected_ranks.push_back(2);
        expected_ranks.push_back(0);
        expected_ranks.push_back(1);
        expected_ranks.push_back(0);
        REQUIRE( child.atomicRank() == expected_ranks );

        // v1
        {
            uda::Scalar value = child.atomicScalar("v1");
            REQUIRE( !value.isNull() );

            REQUIRE( value.type().name() == typeid(char*).name() );
            REQUIRE( std::string(value.as<char*>()) == "123212321232123212321" );
        }

        // v2
        {
            uda::Vector value = child.atomicVector("v2");
            REQUIRE( !value.isNull() );

            REQUIRE( value.type().name() == typeid(char*).name() );
            REQUIRE( value.size() == 3 );

            std::vector<char*> vec = value.as<char*>();

            REQUIRE( std::string(vec.at(0)) == "012345678901234567890" );
            REQUIRE( std::string(vec.at(1)) == "QWERTY KEYBOARD" );
            REQUIRE( std::string(vec.at(2)) == "MAST TOKAMAK" );
        }

        // v3
        {
            uda::Scalar value = child.atomicScalar("v3");
            REQUIRE( !value.isNull() );

            REQUIRE( value.type().name() == typeid(char*).name() );
            REQUIRE( std::string(value.as<char*>()) == "PI=3.1415927" );
        }

        // v4
        {
            uda::Vector value = child.atomicVector("v4");
            REQUIRE( !value.isNull() );

            REQUIRE( value.type().name() == typeid(char*).name() );
            REQUIRE( value.size() == 3 );

            std::vector<char*> vec = value.as<char*>();

            REQUIRE( std::string(vec.at(0)) == "012345678901234567890" );
            REQUIRE( std::string(vec.at(1)) == "QWERTY KEYBOARD" );
            REQUIRE( std::string(vec.at(2)) == "MAST TOKAMAK" );
        }

        // v5
        {
            uda::Vector value = child.atomicVector("v5");
            REQUIRE( !value.isNull() );

            REQUIRE( value.type().name() == typeid(char*).name() );
            REQUIRE( value.size() == 3 );

            std::vector<char*> vec = value.as<char*>();

            REQUIRE( std::string(vec.at(0)) == "012345678901234567890" );
            REQUIRE( std::string(vec.at(1)) == "QWERTY KEYBOARD" );
            REQUIRE( std::string(vec.at(2)) == "MAST TOKAMAK" );
        }
    }
}

TEST_CASE( "Run test10 - pass single int", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test10()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(int).name() );

    auto* value = dynamic_cast<uda::Scalar*>(data);

    REQUIRE( value != nullptr );

    REQUIRE( value->as<int>() == 7 );
}

TEST_CASE( "Run test11 - pass struct containing single int", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test11()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 0 );

    uda::Scalar value = child.atomicScalar("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(int).name() );
    REQUIRE( value.size() == 0 );

    REQUIRE( value.as<int>() == 11 );
}

#ifdef OIDCAUTHENTICATION
// TESTPLUGIN::authorise() asks an AuthZEN service; with no service configured, and no verified token, it
// refuses rather than failing (it was HELP::authorise() before it moved)
TEST_CASE( "TESTPLUGIN::authorise() refuses when no authorisation service is configured", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::authorise()", "");

    REQUIRE( result.errorCode() == 0 );
    auto* str = dynamic_cast<uda::String*>(result.data());
    REQUIRE( str != nullptr );
    REQUIRE( str->str().rfind("unauthorised", 0) == 0 );
}
#endif

TEST_CASE( "Run test12 - pass struct containing 1D array of ints", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test12()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 1 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(3);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Vector value = child.atomicVector("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(int).name() );
    REQUIRE( value.size() == 3 );

    std::vector<int> expected;
    expected.push_back(10);
    expected.push_back(11);
    expected.push_back(12);

    REQUIRE( value.as<int>() == expected );
}

TEST_CASE( "Run test13 - pass struct containing 2D array of ints", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test13()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 2 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(2);
    expected_shape.push_back(3);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Array value = child.atomicArray("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(int).name() );
    REQUIRE( value.size() == 6 );

    REQUIRE( value.dims().size() == 2 );
    REQUIRE( value.dims()[0].size() == 2 );
    REQUIRE( value.dims()[1].size() == 3 );

    std::vector<int> expected;
    expected.push_back(0);
    expected.push_back(1);
    expected.push_back(2);
    expected.push_back(10);
    expected.push_back(11);
    expected.push_back(12);

    REQUIRE( value.as<int>() == expected );
}

TEST_CASE( "Run test14 - pass struct containing single int passed as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test14()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == true );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 0 );

    uda::Scalar value = child.atomicScalar("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(int).name() );
    REQUIRE( value.size() == 0 );

    REQUIRE( value.as<int>() == 14 );
}

TEST_CASE( "Run test15 - pass struct containing 1D array of ints passed as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test15()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == true );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 1 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(3);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Vector value = child.atomicVector("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(int).name() );
    REQUIRE( value.size() == 3 );

    std::vector<int> expected;
    expected.push_back(13);
    expected.push_back(14);
    expected.push_back(15);

    REQUIRE( value.as<int>() == expected );
}

TEST_CASE( "Run test16 - pass struct containing 2D array of ints passed as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test16()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == true );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 2 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(2);
    expected_shape.push_back(3);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Array value = child.atomicArray("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(int).name() );
    REQUIRE( value.size() == 6 );

    REQUIRE( value.dims().size() == 2 );
    REQUIRE( value.dims()[0].size() == 2 );
    REQUIRE( value.dims()[1].size() == 3 );

    std::vector<int> expected;
    expected.push_back(0);
    expected.push_back(1);
    expected.push_back(2);
    expected.push_back(10);
    expected.push_back(11);
    expected.push_back(12);

    REQUIRE( value.as<int>() == expected );
}

// GCC defines __SANITIZE_ADDRESS__; clang answers __has_feature (older GCC has no __has_feature to ask)
static constexpr bool test_builds_with_address_sanitizer()
{
#if defined(__SANITIZE_ADDRESS__)
    return true;
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
    return true;
#  else
    return false;
#  endif
#else
    return false;
#endif
}

TEST_CASE( "Run test18 - pass large number of structs containing single int", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test18()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 100000 );

    // Checking all 100000 children takes about 25 minutes in a build with the address sanitizer, so there every 100th
    // (and the last) is checked. The count above, and the plain build, are not reduced
    constexpr int step = test_builds_with_address_sanitizer() ? 100 : 1;

    for (int i = 0; i < 100000; ++i) {
        if (i % step != 0 && i != 99999) {
            continue;
        }

        uda::TreeNode child = tree.child(i);

        REQUIRE( child.name() == "data" );
        REQUIRE( child.numChildren() == 0 );
        REQUIRE( child.atomicCount() == 1 );
        REQUIRE( child.atomicNames()[0] == "value" );
        REQUIRE( child.atomicPointers()[0] == false );
        REQUIRE( child.atomicTypes()[0] == "int" );
        REQUIRE( child.atomicRank()[0] == 0 );

        uda::Scalar value = child.atomicScalar("value");
        REQUIRE( !value.isNull() );

        REQUIRE( value.type().name() == typeid(int).name() );
        REQUIRE( value.size() == 0 );

        REQUIRE( value.as<int>() == i );
    }
}

TEST_CASE( "Run test19 - pass 3 structs containing array of structs", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test19()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 3 );

    for (int i = 0; i < 3; ++i) {
        uda::TreeNode child = tree.child(i);

        REQUIRE(child.name() == "data");
        REQUIRE(child.numChildren() == 7);
        REQUIRE(child.atomicCount() == 1);
        REQUIRE(child.atomicNames()[0] == "value");
        REQUIRE(child.atomicPointers()[0] == false);
        REQUIRE(child.atomicTypes()[0] == "int");
        REQUIRE(child.atomicRank()[0] == 0);

        uda::Scalar value = child.atomicScalar("value");
        REQUIRE(!value.isNull());

        REQUIRE(value.type().name() == typeid(int).name());
        REQUIRE(value.size() == 0);

        REQUIRE(value.as<int>() == 3 + i);

        for (int j = 0; j < 7; ++j) {
            uda::TreeNode subchild = child.child(j);

            REQUIRE(subchild.name() == "vals");
            REQUIRE(subchild.numChildren() == 0);
            REQUIRE(subchild.atomicCount() == 1);
            REQUIRE(subchild.atomicNames()[0] == "value");
            REQUIRE(subchild.atomicPointers()[0] == false);
            REQUIRE(subchild.atomicTypes()[0] == "int");
            REQUIRE(subchild.atomicRank()[0] == 0);

            value = subchild.atomicScalar("value");
            REQUIRE(!value.isNull());

            REQUIRE(value.type().name() == typeid(int).name());
            REQUIRE(value.size() == 0);

            REQUIRE(value.as<int>() == 10 * i + j);
        }
    }
}

TEST_CASE( "Run test20 - pass single short", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test20()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(short).name() );

    auto* value = dynamic_cast<uda::Scalar*>(data);

    REQUIRE( value != nullptr );

    REQUIRE( value->as<short>() == 7 );
}

TEST_CASE( "Run test21 - pass struct containing single short", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test21()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "short" );
    REQUIRE( child.atomicRank()[0] == 0 );

    uda::Scalar value = child.atomicScalar("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(short).name() );
    REQUIRE( value.size() == 0 );

    REQUIRE( value.as<short>() == 21 );
}

TEST_CASE( "Run test22 - pass struct containing 1D array of shorts", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test22()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "short" );
    REQUIRE( child.atomicRank()[0] == 1 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(3);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Vector value = child.atomicVector("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(short).name() );
    REQUIRE( value.size() == 3 );

    std::vector<short> expected;
    expected.push_back(20);
    expected.push_back(21);
    expected.push_back(22);

    REQUIRE( value.as<short>() == expected );
}

TEST_CASE( "Run test23 - pass struct containing 2D array of shorts", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test23()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "short" );
    REQUIRE( child.atomicRank()[0] == 2 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(3);
    expected_shape.push_back(2);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Array value = child.atomicArray("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(short).name() );
    REQUIRE( value.size() == 6 );

    REQUIRE( value.dims().size() == 2 );
    REQUIRE( value.dims()[0].size() == 3 );
    REQUIRE( value.dims()[1].size() == 2 );

    std::vector<short> expected;
    expected.push_back(0);
    expected.push_back(1);
    expected.push_back(2);
    expected.push_back(10);
    expected.push_back(11);
    expected.push_back(12);

    REQUIRE( value.as<short>() == expected );
}

TEST_CASE( "Run test24 - pass struct containing single short passed as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test24()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == true );
    REQUIRE( child.atomicTypes()[0] == "short" );
    REQUIRE( child.atomicRank()[0] == 0 );

    uda::Scalar value = child.atomicScalar("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(short).name() );
    REQUIRE( value.size() == 0 );

    REQUIRE( value.as<short>() == 24 );
}

TEST_CASE( "Run test25 - pass struct containing 1D array of shorts passed as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test25()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == true );
    REQUIRE( child.atomicTypes()[0] == "short" );
    REQUIRE( child.atomicRank()[0] == 1 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(3);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Vector value = child.atomicVector("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(short).name() );
    REQUIRE( value.size() == 3 );

    std::vector<short> expected;
    expected.push_back(13);
    expected.push_back(14);
    expected.push_back(15);

    REQUIRE( value.as<short>() == expected );
}

TEST_CASE( "Run test26 - pass struct containing 2D array of shorts passed as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test26()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == true );
    REQUIRE( child.atomicTypes()[0] == "short" );
    REQUIRE( child.atomicRank()[0] == 2 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(3);
    expected_shape.push_back(2);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Array value = child.atomicArray("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(short).name() );
    REQUIRE( value.size() == 6 );

    REQUIRE( value.dims().size() == 2 );
    REQUIRE( value.dims()[0].size() == 3 );
    REQUIRE( value.dims()[1].size() == 2 );

    std::vector<short> expected;
    expected.push_back(13);
    expected.push_back(14);
    expected.push_back(15);
    expected.push_back(23);
    expected.push_back(24);
    expected.push_back(25);

    REQUIRE( value.as<short>() == expected );
}

TEST_CASE( "Run test27 - pass struct containing 3D array of shorts", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test27()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "short" );
    REQUIRE( child.atomicRank()[0] == 3 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(4);
    expected_shape.push_back(3);
    expected_shape.push_back(2);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Array value = child.atomicArray("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(short).name() );
    REQUIRE( value.size() == 24 );

    REQUIRE( value.dims().size() == 3 );
    REQUIRE( value.dims()[0].size() == 4 );
    REQUIRE( value.dims()[1].size() == 3 );
    REQUIRE( value.dims()[2].size() == 2 );

    short exp[] = { 0, 1, 2, 3, 10, 11, 12, 13, 20, 21, 22, 23, 100, 101, 102, 103, 110, 111,
                    112, 113, 120, 121, 122, 123 };
    std::vector<short> expected(exp, exp + sizeof(exp)/sizeof(exp[0]));

    REQUIRE( value.as<short>() == expected );
}

TEST_CASE( "Run test28 - pass struct containing 3D array of shorts passed as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test28()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "value" );
    REQUIRE( child.atomicPointers()[0] == true );
    REQUIRE( child.atomicTypes()[0] == "short" );
    REQUIRE( child.atomicRank()[0] == 3 );
    std::vector<size_t> expected_shape;
    expected_shape.push_back(4);
    expected_shape.push_back(3);
    expected_shape.push_back(2);
    REQUIRE( child.atomicShape()[0] == expected_shape );

    uda::Array value = child.atomicArray("value");
    REQUIRE( !value.isNull() );

    REQUIRE( value.type().name() == typeid(short).name() );
    REQUIRE( value.size() == 24 );

    REQUIRE( value.dims().size() == 3 );
    REQUIRE( value.dims()[0].size() == 4 );
    REQUIRE( value.dims()[1].size() == 3 );
    REQUIRE( value.dims()[2].size() == 2 );

    short exp[] = { 0, 1, 2, 3, 10, 11, 12, 13, 20, 21, 22, 23, 100, 101, 102, 103, 110, 111,
                    112, 113, 120, 121, 122, 123 };
    std::vector<short> expected(exp, exp + sizeof(exp)/sizeof(exp[0]));

    REQUIRE( value.as<short>() == expected );
}

TEST_CASE( "Run test30 - pass struct containing 2 doubles", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test30()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 0 );
    REQUIRE( child.atomicCount() == 2 );
    REQUIRE( child.atomicNames()[0] == "R" );
    REQUIRE( child.atomicNames()[1] == "Z" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicPointers()[1] == false );
    REQUIRE( child.atomicTypes()[0] == "double" );
    REQUIRE( child.atomicTypes()[1] == "double" );
    REQUIRE( child.atomicRank()[0] == 0 );
    REQUIRE( child.atomicRank()[1] == 0 );

    uda::Scalar R = child.atomicScalar("R");
    REQUIRE( !R.isNull() );

    REQUIRE( R.type().name() == typeid(double).name() );
    REQUIRE( R.as<double>() == Approx(1.0) );

    uda::Scalar Z = child.atomicScalar("Z");
    REQUIRE( !Z.isNull() );

    REQUIRE( Z.type().name() == typeid(double).name() );
    REQUIRE( Z.as<double>() == Approx(2.0) );
}

TEST_CASE( "Run test31 - pass 100 structs containing 2 doubles", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test31()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 100 );

    for (int i = 0; i < 100; ++i) {
        uda::TreeNode child = tree.child(i);

        REQUIRE( child.name() == "data" );
        REQUIRE( child.numChildren() == 0 );
        REQUIRE( child.atomicCount() == 2 );
        REQUIRE( child.atomicNames()[0] == "R" );
        REQUIRE( child.atomicNames()[1] == "Z" );
        REQUIRE( child.atomicPointers()[0] == false );
        REQUIRE( child.atomicPointers()[1] == false );
        REQUIRE( child.atomicTypes()[0] == "double" );
        REQUIRE( child.atomicTypes()[1] == "double" );
        REQUIRE( child.atomicRank()[0] == 0 );
        REQUIRE( child.atomicRank()[1] == 0 );

        uda::Scalar R = child.atomicScalar("R");
        REQUIRE( !R.isNull() );

        REQUIRE( R.type().name() == typeid(double).name() );
        REQUIRE( R.as<double>() == Approx(1.0 * i) );

        uda::Scalar Z = child.atomicScalar("Z");
        REQUIRE( !Z.isNull() );

        REQUIRE( Z.type().name() == typeid(double).name() );
        REQUIRE( Z.as<double>() == Approx(10.0 * i) );
    }
}

TEST_CASE( "Run test32 - pass struct containing array of 100 structs containing 2 doubles", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test32()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 100 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "count" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 0 );

    uda::Scalar count = child.atomicScalar("count");
    REQUIRE( !count.isNull() );

    REQUIRE( count.type().name() == typeid(int).name() );
    REQUIRE( count.as<int>() == 100 );

    for (int i = 0; i < 100; ++i) {
        uda::TreeNode coord = child.child(i);

        REQUIRE( coord.name() == "coords" );
        REQUIRE( coord.numChildren() == 0 );
        REQUIRE( coord.atomicCount() == 2 );
        REQUIRE( coord.atomicNames()[0] == "R" );
        REQUIRE( coord.atomicNames()[1] == "Z" );
        REQUIRE( coord.atomicPointers()[0] == false );
        REQUIRE( coord.atomicPointers()[1] == false );
        REQUIRE( coord.atomicTypes()[0] == "double" );
        REQUIRE( coord.atomicTypes()[1] == "double" );
        REQUIRE( coord.atomicRank()[0] == 0 );
        REQUIRE( coord.atomicRank()[1] == 0 );

        uda::Scalar R = coord.atomicScalar("R");
        REQUIRE( !R.isNull() );

        REQUIRE( R.type().name() == typeid(double).name() );
        REQUIRE( R.as<double>() == Approx(1.0 * i) );

        uda::Scalar Z = coord.atomicScalar("Z");
        REQUIRE( !Z.isNull() );

        REQUIRE( Z.type().name() == typeid(double).name() );
        REQUIRE( Z.as<double>() == Approx(10.0 * i) );
    }
}

TEST_CASE( "Run test33 - pass struct containing array of 100 structs containing 2 doubles as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test33()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 100 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "count" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 0 );

    uda::Scalar count = child.atomicScalar("count");
    REQUIRE( !count.isNull() );

    REQUIRE( count.type().name() == typeid(int).name() );
    REQUIRE( count.as<int>() == 100 );

    for (int i = 0; i < 100; ++i) {
        uda::TreeNode coord = child.child(i);

        REQUIRE( coord.name() == "coords" );
        REQUIRE( coord.numChildren() == 0 );
        REQUIRE( coord.atomicCount() == 2 );
        REQUIRE( coord.atomicNames()[0] == "R" );
        REQUIRE( coord.atomicNames()[1] == "Z" );
        REQUIRE( coord.atomicPointers()[0] == false );
        REQUIRE( coord.atomicPointers()[1] == false );
        REQUIRE( coord.atomicTypes()[0] == "double" );
        REQUIRE( coord.atomicTypes()[1] == "double" );
        REQUIRE( coord.atomicRank()[0] == 0 );
        REQUIRE( coord.atomicRank()[1] == 0 );

        uda::Scalar R = coord.atomicScalar("R");
        REQUIRE( !R.isNull() );

        REQUIRE( R.type().name() == typeid(double).name() );
        REQUIRE( R.as<double>() == Approx(1.0 * i) );

        uda::Scalar Z = coord.atomicScalar("Z");
        REQUIRE( !Z.isNull() );

        REQUIRE( Z.type().name() == typeid(double).name() );
        REQUIRE( Z.as<double>() == Approx(10.0 * i) );
    }
}

TEST_CASE( "Run test34 - pass struct containing array of 100 structs containing 2 doubles as pointer", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test34()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );
    REQUIRE( result.isTree() );

    uda::TreeNode tree = result.tree();

    REQUIRE( tree.numChildren() == 1 );

    uda::TreeNode child = tree.child(0);

    REQUIRE( child.name() == "data" );
    REQUIRE( child.numChildren() == 100 );
    REQUIRE( child.atomicCount() == 1 );
    REQUIRE( child.atomicNames()[0] == "count" );
    REQUIRE( child.atomicPointers()[0] == false );
    REQUIRE( child.atomicTypes()[0] == "int" );
    REQUIRE( child.atomicRank()[0] == 0 );

    uda::Scalar count = child.atomicScalar("count");
    REQUIRE( !count.isNull() );

    REQUIRE( count.type().name() == typeid(int).name() );
    REQUIRE( count.as<int>() == 100 );

    for (int i = 0; i < 100; ++i) {
        uda::TreeNode coord = child.child(i);

        REQUIRE( coord.name() == "coords" );
        REQUIRE( coord.numChildren() == 0 );
        REQUIRE( coord.atomicCount() == 2 );
        REQUIRE( coord.atomicNames()[0] == "R" );
        REQUIRE( coord.atomicNames()[1] == "Z" );
        REQUIRE( coord.atomicPointers()[0] == true );
        REQUIRE( coord.atomicPointers()[1] == true );
        REQUIRE( coord.atomicTypes()[0] == "unsigned char *" );
        REQUIRE( coord.atomicTypes()[1] == "unsigned char *" );
        REQUIRE( coord.atomicRank()[0] == 0 );
        REQUIRE( coord.atomicRank()[1] == 0 );
        REQUIRE( coord.atomicRank()[0] == 0 );
        REQUIRE( coord.atomicRank()[1] == 0 );
        std::vector<size_t> exp_shape = { 10 };
        REQUIRE( coord.atomicShape()[0] == exp_shape );
        REQUIRE( coord.atomicShape()[1] == exp_shape );

        uda::Vector R = coord.atomicVector("R");
        REQUIRE( !R.isNull() );

        REQUIRE( R.type().name() == typeid(unsigned char).name() );
//        std::vector<char> exp = { 1.0 * i, 1.0 * i, 1.0 * i, 1.0 * i, 1.0 * i, 1.0 * i, 1.0 * i, 1.0 * i, 1.0 * i, 1.0 * i };
        unsigned char val = 1 * i;
        std::vector<unsigned char> exp = { val, val, val, val, val, val, val, val, val, val };
        REQUIRE( R.as<unsigned char>() == exp );

        uda::Vector Z = coord.atomicVector("Z");
        REQUIRE( !Z.isNull() );

        REQUIRE( Z.type().name() == typeid(unsigned char).name() );
//        exp = { 10.0 * i, 10.0 * i, 10.0 * i, 10.0 * i, 10.0 * i, 10.0 * i, 10.0 * i, 10.0 * i, 10.0 * i, 10.0 * i };
        val = 10 * i;
        exp = { val, val, val, val, val, val, val, val, val, val };
        REQUIRE( Z.as<unsigned char>() == exp );
    }
}

TEST_CASE( "Run plugin - call a plugin", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::plugin(signal='HELP::HELP()', source='')", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(char*).name() );

    auto str = dynamic_cast<uda::String*>(data);

    REQUIRE( str != nullptr );

    std::string expected_header = "\nHelp\tList of HELP plugin functions:\n\n";
    const std::string help = str->str();

    // the help text varies with build options (e.g. OIDC authentication), so check the stable parts
    REQUIRE( help.find(expected_header) == 0 );
    for (const char* line : {"services()", "ping()", "servertime()", "servermetadata()"}) {
        REQUIRE( help.find(line) != std::string::npos );
    }
}

TEST_CASE( "Run errortest - test error reporting", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    // Errors travel on the plugin interface, so they are reported exactly once on every platform
    REQUIRE_THROWS_WITH( client.get("TESTPLUGIN::errortest(test=1)", ""), "[testplugin]: Test #1 of Error State Management\n" );
    REQUIRE_THROWS_WITH( client.get("TESTPLUGIN::errortest(test=2)", ""), "[testplugin]: Test #2 of Error State Management\n" );

#ifndef FATCLIENT
    // This test hard crashes the server code so can't be run in fat-client mode
    REQUIRE_THROWS_WITH( client.get("TESTPLUGIN::errortest(test=3)", ""), Catch::Contains("[idamClient]:  Protocol 11 Error (Server Block #2)") );
#endif
}

namespace {

int count_errors_containing(const UDA_ERROR_STACK* errors, const std::string& text)
{
    int count = 0;
    for (unsigned int i = 0; i < errors->nerrors; ++i) {
        if (std::string(errors->idamerror[i].msg).find(text) != std::string::npos) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE( "Run silent_error_test - failure without an error record keeps its code", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    REQUIRE_THROWS_AS( client.get("TESTPLUGIN::silent_error_test()", ""), uda::ServerException );

    UDA_ERROR_STACK* errors = getUdaServerErrorStack();
    REQUIRE( errors->nerrors >= 1 );
    REQUIRE( errors->idamerror[0].code == 9876 );
    REQUIRE_THAT( std::string(errors->idamerror[0].msg), Catch::Contains("error code 9876") );
}

TEST_CASE( "Run call_plugin_error_test - nested child error arrives once before parent context", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    REQUIRE_THROWS_AS( client.get("TESTPLUGIN::call_plugin_error_test()", ""), uda::ServerException );

    UDA_ERROR_STACK* errors = getUdaServerErrorStack();
    REQUIRE( errors->nerrors >= 2 );
    REQUIRE( errors->idamerror[0].code == 9877 );
    REQUIRE( std::string(errors->idamerror[0].msg) == "Detailed error from the child plugin" );
    REQUIRE( count_errors_containing(errors, "Detailed error from the child plugin") == 1 );
    REQUIRE( count_errors_containing(errors, "Plugin call failed: TESTPLUGIN::detailed_error_test()") == 1 );
}

TEST_CASE( "Run call_plugin_silent_error_test - silent nested failure keeps its code", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    REQUIRE_THROWS_AS( client.get("TESTPLUGIN::call_plugin_silent_error_test()", ""), uda::ServerException );

    UDA_ERROR_STACK* errors = getUdaServerErrorStack();
    REQUIRE( errors->nerrors >= 1 );
    REQUIRE( errors->idamerror[0].code == 9876 );
}

TEST_CASE( "Run call_plugin_error_subset_test - child failure is not replaced by subsetting", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    REQUIRE_THROWS_AS( client.get("TESTPLUGIN::call_plugin_error_subset_test()", ""), uda::ServerException );

    UDA_ERROR_STACK* errors = getUdaServerErrorStack();
    REQUIRE( errors->nerrors >= 1 );
    REQUIRE( errors->idamerror[0].code == 9877 );
    REQUIRE( count_errors_containing(errors, "Detailed error from the child plugin") == 1 );
}

TEST_CASE( "Run scalartest - return a simple scalar value", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::scalartest()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(int).name() );

    auto* value = dynamic_cast<uda::Scalar*>(data);

    REQUIRE( value != nullptr );

    REQUIRE( value->as<int>() == 10 );
}

namespace {
// The error code the server gave the request (idamGetAPI returns it negated as the handle)
int error_code_of(const char* request)
{
    const int handle = idamGetAPI(request, "");
    if (handle < 0) {
        return -handle;
    }
    const int code = getIdamErrorCode(handle);
    udaFree(handle);
    return code;
}

// What the server said when the request failed ("" if it did not)
std::string failure_of(uda::Client& client, const char* request)
{
    try {
        client.get(request, "");
    } catch (const uda::ServerException& e) {
        return e.what();
    }
    return "";
}
} // namespace

// Server-side processing of dimensions (get_dimdble / get_timedble / get_scalar) must not read a model before it has been
// checked: an invalid model is an error for the request, and the server (and so the connection) survives it
TEST_CASE( "An invalid compressed dimension model with server-side dimension casting", "[plugins][TESTPLUGIN][dims]" )
{
#include "setup.inc"

    ResetDimProcessing reset;
    uda::Client client;
    for (auto property : {uda::PROP_DIMDBLE, uda::PROP_TIMEDBLE, uda::PROP_SCALAR}) {
        uda::Client::setProperty(uda::PROP_DIMDBLE, false);
        uda::Client::setProperty(uda::PROP_TIMEDBLE, false);
        uda::Client::setProperty(uda::PROP_SCALAR, false);
        uda::Client::setProperty(property, true);

        CHECK( error_code_of(BADDIM) == UNCOMPRESS_INVALID_MODEL );
        CHECK( error_code_of(BADDIM_METHOD) == UNCOMPRESS_UNKNOWN_METHOD );
        CHECK( failure_of(client, BADDIM).find("Invalid compressed dimension model") != std::string::npos );
        CHECK( client.get("TESTPLUGIN::array1dtest()", "").errorCode() == 0 ); // the connection survived

        CHECK_THROWS_AS( client.get_batch({"TESTPLUGIN::test0()", BADDIM}, ""), uda::UDAException );
        CHECK( client.get("TESTPLUGIN::test0()", "").errorCode() == 0 );

        CHECK( failure_of(client, BADDIM_METHOD).find("Invalid compressed dimension model") != std::string::npos );
        CHECK( client.get("TESTPLUGIN::test0()", "").errorCode() == 0 );
    }
}

TEST_CASE( "Run array1dtest - return a simple 1d array value", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::array1dtest()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto* array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 100 );
    REQUIRE( vec[0] == Approx(0.0) );
    REQUIRE( vec[1] == Approx(1.0) );
    REQUIRE( vec[2] == Approx(2.0) );
    REQUIRE( vec[3] == Approx(3.0) );
    REQUIRE( vec[4] == Approx(4.0) );
}

TEST_CASE( "Test array subsetting - take first 10 values", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

//    const uda::Result& result = client.get("SS::SUBSET(\"TESTPLUGIN::array1dtest()\", [0:10])", "");
    const uda::Result& result = client.get("TESTPLUGIN::array1dtest()[0:10]", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 10 );
    REQUIRE( vec[0] == Approx(0.0) );
    REQUIRE( vec[1] == Approx(1.0) );
    REQUIRE( vec[2] == Approx(2.0) );
    REQUIRE( vec[3] == Approx(3.0) );
    REQUIRE( vec[4] == Approx(4.0) );
}

TEST_CASE( "Test array subsetting - take last 10 values", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

//    const uda::Result& result = client.get("SS::SUBSET(\"TESTPLUGIN::array1dtest()\", [-10:])", "");
    const uda::Result& result = client.get("TESTPLUGIN::array1dtest()[-10:]", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 10 );
    REQUIRE( vec[0] == Approx(90.0) );
    REQUIRE( vec[1] == Approx(91.0) );
    REQUIRE( vec[2] == Approx(92.0) );
    REQUIRE( vec[3] == Approx(93.0) );
    REQUIRE( vec[4] == Approx(94.0) );
}

TEST_CASE( "Test array subsetting - take every 5th value", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

//    const uda::Result& result = client.get("SS::SUBSET(\"TESTPLUGIN::array1dtest()\", [::5])", "");
    const uda::Result& result = client.get("TESTPLUGIN::array1dtest()[::5]", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 20 );
    REQUIRE( vec[0] == Approx(0.0) );
    REQUIRE( vec[1] == Approx(5.0) );
    REQUIRE( vec[2] == Approx(10.0) );
    REQUIRE( vec[3] == Approx(15.0) );
    REQUIRE( vec[4] == Approx(20.0) );
}

TEST_CASE( "Test array subsetting - reverse elements", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::array1dtest()[::-1]", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 100 );
    REQUIRE( vec[0] == Approx(99.0) );
    REQUIRE( vec[1] == Approx(98.0) );
    REQUIRE( vec[2] == Approx(97.0) );
    REQUIRE( vec[3] == Approx(96.0) );
    REQUIRE( vec[4] == Approx(95.0) );
}

TEST_CASE( "Test array subsetting - stride that does not divide the range", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const std::string request = GENERATE( "TESTPLUGIN::array1dtest()[2::3]", "TESTPLUGIN::array1dtest()[2:*:3]" );
    const uda::Result& result = client.get(request, "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    auto array = dynamic_cast<uda::Array*>(result.data());

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 33 );
    REQUIRE( vec[0] == Approx(2.0) );
    REQUIRE( vec[1] == Approx(5.0) );
    REQUIRE( vec[32] == Approx(98.0) );
    REQUIRE( array->dims().size() == 1 );
    REQUIRE( array->dims()[0].size() == 33 );
}

TEST_CASE( "Test array subsetting - invalid subsets are reported", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const std::string request = GENERATE( "TESTPLUGIN::array1dtest()[1:2:3:4]", "TESTPLUGIN::array1dtest()[abc]",
                                          "TESTPLUGIN::array1dtest()[::0]", "TESTPLUGIN::array1dtest()[200:]" );

    REQUIRE_THROWS_AS( client.get(request, ""), uda::ServerException );
}

TEST_CASE( "Test array subsetting with argument with square brackets", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::array1dtest(args=[0;0])[0:10]", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 10 );
    REQUIRE( vec[0] == Approx(0.0) );
    REQUIRE( vec[1] == Approx(1.0) );
    REQUIRE( vec[2] == Approx(2.0) );
    REQUIRE( vec[3] == Approx(3.0) );
    REQUIRE( vec[4] == Approx(4.0) );
}

TEST_CASE( "Test array subsetting - index scalar with [0]", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::test10()[0]", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(int).name() );

    auto* value = dynamic_cast<uda::Scalar*>(data);

    REQUIRE( value != nullptr );

    REQUIRE( value->as<int>() == 7 );
}

TEST_CASE( "Run call_plugin_test - return the result of calling a plugin", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::call_plugin_test()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto* array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 100 );
    REQUIRE( vec[0] == Approx(0.0) );
    REQUIRE( vec[1] == Approx(1.0) );
    REQUIRE( vec[2] == Approx(2.0) );
    REQUIRE( vec[3] == Approx(3.0) );
    REQUIRE( vec[4] == Approx(4.0) );
}

TEST_CASE( "Run call_plugin_test_index - return the result of calling a plugin", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::call_plugin_test_index()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto* array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 1 );
    REQUIRE( vec[0] == Approx(25.0) );
}

TEST_CASE( "Run call_plugin_test_slice - return the result of calling a plugin", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::call_plugin_test_slice()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( !data->isNull() );
    REQUIRE( data->type().name() == typeid(double).name() );

    auto* array = dynamic_cast<uda::Array*>(data);

    REQUIRE( array != nullptr );

    auto vec = array->as<double>();

    REQUIRE( vec.size() == 10 );
    REQUIRE( vec[0] == Approx(10.0) );
    REQUIRE( vec[1] == Approx(11.0) );
    REQUIRE( vec[2] == Approx(12.0) );
    REQUIRE( vec[3] == Approx(13.0) );
    REQUIRE( vec[4] == Approx(14.0) );
}

// TODO: stride seems to be broken
//TEST_CASE( "Run call_plugin_test_stride - return the result of calling a plugin", "[plugins][TESTPLUGIN]" )
//{
//#include "setup.inc"
//
//    uda::Client client;
//
//    const uda::Result& result = client.get("TESTPLUGIN::call_plugin_test_stide()", "");
//
//    REQUIRE( result.errorCode() == 0 );
//    REQUIRE( result.errorMessage().empty() );
//
//    uda::Data* data = result.data();
//
//    REQUIRE( data != nullptr );
//    REQUIRE( !data->isNull() );
//    REQUIRE( data->type().name() == typeid(double).name() );
//
//    auto* array = dynamic_cast<uda::Array*>(data);
//
//    REQUIRE( array != nullptr );
//
//    auto vec = array->as<double>();
//
//    REQUIRE( vec.size() == 50 );
//    REQUIRE( vec[0] == Approx(0.0) );
//    REQUIRE( vec[1] == Approx(2.0) );
//    REQUIRE( vec[2] == Approx(4.0) );
//    REQUIRE( vec[3] == Approx(6.0) );
//    REQUIRE( vec[4] == Approx(8.0) );
//}

TEST_CASE( "Run emptytest - return no data", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    uda::Client client;

    const uda::Result& result = client.get("TESTPLUGIN::emptytest()", "");

    REQUIRE( result.errorCode() == 0 );
    REQUIRE( result.errorMessage().empty() );

    uda::Data* data = result.data();

    REQUIRE( data != nullptr );
    REQUIRE( data->isNull() );
}

#ifdef CAPNP_ENABLED
TEST_CASE( "Test capnp serialisation", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    int handle = idamGetAPI("TESTPLUGIN::capnp()", "");
    REQUIRE( handle >= 0 );

    int ec = getIdamErrorCode(handle);
    REQUIRE( ec == 0 );

    const char* error = getIdamErrorMsg(handle);
    std::string error_string = error == nullptr ? "" : error;
    REQUIRE( error_string.empty() );

    auto data_type = getIdamDataType(handle);
    REQUIRE( data_type == UDA_TYPE_CAPNP );

    auto data = getIdamData(handle);
    REQUIRE( data != nullptr );

    auto data_n = getIdamDataNum(handle);
    REQUIRE( data_n >= 0 );

    auto tree = uda_capnp_deserialise(data, data_n);

//    uda_capnp_print_tree_reader(tree);

    auto root = uda_capnp_read_root(tree);
    auto node = uda_capnp_read_child(tree, root, "double_array");
    REQUIRE( node != nullptr );

    auto maybe_rank = uda_capnp_read_rank(node);
    REQUIRE( maybe_rank.has_value );
    REQUIRE( maybe_rank.value == 1 );

    auto rank = maybe_rank.value;

    size_t shape[1];
    bool ok = uda_capnp_read_shape(node, shape);
    REQUIRE( ok );
    REQUIRE( shape[0] == 30 );

    double array[30];
    ok = uda_capnp_read_data(node, reinterpret_cast<char*>(&array));
    REQUIRE( ok );

    REQUIRE( array[0] == Approx(0.0) );
    REQUIRE( array[10] == Approx(1.0) );
    REQUIRE( array[29] == Approx(2.9) );
}

TEST_CASE( "Test capnp complex number serialisation", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    int handle = idamGetAPI("TESTPLUGIN::capnp_complex()", "");
    REQUIRE( handle >= 0 );

    int ec = getIdamErrorCode(handle);
    REQUIRE( ec == 0 );

    const char* error = getIdamErrorMsg(handle);
    std::string error_string = error == nullptr ? "" : error;
    REQUIRE( error_string.empty() );

    auto data_type = getIdamDataType(handle);
    REQUIRE( data_type == UDA_TYPE_CAPNP );

    auto data = getIdamData(handle);
    REQUIRE( data != nullptr );

    auto data_n = getIdamDataNum(handle);
    REQUIRE( data_n >= 0 );

    auto tree = uda_capnp_deserialise(data, data_n);

    auto root = uda_capnp_read_root(tree);
    auto node = uda_capnp_read_child(tree, root, "complex_array");
    REQUIRE( node != nullptr );

    auto maybe_rank = uda_capnp_read_rank(node);
    REQUIRE( maybe_rank.has_value );
    REQUIRE( maybe_rank.value == 1 );

    auto rank = maybe_rank.value;

    size_t shape[1];
    bool ok = uda_capnp_read_shape(node, shape);
    REQUIRE( ok );
    REQUIRE( shape[0] == 30 );

    COMPLEX array[30];
    ok = uda_capnp_read_data(node, reinterpret_cast<char*>(&array));
    REQUIRE( ok );

    REQUIRE( array[0].real == Approx(0.0) );
    REQUIRE( array[10].real == Approx(1.0) );
    REQUIRE( array[29].real == Approx(2.9) );

    REQUIRE( array[0].imaginary == Approx(-10.0) );
    REQUIRE( array[9].real == Approx(-1.0) );
    REQUIRE( array[3].real == Approx(6.0) );
}
#endif // CAPNP_ENABLED

#ifdef __APPLE__
TEST_CASE( "Structures with an unsigned long long field are refused on macOS", "[plugins][TESTPLUGIN]" )
{
#include "setup.inc"

    for (const char* request : {"TESTPLUGIN::test61()", "TESTPLUGIN::test62()"}) {
        CAPTURE( request );
        const int handle = idamGetAPI(request, "");
        REQUIRE( getIdamErrorCode(handle) == UDA_STRUCTURE_ERR_REFUSED );
        REQUIRE( std::string(getIdamErrorMsg(handle)).find("is refused: its field ") != std::string::npos );

        // The connection serves the next request
        const int next = idamGetAPI("TESTPLUGIN::test1()", "");
        REQUIRE( getIdamErrorCode(next) == 0 );
        udaFree(next);
    }
}
#endif
