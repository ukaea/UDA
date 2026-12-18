#ifndef UDA_PLUGINS_UTILS_H
#define UDA_PLUGINS_UTILS_H

#include <clientserver/export.h>
#include <clientserver/udaDiagnostics.h>
#include <plugins/pluginStructs.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// Downloadable paths come from UDA_DOWNLOADABLE_PATHS (':'-separated, ';' on Windows), or the legacy ';'-separated
// UDA_ALLOWED_PATHS. Unset or empty rejects every path. Errors are recorded on, and diagnostics logged through, the
// given plugin interface: "Bad Path Provided <path>" for a rejected path, "Provided File Path Not Found!" for a path
// that does not exist.

/**
 * Returns 0 if clients may download expanded_path, otherwise records an error on plugin_interface and returns it.
 * This checks the name only: if the file is then opened by name, a symlink swapped in between the check and the
 * open can redirect it. Use udaOpenDownloadableFile() to read the file.
 */
LIBRARY_API int udaCheckAllowedPath(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* expanded_path);

/**
 * Opens a downloadable regular file for binary reading. The check applies to the file actually opened (on Linux and
 * macOS), so a symlink swapped in after the check cannot redirect the read. On success returns 0 and sets *file,
 * which the caller closes; otherwise records an error on plugin_interface, returns it and sets *file to NULL.
 */
LIBRARY_API int udaOpenDownloadableFile(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* expanded_path,
                                        FILE** file);

/**
 * As udaOpenDownloadableFile() for a path that was expanded from the one the client sent (environment variables in it
 * replaced): the file opened is expanded_path, but a refusal reports requested_path, as the client wrote it, so that
 * the client is not told the server-side name. The server log may still show the expanded path.
 */
LIBRARY_API int udaOpenDownloadableFileForRequest(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* expanded_path,
                                                  const char* requested_path, FILE** file);

/**
 * Legacy form of udaCheckAllowedPath(), kept for existing plugin binaries. It returns the same codes but its error
 * details and log messages are dropped (libuda_plugins has no error stack or logger of its own), so the client only
 * sees the server's generic "Request failed with error code N" message.
 */
UDA_PLUGIN_DEPRECATED("use udaCheckAllowedPath(plugin_interface, ...)")
LIBRARY_API int check_allowed_path(const char* expanded_path);

#ifdef __cplusplus
}
#endif

#endif // UDA_PLUGINS_UTILS_H
