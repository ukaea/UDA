#ifndef UDA_CLIENTSERVER_LOGTEXT_H
#define UDA_CLIENTSERVER_LOGTEXT_H

#include <string>

namespace uda {

// A copy of `text` for one line of a log: each ASCII control character, line ends included, becomes a space. Every other
// byte is kept, so UTF-8 text stays as it is. Internal: not installed.
inline std::string logText(std::string text)
{
    for (char& c : text) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) {
            c = ' ';
        }
    }
    return text;
}

} // namespace uda

#endif // UDA_CLIENTSERVER_LOGTEXT_H
