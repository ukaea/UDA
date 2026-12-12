// uda::Array over data that is not aligned for its type, as packed structure members are.
// Run under -fsanitize=undefined to catch a typed load through the misaligned pointer.

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <string>
#include <vector>

#include <wrappers/c++/array.hpp>
#include <wrappers/c++/dim.hpp>

TEST_CASE( "Array::as reads misaligned data", "[cpp][array]" )
{
    const std::vector<double> values = { 1.5, -2.25, 3.0, 1.0e10 };

    // One byte in, so every double is misaligned.
    std::vector<unsigned char> buffer(values.size() * sizeof(double) + 1);
    std::memcpy(buffer.data() + 1, values.data(), values.size() * sizeof(double));
    auto* misaligned = reinterpret_cast<double*>(buffer.data() + 1);

    std::vector<int> coordinate = { 0, 1, 2, 3 };
    std::vector<uda::Dim> dims;
    dims.emplace_back(uda::Dim(static_cast<uda::dim_type>(0), coordinate.data(), coordinate.size(), "", ""));

    uda::Array array(misaligned, dims);

    REQUIRE( array.size() == values.size() );
    REQUIRE( array.as<double>() == values );
}

// Array::as<T> is also used for element types that are not trivially copyable.
TEST_CASE( "Array::as copies std::string elements", "[cpp][array]" )
{
    // Longer than any small-string buffer, so a bytewise copy would share the heap storage.
    std::vector<std::string> strings = { std::string(64, 'a'), std::string(100, 'b'), "short" };

    std::vector<int> coordinate = { 0, 1, 2 };
    std::vector<uda::Dim> dims;
    dims.emplace_back(uda::Dim(static_cast<uda::dim_type>(0), coordinate.data(), coordinate.size(), "", ""));

    uda::Array array(strings.data(), dims);

    std::vector<std::string> copy = array.as<std::string>();
    REQUIRE( copy == strings );
    REQUIRE( copy[0].data() != strings[0].data() );
}
