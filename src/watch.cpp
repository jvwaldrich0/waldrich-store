// SPDX-License-Identifier: GPL-3.0-or-later
#include "watch.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QStringList>

using namespace Qt::StringLiterals;

qint64 Watch::next(qint64 last, double luck) { return last + Day + qint64(qBound(0.0, luck, 1.0) * 6 * 3600); }
bool Watch::may(const Now &now) { return now.online && !now.battery && !now.metered; }

Watch::Count Watch::count(const QJsonObject &updates)
{
    Count out;
    out.packages = int(updates[u"arch"_s][u"updates"_s].toArray().size());
    for (const QJsonValue &one : updates[u"flatpak"_s][u"updates"_s].toArray())
        out.apps += one[u"app"_s].toBool();
    if (out.apps == 0 && !updates[u"flatpak"_s][u"updates"_s].toArray().isEmpty())
        out.apps = 1; // only runtimes
    out.firmware = int(updates[u"firmware"_s][u"updates"_s].toArray().size());
    return out;
}

QString Watch::sign(const QJsonObject &updates)
{
    QStringList all;
    for (const QJsonValue &one : updates[u"arch"_s][u"updates"_s].toArray())
        all << u"a "_s + one[u"name"_s].toString() + u' ' + one[u"version"_s].toString();
    for (const QJsonValue &one : updates[u"flatpak"_s][u"updates"_s].toArray())
        all << u"f "_s + one[u"installation"_s].toString() + u' ' + one[u"ref"_s].toString();
    for (const QJsonValue &one : updates[u"firmware"_s][u"updates"_s].toArray())
        all << u"w "_s + one[u"device"_s].toString() + u' ' + one[u"version"_s].toString();
    all.sort();
    return all.isEmpty() ? QString() : QString::fromLatin1(QCryptographicHash::hash(all.join(u'\n').toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

bool Watch::tell(const QString &sign, int count, const Told &told, qint64 now, int days)
{
    const qint64 since = now - told.at;
    return count > 0 && sign != told.sign && (told.at <= 0 || since < 0 || since >= days * Day - Day / 4); // a clock that was wrong doesn't silence it
}
