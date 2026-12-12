#ifndef UDA_PLUGINS_PATHLIST_H
#define UDA_PLUGINS_PATHLIST_H

// Internal to the plugin support library; not installed. The public download-path API is in utils.h.

#include <clientserver/export.h>
#include <clientserver/udaDiagnostics.h>

#include <string>

namespace uda {
namespace plugins {

// Separates UDA_DOWNLOADABLE_PATHS entries: ':' as in PATH and the Landlock lists, or ';' on Windows, where ':'
// appears in drive letters. The legacy UDA_ALLOWED_PATHS always uses ';'.
#ifdef _WIN32
constexpr char path_list_separator = ';';
#else
constexpr char path_list_separator = ':';
#endif

// True if canonical_path is one of the entries in path_list or lies beneath one (whole path components only).
// Entries are trimmed and resolved with filesystem::canonical; empty, relative and nonexistent entries are skipped,
// with a warning logged through diag (if given).
LIBRARY_API bool path_in_list(const std::string& canonical_path, const std::string& path_list,
                              char separator = path_list_separator, const UDA_DIAGNOSTICS* diag = nullptr);

} // namespace plugins
} // namespace uda

#endif // UDA_PLUGINS_PATHLIST_H
