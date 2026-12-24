// SPDX-License-Identifier: GPL-3.0-or-later
#include "report.h"
#include "json.h"

#include <cerrno>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
int64_t clock(clockid_t which)
{
    timespec t{};
    clock_gettime(which, &t);
    return int64_t(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}
void all(int file, const std::string &text)
{
    for (size_t at = 0; file >= 0 && at < text.size();) {
        const ssize_t n = ::write(file, text.data() + at, text.size() - at);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return;
        at += size_t(n);
    }
}
}

Report::Report(std::string folder, std::string id, std::string kind)
    : m_folder(std::move(folder)), m_id(std::move(id)), m_kind(std::move(kind)), m_began(clock(CLOCK_REALTIME))
{
    mkdir(m_folder.c_str(), 0755);
    chmod(m_folder.c_str(), 0755); // whatever the umask is
    unlink((m_folder + "/log").c_str());
    m_log = open((m_folder + "/log").c_str(), O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0644);
    if (m_log >= 0)
        fchmod(m_log, 0644);
    write(true);
}

void Report::stage(const std::string &name, bool stoppable)
{
    m_stage = name;
    m_stoppable = stoppable;
    m_what.clear();
    m_done = m_total = 0;
    write(true);
}

void Report::step(const std::string &what, int64_t done, int64_t total)
{
    m_what = what;
    m_done = done;
    m_total = total;
    write(false);
}

void Report::log(const std::string &line) { all(m_log, line.ends_with('\n') ? line : line + '\n'); }

void Report::end(const std::string &result, const std::string &details)
{
    m_result = result;
    m_details = details;
    m_ended = clock(CLOCK_REALTIME);
    m_stoppable = false;
    write(true);
}

void Report::write(bool now)
{
    const int64_t at = clock(CLOCK_MONOTONIC);
    if (!now && at - m_written < 200)
        return;
    m_written = at;
    const std::string text = Json::object({{"id", Json::text(m_id)}, {"kind", Json::text(m_kind)}, {"pid", Json::number(getpid())}, {"stage", Json::text(m_stage)}, {"what", Json::text(m_what)}, {"done", Json::number(m_done)}, {"total", Json::number(m_total)}, {"stoppable", Json::yes(m_stoppable)}, {"began", Json::number(m_began)}, {"ended", Json::number(m_ended)}, {"result", Json::text(m_result)}, {"details", m_details}});
    const std::string path = m_folder + "/state.json", part = path + ".new";
    unlink(part.c_str());
    const int file = open(part.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (file < 0)
        return;
    fchmod(file, 0644);
    all(file, text);
    if (close(file) == 0)
        rename(part.c_str(), path.c_str());
}
