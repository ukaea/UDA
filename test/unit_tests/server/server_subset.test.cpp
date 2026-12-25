// Server-side subsetting regression tests (serverSubsetData.cpp).
//
// Contract under test:
//  - [start:end:stride] on an N-element dimension yields ceil((end-start)/|stride|) elements; dim_n and
//    data_n always agree with the number of elements produced, and nothing is written outside the allocation.
//  - A zero stride, a start outside the dimension and rank > 2 are errors; an end beyond the dimension is
//    clamped; [N:N] is an empty slice.
//  - Value subsets (<, >, <=, >=, !=, !<, !>, !<=, !>=, !~=, and the word forms) select the matching
//    elements of both the data and the coordinate array. "!=" and "ne" drop every exact match; "!~=" drops
//    the single nearest value. Unrepresentable values and no match are errors, not undefined behaviour.
//
// Run under -fsanitize=address,undefined to also catch out-of-bounds access and undefined conversions.

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <limits>

#include <clientserver/initStructs.h>
#include <clientserver/parseXML.h>
#include <clientserver/errorLog.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <server/serverSubsetData.h>
#include <plugins/udaPlugin.h>
#include <structures/struct.h>

#include <vector>

// Link-time stub: only serverParseServerSide (not exercised here) refers to it, and pulling in the
// real plugin loader would drag in the whole server. Weak symbols need GCC/Clang; the test is not
// built with MSVC (see CMakeLists.txt).
#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak)) int findPluginRequestByFormat(const char*, const PLUGINLIST*) { return -1; }
#endif

// Not declared in the header: the rotateRZ path reaches it with rank > 2, which serverSubsetData() itself rejects.
int process_subset_operation(const UDA_DIAGNOSTICS* diag, int ii, SUBSET subset, DATA_BLOCK* data_block,
                             LOGMALLOCLIST* logmalloclist);

namespace {

SUBSET make_subset(int dim_id, long start, long end, long stride)
{
    SUBSET s;
    initSubset(&s);
    s.nbound = 1;
    s.dimid[0] = dim_id;
    std::strcpy(s.operation[0], ":");
    s.lbindex[0] = {true, start};
    s.ubindex[0] = {true, end};
    s.stride[0] = {true, stride};
    s.isindex[0] = true;
    return s;
}

// Value-based subset, e.g. op "<" with bound 4 on dimension dim_id.
SUBSET make_value_subset(int dim_id, const char* op, double bound)
{
    SUBSET s;
    initSubset(&s);
    s.nbound = 1;
    s.dimid[0] = dim_id;
    std::strcpy(s.operation[0], op);
    s.bound[0] = bound;
    s.isindex[0] = false;
    return s;
}

ACTION make_action(const SUBSET& s)
{
    ACTION a;
    initAction(&a);
    a.actionType = UDA_SUBSET_TYPE;
    a.subset = s;
    return a;
}

// malloc'd so serverSubsetData may free() them, as it does in production.
template <typename T> T* make_array(int n, T scale = 1)
{
    auto* p = (T*)std::malloc(n * sizeof(T));
    for (int i = 0; i < n; ++i) p[i] = (T)i * scale;
    return p;
}

// Rank-1 double block of n elements with a double dimension (uncompressed).
void make_rank1(DATA_BLOCK& db, int n, bool errors)
{
    initDataBlock(&db);
    db.rank = 1;
    db.data_type = UDA_TYPE_DOUBLE;
    db.data_n = n;
    db.data = (char*)make_array<double>(n, 10.0);
    db.dims = (DIMS*)std::malloc(sizeof(DIMS));
    initDimBlock(&db.dims[0]);
    db.dims[0].data_type = UDA_TYPE_DOUBLE;
    db.dims[0].dim_n = n;
    db.dims[0].compressed = 0;
    db.dims[0].dim = (char*)make_array<double>(n);
    if (errors) {
        db.dims[0].error_type = UDA_TYPE_DOUBLE;
        db.dims[0].errhi = (char*)make_array<double>(n);
        db.dims[0].errlo = (char*)make_array<double>(n);
    }
}

// Rank-2: dims[0] has `cols` elements (fast index), dims[1] has `rows` elements.
void make_rank2(DATA_BLOCK& db, int cols, int rows)
{
    initDataBlock(&db);
    db.rank = 2;
    db.data_type = UDA_TYPE_DOUBLE;
    db.data_n = cols * rows;
    db.data = (char*)make_array<double>(cols * rows, 1.0);
    db.dims = (DIMS*)std::malloc(2 * sizeof(DIMS));
    int n[2] = {cols, rows};
    for (int d = 0; d < 2; ++d) {
        initDimBlock(&db.dims[d]);
        db.dims[d].data_type = UDA_TYPE_DOUBLE;
        db.dims[d].dim_n = n[d];
        db.dims[d].compressed = 0;
        db.dims[d].dim = (char*)make_array<double>(n[d]);
    }
}

// Values of dimension k (a double dimension) as a vector, sized from the reported dim_n.
std::vector<double> dim_values(const DATA_BLOCK& db, int k)
{
    auto* d = (double*)db.dims[k].dim;
    return std::vector<double>(d, d + db.dims[k].dim_n);
}

std::vector<double> data_values(const DATA_BLOCK& db)
{
    auto* d = (double*)db.data;
    return std::vector<double>(d, d + db.data_n);
}

using V = std::vector<double>;

// Releases everything a test case's DATA_BLOCK owns (serverSubsetData replaces buffers with malloc'd ones).
struct OwnedBlock {
    DATA_BLOCK db;
    OwnedBlock() { initDataBlock(&db); }
    ~OwnedBlock()
    {
        for (unsigned k = 0; k < db.rank && db.dims != nullptr; ++k) {
            std::free(db.dims[k].dim);
            std::free(db.dims[k].errhi);
            std::free(db.dims[k].errlo);
        }
        std::free(db.dims);
        std::free(db.data);
        std::free(db.errhi);
        std::free(db.errlo);
    }
    OwnedBlock(const OwnedBlock&) = delete;
    OwnedBlock& operator=(const OwnedBlock&) = delete;
};

} // namespace

// [0:10:3] on 10 elements -> indices 0,3,6,9 -> 4 elements. dim_n and data_n must both be 4.
TEST_CASE("rank-1 [0:10:3] dim and data counts agree", "[rank1_stride3]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, false);
    auto a = make_action(make_subset(0, 0, 10, 3));
    int rc = serverSubsetData(&db, a, nullptr);
    CHECK(rc == 0);
    CHECK(db.data_n == 4);
    CHECK(db.dims[0].dim_n == 4);
    auto* d = (double*)db.data;
    CHECK(d[0] == 0.0);
    CHECK(d[1] == 30.0);
    CHECK(d[2] == 60.0);
    CHECK(d[3] == 90.0);
    CHECK(dim_values(db, 0) == V{0, 3, 6, 9});
}

// Same with error arrays on the dimension: the errhi/errlo buffers are sized from dim_n.
TEST_CASE("rank-1 [0:10:3] with dimension errors", "[rank1_stride3_errors]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, true);
    auto a = make_action(make_subset(0, 0, 10, 3));
    int rc = serverSubsetData(&db, a, nullptr);
    CHECK(rc == 0);
    CHECK(db.data_n == db.dims[0].dim_n);
}

// Stride dividing the range exactly: [0:9:3] -> 0,3,6 -> 3 elements. Control case, should be clean.
TEST_CASE("rank-1 [0:9:3] control", "[rank1_stride_exact]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, true);
    auto a = make_action(make_subset(0, 0, 9, 3));
    CHECK(serverSubsetData(&db, a, nullptr) == 0);
    CHECK(db.data_n == 3);
    CHECK(db.dims[0].dim_n == 3);
    CHECK(dim_values(db, 0) == V{0, 3, 6});
}

// Negative stride [0:10:-3] on 10 elements.
TEST_CASE("rank-1 [0:10:-3] negative stride", "[rank1_negative_stride]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, true);
    auto a = make_action(make_subset(0, 0, 10, -3));
    int rc = serverSubsetData(&db, a, nullptr);
    CHECK(rc == 0);
    CHECK(db.data_n == db.dims[0].dim_n);
    CHECK(dim_values(db, 0) == V{9, 6, 3, 0});
}

// Zero stride must be rejected with an error code, not divide by zero or loop forever.
TEST_CASE("rank-1 stride 0 is rejected", "[rank1_stride0]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, false);
    auto a = make_action(make_subset(0, 0, 10, 0));
    int rc = serverSubsetData(&db, a, nullptr);
    CHECK(rc != 0);
}

// Rank-2 data 5 cols x 4 rows. Subset dims[0] (columns) [0:5:1] -> all 5 columns kept.
TEST_CASE("rank-2 subset dim0 stride 1", "[rank2_dim0_stride1]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank2(db, 5, 4);
    auto a = make_action(make_subset(0, 1, 4, 1)); // columns 1,2,3
    int rc = serverSubsetData(&db, a, nullptr);
    CHECK(rc == 0);
    CHECK(db.dims[0].dim_n == 3);
    CHECK(db.data_n == 3 * 4);
    // Result must be a dense 4 rows x 3 cols array: element (row r, new col c) = original r*5 + (c+1).
    auto* d = (double*)db.data;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 3; ++c)
            CHECK(d[r * 3 + c] == (double)(r * 5 + c + 1));
    CHECK(dim_values(db, 0) == V{1, 2, 3});
}

TEST_CASE("rank-2 subset dim1 stride 1", "[rank2_dim1_stride1]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank2(db, 5, 4);
    auto a = make_action(make_subset(1, 1, 3, 1)); // rows 1,2
    int rc = serverSubsetData(&db, a, nullptr);
    CHECK(rc == 0);
    CHECK(db.dims[1].dim_n == 2);
    CHECK(db.data_n == 5 * 2);
    auto* d = (double*)db.data; // rows 1 and 2 of the original, dense
    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < 5; ++c)
            CHECK(d[r * 5 + c] == (double)((r + 1) * 5 + c));
    CHECK(dim_values(db, 1) == V{1, 2});
}

TEST_CASE("rank-2 subset dim0 stride 3", "[rank2_dim0_stride3]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank2(db, 10, 4);
    auto a = make_action(make_subset(0, 0, 10, 3)); // columns 0,3,6,9
    int rc = serverSubsetData(&db, a, nullptr);
    CHECK(rc == 0);
    CHECK(db.dims[0].dim_n == 4);
    CHECK(db.data_n == 4 * 4);
    // dense 4 rows x 4 cols: element (r, c) = original r*10 + 3c
    auto* d = (double*)db.data;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            CHECK(d[r * 4 + c] == (double)(r * 10 + 3 * c));
    CHECK(dim_values(db, 0) == V{0, 3, 6, 9});
}

TEST_CASE("rank-2 subset dim1 stride 3", "[rank2_dim1_stride3]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank2(db, 4, 10);
    auto a = make_action(make_subset(1, 0, 10, 3)); // rows 0,3,6,9
    int rc = serverSubsetData(&db, a, nullptr);
    CHECK(rc == 0);
    CHECK(db.dims[1].dim_n == 4);
    CHECK(db.data_n == 4 * 4);
    // rows 0,3,6,9 of a 4-column array
    auto* d = (double*)db.data;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            CHECK(d[r * 4 + c] == (double)(3 * r * 4 + c));
    CHECK(dim_values(db, 1) == V{0, 3, 6, 9});
}

// Both dimensions strided in turn: columns [0:10:3] then rows [0:4:2], values checked.
TEST_CASE("rank-2 strided on both dimensions", "[rank2_both_stride]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank2(db, 10, 4);
    auto a0 = make_action(make_subset(0, 0, 10, 3));
    REQUIRE(serverSubsetData(&db, a0, nullptr) == 0);
    auto a1 = make_action(make_subset(1, 0, 4, 2));
    REQUIRE(serverSubsetData(&db, a1, nullptr) == 0);
    CHECK(db.dims[0].dim_n == 4);
    CHECK(db.dims[1].dim_n == 2);
    CHECK(db.data_n == 8);
    auto* d = (double*)db.data;
    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < 4; ++c)
            CHECK(d[r * 4 + c] == (double)(2 * r * 10 + 3 * c));
    CHECK(dim_values(db, 0) == V{0, 3, 6, 9});
    CHECK(dim_values(db, 1) == V{0, 2});
}

// Rank-2 negative stride along dim 0 stays inside the array and reverses.
TEST_CASE("rank-2 negative stride dim0", "[rank2_negative_stride]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank2(db, 5, 2);
    auto a = make_action(make_subset(0, 0, 5, -2)); // columns 4,2,0
    REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
    CHECK(db.dims[0].dim_n == 3);
    CHECK(db.data_n == 6);
    auto* d = (double*)db.data;
    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < 3; ++c)
            CHECK(d[r * 3 + c] == (double)(r * 5 + 4 - 2 * c));
    CHECK(dim_values(db, 0) == V{4, 2, 0});
}

// Rank-1 values for positive and negative strides.
TEST_CASE("rank-1 negative stride values", "[rank1_negative_stride]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, true);
    auto a = make_action(make_subset(0, 0, 10, -3)); // 9,6,3,0
    REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
    REQUIRE(db.data_n == 4);
    auto* d = (double*)db.data;
    CHECK(d[0] == 90.0);
    CHECK(d[1] == 60.0);
    CHECK(d[2] == 30.0);
    CHECK(d[3] == 0.0);
    CHECK(dim_values(db, 0) == V{9, 6, 3, 0});
}

TEST_CASE("start outside the dimension is an error", "[range_checks]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, false);
    auto a = make_action(make_subset(0, 10, 12, 1));
    CHECK(serverSubsetData(&db, a, nullptr) != 0);
}

TEST_CASE("end beyond the dimension is clamped", "[range_checks]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, true);
    auto a = make_action(make_subset(0, 2, 50, 3)); // 2,5,8
    REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
    CHECK(db.data_n == 3);
    CHECK(db.dims[0].dim_n == 3);
    CHECK(((double*)db.data)[2] == 80.0);
    CHECK(dim_values(db, 0) == V{2, 5, 8});
}

// [N:N] is an empty slice, not an error (it was accepted before the range checks were added).
TEST_CASE("[N:N] is an empty slice", "[empty_slice]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, false);
    auto a = make_action(make_subset(0, 10, 10, 1));
    CHECK(serverSubsetData(&db, a, nullptr) == 0);
    CHECK(db.data_n == 0);
    CHECK(db.dims[0].dim_n == 0);
}

// Only rank 1 and 2 can be subset; higher ranks must be rejected cleanly (and without leaking).
TEST_CASE("rank-3 subset is rejected", "[rank3_rejected]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    initDataBlock(&db);
    db.rank = 3;
    db.data_type = UDA_TYPE_DOUBLE;
    db.data_n = 2 * 3 * 4;
    db.data = (char*)make_array<double>(db.data_n);
    db.dims = (DIMS*)std::malloc(3 * sizeof(DIMS));
    int n[3] = {2, 3, 4};
    for (int d = 0; d < 3; ++d) {
        initDimBlock(&db.dims[d]);
        db.dims[d].data_type = UDA_TYPE_DOUBLE;
        db.dims[d].dim_n = n[d];
        db.dims[d].compressed = 0;
        db.dims[d].dim = (char*)make_array<double>(n[d]);
    }
    auto a = make_action(make_subset(2, 1, 3, 1));
    CHECK(serverSubsetData(&db, a, nullptr) != 0);
    // Directly, so the check in process_subset_operation itself is exercised before any allocation
    const UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    CHECK(process_subset_operation(&diag, 0, a.subset, &db, nullptr) != 0);
    CHECK(db.data_n == 24);
    CHECK(db.dims[2].dim_n == 4);
}

// Value-based subsets on a rank-1 dimension holding 0..9 (data = 10 * index).
TEST_CASE("rank-1 value subsets", "[value_rank1]")
{
    struct Case { const char* op; double bound; V indices; };
    const std::vector<Case> cases = {
        {"<", 4, {0, 1, 2, 3}},
        {">", 6, {7, 8, 9}},
        {"<=", 4, {0, 1, 2, 3, 4}},
        {">=", 6, {6, 7, 8, 9}},
        {"lt", 4, {0, 1, 2, 3}},                  // word forms behave like the symbols
        {"GT", 6, {7, 8, 9}},
        {"!=", 4, {0, 1, 2, 3, 5, 6, 7, 8, 9}},   // drops exact matches
        {"ne", 4, {0, 1, 2, 3, 5, 6, 7, 8, 9}},   // "ne" is "!=": two ranges, so it needs the NOT handling
        {"!=", 4.4, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9}},  // no exact match: nothing dropped
        {"!~=", 4.4, {0, 1, 2, 3, 5, 6, 7, 8, 9}},    // drops the single nearest value
        {"!~=", 9, {0, 1, 2, 3, 4, 5, 6, 7, 8}},
        {"~=", 0.4, {0}},                         // nearest value is element 0
        {"!~=", 0, {1, 2, 3, 4, 5, 6, 7, 8, 9}},  // excluded value at an end: one range
        {"!=", 9, {0, 1, 2, 3, 4, 5, 6, 7, 8}},
        {"!<", 4, {4, 5, 6, 7, 8, 9}},
        {"!>", 4, {0, 1, 2, 3, 4}},
        {"!<=", 4, {5, 6, 7, 8, 9}},
        {"!>=", 4, {0, 1, 2, 3}},                 // "!>=" used to be unmapped
    };
    for (const auto& c : cases) {
        INFO("operation " << c.op << " " << c.bound);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank1(db, 10, true);
        auto a = make_action(make_value_subset(0, c.op, c.bound));
        REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
        REQUIRE(db.dims[0].dim_n == (int)c.indices.size());
        REQUIRE(db.data_n == (int)c.indices.size());
        V expected_data;
        for (double i : c.indices) expected_data.push_back(10 * i);
        CHECK(dim_values(db, 0) == c.indices);
        CHECK(data_values(db) == expected_data);
        CHECK(((double*)db.dims[0].errhi)[c.indices.size() - 1] == c.indices.back());
    }
}

// Value-based subsets on rank 2 (5 columns x 4 rows, data = r*5 + c), along each dimension.
TEST_CASE("rank-2 value subsets", "[value_rank2]")
{
    SECTION("columns <")
    {
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank2(db, 5, 4);
        auto a = make_action(make_value_subset(0, "<", 3));
        REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
        CHECK(dim_values(db, 0) == V{0, 1, 2});
        REQUIRE(db.data_n == 12);
        V expected;
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 3; ++c) expected.push_back(r * 5 + c);
        CHECK(data_values(db) == expected);
    }
    SECTION("rows >")
    {
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank2(db, 5, 4);
        auto a = make_action(make_value_subset(1, ">", 0));
        REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
        CHECK(dim_values(db, 1) == V{1, 2, 3});
        REQUIRE(db.data_n == 15);
        V expected;
        for (int i = 5; i < 20; ++i) expected.push_back(i);
        CHECK(data_values(db) == expected);
    }
    SECTION("columns !=")
    {
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank2(db, 5, 4);
        auto a = make_action(make_value_subset(0, "!=", 2));
        REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
        CHECK(dim_values(db, 0) == V{0, 1, 3, 4});
        REQUIRE(db.data_n == 16);
        V expected;
        for (int r = 0; r < 4; ++r) for (int c : {0, 1, 3, 4}) expected.push_back(r * 5 + c);
        CHECK(data_values(db) == expected);
    }
    SECTION("rows !=")
    {
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank2(db, 5, 4);
        auto a = make_action(make_value_subset(1, "!=", 1));
        REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
        CHECK(dim_values(db, 1) == V{0, 2, 3});
        REQUIRE(db.data_n == 15);
        V expected;
        for (int r : {0, 2, 3}) for (int c = 0; c < 5; ++c) expected.push_back(r * 5 + c);
        CHECK(data_values(db) == expected);
    }
}

// Replace the dimension of a rank-1 block with the given values.
void set_dim(DATA_BLOCK& db, const std::vector<double>& values)
{
    auto* d = (double*)db.dims[0].dim;
    for (size_t i = 0; i < values.size(); ++i) d[i] = values[i];
}

std::vector<int> dim_values_int(const DATA_BLOCK& db)
{
    auto* d = (int*)db.dims[0].dim;
    return std::vector<int>(d, d + db.dims[0].dim_n);
}

int value_subset(DATA_BLOCK& db, const char* op, double bound)
{
    auto a = make_action(make_value_subset(0, op, bound));
    return serverSubsetData(&db, a, nullptr);
}

TEST_CASE("!~= drops only the first of several equal nearest values", "[value_nearest]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 6, false);
    set_dim(db, {0, 1, 2, 2, 3, 4});
    REQUIRE(value_subset(db, "!~=", 2) == 0);
    CHECK(dim_values(db, 0) == V{0, 1, 2, 3, 4});
    CHECK(data_values(db) == V{0, 10, 30, 40, 50});
}

TEST_CASE("!~= with a value far outside the dimension is rejected", "[value_nearest]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, false);
    CHECK(value_subset(db, "!~=", 100) != 0);
}

TEST_CASE("!= with duplicate values drops all of them", "[value_nearest]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 6, false);
    set_dim(db, {0, 1, 2, 2, 3, 4});
    REQUIRE(value_subset(db, "!=", 2) == 0);
    CHECK(dim_values(db, 0) == V{0, 1, 3, 4});
    CHECK(data_values(db) == V{0, 10, 40, 50});
}

TEST_CASE("a value subset on a non-monotonic dimension is rejected", "[value_errors]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 5, false);
    set_dim(db, {0, 5, 1, 6, 2});
    CHECK(value_subset(db, "<", 3) != 0);
    CHECK(db.data_n == 5);
}

TEST_CASE("a value subset matching nothing is an error", "[value_errors]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, false);
    CHECK(value_subset(db, ">", 100) != 0);
    CHECK(db.data_n == 10);
    CHECK(db.dims[0].dim_n == 10);
}

// A negative bound cannot be converted to an unsigned dimension type (undefined behaviour); it must be
// reported as no match, and an in-range bound must still work.
TEST_CASE("value subsets on an unsigned dimension", "[value_unsigned]")
{
    auto make_unsigned = [](DATA_BLOCK& db) {
        make_rank1(db, 10, false);
        std::free(db.dims[0].dim);
        db.dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
        db.dims[0].dim = (char*)make_array<unsigned int>(10);
    };
    {
        OwnedBlock owned;
        make_unsigned(owned.db);
        CHECK(value_subset(owned.db, "<", -3) != 0);
        CHECK(owned.db.data_n == 10);
    }
    {
        OwnedBlock owned;
        make_unsigned(owned.db);
        CHECK(value_subset(owned.db, "<", 3) == 0);
        CHECK(owned.db.data_n == 3);
        auto* d = (unsigned int*)owned.db.dims[0].dim;
        CHECK((d[0] == 0 && d[1] == 1 && d[2] == 2));
    }
}

// Bounds are compared in double: nothing wraps (unsigned) or truncates (integer dimensions).
TEST_CASE("bounds outside or between the values of integer dimensions", "[value_unsigned]")
{
    auto make_unsigned = [](DATA_BLOCK& db) {
        make_rank1(db, 10, false);
        std::free(db.dims[0].dim);
        db.dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
        db.dims[0].dim = (char*)make_array<unsigned int>(10);
    };
    for (const char* op : {">", ">=", "!=", "ne"}) {
        INFO("unsigned dimension, operation " << op << " -1");
        OwnedBlock owned;
        make_unsigned(owned.db);
        REQUIRE(value_subset(owned.db, op, -1) == 0);
        CHECK(owned.db.data_n == 10);
        CHECK(owned.db.dims[0].dim_n == 10);
    }
    {
        OwnedBlock owned;
        make_unsigned(owned.db);
        CHECK(value_subset(owned.db, "<=", -1) != 0);       // nothing is <= -1
    }
    {
        OwnedBlock owned;                                  // int dimension 0..9
        DATA_BLOCK& db = owned.db;
        make_rank1(db, 10, false);
        std::free(db.dims[0].dim);
        db.dims[0].data_type = UDA_TYPE_INT;
        db.dims[0].dim = (char*)make_array<int>(10);
        CHECK(value_subset(db, "=", 2.5) != 0);              // no element equals 2.5
        CHECK(db.data_n == 10);
    }
    {
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank1(db, 10, false);
        std::free(db.dims[0].dim);
        db.dims[0].data_type = UDA_TYPE_INT;
        db.dims[0].dim = (char*)make_array<int>(10);
        REQUIRE(value_subset(db, ">=", 2.5) == 0);           // excludes 2
        CHECK(dim_values_int(db) == std::vector<int>{3, 4, 5, 6, 7, 8, 9});
    }
}

// Single-precision dimensions compare against the bound as a float: 0.1f must equal 0.1 and not be < 0.1.
TEST_CASE("value subsets on a float dimension", "[value_float]")
{
    auto make_float = [](DATA_BLOCK& db) {
        make_rank1(db, 5, false);
        std::free(db.dims[0].dim);
        db.dims[0].data_type = UDA_TYPE_FLOAT;
        auto* d = (float*)std::malloc(5 * sizeof(float));
        const float v[5] = {0.0f, 0.1f, 0.2f, 0.3f, 0.4f};
        for (int i = 0; i < 5; ++i) d[i] = v[i];
        db.dims[0].dim = (char*)d;
    };
    {
        OwnedBlock owned;
        make_float(owned.db);
        REQUIRE(value_subset(owned.db, "=", 0.1) == 0);
        REQUIRE(owned.db.dims[0].dim_n == 1);
        CHECK(((float*)owned.db.dims[0].dim)[0] == 0.1f);
        CHECK(data_values(owned.db) == V{10});
    }
    {
        OwnedBlock owned;
        make_float(owned.db);
        REQUIRE(value_subset(owned.db, "<", 0.1) == 0);
        REQUIRE(owned.db.dims[0].dim_n == 1);              // only 0.0f: 0.1f is not < 0.1
        CHECK(((float*)owned.db.dims[0].dim)[0] == 0.0f);
    }
}

// Distances are computed in double, so a value below an unsigned element must not wrap around.
TEST_CASE("~= on an unsigned dimension with the value below an element", "[value_unsigned]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, false);
    std::free(db.dims[0].dim);
    db.dims[0].data_type = UDA_TYPE_UNSIGNED_INT;
    auto* d = (unsigned int*)std::malloc(10 * sizeof(unsigned int));
    for (unsigned i = 0; i < 10; ++i) d[i] = 10 + i;     // 10..19
    db.dims[0].dim = (char*)d;
    REQUIRE(value_subset(db, "~=", 9.6) == 0);         // below the first element (10): must not wrap
    REQUIRE(db.data_n == 1);
    CHECK(((unsigned int*)db.dims[0].dim)[0] == 10);
}

TEST_CASE("value subset on a compressed dimension", "[value_compressed]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, false);
    std::free(db.dims[0].dim);
    db.dims[0].dim = nullptr;
    db.dims[0].compressed = 1;
    db.dims[0].method = 0;
    db.dims[0].dim0 = 0.0;
    db.dims[0].diff = 1.0;
    REQUIRE(value_subset(db, ">", 6) == 0);
    CHECK(db.dims[0].compressed == 0);
    CHECK(dim_values(db, 0) == V{7, 8, 9});
    CHECK(data_values(db) == V{70, 80, 90});
}

// ---------------------------------------------------------------------------------------------------------
// Strides (and bounds) outside the int range, or larger than the dimension. A stride of at least the range
// length selects the first element of the range (the last one for a negative stride); nothing may overflow
// or index outside the array. Run under ASan/UBSan these trip on any overflow or out-of-bounds read.
// ---------------------------------------------------------------------------------------------------------

namespace {

// Applies [start:end:stride] to a rank-1 block of 10 elements (dimension values 0..9) and returns the
// dimension values; the data values (10 * index) are checked for consistency.
V slice_rank1(long start, long end, long stride)
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 10, true);
    auto a = make_action(make_subset(0, start, end, stride));
    REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
    REQUIRE(db.data_n == db.dims[0].dim_n);
    V dims = dim_values(db, 0);
    V data = data_values(db);
    REQUIRE(data.size() == dims.size());
    for (size_t i = 0; i < dims.size(); ++i) CHECK(data[i] == dims[i] * 10.0);
    return dims;
}

constexpr long k_int_max = 2147483647L;
constexpr long k_int_min = -2147483647L - 1;

} // namespace

TEST_CASE("rank-1 stride INT_MAX selects the first element", "[stride_large]")
{
    CHECK(slice_rank1(5, 10, k_int_max) == V{5});  // reported: heap-buffer-overflow read
    CHECK(slice_rank1(0, 10, k_int_max) == V{0});  // reported: corrupt reply
    CHECK(slice_rank1(0, 10, k_int_max - 1) == V{0});
    CHECK(slice_rank1(9, 10, k_int_max) == V{9});
}

TEST_CASE("rank-1 negative stride -INT_MAX and INT_MIN select the last element", "[stride_large]")
{
    CHECK(slice_rank1(5, 10, -k_int_max) == V{9});
    CHECK(slice_rank1(0, 10, -k_int_max) == V{9});
    CHECK(slice_rank1(0, 10, k_int_min) == V{9});  // abs(INT_MIN) is undefined
    CHECK(slice_rank1(5, 10, k_int_min) == V{9});
    CHECK(slice_rank1(5, 10, k_int_min + 1) == V{9});
}

TEST_CASE("rank-1 stride outside the int range is not truncated", "[stride_large]")
{
    // (int)(2^32 + 1) == 1 and (int)LONG_MAX == -1: both used to change the meaning of the slice
    CHECK(slice_rank1(0, 10, (1L << 32) + 1) == V{0});
    CHECK(slice_rank1(0, 10, -((1L << 32) + 1)) == V{9});
    CHECK(slice_rank1(0, 10, 1L << 32) == V{0});
    CHECK(slice_rank1(0, 10, std::numeric_limits<long>::max()) == V{0});
    CHECK(slice_rank1(0, 10, std::numeric_limits<long>::min()) == V{9});
}

TEST_CASE("rank-1 stride around the range length", "[stride_large]")
{
    CHECK(slice_rank1(0, 10, 9) == V{0, 9});
    CHECK(slice_rank1(0, 10, 10) == V{0});
    CHECK(slice_rank1(0, 10, 11) == V{0});
    CHECK(slice_rank1(0, 10, 100) == V{0});
    CHECK(slice_rank1(3, 10, 6) == V{3, 9});
    CHECK(slice_rank1(3, 10, 7) == V{3});
    CHECK(slice_rank1(3, 10, 8) == V{3});
    CHECK(slice_rank1(0, 10, -9) == V{9, 0});
    CHECK(slice_rank1(0, 10, -10) == V{9});
    CHECK(slice_rank1(0, 10, -11) == V{9});
    CHECK(slice_rank1(0, 10, -100) == V{9});
    CHECK(slice_rank1(3, 10, -6) == V{9, 3});
    CHECK(slice_rank1(3, 10, -7) == V{9});
    CHECK(slice_rank1(3, 10, -8) == V{9});
    // empty range with a huge stride
    CHECK(slice_rank1(4, 4, k_int_max).empty());
    CHECK(slice_rank1(4, 4, k_int_min).empty());
}

TEST_CASE("rank-1 bounds outside the int range are not truncated", "[stride_large]")
{
    // (int)(2^32 + 6) == 6 used to select [0:6]
    CHECK(slice_rank1(0, (1L << 32) + 6, 3) == V{0, 3, 6, 9});
    CHECK(slice_rank1(2, std::numeric_limits<long>::max(), 4) == V{2, 6});

    for (long bad : {1L << 32, (1L << 32) + 3, std::numeric_limits<long>::max()}) {
        OwnedBlock owned;
        make_rank1(owned.db, 10, false);
        auto a = make_action(make_subset(0, bad, 10, 1));
        CHECK(serverSubsetData(&owned.db, a, nullptr) != 0);  // start beyond the dimension
    }
    for (long bad : {-(1L << 32), -((1L << 32) + 3), std::numeric_limits<long>::min()}) {
        OwnedBlock owned;
        make_rank1(owned.db, 10, false);
        auto a = make_action(make_subset(0, bad, 10, 1));
        CHECK(serverSubsetData(&owned.db, a, nullptr) != 0);  // negative start beyond the dimension
    }
}

TEST_CASE("rank-2 large strides along either dimension", "[stride_large]")
{
    // 5 columns (dims[0]) x 2 rows (dims[1]); element (row r, col c) == 5 r + c
    struct Case { int dim; long start, end, stride; V dims; V data; };
    const Case cases[] = {
        {0, 1, 5, k_int_max, V{1}, V{1, 6}},
        {0, 0, 5, k_int_max, V{0}, V{0, 5}},
        {0, 0, 5, k_int_min, V{4}, V{4, 9}},
        {0, 0, 5, -k_int_max, V{4}, V{4, 9}},
        {0, 0, 5, 5, V{0}, V{0, 5}},
        {0, 0, 5, 4, V{0, 4}, V{0, 4, 5, 9}},
        {0, 0, 5, -4, V{4, 0}, V{4, 0, 9, 5}},
        {1, 0, 2, k_int_max, V{0}, V{0, 1, 2, 3, 4}},
        {1, 0, 2, k_int_min, V{1}, V{5, 6, 7, 8, 9}},
        {1, 0, 2, std::numeric_limits<long>::max(), V{0}, V{0, 1, 2, 3, 4}},
        {1, 0, 2, std::numeric_limits<long>::min(), V{1}, V{5, 6, 7, 8, 9}},
    };
    for (const auto& c : cases) {
        CAPTURE(c.dim, c.start, c.end, c.stride);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank2(db, 5, 2);
        auto a = make_action(make_subset(c.dim, c.start, c.end, c.stride));
        REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
        CHECK(dim_values(db, c.dim) == c.dims);
        CHECK(data_values(db) == c.data);
    }
}

// The errors of the signal are subset with its data: the upper and the lower errors of the selected elements are
// returned, each from its own array, whether or not the dimension has errors of its own.
namespace {

// Data i*10, upper errors 100+i, lower errors 200+i, so that every array tells which positions it holds
void make_asymmetric_errors(DATA_BLOCK& db, int n, bool dimension_errors)
{
    make_rank1(db, n, false);
    db.error_type = UDA_TYPE_DOUBLE;
    db.errasymmetry = 1;
    auto* hi = (double*)std::malloc(n * sizeof(double));
    auto* lo = (double*)std::malloc(n * sizeof(double));
    for (int i = 0; i < n; ++i) {
        hi[i] = 100 + i;
        lo[i] = 200 + i;
    }
    db.errhi = (char*)hi;
    db.errlo = (char*)lo;
    if (dimension_errors) {
        db.dims[0].error_type = UDA_TYPE_DOUBLE;
        db.dims[0].errhi = (char*)make_array<double>(n, 1.0);
        db.dims[0].errlo = (char*)make_array<double>(n, 1.0);
        for (int i = 0; i < n; ++i) {
            ((double*)db.dims[0].errhi)[i] = 300 + i;
            ((double*)db.dims[0].errlo)[i] = 400 + i;
        }
    }
}

V values(const char* array, int n)
{
    return V((const double*)array, (const double*)array + n);
}

} // namespace

TEST_CASE("the lower errors are subset with the upper errors", "[lower_errors]")
{
    for (bool dimension_errors : {false, true}) {
        INFO("dimension errors " << dimension_errors);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_asymmetric_errors(db, 10, dimension_errors);
        auto a = make_action(make_subset(0, 2, 8, 2));      // positions 2, 4, 6
        REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
        REQUIRE(db.data_n == 3);
        CHECK(values(db.data, 3) == V{20, 40, 60});
        CHECK(values(db.errhi, 3) == V{102, 104, 106});
        CHECK(values(db.errlo, 3) == V{202, 204, 206});
        if (dimension_errors) {
            REQUIRE(db.dims[0].dim_n == 3);
            CHECK(values(db.dims[0].errhi, 3) == V{302, 304, 306});
            CHECK(values(db.dims[0].errlo, 3) == V{402, 404, 406});
        }
    }
}

TEST_CASE("the lower errors are subset when the upper errors are absent", "[lower_errors]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_asymmetric_errors(db, 10, true);
    std::free(db.errhi);
    db.errhi = nullptr;
    auto a = make_action(make_subset(0, 5, 10, 1));
    REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
    REQUIRE(db.data_n == 5);
    CHECK(db.errhi == nullptr);
    CHECK(values(db.errlo, 5) == V{205, 206, 207, 208, 209});
}

TEST_CASE("an array of lower errors on the signal is not read when the signal has none", "[lower_errors]")
{
    // dimension errors present, signal lower errors absent: nothing for the signal's lower errors to subset
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_asymmetric_errors(db, 10, true);
    std::free(db.errlo);
    db.errlo = nullptr;
    auto a = make_action(make_subset(0, 1, 4, 1));
    REQUIRE(serverSubsetData(&db, a, nullptr) == 0);
    CHECK(db.errlo == nullptr);
    CHECK(values(db.errhi, 3) == V{101, 102, 103});
    CHECK(values(db.dims[0].errlo, 3) == V{401, 402, 403});
}

// Not declared in the header either: serverSubsetData() applies them to the subset data
int reform_data(const UDA_DIAGNOSTICS* diag, DATA_BLOCK* data_block);
int apply_functions(const UDA_DIAGNOSTICS* diag, SUBSET subset, DATA_BLOCK* data_block);

namespace {

int apply_function(DATA_BLOCK& db, const std::string& function)
{
    SUBSET s;
    initSubset(&s);
    std::strcpy(s.function, function.c_str());
    UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
    return apply_functions(&diag, s, &db);
}

} // namespace

TEST_CASE("the last element of an empty dimension is refused", "[last_element]")
{
    for (int n : {0, 1, 10}) {
        INFO("elements " << n);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank1(db, 10, false);
        auto first = make_action(make_subset(0, 0, n, 1));
        REQUIRE(serverSubsetData(&db, first, nullptr) == 0);
        SUBSET last = make_subset(0, 0, 0, 1);
        std::strcpy(last.operation[0], "#");
        const int rc = serverSubsetData(&db, make_action(last), nullptr);
        if (n == 0) {
            CHECK(rc != 0);
            CHECK(db.data_n == 0);
        } else {
            REQUIRE(rc == 0);
            CHECK(data_values(db) == V{(n - 1) * 10.0});
            CHECK(dim_values(db, 0) == V{n - 1.0});
        }
    }
}

TEST_CASE("the count of a dimension of a scalar is refused", "[count_scalar]")
{
    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    db.data_type = UDA_TYPE_DOUBLE;
    db.data_n = 1;
    db.data = (char*)make_array<double>(1);
    CHECK(apply_function(db, "count(dim_id=0)") != 0);
    CHECK(db.rank == 0);
    REQUIRE(apply_function(db, "count()") == 0);         // without a dimension: the number of values
    CHECK(*(unsigned int*)db.data == 1);
}

TEST_CASE("reform removes every dimension of length 1", "[reform]")
{
    struct Case {
        std::vector<int> lengths;
        int order;
        std::vector<int> expected;
        int expected_order;
    };
    const std::vector<Case> cases = {
        {{1, 5, 1}, 1, {5}, 0},    {{1, 5, 1}, 0, {5}, -1},    {{1, 5, 1}, 2, {5}, -1}, {{1, 1, 5}, 2, {5}, 0},
        {{5, 1, 1}, 0, {5}, 0},    {{1, 1, 1}, 1, {}, -1},     {{1, 1}, 1, {}, -1},     {{1, 5}, 1, {5}, 0},
        {{5, 1}, 1, {5}, -1},      {{5, 4, 3}, 2, {5, 4, 3}, 2},
    };
    for (const auto& c : cases) {
        CAPTURE(c.lengths, c.order);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        db.rank = (unsigned int)c.lengths.size();
        db.order = c.order;
        db.dims = (DIMS*)std::malloc(db.rank * sizeof(DIMS));
        for (size_t k = 0; k < c.lengths.size(); ++k) {
            initDimBlock(&db.dims[k]);
            db.dims[k].data_type = UDA_TYPE_DOUBLE;
            db.dims[k].dim_n = c.lengths[k];
            db.dims[k].dim = (char*)make_array<double>(c.lengths[k]);
        }
        UDA_DIAGNOSTICS diag = udaGlobalDiagnostics();
        REQUIRE(reform_data(&diag, &db) == 0);
        REQUIRE(db.rank == c.expected.size());
        for (size_t k = 0; k < c.expected.size(); ++k) {
            CHECK(db.dims[k].dim_n == c.expected[k]);
            CHECK(dim_values(db, (int)k).back() == c.expected[k] - 1.0);
        }
        CHECK(db.order == c.expected_order);
    }
}

TEST_CASE("an argument of a subset function without its = or ) is refused", "[function_arguments]")
{
    for (const char* function : {"minimum(dim_id", "minimum(dim_id=0", "minimum(dim_id)", "maximum(dim_id", "maximum(dim_id=0",
                                 "count(dim_id", "count(dim_id=0", "const(value", "const(value=2", "order(dim_id", "order(dim_id=0"}) {
        CAPTURE(function);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank1(db, 5, false);
        CHECK(apply_function(db, function) != 0);
        CHECK(db.rank == 1);
        CHECK(data_values(db) == V{0, 10, 20, 30, 40});
        CHECK(std::string(db.data_label).empty());
    }
}

TEST_CASE("subset functions with a complete argument, a negative one or none", "[function_arguments]")
{
    for (const char* function : {"count(dim_id=0)", "count()", "count", "count( dim_id = 0 )"}) {
        CAPTURE(function);
        OwnedBlock owned;
        make_rank1(owned.db, 5, false);
        REQUIRE(apply_function(owned.db, function) == 0);
        CHECK(owned.db.rank == 0);
        CHECK(*(unsigned int*)owned.db.data == 5);
    }
    for (const auto& c : std::vector<std::pair<std::string, double>>{{"const(value=-2.5)", -2.5}, {"const( value = 3 )", 3}, {"const()", 0}}) {
        CAPTURE(c.first);
        OwnedBlock owned;
        make_rank1(owned.db, 2, false);
        REQUIRE(apply_function(owned.db, c.first) == 0);
        CHECK(data_values(owned.db) == V{c.second, c.second});
        CHECK(owned.db.data_label == c.first);
    }
    for (const auto& c : std::vector<std::pair<std::string, int>>{{"order(dim_id=1)", 1}, {"order(dim_id=-1)", -1}, {"order()", 0}}) {
        CAPTURE(c.first);
        OwnedBlock owned;
        make_rank2(owned.db, 2, 3);
        owned.db.order = 0;
        REQUIRE(apply_function(owned.db, c.first) == 0);
        CHECK(owned.db.order == c.second);
    }
    for (const char* arguments : {"(dim_id=0)", "()", ""}) {      // the first dimension, of 2 elements
        CAPTURE(arguments);
        OwnedBlock least, most;
        make_rank2(least.db, 2, 3);
        make_rank2(most.db, 2, 3);
        REQUIRE(apply_function(least.db, std::string("minimum") + arguments) == 0);
        CHECK(data_values(least.db) == V{0, 2, 4});
        REQUIRE(apply_function(most.db, std::string("maximum") + arguments) == 0);
        CHECK(data_values(most.db) == V{1, 3, 5});
    }
}

TEST_CASE("an argument that a subset function does not know is refused", "[function_arguments]")
{
    for (const char* function : {"minimum(1)", "minimum(dim=1)", "minimum(axis=1", "minimum(axis=1, dim_id=1)", "minimum(", "minimum(=1)",
                                 "maximum(1)", "maximum(dim_id2=1)", "count(0)", "count(dim=0)", "const(3)", "const(val=3)",
                                 "const(dim_id=0)", "order(1)", "order(value=1)", "abs(1)", "abs(dim_id=0)"}) {
        CAPTURE(function);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank2(db, 2, 3);
        db.order = 1;
        CHECK(apply_function(db, function) != 0);
        CHECK(db.rank == 2);
        CHECK(db.order == 1);
        CHECK(data_values(db) == V{0, 1, 2, 3, 4, 5});
    }
    for (const char* function : {"minimum(DIM_ID=1)", "Minimum( Dim_Id = 1 )", "MINIMUM(dim_id=1)", "minimum(\tdim_id=1)"}) {
        CAPTURE(function);
        OwnedBlock owned;
        make_rank2(owned.db, 2, 3);
        REQUIRE(apply_function(owned.db, function) == 0);
        CHECK(data_values(owned.db) == V{0, 1});
    }
    for (const char* function : {"minimum( )", "maximum", "count( )", "const", "abs", "abs()", "abs( )", "order", "constant(value=0)"}) {
        CAPTURE(function);
        OwnedBlock owned;
        make_rank2(owned.db, 2, 3);
        CHECK(apply_function(owned.db, function) == 0);
    }
}

TEST_CASE("the number of the time dimension follows the dimension that a subset function removes", "[function_dimension]")
{
    for (const char* name : {"minimum", "maximum", "count"}) {
        for (int removed : {0, 1}) {
            for (int order : {-1, 0, 1}) {
                CAPTURE(name, removed, order);
                OwnedBlock owned;
                make_rank2(owned.db, 2, 3);
                owned.db.order = order;
                REQUIRE(apply_function(owned.db, std::string(name) + "(dim_id=" + std::to_string(removed) + ")") == 0);
                CHECK(owned.db.rank == 1);
                CHECK(owned.db.order == (order == 1 && removed == 0 ? 0 : order == 0 && removed == 1 ? 0 : -1));
            }
        }
        OwnedBlock owned;
        make_rank1(owned.db, 3, false);
        owned.db.order = 0;
        REQUIRE(apply_function(owned.db, std::string(name) + "(dim_id=0)") == 0);
        CHECK(owned.db.rank == 0);
        CHECK(owned.db.order == -1);
    }
}

TEST_CASE("the function order names a dimension of the data, or none with -1", "[function_dimension]")
{
    for (int order : {-2, -1, 0, 1, 2}) {
        CAPTURE(order);
        OwnedBlock owned;
        make_rank2(owned.db, 2, 3);
        owned.db.order = 0;
        const bool known = order >= -1 && order < 2;
        CHECK((apply_function(owned.db, "order(dim_id=" + std::to_string(order) + ")") == 0) == known);
        CHECK(owned.db.order == (known ? order : 0));
    }
}

TEST_CASE("the minimum or maximum of an empty selection is refused", "[empty_extreme]")
{
    for (const char* function : {"minimum(dim_id=0)", "maximum(dim_id=0)", "minimum()", "maximum()"}) {
        for (int rank : {1, 2}) {
            CAPTURE(function, rank);
            OwnedBlock owned;
            DATA_BLOCK& db = owned.db;
            if (rank == 1) {
                make_rank1(db, 5, false);
            } else {
                make_rank2(db, 5, 2);
            }
            REQUIRE(serverSubsetData(&db, make_action(make_subset(0, 2, 2, 1)), nullptr) == 0);
            REQUIRE(db.data_n == 0);
            CHECK(apply_function(db, function) != 0);
            CHECK(db.data_n == 0);
        }
    }
}

TEST_CASE("the minimum and the maximum of data with one dimension", "[extreme_rank1]")
{
    for (bool single : {false, true}) {
        for (bool least : {false, true}) {
            CAPTURE(single, least);
            OwnedBlock owned;
            DATA_BLOCK& db = owned.db;
            const int n = 100000;      // shrinking so large an array can move it
            make_rank1(db, n, false);
            if (single) {
                std::free(db.data);
                db.data = (char*)make_array<float>(n, 10.0f);
                db.data_type = UDA_TYPE_FLOAT;
            }
            REQUIRE(serverSubsetData(&db, make_action(make_subset(0, 5, 90000, 1)), nullptr) == 0);
            REQUIRE(apply_function(db, least ? "minimum(dim_id=0)" : "maximum(dim_id=0)") == 0);
            CHECK(db.rank == 0);
            REQUIRE(db.data_n == 1);
            const double value = single ? *(float*)db.data : *(double*)db.data;
            CHECK(value == (least ? 50.0 : 899990.0));
        }
    }
}

TEST_CASE("an error in a subset function is returned to the caller", "[function_errors]")
{
    for (const char* function : {"nonsense()", "minimum(dim_id=2)", "maximum(dim_id=-1)", "count(dim_id=2)", "count(dim_id = -1)",
                                 "minimum(dim_id=x)",
                                 "count(dim_id)", "rotateRZ()"}) {
        CAPTURE(function);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank2(db, 5, 4);
        SUBSET subset = make_subset(0, 0, 3, 1);
        std::strcpy(subset.function, function);
        CHECK(serverSubsetData(&db, make_action(subset), nullptr) != 0);
    }
}

TEST_CASE("subset functions of floating point values refuse integers, but not data with no points", "[function_errors]")
{
    for (const char* function : {"abs()", "const(value=2)", "minimum()", "maximum()"}) {
        CAPTURE(function);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank1(db, 3, false);
        std::free(db.data);
        db.data = (char*)make_array<int>(3, -1);
        db.data_type = UDA_TYPE_INT;
        CHECK(apply_function(db, function) != 0);
        CHECK(db.data_n == 3);
        if (function[0] != 'm') {       // no points have no minimum
            db.data_n = 0;
            db.dims[0].dim_n = 0;
            CHECK(apply_function(db, function) == 0);
        }
    }
}

TEST_CASE("dim_id names the dimension that a subset function removes", "[function_dimension]")
{
    for (const char* function : {"minimum(dim_id=0)", "minimum()", "minimum(dim_id=1)", "minimum( dim_id = 1 )"}) {
        CAPTURE(function);
        OwnedBlock owned;
        DATA_BLOCK& db = owned.db;
        make_rank2(db, 5, 4);
        const auto* data = (const double*)db.data;
        const V columns = {data[1], data[6], data[11], data[16]};
        const V rows = {data[1], data[2]};
        SUBSET subset = make_subset(0, 1, 3, 1);
        std::strcpy(subset.function, function);
        REQUIRE(serverSubsetData(&db, make_action(subset), nullptr) == 0);
        const V& expected = std::strchr(function, '1') != nullptr ? rows : columns;
        REQUIRE(db.rank == 1);
        REQUIRE(db.data_n == (int)expected.size());
        CHECK(db.dims[0].dim_n == db.data_n);
        CHECK(V((const double*)db.data, (const double*)db.data + db.data_n) == expected);
    }
}

TEST_CASE("the caller keeps its list of allocations when a structure member is extracted", "[member]")
{
    struct Pair {
        int i;
        float f[2];
    };
    auto* data = (Pair*)std::malloc(3 * sizeof(Pair));
    for (int j = 0; j < 3; ++j) {
        data[j] = {j, {10.0f + j, 20.0f + j}};
    }
    LOGMALLOCLIST list;
    initLogMallocList(&list);
    addMalloc(&list, data, 3, sizeof(Pair), "Pair");

    int shape[] = {2};
    COMPOUNDFIELD field;
    initCompoundField(&field);
    std::strcpy(field.name, "f");
    field.atomictype = UDA_TYPE_FLOAT;
    field.rank = 1;
    field.count = 2;
    field.shape = shape;
    field.size = sizeof(data->f);
    field.offset = offsetof(Pair, f);
    USERDEFINEDTYPE type;
    initUserDefinedType(&type);
    type.size = sizeof(Pair);
    type.fieldcount = 1;
    type.compoundfield = &field;

    OwnedBlock owned;
    DATA_BLOCK& db = owned.db;
    make_rank1(db, 3, false);
    std::free(db.data);
    db.data = (char*)data;
    db.data_type = UDA_TYPE_COMPOUND;
    db.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    db.opaque_block = &type;

    SUBSET subset = make_subset(0, 1, 3, 1);
    std::strcpy(subset.member, "f");
    REQUIRE(serverSubsetData(&db, make_action(subset), &list) == 0);
    CHECK(db.data_type == UDA_TYPE_FLOAT);
    REQUIRE(db.rank == 2);
    CHECK(db.dims[1].dim_n == 2);
    REQUIRE(db.data_n == 4);
    const auto* values = (const float*)db.data;
    CHECK(V(values, values + 4) == V{11, 12, 21, 22});

    REQUIRE(list.listcount == 1);
    CHECK(list.logmalloc[0].heap == data);
    CHECK(data[2].i == 2);
    freeMallocLogList(&list);

    // no structures: an empty result, and not an error
    OwnedBlock none;
    make_rank1(none.db, 1, false);
    std::free(none.db.data);
    std::free(none.db.dims[0].dim);
    none.db.data = nullptr;
    none.db.data_n = 0;
    none.db.dims[0].dim = nullptr;
    none.db.dims[0].dim_n = 0;
    none.db.data_type = UDA_TYPE_COMPOUND;
    none.db.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    none.db.opaque_block = &type;
    std::strcpy(subset.operation[0], "*");
    CHECK(serverSubsetData(&none.db, make_action(subset), nullptr) == 0);
    CHECK(none.db.data_n == 0);
    CHECK(none.db.data_type == UDA_TYPE_FLOAT);
}

// The text of SS::SUBSET(...) is copied into fixed fields of the request and of the subset: text that does not fit is
// refused with an error before anything is written, and the fields beside it are untouched.
#include <server/serverParseServerSide.h>
#include <clientserver/udaErrors.h>

namespace {

struct SubsetRequest {
    std::unique_ptr<REQUEST_DATA> request{new REQUEST_DATA()};
    ACTIONS actions;
    PLUGINLIST plugins = {};
    int rc = 0;

    explicit SubsetRequest(const std::string& signal)
    {
        initRequestData(request.get());
        std::strcpy(request->api_delim, "::");
        std::strcpy(request->subset, "neighbour");
        request->put = 0x5a5a5a5a;
        std::strcpy(request->signal, signal.c_str());
        initActions(&actions);
        rc = serverParseServerSide(request.get(), &actions, &plugins);
    }
    ~SubsetRequest() { freeActions(&actions); }
    bool neighbours_intact() const
    {
        return std::string(request->subset) == "neighbour" && request->put == 0x5a5a5a5a &&
               std::string(request->api_delim) == "::" && request->datasubset.nbound == 0;
    }
};

std::string ss(const std::string& name, const std::string& rest = "")
{
    return "SUBSET(\"" + name + "\", [1:3]" + rest + ")";
}

} // namespace

TEST_CASE("the caller can free the action of an SS::SUBSET request that is refused", "[ss_fields]")
{
    SubsetRequest r("SUBSET(\"s\", [1:x])");
    CHECK(r.rc != 0);
    REQUIRE(r.actions.nactions == 1);
    CHECK(r.actions.action[0].actionType == UDA_SERVER_SIDE_TYPE);
    CHECK(r.actions.action[0].serverside.nsubsets == 1);
    CHECK(r.actions.action[0].serverside.subsets != nullptr);
    freeActions(&r.actions);
    CHECK(r.actions.nactions == 0);
    CHECK(r.actions.action == nullptr);     // so that freeing them again does nothing
}

TEST_CASE("the text of SS::SUBSET fills its fields up to the terminator", "[ss_fields]")
{
    const std::string longest(UDA_SXML_MAX_STRING - 1, 'a');
    {
        SubsetRequest r(ss(longest));
        REQUIRE(r.rc == 0);
        CHECK(std::string(r.request->signal) == longest);
        CHECK(r.neighbours_intact());
    }
    {   // the text after member= is copied up to the end of the options, both quotes and the closing parenthesis included
        SubsetRequest r(ss("s", ", member=\"" + std::string(UDA_SXML_MAX_STRING - 4, 'm') + "\""));
        REQUIRE(r.rc == 0);
        CHECK(std::string(r.actions.action[0].serverside.subsets[0].member) == std::string(UDA_SXML_MAX_STRING - 4, 'm'));
        CHECK(r.neighbours_intact());
    }
    {
        SubsetRequest r(ss("s", ", function=\"" + std::string(UDA_SXML_MAX_STRING - 4, 'f') + "\""));
        REQUIRE(r.rc == 0);
        CHECK(std::string(r.actions.action[0].serverside.subsets[0].function) == std::string(UDA_SXML_MAX_STRING - 4, 'f'));
        CHECK(r.neighbours_intact());
    }
    {
        SubsetRequest r("SUBSET(\"s\", [" + std::string(UDA_SXML_MAX_STRING - 2, '0') + "7])");
        REQUIRE(r.rc == 0);
        CHECK(r.actions.action[0].serverside.subsets[0].lbindex[0].value == 7);
        CHECK(r.neighbours_intact());
    }
}

// ---------------------------------------------------------------------------------------------------------
// Results of a plugin that did not supply an array

namespace {

SUBSET operation_on(int dim_id, const char* operation, long start = 2, long end = 5, long stride = 1)
{
    SUBSET subset = make_subset(dim_id, start, end, stride);
    std::strcpy(subset.operation[0], operation);
    return subset;
}

} // namespace

TEST_CASE("a subset of a dimension without its values is refused", "[missing_array]")
{
    for (const char* operation : {":", "#", ">", "!=", "~="}) {
        for (int dim_id : {0, 1}) {
            for (long stride : {1L, -1L}) {
                CAPTURE(operation, dim_id, stride);
                OwnedBlock block;
                make_rank2(block.db, 10, 10);
                std::free(block.db.dims[dim_id].dim);
                block.db.dims[dim_id].dim = nullptr;
                CHECK(serverSubsetData(&block.db, make_action(operation_on(dim_id, operation, 2, 5, stride)), nullptr) != 0);
                CHECK(block.db.data_n == 100);
                CHECK(block.db.dims[dim_id].dim_n == 10);
            }
        }
    }
}

TEST_CASE("a subset of data without values is refused", "[missing_array]")
{
    for (int count : {0, 100}) {
        for (const char* operation : {":", "#", ">", "!="}) {
            for (int dim_id : {0, 1}) {
                CAPTURE(count, operation, dim_id);
                OwnedBlock block;
                make_rank2(block.db, 10, 10);
                std::free(block.db.data);
                block.db.data = nullptr;
                block.db.data_n = count;
                CHECK(serverSubsetData(&block.db, make_action(operation_on(dim_id, operation)), nullptr) != 0);
                CHECK(block.db.dims[dim_id].dim_n == 10);
            }
        }
    }
}

TEST_CASE("a subset of a rank without dimensions is refused", "[missing_array]")
{
    OwnedBlock block;
    make_rank1(block.db, 10, false);
    std::free(block.db.dims[0].dim);
    std::free(block.db.dims);
    block.db.dims = nullptr;
    CHECK(serverSubsetData(&block.db, make_action(operation_on(0, ":")), nullptr) != 0);
}

TEST_CASE("a subset of a compressed dimension without the arrays of its model is refused", "[missing_array]")
{
    for (int method : {1, 2, 3}) {
        for (int missing : {0, 1, 2}) {
            if ((method == 2 && missing != 0) || (method == 3 && missing == 2)) {
                continue;       // the method does not use the array
            }
            CAPTURE(method, missing);
            OwnedBlock block;
            make_rank1(block.db, 10, false);
            DIMS& dim = block.db.dims[0];
            std::free(dim.dim);
            dim.dim = nullptr;
            dim.compressed = 1;
            dim.method = method;
            dim.udoms = method == 1 ? 1 : 10;
            std::vector<double> offs(10), ints(10);
            int sams = 10;
            dim.offs = missing == 0 ? nullptr : (char*)offs.data();
            dim.ints = missing == 1 ? nullptr : (char*)ints.data();
            dim.sams = missing == 2 ? nullptr : &sams;
            CHECK(serverSubsetData(&block.db, make_action(operation_on(0, ":")), nullptr) != 0);
        }
    }
}

TEST_CASE("a function that changes data without values is refused", "[missing_array]")
{
    for (const char* function : {"abs()", "const(value=1)", "rotateRZ()", "minimum()", "maximum()"}) {
        CAPTURE(function);
        OwnedBlock block;
        make_rank2(block.db, 10, 10);
        std::free(block.db.data);
        block.db.data = nullptr;
        if (std::strcmp(function, "rotateRZ()") == 0) {
            block.db.dims = (DIMS*)std::realloc((void*)block.db.dims, 3 * sizeof(DIMS));
            initDimBlock(&block.db.dims[2]);
            block.db.dims[2].dim_n = 1;
            block.db.rank = 3;
            block.db.order = 0;
        }
        SUBSET subset = operation_on(0, "*");
        std::strcpy(subset.function, function);
        CHECK(serverSubsetData(&block.db, make_action(subset), nullptr) != 0);
    }
}

namespace {

// Give the block an array of exactly n values, so that a checker of memory sees any use of more
void set_data(DATA_BLOCK& db, int n)
{
    std::free(db.data);
    db.data = (char*)make_array<double>(n, 1.0);
    db.data_n = n;
}

} // namespace

TEST_CASE("a subset is refused when the data are shorter than their dimensions", "[short_data]")
{
    for (int count : {1, 50, 99}) {
        for (const char* operation : {":", "#", ">", "!="}) {
            for (int dim_id : {0, 1}) {
                for (long stride : {1L, -1L, 3L}) {
                    CAPTURE(count, operation, dim_id, stride);
                    OwnedBlock block;
                    make_rank2(block.db, 10, 10);
                    set_data(block.db, count);
                    CHECK(serverSubsetData(&block.db, make_action(operation_on(dim_id, operation, 2, 9, stride)), nullptr) != 0);
                    CHECK(block.db.data_n == count);
                    CHECK(block.db.dims[dim_id].dim_n == 10);
                }
            }
        }
    }
    OwnedBlock block;
    make_rank1(block.db, 10, true);
    set_data(block.db, 9);
    CHECK(serverSubsetData(&block.db, make_action(operation_on(0, ":", 1, 10)), nullptr) != 0);
}

TEST_CASE("lengths whose product is beyond the range of an integer are refused", "[short_data]")
{
    for (int length : {65536, 1 << 30, std::numeric_limits<int>::max()}) {     // 4 * (1 << 30) is 0 in 32 bits
        CAPTURE(length);
        OwnedBlock block;
        make_rank2(block.db, 10, 10);
        for (int k : {0, 1}) {                  // without values, which are not needed to find this
            DIMS& dim = block.db.dims[k];
            std::free(dim.dim);
            dim.dim = nullptr;
            dim.dim_n = length;
        }
        block.db.dims[0].dim_n = 4;             // the dimension that is subset, with its values
        block.db.dims[0].dim = (char*)make_array<double>(4);
        CHECK(serverSubsetData(&block.db, make_action(operation_on(0, ":", 1, 3)), nullptr) != 0);
    }
}

TEST_CASE("a function is refused when the data are shorter than their dimensions", "[short_data]")
{
    for (const char* function : {"minimum(dim_id=0)", "minimum(dim_id=1)", "maximum(dim_id=0)", "maximum(dim_id=1)", "rotateRZ()"}) {
        for (int order : {0, 2}) {
            for (int last : {10, 0}) {
                CAPTURE(function, order, last);
                const bool rotate = std::strcmp(function, "rotateRZ()") == 0;
                if (rotate && last == 0) {
                    continue;                   // nothing to rotate
                }
                OwnedBlock block;
                make_rank2(block.db, 10, 10);
                set_data(block.db, 5);
                block.db.dims[1].dim_n = last;
                block.db.order = order;
                if (rotate) {
                    block.db.dims = (DIMS*)std::realloc((void*)block.db.dims, 3 * sizeof(DIMS));
                    initDimBlock(&block.db.dims[2]);
                    block.db.dims[2].dim_n = 2;
                    block.db.rank = 3;
                }
                SUBSET subset = operation_on(0, "*");
                std::strcpy(subset.function, function);
                CHECK(serverSubsetData(&block.db, make_action(subset), nullptr) != 0);
                CHECK(block.db.data_n == 5);
            }
        }
    }
}

TEST_CASE("data that are longer than their dimensions can be subset", "[short_data]")
{
    for (int dim_id : {0, 1}) {
        CAPTURE(dim_id);
        OwnedBlock block;
        make_rank2(block.db, 10, 10);
        set_data(block.db, 800);
        CHECK(serverSubsetData(&block.db, make_action(operation_on(dim_id, ":")), nullptr) == 0);
        CHECK(block.db.data_n == 30);
        // and what an earlier step left can be subset again, down to nothing
        CHECK(serverSubsetData(&block.db, make_action(operation_on(1 - dim_id, ":", 0, 9, 2)), nullptr) == 0);
        CHECK(block.db.data_n == 15);
        CHECK(serverSubsetData(&block.db, make_action(operation_on(dim_id, ":", 1, 1)), nullptr) == 0);
        CHECK(serverSubsetData(&block.db, make_action(operation_on(1 - dim_id, ":", 1, 3)), nullptr) == 0);
        CHECK(block.db.data_n == 0);
    }
}

TEST_CASE("rotateRZ returns every value, and needs as many as its dimensions have", "[short_data]")
{
    const int length[3] = {4, 3, 2};
    for (int order : {0, 2}) {
        for (int count : {24, 23, 25, 48}) {
            CAPTURE(order, count);
            OwnedBlock block;
            make_rank2(block.db, length[0], length[1]);
            set_data(block.db, count);
            block.db.dims = (DIMS*)std::realloc((void*)block.db.dims, 3 * sizeof(DIMS));
            initDimBlock(&block.db.dims[2]);
            block.db.dims[2].dim_n = length[2];
            block.db.rank = 3;
            block.db.order = order;
            const V before = data_values(block.db);
            SUBSET subset = operation_on(0, "*");
            std::strcpy(subset.function, "rotateRZ()");
            const int rc = serverSubsetData(&block.db, make_action(subset), nullptr);
            if (count != 24) {
                CHECK(rc != 0);
                CHECK(data_values(block.db) == before);
                continue;
            }
            REQUIRE(rc == 0);
            V expected;                         // the two dimensions that are not the time change places
            const int a = order == 0 ? 1 : 0;   // the first of them
            int i[3];
            for (i[2] = 0; i[2] < length[order == 0 ? 1 : 2]; ++i[2]) {
                for (i[1] = 0; i[1] < length[order == 0 ? 2 : 0]; ++i[1]) {
                    for (i[0] = 0; i[0] < length[order == 0 ? 0 : 1]; ++i[0]) {
                        int old[3] = {i[0], i[1], i[2]};
                        std::swap(old[a], old[a + 1]);
                        expected.push_back(before[old[0] + length[0] * (old[1] + length[1] * old[2])]);
                    }
                }
            }
            CHECK(data_values(block.db) == expected);
        }
    }
}

TEST_CASE("rotateRZ moves the errors with their values", "[rotate_errors]")
{
    const int length[3] = {4, 3, 2};
    for (int order : {0, 2}) {
        for (bool asymmetric : {false, true}) {
            CAPTURE(order, asymmetric);
            OwnedBlock block;
            DATA_BLOCK& db = block.db;
            make_rank2(db, length[0], length[1]);
            set_data(db, 24);
            db.dims = (DIMS*)std::realloc((void*)db.dims, 3 * sizeof(DIMS));
            initDimBlock(&db.dims[2]);
            db.dims[2].dim_n = length[2];
            db.rank = 3;
            db.order = order;
            db.error_type = UDA_TYPE_FLOAT;         // not the type of the data
            db.errasymmetry = asymmetric;
            db.errhi = (char*)make_array<float>(24);
            db.errlo = asymmetric ? (char*)make_array<float>(24) : nullptr;
            for (int i = 0; i < 24; ++i) {
                const auto value = (float)((double*)db.data)[i];
                ((float*)db.errhi)[i] = value + 100;
                if (asymmetric) {
                    ((float*)db.errlo)[i] = value + 200;
                }
            }
            const V before = data_values(db);
            SUBSET subset = operation_on(0, "*");
            std::strcpy(subset.function, "rotateRZ()");

            db.error_type = UDA_TYPE_STRING;        // errors that cannot be moved: refused, with nothing changed
            CHECK(serverSubsetData(&db, make_action(subset), nullptr) != 0);
            CHECK(data_values(db) == before);
            db.error_type = UDA_TYPE_FLOAT;

            REQUIRE(serverSubsetData(&db, make_action(subset), nullptr) == 0);
            CHECK(data_values(db) != before);
            for (int i = 0; i < 24; ++i) {
                CAPTURE(i);
                const auto value = (float)((double*)db.data)[i];
                CHECK(((float*)db.errhi)[i] == value + 100);
                if (asymmetric) {
                    CHECK(((float*)db.errlo)[i] == value + 200);
                }
            }
        }
    }
}

TEST_CASE("rotateRZ moves errors of one byte too", "[rotate_errors]")
{
    const int length[3] = {4, 3, 2};
    for (int order : {0, 2}) {
        for (int type : {UDA_TYPE_CHAR, UDA_TYPE_UNSIGNED_CHAR}) {
            CAPTURE(order, type);
            OwnedBlock block;
            DATA_BLOCK& db = block.db;
            make_rank2(db, length[0], length[1]);
            set_data(db, 24);
            db.dims = (DIMS*)std::realloc((void*)db.dims, 3 * sizeof(DIMS));
            initDimBlock(&db.dims[2]);
            db.dims[2].dim_n = length[2];
            db.rank = 3;
            db.order = order;
            db.error_type = type;
            db.errasymmetry = 1;
            db.errhi = make_array<char>(24);
            db.errlo = make_array<char>(24);
            for (int i = 0; i < 24; ++i) {
                const auto value = (int)((double*)db.data)[i];
                db.errhi[i] = (char)(value + 30);
                db.errlo[i] = (char)(value + 60);
            }
            const V before = data_values(db);
            SUBSET subset = operation_on(0, "*");
            std::strcpy(subset.function, "rotateRZ()");
            REQUIRE(serverSubsetData(&db, make_action(subset), nullptr) == 0);
            CHECK(data_values(db) != before);
            for (int i = 0; i < 24; ++i) {
                CAPTURE(i);
                const auto value = (int)((double*)db.data)[i];
                CHECK(db.errhi[i] == (char)(value + 30));
                CHECK(db.errlo[i] == (char)(value + 60));
            }
        }
    }
}

TEST_CASE("rotateRZ of a result without values exchanges the dimensions only", "[rotate_errors]")
{
    const struct { int order; int length[3]; } cases[] = {{0, {4, 0, 2}}, {2, {4, 0, 2}}, {0, {4, -1, -1}}, {2, {-1, -1, 2}}};
    for (const auto& item : cases) {
        CAPTURE(item.order, item.length[0], item.length[1], item.length[2]);
        OwnedBlock block;
        DATA_BLOCK& db = block.db;
        make_rank2(db, 1, 1);
        db.dims = (DIMS*)std::realloc((void*)db.dims, 3 * sizeof(DIMS));
        initDimBlock(&db.dims[2]);
        for (int i = 0; i < 3; ++i) {
            db.dims[i].dim_n = item.length[i];
        }
        db.rank = 3;
        db.order = item.order;
        db.data_n = 0;
        REQUIRE(db.data != nullptr);
        SUBSET subset = operation_on(0, "*");
        std::strcpy(subset.function, "rotateRZ()");
        CHECK(apply_functions(nullptr, subset, &db) == 0);
        const int first = item.order == 0 ? 1 : 0;
        CHECK(db.dims[first].dim_n == item.length[first + 1]);
        CHECK(db.dims[first + 1].dim_n == item.length[first]);
    }
}

TEST_CASE("rotateRZ moves errors of one byte, and refuses complex ones", "[rotate_errors]")
{
    for (int type : {UDA_TYPE_CHAR, UDA_TYPE_UNSIGNED_CHAR, UDA_TYPE_COMPLEX, UDA_TYPE_DCOMPLEX}) {
        CAPTURE(type);
        OwnedBlock block;
        DATA_BLOCK& db = block.db;
        make_rank2(db, 4, 3);
        set_data(db, 24);
        db.dims = (DIMS*)std::realloc((void*)db.dims, 3 * sizeof(DIMS));
        initDimBlock(&db.dims[2]);
        db.dims[2].dim_n = 2;
        db.rank = 3;
        db.order = 0;
        db.error_type = type;
        db.errasymmetry = 1;
        db.errhi = (char*)std::calloc(24, sizeof(DCOMPLEX));
        db.errlo = (char*)std::calloc(24, sizeof(DCOMPLEX));
        for (int i = 0; i < 24; ++i) {
            db.errhi[i] = (char)((double*)db.data)[i];
            db.errlo[i] = (char)(db.errhi[i] + 100);
        }
        const V before = data_values(db);
        SUBSET subset = operation_on(0, "*");
        std::strcpy(subset.function, "rotateRZ()");
        const int err = serverSubsetData(&db, make_action(subset), nullptr);
        if (type == UDA_TYPE_COMPLEX || type == UDA_TYPE_DCOMPLEX) {
            CHECK(err != 0);
            CHECK(data_values(db) == before);
            continue;
        }
        REQUIRE(err == 0);
        CHECK(data_values(db) != before);
        for (int i = 0; i < 24; ++i) {
            CAPTURE(i);
            CHECK(db.errhi[i] == (char)((double*)db.data)[i]);
            CHECK(db.errlo[i] == (char)(db.errhi[i] + 100));
        }
    }
}

// Run with AddressSanitizer to see what is read
TEST_CASE("rotateRZ of a result without data does not use the arrays", "[rotate_errors]")
{
    for (int order : {0, 2}) {
        for (int bad = 0; bad < 3; ++bad) {
            for (int length : {0, -1, -3}) {
                CAPTURE(order, bad, length);
                OwnedBlock block;
                DATA_BLOCK& db = block.db;
                make_rank2(db, 4, 3);
                set_data(db, 1);
                db.dims = (DIMS*)std::realloc((void*)db.dims, 3 * sizeof(DIMS));
                initDimBlock(&db.dims[2]);
                db.dims[2].dim_n = 2;
                db.dims[bad].dim_n = length;
                db.rank = 3;
                db.order = order;
                db.data_n = 0;
                db.error_type = UDA_TYPE_STRING;        // which no value has
                db.errhi = (char*)std::calloc(1, 1);
                const int first = order == 0 ? 1 : 0;
                const int lengths[2] = {db.dims[first].dim_n, db.dims[first + 1].dim_n};
                SUBSET subset = operation_on(0, "*");
                std::strcpy(subset.function, "rotateRZ()");
                CHECK(serverSubsetData(&db, make_action(subset), nullptr) == 0);
                CHECK(db.data_n == 0);
                CHECK(db.dims[first].dim_n == lengths[1]);
                CHECK(db.dims[first + 1].dim_n == lengths[0]);
            }
        }
    }
}

TEST_CASE("the functions set every value that they return, also of data longer than their dimensions", "[short_data]")
{
    // three columns and two rows, of ten values -0, -1, -2 ...
    const V all = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    const struct { const char* function; V expected; } cases[] = {
        {"minimum(dim_id=0)", {-2, -5}}, {"minimum(dim_id=1)", {-3, -4, -5}},
        {"maximum(dim_id=0)", {0, -3}},  {"maximum(dim_id=1)", {0, -1, -2}},
        {"count(dim_id=0)", {3, 3}},     {"count(dim_id=1)", {2, 2, 2}},     {"count()", {10}},
        {"abs()", all},                  {"const(value=7)", V(10, 7)},
        {"order(dim_id=1)", {0, -1, -2, -3, -4, -5, -6, -7, -8, -9}}};
    for (const auto& item : cases) {
        CAPTURE(item.function);
        OwnedBlock block;
        make_rank2(block.db, 3, 2);
        set_data(block.db, 10);
        for (int i = 0; i < 10; ++i) {
            ((double*)block.db.data)[i] = -i;
        }
        SUBSET subset = operation_on(0, "*");
        std::strcpy(subset.function, item.function);
        subset.reform = true;                   // which removes no dimension here
        REQUIRE(serverSubsetData(&block.db, make_action(subset), nullptr) == 0);
        V values;
        for (int i = 0; i < block.db.data_n; ++i) {
            values.push_back(block.db.data_type == UDA_TYPE_UNSIGNED_INT ? ((unsigned int*)block.db.data)[i]
                                                                         : ((double*)block.db.data)[i]);
        }
        CHECK(values == item.expected);
    }
}

TEST_CASE("an empty or whole selection does not need the data", "[short_data]")
{
    OwnedBlock block;
    make_rank1(block.db, 10, false);
    set_data(block.db, 5);
    CHECK(serverSubsetData(&block.db, make_action(operation_on(0, "*")), nullptr) == 0);
    CHECK(block.db.data_n == 5);
    CHECK(serverSubsetData(&block.db, make_action(operation_on(0, ":", 4, 4)), nullptr) == 0);
    CHECK(block.db.data_n == 0);
}

TEST_CASE("arrays that are not needed can be missing from a subset", "[missing_array]")
{
    OwnedBlock block;
    SECTION("errors that have a type, with and without data")
    {
        for (int count : {10, 0}) {
            CAPTURE(count);
            OwnedBlock errors;
            make_rank1(errors.db, 10, false);
            errors.db.error_type = errors.db.dims[0].error_type = UDA_TYPE_DOUBLE;
            errors.db.errasymmetry = errors.db.dims[0].errasymmetry = 1;
            if (count == 0) {
                errors.db.data_n = errors.db.dims[0].dim_n = 0;
            }
            CHECK(serverSubsetData(&errors.db, make_action(operation_on(0, ":", 0, count / 2)), nullptr) == 0);
            CHECK(errors.db.data_n == count / 2);
            CHECK(errors.db.errhi == nullptr);
            CHECK(errors.db.dims[0].errhi == nullptr);
        }
    }
    SECTION("an empty selection")
    {
        make_rank1(block.db, 10, false);
        std::free(block.db.data);
        std::free(block.db.dims[0].dim);
        block.db.data = nullptr;
        block.db.dims[0].dim = nullptr;
        CHECK(serverSubsetData(&block.db, make_action(operation_on(0, ":", 4, 4)), nullptr) == 0);
        CHECK(block.db.data_n == 0);
    }
    SECTION("data of which another dimension has no points")
    {
        make_rank2(block.db, 10, 10);
        std::free(block.db.data);
        block.db.data = nullptr;
        block.db.data_n = 0;
        block.db.dims[1].dim_n = 0;
        CHECK(serverSubsetData(&block.db, make_action(operation_on(0, ":")), nullptr) == 0);
        CHECK(block.db.dims[0].dim_n == 3);
    }
}

TEST_CASE("text of SS::SUBSET that does not fit its field is refused", "[ss_fields]")
{
    const size_t over = UDA_SXML_MAX_STRING;
    for (size_t extra : {size_t{0}, size_t{1}, size_t{4000}}) {
        INFO("characters over the limit: " << extra);
        const std::string text(over + extra, 'z');
        std::vector<std::pair<std::string, std::string>> requests = {
            {"signal name", ss(text)},
            {"archive name", ss(text + "::s")},
            {"member", ss("s", ", member=\"" + text.substr(0, over - 3 + extra) + "\"")},
            {"function option", ss("s", ", function=\"" + text.substr(0, over - 3 + extra) + "\"")},
            {"operation", "SUBSET(\"s\", [" + std::string(over + extra, '0') + "7])"},
        };
        for (const auto& item : requests) {
            INFO(item.first);
            SubsetRequest r(item.second);
            CHECK(r.rc == SIGNAL_ARG_TOO_LONG);
            CHECK(r.neighbours_intact());
            CHECK(r.actions.nactions == 0);
        }
    }
}
