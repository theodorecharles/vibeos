// Retain plain text for links that the desktop HTTP(S) reader cannot open.
// These are absolute HTTP(S) URLs after LibURL parsing and serialization.
#include <AK/CharacterTypes.h>
#include <AK/StringView.h>
#include <LibHTTP/Port.h>
#include "../../kernel/net/net.h"

extern "C" bool lady_link(const unsigned char* bytes, size_t len)
{
    if (!len || len >= WEB_URL_MAX) return false;
    StringView url(bytes, len);
    size_t prefix = 0;
    if (url.starts_with("https://"sv, CaseSensitivity::CaseInsensitive))
        prefix = 8;
    else if (url.starts_with("http://"sv, CaseSensitivity::CaseInsensitive))
        prefix = 7;
    else
        return false;

    size_t end = prefix;
    while (end < len && url[end] != '/' && url[end] != '?' && url[end] != '#')
        ++end;
    auto host = url.substring_view(prefix, end - prefix);
    for (size_t i = 0; i < host.length(); ++i) {
        if (host[i] == '@' || host[i] == '\\' || host[i] == ' ') return false;
        if (host[i] != ':') continue;
        if (!i || i + 1 == host.length()) return false;
        unsigned port = 0;
        for (++i; i < host.length(); ++i) {
            if (!is_ascii_digit(host[i])) return false;
            port = 10 * port + host[i] - '0';
            if (port > 65535) return false;
        }
        return !HTTP::is_bad_port(port);
    }
    return !host.is_empty();
}
