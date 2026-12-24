// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "job.h"
#include "tracker.h"
#include "watch.h"

#include <QFileSystemWatcher>
#include <QHash>
#include <QSettings>
#include <functional>

// What the window and Dynamic Island see: the updates that wait, and the job that runs. It looks for updates now and then,
// says it once, and never installs anything by itself.
class Service : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.jvwaldrich0.VitroStore")

public:
    struct Around { // the tests have their own
        Job::Places job = Job::Places::real();
        std::function<Watch::Now()> now = [] { return measure(); };
        QString cache; // the folder of updates.json
        QStringList watched{QStringLiteral("/var/lib/pacman/local"), QStringLiteral("/var/lib/flatpak/.changed")};
        QString boot = QStringLiteral("/proc/sys/kernel/random/boot_id");
        qint64 pause = 600; // seconds after the start before the first look
    };
    explicit Service(Around around, QObject *parent = nullptr);
    bool claim();
    void start();
    static Watch::Now measure(); // asks UPower and NetworkManager

public Q_SLOTS:
    // {count, packages, apps, firmware, checking, checked, problem, restart: […], engine, options: {automatic, notices, days},
    //  job: {…}, title: of the job, percent: -1 if nobody knows}
    Q_SCRIPTABLE QString State() const;
    Q_SCRIPTABLE QString Updates() const; // everything that the worker found
    Q_SCRIPTABLE void Check(bool all); // asks the sources now. all: also for newer descriptions of the apps and the firmware
    Q_SCRIPTABLE QString Start(const QString &steps); // see Job::start
    Q_SCRIPTABLE void Stop();
    Q_SCRIPTABLE void Forget(); // the result of the last job was seen
    Q_SCRIPTABLE QString Log() const;
    Q_SCRIPTABLE void Set(const QString &option, int value);
    Q_SCRIPTABLE void Open(const QString &page); // the window, there

Q_SIGNALS:
    Q_SCRIPTABLE void Changed();
    Q_SCRIPTABLE void Found(); // other updates than before, or other packages

private Q_SLOTS:
    void acted(uint number, const QString &action);
    void closed(uint number, uint reason);

private:
    void tick();
    void look(const QStringList &words); // runs the worker
    void found(const QJsonObject &news);
    void touched(); // somebody changed packages, this program or another
    void tell(const QString &title, const QString &text, const QString &page);
    void notices();
    void restart();
    void ended();
    void track(); // shows the job on the desktop
    bool windowOpen() const;
    int option(const char *name) const;

    const Around m_around;
    Job m_job;
    QSettings m_settings;
    QJsonObject m_updates;
    QTimer m_hour, m_calm;
    QFileSystemWatcher m_watcher;
    QPointer<QProcess> m_worker;
    QPointer<Tracker> m_tracker;
    QStringList m_after; // what to look at when the worker is done
    QHash<uint, QString> m_shown;
    qint64 m_next = 0;
    QString m_said; // the state that was told last
};
