// Built as C++20 with the flags pkg_check_modules() takes from the uda-cpp module: the module must not lower the standard.
#include <UDA.hpp>
#include <cstdio>

#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG >= 202002L, "uda-cpp pkg-config flags lowered the consumer below C++20");
#else
static_assert(__cplusplus >= 202002L, "uda-cpp pkg-config flags lowered the consumer below C++20");
#endif

int main()
{
    std::printf("C++ standard %ld\n", static_cast<long>(__cplusplus));
    return 0;
}
