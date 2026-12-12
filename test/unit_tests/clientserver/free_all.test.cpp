// udaFreeAll() in a process that never made a request: there is no connection and no XDR streams to close, and the
// stream pointers it reads are not set yet. Run first in a fresh process (the pointers are process-wide).

#include <catch2/catch_test_macros.hpp>

#include <client/udaClient.h>

TEST_CASE( "udaFreeAll without any prior request does not dereference unset stream pointers", "[client]" )
{
    udaFreeAll();
    udaFreeAll();    // and is repeatable
    SUCCEED();
}
