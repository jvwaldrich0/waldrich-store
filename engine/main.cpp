// SPDX-License-Identifier: GPL-3.0-or-later
// The part of Waldrich Store that runs as root, started by polkit (pkexec) for one change of the Arch packages:
//   waldrich-store-engine ID DIGEST install|remove|upgrade [NAME | pick:NAME | also:NAME]...
// It takes names of packages, never a path, an address, an option or a command. DIGEST stands for the list that the person
// saw: it makes the list again, twice, and changes nothing when it isn't the same one.
// The work is done by a unit of systemd, not by a child of the window: closing the window, a crash of it or the end of the
// session don't reach it, and the computer waits for it before it shuts down.
#include "arch.h"
#include "json.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

using namespace Arch;

namespace
{
const char Unit[] = "waldrich-store-engine.service";
const std::string Seen = "/run/waldrich-store", Kept = "/var/lib/waldrich-store", Copy = Kept + "/arch", Now = Kept + "/now", Old = Kept + "/old", Journal = Kept + "/current";
volatile sig_atomic_t stopped = 0;

bool within(const std::string &text, const char *letters, size_t least, size_t most) { return text.size() >= least && text.size() <= most && text.find_first_not_of(letters) == text.npos; }

struct Bus {
    sd_bus *bus = nullptr;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    Bus() { sd_bus_open_system(&bus); }
    ~Bus()
    {
        sd_bus_error_free(&error);
        sd_bus_flush_close_unref(bus);
    }
};

// ---- What pkexec starts: it hands the work over to systemd, and passes on a wish to stop

int handOver(const std::vector<std::string> &words)
{
    char self[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    Bus systemd;
    if (n <= 0 || !systemd.bus) {
        fputs("systemd doesn't answer\n", stderr);
        return 4;
    }
    self[n] = 0;
    const std::unique_ptr<sd_bus_message, sd_bus_message *(*)(sd_bus_message *)> call([&] {
        sd_bus_message *m = nullptr;
        sd_bus_message_new_method_call(systemd.bus, &m, "org.freedesktop.systemd1", "/org/freedesktop/systemd1", "org.freedesktop.systemd1.Manager", "StartTransientUnit");
        return m;
    }(), sd_bus_message_unref);
    sd_bus_message *m = call.get();
    std::vector<char *> arguments{self, const_cast<char *>("run")};
    for (const std::string &word : words)
        arguments.push_back(const_cast<char *>(word.c_str()));
    arguments.push_back(nullptr);
    int r = m ? 0 : -ENOMEM;
    const auto then = [&](int result) { r = r < 0 ? r : result; };
    then(sd_bus_message_append(m, "ss", Unit, "fail"));
    then(sd_bus_message_open_container(m, 'a', "(sv)"));
    then(sd_bus_message_append(m, "(sv)(sv)", "Description", "s", "Waldrich Store: changes the installed packages", "Type", "s", "exec"));
    then(sd_bus_message_append(m, "(sv)(sv)(sv)", "KillMode", "s", "mixed", "TimeoutStopUSec", "t", uint64_t(45) * 60 * 1000000, "CollectMode", "s", "inactive-or-failed")); // a shutdown waits
    then(sd_bus_message_append(m, "(sv)(sv)", "OOMPolicy", "s", "continue", "OOMScoreAdjust", "i", -900));
    then(sd_bus_message_open_container(m, 'r', "sv"));
    then(sd_bus_message_append(m, "s", "ExecStart"));
    then(sd_bus_message_open_container(m, 'v', "a(sasb)"));
    then(sd_bus_message_open_container(m, 'a', "(sasb)"));
    then(sd_bus_message_open_container(m, 'r', "sasb"));
    then(sd_bus_message_append(m, "s", self));
    then(sd_bus_message_append_strv(m, arguments.data()));
    then(sd_bus_message_append(m, "b", 0));
    for (int i = 0; i < 5; ++i)
        then(sd_bus_message_close_container(m));
    then(sd_bus_message_append(m, "a(sa(sv))", 0));
    if (r >= 0)
        r = sd_bus_call(systemd.bus, m, 0, &systemd.error, nullptr);
    if (r < 0) {
        const bool busy = sd_bus_error_has_name(&systemd.error, "org.freedesktop.systemd1.UnitExists");
        puts(busy ? "busy" : "failed");
        fprintf(stderr, "%s\n", systemd.error.message ? systemd.error.message : strerror(-r));
        return busy ? 3 : 4;
    }
    puts("started");
    fflush(stdout);
    char line[16];
    while (fgets(line, sizeof line, stdin)) // until who asked goes away
        if (strcmp(line, "stop\n") == 0)
            sd_bus_call_method(systemd.bus, "org.freedesktop.systemd1", "/org/freedesktop/systemd1", "org.freedesktop.systemd1.Manager", "KillUnit", nullptr, nullptr, "ssi", Unit, "main", SIGINT);
    return 0;
}

// ---- The work

struct Work {
    const Conf &conf;
    const Request &request;
    const std::string &digest;
    Report &report;
    bool upgrade() const { return request.kind == Request::Upgrade; }
};

void finish(Report &report, const Outcome &outcome)
{
    for (const Problem &problem : outcome.problems)
        for (const std::string &item : problem.items)
            report.log(problem.code + ": " + item);
    report.log("ended: " + outcome.result);
    report.end(outcome.result, outcome.json());
    copyFile(Seen + "/state.json", Kept + "/last.json"); // for after a restart
}

bool same(const Work &work, Plan &plan)
{
    if (plan.problems.empty() && plan.digest != work.digest)
        plan.problems.push_back({"changed", {}});
    return plan.problems.empty();
}

// Everything that can go wrong without harm: nothing but the cache of packages and a copy of the databases is written
bool getReady(const Work &work)
{
    Outcome bad{"failed"};
    const std::string folder = work.upgrade() ? Copy : Now;
    unlink((folder + "/db.lck").c_str()); // only this program uses these folders, and only one of it runs
    if (!copy(work.conf, folder, !work.upgrade()))
        bad.problems.push_back({"other", {strerror(errno)}});
    Session session(work.conf, folder, true, &work.report);
    bad.problems.insert(bad.problems.end(), session.problems().begin(), session.problems().end());
    if (bad.problems.empty() && work.upgrade() && !session.refresh())
        bad.problems = session.problems();
    if (bad.problems.empty()) {
        Plan plan = session.plan(work.request);
        if (same(work, plan) && session.download(plan.problems))
            return true;
        bad.problems = plan.problems;
    }
    finish(work.report, bad);
    return false;
}

std::vector<std::string> halves(const Conf &conf) // folders where pacman's library was downloading
{
    std::vector<std::string> out;
    for (const std::string &folder : conf.cache)
        for (const std::string &name : list(folder))
            if (name.starts_with("download-") && name.size() == 15)
                out.push_back(folder + (folder.ends_with('/') ? "" : "/") + name);
    return out;
}

bool stoppable(const Work &work) // getReady in a process of its own: it can be stopped, or crash, at any point
{
    const std::vector<std::string> before = halves(work.conf);
    const pid_t child = fork();
    if (child == 0) {
        setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        for (const int one : {SIGINT, SIGTERM, SIGHUP})
            signal(one, SIG_DFL);
        _exit(getReady(work) ? 0 : 1);
    }
    int status = 0;
    pid_t got = child < 0 ? -1 : 0;
    while (got == 0 || (got < 0 && errno == EINTR && child > 0)) {
        got = waitpid(child, &status, WNOHANG);
        if (got == 0 && stopped) {
            kill(-child, SIGKILL);
            waitpid(child, &status, 0);
            break;
        }
        if (got == 0)
            usleep(50000);
    }
    if (child > 0)
        kill(-child, SIGKILL); // what is left of it
    for (const std::string &folder : halves(work.conf))
        if (std::find(before.begin(), before.end(), folder) == before.end()) {
            for (const std::string &name : list(folder))
                unlink((folder + '/' + name).c_str());
            rmdir(folder.c_str());
        }
    if (stopped)
        finish(work.report, {"stopped"});
    else if (child < 0 || !WIFEXITED(status) || WEXITSTATUS(status) > 1)
        finish(work.report, {"failed", {{"other", {"the part that downloads ended unexpectedly"}}}});
    return !stopped && child > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// The new databases come into place together with the packages, never without them
bool swap(const Conf &conf, const std::string &from, const std::string &to, bool all)
{
    bool fine = true;
    for (const Repo &repo : conf.repos)
        for (const char *end : {".db", ".db.sig"}) {
            const std::string name = '/' + repo.name + end;
            if (access((from + name).c_str(), F_OK) == 0)
                fine = copyFile(from + name, to + name) && fine;
            else if (all && unlink((to + name).c_str()) != 0 && errno != ENOENT)
                fine = false;
        }
    return fine;
}

std::vector<std::string> unusable(const Conf &conf)
{
    std::vector<std::string> out;
    const Session session(conf, conf.db);
    for (alpm_list_t *i = session.handle() ? alpm_get_syncdbs(session.handle()) : nullptr; i; i = i->next)
        if (auto *db = static_cast<alpm_db_t *>(i->data); alpm_db_get_valid(db) != 0 || access((conf.db + "sync/" + alpm_db_get_name(db) + ".db").c_str(), F_OK) != 0)
            out.push_back(alpm_db_get_name(db));
    return out;
}

void change(const Work &work)
{
    const std::string sync = work.conf.db + "sync";
    if (work.upgrade()) {
        mkdir(sync.c_str(), 0755);
        // The library looks at the signatures when it is started, before it holds the lock. A database that is missing or
        // wrong is of no use to anybody, so the new one of that repository may come first
        for (const std::string &name : unusable(work.conf))
            for (const char *end : {".db", ".db.sig"})
                if (const std::string from = Copy + "/sync/" + name + end; access(from.c_str(), F_OK) == 0 && !copyFile(from, sync + '/' + name + end))
                    return finish(work.report, {"failed", {{"other", {strerror(errno)}}}});
    }
    Outcome outcome{"failed"};
    Session session(work.conf, work.conf.db, true, &work.report);
    if (work.upgrade()) {
        session.locked = [&] { return (mkdir(Old.c_str(), 0755) == 0 || errno == EEXIST) && swap(work.conf, sync, Old, true) && swap(work.conf, Copy + "/sync", sync, false); };
        session.undo = [&] {
            if (!swap(work.conf, Old, sync, true))
                work.report.log("error: the old databases couldn't be put back");
        };
    }
    Plan plan = session.plan(work.request);
    if (same(work, plan)) {
        if (const int note = open(Journal.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); note >= 0) {
            const std::string text = plan.json();
            if (write(note, text.data(), text.size()) < 0) { } // it only helps to tell what happened
            close(note);
        }
        ::sync();
        outcome = session.commit();
        ::sync();
        unlink(Journal.c_str());
    } else {
        outcome.problems = plan.problems;
        session.drop();
    }
    finish(work.report, outcome);
}

int run(const std::string &id, const std::string &digest, const Request &request)
{
    mkdir(Seen.c_str(), 0755);
    mkdir(Kept.c_str(), 0755);
    const int only = open((Seen + "/lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (only < 0 || flock(only, LOCK_EX | LOCK_NB) != 0)
        return 3;
    Report report(Seen, id, "arch");
    struct sigaction action{};
    action.sa_handler = [](int) { stopped = 1; };
    action.sa_flags = SA_RESTART;
    for (const int one : {SIGINT, SIGTERM, SIGHUP})
        sigaction(one, &action, nullptr);
    signal(SIGPIPE, SIG_IGN);

    Bus logind; // while this answer is held, nothing suspends or shuts down the computer without asking
    sd_bus_message *held = nullptr;
    if (logind.bus)
        sd_bus_call_method(logind.bus, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "Inhibit", nullptr, &held, "ssss", "shutdown:sleep:idle:handle-lid-switch", "Waldrich Store", "Packages are being installed", "block");

    Conf conf;
    if (!Conf::read(conf))
        finish(report, {"failed", {{"config", {"/etc/pacman.conf"}}}});
    else if (access((conf.db + "db.lck").c_str(), F_OK) == 0)
        finish(report, {"failed", {{"busy", {conf.db + "db.lck"}}}});
    else {
        const Work work{conf, request, digest, report};
        if (stoppable(work)) {
            report.stage("checking", false);
            change(work);
        }
    }
    sd_bus_message_unref(held);
    return 0;
}
}

int main(int argc, char *argv[])
{
    clearenv();
    setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/bin", 1); // for the hooks, as in a shell of root
    setenv("LC_ALL", "C.UTF-8", 1);
    setenv("HOME", "/root", 1);
    umask(022); // the hooks make files for everybody
    if (geteuid() != 0 || getuid() != 0) {
        fputs("waldrich-store-engine is started by Waldrich Store, through polkit.\n", stderr);
        return 1;
    }
    std::vector<std::string> words(argv + 1, argv + argc);
    const bool here = !words.empty() && words[0] == "run";
    if (here)
        words.erase(words.begin());
    Request request;
    if (chdir("/") != 0 || words.size() < 3 || !within(words[0], "0123456789abcdef", 8, 32) || !within(words[1], "0123456789abcdef", 64, 64) || !Request::parse({words.begin() + 2, words.end()}, request)) {
        fputs("usage: waldrich-store-engine ID DIGEST install|remove|upgrade [NAME | pick:NAME | also:NAME]...\n", stderr);
        return 2;
    }
    return here ? run(words[0], words[1], request) : handOver(words);
}
