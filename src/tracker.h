// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

// Tells the desktop how a change goes while the window is closed, by the way of KDE's own jobs: Plasma shows it with its
// copies and downloads, and Waldrich Island on its pill. How it ended is told by the service, so nobody tells it twice.
class Tracker : public QObject
{
    Q_OBJECT

public:
    Tracker(const QString &kind, const QString &title, QObject *parent); // kind: "install", "update" or "remove", for the island
    ~Tracker() override;
    void progress(const QString &title, int percent); // below 0: nobody knows

private:
    void begin();
    void send(const QVariantMap &what);
    QString m_view;
    QVariantMap m_about;
    QElapsedTimer m_clock;
    QTimer m_wait;
};
