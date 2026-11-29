// catch includes
#include <catch2/catch_test_macros.hpp>

// std includes
#include <cstring>
#include <string>

// uda includes
#include <clientserver/manageSockets.h>

namespace {

class SocketListFixture
{
public:
    SocketListFixture() { initSocketList(&list); }
    ~SocketListFixture() { free(list.sockets); }    // Descriptors are fake: don't close them

    int add(const std::string& host, int port, int fh, int status = 1)
    {
        return addSocket(&list, TYPE_UDA_SERVER, status, const_cast<char*>(host.c_str()), port, fh);
    }

    // Mimic closeClientSocket without closing a (fake) descriptor
    void retire(int fh)
    {
        int id = getSocketRecordId(&list, fh);
        REQUIRE(id >= 0);
        list.sockets[id].status = 0;
        list.sockets[id].fh = -1;
    }

    SOCKETLIST list = {};
};

} // namespace

TEST_CASE( "addSocket appends a fully initialised record", "[sockets]" )
{
    SocketListFixture f;
    REQUIRE( f.add("hostA", 56565, 10) == 0 );
    REQUIRE( f.list.nsocks == 1 );

    const SOCKETS& s = f.list.sockets[0];
    CHECK( s.type == TYPE_UDA_SERVER );
    CHECK( s.status == 1 );
    CHECK( s.fh == 10 );
    CHECK( s.port == 56565 );
    CHECK( std::string(s.host) == "hostA" );
    CHECK( s.Input == nullptr );
    CHECK( s.Output == nullptr );
    CHECK( s.protocol_version == -1 );
    CHECK( s.server_version == 0 );
}

TEST_CASE( "registering the same open descriptor again is a no-op", "[sockets]" )
{
    SocketListFixture f;
    REQUIRE( f.add("hostA", 56565, 10) == 0 );
    f.list.sockets[0].protocol_version = 10;
    REQUIRE( f.add("HOSTA", 56565, 10) == 0 );
    CHECK( f.list.nsocks == 1 );
    CHECK( f.list.sockets[0].protocol_version == 10 );
}

TEST_CASE( "a new connection after a failure reuses the closed record and is marked open", "[sockets]" )
{
    SocketListFixture f;
    REQUIRE( f.add("hostA", 56565, 10) == 0 );
    f.list.sockets[0].protocol_version = 10;
    f.retire(10);

    REQUIRE( f.add("hostA", 56565, 11) == 0 );
    REQUIRE( f.list.nsocks == 1 );
    CHECK( f.list.sockets[0].fh == 11 );
    CHECK( f.list.sockets[0].status == 1 );           // caller's status, not the closed record's
    CHECK( f.list.sockets[0].protocol_version == -1 );    // fresh negotiation state
    CHECK( findOpenSocketRecordId(&f.list, TYPE_UDA_SERVER, "hostA", 56565) == 0 );
}

TEST_CASE( "repeated failures do not grow the list", "[sockets]" )
{
    SocketListFixture f;
    for (int fh = 10; fh < 20; ++fh) {
        REQUIRE( f.add("hostA", 56565, fh) == 0 );
        f.retire(fh);
    }
    CHECK( f.list.nsocks == 1 );
}

TEST_CASE( "the closed record of the intended endpoint is reused", "[sockets]" )
{
    SocketListFixture f;
    REQUIRE( f.add("hostA", 1, 10) == 0 );
    REQUIRE( f.add("hostB", 2, 11) == 0 );
    REQUIRE( f.add("hostC", 3, 12) == 0 );
    f.retire(10);
    f.retire(11);
    f.retire(12);

    REQUIRE( f.add("hostB", 2, 13) == 0 );
    REQUIRE( f.list.nsocks == 3 );
    CHECK( std::string(f.list.sockets[0].host) == "hostA" );
    CHECK( f.list.sockets[0].fh == -1 );
    CHECK( std::string(f.list.sockets[1].host) == "hostB" );
    CHECK( f.list.sockets[1].fh == 13 );
    CHECK( f.list.sockets[1].status == 1 );
    CHECK( f.list.sockets[2].fh == -1 );
}

TEST_CASE( "findOpenSocketRecordId skips closed records", "[sockets]" )
{
    SocketListFixture f;
    // A closed record ahead of an open one for the same endpoint (e.g. from an older list layout)
    REQUIRE( f.add("hostA", 1, 10) == 0 );
    REQUIRE( f.add("hostB", 2, 11) == 0 );
    f.list.sockets[1] = f.list.sockets[0];
    f.list.sockets[1].fh = 11;
    f.retire(10);

    CHECK( findOpenSocketRecordId(&f.list, TYPE_UDA_SERVER, "HostA", 1) == 1 );
    CHECK( findOpenSocketRecordId(&f.list, TYPE_UDA_SERVER, "hostA", 2) == -1 );
    CHECK( findOpenSocketRecordId(&f.list, TYPE_MDSPLUS_SERVER, "hostA", 1) == -1 );
    CHECK( findOpenSocketRecordId(&f.list, TYPE_UDA_SERVER, "hostZ", 1) == -1 );

    f.retire(11);
    CHECK( findOpenSocketRecordId(&f.list, TYPE_UDA_SERVER, "hostA", 1) == -1 );
}

TEST_CASE( "a different open descriptor to the same endpoint is kept until closed", "[sockets]" )
{
    SocketListFixture f;
    REQUIRE( f.add("hostA", 1, 10) == 0 );
    REQUIRE( f.add("hostA", 1, 11) == 0 );
    REQUIRE( f.list.nsocks == 2 );
    CHECK( getSocketRecordId(&f.list, 10) == 0 );
    CHECK( getSocketRecordId(&f.list, 11) == 1 );
    CHECK( f.list.sockets[0].status == 1 );
}

TEST_CASE( "a stale record holding a reused descriptor is retired", "[sockets]" )
{
    SocketListFixture f;
    REQUIRE( f.add("hostA", 1, 10) == 0 );
    // fh 10 was closed outside the list and the OS handed it to a new connection to hostB
    REQUIRE( f.add("hostB", 2, 10) == 0 );
    REQUIRE( f.list.nsocks == 2 );
    CHECK( f.list.sockets[0].fh == -1 );
    CHECK( f.list.sockets[0].status == 0 );
    CHECK( getSocketRecordId(&f.list, 10) == 1 );
}

TEST_CASE( "invalid arguments leave the list unchanged", "[sockets]" )
{
    SocketListFixture f;
    REQUIRE( f.add("hostA", 1, 10) == 0 );
    std::string long_host(MAXSERVER, 'x');
    CHECK( f.add(long_host, 1, 11) == 1 );
    CHECK( addSocket(&f.list, TYPE_UDA_SERVER, 1, nullptr, 1, 11) == 1 );
    CHECK( f.list.nsocks == 1 );
    CHECK( findOpenSocketRecordId(&f.list, TYPE_UDA_SERVER, nullptr, 1) == -1 );
}

TEST_CASE( "getSocket keeps its existing contract", "[sockets]" )
{
    SocketListFixture f;
    REQUIRE( f.add("hostA", 1, 10) == 0 );
    f.retire(10);

    int status = 99;
    int fh = 99;
    CHECK( getSocket(&f.list, TYPE_UDA_SERVER, &status, const_cast<char*>("hostA"), 1, &fh) == 0 );
    CHECK( status == 0 );
    CHECK( fh == -1 );
    CHECK( getSocket(&f.list, TYPE_UDA_SERVER, &status, const_cast<char*>("hostB"), 1, &fh) == 1 );
}
