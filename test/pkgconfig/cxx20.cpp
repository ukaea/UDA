// Built as C++20 with the flags pkg_check_modules() takes from the uda-cpp module: the module must not lower the standard.
// "Above C++17" rather than >= 202002L: GCC 8 to 10 report 201709L for -std=c++2a, and a stray -std=c++17 reports
// 201703L, so this still fails if the module pulls the consumer back.
#include <UDA.hpp>
#include <cstdio>

#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG > 201703L, "uda-cpp pkg-config flags lowered the consumer below C++20");
#else
static_assert(__cplusplus > 201703L, "uda-cpp pkg-config flags lowered the consumer below C++20");
#endif

int main()
{
    std::printf("C++ standard %ld\n", static_cast<long>(__cplusplus));
    return 0;
}
