// SPDX-License-Identifier: GPL-3.0-or-later
#include "json.h"

#include <cstdio>

namespace
{
// how many bytes the character at i has, 0 when it isn't valid UTF-8
size_t whole(std::string_view s, size_t i)
{
    const unsigned char c = s[i];
    const size_t n = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
    if (!n || i + n > s.size())
        return 0;
    uint32_t code = n == 1 ? c : c & (0xff >> (n + 1));
    for (size_t k = 1; k < n; ++k) {
        if ((s[i + k] & 0xc0) != 0x80)
            return 0;
        code = code << 6 | (s[i + k] & 0x3f);
    }
    return (n == 3 && (code < 0x800 || (code >= 0xd800 && code < 0xe000))) || (n == 4 && (code < 0x10000 || code > 0x10ffff)) ? 0 : n;
}
}

std::string Json::text(std::string_view s)
{
    std::string out = "\"";
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = s[i];
        if (c == '"' || c == '\\') {
            out += '\\';
            out += char(c);
            ++i;
        } else if (c < 0x20) {
            char code[8];
            snprintf(code, sizeof code, "\\u%04x", c);
            out += code;
            ++i;
        } else if (const size_t n = whole(s, i)) {
            out.append(s, i, n);
            i += n;
        } else {
            out += '?';
            ++i;
        }
    }
    return out + '"';
}

std::string Json::object(const std::vector<std::pair<const char *, std::string>> &all)
{
    std::string out = "{";
    for (const auto &[key, value] : all)
        out += (out.size() > 1 ? "," : "") + text(key) + ':' + value;
    return out + '}';
}

std::string Json::array(const std::vector<std::string> &all)
{
    std::string out = "[";
    for (const std::string &one : all)
        out += (out.size() > 1 ? "," : "") + one;
    return out + ']';
}

std::string Json::texts(const std::vector<std::string> &all)
{
    std::vector<std::string> out;
    for (const std::string &one : all)
        out.push_back(text(one));
    return array(out);
}
