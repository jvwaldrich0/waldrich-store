// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <QString>

// When to look for updates and when to say something. Times are seconds
namespace Watch
{
struct Now {
    bool battery = false, metered = false, online = true;
};
const qint64 Day = 24 * 3600;

qint64 next(qint64 last, double luck); // the time of the next look: a day later and up to six hours more, so that not everybody asks at once
bool may(const Now &now); // look now, without being asked

struct Count {
    int packages = 0, apps = 0, firmware = 0; // packages of Arch, Flatpaks, devices
    int all() const { return packages + apps + firmware; }
};
Count count(const QJsonObject &updates); // as the worker writes them
QString sign(const QJsonObject &updates); // the same as long as the same updates wait

struct Told {
    QString sign;
    qint64 at = 0;
};
bool tell(const QString &sign, int count, const Told &told, qint64 now, int days); // days: at most one notice in so many
}
