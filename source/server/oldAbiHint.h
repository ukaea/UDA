#ifndef UDA_SERVER_OLD_ABI_HINT_H
#define UDA_SERVER_OLD_ABI_HINT_H

#include <cctype>
#include <string>

// Since 2.10 the ABI version is part of the name of UDA's core shared libraries (libuda_client.so.2.10,
// libuda_client.2.10.dylib). A plugin built against an older UDA still asks the loader for the old SONAME
// (libuda_client.so.2, libuda_client.2.dylib), which is no longer installed, so its dlopen() fails naming it.
//
// uda_names_pre_2_10_library() says whether a dlopen() error text reports exactly that: one of the core libraries by
// its old name, as a whole word (not libuda_client.so.2.10 or libuda_client.so.20), and not the plugin's own path.
inline bool uda_names_pre_2_10_library(const char* errmsg, const char* plugin_path = nullptr)
{
    if (errmsg == nullptr) {
        return false;
    }
    const std::string msg = errmsg;
    const std::string own = plugin_path != nullptr ? plugin_path : "";
    auto word_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; };

    for (const char* prefix : {"libuda_", "libfatuda_"}) {
        const bool fat = prefix[3] == 'f';
        for (auto pos = msg.find(prefix); pos != std::string::npos; pos = msg.find(prefix, pos + 1)) {
            if (pos > 0 && word_char(msg[pos - 1])) {
                continue;   // the tail of a longer name
            }
            auto end = pos;
            while (end < msg.size() && word_char(msg[end])) {
                ++end;
            }
            const std::string token = msg.substr(pos, end - pos);
            // the plugin's own file is not a UDA library, whatever it is called
            if (!own.empty() && own.size() >= token.size() &&
                own.compare(own.size() - token.size(), token.size(), token) == 0) {
                continue;
            }
            for (const char* stem : {"client", "client2", "cpp", "plugins", "plugins_legacy", "server", "server2",
                                     "serialisation"}) {
                if (fat && stem[0] != 'c') {
                    continue;   // the fat variants are client, client2 and cpp only
                }
                const std::string base = std::string(prefix) + stem;
                if (token == base + ".so.2" || token == base + ".2.dylib") {
                    return true;
                }
            }
        }
    }
    return false;
}

#endif
