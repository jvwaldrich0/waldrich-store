// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Writes JSON, for the parts without Qt. Text that isn't UTF-8 becomes '?', so the reader always gets something valid.
namespace Json
{
std::string text(std::string_view text);
inline std::string number(int64_t n) { return std::to_string(n); }
inline std::string yes(bool on) { return on ? "true" : "false"; }
std::string object(const std::vector<std::pair<const char *, std::string>> &all); // the values are JSON already
std::string array(const std::vector<std::string> &all);
std::string texts(const std::vector<std::string> &all);
}
