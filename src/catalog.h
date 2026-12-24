// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDataStream>
#include <QHash>
#include <QIODevice>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <atomic>

// The apps that the sources know, one entry for each app however many sources have it. The descriptions come from the
// AppStream files that the sources publish; they are read once and kept in a short form, as those files are large.
namespace Catalog
{
struct Source {
    QString kind; // arch or flatpak
    QString name; // the package, or the ref
    QString repo; // the repository, or the remote
    QString installation; // of a Flatpak: user, or the name of a system-wide one
    QString version;
    qint64 details = -1; // where they are in the file of details
};

struct App {
    QString id, name, summary, developer, license, icon, stock; // icon: a file here. stock: a name of an icon theme
    QStringList categories;
    QString words; // what search looks in, folded: name, ids, keywords, summary, one a line
    qint64 released = 0;
    bool program = false; // something to open, and not an addon, a font or a runtime
    bool verified = false; // the remote says that who made the app publishes it
    QList<Source> sources;
};

struct Feed { // one file of descriptions
    QString path, icons, kind, repo, installation;
};

struct Data {
    QString stamp;
    QList<App> apps;
};

QString fold(const QString &text); // without accents and capitals
QString key(const QString &id); // the same for "org.kde.kate" and "org.kde.Kate.desktop"

// The feeds that exist: of Arch, one for each repository, and of each remote {installation, name, appstream}
QList<Feed> feeds(const QString &swcatalog, const QStringList &repos, const QJsonArray &remotes);
QString stamp(const QList<Feed> &feeds, const QString &language); // changes when one of them does

Data build(const QList<Feed> &feeds, const QString &language, QIODevice *details, const std::atomic_bool *stop = nullptr);
bool save(const Data &data, const QString &file);
bool load(Data &data, const QString &file);
// {blocks: [{kind: p|li|code, text}], pictures: [{small, large, text}], links: {homepage: …}, news: [{version, at, blocks}], launch: what opens it}
QJsonObject details(const QString &file, qint64 at);

// How well an app fits the words that somebody typed, each already folded. 0: not at all
int rank(const QString &words, const QStringList &typed);
extern const QList<std::pair<QString, QStringList>> Groups; // of the window, and the categories of AppStream in each
}
