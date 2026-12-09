#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <clientserver/initStructs.h>
#include <clientserver/udaStructs.h>
#include <clientserver/udaTypes.h>
#include <structures/sizeUserDefinedData.h>
#include <structures/struct.h>

namespace {

struct Inner {
    int n;
    float* arr;
};

struct Leaf {
    double* values;
    char* label;
    Leaf* next;
};

struct Root {
    int a;
    Inner inner;        // inline sub-structure holding a pointer
    Inner* inners;      // pointer to an array of sub-structures
    char fixed[16];     // inline fixed length data
    Leaf* leaves;       // cyclic linked list
};

COMPOUNDFIELD make_field(const char* name, const char* type, int atomictype, int offset, int size, int count,
                         int pointer, int rank = 0)
{
    COMPOUNDFIELD field;
    initCompoundField(&field);
    strcpy(field.name, name);
    strcpy(field.type, type);
    field.atomictype = atomictype;
    field.offset = offset;
    field.size = size;
    field.count = count;
    field.pointer = pointer;
    field.rank = rank;
    return field;
}

USERDEFINEDTYPE make_type(const char* name, int size)
{
    USERDEFINEDTYPE udt;
    initUserDefinedType(&udt);
    strcpy(udt.name, name);
    udt.size = size;
    return udt;
}

struct Fixture {
    LOGMALLOCLIST logmalloclist = {};
    USERDEFINEDTYPELIST typelist = {};
    Root* root = nullptr;

    Fixture()
    {
        initLogMallocList(&logmalloclist);
        initUserDefinedTypeList(&typelist);

        auto inner = make_type("Inner", sizeof(Inner));
        addCompoundField(&inner, make_field("n", "int", UDA_TYPE_INT, offsetof(Inner, n), sizeof(int), 1, 0));
        addCompoundField(&inner, make_field("arr", "float", UDA_TYPE_FLOAT, offsetof(Inner, arr), sizeof(float*), 1, 1));
        addUserDefinedType(&typelist, inner);

        auto leaf = make_type("Leaf", sizeof(Leaf));
        addCompoundField(&leaf, make_field("values", "double", UDA_TYPE_DOUBLE, offsetof(Leaf, values),
                                           sizeof(double*), 1, 1));
        addCompoundField(&leaf, make_field("label", "STRING", UDA_TYPE_STRING, offsetof(Leaf, label),
                                           sizeof(char*), 1, 1));
        addCompoundField(&leaf, make_field("next", "Leaf", UDA_TYPE_UNKNOWN, offsetof(Leaf, next), sizeof(Leaf*), 1, 1));
        addUserDefinedType(&typelist, leaf);

        auto rootType = make_type("Root", sizeof(Root));
        addCompoundField(&rootType, make_field("a", "int", UDA_TYPE_INT, offsetof(Root, a), sizeof(int), 1, 0));
        addCompoundField(&rootType, make_field("inner", "Inner", UDA_TYPE_UNKNOWN, offsetof(Root, inner),
                                               sizeof(Inner), 1, 0));
        addCompoundField(&rootType, make_field("inners", "Inner", UDA_TYPE_UNKNOWN, offsetof(Root, inners),
                                               sizeof(Inner*), 1, 1));
        addCompoundField(&rootType, make_field("fixed", "char", UDA_TYPE_CHAR, offsetof(Root, fixed), 16, 16, 0, 1));
        addCompoundField(&rootType, make_field("leaves", "Leaf", UDA_TYPE_UNKNOWN, offsetof(Root, leaves),
                                               sizeof(Leaf*), 1, 1));
        addUserDefinedType(&typelist, rootType);

        root = (Root*)calloc(1, sizeof(Root));
        addMalloc(&logmalloclist, root, 1, sizeof(Root), "Root");

        root->inner.arr = (float*)calloc(5, sizeof(float));
        addMalloc(&logmalloclist, root->inner.arr, 5, sizeof(float), "float");

        root->inners = (Inner*)calloc(2, sizeof(Inner));
        addMalloc(&logmalloclist, root->inners, 2, sizeof(Inner), "Inner");
        root->inners[0].arr = (float*)calloc(3, sizeof(float));
        addMalloc(&logmalloclist, root->inners[0].arr, 3, sizeof(float), "float");

        auto leaf1 = (Leaf*)calloc(1, sizeof(Leaf));
        auto leaf2 = (Leaf*)calloc(1, sizeof(Leaf));
        addMalloc(&logmalloclist, leaf1, 1, sizeof(Leaf), "Leaf");
        addMalloc(&logmalloclist, leaf2, 1, sizeof(Leaf), "Leaf");
        leaf1->values = (double*)calloc(4, sizeof(double));
        addMalloc(&logmalloclist, leaf1->values, 4, sizeof(double), "double");
        leaf1->label = strdup("hello");
        addMalloc(&logmalloclist, leaf1->label, 6, sizeof(char), "STRING");
        leaf1->next = leaf2;
        leaf2->next = leaf1;        // cycle
        root->leaves = leaf1;
    }

    ~Fixture()
    {
        freeMallocLogList(&logmalloclist);      // frees every logged heap allocation
        freeUserDefinedTypeList(&typelist);
    }

    USERDEFINEDTYPE* root_type() { return findUserDefinedType(&typelist, "Root", 0); }

    static size_t expected()
    {
        return sizeof(Root)
               + 5 * sizeof(float)              // root->inner.arr
               + 2 * sizeof(Inner)              // root->inners
               + 3 * sizeof(float)              // root->inners[0].arr
               + 2 * sizeof(Leaf)               // leaf1, leaf2 (each once despite the cycle)
               + 4 * sizeof(double)             // leaf1->values
               + 6;                             // leaf1->label
    }
};

} // namespace

TEST_CASE("Structured data size counts all reachable heap data once", "[size]")
{
    Fixture f;
    size_t size = udaSizeOfUserDefinedData(&f.logmalloclist, &f.typelist, f.root_type(), f.root, 1);
    REQUIRE(size == Fixture::expected());
}

TEST_CASE("Structured data size falls back to data_n when the root is not logged", "[size]")
{
    Fixture f;
    Root stack_root = *f.root;      // same children, but the root itself is not in the malloc log
    size_t size = udaSizeOfUserDefinedData(&f.logmalloclist, &f.typelist, f.root_type(), &stack_root, 1);
    REQUIRE(size == Fixture::expected());
}

TEST_CASE("Structured data size is zero without the logs", "[size]")
{
    Fixture f;
    REQUIRE(udaSizeOfUserDefinedData(nullptr, &f.typelist, f.root_type(), f.root, 1) == 0);
    REQUIRE(udaSizeOfUserDefinedData(&f.logmalloclist, nullptr, f.root_type(), f.root, 1) == 0);
    REQUIRE(udaSizeOfUserDefinedData(&f.logmalloclist, &f.typelist, f.root_type(), nullptr, 1) == 0);
}

TEST_CASE("countDataBlockSize2 adds structured data to the data block size", "[size]")
{
    Fixture f;

    DATA_BLOCK data_block;
    initDataBlock(&data_block);
    data_block.data_type = UDA_TYPE_COMPOUND;
    data_block.data_n = 1;
    data_block.data = (char*)f.root;
    data_block.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block.opaque_block = f.root_type();
    data_block.opaque_count = 1;

    CLIENT_BLOCK client_block;
    initClientBlock(&client_block, 0, "");

    unsigned int base = countDataBlockSize(&data_block, &client_block);
    REQUIRE(base == sizeof(DATA_BLOCK));        // the original bug: structured payload not counted
    REQUIRE(countDataBlockSize2(&data_block, &client_block, nullptr, nullptr) == base);
    REQUIRE(countDataBlockSize2(&data_block, &client_block, &f.logmalloclist, &f.typelist)
            == base + Fixture::expected());

    DATA_BLOCK_LIST list;
    list.count = 1;
    list.data = &data_block;
    REQUIRE(countDataBlockListSize2(&list, &client_block, &f.logmalloclist, &f.typelist)
            == base + Fixture::expected());
}

namespace {

struct Node {
    int value;
    Node* next;
    double* shared;
};

struct Pair {
    double* first;
    double* second;      // the same allocation as first
};

struct NodeFixture {
    LOGMALLOCLIST logmalloclist = {};
    USERDEFINEDTYPELIST typelist = {};

    NodeFixture()
    {
        initLogMallocList(&logmalloclist);
        initUserDefinedTypeList(&typelist);

        auto node = make_type("Node", sizeof(Node));
        addCompoundField(&node, make_field("value", "int", UDA_TYPE_INT, offsetof(Node, value), sizeof(int), 1, 0));
        addCompoundField(&node, make_field("next", "Node", UDA_TYPE_UNKNOWN, offsetof(Node, next), sizeof(Node*), 1, 1));
        addCompoundField(&node, make_field("shared", "double", UDA_TYPE_DOUBLE, offsetof(Node, shared),
                                           sizeof(double*), 1, 1));
        addUserDefinedType(&typelist, node);

        auto pair = make_type("Pair", sizeof(Pair));
        addCompoundField(&pair, make_field("first", "double", UDA_TYPE_DOUBLE, offsetof(Pair, first),
                                           sizeof(double*), 1, 1));
        addCompoundField(&pair, make_field("second", "double", UDA_TYPE_DOUBLE, offsetof(Pair, second),
                                           sizeof(double*), 1, 1));
        addUserDefinedType(&typelist, pair);
    }

    ~NodeFixture()
    {
        freeMallocLogList(&logmalloclist);
        freeUserDefinedTypeList(&typelist);
    }

    Node* make_node()
    {
        auto node = (Node*)calloc(1, sizeof(Node));
        addMalloc(&logmalloclist, node, 1, sizeof(Node), "Node");
        return node;
    }

    size_t size_of(const char* type, void* root)
    {
        return udaSizeOfUserDefinedData(&logmalloclist, &typelist, findUserDefinedType(&typelist, type, 0), root, 1);
    }
};

} // namespace

TEST_CASE("A cyclic structure is sized once per allocation and terminates", "[size]")
{
    NodeFixture f;
    Node* a = f.make_node();
    Node* b = f.make_node();
    Node* c = f.make_node();
    a->next = b;
    b->next = c;
    c->next = a;        // cycle back to the root
    REQUIRE(f.size_of("Node", a) == 3 * sizeof(Node));

    Node* self = f.make_node();
    self->next = self;  // self reference
    REQUIRE(f.size_of("Node", self) == sizeof(Node));
}

TEST_CASE("An allocation reached through several pointers is counted once", "[size]")
{
    NodeFixture f;
    auto values = (double*)calloc(10, sizeof(double));
    addMalloc(&f.logmalloclist, values, 10, sizeof(double), "double");

    auto pair = (Pair*)calloc(1, sizeof(Pair));
    addMalloc(&f.logmalloclist, pair, 1, sizeof(Pair), "Pair");
    pair->first = values;
    pair->second = values;
    REQUIRE(f.size_of("Pair", pair) == sizeof(Pair) + 10 * sizeof(double));

    // Shared by two nodes of a list
    Node* a = f.make_node();
    Node* b = f.make_node();
    a->next = b;
    a->shared = values;
    b->shared = values;
    REQUIRE(f.size_of("Node", a) == 2 * sizeof(Node) + 10 * sizeof(double));
}

TEST_CASE("A chain deeper than the recursion limit terminates with a partial count", "[size]")
{
    NodeFixture f;
    const int length = 4 * MAXRECURSIVEDEPTH;
    Node* head = f.make_node();
    Node* tail = head;
    for (int i = 1; i < length; ++i) {
        tail->next = f.make_node();
        tail = tail->next;
    }
    size_t size = f.size_of("Node", head);
    REQUIRE(size >= sizeof(Node));
    REQUIRE(size < length * sizeof(Node));      // the walk stops at MAXRECURSIVEDEPTH, as the encoder does
}

TEST_CASE("Sizes are computed in 64 bits and saturate at UINT_MAX", "[size]")
{
    DATA_BLOCK data_block;
    initDataBlock(&data_block);
    data_block.data_type = UDA_TYPE_DOUBLE;
    CLIENT_BLOCK client_block;
    initClientBlock(&client_block, 0, "");

    // Exactly 4 GiB of data: a 32 bit count wraps to 0 here
    data_block.data_n = 1 << 29;
    const unsigned long long four_gib = 1ull << 32;
    REQUIRE(countDataBlockSize64(&data_block, &client_block, nullptr, nullptr) == four_gib + sizeof(DATA_BLOCK));
    REQUIRE(countDataBlockSize(&data_block, &client_block) == UINT_MAX);

    data_block.data_n = INT_MAX;    // 16 GiB
    REQUIRE(countDataBlockSize64(&data_block, &client_block, nullptr, nullptr) ==
            8ull * INT_MAX + sizeof(DATA_BLOCK));
    REQUIRE(countDataBlockSize(&data_block, &client_block) == UINT_MAX);

    DATA_BLOCK_LIST list;
    list.count = 1;
    list.data = &data_block;
    REQUIRE(countDataBlockListSize(&list, &client_block) == UINT_MAX);

    REQUIRE(uda_saturate_uint(0) == 0);
    REQUIRE(uda_saturate_uint(UINT_MAX) == UINT_MAX);
    REQUIRE(uda_saturate_uint(1ull + UINT_MAX) == UINT_MAX);
}

// Hidden benchmark: run with "[.bench]". Cost of sizing a large structured reply (~1e5 logged allocations).
TEST_CASE("Size walk cost for a large structured reply", "[.bench]")
{
    LOGMALLOCLIST log = {};
    USERDEFINEDTYPELIST types = {};
    initLogMallocList(&log);
    initUserDefinedTypeList(&types);

    auto inner = make_type("Inner", sizeof(Inner));
    addCompoundField(&inner, make_field("n", "int", UDA_TYPE_INT, offsetof(Inner, n), sizeof(int), 1, 0));
    addCompoundField(&inner, make_field("arr", "float", UDA_TYPE_FLOAT, offsetof(Inner, arr), sizeof(float*), 1, 1));
    addUserDefinedType(&types, inner);
    auto holder = make_type("Holder", sizeof(Inner*));
    addCompoundField(&holder, make_field("items", "Inner", UDA_TYPE_UNKNOWN, 0, sizeof(Inner*), 1, 1));
    addUserDefinedType(&types, holder);

    const int n = 100000;
    auto root = (Inner**)calloc(1, sizeof(Inner*));
    addMalloc(&log, root, 1, sizeof(Inner*), "Holder");
    auto items = (Inner*)calloc(n, sizeof(Inner));
    addMalloc(&log, items, n, sizeof(Inner), "Inner");
    *root = items;
    for (int i = 0; i < n; ++i) {
        items[i].arr = (float*)calloc(8, sizeof(float));
        addMalloc(&log, items[i].arr, 8, sizeof(float), "float");
    }

    DATA_BLOCK data_block;
    initDataBlock(&data_block);
    data_block.data_type = UDA_TYPE_COMPOUND;
    data_block.data_n = 1;
    data_block.data = (char*)root;
    data_block.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block.opaque_block = findUserDefinedType(&types, "Holder", 0);
    CLIENT_BLOCK client_block;
    initClientBlock(&client_block, 0, "");

    using clock = std::chrono::steady_clock;
    const int reps = 20;
    unsigned long long total = 0;
    auto t0 = clock::now();
    for (int i = 0; i < reps; ++i) total += countDataBlockSize64(&data_block, &client_block, nullptr, nullptr);
    auto t1 = clock::now();
    for (int i = 0; i < reps; ++i) total += countDataBlockSize64(&data_block, &client_block, &log, &types);
    auto t2 = clock::now();
    auto ms = [](clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
    printf("log entries %d: plain count %.4f ms, with structured walk %.2f ms per call (%llu)\n", log.listcount,
           ms(t1 - t0) / reps, ms(t2 - t1) / reps, total);
    freeMallocLogList(&log);
    freeUserDefinedTypeList(&types);
}
