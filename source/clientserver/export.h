#ifndef UDA_CLIENTSERVER_EXPORT_H
#define UDA_CLIENTSERVER_EXPORT_H

// LIBRARY_API marks the symbols of the core UDA libraries that consumers call.
//   UDA_STATIC      static client: the symbols are linked directly, so no decoration.
//   UDA_EXPORT      defined when building the core libraries: export from the DLL.
//   otherwise       import from the DLL (Windows); no decoration on Unix.

#if defined(UDA_STATIC)
#  define LIBRARY_API
#elif defined(_WIN32)
#  ifdef UDA_EXPORT
#    define LIBRARY_API __declspec(dllexport)
#  else
#    define LIBRARY_API __declspec(dllimport)
#  endif
#else
#  define LIBRARY_API
#endif

// Marks a separately built plugin's entry point without changing imports of the core API.
#if defined(_WIN32)
#  define UDA_PLUGIN_API __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#  define UDA_PLUGIN_API __attribute__((visibility("default")))
#else
#  define UDA_PLUGIN_API
#endif

// The library-global error stack and logger (addIdamError(), UDA_LOG, ...) and the helper forms that report through
// them (makeRequestData(), printDataBlock(), ...) are declared only where code can use them: not in the plugin
// support library (UDA_COMMON_BUILD), which has no such state, nor in plugins that have opted out of the deprecated
// plugin API (UDA_NO_LEGACY_PLUGIN_API).
#if defined(UDA_COMMON_BUILD) || defined(UDA_NO_LEGACY_PLUGIN_API)
#  define UDA_NO_GLOBAL_DIAGNOSTICS
#endif

// Marks the deprecated plugin API (provided to plugins by libuda_plugins_legacy, to be removed in 3.0). Only active
// when a plugin asks for the warnings with UDA_PLUGIN_DEPRECATION_WARNINGS, so existing plugins (and the client and
// server, which still use these functions themselves) build unchanged, including with -Werror.
#if defined(UDA_PLUGIN_DEPRECATION_WARNINGS) && (defined(__GNUC__) || defined(__clang__))
#  define UDA_PLUGIN_DEPRECATED(MSG) __attribute__((deprecated(MSG)))
#elif defined(UDA_PLUGIN_DEPRECATION_WARNINGS) && defined(_MSC_VER)
#  define UDA_PLUGIN_DEPRECATED(MSG) __declspec(deprecated(MSG))
#else
#  define UDA_PLUGIN_DEPRECATED(MSG)
#endif

#endif // UDA_CLIENTSERVER_EXPORT_H
