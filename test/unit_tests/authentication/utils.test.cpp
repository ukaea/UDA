// Tests for the OpenSSL helpers in authentication/utils.cpp

#include <catch2/catch_test_macros.hpp>

#include <authentication/utils.h>

#include <openssl/asn1.h>

#include <memory>
#include <string>

namespace {

using Asn1Time = std::unique_ptr<ASN1_TIME, decltype(&ASN1_TIME_free)>;

} // namespace

TEST_CASE( "to_string(ASN1_TIME) prints a certificate time", "[authentication][utils]" )
{
    Asn1Time time(ASN1_TIME_set(nullptr, 0), ASN1_TIME_free); // the epoch
    REQUIRE( time != nullptr );

    const std::string text = to_string(time.get());

    CHECK( text.find("1970") != std::string::npos );
    CHECK( text.size() < X509_STRING_SIZE );
}

TEST_CASE( "to_string(ASN1_TIME) of a time that does not parse returns text and does not overrun", "[authentication][utils]" )
{
    Asn1Time time(ASN1_TIME_new(), ASN1_TIME_free); // an empty time: not a valid UTCTime or GeneralizedTime
    REQUIRE( time != nullptr );

    const std::string text = to_string(time.get());

    CHECK( text.size() < X509_STRING_SIZE );
}

TEST_CASE( "to_string(ASN1_TIME) of no time is empty", "[authentication][utils]" )
{
    // ASN1_TIME_print dereferences its argument
    CHECK( to_string(nullptr).empty() );
}
