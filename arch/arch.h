// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "report.h"

#include <alpm.h>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Arch packages, through the library of pacman: what a change would do, and the change itself. The window uses the first
// part as an ordinary person, the engine uses both as root. Neither works on a list that wasn't made here.
namespace Arch
{
struct Repo {
    std::string name;
    std::vector<std::string> servers, cacheServers;
    int signatures = ALPM_SIG_USE_DEFAULT, usage = 0;
};

// pacman.conf, as pacman itself reads it: pacman-conf (part of pacman) resolves its includes and defaults
struct Conf {
    std::string root, db, gpg, log, user;
    std::vector<std::string> cache, hooks, architectures, hold, ignore, ignoreGroups, noUpgrade, noExtract;
    std::vector<Repo> repos;
    int signatures = 0, localSignatures = 0, parallel = 1;
    bool syslog = false, noSandbox = false, noSandboxFiles = false, noSandboxCalls = false, noTimeout = false;
    static bool read(Conf &out, const std::string &file = "/etc/pacman.conf");
};

// Letters, digits and @._+- only, and no option or path can look like it
bool isName(std::string_view name);

struct Request {
    enum Kind { Install, Remove, Upgrade }; // Upgrade: everything, and these names too. There is no upgrade of a part
    Kind kind = Install;
    std::vector<std::string> names, picks, extras; // picks: who provides what several packages provide. extras: optional ones
    // install|remove|upgrade [NAME | pick:NAME | also:NAME]... Anything else isn't a request
    static bool parse(const std::vector<std::string> &words, Request &out);
    std::vector<std::string> words() const;
};

struct Problem {
    std::string code; // see the texts of the window (src/words.cpp)
    std::vector<std::string> items;
};

struct Change {
    std::string action; // install, update, downgrade, reinstall, remove
    std::string name, version, old, repo, sum, text;
    std::string why, by; // asked, extra, dependency, replaced, conflict, unneeded; and because of which package
    int64_t download = 0, disk = 0;
    bool restart = false, vital = false;
};

struct Choice {
    std::string need, chosen;
    std::vector<std::pair<std::string, std::string>> options; // name, what it is
};

struct Optional {
    std::string name, text, of;
};

struct Plan {
    std::vector<Change> changes;
    std::vector<Choice> choices;
    std::vector<Optional> optionals;
    std::vector<Problem> problems; // with any of these nothing can start
    int64_t download = 0, disk = 0, room = 0, boot = -1; // boot: what is free in /boot, when a kernel changes
    std::string digest; // of the changes: what was shown is what is done
    std::string json() const;
};

// How a transaction ended. changed: how many packages were really changed
struct Outcome {
    std::string result; // done, errors (done, but something in it failed), failed (nothing changed), broken (stopped halfway), stopped
    std::vector<Problem> problems;
    std::vector<std::string> errors, newer; // newer: .pacnew files
    int changed = 0, planned = 0;
    bool restart = false;
    std::string json() const;
};

bool needsRestart(std::string_view package);

// One handle of libalpm. db: the folder with the databases. To look: the real one, or a copy (see copy()). To change
// something: the real one and no link to it, as the library takes the lock of pacman there, and turns links on the way to its
// files into folders
class Session
{
public:
    Session(const Conf &conf, const std::string &db, bool changes = false, Report *report = nullptr);
    ~Session();
    Session(const Session &) = delete;
    alpm_handle_t *handle() const { return m_handle; }
    const std::vector<Problem> &problems() const { return m_problems; }

    bool refresh(); // asks the mirrors for the databases, only for a copy
    std::function<bool()> locked; // called by plan() once the lock is held and before a database is read
    std::function<void()> undo; // called after that, still with the lock, when nothing was changed in the end
    Plan plan(const Request &request); // and keeps the transaction for one of these:
    bool download(std::vector<Problem> &problems); // changes nothing but the cache of packages
    Outcome commit();
    void drop() { release(); } // the transaction, and the lock with it
    std::vector<Change> updates(); // what a full upgrade would bring, without its new dependencies
    std::vector<Change> held(); // newer in a repository, and told to stay in pacman.conf
    std::vector<std::string> foreign(); // installed, and in no repository

private:
    void ask(alpm_question_t *question);
    void happened(alpm_event_t *event);
    void loading(const char *file, alpm_download_event_type_t what, void *data);
    Problem failure(alpm_list_t *data);
    void release();
    bool ignored(alpm_pkg_t *package) const;

    Conf m_conf;
    std::string m_db;
    const bool m_changes;
    Report *m_report;
    alpm_handle_t *m_handle = nullptr;
    std::vector<Problem> m_problems;
    Request m_request;
    std::vector<Choice> m_choices;
    std::vector<Problem> m_asked; // questions that were answered with no
    std::vector<std::string> m_errors, m_newer;
    std::map<std::string, std::pair<int64_t, int64_t>> m_files;
    int64_t m_total = 0;
    int m_changed = 0, m_planned = 0;
    bool m_open = false, m_placed = false, m_restart = false, m_touched = false;
};

// Makes folder/sync and folder/local (a link to the real one), so that looking for updates never touches the real databases:
// new databases there without the packages are what breaks an Arch system later.
// exact: also when the copy is newer
bool copy(const Conf &conf, const std::string &folder, bool exact = false);
bool copyFile(const std::string &from, const std::string &to); // whole or not at all, and with its time
std::vector<std::string> list(const std::string &folder); // names in it, without . and ..

struct Lock {
    bool there = false, held = false; // held: a program that manages packages is running
    std::string path, by;
    int64_t since = 0;
};
Lock lock(const Conf &conf, const std::string &proc = "/proc");
std::vector<std::string> leftovers(const Conf &conf); // .pacnew and .pacsave files that wait for somebody
}
