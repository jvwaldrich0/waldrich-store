// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>

// One change after another: of the Arch packages by the engine, of Flatpak and firmware by the worker. None of them is a
// child that ends with this program: they write how far they are into a file, and this only reads it. A service that starts
// again finds the job where it is.
class Job : public QObject
{
    Q_OBJECT

public:
    struct Places {
        QStringList engine; // what starts it: pkexec and its path
        QString worker;
        QString engineState, ownState; // the folders with state.json and log
        static Places real();
    };
    explicit Job(Places places = Places::real(), QObject *parent = nullptr);

    // [{kind: arch|flatpak|firmware, digest, words: […], title}]. An answer: why not (busy, request, engine)
    QString start(const QJsonArray &steps);
    void stop();
    void forget(); // the one that ended
    void resume(); // what an earlier run of the service started
    bool active() const { return m_state[QLatin1String("active")].toBool(); }
    bool engine() const; // is it installed
    // {active, id, steps: [{kind, title, result, details}], at, asking, stage, what, done, total, stoppable, result, restart}
    QJsonObject state() const { return m_state; }
    QString logFile() const { return m_places.ownState + QLatin1String("/last.log"); }
    QString log() const; // the end of it, with what the running step wrote so far

Q_SIGNALS:
    void changed();
    void ended(); // the whole job

private:
    void next();
    void follow();
    void stepEnded(const QString &result, const QJsonObject &details);
    QJsonObject step() const;
    QString folder() const; // of the running step
    void set(const QJsonObject &values);
    void keep() const;

    const Places m_places;
    QJsonObject m_state;
    QTimer m_timer;
    QPointer<QProcess> m_front; // pkexec, which passes on a wish to stop
    qint64 m_pid = 0;
    bool m_stopped = false;
    int m_silent = 0;
};
