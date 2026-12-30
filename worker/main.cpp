// SPDX-License-Identifier: GPL-3.0-or-later
// What Waldrich Store asks for as an ordinary person: updates, what a change would do, and the work with Flatpak and firmware.
#include "worker.h"
#include "json.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <openssl/evp.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

using namespace Arch;

std::string runtime()
{
    const char *folder = getenv("XDG_RUNTIME_DIR");
    return std::string(folder && *folder == '/' ? folder : "/nonexistent") + "/waldrich-store";
}

std::string sum(const std::string &text)
{
    unsigned char bytes[EVP_MAX_MD_SIZE];
    unsigned size = 0;
    EVP_Digest(text.data(), text.size(), bytes, &size, EVP_sha256(), nullptr);
    std::string out;
    for (unsigned i = 0; i < size; ++i) {
        out += "0123456789abcdef"[bytes[i] >> 4];
        out += "0123456789abcdef"[bytes[i] & 15];
    }
    return out;
}

std::string digestOf(const std::vector<Change> &changes)
{
    std::vector<std::string> lines;
    for (const Change &one : changes)
        lines.push_back(one.action + ' ' + one.name + ' ' + one.version + ' ' + one.repo + ' ' + one.sum + ' ' + one.text + '\n');
    std::sort(lines.begin(), lines.end());
    std::string all;
    for (const std::string &line : lines)
        all += line;
    return sum(all);
}

namespace
{
const char *configuration() // another one only for the tests: what runs as root never looks at this
{
    const char *file = getenv("WALDRICH_STORE_PACMAN_CONF");
    return file && *file == '/' ? file : "/etc/pacman.conf";
}

std::string cache()
{
    const char *folder = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    std::string out = folder && *folder == '/' ? folder : std::string(home ? home : "/nonexistent") + "/.cache";
    mkdir(out.c_str(), 0700);
    out += "/waldrich-store";
    mkdir(out.c_str(), 0700);
    return out + "/arch";
}

struct Turn { // one at a time with the copy of the databases. What ended badly left its lock there
    int file = -1;
    Turn(const std::string &folder, bool wanted = true)
    {
        if (!wanted)
            return;
        mkdir(folder.c_str(), 0755);
        file = open((folder + "/turn").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (file >= 0 && flock(file, LOCK_EX) == 0)
            unlink((folder + "/db.lck").c_str());
    }
    ~Turn() { if (file >= 0) close(file); }
    Turn(const Turn &) = delete;
};

std::string changes(const std::vector<Change> &all)
{
    std::vector<std::string> out;
    for (const Change &one : all)
        out.push_back(Json::object({{"name", Json::text(one.name)}, {"version", Json::text(one.version)}, {"old", Json::text(one.old)}, {"repo", Json::text(one.repo)}, {"download", Json::number(one.download)}, {"restart", Json::yes(one.restart)}}));
    return Json::array(out);
}

// What was changed since the computer started and only works after a restart
std::vector<std::string> waiting(Session &session, const Conf &conf)
{
    std::vector<std::string> out;
    int64_t boot = 0;
    std::ifstream stat("/proc/stat");
    for (std::string line; std::getline(stat, line);)
        if (line.starts_with("btime "))
            boot = atoll(line.c_str() + 6);
    if (boot && session.handle())
        for (alpm_list_t *i = alpm_db_get_pkgcache(alpm_get_localdb(session.handle())); i; i = i->next) {
            auto *one = static_cast<alpm_pkg_t *>(i->data);
            if (needsRestart(alpm_pkg_get_name(one)) && alpm_pkg_get_installdate(one) > boot)
                out.push_back(alpm_pkg_get_name(one));
        }
    utsname system{};
    // the kernel that runs is gone: modules can't be loaded any more
    if (uname(&system) == 0 && access((conf.root + "usr/lib/modules").c_str(), F_OK) == 0 && access((conf.root + "usr/lib/modules/" + system.release).c_str(), F_OK) != 0 && std::none_of(out.begin(), out.end(), [](const std::string &one) { return one.starts_with("linux"); }))
        out.push_back("linux");
    return out;
}

std::string arch(bool online)
{
    Conf conf;
    if (!Conf::read(conf, configuration()))
        return Json::object({{"problem", Json::text("config")}});
    const std::string folder = cache();
    const Turn turn(folder);
    std::string problem;
    if (!copy(conf, folder))
        problem = "copy";
    std::vector<std::string> more;
    if (online && problem.empty()) {
        Session session(conf, folder);
        if (!session.refresh() && !session.problems().empty()) {
            problem = session.problems().front().code;
            more = session.problems().front().items;
        }
    }
    Session session(conf, problem == "copy" ? conf.db : folder); // read again: the databases may be new
    std::vector<std::string> foreign;
    for (const std::string &name : session.foreign()) {
        alpm_pkg_t *one = alpm_db_get_pkg(alpm_get_localdb(session.handle()), name.c_str());
        foreign.push_back(Json::object({{"name", Json::text(name)}, {"version", Json::text(alpm_pkg_get_version(one))}}));
    }
    const Lock held = lock(conf);
    std::string interrupted;
    std::getline(std::ifstream("/var/lib/waldrich-store/current"), interrupted);
    // the last full upgrade: news older than it were there to be read
    int64_t last = 0;
    std::ifstream log(conf.log);
    for (std::string line; std::getline(log, line);)
        if (line.find("starting full system upgrade") != line.npos || line.find("waldrich-store: full upgrade") != line.npos) {
            tm when{};
            if (strptime(line.c_str(), "[%Y-%m-%dT%H:%M:%S%z]", &when))
                last = timegm(&when) - when.tm_gmtoff;
        }
    return Json::object({{"updates", changes(session.updates())}, {"held", changes(session.held())}, {"foreign", Json::array(foreign)}, {"leftovers", Json::texts(leftovers(conf))}, {"restart", Json::texts(waiting(session, conf))}, {"problem", Json::text(problem)}, {"details", Json::texts(more)}, {"last", Json::number(last)}, {"interrupted", Json::yes(!interrupted.empty() && !held.held)},
        {"lock", held.there ? Json::object({{"path", Json::text(held.path)}, {"since", Json::number(held.since)}, {"by", Json::text(held.by)}}) : "null"}});
}

std::string plan(const Words &words)
{
    Request request;
    Conf conf;
    Plan out;
    if (!Request::parse(words, request))
        out.problems.push_back({"request", {}});
    else if (!Conf::read(conf, configuration()))
        out.problems.push_back({"config", {configuration()}});
    else {
        const bool upgrade = request.kind == Request::Upgrade;
        const std::string folder = upgrade ? cache() : conf.db;
        const Turn turn(folder, upgrade);
        if (upgrade && !copy(conf, folder))
            out.problems.push_back({"other", {strerror(errno)}});
        else {
            Session session(conf, folder);
            if (upgrade && session.problems().empty())
                session.refresh();
            out = session.plan(request);
        }
    }
    return out.json();
}

template<typename F> void eachText(alpm_list_t *list, F &&f)
{
    for (alpm_list_t *i = list; i; i = i->next)
        f(static_cast<const char *>(i->data));
}
std::string str(const char *text) { return text ? text : ""; }

// Every package of the repositories and of this computer, one a line, with tabs between:
// repository (empty: in none), name, version, size of the download, size, installed version, asked for (1 or 0), installed at, licences, address, what it is
std::string packages()
{
    Conf conf;
    std::string out;
    if (!Conf::read(conf, configuration()))
        return out;
    const Session session(conf, conf.db);
    if (!session.handle())
        return out;
    alpm_db_t *local = alpm_get_localdb(session.handle());
    std::set<std::string> seen;
    const auto line = [&](alpm_pkg_t *one, const std::string &repo) {
        if (!seen.insert(alpm_pkg_get_name(one)).second)
            return; // the first repository wins, as for pacman
        alpm_pkg_t *mine = repo.empty() ? one : alpm_db_get_pkg(local, alpm_pkg_get_name(one));
        std::string licences;
        eachText(alpm_pkg_get_licenses(one), [&](const char *text) { licences += (licences.empty() ? "" : ", ") + str(text); });
        const std::string fields[] = {repo, str(alpm_pkg_get_name(one)), str(alpm_pkg_get_version(one)), std::to_string(repo.empty() ? 0 : alpm_pkg_get_size(one)), std::to_string(alpm_pkg_get_isize(one)), mine ? str(alpm_pkg_get_version(mine)) : "", mine && alpm_pkg_get_reason(mine) == ALPM_PKG_REASON_EXPLICIT ? "1" : "0", mine ? std::to_string(alpm_pkg_get_installdate(mine)) : "0", licences, str(alpm_pkg_get_url(one)), str(alpm_pkg_get_desc(one))};
        for (const std::string &field : fields) {
            for (const char c : field)
                out += static_cast<unsigned char>(c) < ' ' ? ' ' : c;
            out += '\t';
        }
        out.back() = '\n';
    };
    for (alpm_list_t *i = alpm_get_syncdbs(session.handle()); i; i = i->next)
        for (alpm_list_t *j = alpm_db_get_pkgcache(static_cast<alpm_db_t *>(i->data)); j; j = j->next)
            line(static_cast<alpm_pkg_t *>(j->data), alpm_db_get_name(static_cast<alpm_db_t *>(i->data)));
    for (alpm_list_t *j = alpm_db_get_pkgcache(local); j; j = j->next)
        line(static_cast<alpm_pkg_t *>(j->data), "");
    return out;
}

std::string package(const std::string &name)
{
    Conf conf;
    if (!isName(name) || !Conf::read(conf, configuration()))
        return "{}";
    const Session session(conf, conf.db);
    if (!session.handle())
        return "{}";
    alpm_db_t *local = alpm_get_localdb(session.handle());
    alpm_pkg_t *mine = alpm_db_get_pkg(local, name.c_str()), *one = nullptr;
    for (alpm_list_t *i = alpm_get_syncdbs(session.handle()); i && !one; i = i->next)
        one = alpm_db_get_pkg(static_cast<alpm_db_t *>(i->data), name.c_str());
    if (!one)
        one = mine;
    if (!one)
        return "{}";
    std::vector<std::string> depends, optional, needs;
    for (alpm_list_t *i = alpm_pkg_get_depends(one); i; i = i->next) {
        char *text = alpm_dep_compute_string(static_cast<alpm_depend_t *>(i->data));
        depends.push_back(str(text));
        free(text);
    }
    for (alpm_list_t *i = alpm_pkg_get_optdepends(one); i; i = i->next) {
        const auto *dep = static_cast<alpm_depend_t *>(i->data);
        optional.push_back(Json::object({{"name", Json::text(str(dep->name))}, {"text", Json::text(str(dep->desc))}, {"there", Json::yes(alpm_find_satisfier(alpm_db_get_pkgcache(local), dep->name))}}));
    }
    if (mine) {
        alpm_list_t *all = alpm_pkg_compute_requiredby(mine);
        eachText(all, [&](const char *text) { needs.push_back(text); });
        FREELIST(all);
    }
    return Json::object({{"name", Json::text(name)}, {"depends", Json::texts(depends)}, {"optional", Json::array(optional)}, {"needed", Json::texts(needs)}, {"packager", Json::text(str(alpm_pkg_get_packager(one)))}, {"built", Json::number(alpm_pkg_get_builddate(one))}});
}
}

int main(int argc, char *argv[])
{
    if (geteuid() == 0 && !getenv("WALDRICH_STORE_PACMAN_CONF")) {
        fputs("waldrich-store-worker doesn't run as root.\n", stderr);
        return 1;
    }
    umask(022);
    const Words words(argv + std::min(argc, 2), argv + argc);
    const std::string what = argc > 1 ? argv[1] : "";
    const auto has = [&](const char *word) { return std::find(words.begin(), words.end(), word) != words.end(); };
    std::string out;
    if (what == "updates") { // online: asks the mirrors and Flathub. all: also the descriptions of apps and firmware. A name of a source: only that one
        const bool each = !has("arch") && !has("flatpak") && !has("firmware"), online = has("online");
        out = Json::object({{"arch", each || has("arch") ? arch(online) : "null"}, {"flatpak", online && (each || has("flatpak")) ? Flat::updates(has("all")) : "null"}, {"firmware", online && (each || has("firmware")) ? Firmware::updates(has("all")) : "null"}, {"online", Json::yes(online)}, {"at", Json::number(time(nullptr))}});
    } else if (what == "packages") {
        const std::string all = packages();
        return fwrite(all.data(), 1, all.size(), stdout) == all.size() ? 0 : 1;
    } else if (what == "package" && words.size() == 1)
        out = package(words[0]);
    else if (what == "plan")
        out = plan(words);
    else if (what == "flatpak-list")
        out = Flat::list();
    else if (what == "flatpak-about")
        out = Flat::about(words);
    else if (what == "flatpak-plan")
        out = Flat::plan(words);
    else if (what == "flatpak-run" && words.size() > 2)
        return Flat::run(words[0], words[1], Words(words.begin() + 2, words.end()));
    else if (what == "firmware-plan" && words.size() == 2)
        out = Firmware::plan(words[0], words[1]);
    else if (what == "firmware-run" && words.size() == 4)
        return Firmware::run(words[0], words[1], words[2], words[3]);
    else {
        fputs("waldrich-store-worker is started by Waldrich Store.\n", stderr);
        return 2;
    }
    puts(out.c_str());
    return 0;
}
