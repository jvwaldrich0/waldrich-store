// SPDX-License-Identifier: GPL-3.0-or-later
#include "service.h"
#include "words.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace
{
const QString Bell = u"org.freedesktop.Notifications"_s, BellPath = u"/org/freedesktop/Notifications"_s;
qint64 today() { return QDateTime::currentSecsSinceEpoch(); }

QVariant ask(const QString &service, const QString &path, const QString &interface, const QString &name)
{
    const auto call = QDBusMessage::createMethodCall(service, path, u"org.freedesktop.DBus.Properties"_s, u"Get"_s) << interface << name;
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 2000);
    return reply.type() == QDBusMessage::ReplyMessage ? reply.arguments().value(0).value<QDBusVariant>().variant() : QVariant();
}
QString compact(const QJsonObject &o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
}

Watch::Now Service::measure()
{
    Watch::Now out;
    out.battery = ask(u"org.freedesktop.UPower"_s, u"/org/freedesktop/UPower"_s, u"org.freedesktop.UPower"_s, u"OnBattery"_s).toBool();
    const uint metered = ask(u"org.freedesktop.NetworkManager"_s, u"/org/freedesktop/NetworkManager"_s, u"org.freedesktop.NetworkManager"_s, u"Metered"_s).toUInt();
    out.metered = metered == 1 || metered == 3; // yes, or it seems so
    const QVariant connected = ask(u"org.freedesktop.NetworkManager"_s, u"/org/freedesktop/NetworkManager"_s, u"org.freedesktop.NetworkManager"_s, u"State"_s);
    out.online = !connected.isValid() || connected.toUInt() == 70; // without NetworkManager nobody knows, so it is tried
    return out;
}

Service::Service(Around around, QObject *parent)
    : QObject(parent)
    , m_around(std::move(around))
    , m_job(m_around.job)
    , m_settings(QSettings::defaultFormat(), QSettings::UserScope, u"waldrich-store"_s, u"waldrich-stored"_s)
{
    m_hour.setTimerType(Qt::VeryCoarseTimer); // together with what else wakes up in that second
    m_hour.setInterval(3600 * 1000);
    connect(&m_hour, &QTimer::timeout, this, &Service::tick);
    m_calm.setSingleShot(true);
    m_calm.setInterval(5000); // pacman writes many files
    connect(&m_calm, &QTimer::timeout, this, &Service::touched);
    connect(&m_job, &Job::changed, this, [this] {
        if (const QString now = State(); now != m_said) {
            m_said = now;
            track();
            Q_EMIT Changed();
        }
    });
    connect(&m_job, &Job::ended, this, &Service::ended);
    const auto touch = [this](const QString &path) {
        if (!m_watcher.files().contains(path) && !m_watcher.directories().contains(path)) // a file that was replaced
            m_watcher.addPath(path);
        if (!m_job.active())
            m_calm.start();
    };
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, touch);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, touch);
}

bool Service::claim()
{
    auto bus = QDBusConnection::sessionBus();
    return bus.isConnected() && bus.registerObject(u"/Store"_s, this, QDBusConnection::ExportScriptableContents) && bus.registerService(QStringLiteral(APP_ID));
}

void Service::start()
{
    auto bus = QDBusConnection::sessionBus();
    bus.connect(Bell, BellPath, Bell, u"ActionInvoked"_s, this, SLOT(acted(uint, QString)));
    bus.connect(Bell, BellPath, Bell, u"NotificationClosed"_s, this, SLOT(closed(uint, uint)));
    if (QFile file(m_around.cache + u"/updates.json"_s); file.open(QIODevice::ReadOnly))
        m_updates = QJsonDocument::fromJson(file.readAll()).object();
    for (const QString &path : m_around.watched)
        if (QFile::exists(path))
            m_watcher.addPath(path);
    m_next = qMax(today() + m_around.pause, Watch::next(m_settings.value(u"looked"_s).toLongLong(), QRandomGenerator::global()->generateDouble()));
    if (m_settings.value(u"looked"_s).toLongLong() > today())
        m_next = today() + m_around.pause; // the clock was wrong
    m_job.resume();
    m_hour.start();
    look({u"arch"_s}); // from what is here
    if (m_around.pause < 3600)
        QTimer::singleShot(m_around.pause * 1000 + 1000, Qt::VeryCoarseTimer, this, &Service::tick);
}

int Service::option(const char *name) const
{
    const QString key = QString::fromLatin1(name);
    return m_settings.value(key, key == u"days" ? 7 : 1).toInt();
}

void Service::Set(const QString &name, int value)
{
    if (name == u"automatic" || name == u"notices")
        value = value != 0;
    else if (name == u"days")
        value = qBound(1, value, 60);
    else
        return;
    m_settings.setValue(name, value);
    m_settings.sync();
    Q_EMIT Changed();
}

void Service::tick()
{
    if (today() < m_next || !option("automatic") || m_job.active() || m_worker || !Watch::may(m_around.now()))
        return;
    look({u"online"_s});
}

void Service::Check(bool all) { look(all ? QStringList{u"online"_s, u"all"_s} : QStringList{u"online"_s}); }

void Service::look(const QStringList &words)
{
    if (m_worker) {
        m_after += words;
        m_after.removeDuplicates();
        return;
    }
    auto *worker = new QProcess(this);
    m_worker = worker;
    worker->setStandardErrorFile(QProcess::nullDevice());
    const auto over = [this, worker, words] {
        if (worker != m_worker)
            return;
        m_worker = nullptr;
        worker->deleteLater();
        QJsonObject news = QJsonDocument::fromJson(worker->readAllStandardOutput()).object();
        if (worker->exitStatus() == QProcess::NormalExit && worker->exitCode() == 127) // the loader didn't find a library
            news = {{u"arch"_s, QJsonObject{{u"problem"_s, u"rebuild"_s}}}};
        if (words.contains(u"online"_s) && !news.isEmpty()) {
            m_settings.setValue(u"looked"_s, today());
            m_settings.sync();
        }
        if (words.contains(u"online"_s))
            m_next = Watch::next(today(), QRandomGenerator::global()->generateDouble());
        found(news);
        if (!m_after.isEmpty())
            look(std::exchange(m_after, {}));
    };
    connect(worker, &QProcess::finished, this, over);
    connect(worker, &QProcess::errorOccurred, this, [over](QProcess::ProcessError error) { if (error == QProcess::FailedToStart) over(); });
    QTimer::singleShot(20 * 60 * 1000, worker, &QProcess::kill); // a server that never ends its answer
    worker->start(m_around.job.worker, QStringList{u"updates"_s} + words);
    Q_EMIT Changed();
}

void Service::found(const QJsonObject &news)
{
    const QJsonObject before = m_updates;
    for (const QString &part : {u"arch"_s, u"flatpak"_s, u"firmware"_s})
        if (news[part].isObject())
            m_updates[part] = news[part];
    if (news[u"online"_s].toBool())
        m_updates[u"at"_s] = news[u"at"_s];
    if (news.isEmpty() && m_updates.isEmpty())
        m_updates[u"arch"_s] = QJsonObject{{u"problem"_s, u"other"_s}};
    if (m_updates != before) {
        QDir().mkpath(m_around.cache);
        if (QSaveFile file(m_around.cache + u"/updates.json"_s); file.open(QIODevice::WriteOnly)) {
            file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
            file.write(QJsonDocument(m_updates).toJson(QJsonDocument::Compact));
            file.commit();
        }
        Q_EMIT Found();
    }
    Q_EMIT Changed();
    if (news[u"online"_s].toBool())
        notices();
    if (news[u"arch"_s].isObject())
        restart();
}

void Service::restart() // once for each time that the computer started
{
    QFile file(m_around.boot);
    const QString boot = file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.readAll()).trimmed() : QString();
    const QStringList why = m_updates[u"arch"_s][u"restart"_s].toVariant().toStringList();
    if (why.isEmpty() || boot.isEmpty() || !option("notices") || m_job.active() || m_settings.value(u"restart"_s).toString() == boot)
        return;
    m_settings.setValue(u"restart"_s, boot);
    m_settings.sync();
    if (!windowOpen())
        tell(tr("Restart the computer to finish the update"), Words::few(why), u"updates"_s);
}

void Service::touched()
{
    look({u"arch"_s});
    // Flatpak doesn't say what is new without asking. What waited is only shorter now if it was changed here, see ended()
    if (!m_updates[u"flatpak"_s][u"updates"_s].toArray().isEmpty() && Watch::may(m_around.now()))
        look({u"online"_s, u"flatpak"_s});
    Q_EMIT Found();
}

void Service::notices()
{
    if (!option("notices") || windowOpen())
        return;
    const Watch::Count count = Watch::count(m_updates);
    const QString sign = Watch::sign(m_updates);
    const Watch::Told told{m_settings.value(u"told"_s).toString(), m_settings.value(u"toldAt"_s).toLongLong()};
    if (Watch::tell(sign, count.all(), told, today(), option("days"))) {
        m_settings.setValue(u"told"_s, sign);
        m_settings.setValue(u"toldAt"_s, today());
        m_settings.sync();
        QStringList parts;
        if (count.packages)
            parts << tr("%n package(s) of the system", "", count.packages);
        if (count.apps)
            parts << tr("%n Flatpak app(s)", "", count.apps);
        if (count.firmware)
            parts << tr("firmware of %n device(s)", "", count.firmware);
        tell(tr("Updates are ready"), parts.join(u", "_s), u"updates"_s);
    }
}

void Service::track()
{
    if (!m_job.active() || windowOpen()) {
        delete m_tracker;
        return;
    }
    const QJsonObject state = QJsonDocument::fromJson(m_said.toUtf8()).object(), job = state[u"job"_s].toObject();
    const QJsonObject step = job[u"steps"_s].toArray().at(job[u"at"_s].toInt()).toObject();
    const QString word = step[u"words"_s][0].toString();
    if (!m_tracker)
        m_tracker = new Tracker(word == u"install" || word == u"remove" ? word : u"update"_s, state[u"title"_s].toString(), this);
    m_tracker->progress(state[u"title"_s].toString(), state[u"percent"_s].toInt());
}

void Service::ended()
{
    delete m_tracker;
    const QJsonObject job = m_job.state();
    const QString result = job[u"result"_s].toString();
    // what was updated doesn't wait any more; asking Flathub again would only say the same
    QJsonObject flatpak = m_updates[u"flatpak"_s].toObject(), firmware = m_updates[u"firmware"_s].toObject();
    for (const QJsonValue &step : job[u"steps"_s].toArray()) {
        const QStringList words = step[u"words"_s].toVariant().toStringList();
        if (step[u"result"_s] != u"done"_s)
            continue;
        QJsonArray left;
        const bool flat = step[u"kind"_s] == u"flatpak"_s;
        QJsonObject &part = flat ? flatpak : firmware;
        if (step[u"kind"_s] == u"arch"_s || part.isEmpty())
            continue;
        for (const QJsonValue &one : part[u"updates"_s].toArray())
            if (flat ? one[u"installation"_s] != words.value(1) || !words.mid(2).contains(one[u"ref"_s].toString()) : one[u"device"_s] != words.value(0))
                left.append(one);
        part[u"updates"_s] = left;
    }
    found({{u"flatpak"_s, flatpak.isEmpty() ? QJsonValue() : QJsonValue(flatpak)}, {u"firmware"_s, firmware.isEmpty() ? QJsonValue() : QJsonValue(firmware)}});
    look({u"arch"_s});
    Q_EMIT Found();
    if (windowOpen())
        return;
    const QJsonArray steps = job[u"steps"_s].toArray();
    const QString title = steps.size() > 1 ? tr("Updates") : steps.first()[u"title"_s].toString();
    if (result != u"stopped")
        tell(Words::result(result), title, u"job"_s);
}

QString Service::State() const
{
    const Watch::Count count = Watch::count(m_updates);
    const QJsonObject arch = m_updates[u"arch"_s].toObject();
    QJsonObject job = m_job.state();
    const double total = job[u"total"_s].toDouble();
    const int percent = total > 0 ? int(qBound(0.0, 100 * job[u"done"_s].toDouble() / total, 100.0)) : -1;
    const QJsonArray steps = job[u"steps"_s].toArray();
    QString title;
    if (steps.size() > 1 && !m_job.active())
        title = tr("Updates");
    else if (!steps.isEmpty())
        title = steps[qBound(0, job[u"at"_s].toInt(), int(steps.size()) - 1)][u"title"_s].toString();
    return compact({{u"count"_s, count.all()}, {u"packages"_s, count.packages}, {u"apps"_s, count.apps}, {u"firmware"_s, count.firmware}, {u"checking"_s, m_worker != nullptr}, {u"checked"_s, m_updates[u"at"_s]}, {u"problem"_s, arch[u"problem"_s].toString()}, {u"restart"_s, arch[u"restart"_s].toArray()}, {u"engine"_s, m_job.engine()},
        {u"options"_s, QJsonObject{{u"automatic"_s, option("automatic") != 0}, {u"notices"_s, option("notices") != 0}, {u"days"_s, option("days")}}}, {u"job"_s, job}, {u"title"_s, title}, {u"percent"_s, percent}});
}

QString Service::Updates() const { return compact(m_updates); }
QString Service::Start(const QString &steps) { return m_job.start(QJsonDocument::fromJson(steps.toUtf8()).array()); }
void Service::Stop() { m_job.stop(); }
void Service::Forget() { m_job.forget(); }
QString Service::Log() const { return m_job.log(); }

bool Service::windowOpen() const
{
    auto *bus = QDBusConnection::sessionBus().interface();
    return bus && bus->isServiceRegistered(QStringLiteral(APP_ID) + u".Window"_s);
}

void Service::Open(const QString &page)
{
    const QString window = QStringLiteral(APP_ID) + u".Window"_s;
    QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(window, u"/Window"_s, window, u"Show"_s) << page);
}

void Service::tell(const QString &title, const QString &text, const QString &page)
{
    auto call = QDBusMessage::createMethodCall(Bell, BellPath, Bell, u"Notify"_s);
    const QString open = tr("Open");
    const QVariantMap hints{{u"desktop-entry"_s, QStringLiteral(APP_ID)}, {u"urgency"_s, QVariant::fromValue(uchar(1))}, {u"category"_s, u"x-waldrich.store"_s}};
    call << u"Store"_s << 0u << QStringLiteral(APP_ID) << title << text.toHtmlEscaped() << QStringList{u"default"_s, open, u"open"_s, open} << hints << -1;
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch, page] {
        const QDBusPendingReply<uint> reply = *watch;
        watch->deleteLater();
        if (!reply.isError())
            m_shown.insert(reply.value(), page);
    });
}

void Service::acted(uint number, const QString &)
{
    if (const auto it = m_shown.constFind(number); it != m_shown.cend())
        Open(*it);
}

void Service::closed(uint number, uint)
{
    m_shown.remove(number);
}
