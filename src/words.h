// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// What the codes of the engine and the worker mean, in the person's language
namespace Words
{
struct Said {
    QString title, text;
};
Said problem(const QString &code, const QStringList &items);
struct Permission {
    QString text, glyph;
    int weight = 0; // 0: usual, 1: worth knowing, 2: reaches far
};
Permission permission(const QString &token); // as the worker writes them: "filesystem:home"
QString result(const QString &result); // of a job: done, errors, failed, broken, stopped
QString size(qint64 bytes);
QString when(qint64 seconds); // a day
QString few(const QStringList &items, int most = 6); // "a, b, c and 4 more"
QString plain(QString text, int most = 400); // somebody else's text in one line, without control characters and marks that turn it
}
