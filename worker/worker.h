// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "arch.h"

// Everything of a kind is one line of JSON on the standard output, or the state file of a Report. A crash of a library takes
// this program with it, and not the window or the service.
using Words = std::vector<std::string>;

std::string runtime(); // $XDG_RUNTIME_DIR/waldrich-store
std::string sum(const std::string &text); // SHA-256
std::string digestOf(const std::vector<Arch::Change> &changes);

namespace Flat // Flatpak, by its own library. The system-wide apps are changed by its helper, which asks polkit itself
{
std::string list(); // {remotes, installed}
std::string updates(bool appstream); // appstream: the descriptions of the apps too, only when somebody asks
std::string about(const Words &words); // INSTALLATION REMOTE REF: sizes and permissions
// install INSTALLATION REMOTE REF | update INSTALLATION REF... | remove INSTALLATION REF... (none: the runtimes nobody uses)
std::string plan(const Words &words);
int run(const std::string &id, const std::string &digest, const Words &words);
}

namespace Firmware // fwupd
{
std::string updates(bool refresh);
std::string plan(const std::string &device, const std::string &version);
int run(const std::string &id, const std::string &digest, const std::string &device, const std::string &version);
}
