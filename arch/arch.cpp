// SPDX-License-Identifier: GPL-3.0-or-later
#include "arch.h"
#include "json.h"

#include <libintl.h>
#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <fstream>
#include <functional>
#include <glob.h>
#include <memory>
#include <openssl/evp.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
template<typename T, typename F> void each(alpm_list_t *list, F &&f)
{
    for (alpm_list_t *i = list; i; i = i->next)
        f(static_cast<T>(i->data));
}
std::string str(const char *text) { return text ? text : ""; }
std::string spelled(const alpm_depend_t *dep)
{
    const std::unique_ptr<char, void (*)(void *)> text(alpm_dep_compute_string(dep), free);
    std::string out = str(text.get());
    return out.substr(0, out.find(": ")); // without what it is for
}
bool has(const std::vector<std::string> &all, std::string_view one) { return std::find(all.begin(), all.end(), one) != all.end(); }

int64_t room(const std::string &path)
{
    struct statvfs s;
    return statvfs(path.c_str(), &s) == 0 ? int64_t(s.f_bavail) * int64_t(s.f_frsize) : -1;
}

std::string digest(std::vector<Arch::Change> changes)
{
    std::sort(changes.begin(), changes.end(), [](const auto &a, const auto &b) { return a.name < b.name; });
    std::string text;
    for (const Arch::Change &one : changes)
        text += one.action + ' ' + one.name + ' ' + one.old + ' ' + one.version + ' ' + one.repo + ' ' + one.sum + '\n';
    unsigned char sum[EVP_MAX_MD_SIZE];
    unsigned size = 0;
    if (EVP_Digest(text.data(), text.size(), sum, &size, EVP_sha256(), nullptr) != 1)
        return {};
    std::string out;
    for (unsigned i = 0; i < size; ++i) {
        char two[3];
        snprintf(two, sizeof two, "%02x", sum[i]);
        out += two;
    }
    return out;
}

// Parts of the desktop and of the start of the computer: going without them is possible, by who knows it
bool isVital(std::string_view name)
{
    static const char *const parts[] = {"linux", "linux-lts", "linux-zen", "linux-hardened", "linux-rt", "linux-rt-lts", "linux-firmware*", "*-ucode", "nvidia*", "mesa", "grub", "limine", "refind", "mkinitcpio", "dracut", "efibootmgr", "networkmanager", "iwd", "wpa_supplicant", "sddm", "plasma-login-manager", "gdm", "plasma-desktop", "plasma-workspace", "kwin", "kwin-x11", "gnome-shell", "xorg-server", "xorg-xwayland", "polkit", "sudo", "cryptsetup", "lvm2", "btrfs-progs", "e2fsprogs", "pipewire", "wireplumber"};
    return std::any_of(std::begin(parts), std::end(parts), [&](const char *part) { return fnmatch(part, std::string(name).c_str(), 0) == 0; });
}
// Nothing goes on without these, whatever pacman.conf says
const std::vector<std::string> &pillars()
{
    static const std::vector<std::string> all{"base", "systemd", "glibc", "pacman", "filesystem", "bash", "coreutils", "util-linux", "archlinux-keyring", "libalpm", "dbus"};
    return all;
}

void logged(void *context, alpm_loglevel_t level, const char *format, va_list arguments)
{
    if (!(level & (ALPM_LOG_ERROR | ALPM_LOG_WARNING)))
        return;
    char *text = nullptr;
    if (vasprintf(&text, format, arguments) < 0)
        return;
    std::string line = text;
    free(text);
    while (line.ends_with('\n'))
        line.pop_back();
    // A file that wasn't written whole is only a warning there. Who isn't root can't give files away, which is no error
    const bool part = !strcmp(format, dgettext("libalpm", "warning given when extracting %s (%s)\n")) && (geteuid() == 0 || line.find("Can't set user=") == line.npos);
    (*static_cast<std::function<void(const std::string &, bool)> *>(context))(line, part || (level & ALPM_LOG_ERROR));
}
}

namespace Arch
{
bool isName(std::string_view name)
{
    return !name.empty() && name.size() < 256 && name[0] != '-' && name[0] != '.' && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789@._+-") == name.npos;
}

bool Request::parse(const std::vector<std::string> &words, Request &out)
{
    out = {};
    if (words.empty() || words.size() > 2000)
        return false;
    if (words[0] == "install")
        out.kind = Install;
    else if (words[0] == "remove")
        out.kind = Remove;
    else if (words[0] == "upgrade")
        out.kind = Upgrade;
    else
        return false;
    for (size_t i = 1; i < words.size(); ++i) {
        const std::string &word = words[i];
        const bool pick = word.starts_with("pick:"), also = word.starts_with("also:");
        const std::string name = word.substr(pick || also ? 5 : 0);
        if (!isName(name) || ((pick || also) && out.kind == Remove))
            return false;
        (pick ? out.picks : also ? out.extras : out.names).push_back(name);
    }
    return out.kind == Upgrade || !out.names.empty();
}

std::vector<std::string> Request::words() const
{
    std::vector<std::string> out{kind == Install ? "install" : kind == Remove ? "remove" : "upgrade"};
    out.insert(out.end(), names.begin(), names.end());
    for (const std::string &one : picks)
        out.push_back("pick:" + one);
    for (const std::string &one : extras)
        out.push_back("also:" + one);
    return out;
}

bool needsRestart(std::string_view package)
{
    static const char *const parts[] = {"linux", "linux-lts", "linux-zen", "linux-hardened", "linux-rt", "linux-rt-lts", "linux-firmware*", "*-ucode", "systemd", "systemd-libs", "glibc", "nvidia*", "lib32-nvidia*", "mesa", "dbus", "dbus-broker", "cryptsetup"};
    return std::any_of(std::begin(parts), std::end(parts), [&](const char *part) { return fnmatch(part, std::string(package).c_str(), 0) == 0; }) && !package.ends_with("-docs") && !package.ends_with("-headers");
}

bool Conf::read(Conf &out, const std::string &file)
{
    out = {};
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0)
        return false;
    const std::string which = "--config=" + file;
    const char *const arguments[] = {"/usr/bin/pacman-conf", which.c_str(), nullptr}, *const environment[] = {"LC_ALL=C", "PATH=/usr/bin", nullptr};
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_adddup2(&files, ends[1], STDOUT_FILENO);
    pid_t child = 0;
    const int failed = posix_spawn(&child, arguments[0], &files, nullptr, const_cast<char *const *>(arguments), const_cast<char *const *>(environment));
    posix_spawn_file_actions_destroy(&files);
    close(ends[1]);
    std::string text;
    char block[8192];
    for (ssize_t n; (n = ::read(ends[0], block, sizeof block)) > 0 || (n < 0 && errno == EINTR);)
        if (n > 0)
            text.append(block, size_t(n));
    close(ends[0]);
    int status = 1;
    while (!failed && waitpid(child, &status, 0) < 0 && errno == EINTR) { }
    if (failed || status != 0)
        return false;

    const auto signatures = [](int &level, const std::string &word) {
        const bool database = word.starts_with("Database");
        const std::string what = word.substr(database ? 8 : 7);
        const int on = database ? ALPM_SIG_DATABASE : ALPM_SIG_PACKAGE, optional = database ? ALPM_SIG_DATABASE_OPTIONAL : ALPM_SIG_PACKAGE_OPTIONAL, trust = database ? ALPM_SIG_DATABASE_MARGINAL_OK | ALPM_SIG_DATABASE_UNKNOWN_OK : ALPM_SIG_PACKAGE_MARGINAL_OK | ALPM_SIG_PACKAGE_UNKNOWN_OK;
        if (level == ALPM_SIG_USE_DEFAULT)
            level = 0;
        if (what == "Never")
            level &= ~on;
        else if (what == "Optional")
            level |= on | optional;
        else if (what == "Required")
            level = (level | on) & ~optional;
        else if (what == "TrustAll")
            level |= trust;
        else if (what == "TrustedOnly")
            level &= ~trust;
    };
    Repo *repo = nullptr;
    for (size_t at = 0, end; at < text.size(); at = end + 1) {
        end = std::min(text.find('\n', at), text.size());
        const std::string line = text.substr(at, end - at);
        if (line.starts_with('[') && line.ends_with(']')) {
            const std::string name = line.substr(1, line.size() - 2);
            repo = name == "options" ? nullptr : &out.repos.emplace_back(Repo{name, {}, {}});
            continue;
        }
        const size_t sign = line.find(" = ");
        const std::string key = line.substr(0, sign), value = sign == line.npos ? "" : line.substr(sign + 3);
        if (repo) {
            if (key == "Server")
                repo->servers.push_back(value);
            else if (key == "CacheServer")
                repo->cacheServers.push_back(value);
            else if (key == "SigLevel")
                signatures(repo->signatures, value);
            else if (key == "Usage")
                repo->usage |= value == "All" ? ALPM_DB_USAGE_ALL : value == "Sync" ? ALPM_DB_USAGE_SYNC : value == "Search" ? ALPM_DB_USAGE_SEARCH : value == "Install" ? ALPM_DB_USAGE_INSTALL : value == "Upgrade" ? ALPM_DB_USAGE_UPGRADE : 0;
            continue;
        }
        std::string *one = key == "RootDir" ? &out.root : key == "DBPath" ? &out.db : key == "GPGDir" ? &out.gpg : key == "LogFile" ? &out.log : key == "DownloadUser" ? &out.user : nullptr;
        std::vector<std::string> *more = key == "CacheDir" ? &out.cache : key == "HookDir" ? &out.hooks : key == "Architecture" ? &out.architectures : key == "HoldPkg" ? &out.hold : key == "IgnorePkg" ? &out.ignore : key == "IgnoreGroup" ? &out.ignoreGroups : key == "NoUpgrade" ? &out.noUpgrade : key == "NoExtract" ? &out.noExtract : nullptr;
        bool *flag = key == "UseSyslog" ? &out.syslog : key == "DisableSandbox" ? &out.noSandbox : key == "DisableSandboxFilesystem" ? &out.noSandboxFiles : key == "DisableSandboxSyscalls" ? &out.noSandboxCalls : key == "DisableDownloadTimeout" ? &out.noTimeout : nullptr;
        if (one)
            *one = value;
        else if (more)
            more->push_back(value);
        else if (flag)
            *flag = true;
        else if (key == "SigLevel")
            signatures(out.signatures, value);
        else if (key == "LocalFileSigLevel")
            signatures(out.localSignatures, value);
        else if (key == "ParallelDownloads")
            out.parallel = std::clamp(atoi(value.c_str()), 1, 20);
    }
    for (std::string *folder : {&out.root, &out.db})
        if (!folder->ends_with('/'))
            *folder += '/';
    return out.root.starts_with('/') && out.db.starts_with('/') && !out.cache.empty() && !out.architectures.empty() && !out.repos.empty();
}

std::string Plan::json() const
{
    std::vector<std::string> all, choices_, optionals_, problems_;
    for (const Change &one : changes)
        all.push_back(Json::object({{"action", Json::text(one.action)}, {"name", Json::text(one.name)}, {"version", Json::text(one.version)}, {"old", Json::text(one.old)}, {"repo", Json::text(one.repo)}, {"text", Json::text(one.text)}, {"why", Json::text(one.why)}, {"by", Json::text(one.by)}, {"download", Json::number(one.download)}, {"disk", Json::number(one.disk)}, {"restart", Json::yes(one.restart)}, {"vital", Json::yes(one.vital)}}));
    for (const Choice &one : choices) {
        std::vector<std::string> options;
        for (const auto &[name, text] : one.options)
            options.push_back(Json::object({{"name", Json::text(name)}, {"text", Json::text(text)}}));
        choices_.push_back(Json::object({{"need", Json::text(one.need)}, {"chosen", Json::text(one.chosen)}, {"options", Json::array(options)}}));
    }
    for (const Optional &one : optionals)
        optionals_.push_back(Json::object({{"name", Json::text(one.name)}, {"text", Json::text(one.text)}, {"of", Json::text(one.of)}}));
    for (const Problem &one : problems)
        problems_.push_back(Json::object({{"code", Json::text(one.code)}, {"items", Json::texts(one.items)}}));
    return Json::object({{"changes", Json::array(all)}, {"choices", Json::array(choices_)}, {"optionals", Json::array(optionals_)}, {"problems", Json::array(problems_)}, {"download", Json::number(download)}, {"disk", Json::number(disk)}, {"room", Json::number(room)}, {"boot", Json::number(boot)}, {"digest", Json::text(digest)}});
}

std::string Outcome::json() const
{
    std::vector<std::string> all;
    for (const Problem &one : problems)
        all.push_back(Json::object({{"code", Json::text(one.code)}, {"items", Json::texts(one.items)}}));
    return Json::object({{"problems", Json::array(all)}, {"errors", Json::texts(errors)}, {"newer", Json::texts(newer)}, {"changed", Json::number(changed)}, {"planned", Json::number(planned)}, {"restart", Json::yes(restart)}});
}

// ---- One handle

Session::Session(const Conf &conf, const std::string &db, bool changes, Report *report)
    : m_conf(conf), m_db(db.ends_with('/') ? db : db + '/'), m_changes(changes), m_report(report)
{
    alpm_errno_t error = ALPM_ERR_OK;
    m_handle = alpm_initialize(conf.root.c_str(), m_db.c_str(), &error);
    if (!m_handle) {
        m_problems.push_back({"database", {alpm_strerror(error)}});
        return;
    }
    const auto all = [this](const std::vector<std::string> &values, int (*add)(alpm_handle_t *, const char *)) { for (const std::string &one : values) add(m_handle, one.c_str()); };
    all(conf.cache, alpm_option_add_cachedir);
    all(conf.hooks, alpm_option_add_hookdir);
    all(conf.architectures, alpm_option_add_architecture);
    all(conf.ignore, alpm_option_add_ignorepkg);
    all(conf.ignoreGroups, alpm_option_add_ignoregroup);
    all(conf.noUpgrade, alpm_option_add_noupgrade);
    all(conf.noExtract, alpm_option_add_noextract);
    alpm_option_set_logfile(m_handle, conf.log.c_str());
    alpm_option_set_gpgdir(m_handle, conf.gpg.c_str());
    alpm_option_set_usesyslog(m_handle, conf.syslog);
    alpm_option_set_checkspace(m_handle, 1); // always, also when pacman.conf doesn't ask for it
    alpm_option_set_parallel_downloads(m_handle, unsigned(conf.parallel));
    alpm_option_set_disable_dl_timeout(m_handle, conf.noTimeout);
    if (geteuid() == 0 && !conf.user.empty())
        alpm_option_set_sandboxuser(m_handle, conf.user.c_str());
    alpm_option_set_disable_sandbox_filesystem(m_handle, conf.noSandbox || conf.noSandboxFiles);
    alpm_option_set_disable_sandbox_syscalls(m_handle, conf.noSandbox || conf.noSandboxCalls);
    alpm_option_set_default_siglevel(m_handle, conf.signatures);
    alpm_option_set_local_file_siglevel(m_handle, conf.localSignatures);
    alpm_option_set_remote_file_siglevel(m_handle, conf.signatures);
    alpm_option_set_logcb(m_handle, logged, new std::function<void(const std::string &, bool)>([this](const std::string &line, bool error) {
        if (error)
            m_errors.push_back(line);
        if (m_report)
            m_report->log((error ? "error: " : "warning: ") + line);
    }));
    alpm_option_set_questioncb(m_handle, [](void *me, alpm_question_t *question) { static_cast<Session *>(me)->ask(question); }, this);
    alpm_option_set_eventcb(m_handle, [](void *me, alpm_event_t *event) { static_cast<Session *>(me)->happened(event); }, this);
    alpm_option_set_dlcb(m_handle, [](void *me, const char *file, alpm_download_event_type_t what, void *data) { static_cast<Session *>(me)->loading(file, what, data); }, this);
    alpm_option_set_progresscb(m_handle, [](void *me, alpm_progress_t what, const char *package, int percent, size_t many, size_t current) {
        if (auto *report = static_cast<Session *>(me)->m_report; report && what >= ALPM_PROGRESS_CONFLICTS_START)
            report->step("", percent, 100);
        else if (report)
            report->step(str(package), int64_t(current - 1) * 100 + percent, int64_t(many) * 100);
    }, this);
    for (const Repo &repo : conf.repos) {
        alpm_db_t *one = alpm_register_syncdb(m_handle, repo.name.c_str(), repo.signatures);
        if (!one) {
            m_problems.push_back({"database", {repo.name, alpm_strerror(alpm_errno(m_handle))}});
            continue;
        }
        alpm_db_set_usage(one, repo.usage ? repo.usage : ALPM_DB_USAGE_ALL);
        for (const std::string &server : repo.servers)
            alpm_db_add_server(one, server.c_str());
        for (const std::string &server : repo.cacheServers)
            alpm_db_add_cache_server(one, server.c_str());
    }
}

Session::~Session()
{
    release();
    if (!m_handle)
        return;
    auto *speak = static_cast<std::function<void(const std::string &, bool)> *>(alpm_option_get_logcb_ctx(m_handle));
    alpm_release(m_handle);
    delete speak;
}

void Session::release()
{
    if (m_open && m_placed && undo)
        undo(); // while the lock is still held
    if (m_open)
        alpm_trans_release(m_handle);
    m_open = m_placed = false;
}

bool Session::ignored(alpm_pkg_t *package) const { return alpm_pkg_should_ignore(m_handle, package); }

void Session::ask(alpm_question_t *question)
{
    switch (question->type) {
    case ALPM_QUESTION_SELECT_PROVIDER: {
        auto &q = question->select_provider;
        Choice choice{spelled(q.depend), "", {}};
        int at = 0, first = 0;
        bool found = false;
        each<alpm_pkg_t *>(q.providers, [&](alpm_pkg_t *one) {
            const std::string name = str(alpm_pkg_get_name(one));
            if (!found && has(m_request.picks, name)) {
                first = at;
                found = true;
            }
            choice.options.emplace_back(name, str(alpm_pkg_get_desc(one)));
            ++at;
        });
        q.use_index = first;
        if (size_t(first) < choice.options.size())
            choice.chosen = choice.options[size_t(first)].first;
        if (std::none_of(m_choices.begin(), m_choices.end(), [&](const Choice &one) { return one.need == choice.need; }))
            m_choices.push_back(choice);
        break;
    }
    case ALPM_QUESTION_REPLACE_PKG: // both are in the list that is shown
    case ALPM_QUESTION_CONFLICT_PKG:
        question->any.answer = 1;
        break;
    case ALPM_QUESTION_CORRUPTED_PKG: // the file goes, and the next try gets it again. The transaction fails all the same
        question->any.answer = 1;
        break;
    case ALPM_QUESTION_IMPORT_KEY: // whom to trust isn't for a click in a shop
        question->any.answer = 0;
        m_asked.push_back({"key", {str(question->import_key.uid), str(question->import_key.fingerprint)}});
        break;
    case ALPM_QUESTION_REMOVE_PKGS: // to go on without some packages would be an upgrade of a part. The error says what each of them misses
        question->any.answer = 0;
        break;
    case ALPM_QUESTION_INSTALL_IGNOREPKG:
        question->any.answer = 0;
        m_asked.push_back({"ignored", {str(alpm_pkg_get_name(question->install_ignorepkg.pkg))}});
        break;
    }
}

void Session::happened(alpm_event_t *event)
{
    const auto stage = [this](const char *name, bool stoppable) { if (m_report) m_report->stage(name, stoppable); };
    switch (event->type) {
    case ALPM_EVENT_PKG_RETRIEVE_START:
        m_files.clear();
        m_total = event->pkg_retrieve.total_size;
        stage("downloading", true);
        break;
    case ALPM_EVENT_INTEGRITY_START:
        stage("checking", !m_touched);
        break;
    case ALPM_EVENT_TRANSACTION_START:
        m_touched = true;
        stage("changing", false);
        break;
    case ALPM_EVENT_PACKAGE_OPERATION_START: {
        const auto &e = event->package_operation;
        alpm_pkg_t *one = e.newpkg ? e.newpkg : e.oldpkg;
        m_restart = m_restart || needsRestart(alpm_pkg_get_name(one));
        ++m_changed;
        if (m_report)
            m_report->log(str(e.operation == ALPM_PACKAGE_REMOVE ? "removing " : "installing ") + str(alpm_pkg_get_name(one)) + ' ' + str(alpm_pkg_get_version(one)));
        break;
    }
    case ALPM_EVENT_HOOK_START:
        if (event->hook.when == ALPM_HOOK_POST_TRANSACTION)
            stage("finishing", false);
        break;
    case ALPM_EVENT_HOOK_RUN_START: {
        const auto &e = event->hook_run;
        const std::string name = str(e.desc && *e.desc ? e.desc : e.name);
        if (m_report) {
            m_report->log(name);
            m_report->step(name, int64_t(e.position) - 1, int64_t(e.total));
        }
        break;
    }
    case ALPM_EVENT_SCRIPTLET_INFO:
        if (m_report)
            m_report->log(str(event->scriptlet_info.line));
        break;
    case ALPM_EVENT_PACNEW_CREATED:
        m_newer.push_back(str(event->pacnew_created.file) + ".pacnew");
        if (m_report)
            m_report->log("a new version of a file you changed: " + m_newer.back());
        break;
    default:
        break;
    }
}

void Session::loading(const char *file, alpm_download_event_type_t what, void *data)
{
    const std::string name = str(file);
    if (what == ALPM_DOWNLOAD_PROGRESS) {
        const auto *now = static_cast<alpm_download_event_progress_t *>(data);
        m_files[name] = {now->downloaded, now->total};
    } else if (what == ALPM_DOWNLOAD_COMPLETED) {
        const auto *now = static_cast<alpm_download_event_completed_t *>(data);
        m_files[name] = {now->total, now->total};
        if (now->result < 0) {
            if (m_report)
                m_report->log("could not download " + name);
            if (name.ends_with(".sig") && m_asked.empty()) // the package is there, and what proves whose it is isn't
                m_asked.push_back({"signature", {name}});
        }
    } else
        return;
    int64_t done = 0, total = 0;
    for (const auto &[one, size] : m_files)
        if (!one.ends_with(".sig")) {
            done += size.first;
            total += size.second;
        }
    if (m_report)
        m_report->step(name, done, std::max(total, m_total));
}

// What went wrong in the last call, in words that the window can explain
Problem Session::failure(alpm_list_t *data)
{
    Problem out;
    const alpm_errno_t error = alpm_errno(m_handle);
    switch (error) {
    case ALPM_ERR_UNSATISFIED_DEPS:
        out.code = m_request.kind == Request::Remove ? "needed" : "depends";
        each<alpm_depmissing_t *>(data, [&](alpm_depmissing_t *one) {
            char *wanted = alpm_dep_compute_string(one->depend);
            if (alpm_pkg_t *held = out.code == "depends" ? alpm_find_dbs_satisfier(m_handle, alpm_get_syncdbs(m_handle), wanted) : nullptr; held && ignored(held) && m_asked.empty()) // a source has it, and pacman.conf keeps it out
                m_asked.push_back({"ignored", {str(alpm_pkg_get_name(held))}});
            free(wanted);
            out.items.push_back(str(one->target) + '|' + spelled(one->depend) + '|' + str(one->causingpkg));
            alpm_depmissing_free(one);
        });
        break;
    case ALPM_ERR_CONFLICTING_DEPS:
        out.code = "conflict";
        each<alpm_conflict_t *>(data, [&](alpm_conflict_t *one) {
            out.items.push_back(str(alpm_pkg_get_name(one->package1)) + '|' + str(alpm_pkg_get_name(one->package2)));
            alpm_conflict_free(one);
        });
        break;
    case ALPM_ERR_FILE_CONFLICTS:
        out.code = "files";
        each<alpm_fileconflict_t *>(data, [&](alpm_fileconflict_t *one) {
            out.items.push_back(str(one->target) + '|' + str(one->file) + '|' + str(one->ctarget));
            alpm_fileconflict_free(one);
        });
        break;
    default:
        out.code = error == ALPM_ERR_DISK_SPACE ? "space" : error == ALPM_ERR_PKG_MISSING_SIG || error == ALPM_ERR_PKG_INVALID_SIG || error == ALPM_ERR_SIG_INVALID || error == ALPM_ERR_SIG_MISSING || error == ALPM_ERR_DB_INVALID_SIG ? "signature" : error == ALPM_ERR_PKG_INVALID || error == ALPM_ERR_PKG_INVALID_CHECKSUM ? "corrupt" : error == ALPM_ERR_RETRIEVE || error == ALPM_ERR_RETRIEVE_PREPARE || error == ALPM_ERR_LIBCURL || error == ALPM_ERR_SERVER_NONE || error == ALPM_ERR_EXTERNAL_DOWNLOAD ? "network" : error == ALPM_ERR_TRANS_HOOK_FAILED ? "hook" : error == ALPM_ERR_HANDLE_LOCK ? "busy" : error == ALPM_ERR_PKG_INVALID_ARCH ? "machine" : error == ALPM_ERR_DB_INVALID || error == ALPM_ERR_DB_NOT_FOUND || error == ALPM_ERR_DB_VERSION ? "database" : "other";
        each<char *>(data, [&](char *one) {
            out.items.push_back(str(one).substr(str(one).rfind('/') + 1));
            free(one);
        });
        if (out.items.empty())
            out.items.push_back(alpm_strerror(error));
    }
    alpm_list_free(data);
    if (m_asked.empty()) // the key isn't here, and couldn't be looked up either
        for (const std::string &line : m_errors)
            if (line.find("required key missing from keyring") != line.npos || line.find("could not be looked up remotely") != line.npos)
                out = {"key", {line}};
    if (!m_asked.empty()) // the question that was answered with no says it better
        out = m_asked.front();
    return out;
}

bool Session::refresh()
{
    if (!m_handle || !m_problems.empty())
        return false;
    m_errors.clear();
    if (alpm_db_update(m_handle, alpm_get_syncdbs(m_handle), 0) >= 0)
        return true;
    m_problems.push_back(failure(nullptr));
    if (!m_errors.empty())
        m_problems.back().items.push_back(m_errors.back());
    return false;
}

std::vector<Change> Session::updates()
{
    std::vector<Change> out;
    if (!m_handle)
        return out;
    each<alpm_pkg_t *>(alpm_db_get_pkgcache(alpm_get_localdb(m_handle)), [&](alpm_pkg_t *one) {
        alpm_pkg_t *next = alpm_sync_get_new_version(one, alpm_get_syncdbs(m_handle));
        if (!next || ignored(one) || ignored(next))
            return;
        Change change{"update", str(alpm_pkg_get_name(one)), str(alpm_pkg_get_version(next)), str(alpm_pkg_get_version(one)), str(alpm_db_get_name(alpm_pkg_get_db(next)))};
        change.download = alpm_pkg_get_size(next);
        change.restart = needsRestart(change.name);
        out.push_back(change);
    });
    return out;
}

std::vector<Change> Session::held()
{
    std::vector<Change> out;
    if (!m_handle)
        return out;
    each<alpm_pkg_t *>(alpm_db_get_pkgcache(alpm_get_localdb(m_handle)), [&](alpm_pkg_t *one) {
        alpm_pkg_t *next = alpm_sync_get_new_version(one, alpm_get_syncdbs(m_handle));
        if (next && (ignored(one) || ignored(next)))
            out.push_back({"held", str(alpm_pkg_get_name(one)), str(alpm_pkg_get_version(next)), str(alpm_pkg_get_version(one))});
    });
    return out;
}

std::vector<std::string> Session::foreign()
{
    std::vector<std::string> out;
    if (!m_handle)
        return out;
    each<alpm_pkg_t *>(alpm_db_get_pkgcache(alpm_get_localdb(m_handle)), [&](alpm_pkg_t *one) {
        for (alpm_list_t *i = alpm_get_syncdbs(m_handle); i; i = i->next)
            if (alpm_db_get_pkg(static_cast<alpm_db_t *>(i->data), alpm_pkg_get_name(one)))
                return;
        out.push_back(str(alpm_pkg_get_name(one)));
    });
    return out;
}

Plan Session::plan(const Request &request)
{
    Plan out;
    release();
    m_request = request;
    m_choices.clear();
    m_asked.clear();
    m_errors.clear();
    out.problems = m_problems;
    if (!m_handle)
        return out;
    const bool remove = request.kind == Request::Remove;
    if (alpm_trans_init(m_handle, (m_changes ? 0 : ALPM_TRANS_FLAG_NOLOCK) | (remove ? ALPM_TRANS_FLAG_RECURSE : 0)) != 0) {
        out.problems.push_back(failure(nullptr));
        return out;
    }
    m_open = true;
    if (locked) { // before the library reads any database
        m_placed = true;
        if (!locked()) {
            out.problems.push_back({"other", {strerror(errno)}});
            release();
            return out;
        }
    }
    alpm_db_t *local = alpm_get_localdb(m_handle);
    if (!remove)
        each<alpm_db_t *>(alpm_get_syncdbs(m_handle), [&](alpm_db_t *db) {
            if (alpm_db_get_valid(db) != 0 || !alpm_db_get_pkgcache(db))
                if (access((m_db + "sync/" + alpm_db_get_name(db) + ".db").c_str(), F_OK) != 0 || alpm_db_get_valid(db) != 0)
                    out.problems.push_back({"database", {str(alpm_db_get_name(db)), alpm_strerror(alpm_errno(m_handle))}});
        });
    if (!out.problems.empty()) {
        release();
        return out;
    }

    // The databases say that installed packages are old: what is new was built for the others that are new
    if (request.kind == Request::Install)
        if (const std::vector<Change> waiting = updates(); !waiting.empty()) {
            Problem problem{"partial", {}};
            for (const Change &one : waiting)
                problem.items.push_back(one.name);
            out.problems.push_back(problem);
            release();
            return out;
        }

    Problem missing{"missing", {}};
    const auto target = [&](const std::string &name, bool extra) {
        alpm_pkg_t *found = nullptr;
        if (remove)
            found = alpm_db_get_pkg(local, name.c_str());
        for (alpm_list_t *i = remove ? nullptr : alpm_get_syncdbs(m_handle); i && !found; i = i->next) {
            int usage = 0;
            alpm_db_get_usage(static_cast<alpm_db_t *>(i->data), &usage);
            if (usage & ALPM_DB_USAGE_INSTALL)
                found = alpm_db_get_pkg(static_cast<alpm_db_t *>(i->data), name.c_str());
        }
        if (!found) {
            missing.items.push_back(name);
            return;
        }
        if (alpm_pkg_t *mine = remove ? nullptr : alpm_db_get_pkg(local, name.c_str()); mine && (extra || request.kind == Request::Upgrade || alpm_pkg_vercmp(alpm_pkg_get_version(mine), alpm_pkg_get_version(found)) == 0))
            return; // it is there already
        if ((remove ? alpm_remove_pkg(m_handle, found) : alpm_add_pkg(m_handle, found)) != 0 && alpm_errno(m_handle) != ALPM_ERR_TRANS_DUP_TARGET)
            out.problems.push_back(failure(nullptr));
    };
    for (const std::string &name : std::set<std::string>(request.names.begin(), request.names.end()))
        target(name, false);
    for (const std::string &name : std::set<std::string>(request.extras.begin(), request.extras.end()))
        if (!has(request.names, name))
            target(name, true);
    if (!missing.items.empty())
        out.problems.push_back(missing);
    if (out.problems.empty() && request.kind == Request::Upgrade && alpm_sync_sysupgrade(m_handle, 0) != 0)
        out.problems.push_back(failure(nullptr));
    if (out.problems.empty()) {
        alpm_list_t *data = nullptr;
        if (alpm_trans_prepare(m_handle, &data) != 0)
            out.problems.push_back(failure(data));
    }
    out.choices = m_choices;
    if (!out.problems.empty()) {
        release();
        return out;
    }

    alpm_list_t *added = alpm_trans_get_add(m_handle), *removed = alpm_trans_get_remove(m_handle);
    const auto names = [](alpm_list_t *deps, std::string_view name) {
        bool found = false;
        each<alpm_depend_t *>(deps, [&](alpm_depend_t *dep) { found = found || name == dep->name; });
        return found;
    };
    each<alpm_pkg_t *>(added, [&](alpm_pkg_t *one) {
        Change change{"install", str(alpm_pkg_get_name(one)), str(alpm_pkg_get_version(one)), "", str(alpm_db_get_name(alpm_pkg_get_db(one))), str(alpm_pkg_get_sha256sum(one)), str(alpm_pkg_get_desc(one))};
        change.disk = alpm_pkg_get_isize(one);
        if (alpm_pkg_t *mine = alpm_db_get_pkg(local, change.name.c_str())) {
            const int compared = alpm_pkg_vercmp(change.version.c_str(), alpm_pkg_get_version(mine));
            change.action = compared > 0 ? "update" : compared < 0 ? "downgrade" : "reinstall";
            change.old = str(alpm_pkg_get_version(mine));
            change.disk -= alpm_pkg_get_isize(mine);
        }
        change.download = alpm_pkg_download_size(one);
        change.restart = needsRestart(change.name);
        if (has(request.names, change.name))
            change.why = "asked";
        else if (has(request.extras, change.name))
            change.why = "extra";
        else if (change.action == "install") {
            each<alpm_pkg_t *>(removed, [&](alpm_pkg_t *gone) {
                if (change.why.empty() && names(alpm_pkg_get_replaces(one), alpm_pkg_get_name(gone))) {
                    change.why = "replaced";
                    change.by = str(alpm_pkg_get_name(gone));
                }
            });
            alpm_list_t *alone = alpm_list_add(nullptr, one);
            for (alpm_list_t *i = added; i && change.why.empty(); i = i->next)
                each<alpm_depend_t *>(i->data == one ? nullptr : alpm_pkg_get_depends(static_cast<alpm_pkg_t *>(i->data)), [&](alpm_depend_t *dep) {
                    if (change.why.empty() && alpm_find_satisfier(alone, spelled(dep).c_str())) {
                        change.why = "dependency";
                        change.by = str(alpm_pkg_get_name(static_cast<alpm_pkg_t *>(i->data)));
                    }
                });
            alpm_list_free(alone);
        }
        out.download += change.download;
        out.disk += change.disk;
        out.changes.push_back(change);
    });
    std::vector<std::string> kernels, called;
    each<alpm_pkg_t *>(removed, [&](alpm_pkg_t *one) {
        Change change{"remove", str(alpm_pkg_get_name(one)), str(alpm_pkg_get_version(one)), "", "", "", str(alpm_pkg_get_desc(one))};
        change.disk = -int64_t(alpm_pkg_get_isize(one));
        change.vital = isVital(change.name);
        change.why = remove ? has(request.names, change.name) ? "asked" : "unneeded" : "conflict";
        each<alpm_pkg_t *>(added, [&](alpm_pkg_t *next) {
            if (names(alpm_pkg_get_replaces(next), change.name)) {
                change.why = "replaced";
                change.by = str(alpm_pkg_get_name(next));
            } else if (change.by.empty() && (names(alpm_pkg_get_conflicts(next), change.name) || names(alpm_pkg_get_conflicts(one), alpm_pkg_get_name(next))))
                change.by = str(alpm_pkg_get_name(next));
        });
        if (change.why != "replaced" && (has(m_conf.hold, change.name) || has(pillars(), change.name)))
            out.problems.push_back({"protected", {change.name}});
        const alpm_filelist_t *files = alpm_pkg_get_files(one);
        for (size_t i = 0; change.why != "replaced" && i < files->count; ++i)
            if (fnmatch("usr/lib/modules/*/vmlinuz", files->files[i].name, 0) == 0) {
                kernels.push_back(m_conf.root + files->files[i].name);
                called.push_back(change.name);
            }
        out.disk += change.disk;
        out.changes.push_back(change);
    });
    if (!kernels.empty()) { // one has to stay, or the computer doesn't start again
        glob_t found{};
        bool another = false;
        if (glob((m_conf.root + "usr/lib/modules/*/vmlinuz").c_str(), 0, nullptr, &found) == 0)
            for (size_t i = 0; i < found.gl_pathc; ++i)
                another = another || !has(kernels, found.gl_pathv[i]);
        globfree(&found);
        if (!another)
            out.problems.push_back({"kernel", called});
    }
    if (!remove)
        each<alpm_pkg_t *>(added, [&](alpm_pkg_t *one) {
            if (!has(request.names, alpm_pkg_get_name(one)) || alpm_db_get_pkg(local, alpm_pkg_get_name(one)))
                return;
            each<alpm_depend_t *>(alpm_pkg_get_optdepends(one), [&](alpm_depend_t *dep) {
                const std::string need = spelled(dep);
                if (alpm_find_satisfier(alpm_db_get_pkgcache(local), need.c_str()) || (alpm_find_satisfier(added, need.c_str()) && !has(request.extras, dep->name)))
                    return;
                for (alpm_list_t *i = alpm_get_syncdbs(m_handle); i; i = i->next)
                    if (alpm_db_get_pkg(static_cast<alpm_db_t *>(i->data), dep->name)) {
                        out.optionals.push_back({dep->name, str(dep->desc), str(alpm_pkg_get_name(one))});
                        break;
                    }
            });
        });
    if (out.changes.empty())
        out.problems.push_back({"nothing", {}});
    out.room = room(m_conf.root);
    for (const Change &one : out.changes)
        if (one.action != "remove" && isVital(one.name) && (one.name.starts_with("linux") || one.name.ends_with("-ucode")))
            out.boot = room(m_conf.root + "boot");
    m_planned = int(out.changes.size());
    if (out.problems.empty())
        out.digest = digest(out.changes);
    else
        release();
    return out;
}

// The flags of a transaction can't change, so what only downloads is a transaction of its own with the same targets
bool Session::download(std::vector<Problem> &problems)
{
    if (!m_open)
        return false;
    std::vector<alpm_pkg_t *> targets;
    each<alpm_pkg_t *>(alpm_trans_get_add(m_handle), [&](alpm_pkg_t *one) { targets.push_back(one); });
    release();
    if (targets.empty())
        return true;
    alpm_list_t *data = nullptr;
    // no checks of dependencies: they were made, and this installs nothing
    if (alpm_trans_init(m_handle, ALPM_TRANS_FLAG_DOWNLOADONLY | ALPM_TRANS_FLAG_NODEPS | ALPM_TRANS_FLAG_NOCONFLICTS) != 0) {
        problems.push_back(failure(nullptr));
        return false;
    }
    m_open = true;
    m_asked.clear();
    m_errors.clear();
    bool fine = true;
    for (alpm_pkg_t *one : targets)
        fine = fine && alpm_add_pkg(m_handle, one) == 0;
    if (!fine || alpm_trans_prepare(m_handle, &data) != 0 || alpm_trans_commit(m_handle, &data) != 0) {
        problems.push_back(failure(data));
        for (const std::string &line : m_errors)
            problems.back().items.push_back(line);
        fine = false;
    }
    release();
    return fine;
}

Outcome Session::commit()
{
    Outcome out;
    out.planned = m_planned;
    if (!m_open) {
        out.result = "failed";
        return out;
    }
    m_asked.clear();
    m_errors.clear();
    m_newer.clear();
    m_changed = 0;
    m_touched = m_restart = false;
    alpm_list_t *data = nullptr;
    const bool fine = alpm_trans_commit(m_handle, &data) == 0;
    if (!fine)
        out.problems.push_back(failure(data));
    out.changed = m_changed;
    out.restart = m_restart;
    out.errors = m_errors;
    out.newer = m_newer;
    out.result = fine ? m_errors.empty() ? "done" : "errors" : m_touched ? "broken" : "failed";
    if (fine)
        for (const std::string &name : m_request.extras) // nobody asked for it by itself
            if (alpm_pkg_t *one = has(m_request.names, name) ? nullptr : alpm_db_get_pkg(alpm_get_localdb(m_handle), name.c_str()))
                alpm_pkg_set_reason(one, ALPM_PKG_REASON_DEPEND);
    m_placed = m_placed && out.result == "failed";
    release();
    return out;
}

// ---- Files

std::vector<std::string> list(const std::string &folder)
{
    std::vector<std::string> out;
    const std::unique_ptr<DIR, int (*)(DIR *)> all(opendir(folder.c_str()), closedir);
    while (const dirent *e = all ? readdir(all.get()) : nullptr)
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
            out.push_back(e->d_name);
    std::sort(out.begin(), out.end());
    return out;
}

bool copyFile(const std::string &from, const std::string &to)
{
    const std::string part = to + ".waldrich-new";
    unlink(part.c_str());
    const int in = open(from.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW), out = in < 0 ? -1 : open(part.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    struct stat s{};
    bool fine = in >= 0 && out >= 0 && fstat(in, &s) == 0 && S_ISREG(s.st_mode);
    static char block[1 << 16];
    for (ssize_t n; fine && (n = read(in, block, sizeof block)) != 0;)
        fine = n > 0 && write(out, block, size_t(n)) == n;
    const timespec times[2] = {s.st_atim, s.st_mtim}; // the mirrors are asked for what is newer than this
    fine = fine && fchmod(out, 0644) == 0 && futimens(out, times) == 0 && fsync(out) == 0;
    if (in >= 0)
        close(in);
    if (out >= 0)
        fine = close(out) == 0 && fine;
    fine = fine && rename(part.c_str(), to.c_str()) == 0;
    if (!fine && out >= 0)
        unlink(part.c_str());
    return fine;
}

static bool point(const std::string &link, const std::string &real)
{
    char target[4096];
    const ssize_t n = readlink(link.c_str(), target, sizeof target);
    if (n >= 0 && std::string_view(target, size_t(n)) == real)
        return true;
    unlink(link.c_str());
    return symlink(real.c_str(), link.c_str()) == 0;
}

bool copy(const Conf &conf, const std::string &folder, bool exact)
{
    const std::string sync = folder + "/sync";
    if ((mkdir(folder.c_str(), 0755) != 0 && errno != EEXIST) || (mkdir(sync.c_str(), 0755) != 0 && errno != EEXIST) || !point(folder + "/local", conf.db + "local"))
        return false;
    for (const Repo &repo : conf.repos)
        for (const char *end : {".db", ".db.sig"}) {
            struct stat mine{}, theirs{};
            const std::string name = repo.name + end;
            const bool there = stat((conf.db + "sync/" + name).c_str(), &theirs) == 0;
            if (exact && !there)
                unlink((sync + '/' + name).c_str());
            if (there && (exact || stat((sync + '/' + name).c_str(), &mine) != 0 || mine.st_mtime < theirs.st_mtime) && !copyFile(conf.db + "sync/" + name, sync + '/' + name))
                return false;
        }
    return true;
}

Lock lock(const Conf &conf, const std::string &proc)
{
    Lock out;
    out.path = conf.db + "db.lck";
    struct stat s;
    if (stat(out.path.c_str(), &s) != 0)
        return out;
    out.there = true;
    out.since = s.st_mtime;
    for (const std::string &id : list(proc)) {
        if (id.find_first_not_of("0123456789") != id.npos)
            continue;
        if (id == std::to_string(getpid()))
            continue;
        std::string name;
        std::getline(std::ifstream(proc + '/' + id + "/comm"), name);
        // comm is cut at 15 characters by the kernel: "waldrich-store-engine" shows as "waldrich-store-", as does
        // the worker. So our engine is known by the name in the command line, not by comm.
        if (name == "waldrich-store-") {
            std::string argv0;
            std::getline(std::ifstream(proc + '/' + id + "/cmdline"), argv0, '\0');
            if (argv0.substr(argv0.rfind('/') + 1) == "waldrich-store-engine") {
                out.held = true;
                out.by = "waldrich-store-engine";
            }
            continue;
        }
        for (const char *one : {"pacman", "paru", "yay", "pamac-daemon", "packagekitd"})
            if (name == one) {
                out.held = true;
                out.by = name;
            }
    }
    return out;
}

std::vector<std::string> leftovers(const Conf &conf)
{
    std::vector<std::string> out;
    alpm_errno_t error;
    alpm_handle_t *handle = alpm_initialize(conf.root.c_str(), conf.db.c_str(), &error);
    if (!handle)
        return out;
    each<alpm_pkg_t *>(alpm_db_get_pkgcache(alpm_get_localdb(handle)), [&](alpm_pkg_t *one) {
        each<alpm_backup_t *>(alpm_pkg_get_backup(one), [&](alpm_backup_t *file) {
            for (const char *end : {".pacnew", ".pacsave"})
                if (const std::string path = conf.root + file->name + end; access(path.c_str(), F_OK) == 0)
                    out.push_back(path);
        });
    });
    alpm_release(handle);
    return out;
}
}
