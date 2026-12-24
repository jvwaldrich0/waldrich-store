// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// What a piece of work tells while it runs: a small file that whoever wants reads, so that a window can close, crash or
// come back without the work noticing. Next to it, a log with everything that was said.
class Report
{
public:
    // folder: made when it isn't there. id: from the one who asked, to know its own work again
    Report(std::string folder, std::string id, std::string kind);
    void stage(const std::string &name, bool stoppable); // preparing, downloading, checking, changing, finishing
    void step(const std::string &what, int64_t done, int64_t total); // bytes while it downloads, else things
    void log(const std::string &line);
    void end(const std::string &result, const std::string &details = "{}"); // details is JSON
    const std::string &folder() const { return m_folder; }

private:
    void write(bool now);

    std::string m_folder, m_id, m_kind, m_stage = "preparing", m_what, m_result, m_details = "{}";
    int64_t m_done = 0, m_total = 0, m_began = 0, m_ended = 0, m_written = 0;
    bool m_stoppable = true;
    int m_log = -1;
};
