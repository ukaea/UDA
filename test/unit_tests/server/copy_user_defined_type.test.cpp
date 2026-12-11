// copyUserDefinedType (structures/structTypes.cpp) and copyUserDefinedTypeList (structures/struct.cpp) copy a type definition's image. A type with no
// image (count 0, null pointer: every type the server defines itself, TEST9 of the test plugin among them) must copy to
// a type with no image: memcpy of a null pointer is undefined behaviour even for 0 bytes, and aborts a server built with
// -fsanitize=undefined where the C library declares memcpy's arguments non-null (glibc).

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <cstring>
#include <string>

#include <structures/struct.h>

namespace {

USERDEFINEDTYPE make_type(const char* name, const char* image)
{
    USERDEFINEDTYPE type;
    initUserDefinedType(&type);
    strcpy(type.name, name);
    strcpy(type.source, "copy test");
    type.size = 16;
    type.idamclass = UDA_TYPE_COMPOUND;
    if (image != nullptr) {
        type.imagecount = (int)strlen(image) + 1;
        type.image = (char*)malloc(type.imagecount);
        memcpy(type.image, image, type.imagecount);
    }

    COMPOUNDFIELD field;
    initCompoundField(&field);
    strcpy(field.name, "v");
    strcpy(field.type, "int");
    field.atomictype = UDA_TYPE_INT;
    field.rank = 1;
    field.count = 4;
    field.shape = (int*)malloc(sizeof(int));
    field.shape[0] = 4;
    field.size = 4 * sizeof(int);
    addCompoundField(&type, field);
    return type;
}

void free_copy(USERDEFINEDTYPE& type)
{
    free(type.image);
    for (int i = 0; i < type.fieldcount; ++i) {
        free(type.compoundfield[i].shape);
    }
    free(type.compoundfield);
}

} // namespace

TEST_CASE( "A type with no image copies to a type with no image", "[copy_udt]" )
{
    USERDEFINEDTYPE old = make_type("NOIMAGE", nullptr);
    REQUIRE( old.image == nullptr );
    REQUIRE( old.imagecount == 0 );

    USERDEFINEDTYPE copy;
    copyUserDefinedType(&old, &copy);

    REQUIRE( copy.image == nullptr );
    REQUIRE( copy.imagecount == 0 );
    REQUIRE( std::string(copy.name) == "NOIMAGE" );
    REQUIRE( copy.size == old.size );
    REQUIRE( copy.fieldcount == 1 );
    REQUIRE( copy.compoundfield != old.compoundfield );          // deep copies
    REQUIRE( copy.compoundfield[0].shape != old.compoundfield[0].shape );
    REQUIRE( copy.compoundfield[0].shape[0] == 4 );

    free_copy(copy);
    free_copy(old);
}

TEST_CASE( "A type with an image copies the image", "[copy_udt]" )
{
    USERDEFINEDTYPE old = make_type("WITHIMAGE", "struct WITHIMAGE { int v[4]; };");
    USERDEFINEDTYPE copy;
    copyUserDefinedType(&old, &copy);

    REQUIRE( copy.imagecount == old.imagecount );
    REQUIRE( copy.image != nullptr );
    REQUIRE( copy.image != old.image );
    REQUIRE( memcmp(copy.image, old.image, old.imagecount) == 0 );

    free_copy(copy);
    free_copy(old);
}

TEST_CASE( "A type list copies types with and without an image", "[copy_udt]" )
{
    USERDEFINEDTYPELIST source;
    initUserDefinedTypeList(&source);
    addUserDefinedType(&source, make_type("NOIMAGE", nullptr));
    addUserDefinedType(&source, make_type("WITHIMAGE", "struct WITHIMAGE { int v[4]; };"));

    USERDEFINEDTYPELIST* copy = nullptr;
    copyUserDefinedTypeList(&copy, &source);
    REQUIRE( copy != nullptr );
    REQUIRE( copy->listCount == 2 );

    REQUIRE( copy->userdefinedtype[0].image == nullptr );
    REQUIRE( copy->userdefinedtype[0].imagecount == 0 );
    REQUIRE( copy->userdefinedtype[1].imagecount == source.userdefinedtype[1].imagecount );
    REQUIRE( copy->userdefinedtype[1].image != source.userdefinedtype[1].image );
    REQUIRE( memcmp(copy->userdefinedtype[1].image, source.userdefinedtype[1].image,
                    source.userdefinedtype[1].imagecount) == 0 );

    for (int i = 0; i < 2; ++i) {
        free_copy(copy->userdefinedtype[i]);
        free_copy(source.userdefinedtype[i]);
    }
    free(copy->userdefinedtype);
    free(copy);
    free(source.userdefinedtype);
}
