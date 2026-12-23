#include "utils.h"
#include "pathList.h"

#include <vector>
#include <logging/logging.h>
#include <clientserver/errorLog.h>

#include "udaPlugin.h"

#include <boost/algorithm/string.hpp>
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

#ifndef _WIN32
#  include <fcntl.h>
#  include <sys/param.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace filesystem = std::filesystem;

// Diagnostics are logged through, and errors recorded on, the plugin interface passed in: libuda_plugins has no
// error stack or logger of its own (see clientserver/udaDiagnostics.h).

namespace {

// True if path is root itself or lies beneath it. Compares whole path components, so /data does not contain /data2.
bool path_is_within(const filesystem::path& path, const filesystem::path& root)
{
    auto mismatch = std::mismatch(root.begin(), root.end(), path.begin(), path.end());
    return mismatch.first == root.end();
}

struct PathList {
    std::string value;
    char separator;
};

// UDA_DOWNLOADABLE_PATHS, falling back to its legacy name UDA_ALLOWED_PATHS when unset or empty. The new name uses
// the platform's path-list separator, as the Landlock lists and PATH do; the legacy name keeps its ';'.
PathList downloadable_paths(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    const char* value = std::getenv("UDA_DOWNLOADABLE_PATHS");
    const char* legacy = std::getenv("UDA_ALLOWED_PATHS");
    const bool have_value = value != nullptr && value[0] != '\0';
    const bool have_legacy = legacy != nullptr && legacy[0] != '\0';
    if (have_value && have_legacy && std::strcmp(value, legacy) != 0) {
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_WARN,
                       "UDA_ALLOWED_PATHS is ignored because UDA_DOWNLOADABLE_PATHS is set\n");
    }
    if (have_value) {
        if (uda::plugins::path_list_separator != ';' && std::strchr(value, ';') != nullptr) {
            UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_WARN,
                           "UDA_DOWNLOADABLE_PATHS contains ';': entries are separated by '%c' "
                           "(only the legacy UDA_ALLOWED_PATHS uses ';')\n", uda::plugins::path_list_separator);
        }
        return {value, uda::plugins::path_list_separator};
    }
    return {have_legacy ? legacy : "", ';'};
}

#if defined(__linux__) || defined(__APPLE__)
#  define UDA_HAVE_OPENED_PATH 1
// Where the file open on fd actually is, as the kernel resolved it at open: no symlinks or "..". Empty if the
// platform cannot say, in which case the caller must not trust the file.
std::string opened_path(int fd)
{
#  if defined(__linux__)
    std::error_code error;
    const auto path = filesystem::read_symlink("/proc/self/fd/" + std::to_string(fd), error);
    return error ? std::string{} : path.string();
#  else
    char buffer[MAXPATHLEN];
    return fcntl(fd, F_GETPATH, buffer) == 0 ? std::string{buffer} : std::string{};
#  endif
}
#endif

// What the client is told about a refused path is requested_path, as the client wrote it: never the expanded name
int reject_path(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* requested_path, const PathList& path_list)
{
    if (path_list.value.empty()) {
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_WARN,
                       "UDA_DOWNLOADABLE_PATHS (or legacy UDA_ALLOWED_PATHS) not set or empty, rejecting all paths\n");
    }
    std::string error_msg("Bad Path Provided " + std::string(requested_path));
    UDA_PLUGIN_RAISE_ERROR(plugin_interface, error_msg.c_str());
}

bool path_in_list(IDAM_PLUGIN_INTERFACE* plugin_interface, const std::string& canonical_path,
                  const PathList& path_list)
{
    const UDA_DIAGNOSTICS diag = udaPluginDiagnostics(plugin_interface);
    return uda::plugins::path_in_list(canonical_path, path_list.value, path_list.separator, &diag);
}

// Resolves expanded_path (symlinks and "..") into full_path and checks it against the downloadable list.
// This checks the name only; see udaOpenDownloadableFile for why that is weaker than checking an opened file.
int resolve_downloadable_path(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* expanded_path,
                              const char* requested_path, const PathList& path_list, std::string& full_path)
{
    try {
        full_path = filesystem::canonical(expanded_path).string();
    } catch (filesystem::filesystem_error& e) {
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "Filepath [%s] not found! Error: %s\n", expanded_path,
                       e.what());
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Provided File Path Not Found!");
    }
    if (!path_in_list(plugin_interface, full_path, path_list)) {
        return reject_path(plugin_interface, requested_path, path_list);
    }
    return 0;
}

// A throwaway (zeroed, version 1) interface for the legacy entry points: no host log sink, and its records are discarded
std::unique_ptr<IDAM_PLUGIN_INTERFACE> legacy_interface()
{
    auto plugin_interface = std::make_unique<IDAM_PLUGIN_INTERFACE>();
    plugin_interface->interfaceVersion = 1;
    return plugin_interface;
}

} // namespace

bool uda::plugins::path_in_list(const std::string& canonical_path, const std::string& path_list, char separator,
                                const UDA_DIAGNOSTICS* diag)
{
    std::vector<std::string> entries;
    boost::split(entries, path_list, [separator](char c) { return c == separator; });
    const filesystem::path path{canonical_path};
    for (auto& entry : entries) {
        boost::trim(entry);
        if (entry.empty()) {
            continue; // e.g. a trailing separator: an empty prefix would otherwise match every path
        }
        const filesystem::path entry_path{entry};
        if (!entry_path.is_absolute()) {
            UDA_DIAG_LOG(diag, UDA_LOG_WARN, "Ignoring relative downloadable path entry [%s]\n", entry.c_str());
            continue;
        }
        // Resolve symlinks and "..", as the requested path already has been, so the comparison is like for like.
        std::error_code error;
        const auto root = filesystem::canonical(entry_path, error);
        if (error) {
            UDA_DIAG_LOG(diag, UDA_LOG_WARN, "Ignoring downloadable path entry [%s]: %s\n", entry.c_str(),
                         error.message().c_str());
            continue;
        }
        if (path_is_within(path, root)) {
            return true;
        }
    }
    return false;
}

int udaCheckAllowedPath(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* expanded_path)
{
    if (expanded_path == nullptr) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Provided File Path Not Found!");
    }
    std::string full_path;
    return resolve_downloadable_path(plugin_interface, expanded_path, expanded_path,
                                     downloadable_paths(plugin_interface), full_path);
}

int udaOpenDownloadableFile(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* expanded_path, FILE** file)
{
    return udaOpenDownloadableFileForRequest(plugin_interface, expanded_path, expanded_path, file);
}

int udaOpenDownloadableFileForRequest(IDAM_PLUGIN_INTERFACE* plugin_interface, const char* expanded_path,
                                      const char* requested_path, FILE** file)
{
    *file = nullptr;
    if (expanded_path == nullptr || requested_path == nullptr) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Provided File Path Not Found!");
    }
    const PathList path_list = downloadable_paths(plugin_interface);

    // Check the resolved name first, so the server never opens anything outside the list or anything but a
    // regular file: opening a device can have side effects (e.g. a tape rewind) even if it is rejected afterwards.
    std::string full_path;
    const int rc = resolve_downloadable_path(plugin_interface, expanded_path, requested_path, path_list, full_path);
    if (rc != 0) {
        return rc;
    }
    std::error_code status_error;
    if (!filesystem::is_regular_file(full_path, status_error)) {
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Provided File Path is not a Regular File");
    }

#ifdef _WIN32
    // Open the checked, resolved name, not the name as given. Windows cannot report where an open file is, so a
    // symlink swapped into a downloadable directory between the check and the open can still redirect the read.
    *file = fopen(full_path.c_str(), "rb");
    if (*file == nullptr) {
        UDA_PLUGIN_ADD_SYS_ERROR(plugin_interface, errno, "");
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Unable to Open the File for Read Access");
    }
    return 0;
#else
    // Open the resolved name. O_NOFOLLOW rejects a symlink swapped in as the final component since the check, and
    // O_NONBLOCK stops a FIFO swapped in from blocking the open.
    const int fd = open(full_path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) {
        const int error = errno;
        UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_DEBUG, "Unable to open [%s]: %s\n", expanded_path,
                       std::strerror(error));
        if (error == ENOENT || error == ENOTDIR) {
            UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Provided File Path Not Found!");
        }
        UDA_PLUGIN_ADD_SYS_ERROR(plugin_interface, error, "");
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Unable to Open the File for Read Access");
    }

#  ifdef UDA_HAVE_OPENED_PATH
    // Check where the opened file really is: a directory swapped for a symlink between the check and the open could
    // otherwise redirect the read anywhere the server can read.
    const std::string real_path = opened_path(fd);
    if (real_path.empty() || !path_in_list(plugin_interface, real_path, path_list)) {
        if (real_path.empty()) {
            UDA_PLUGIN_LOG(plugin_interface, UDA_LOG_ERROR, "Unable to determine where [%s] was opened from\n",
                           expanded_path);
        }
        close(fd);
        return reject_path(plugin_interface, requested_path, path_list);
    }
#  endif

    // Something other than a regular file may have been swapped in since the check.
    struct stat status = {};
    if (fstat(fd, &status) != 0 || !S_ISREG(status.st_mode)) {
        close(fd);
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Provided File Path is not a Regular File");
    }
    const int flags = fcntl(fd, F_GETFL);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    }

    *file = fdopen(fd, "rb");
    if (*file == nullptr) {
        UDA_PLUGIN_ADD_SYS_ERROR(plugin_interface, errno, "");
        close(fd);
        UDA_PLUGIN_RAISE_ERROR(plugin_interface, "Unable to Open the File for Read Access");
    }
    return 0;
#endif
}

// Legacy form, kept so existing plugin binaries still load: a failure still returns its code, and the server
// reports it with its generic fallback message. Use udaCheckAllowedPath() for detail.
int check_allowed_path(const char* expanded_path)
{
    return udaCheckAllowedPath(legacy_interface().get(), expanded_path);
}
