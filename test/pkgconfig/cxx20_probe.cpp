// Does this compiler, asked for C++20, report C++20? GCC before 10 and Clang before 10 build -std=c++2a but report a
// __cplusplus below 202002L, which would make the cxx20 consumer's assertion meaningless there.
#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG >= 202002L, "no C++20");
#else
static_assert(__cplusplus >= 202002L, "no C++20");
#endif
int main() { return 0; }
