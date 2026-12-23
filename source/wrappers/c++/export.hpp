#ifndef UDA_CXX_EXPORT_HPP
#define UDA_CXX_EXPORT_HPP

// UDA_CXX_API marks the C++ wrapper's public classes. It depends on how the wrapper is built:
//   UDA_CXX_STATIC  static wrapper archive: no decoration.
//   UDA_CXX_SHARED  standalone shared wrapper: export from its DLL when UDA_CXX_EXPORT is set,
//                   import otherwise (Windows). Unix needs no decoration.
//   otherwise       in-tree build: follows the core LIBRARY_API.

// The wrapper's public headers use C++17 (std::optional, ...). Say so plainly rather than failing deep in a header.
// MSVC reports __cplusplus as 199711L unless /Zc:__cplusplus is given, so it is read from _MSVC_LANG.
#if defined(_MSVC_LANG) ? (_MSVC_LANG < 201703L) : (__cplusplus < 201703L)
#  error "The UDA C++ wrapper requires C++17 or later: compile with -std=c++17 or later (pkg-config users must add it themselves: -std=c++$(pkg-config --variable=cxx_std uda-cpp); the standalone wrapper's CMake package sets it)"
#endif

#include <clientserver/export.h>

// Standalone builds link to a separate core library, so its DLL annotations
// must be independent of those on the wrapper.
#if defined(UDA_CXX_STATIC)
#  define UDA_CXX_API
#elif defined(_WIN32) && defined(UDA_CXX_SHARED)
#  if defined(UDA_CXX_EXPORT)
#    define UDA_CXX_API __declspec(dllexport)
#  else
#    define UDA_CXX_API __declspec(dllimport)
#  endif
#else
#  define UDA_CXX_API LIBRARY_API
#endif

#endif
