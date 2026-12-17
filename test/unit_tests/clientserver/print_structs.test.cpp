// Printing a data block must not read dimensions that were never allocated: a plugin can fail after setting the
// rank and before allocating its dimensions, and the server prints the block while reporting the failure.

#include <catch2/catch_test_macros.hpp>

#include <clientserver/initStructs.h>
#include <clientserver/printStructs.h>
#include <clientserver/udaDiagnostics.h>
#include <logging/logging.h>

namespace {

int lines = 0;

void count_line(void*, int, const char*, int, const char*)
{
    ++lines;
}

UDA_DIAGNOSTICS debug_diagnostics()
{
    UDA_DIAGNOSTICS diag = {};
    diag.log_function = count_line;
    diag.log_level = UDA_LOG_DEBUG;
    return diag;
}

} // namespace

TEST_CASE("printing a data block with a rank but no dimensions", "[print_null_dims]")
{
    const UDA_DIAGNOSTICS diag = debug_diagnostics();
    for (unsigned int rank : {1u, 2u, 3u}) {
        DATA_BLOCK block;
        initDataBlock(&block);
        block.rank = rank;
        block.dims = nullptr;

        lines = 0;
        udaPrintDataBlock(&diag, block);
        CHECK(lines > 0); // the rest of the block is still described

        DATA_BLOCK_LIST list;
        list.count = 1;
        list.data = &block;
        udaPrintDataBlockList(&diag, list);
    }
}
