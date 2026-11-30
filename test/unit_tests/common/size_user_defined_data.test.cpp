#include <catch2/catch_test_macros.hpp>

#include <cstddef>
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
