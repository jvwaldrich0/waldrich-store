// SPDX-License-Identifier: GPL-3.0-or-later
#include "store.h"
#include "words.h"

#include <QClipboard>
#include <QCollator>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace
{
const QString Name = QStringLiteral(APP_ID), Path = u"/Store"_s;
const qsizetype Most = 400; // lines of a search. Nobody reads more, and the words can be more exact
QString keyOf(const Catalog::Source &s) { return s.kind + u':' + s.installation + u':' + s.name; }
QString keyOf(const Catalog::App &a) { return a.id + u'|' + keyOf(a.sources.constFirst()); }
bool aurName(const QString &name)
{
    static const QRegularExpression fine(u"^[a-z0-9@_+][a-z0-9@._+-]*$"_s);
    return name.size() < 200 && fine.match(name).hasMatch();
}
const QHash<QString, QString> Glyphs{{u"internet"_s, u"wifi"_s}, {u"office"_s, u"description"_s}, {u"graphics"_s, u"palette"_s}, {u"media"_s, u"movie"_s}, {u"games"_s, u"game"_s}, {u"education"_s, u"school"_s}, {u"development"_s, u"code"_s}, {u"tools"_s, u"build"_s}, {u"system"_s, u"tune"_s}};
// Free programs that many people know, for the first page
const QStringList Picks{u"org.kde.krita"_s, u"org.blender.blender"_s, u"org.inkscape.inkscape"_s, u"org.gimp.gimp"_s, u"org.videolan.vlc"_s, u"org.mozilla.firefox"_s, u"firefox"_s, u"org.kde.kdenlive"_s, u"com.obsproject.studio"_s, u"org.audacityteam.audacity"_s, u"org.mozilla.thunderbird"_s, u"org.libreoffice.libreoffice"_s, u"org.godotengine.godot"_s, u"org.kde.kate"_s, u"org.qbittorrent.qbittorrent"_s, u"net.lutris.lutris"_s};
}

// ---- A list

Rows::Rows(Store *store)
    : QAbstractListModel(store)
    , m_store(store)
{
}

QVariant Rows::data(const QModelIndex &index, int role) const { return role == Qt::UserRole && index.row() >= 0 && index.row() < m_rows.size() ? QVariant(m_store->row(m_rows[index.row()])) : QVariant(); }
QVariantMap Rows::at(int i) const { return i >= 0 && i < m_rows.size() ? m_store->row(m_rows[i]) : QVariantMap(); }

void Rows::set(const QList<Row> &rows)
{
    if (rows == m_rows)
        return refresh();
    beginResetModel();
    m_rows = rows;
    endResetModel();
    Q_EMIT countChanged();
}

void Rows::refresh()
{
    if (!m_rows.isEmpty())
        Q_EMIT dataChanged(index(0), index(int(m_rows.size()) - 1));
}

// ---- The start

Store::Around Store::Around::real()
{
    Around out;
    out.worker = QCoreApplication::applicationDirPath() + u"/waldrich-store-worker"_s;
    out.cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/waldrich-store"_s;
    out.language = QLocale().name();
    return out;
}

Store::Store(Around around, QObject *parent)
    : QObject(parent)
    , m_around(std::move(around))
    , m_net(m_around.cache + u"/pictures"_s)
    , m_review([this](const QStringList &words, std::function<void(const QByteArray &)> answer) { ask(words, std::move(answer)); })
    , m_rows(this)
{
    m_net.plain = m_around.plain;
    QDir().mkpath(m_around.cache);
    QFile::setPermissions(m_around.cache, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    for (const QFileInfo &old : QDir(m_around.cache + u"/pictures"_s).entryInfoList(QDir::Files)) // of pages that were open long ago
        if (old.lastModified().daysTo(QDateTime::currentDateTime()) > 14)
            QFile::remove(old.filePath());
    m_soon.setSingleShot(true);
    m_soon.setInterval(0);
    connect(&m_soon, &QTimer::timeout, this, [this] {
        index();
        dress();
        again();
        fill();
        Q_EMIT catalogChanged();
    });
    Catalog::load(m_data, m_around.cache + u"/catalog"_s);
    if (ready())
        m_soon.start();

    auto bus = QDBusConnection::sessionBus();
    bus.connect(Name, Path, Name, u"Changed"_s, this, SLOT(fetch()));
    bus.connect(Name, Path, Name, u"Found"_s, this, SLOT(fetchUpdates()));
    auto *watcher = new QDBusServiceWatcher(Name, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &Store::fetch);
    fetch();
    fetchUpdates();
}

Store::~Store()
{
    m_stop = true;
    m_building.waitForFinished();
}

qreal Store::pace() const
{
    return qBound(0.0, QSettings(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/kdeglobals"_s, QSettings::IniFormat).value(u"KDE/AnimationDurationFactor"_s, 1.0).toDouble(), 4.0);
}

void Store::ask(const QStringList &words, std::function<void(const QByteArray &)> answer)
{
    auto *worker = new QProcess(this);
    worker->setStandardErrorFile(QProcess::nullDevice());
    const auto over = [worker, answer = std::move(answer)] {
        worker->disconnect();
        worker->deleteLater();
        answer(worker->exitStatus() == QProcess::NormalExit && worker->exitCode() == 127 ? QByteArray(R"({"problems":[{"code":"rebuild"}]})") : worker->readAllStandardOutput()); // the loader didn't find a library
    };
    connect(worker, &QProcess::finished, this, over);
    connect(worker, &QProcess::errorOccurred, this, [over](QProcess::ProcessError error) { if (error == QProcess::FailedToStart) over(); });
    worker->start(m_around.worker, words);
}

void Store::refresh()
{
    ask({u"packages"_s}, [this](const QByteArray &all) {
        m_packages.clear();
        for (const QString &line : QString::fromUtf8(all).split(u'\n')) {
            const QStringList f = line.split(u'\t');
            if (f.size() == 11)
                m_packages.insert(f[1], {f[0], f[2], f[5], f[8], f[9], f[10], f[3].toLongLong(), f[4].toLongLong(), f[7].toLongLong(), f[6] == u"1"});
        }
        m_havePackages = true;
        m_soon.start();
    });
    ask({u"flatpak-list"_s}, [this](const QByteArray &all) {
        const QJsonObject o = QJsonDocument::fromJson(all).object();
        m_remotes = o[u"remotes"_s].toArray();
        m_flatpaks.clear();
        for (const QJsonValue &one : o[u"installed"_s].toArray())
            m_flatpaks.append({one[u"installation"_s].toString(), one[u"ref"_s].toString(), one[u"id"_s].toString(), one[u"name"_s].toString(), one[u"version"_s].toString(), one[u"remote"_s].toString(), one[u"end"_s].toString(), one[u"size"_s].toInteger(), one[u"app"_s].toBool()});
        m_haveFlatpaks = true;
        m_soon.start();
        rebuild();
    });
}

void Store::rebuild()
{
    if (m_building.isRunning())
        return;
    QStringList repos;
    for (const QString &one : QDir(m_around.swcatalog + u"/xml"_s).entryList({u"*.xml.gz"_s, u"*.xml"_s}, QDir::Files))
        repos << one.section(u".xml"_s, 0, 0);
    repos.removeDuplicates();
    const QList<Catalog::Feed> feeds = Catalog::feeds(m_around.swcatalog, repos, m_remotes);
    const QString stamp = Catalog::stamp(feeds, m_around.language);
    if (stamp == m_data.stamp)
        return;
    const QString cache = m_around.cache;
    m_building = QtConcurrent::run([this, feeds, cache, stamp, language = m_around.language] {
        const QString name = cache + u"/details-"_s + QString::fromLatin1(QCryptographicHash::hash(stamp.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
        QFile details(name);
        Catalog::Data out = Catalog::build(feeds, language, details.open(QIODevice::WriteOnly) ? &details : nullptr, &m_stop);
        details.close();
        if (!m_stop && Catalog::save(out, cache + u"/catalog"_s))
            for (const QString &old : QDir(cache).entryList({u"details-*"_s}, QDir::Files))
                if (cache + u'/' + old != name)
                    QFile::remove(cache + u'/' + old);
        return out;
    });
    auto *watcher = new QFutureWatcher<Catalog::Data>(this);
    connect(watcher, &QFutureWatcher<Catalog::Data>::finished, this, [this, watcher] {
        watcher->deleteLater();
        m_data = watcher->result();
        m_soon.start();
        rebuild(); // in case that something changed meanwhile
    });
    watcher->setFuture(m_building);
    Q_EMIT catalogChanged();
}

// ---- What there is

void Store::index()
{
    m_places.clear();
    m_flatpakAt.clear();
    for (int i = 0; i < m_flatpaks.size(); ++i)
        m_flatpakAt.insert(m_flatpaks[i].installation + u':' + m_flatpaks[i].ref, i);
    for (const bool program : {true, false}) // the program comes before the addon of the same package
        for (int i = 0; i < m_data.apps.size(); ++i) {
            Catalog::App &app = m_data.apps[i];
            if (app.program != program)
                continue;
            if (m_havePackages) // a repository that isn't in pacman.conf, or an older description
                app.sources.removeIf([this](const Catalog::Source &s) { return s.kind == u"arch" && !m_packages.contains(s.name); });
            if (app.sources.isEmpty())
                continue;
            const Row row{i, {}, -1};
            m_places.insert(keyOf(app), row);
            for (const Catalog::Source &source : std::as_const(app.sources))
                m_places.tryInsert(keyOf(source), row);
        }
}

bool Store::isInstalled(const Catalog::Source &source) const
{
    return source.kind == u"arch" ? !m_packages.value(source.name).installed.isEmpty() : m_flatpakAt.contains(source.installation + u':' + source.name);
}

QString Store::iconOf(const Catalog::App &app) const { return app.icon.isEmpty() ? QString() : QUrl::fromLocalFile(app.icon).toString(); }

QStringList Store::sources() const
{
    QStringList out;
    if (!m_packages.isEmpty())
        out << u"Arch Linux"_s;
    for (const QJsonValue &one : m_remotes)
        if (const QString title = Words::plain(one[u"title"_s].toString().isEmpty() ? one[u"name"_s].toString() : one[u"title"_s].toString(), 60); !out.contains(title))
            out << title;
    return out;
}

QVariantMap Store::row(const Row &row) const
{
    if (row.app >= 0 && row.app < m_data.apps.size()) {
        const Catalog::App &app = m_data.apps[row.app];
        bool there = false, waits = false;
        qint64 size = 0, at = 0;
        QStringList from;
        for (const Catalog::Source &source : app.sources) {
            const bool mine = isInstalled(source);
            there = there || mine;
            waits = waits || m_waiting.contains(keyOf(source));
            const QString name = source.kind == u"arch" ? u"Arch"_s : u"Flatpak"_s;
            if (!from.contains(name))
                from << name;
            if (mine && source.kind == u"arch") {
                size = m_packages[source.name].size;
                at = m_packages[source.name].at;
            } else if (mine)
                size = m_flatpaks[m_flatpakAt[source.installation + u':' + source.name]].size;
        }
        return {{u"key"_s, app.sources.isEmpty() ? QString() : keyOf(app)}, {u"name"_s, Words::plain(app.name, 120)}, {u"summary"_s, Words::plain(app.summary, 240)}, {u"icon"_s, iconOf(app)}, {u"theme"_s, app.stock.isEmpty() ? app.id : app.stock}, {u"installed"_s, there}, {u"update"_s, waits}, {u"from"_s, from.join(u" · "_s)}, {u"kind"_s, app.program ? u"app"_s : u"addon"_s}, {u"size"_s, double(size)}, {u"at"_s, double(at)}, {u"released"_s, double(app.released)}};
    }
    if (!row.package.isEmpty()) {
        const Package one = m_packages.value(row.package);
        const QString key = u"arch::"_s + row.package;
        return {{u"key"_s, key}, {u"name"_s, row.package}, {u"summary"_s, Words::plain(one.text, 240)}, {u"icon"_s, QString()}, {u"theme"_s, QString()}, {u"installed"_s, !one.installed.isEmpty()}, {u"update"_s, m_waiting.contains(key)}, {u"from"_s, one.repo.isEmpty() ? tr("No repository") : u"Arch"_s}, {u"kind"_s, u"package"_s}, {u"size"_s, double(one.size)}, {u"at"_s, double(one.at)}};
    }
    if (row.flatpak >= 0 && row.flatpak < m_flatpaks.size()) {
        const Flatpak &one = m_flatpaks[row.flatpak];
        const QString key = u"flatpak:"_s + one.installation + u':' + one.ref;
        return {{u"key"_s, key}, {u"name"_s, Words::plain(one.name.isEmpty() ? one.id : one.name, 120)}, {u"summary"_s, one.app ? one.id : tr("What Flatpak apps run on")}, {u"icon"_s, QString()}, {u"theme"_s, one.id}, {u"installed"_s, true}, {u"update"_s, m_waiting.contains(key)}, {u"from"_s, u"Flatpak"_s}, {u"kind"_s, one.app ? u"app"_s : u"package"_s}, {u"size"_s, double(one.size)}, {u"at"_s, 0.0}};
    }
    return {};
}

const Row *Store::find(const QString &key) const
{
    if (const auto it = m_places.constFind(key); it != m_places.cend())
        return &*it;
    static thread_local Row other;
    const QString name = key.section(u':', 2);
    if (key.startsWith(u"arch::"_s) && m_packages.contains(name)) {
        other = {-1, name, -1};
        return &other;
    }
    if (const auto it = m_flatpakAt.constFind(key.section(u':', 1)); key.startsWith(u"flatpak:"_s) && it != m_flatpakAt.cend()) {
        other = {-1, {}, *it};
        return &other;
    }
    return nullptr;
}

QString Store::titleOf(const QString &key) const
{
    const Row *row = find(key);
    return row ? this->row(*row)[u"name"_s].toString() : key.section(u':', 2);
}

QVariantList Store::groups() const
{
    QHash<QString, int> counts;
    for (const Catalog::App &app : m_data.apps)
        if (app.program && !app.sources.isEmpty())
            for (const auto &[id, categories] : Catalog::Groups)
                counts[id] += std::any_of(categories.cbegin(), categories.cend(), [&](const QString &one) { return app.categories.contains(one); });
    const QHash<QString, QString> names{{u"internet"_s, tr("Internet")}, {u"office"_s, tr("Office")}, {u"graphics"_s, tr("Graphics")}, {u"media"_s, tr("Sound and video")}, {u"games"_s, tr("Games")}, {u"education"_s, tr("Education and science")}, {u"development"_s, tr("Development")}, {u"tools"_s, tr("Tools")}, {u"system"_s, tr("System")}};
    QVariantList out;
    for (const auto &[id, categories] : Catalog::Groups)
        out << QVariantMap{{u"id"_s, id}, {u"name"_s, names[id]}, {u"glyph"_s, Glyphs[id]}, {u"count"_s, counts[id]}};
    return out;
}

void Store::dress()
{
    // ---- The updates
    const QVariantMap raw = m_updates[u"raw"_s].toMap(), arch = raw[u"arch"_s].toMap(), flatpak = raw[u"flatpak"_s].toMap(), firmware = raw[u"firmware"_s].toMap();
    m_waiting.clear();
    double systemSize = 0, flatpakSize = 0;
    bool restart = false;
    const auto known = [this](const QString &key, const QVariantMap &one, const QString &name) {
        QVariantMap out = one;
        const Row *row = find(key);
        const QVariantMap is = row && row->app >= 0 ? this->row(*row) : QVariantMap();
        out[u"key"_s] = key;
        out[u"title"_s] = is.isEmpty() || is[u"kind"_s] != u"app"_s ? name : is[u"name"_s];
        out[u"icon"_s] = is[u"icon"_s];
        out[u"theme"_s] = is[u"theme"_s];
        out[u"isApp"_s] = is[u"kind"_s] == u"app"_s;
        return out;
    };
    QVariantList system, flatpaks, devices;
    for (const QVariant &one : arch[u"updates"_s].toList()) {
        const QVariantMap map = one.toMap();
        const QString name = map[u"name"_s].toString();
        m_waiting.insert(u"arch::"_s + name);
        systemSize += map[u"download"_s].toDouble();
        restart = restart || map[u"restart"_s].toBool();
        system << known(u"arch::"_s + name, map, name);
    }
    std::stable_partition(system.begin(), system.end(), [](const QVariant &one) { return one.toMap()[u"isApp"_s].toBool(); });
    for (const QVariant &one : flatpak[u"updates"_s].toList()) {
        const QVariantMap map = one.toMap();
        const QString key = u"flatpak:"_s + map[u"installation"_s].toString() + u':' + map[u"ref"_s].toString();
        m_waiting.insert(key);
        flatpakSize += map[u"download"_s].toDouble();
        flatpaks << known(key, map, Words::plain(map[u"name"_s].toString().isEmpty() ? map[u"id"_s].toString() : map[u"name"_s].toString(), 120));
    }
    std::stable_partition(flatpaks.begin(), flatpaks.end(), [](const QVariant &one) { return one.toMap()[u"app"_s].toBool(); });
    for (const QVariant &one : firmware[u"updates"_s].toList()) {
        QVariantMap map = one.toMap();
        map[u"name"_s] = Words::plain(map[u"name"_s].toString(), 100);
        map[u"text"_s] = Words::plain(map[u"text"_s].toString(), 300);
        map[u"blocks"_s] = Net::blocks(map[u"notes"_s].toString()).toVariantList();
        devices << map;
    }
    const auto names = [](const QVariant &list) {
        QStringList out;
        for (const QVariant &one : list.toList())
            out << one.toMap()[u"name"_s].toString();
        return out;
    };
    m_updates = {{u"raw"_s, raw}, {u"system"_s, system}, {u"systemSize"_s, systemSize}, {u"restartAfter"_s, restart}, {u"flatpaks"_s, flatpaks}, {u"flatpakSize"_s, flatpakSize}, {u"firmware"_s, devices}, {u"held"_s, names(arch[u"held"_s])}, {u"foreign"_s, names(arch[u"foreign"_s])}, {u"leftovers"_s, arch[u"leftovers"_s]}, {u"restart"_s, arch[u"restart"_s]}, {u"problem"_s, arch[u"problem"_s]}, {u"details"_s, arch[u"details"_s]}, {u"flatpakProblems"_s, flatpak[u"problems"_s]}, {u"interrupted"_s, arch[u"interrupted"_s]}, {u"lock"_s, arch[u"lock"_s]}, {u"last"_s, arch[u"last"_s]}, {u"at"_s, raw[u"at"_s]}, {u"count"_s, system.size() + flatpaks.size() + devices.size()}};
    Q_EMIT updatesChanged();

    // ---- The first page
    QVariantList picks, fresh;
    QHash<QString, int> ids;
    for (int i = 0; i < m_data.apps.size(); ++i)
        if (m_data.apps[i].program && !m_data.apps[i].sources.isEmpty())
            ids.tryInsert(m_data.apps[i].id, i);
    for (const QString &id : Picks)
        if (const auto it = ids.constFind(id); it != ids.cend() && picks.size() < 9)
            picks << row({*it, {}, -1});
    QList<int> order = ids.values();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    order.removeIf([&](int i) { return m_data.apps[i].released <= 0 || m_data.apps[i].released > now || m_data.apps[i].icon.isEmpty(); });
    std::sort(order.begin(), order.end(), [&](int a, int b) { return m_data.apps[a].released != m_data.apps[b].released ? m_data.apps[a].released > m_data.apps[b].released : a < b; });
    for (const int i : order.mid(0, 12))
        fresh << row({i, {}, -1});
    m_home = {{u"picks"_s, picks}, {u"fresh"_s, fresh}};
}

// ---- Lists

void Store::again()
{
    if (m_list)
        m_list();
}

void Store::show(QList<Row> rows, qsizetype most)
{
    m_cut = rows.size() > most;
    m_rows.set(rows.mid(0, most));
}

void Store::search(const QString &text)
{
    const QStringList typed = Catalog::fold(text.left(200)).split(u' ', Qt::SkipEmptyParts);
    m_list = [this, typed] {
        struct Hit {
            int points;
            QString name;
            Row row;
        };
        QList<Hit> hits;
        QSet<QString> covered;
        for (int i = 0; i < m_data.apps.size(); ++i) {
            const Catalog::App &app = m_data.apps[i];
            if (app.sources.isEmpty())
                continue;
            if (app.program)
                for (const Catalog::Source &source : app.sources)
                    if (source.kind == u"arch")
                        covered.insert(source.name);
            if (const int points = Catalog::rank(app.words, typed))
                hits.append({points + (app.program ? 40 : -10), app.name, {i, {}, -1}});
        }
        for (const auto &[name, one] : m_packages.asKeyValueRange())
            if (!covered.contains(name))
                if (const int points = Catalog::rank(name + u"\n\n\n\n"_s + one.text.toLower(), typed))
                    hits.append({points - 10, name, {-1, name, -1}});
        std::sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) { return a.points != b.points ? a.points > b.points : a.name.size() != b.name.size() ? a.name.size() < b.name.size() : a.name < b.name; });
        QList<Row> rows;
        for (const Hit &one : std::as_const(hits))
            rows << one.row;
        show(rows, Most);
    };
    again();
}

void Store::group(const QString &id)
{
    m_list = [this, id] {
        QStringList categories;
        for (const auto &[name, list] : Catalog::Groups)
            if (name == id)
                categories = list;
        QCollator collator;
        QList<std::pair<QCollatorSortKey, Row>> all;
        for (int i = 0; i < m_data.apps.size(); ++i)
            if (const Catalog::App &app = m_data.apps[i]; app.program && !app.sources.isEmpty() && std::any_of(categories.cbegin(), categories.cend(), [&](const QString &one) { return app.categories.contains(one); }))
                all.append({collator.sortKey(app.name), {i, {}, -1}});
        std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first.compare(b.first) < 0; });
        QList<Row> rows;
        for (const auto &one : std::as_const(all))
            rows << one.second;
        show(rows, rows.size());
    };
    again();
}

void Store::installed(const QString &filter, const QString &sort, bool packages)
{
    const QStringList typed = Catalog::fold(filter.left(200)).split(u' ', Qt::SkipEmptyParts);
    m_list = [this, typed, sort, packages] {
        QList<std::pair<QVariantMap, Row>> all;
        const auto take = [&](const Row &row) {
            const QVariantMap map = this->row(row);
            const QString words = Catalog::fold(map[u"name"_s].toString() + u' ' + map[u"summary"_s].toString() + u' ' + map[u"key"_s].toString());
            if (std::all_of(typed.cbegin(), typed.cend(), [&](const QString &one) { return words.contains(one); }))
                all.append({map, row});
        };
        if (packages) {
            for (const auto &[name, one] : m_packages.asKeyValueRange())
                if (!one.installed.isEmpty())
                    take({-1, name, -1});
        } else
            for (int i = 0; i < m_data.apps.size(); ++i)
                if (const Catalog::App &app = m_data.apps[i]; app.program && std::any_of(app.sources.cbegin(), app.sources.cend(), [this](const Catalog::Source &s) { return isInstalled(s); }))
                    take({i, {}, -1});
        for (int i = 0; i < m_flatpaks.size(); ++i)
            if (const Flatpak &one = m_flatpaks[i]; packages ? !one.app : one.app && !m_places.contains(u"flatpak:"_s + one.installation + u':' + one.ref))
                take({-1, {}, i});
        QCollator collator;
        std::sort(all.begin(), all.end(), [&](const auto &a, const auto &b) {
            if (sort != u"name")
                if (const double x = a.first[sort == u"size" ? u"size"_s : u"at"_s].toDouble(), y = b.first[sort == u"size" ? u"size"_s : u"at"_s].toDouble(); x != y)
                    return x > y;
            return collator.compare(a.first[u"name"_s].toString(), b.first[u"name"_s].toString()) < 0;
        });
        QList<Row> rows;
        for (const auto &one : std::as_const(all))
            rows << one.second;
        show(rows, rows.size());
    };
    again();
}

// ---- One app

static void set(QVariantMap &where, const QVariantMap &values)
{
    for (const auto &[name, value] : values.asKeyValueRange())
        where.insert(name, value);
}

QVariantMap Store::sourceMap(const Catalog::Source &source) const
{
    QVariantMap out{{u"key"_s, keyOf(source)}, {u"kind"_s, source.kind}, {u"installed"_s, isInstalled(source)}, {u"update"_s, m_waiting.contains(keyOf(source))}, {u"name"_s, source.name}, {u"details"_s, source.details}};
    if (source.kind == u"arch") {
        const Package one = m_packages.value(source.name);
        set(out, {{u"label"_s, one.repo.isEmpty() ? tr("In no repository") : u"Arch Linux"_s}, {u"note"_s, one.repo.isEmpty() ? QString() : one.repo}, {u"version"_s, one.version}, {u"mine"_s, one.installed}, {u"download"_s, double(one.download)}, {u"size"_s, double(one.size)}, {u"license"_s, one.licenses}, {u"address"_s, one.address}, {u"known"_s, true}, {u"asked"_s, one.asked}});
        return out;
    }
    QString title = source.repo;
    for (const QJsonValue &one : m_remotes)
        if (one[u"name"_s] == source.repo && one[u"installation"_s] == source.installation && !one[u"title"_s].toString().isEmpty())
            title = Words::plain(one[u"title"_s].toString(), 60);
    const int at = m_flatpakAt.value(source.installation + u':' + source.name, -1);
    set(out, {{u"label"_s, title.isEmpty() ? u"Flatpak"_s : title}, {u"note"_s, source.installation == u"user" ? tr("Flatpak, only for you") : tr("Flatpak, for everybody here")}, {u"installation"_s, source.installation}, {u"remote"_s, source.repo}, {u"version"_s, at >= 0 && !m_flatpaks[at].version.isEmpty() ? m_flatpaks[at].version : source.version}, {u"mine"_s, at >= 0 ? m_flatpaks[at].version : QString()}, {u"branch"_s, source.name.section(u'/', 3, 3)}, {u"end"_s, at >= 0 ? Words::plain(m_flatpaks[at].end, 300) : QString()}, {u"known"_s, false}});
    return out;
}

void Store::open(const QString &key)
{
    m_net.stop();
    ++m_pageTurn;
    m_page = {{u"key"_s, key}, {u"at"_s, -1}};
    fill();
}

void Store::close()
{
    m_net.stop();
    ++m_pageTurn;
    m_page.clear();
    Q_EMIT pageChanged();
}

void Store::fill()
{
    if (m_page.isEmpty())
        return;
    const QString key = m_page[u"key"_s].toString();
    const Row *found = find(key);
    if (!found) {
        set(m_page, {{u"gone"_s, true}});
        Q_EMIT pageChanged();
        return;
    }
    const Row row = *found;
    set(m_page, this->row(row));
    m_page[u"key"_s] = key;
    m_page[u"gone"_s] = false;
    QVariantList sources;
    if (row.app >= 0) {
        const Catalog::App &app = m_data.apps[row.app];
        set(m_page, {{u"id"_s, app.id}, {u"developer"_s, Words::plain(app.developer, 120)}, {u"license"_s, Words::plain(app.license, 200)}, {u"verified"_s, app.verified}});
        for (const Catalog::Source &source : app.sources)
            sources << sourceMap(source);
    } else if (!row.package.isEmpty()) {
        const Package one = m_packages[row.package];
        set(m_page, {{u"license"_s, one.licenses}});
        sources << sourceMap({u"arch"_s, row.package, one.repo, {}, one.version, -1});
    } else {
        const Flatpak one = m_flatpaks[row.flatpak];
        sources << sourceMap({u"flatpak"_s, one.ref, one.remote, one.installation, one.version, -1});
    }
    // what was learnt about a source stays when only its state changed
    const QVariantList before = m_page[u"sources"_s].toList();
    for (int i = 0; i < sources.size(); ++i)
        for (const QVariant &old : before)
            if (const QVariantMap was = old.toMap(); was[u"key"_s] == sources[i].toMap()[u"key"_s] && was[u"learnt"_s].toBool()) {
                QVariantMap one = sources[i].toMap();
                for (const QString &name : {u"learnt"_s, u"known"_s, u"permissions"_s, u"download"_s, u"size"_s, u"depends"_s, u"optional"_s, u"needed"_s, u"packager"_s, u"built"_s, u"problem"_s})
                    if (was.contains(name) && (name != u"download" || one[u"kind"_s] == u"flatpak"_s) && (name != u"size" || one[u"kind"_s] == u"flatpak"_s))
                        one[name] = was[name];
                sources[i] = one;
            }
    m_page[u"sources"_s] = sources;
    int at = m_page[u"at"_s].toInt();
    if (at < 0 || at >= sources.size()) {
        at = 0; // the one that is installed, or the one that was asked for, or the first: Arch
        for (int i = int(sources.size()) - 1; i >= 0; --i)
            if (sources[i].toMap()[u"key"_s] == key)
                at = i;
        for (int i = int(sources.size()) - 1; i >= 0; --i)
            if (sources[i].toMap()[u"installed"_s].toBool())
                at = i;
    }
    m_page[u"at"_s] = at;
    Q_EMIT pageChanged();
    details(m_pageTurn);
}

void Store::source(int i)
{
    if (i < 0 || i >= m_page[u"sources"_s].toList().size() || i == m_page[u"at"_s].toInt())
        return;
    m_page[u"at"_s] = i;
    ++m_pageTurn;
    Q_EMIT pageChanged();
    details(m_pageTurn);
}

void Store::details(int turn)
{
    const int at = m_page[u"at"_s].toInt();
    const QVariantMap source = m_page[u"sources"_s].toList().value(at).toMap();
    const QString key = source[u"key"_s].toString();
    // ---- The description, of the chosen source or of one that has it
    if (m_page[u"told"_s] != key || m_page[u"toldBy"_s] != m_data.stamp) {
        QJsonObject best;
        QVariantList all = m_page[u"sources"_s].toList();
        all.prepend(source);
        const QString file = m_around.cache + u"/details-"_s + QString::fromLatin1(QCryptographicHash::hash(m_data.stamp.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
        for (const QVariant &one : std::as_const(all)) {
            const QJsonObject o = Catalog::details(file, one.toMap()[u"details"_s].toLongLong());
            for (const QString &name : {u"blocks"_s, u"pictures"_s, u"links"_s, u"news"_s, u"launch"_s})
                if (const QJsonValue v = o[name]; (v.isArray() && !v.toArray().isEmpty() && best[name].toArray().isEmpty()) || (v.isObject() && best[name].toObject().isEmpty()) || (v.isString() && best[name].toString().isEmpty()))
                    best[name] = v;
        }
        const QHash<QString, QString> names{{u"homepage"_s, tr("Website")}, {u"help"_s, tr("Help")}, {u"donation"_s, tr("Donate")}, {u"bugtracker"_s, tr("Report a problem")}, {u"vcs-browser"_s, tr("Source code")}, {u"translate"_s, tr("Translate")}, {u"contribute"_s, tr("Contribute")}, {u"faq"_s, tr("Questions and answers")}, {u"contact"_s, tr("Contact")}};
        QVariantList links;
        const QJsonObject given = best[u"links"_s].toObject();
        for (const QString &kind : {u"homepage"_s, u"help"_s, u"faq"_s, u"bugtracker"_s, u"vcs-browser"_s, u"donation"_s, u"translate"_s, u"contribute"_s, u"contact"_s})
            if (const QString address = given[kind].toString(); !address.isEmpty())
                links << QVariantMap{{u"kind"_s, kind}, {u"name"_s, names[kind]}, {u"address"_s, address}, {u"host"_s, host(address)}};
        if (const QString address = source[u"address"_s].toString(); links.isEmpty() && !address.isEmpty())
            links << QVariantMap{{u"kind"_s, u"homepage"_s}, {u"name"_s, names[u"homepage"_s]}, {u"address"_s, address}, {u"host"_s, host(address)}};
        QVariantList pictures;
        for (const QJsonValue &one : best[u"pictures"_s].toArray())
            pictures << QVariantMap{{u"small"_s, QString()}, {u"large"_s, QString()}, {u"from"_s, one[u"small"_s].toString()}, {u"fromLarge"_s, one[u"large"_s].toString()}, {u"text"_s, Words::plain(one[u"text"_s].toString(), 200)}, {u"host"_s, host(one[u"small"_s].toString())}, {u"failed"_s, false}};
        set(m_page, {{u"told"_s, key}, {u"toldBy"_s, m_data.stamp}, {u"blocks"_s, best[u"blocks"_s].toArray().toVariantList()}, {u"links"_s, links}, {u"launch"_s, best[u"launch"_s].toString()}, {u"news"_s, best[u"news"_s].toArray().toVariantList()}, {u"pictures"_s, pictures}});
        Q_EMIT pageChanged();
        // The only thing that is read from the network for a page, and only for this one
        for (int i = 0; i < pictures.size(); ++i)
            m_net.picture(pictures[i].toMap()[u"from"_s].toString(), [this, turn, i](const QString &file) {
                QVariantList all = m_page[u"pictures"_s].toList();
                if (turn != m_pageTurn || i >= all.size())
                    return;
                QVariantMap one = all[i].toMap();
                one[file.isEmpty() ? u"failed"_s : u"small"_s] = file.isEmpty() ? QVariant(true) : QVariant(QUrl::fromLocalFile(file).toString());
                all[i] = one;
                m_page[u"pictures"_s] = all;
                Q_EMIT pageChanged();
            });
    }
    if (source[u"learnt"_s].toBool() || source.isEmpty())
        return;
    // ---- What only the worker knows
    const auto learn = [this, turn, key](const QVariantMap &values) {
        QVariantList all = m_page[u"sources"_s].toList();
        for (QVariant &one : all)
            if (QVariantMap map = one.toMap(); turn == m_pageTurn && map[u"key"_s] == key) {
                set(map, values);
                map[u"learnt"_s] = true;
                one = map;
                m_page[u"sources"_s] = all;
                Q_EMIT pageChanged();
                return;
            }
    };
    if (source[u"kind"_s] == u"arch"_s)
        ask({u"package"_s, source[u"name"_s].toString()}, [learn](const QByteArray &all) { learn(QJsonDocument::fromJson(all).object().toVariantMap()); });
    else
        ask({u"flatpak-about"_s, source[u"installation"_s].toString(), source[u"remote"_s].toString(), source[u"name"_s].toString()}, [learn](const QByteArray &all) {
            const QJsonObject o = QJsonDocument::fromJson(all).object();
            QVariantList permissions;
            for (const QString &token : o[u"permissions"_s].toVariant().toStringList()) {
                const Words::Permission one = Words::permission(token);
                const QVariantMap map{{u"text"_s, one.text}, {u"glyph"_s, one.glyph}, {u"weight"_s, one.weight}};
                if (!permissions.contains(map))
                    permissions << map;
            }
            std::stable_sort(permissions.begin(), permissions.end(), [](const QVariant &a, const QVariant &b) { return a.toMap()[u"weight"_s].toInt() > b.toMap()[u"weight"_s].toInt(); });
            learn({{u"permissions"_s, permissions}, {u"known"_s, o[u"known"_s].toBool()}, {u"download"_s, o[u"download"_s].toDouble()}, {u"size"_s, o[u"size"_s].toDouble()}, {u"problem"_s, Words::plain(o[u"problem"_s].toString())}});
        });
}

void Store::enlarge(int i)
{
    const QVariantMap one = m_page[u"pictures"_s].toList().value(i).toMap();
    const QString address = one[u"fromLarge"_s].toString();
    if (address.isEmpty() || !one[u"large"_s].toString().isEmpty())
        return;
    m_net.picture(address, [this, address, i](const QString &file) {
        QVariantList all = m_page[u"pictures"_s].toList();
        QVariantMap now = all.value(i).toMap();
        if (file.isEmpty() || now[u"fromLarge"_s] != address)
            return;
        now[u"large"_s] = QUrl::fromLocalFile(file).toString();
        all[i] = now;
        m_page[u"pictures"_s] = all;
        Q_EMIT pageChanged();
    });
}

bool Store::launch(const QString &key)
{
    QString id;
    if (m_page[u"key"_s] == key)
        id = m_page[u"launch"_s].toString();
    static const QRegularExpression fine(u"^[A-Za-z0-9_][A-Za-z0-9._+-]*$"_s);
    if (id.isEmpty() && key.startsWith(u"flatpak:"_s))
        id = key.section(u':', 2).section(u'/', 1, 1) + u".desktop"_s;
    if (!fine.match(id).hasMatch())
        return false;
    if (!id.endsWith(u".desktop"_s))
        id += u".desktop"_s;
    if (QStandardPaths::locate(QStandardPaths::ApplicationsLocation, id).isEmpty())
        return false;
    for (const auto &[program, words] : {std::pair{u"kstart"_s, QStringList{u"--application"_s, id}}, std::pair{u"gtk-launch"_s, QStringList{id}}})
        if (const QString path = QStandardPaths::findExecutable(program); !path.isEmpty())
            return QProcess::startDetached(path, words, QDir::homePath());
    return false;
}

// ---- Changes

void Store::steps(const QString &title, const QVariantList &steps) { m_review.ask(title, steps); }

void Store::install(const QString &key)
{
    const QString kind = key.section(u':', 0, 0), installation = key.section(u':', 1, 1), name = key.section(u':', 2), title = tr("Install %1").arg(titleOf(key));
    if (kind == u"arch")
        return steps(title, {QVariantMap{{u"kind"_s, kind}, {u"words"_s, QStringList{u"install"_s, name}}}});
    QString remote;
    if (const Row *row = find(key); row && row->app >= 0)
        for (const Catalog::Source &source : m_data.apps[row->app].sources)
            if (keyOf(source) == key)
                remote = source.repo;
    steps(title, {QVariantMap{{u"kind"_s, kind}, {u"words"_s, QStringList{u"install"_s, installation, remote, name}}}});
}

void Store::remove(const QString &key)
{
    const QString kind = key.section(u':', 0, 0), installation = key.section(u':', 1, 1), name = key.section(u':', 2);
    steps(tr("Remove %1").arg(titleOf(key)), {QVariantMap{{u"kind"_s, kind}, {u"words"_s, kind == u"arch" ? QStringList{u"remove"_s, name} : QStringList{u"remove"_s, installation, name}}}});
}

void Store::updateSystem(const QStringList &with)
{
    steps(with.isEmpty() ? tr("Update the system") : tr("Update the system and install %1").arg(Words::few(with, 3)), {QVariantMap{{u"kind"_s, u"arch"_s}, {u"title"_s, tr("The system")}, {u"words"_s, QStringList{u"upgrade"_s} + with}}});
}

static QVariantList flatpakSteps(const QVariantList &waiting, const QString &title)
{
    QMap<QString, QStringList> refs;
    for (const QVariant &one : waiting)
        refs[one.toMap()[u"installation"_s].toString()] << one.toMap()[u"ref"_s].toString();
    QVariantList out;
    for (const auto &[installation, all] : refs.asKeyValueRange())
        out << QVariantMap{{u"kind"_s, u"flatpak"_s}, {u"title"_s, title}, {u"words"_s, QStringList{u"update"_s, installation} + all}};
    return out;
}

void Store::updateFlatpaks() { steps(tr("Update the Flatpak apps"), flatpakSteps(m_updates[u"flatpaks"_s].toList(), tr("Flatpak apps"))); }

void Store::updateFlatpak(const QString &installation, const QString &ref)
{
    steps(tr("Update %1").arg(titleOf(u"flatpak:"_s + installation + u':' + ref)), {QVariantMap{{u"kind"_s, u"flatpak"_s}, {u"words"_s, QStringList{u"update"_s, installation, ref}}}});
}

void Store::updateAll()
{
    QVariantList all;
    if (!m_updates[u"system"_s].toList().isEmpty())
        all << QVariantMap{{u"kind"_s, u"arch"_s}, {u"title"_s, tr("The system")}, {u"words"_s, QStringList{u"upgrade"_s}}};
    steps(tr("Update everything"), all + flatpakSteps(m_updates[u"flatpaks"_s].toList(), tr("Flatpak apps")));
}

void Store::updateFirmware(const QString &device, const QString &version, const QString &name)
{
    steps(tr("Update the firmware of %1").arg(name), {QVariantMap{{u"kind"_s, u"firmware"_s}, {u"words"_s, QStringList{device, version}}}});
}

void Store::start()
{
    if (!m_review.ready() || m_starting)
        return;
    m_starting = true;
    auto call = QDBusMessage::createMethodCall(Name, Path, Name, u"Start"_s);
    call << QString::fromUtf8(QJsonDocument(m_review.agreed()).toJson(QJsonDocument::Compact));
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
        const QDBusPendingReply<QString> reply = *watch;
        watch->deleteLater();
        m_starting = false;
        const QString why = reply.isError() ? u"service"_s : reply.value();
        if (why.isEmpty())
            return m_review.close();
        const Words::Said said = Words::problem(why, {});
        Q_EMIT refused(said.title, said.text);
    });
}

// ---- The service

void Store::fetch()
{
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(Name, Path, Name, u"State"_s)), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
        watch->deleteLater();
        const QVariantMap state = QJsonDocument::fromJson(watch->reply().arguments().value(0).toString().toUtf8()).object().toVariantMap(); // an error has no "options"
        if (state == m_state)
            return;
        m_state = state.contains(u"options"_s) ? state : QVariantMap();
        Q_EMIT stateChanged();
    });
}

void Store::fetchUpdates()
{
    refresh();
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(Name, Path, Name, u"Updates"_s)), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
        watch->deleteLater();
        m_updates[u"raw"_s] = QJsonDocument::fromJson(watch->reply().arguments().value(0).toString().toUtf8()).object().toVariantMap();
        m_soon.start();
    });
}

void Store::tell(const QString &method, const QVariantList &arguments)
{
    auto call = QDBusMessage::createMethodCall(Name, Path, Name, method);
    call.setArguments(arguments);
    QDBusConnection::sessionBus().asyncCall(call);
}

void Store::readLog()
{
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(Name, Path, Name, u"Log"_s)), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
        watch->deleteLater();
        m_log = watch->reply().type() == QDBusMessage::ReplyMessage ? watch->reply().arguments().value(0).toString() : QString();
        Q_EMIT logChanged();
    });
}

// ---- News and the AUR

void Store::readNews()
{
    if (m_news[u"busy"_s].toBool() || QDateTime::currentSecsSinceEpoch() - m_news[u"at"_s].toLongLong() < 1800)
        return;
    m_news[u"busy"_s] = true;
    Q_EMIT newsChanged();
    m_net.get(QUrl(m_around.news), 2'000'000, [this](const QByteArray &all, const QString &) {
        const QVariantList items = Net::news(all).toVariantList();
        m_news = {{u"items"_s, items.isEmpty() ? m_news[u"items"_s].toList() : items}, {u"problem"_s, items.isEmpty()}, {u"busy"_s, false}, {u"at"_s, items.isEmpty() ? 0 : QDateTime::currentSecsSinceEpoch()}};
        Q_EMIT newsChanged();
    });
}

void Store::searchAur(const QString &text)
{
    const QString words = text.simplified().toLower().left(100);
    const int turn = ++m_aurTurn;
    if (words.size() < 2) {
        m_aur.clear();
        Q_EMIT aurChanged();
        return;
    }
    m_aur = {{u"query"_s, text}, {u"busy"_s, true}};
    Q_EMIT aurChanged();
    QUrl address(m_around.aur + u"/rpc/v5/search/"_s + QString::fromLatin1(QUrl::toPercentEncoding(words)));
    address.setQuery(u"by=name-desc"_s);
    m_net.get(address, 20'000'000, [this, turn, text](const QByteArray &all, const QString &error) {
        if (turn != m_aurTurn)
            return;
        QList<QVariantMap> found;
        const QJsonObject o = QJsonDocument::fromJson(all).object();
        for (const QJsonValue &one : o[u"results"_s].toArray())
            if (const QString name = one[u"Name"_s].toString(); aurName(name))
                found << QVariantMap{{u"name"_s, name}, {u"summary"_s, Words::plain(one[u"Description"_s].toString(), 240)}, {u"version"_s, Words::plain(one[u"Version"_s].toString(), 60)}, {u"votes"_s, one[u"NumVotes"_s].toInt()}, {u"popular"_s, one[u"Popularity"_s].toDouble()}, {u"installed"_s, !m_packages.value(name).installed.isEmpty()}};
        std::stable_sort(found.begin(), found.end(), [](const QVariantMap &a, const QVariantMap &b) { return a[u"popular"_s].toDouble() > b[u"popular"_s].toDouble(); });
        QVariantList items;
        for (const QVariantMap &one : std::as_const(found).mid(0, 100))
            items << one;
        m_aur = {{u"query"_s, text}, {u"busy"_s, false}, {u"items"_s, items}, {u"problem"_s, !error.isEmpty() ? tr("The AUR doesn't answer: %1").arg(error) : o[u"error"_s].isString() ? tr("The AUR says: %1").arg(Words::plain(o[u"error"_s].toString(), 200)) : QString()}};
        Q_EMIT aurChanged();
    });
}

void Store::askAur()
{
    QUrlQuery query;
    for (const QString &name : m_updates[u"foreign"_s].toStringList())
        if (aurName(name))
            query.addQueryItem(u"arg[]"_s, QString::fromLatin1(QUrl::toPercentEncoding(name)));
    const int turn = ++m_aurTurn;
    if (query.isEmpty())
        return;
    m_aur = {{u"query"_s, QString()}, {u"busy"_s, true}, {u"mine"_s, true}};
    Q_EMIT aurChanged();
    QUrl address(m_around.aur + u"/rpc/v5/info"_s);
    address.setQuery(query);
    m_net.get(address, 20'000'000, [this, turn](const QByteArray &all, const QString &error) {
        if (turn != m_aurTurn)
            return;
        QVariantList items;
        for (const QJsonValue &one : QJsonDocument::fromJson(all).object()[u"results"_s].toArray())
            if (const QString name = one[u"Name"_s].toString(), version = one[u"Version"_s].toString(); aurName(name) && m_packages.contains(name) && version != m_packages[name].installed)
                items << QVariantMap{{u"name"_s, name}, {u"summary"_s, m_packages[name].installed + u" → "_s + Words::plain(version, 60)}, {u"version"_s, Words::plain(version, 60)}, {u"installed"_s, true}};
        m_aur = {{u"query"_s, QString()}, {u"busy"_s, false}, {u"mine"_s, true}, {u"items"_s, items}, {u"problem"_s, error.isEmpty() ? QString() : tr("The AUR doesn't answer: %1").arg(error)}};
        Q_EMIT aurChanged();
    });
}

void Store::openAur(const QString &name)
{
    if (!aurName(name))
        return;
    const int turn = ++m_aurTurn;
    m_aur[u"open"_s] = QVariantMap{{u"name"_s, name}, {u"busy"_s, true}};
    Q_EMIT aurChanged();
    const auto put = [this, turn](const QVariantMap &values) {
        if (turn != m_aurTurn)
            return;
        QVariantMap open = m_aur[u"open"_s].toMap();
        set(open, values);
        m_aur[u"open"_s] = open;
        Q_EMIT aurChanged();
    };
    QUrl info(m_around.aur + u"/rpc/v5/info/"_s + QString::fromLatin1(QUrl::toPercentEncoding(name)));
    m_net.get(info, 2'000'000, [this, turn, put, name](const QByteArray &all, const QString &error) {
        const QJsonObject one = QJsonDocument::fromJson(all).object()[u"results"_s][0].toObject();
        const QString base = one[u"PackageBase"_s].toString();
        if (turn != m_aurTurn)
            return;
        if (!aurName(base))
            return put({{u"busy"_s, false}, {u"problem"_s, error.isEmpty() ? tr("The AUR doesn't have it any more.") : tr("The AUR doesn't answer: %1").arg(error)}});
        put({{u"summary"_s, Words::plain(one[u"Description"_s].toString(), 300)}, {u"version"_s, Words::plain(one[u"Version"_s].toString(), 60)}, {u"mine"_s, m_packages.value(name).installed}, {u"votes"_s, one[u"NumVotes"_s].toInt()}, {u"maintainer"_s, Words::plain(one[u"Maintainer"_s].toString(), 60)}, {u"first"_s, one[u"FirstSubmitted"_s].toDouble()}, {u"changed"_s, one[u"LastModified"_s].toDouble()}, {u"outdated"_s, one[u"OutOfDate"_s].toDouble() > 0}, {u"address"_s, m_around.aur + u"/packages/"_s + name}});
        const auto text = [this, put, base](const QString &what, const QString &field) {
            QUrl address(m_around.aur + u"/cgit/aur.git/"_s + what);
            address.setQuery(u"h="_s + QString::fromLatin1(QUrl::toPercentEncoding(base)));
            m_net.get(address, 2'000'000, [put, field](const QByteArray &all, const QString &) {
                QString out; // whoever wrote it may hide something with characters that aren't seen
                for (const QChar c : QString::fromUtf8(all)) {
                    const auto u = c.unicode();
                    out += u == u'\n' || u == u'\t' || (!c.isNonCharacter() && c.category() != QChar::Other_Control && c.category() != QChar::Other_Format) ? QString(c) : u == u'\r' ? QString() : u"<U+%1>"_s.arg(uint(u), 4, 16, QChar(u'0')).toUpper();
                }
                put({{field, out}, {field + u"Failed"_s, all.isEmpty()}, {u"busy"_s, false}});
            });
        };
        text(u"plain/PKGBUILD"_s, u"recipe"_s);
        text(u"rawdiff/"_s, u"diff"_s);
    });
}

void Store::closeAur()
{
    ++m_aurTurn;
    m_aur.remove(u"open"_s);
    m_aur[u"busy"_s] = false;
    Q_EMIT aurChanged();
}

QString Store::paru(const QString &name) const { return name.isEmpty() ? u"paru -Sua"_s : aurName(name) ? u"paru -S "_s + name : QString(); }
bool Store::canBuild() const { return !QStandardPaths::findExecutable(u"paru"_s).isEmpty() && !QStandardPaths::findExecutable(u"konsole"_s).isEmpty(); }

bool Store::terminal(const QString &name)
{
    const QString command = paru(name);
    if (command.isEmpty() || !canBuild())
        return false;
    return QProcess::startDetached(u"konsole"_s, QStringList{u"--hold"_s, u"-e"_s} + command.split(u' '), QDir::homePath());
}

// ---- Words

QString Store::size(double bytes) const { return Words::size(qint64(bytes)); }
QString Store::date(double seconds) const { return Words::when(qint64(seconds)); }
QVariantMap Store::problem(const QString &code, const QStringList &items) const
{
    const Words::Said said = Words::problem(code, items);
    return {{u"title"_s, said.title}, {u"text"_s, said.text}};
}
QString Store::result(const QString &result) const { return Words::result(result); }

QString Store::ago(double seconds) const
{
    if (seconds <= 0)
        return tr("never");
    const qint64 past = QDateTime::currentSecsSinceEpoch() - qint64(seconds);
    if (past < 90)
        return tr("just now");
    if (past < 5400)
        return tr("%n minute(s) ago", "", int(past / 60));
    if (past < 36 * 3600)
        return tr("%n hour(s) ago", "", int((past + 1800) / 3600));
    return date(seconds);
}

QString Store::host(const QString &address) const
{
    return QUrl(address).host(QUrl::FullyEncoded).left(100); // xn--… stays what it is, and a name before an @ isn't the host
}

bool Store::visit(const QString &address) const
{
    const QUrl url(address, QUrl::StrictMode);
    return url.isValid() && (url.scheme() == u"https" || url.scheme() == u"http") && !url.host().isEmpty() && QDesktopServices::openUrl(url);
}

void Store::copy(const QString &text) const { QGuiApplication::clipboard()->setText(text); }
