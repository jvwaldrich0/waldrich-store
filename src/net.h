// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QObject>
#include <functional>
#include <memory>

// The little that the window itself reads from the network: the pictures of the page that is open, the news of Arch and
// what the AUR says. Always https, with a limit, and without a name of this computer or of the person.
class Net : public QObject
{
    Q_OBJECT

public:
    using Answer = std::function<void(const QByteArray &data, const QString &error)>;
    explicit Net(QString cache, QObject *parent = nullptr);
    void get(const QUrl &address, qint64 most, Answer answer);
    void picture(const QString &address, std::function<void(const QString &file)> answer); // empty: it isn't one
    void stop(); // what was asked for and isn't here yet
    bool plain = false; // for the tests: http too

    // "<p>", "<li>", "<pre>" as lines of plain text, whatever else is in there: [{kind, text}]
    static QJsonArray blocks(const QString &html);
    static QJsonArray news(const QByteArray &rss); // of Arch: [{title, at, link, blocks, manual}]
    static QString kindOf(const QByteArray &data); // png, jpg, webp, or nothing

private:
    const QString m_cache;
    std::unique_ptr<QNetworkAccessManager> m_manager; // only when it is used
};
