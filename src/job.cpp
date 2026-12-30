// SPDX-License-Identifier: GPL-3.0-or-later
#include "job.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <cerrno>
#include <csignal>
#include <sys/stat.h>

using namespace Qt::StringLiterals;

namespace
{
QJsonObject read(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.read(8'000'000)).object() : QJsonObject();
}
QByteArray tail(const QString &path, qint64 most)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    if (file.size() > most) {
        file.seek(file.size() - most);
        file.readLine();
    }
    return file.read(most);
}
bool lives(qint64 pid) { return pid > 1 && (kill(pid_t(pid), 0) == 0 || errno == EPERM); }
}

Job::Places Job::Places::real()
{
    const QString own = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + u"/waldrich-store"_s;
    return {{u"pkexec"_s, QStringLiteral(ENGINE_DIR) + u"/waldrich-store-engine"_s}, QCoreApplication::applicationDirPath() + u"/waldrich-store-worker"_s, u"/run/waldrich-store"_s, own};
}

Job::Job(Places places, QObject *parent)
    : QObject(parent)
    , m_places(std::move(places))
{
    m_timer.setInterval(250);
    connect(&m_timer, &QTimer::timeout, this, &Job::follow);
}

bool Job::engine() const { return QFile::exists(m_places.engine.constLast()); }
QJsonObject Job::step() const { return m_state[u"steps"_s][m_state[u"at"_s].toInt()].toObject(); }
QString Job::folder() const { return step()[u"kind"_s] == u"arch"_s ? m_places.engineState : m_places.ownState; }

void Job::set(const QJsonObject &values)
{
    const QJsonObject before = m_state;
    for (auto it = values.begin(); it != values.end(); ++it)
        m_state.insert(it.key(), it.value());
    if (m_state != before)
        Q_EMIT changed();
}

void Job::keep() const
{
    QDir().mkpath(m_places.ownState);
    chmod(QFile::encodeName(m_places.ownState).constData(), 0700);
    QSaveFile file(m_places.ownState + u"/job.json"_s);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(m_state).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

QString Job::start(const QJsonArray &steps)
{
    static const QRegularExpression digest(u"^[0-9a-f]{64}$"_s);
    if (active())
        return u"busy"_s;
    QJsonArray clean;
    for (const QJsonValue &one : steps) {
        const QString kind = one[u"kind"_s].toString();
        const QStringList words = one[u"words"_s].toVariant().toStringList();
        if ((kind != u"arch" && kind != u"flatpak" && kind != u"firmware") || !digest.match(one[u"digest"_s].toString()).hasMatch() || words.isEmpty() || words.contains(QString()))
            return u"request"_s;
        if (kind == u"arch" && !engine())
            return u"engine"_s;
        clean.append(QJsonObject{{u"kind"_s, kind}, {u"digest"_s, one[u"digest"_s]}, {u"words"_s, QJsonArray::fromStringList(words)}, {u"title"_s, one[u"title"_s].toString().left(200)}});
    }
    if (clean.isEmpty() || clean.size() > 8)
        return u"request"_s;
    m_stopped = false;
    QFile::remove(logFile());
    m_state = {{u"active"_s, true}, {u"steps"_s, clean}, {u"at"_s, -1}};
    next();
    return {};
}

void Job::next()
{
    const int at = m_state[u"at"_s].toInt() + 1;
    const QJsonArray steps = m_state[u"steps"_s].toArray();
    m_pid = 0;
    m_silent = 0;
    if (at >= steps.size()) {
        m_timer.stop();
        // the worst of them is what it all came to
        static const QStringList order{u"done"_s, u"errors"_s, u"stopped"_s, u"failed"_s, u"broken"_s};
        int worst = 0;
        bool restart = false;
        for (const QJsonValue &one : steps) {
            worst = qMax(worst, int(order.indexOf(one[u"result"_s].toString(u"stopped"_s))));
            restart = restart || one[u"details"_s][u"restart"_s].toBool();
        }
        set({{u"active"_s, false}, {u"asking"_s, false}, {u"stoppable"_s, false}, {u"result"_s, order[worst]}, {u"restart"_s, restart}});
        keep();
        Q_EMIT ended();
        return;
    }
    const QJsonObject one = steps[at].toObject();
    const QString id = QUuid::createUuid().toString(QUuid::Id128).left(16);
    const bool arch = one[u"kind"_s] == u"arch"_s;
    set({{u"at"_s, at}, {u"id"_s, id}, {u"asking"_s, arch}, {u"stage"_s, u"preparing"_s}, {u"what"_s, QString()}, {u"done"_s, 0}, {u"total"_s, 0}, {u"stoppable"_s, true}});
    keep();
    const QStringList words = QStringList{id, one[u"digest"_s].toString()} + one[u"words"_s].toVariant().toStringList();
    if (!arch) {
        if (!QProcess::startDetached(m_places.worker, QStringList{one[u"kind"_s].toString() + u"-run"_s} + words, u"/"_s, &m_pid))
            return stepEnded(u"failed"_s, {{u"problems"_s, QJsonArray{QJsonObject{{u"code"_s, u"other"_s}, {u"items"_s, QJsonArray{m_places.worker}}}}}});
        m_timer.start();
        return;
    }
    auto *front = new QProcess(this);
    m_front = front;
    front->setProgram(m_places.engine.constFirst());
    front->setArguments(m_places.engine.mid(1) + words);
    connect(front, &QProcess::readyReadStandardOutput, this, [this, front] {
        if (front == m_front && front->readAllStandardOutput().startsWith("started")) {
            set({{u"asking"_s, false}});
            keep();
            m_timer.start();
        }
    });
    const auto over = [this, front, id](int code) {
        front->deleteLater();
        if (m_state[u"id"_s] != id || !active() || !m_state[u"asking"_s].toBool())
            return; // it went on without it
        // pkexec: 126 the person closed the question, 127 not allowed. The engine: 3 at work already
        const QString text = QString::fromLocal8Bit(front->readAllStandardError()).trimmed().right(400);
        const QString why = text.contains(u"shared libraries"_s) ? u"rebuild"_s // 127 too, from the loader
            : code == 126 || code == 127 ? u"denied"_s : code == 3 ? u"busy"_s : u"other"_s;
        stepEnded(m_stopped ? u"stopped"_s : u"failed"_s, m_stopped ? QJsonObject() : QJsonObject{{u"problems"_s, QJsonArray{QJsonObject{{u"code"_s, why}, {u"items"_s, text.isEmpty() || why != u"other" ? QJsonArray() : QJsonArray{text}}}}}});
    };
    connect(front, &QProcess::finished, this, [over](int code, QProcess::ExitStatus how) { over(how == QProcess::NormalExit ? code : -1); });
    connect(front, &QProcess::errorOccurred, this, [over](QProcess::ProcessError error) { if (error == QProcess::FailedToStart) over(-1); });
    front->start();
}

void Job::follow()
{
    const QJsonObject now = read(folder() + u"/state.json"_s);
    if (now[u"id"_s] != m_state[u"id"_s]) { // it didn't begin to write yet, or never will
        if (++m_silent > 40 && !lives(m_pid))
            stepEnded(u"failed"_s, {{u"problems"_s, QJsonArray{QJsonObject{{u"code"_s, u"died"_s}, {u"items"_s, QJsonArray()}}}}});
        return;
    }
    m_pid = now[u"pid"_s].toInteger();
    if (const QString result = now[u"result"_s].toString(); !result.isEmpty())
        return stepEnded(result, now[u"details"_s].toObject());
    if (!lives(m_pid) && ++m_silent > 4) // its last words may be on their way
        return stepEnded(u"broken"_s, {{u"problems"_s, QJsonArray{QJsonObject{{u"code"_s, u"died"_s}, {u"items"_s, QJsonArray()}}}}});
    set({{u"stage"_s, now[u"stage"_s]}, {u"what"_s, now[u"what"_s]}, {u"done"_s, now[u"done"_s]}, {u"total"_s, now[u"total"_s]}, {u"stoppable"_s, now[u"stoppable"_s].toBool() && !m_stopped && (m_front || step()[u"kind"_s] != u"arch"_s)}});
}

void Job::stepEnded(const QString &result, const QJsonObject &details)
{
    m_timer.stop();
    if (QFile log(logFile()); log.open(QIODevice::WriteOnly | QIODevice::Append)) {
        log.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        if (read(folder() + u"/state.json"_s)[u"id"_s] == m_state[u"id"_s])
            log.write(tail(folder() + u"/log"_s, 1'000'000));
    }
    QJsonArray steps = m_state[u"steps"_s].toArray();
    const int at = m_state[u"at"_s].toInt();
    QJsonObject one = step();
    one[u"result"_s] = result;
    one[u"details"_s] = details;
    steps[at] = one;
    const bool enough = m_stopped || result == u"stopped" || result == u"broken" || details[u"problems"_s][0][u"code"_s] == u"denied"_s;
    m_front = nullptr;
    set({{u"steps"_s, steps}, {u"at"_s, enough ? int(steps.size()) : at}, {u"asking"_s, false}});
    next();
}

void Job::stop()
{
    if (!active() || m_stopped)
        return;
    m_stopped = true;
    set({{u"stoppable"_s, false}});
    if (m_state[u"asking"_s].toBool()) {
        if (m_front)
            m_front->terminate(); // nothing began
    } else if (step()[u"kind"_s] == u"arch"_s) {
        if (m_front)
            m_front->write("stop\n");
    } else if (m_pid > 1)
        kill(pid_t(m_pid), SIGINT);
}

void Job::forget()
{
    if (active())
        return;
    m_state = {};
    QFile::remove(m_places.ownState + u"/job.json"_s);
    Q_EMIT changed();
}

void Job::resume()
{
    m_state = read(m_places.ownState + u"/job.json"_s);
    if (!active())
        return;
    if (m_state[u"asking"_s].toBool() && read(folder() + u"/state.json"_s)[u"id"_s] != m_state[u"id"_s])
        return stepEnded(u"stopped"_s, {}); // the question for the password went away with the service
    m_state[u"asking"_s] = false;
    m_timer.start();
}

QString Job::log() const
{
    QByteArray all = tail(logFile(), 200'000);
    if (active() && read(folder() + u"/state.json"_s)[u"id"_s] == m_state[u"id"_s])
        all += tail(folder() + u"/log"_s, 200'000);
    return QString::fromUtf8(all);
}
