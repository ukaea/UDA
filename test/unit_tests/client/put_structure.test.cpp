// A put of a structure with a field that has no encoding is refused before anything is sent: the field would be left out
// with no error. No server is needed: the puts that are not refused fail to connect, which is another error.
#include <catch2/catch_test_macros.hpp>

#include <client/accAPI.h>
#include <client/udaClient.h>
#include <client/udaPutAPI.h>
#include <clientserver/initStructs.h>
#include <structures/struct.h>

#include <cstdlib>
#include <cstring>
#include <string>

namespace {

struct Env {
    Env()
    {
        setenv("UDA_HOST", "127.0.0.1", 1);
        setenv("UDA_PORT", "1", 1); // refused
        setenv("UDA_MAX_SOCKET_DELAY", "0", 1);
        setenv("UDA_MAX_SOCKET_ATTEMPTS", "1", 1);
        setenv("UDA_LOG_LEVEL", "NONE", 1);
    }
} env;

void add_field(USERDEFINEDTYPE* type, const char* name, const char* field_type, int atomic_type, int pointer)
{
    COMPOUNDFIELD field;
    initCompoundField(&field);
    std::strcpy(field.name, name);
    std::strcpy(field.type, field_type);
    field.atomictype = atomic_type;
    field.pointer = pointer;
    field.count = 1;
    field.size = sizeof(double);
    addCompoundField(type, field);
}

// The error of a put of a structure with a field of the type, itself or in a structure that it holds
std::string put_error(const char* field_type, int atomic_type, int pointer, bool nested, bool list)
{
    USERDEFINEDTYPELIST* types = nullptr;
    getInitialUserDefinedTypeList(&types);
    USERDEFINEDTYPE inner;
    initUserDefinedType(&inner);
    std::strcpy(inner.name, "INNER");
    add_field(&inner, "next", "INNER", UDA_TYPE_UNKNOWN, 1); // a linked list
    add_field(&inner, "value", field_type, atomic_type, pointer);
    addUserDefinedType(types, inner);
    USERDEFINEDTYPE outer;
    initUserDefinedType(&outer);
    std::strcpy(outer.name, "OUTER");
    add_field(&outer, "inner", "INNER", UDA_TYPE_UNKNOWN, 0);
    addUserDefinedType(types, outer);
    setUserDefinedTypeList(types);

    double data[8] = {};
    PUTDATA_BLOCK block;
    initIdamPutDataBlock(&block);
    block.data_type = UDA_TYPE_COMPOUND;
    block.data = reinterpret_cast<char*>(data);
    block.opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    block.opaque_count = 1;
    block.opaque_block = findUserDefinedType(types, nested ? "OUTER" : "INNER", 0);
    PUTDATA_BLOCK_LIST blocks;
    initPutDataBlockList(&blocks);
    blocks.blockCount = 1;
    blocks.putDataBlock = &block;

    const int handle = list ? idamPutListAPI("TESTPLUGIN::putecho()", &blocks) : idamPutAPI("TESTPLUGIN::putecho()", &block);
    REQUIRE(handle < 0);
    std::string message = getIdamErrorMsg(handle);
    setUserDefinedTypeList(nullptr);
    freeUserDefinedTypeList(types);
    free(types);
    return message;
}

} // namespace

TEST_CASE("a put of a structure with a field that cannot be sent is refused with the type of the field", "[put][client]")
{
    struct Case { const char* name; int type; bool sent; };
    for (const Case field : {Case{"long", UDA_TYPE_LONG, false}, Case{"unsigned long", UDA_TYPE_UNSIGNED_LONG, false},
                             Case{"COMPLEX", UDA_TYPE_COMPLEX, false}, Case{"DCOMPLEX", UDA_TYPE_DCOMPLEX, false},
                             Case{"undefined_type", UDA_TYPE_UNKNOWN, false}, Case{"char", UDA_TYPE_CHAR, true},
                             Case{"unsigned char", UDA_TYPE_UNSIGNED_CHAR, true}, Case{"short", UDA_TYPE_SHORT, true},
                             Case{"unsigned short", UDA_TYPE_UNSIGNED_SHORT, true}, Case{"int", UDA_TYPE_INT, true},
                             Case{"unsigned int", UDA_TYPE_UNSIGNED_INT, true}, Case{"long long", UDA_TYPE_LONG64, true},
#ifdef __APPLE__
                             Case{"unsigned long long", UDA_TYPE_UNSIGNED_LONG64, false},
#else
                             Case{"unsigned long long", UDA_TYPE_UNSIGNED_LONG64, true},
#endif
                             Case{"float", UDA_TYPE_FLOAT, true}, Case{"double", UDA_TYPE_DOUBLE, true},
                             Case{"STRING", UDA_TYPE_STRING, true}}) {
        for (const int pointer : {0, 1}) {
            for (const bool nested : {false, true}) {
                for (const bool list : {false, true}) {
                    const std::string message = put_error(field.name, field.type, pointer, nested, list);
                    INFO(field.name << " pointer " << pointer << " nested " << nested << " list " << list << ": " << message);
                    const bool refused = message.find(std::string("a field of type ") + field.name + " cannot be sent") != std::string::npos;
                    CHECK(refused == !field.sent);
                }
            }
        }
    }
    CHECK(put_error("void", UDA_TYPE_VOID, 1, false, false).find("cannot be sent") == std::string::npos);
}
