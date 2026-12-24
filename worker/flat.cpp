// SPDX-License-Identifier: GPL-3.0-or-later
#include "worker.h"
#include "json.h"

#include <algorithm>
#include <csignal>
#include <flatpak/flatpak.h>
#include <functional>
#include <map>
#include <pthread.h>
#include <sys/statvfs.h>
#include <thread>
#include <unistd.h>

using namespace Arch;

namespace
{
struct Error { // of GLib, freed by itself
    GError *e = nullptr;
    ~Error() { g_clear_error(&e); }
    GError **operator&()
    {
        g_clear_error(&e);
        return &e;
    }
    std::string text() const { return e ? e->message : ""; }
};
template<typename T> struct Own { // one reference
    T *p = nullptr;
    Own(T *one) : p(one) {}
    ~Own() { g_clear_object(&p); }
    Own(const Own &) = delete;
    operator T *() const { return p; }
};
struct Array {
    GPtrArray *all;
    ~Array() { if (all) g_ptr_array_unref(all); }
    template<typename T, typename F> void each(F &&f) const
    {
        for (guint i = 0; all && i < all->len; ++i)
            f(static_cast<T *>(all->pdata[i]));
    }
};
std::string str(const char *text) { return text ? text : ""; }

std::vector<FlatpakInstallation *> installations()
{
    std::vector<FlatpakInstallation *> out;
    if (FlatpakInstallation *own = flatpak_installation_new_user(nullptr, nullptr))
        out.push_back(own);
    const Array system{flatpak_get_system_installations(nullptr, nullptr)};
    system.each<FlatpakInstallation>([&](FlatpakInstallation *one) { out.push_back(static_cast<FlatpakInstallation *>(g_object_ref(one))); });
    return out;
}
std::string idOf(FlatpakInstallation *one) { return flatpak_installation_get_is_user(one) ? "user" : str(flatpak_installation_get_id(one)); }
FlatpakInstallation *installation(const std::string &id)
{
    FlatpakInstallation *out = nullptr;
    for (FlatpakInstallation *one : installations()) {
        if (!out && idOf(one) == id)
            out = one;
        else
            g_object_unref(one);
    }
    return out;
}

// What an app may reach, as Flatpak writes it: "shared:network", "filesystem:home", "session:org.example=talk"
std::vector<std::string> permissions(GKeyFile *file)
{
    std::vector<std::string> out;
    const std::pair<const char *, const char *> kinds[] = {{"shared", "shared"}, {"sockets", "socket"}, {"devices", "device"}, {"features", "feature"}, {"filesystems", "filesystem"}};
    for (const auto &[key, name] : kinds) {
        gsize n = 0;
        gchar **all = file ? g_key_file_get_string_list(file, "Context", key, &n, nullptr) : nullptr;
        for (gsize i = 0; i < n; ++i)
            if (*all[i] && *all[i] != '!')
                out.push_back(str(name) + ':' + all[i]);
        g_strfreev(all);
    }
    for (const auto &[group, name] : {std::pair{"Session Bus Policy", "session"}, std::pair{"System Bus Policy", "system"}}) {
        gsize n = 0;
        gchar **all = file ? g_key_file_get_keys(file, group, &n, nullptr) : nullptr;
        for (gsize i = 0; i < n; ++i) {
            gchar *how = g_key_file_get_string(file, group, all[i], nullptr);
            if (how && strcmp(how, "none") != 0 && strcmp(how, "see") != 0)
                out.push_back(str(name) + ':' + all[i] + '=' + how);
            g_free(how);
        }
        g_strfreev(all);
    }
    std::sort(out.begin(), out.end());
    return out;
}
std::vector<std::string> permissions(GBytes *bytes)
{
    GKeyFile *file = g_key_file_new();
    const bool fine = bytes && g_key_file_load_from_bytes(file, bytes, G_KEY_FILE_NONE, nullptr);
    std::vector<std::string> out = permissions(fine ? file : nullptr);
    g_key_file_unref(file);
    return out;
}

Problem explain(const GError *e)
{
    if (!e)
        return {"other", {}};
    const std::string text = e->message;
    if (e->domain == FLATPAK_ERROR)
        switch (e->code) {
        case FLATPAK_ERROR_OUT_OF_SPACE: return {"space", {text}};
        case FLATPAK_ERROR_NOT_AUTHORIZED: return {"denied", {text}};
        case FLATPAK_ERROR_PERMISSION_DENIED: return {"denied", {text}};
        case FLATPAK_ERROR_UNTRUSTED: return {"signature", {text}};
        case FLATPAK_ERROR_RUNTIME_USED: return {"used", {text}};
        case FLATPAK_ERROR_NEED_NEW_FLATPAK: return {"old", {text}};
        case FLATPAK_ERROR_REF_NOT_FOUND:
        case FLATPAK_ERROR_REMOTE_NOT_FOUND:
        case FLATPAK_ERROR_RUNTIME_NOT_FOUND: return {"missing", {text}};
        default: return {"other", {text}};
        }
    if (e->domain == G_DBUS_ERROR && (e->code == G_DBUS_ERROR_ACCESS_DENIED || e->code == G_DBUS_ERROR_AUTH_FAILED)) // the helper, after polkit's no
        return {"denied", {text}};
    if (g_error_matches(e, G_IO_ERROR, G_IO_ERROR_NO_SPACE))
        return {"space", {text}};
    if (e->domain == G_RESOLVER_ERROR || g_error_matches(e, G_IO_ERROR, G_IO_ERROR_HOST_NOT_FOUND) || g_error_matches(e, G_IO_ERROR, G_IO_ERROR_NETWORK_UNREACHABLE) || g_error_matches(e, G_IO_ERROR, G_IO_ERROR_HOST_UNREACHABLE) || g_error_matches(e, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) || g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CONNECTION_REFUSED) || g_error_matches(e, G_IO_ERROR, G_IO_ERROR_PARTIAL_INPUT))
        return {"network", {text}};
    return {"other", {text}};
}

// The apps that stay and need one of these runtimes. Flatpak itself only says it at the end
std::vector<std::string> users(FlatpakInstallation *where, const Words &gone)
{
    std::vector<std::string> out;
    const Array apps{flatpak_installation_list_installed_refs_by_kind(where, FLATPAK_REF_KIND_APP, nullptr, nullptr)};
    apps.each<FlatpakInstalledRef>([&](FlatpakInstalledRef *app) {
        if (std::find(gone.begin(), gone.end(), str(flatpak_ref_format_ref_cached(FLATPAK_REF(app)))) != gone.end())
            return;
        GBytes *metadata = flatpak_installed_ref_load_metadata(app, nullptr, nullptr);
        GKeyFile *file = g_key_file_new();
        if (metadata && g_key_file_load_from_bytes(file, metadata, G_KEY_FILE_NONE, nullptr)) {
            gchar *runtime = g_key_file_get_string(file, "Application", "runtime", nullptr);
            if (std::find(gone.begin(), gone.end(), "runtime/" + str(runtime)) != gone.end())
                out.push_back(str(flatpak_ref_get_name(FLATPAK_REF(app))));
            g_free(runtime);
        }
        g_key_file_unref(file);
        if (metadata)
            g_bytes_unref(metadata);
    });
    return out;
}

struct Job {
    std::string digest; // of what was shown; empty: only look
    Report *report = nullptr;
    Plan plan;
    std::string details; // the changes with their permissions, as JSON
    bool stop = false, failed = false; // stop: by the look at the list
    std::vector<std::string> errors;
    int at = 0, count = 0;
    FlatpakTransactionOperation *now = nullptr;
};

// Every step is known, and nothing is done yet
gboolean ready(FlatpakTransaction *transaction, gpointer data)
{
    auto *job = static_cast<Job *>(data);
    GList *all = flatpak_transaction_get_operations(transaction);
    std::vector<std::string> details;
    for (GList *i = all; i; i = i->next) {
        auto *op = static_cast<FlatpakTransactionOperation *>(i->data);
        if (flatpak_transaction_operation_get_is_skipped(op))
            continue;
        const auto kind = flatpak_transaction_operation_get_operation_type(op);
        const std::string ref = str(flatpak_transaction_operation_get_ref(op));
        Change change{kind == FLATPAK_TRANSACTION_OPERATION_UNINSTALL ? "remove" : kind == FLATPAK_TRANSACTION_OPERATION_UPDATE ? "update" : "install", ref};
        change.repo = str(flatpak_transaction_operation_get_remote(op));
        change.sum = str(flatpak_transaction_operation_get_commit(op));
        const std::vector<std::string> now = permissions(flatpak_transaction_operation_get_metadata(op)), old = permissions(flatpak_transaction_operation_get_old_metadata(op));
        std::vector<std::string> fresh;
        std::set_difference(now.begin(), now.end(), old.begin(), old.end(), std::back_inserter(fresh));
        const bool goes = change.action == "remove", app = ref.starts_with("app/");
        if (app && !goes)
            for (const std::string &one : now)
                change.text += one + ';'; // the permissions are a part of what is agreed to
        change.download = goes ? 0 : int64_t(flatpak_transaction_operation_get_download_size(op));
        change.disk = goes ? 0 : int64_t(flatpak_transaction_operation_get_installed_size(op));
        job->plan.download += change.download;
        job->plan.disk += change.action == "install" ? change.disk : 0;
        job->plan.changes.push_back(change);
        details.push_back(Json::object({{"action", Json::text(change.action)}, {"name", Json::text(ref)}, {"repo", Json::text(change.repo)}, {"download", Json::number(change.download)}, {"disk", Json::number(change.disk)}, {"permissions", Json::texts(app && !goes ? now : Words{})}, {"fresh", Json::texts(app && change.action == "update" ? fresh : Words{})}}));
    }
    g_list_free_full(all, g_object_unref);
    job->count = int(details.size());
    job->details = Json::array(details);
    job->plan.digest = digestOf(job->plan.changes);
    if (details.empty())
        job->plan.problems.push_back({"nothing", {}});
    else if (!job->digest.empty() && job->digest != job->plan.digest)
        job->plan.problems.push_back({"changed", {}});
    job->stop = job->digest.empty() || !job->plan.problems.empty();
    if (!job->stop && job->report)
        job->report->stage("changing", true); // each app changes at once or not at all, so this can be stopped
    return !job->stop;
}

void moved(FlatpakTransactionProgress *progress, gpointer data)
{
    auto *job = static_cast<Job *>(data);
    const std::string ref = job->now ? str(flatpak_transaction_operation_get_ref(job->now)) : "";
    job->report->step(ref, int64_t(job->at - 1) * 100 + flatpak_transaction_progress_get_progress(progress), int64_t(std::max(1, job->count)) * 100);
}

void began(FlatpakTransaction *, FlatpakTransactionOperation *op, FlatpakTransactionProgress *progress, gpointer data)
{
    auto *job = static_cast<Job *>(data);
    ++job->at;
    job->now = op;
    if (!job->report)
        return;
    job->report->log(str(flatpak_transaction_operation_type_to_string(flatpak_transaction_operation_get_operation_type(op))) + ' ' + str(flatpak_transaction_operation_get_ref(op)));
    flatpak_transaction_progress_set_update_frequency(progress, 200);
    g_signal_connect(progress, "changed", G_CALLBACK(moved), job);
}

gboolean wrong(FlatpakTransaction *, FlatpakTransactionOperation *op, GError *error, FlatpakTransactionErrorDetails details, gpointer data)
{
    auto *job = static_cast<Job *>(data);
    const std::string ref = str(flatpak_transaction_operation_get_ref(op)), text = ref + ": " + error->message;
    job->errors.push_back(text);
    if (const Problem why = explain(error); why.code != "other" && job->plan.problems.empty())
        job->plan.problems.push_back(why); // at the end it only says "aborted"
    if (job->report)
        job->report->log("error: " + text);
    // the other apps don't depend on this one
    return (details & FLATPAK_TRANSACTION_ERROR_DETAILS_NON_FATAL) || (flatpak_transaction_operation_get_operation_type(op) == FLATPAK_TRANSACTION_OPERATION_UPDATE && !g_error_matches(error, FLATPAK_ERROR, FLATPAK_ERROR_ABORTED) && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED));
}

bool transact(const Words &words, Job &job, GCancellable *cancel)
{
    const std::string kind = words.empty() ? "" : words[0];
    if (words.size() < 2 || (kind != "install" && kind != "update" && kind != "remove") || (kind == "install" && words.size() != 4) || (kind == "update" && words.size() < 3)) {
        job.plan.problems.push_back({"request", {}});
        return false;
    }
    Error error;
    const Own<FlatpakInstallation> where(installation(words[1]));
    if (!where.p) {
        job.plan.problems.push_back({"missing", {words[1]}});
        return false;
    }
    struct statvfs s;
    gchar *path = g_file_get_path(flatpak_installation_get_path(where));
    job.plan.room = path && statvfs(path, &s) == 0 ? int64_t(s.f_bavail) * int64_t(s.f_frsize) : 0;
    g_free(path);
    const Own<FlatpakTransaction> transaction(flatpak_transaction_new_for_installation(where, cancel, &error));
    if (!transaction.p) {
        job.plan.problems.push_back(explain(error.e));
        return false;
    }
    flatpak_transaction_add_default_dependency_sources(transaction);
    flatpak_transaction_set_no_interaction(transaction, job.digest.empty());
    bool fine = true;
    for (size_t i = kind == "install" ? 3 : 2; fine && i < words.size(); ++i) {
        const Own<FlatpakRef> ref(flatpak_ref_parse(words[i].c_str(), &error));
        fine = ref.p && (kind == "install" ? flatpak_transaction_add_install(transaction, words[2].c_str(), words[i].c_str(), nullptr, &error) : kind == "update" ? flatpak_transaction_add_update(transaction, words[i].c_str(), nullptr, nullptr, &error) : flatpak_transaction_add_uninstall(transaction, words[i].c_str(), &error));
    }
    if (const std::vector<std::string> apps = kind == "remove" ? users(where, words) : Words{}; fine && !apps.empty()) {
        job.plan.problems.push_back({"used", apps});
        return false;
    }
    if (fine && kind == "remove") // and what only this app needed
        flatpak_transaction_set_include_unused_uninstall_ops(transaction, TRUE);
    if (!fine) {
        job.plan.problems.push_back(explain(error.e));
        return false;
    }
    // Not connected, so refused: another source, an account, an app that wants to be replaced by another
    g_signal_connect(transaction.p, "ready", G_CALLBACK(ready), &job);
    g_signal_connect(transaction.p, "new-operation", G_CALLBACK(began), &job);
    g_signal_connect(transaction.p, "operation-error", G_CALLBACK(wrong), &job);
    fine = flatpak_transaction_run(transaction, cancel, &error);
    if (job.stop) // that was us, after the look
        return job.plan.problems.empty();
    if (!fine && job.plan.problems.empty())
        job.plan.problems.push_back(explain(error.e));
    return fine;
}

void watchStop(GCancellable *cancel) // SIGTERM stops the work, from a thread, as a signal handler may do almost nothing
{
    sigset_t set;
    sigemptyset(&set);
    for (const int one : {SIGTERM, SIGINT, SIGHUP})
        sigaddset(&set, one);
    pthread_sigmask(SIG_BLOCK, &set, nullptr);
    std::thread([set, cancel] {
        int got = 0;
        sigwait(&set, &got);
        g_cancellable_cancel(cancel);
    }).detach();
}
}

namespace Flat
{
std::string list()
{
    std::vector<std::string> remotes, installed;
    for (FlatpakInstallation *one : installations()) {
        const Own<FlatpakInstallation> where(one);
        const Array sources{flatpak_installation_list_remotes(where, nullptr, nullptr)};
        sources.each<FlatpakRemote>([&](FlatpakRemote *remote) {
            if (flatpak_remote_get_disabled(remote) || flatpak_remote_get_noenumerate(remote))
                return;
            const Own<GFile> folder(flatpak_remote_get_appstream_dir(remote, nullptr));
            gchar *path = folder.p ? g_file_get_path(folder) : nullptr, *title = flatpak_remote_get_title(remote), *url = flatpak_remote_get_url(remote);
            remotes.push_back(Json::object({{"installation", Json::text(idOf(where))}, {"name", Json::text(str(flatpak_remote_get_name(remote)))}, {"title", Json::text(str(title))}, {"url", Json::text(str(url))}, {"appstream", Json::text(str(path))}, {"verified", Json::yes(flatpak_remote_get_gpg_verify(remote))}}));
            g_free(path);
            g_free(title);
            g_free(url);
        });
        const Array refs{flatpak_installation_list_installed_refs(where, nullptr, nullptr)};
        refs.each<FlatpakInstalledRef>([&](FlatpakInstalledRef *ref) {
            installed.push_back(Json::object({{"installation", Json::text(idOf(where))}, {"ref", Json::text(str(flatpak_ref_format_ref_cached(FLATPAK_REF(ref))))}, {"id", Json::text(str(flatpak_ref_get_name(FLATPAK_REF(ref))))}, {"app", Json::yes(flatpak_ref_get_kind(FLATPAK_REF(ref)) == FLATPAK_REF_KIND_APP)}, {"name", Json::text(str(flatpak_installed_ref_get_appdata_name(ref)))}, {"version", Json::text(str(flatpak_installed_ref_get_appdata_version(ref)))}, {"remote", Json::text(str(flatpak_installed_ref_get_origin(ref)))}, {"size", Json::number(int64_t(flatpak_installed_ref_get_installed_size(ref)))}, {"end", Json::text(str(flatpak_installed_ref_get_eol(ref)))}}));
        });
    }
    return Json::object({{"remotes", Json::array(remotes)}, {"installed", Json::array(installed)}});
}

std::string updates(bool appstream)
{
    std::vector<std::string> out, problems;
    for (FlatpakInstallation *one : installations()) {
        const Own<FlatpakInstallation> where(one);
        Error error;
        if (appstream) {
            const Array remotes{flatpak_installation_list_remotes(where, nullptr, nullptr)};
            remotes.each<FlatpakRemote>([&](FlatpakRemote *remote) {
                if (!flatpak_remote_get_disabled(remote) && !flatpak_remote_get_noenumerate(remote) && !flatpak_installation_update_appstream_sync(where, flatpak_remote_get_name(remote), nullptr, nullptr, nullptr, &error))
                    problems.push_back(error.text());
            });
        }
        const Array refs{flatpak_installation_list_installed_refs_for_update(where, nullptr, &error)};
        if (!refs.all)
            problems.push_back(error.text());
        refs.each<FlatpakInstalledRef>([&](FlatpakInstalledRef *ref) {
            guint64 download = 0, size = 0;
            const char *remote = flatpak_installed_ref_get_origin(ref);
            if (remote && !flatpak_installation_fetch_remote_size_sync(where, remote, FLATPAK_REF(ref), &download, &size, nullptr, nullptr))
                download = 0;
            out.push_back(Json::object({{"installation", Json::text(idOf(where))}, {"ref", Json::text(str(flatpak_ref_format_ref_cached(FLATPAK_REF(ref))))}, {"id", Json::text(str(flatpak_ref_get_name(FLATPAK_REF(ref))))}, {"app", Json::yes(flatpak_ref_get_kind(FLATPAK_REF(ref)) == FLATPAK_REF_KIND_APP)}, {"name", Json::text(str(flatpak_installed_ref_get_appdata_name(ref)))}, {"old", Json::text(str(flatpak_installed_ref_get_appdata_version(ref)))}, {"remote", Json::text(str(remote))}, {"download", Json::number(int64_t(download))}}));
        });
    }
    return Json::object({{"updates", Json::array(out)}, {"problems", Json::texts(problems)}});
}

std::string about(const Words &words)
{
    if (words.size() != 3)
        return "{}";
    Error error;
    const Own<FlatpakInstallation> where(installation(words[0]));
    const Own<FlatpakRef> ref(flatpak_ref_parse(words[2].c_str(), nullptr));
    if (!where.p || !ref.p)
        return "{}";
    guint64 download = 0, size = 0;
    const Own<FlatpakInstalledRef> mine(flatpak_installation_get_installed_ref(where, flatpak_ref_get_kind(ref), flatpak_ref_get_name(ref), flatpak_ref_get_arch(ref), flatpak_ref_get_branch(ref), nullptr, nullptr));
    GBytes *metadata = mine.p ? flatpak_installed_ref_load_metadata(mine, nullptr, nullptr) : flatpak_installation_fetch_remote_metadata_sync(where, words[1].c_str(), ref, nullptr, &error);
    if (mine.p)
        size = flatpak_installed_ref_get_installed_size(mine);
    else if (metadata && !flatpak_installation_fetch_remote_size_sync(where, words[1].c_str(), ref, &download, &size, nullptr, &error))
        size = 0;
    std::string out = Json::object({{"download", Json::number(int64_t(download))}, {"size", Json::number(int64_t(size))}, {"known", Json::yes(metadata)}, {"permissions", Json::texts(permissions(metadata))}, {"problem", Json::text(error.text())}});
    if (metadata)
        g_bytes_unref(metadata);
    return out;
}

std::string plan(const Words &words)
{
    Job job;
    transact(words, job, nullptr);
    std::vector<std::string> problems;
    for (const Problem &one : job.plan.problems)
        problems.push_back(Json::object({{"code", Json::text(one.code)}, {"items", Json::texts(one.items)}}));
    return Json::object({{"changes", job.details.empty() ? "[]" : job.details}, {"problems", Json::array(problems)}, {"download", Json::number(job.plan.download)}, {"disk", Json::number(job.plan.disk)}, {"room", Json::number(job.plan.room)}, {"digest", Json::text(job.plan.digest)}});
}

int run(const std::string &id, const std::string &digest, const Words &words)
{
    Own<GCancellable> cancel(g_cancellable_new());
    watchStop(cancel);
    Report report(runtime(), id, "flatpak");
    Job job;
    job.digest = digest.empty() ? "none" : digest;
    job.report = &report;
    const bool fine = transact(words, job, cancel);
    Outcome out;
    out.problems = job.plan.problems;
    out.errors = job.errors;
    out.planned = job.count;
    out.changed = std::max(0, std::min(job.count, job.at) - int(job.errors.size()) - (fine ? 0 : job.errors.empty() ? 1 : 0));
    out.result = g_cancellable_is_cancelled(cancel) && !fine ? "stopped" : fine ? job.errors.empty() ? "done" : "errors" : out.changed ? "broken" : "failed";
    if (!job.errors.empty() && !fine && out.problems.empty())
        out.problems.push_back({"other", {job.errors.back()}});
    report.end(out.result, out.json());
    return 0;
}
}
