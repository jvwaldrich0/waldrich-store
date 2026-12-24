// SPDX-License-Identifier: GPL-3.0-or-later
#include "catalog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QXmlStreamReader>
#include <zlib.h>

using namespace Qt::StringLiterals;

namespace
{
const quint32 Format = 0x56530004; // of the kept file: another number when it changes

class Gunzip : public QIODevice // also reads what isn't packed
{
public:
    explicit Gunzip(const QString &path)
        : m_file(gzopen(QFile::encodeName(path).constData(), "rb"))
    {
        if (m_file)
            gzbuffer(m_file, 1 << 18);
    }
    ~Gunzip() override { if (m_file) gzclose(m_file); }
    bool fine() const { return m_file; }
    bool isSequential() const override { return true; }

protected:
    qint64 readData(char *to, qint64 most) override
    {
        const int n = m_read > 2'000'000'000 ? -1 : gzread(m_file, to, unsigned(qMin(most, qint64(1) << 20))); // a small file can unpack to anything
        m_read += qMax(0, n);
        return n > 0 ? n : -1;
    }
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    gzFile m_file;
    qint64 m_read = 0;
};

struct Language {
    QString full, base;
    int score(const QXmlStreamAttributes &attributes) const // 0: another language
    {
        const QStringView is = attributes.value(u"xml:lang"_s);
        if (is.isEmpty() || is == u"C")
            return 1;
        const QString name = is.toString().replace(u'-', u'_');
        return name == full ? 3 : name == base ? 2 : 0;
    }
};

struct Best { // of the same text in several languages
    QString text;
    int score = 0;
    void take(QXmlStreamReader &xml, const Language &language)
    {
        const int one = language.score(xml.attributes());
        if (one > score) {
            text = xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified().left(400);
            score = one;
        } else
            xml.skipCurrentElement();
    }
};

QJsonArray blocks(QXmlStreamReader &xml) // plain text: no look, no link and no picture of theirs
{
    QJsonArray out;
    int depth = 1;
    while (depth > 0 && !xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement())
            --depth;
        else if (xml.isStartElement()) {
            const QStringView name = xml.name();
            if (name == u"ul" || name == u"ol") {
                ++depth;
                continue;
            }
            if (name != u"p" && name != u"li" && name != u"code" && name != u"pre") {
                xml.skipCurrentElement();
                continue;
            }
            const QString kind = name == u"li" ? u"li"_s : name == u"p" ? u"p"_s : u"code"_s;
            const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified();
            if (!text.isEmpty() && out.size() < 200)
                out.append(QJsonObject{{u"kind"_s, kind}, {u"text"_s, text.left(4000)}});
        }
    }
    return out;
}

bool web(const QString &address) { return address.startsWith(u"https://"_s) || address.startsWith(u"http://"_s); }

struct Component {
    QString id, package, ref, license, stock, launch, version, developer, type, extends;
    Best name, summary, group;
    QStringList categories, keywords, ids;
    QString cached;
    int cachedWidth = 0, keywordScore = 0, describedScore = 0;
    qint64 released = 0;
    bool verified = false, ended = false;
    QJsonArray described, pictures, news;
    QJsonObject links;
};

void screenshot(QXmlStreamReader &xml, const Language &language, Component &out)
{
    QString small, large;
    int smallWidth = 0, largeWidth = 0;
    Best text;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"caption")
            text.take(xml, language);
        else if (xml.name() == u"image" && language.score(xml.attributes())) {
            const bool thumbnail = xml.attributes().value(u"type"_s) == u"thumbnail";
            const int width = xml.attributes().value(u"width"_s).toInt();
            const QString address = xml.readElementText().trimmed();
            if (!address.startsWith(u"https://"_s))
                continue;
            // the least that is sharp in the row, and the best up to a full window
            if (thumbnail && (small.isEmpty() || (smallWidth < 600 ? width > smallWidth : width >= 600 && width < smallWidth))) {
                small = address;
                smallWidth = width;
            }
            if (large.isEmpty() || !thumbnail || width > largeWidth) {
                large = address;
                largeWidth = thumbnail ? width : 1 << 20;
            }
        } else
            xml.skipCurrentElement();
    }
    if (!large.isEmpty() && out.pictures.size() < 12)
        out.pictures.append(QJsonObject{{u"small"_s, small.isEmpty() ? large : small}, {u"large"_s, large}, {u"text"_s, text.text}});
}

void releases(QXmlStreamReader &xml, const Language &language, Component &out)
{
    while (xml.readNextStartElement()) {
        const auto attributes = xml.attributes();
        qint64 at = attributes.value(u"timestamp"_s).toLongLong();
        if (at == 0)
            at = QDateTime::fromString(attributes.value(u"date"_s).left(10).toString(), Qt::ISODate).toSecsSinceEpoch();
        QJsonObject one{{u"version"_s, attributes.value(u"version"_s).toString().left(60)}, {u"at"_s, qMax(0LL, at)}};
        int best = 0;
        while (xml.readNextStartElement()) {
            const int score = xml.name() == u"description" ? language.score(xml.attributes()) : 0;
            if (score > best && out.news.size() < 3) {
                best = score;
                one[u"blocks"_s] = blocks(xml);
            } else
                xml.skipCurrentElement();
        }
        if (out.news.isEmpty()) {
            out.version = one[u"version"_s].toString();
            out.released = qMax(0LL, at);
        }
        if (out.news.size() < 3)
            out.news.append(one);
    }
}

Component component(QXmlStreamReader &xml, const Language &language)
{
    Component out;
    out.type = xml.attributes().value(u"type"_s).toString();
    const auto text = [&] { return xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified().left(400); };
    const auto each = [&](QStringView name, auto &&f) {
        while (xml.readNextStartElement())
            if (xml.name() == name)
                f();
            else
                xml.skipCurrentElement();
    };
    while (xml.readNextStartElement()) {
        const QStringView tag = xml.name();
        if (tag == u"id")
            out.id = text();
        else if (tag == u"name")
            out.name.take(xml, language);
        else if (tag == u"summary")
            out.summary.take(xml, language);
        else if (tag == u"pkgname")
            out.package = text();
        else if (tag == u"project_license")
            out.license = text();
        else if (tag == u"extends")
            out.extends = text();
        else if (tag == u"developer_name" && language.score(xml.attributes()) == 1)
            out.developer = text();
        else if (tag == u"developer")
            each(u"name", [&] { language.score(xml.attributes()) == 1 ? void(out.developer = text()) : xml.skipCurrentElement(); });
        else if (tag == u"description") {
            if (const int score = language.score(xml.attributes()); score > out.describedScore) {
                out.describedScore = score;
                out.described = blocks(xml);
            } else
                xml.skipCurrentElement();
        } else if (tag == u"categories")
            each(u"category", [&] { out.categories << text(); });
        else if (tag == u"keywords") { // of this language, and the English ones too
            const int score = language.score(xml.attributes());
            score ? each(u"keyword", [&] { language.score(xml.attributes()) ? void(out.keywords << text()) : xml.skipCurrentElement(); }) : xml.skipCurrentElement();
        } else if (tag == u"provides")
            each(u"id", [&] { out.ids << text(); });
        else if (tag == u"launchable") {
            const bool desktop = xml.attributes().value(u"type"_s) == u"desktop-id";
            const QString id = text();
            if (desktop) {
                out.ids << id;
                if (out.launch.isEmpty())
                    out.launch = id;
            }
        } else if (tag == u"bundle") {
            const bool flatpak = xml.attributes().value(u"type"_s) == u"flatpak";
            const QString ref = text();
            if (flatpak)
                out.ref = ref;
        } else if (tag == u"icon") {
            const auto attributes = xml.attributes();
            const int width = attributes.value(u"width"_s).toInt();
            const bool cached = attributes.value(u"type"_s) == u"cached", stock = attributes.value(u"type"_s) == u"stock", twice = attributes.value(u"scale"_s).toInt() > 1;
            const QString name = text();
            if (stock)
                out.stock = name;
            else if (cached && !twice && width > out.cachedWidth && width <= 128 && !name.contains(u"/"_s) && !name.startsWith(u'.')) {
                out.cached = QString::number(width) + u'x' + QString::number(width) + u'/' + name;
                out.cachedWidth = width;
            }
        } else if (tag == u"url") {
            const QString kind = xml.attributes().value(u"type"_s).toString(), address = text();
            if (web(address))
                out.links.insert(kind, address);
        } else if (tag == u"screenshots")
            each(u"screenshot", [&] { screenshot(xml, language, out); });
        else if (tag == u"releases")
            releases(xml, language, out);
        else if (tag == u"custom" || tag == u"metadata")
            each(u"value", [&] {
                const bool verified = xml.attributes().value(u"key"_s) == u"flathub::verification::verified";
                const QString value = text();
                out.verified = out.verified || (verified && value == u"true");
            });
        else
            xml.skipCurrentElement();
    }
    return out;
}

const QStringList Programs{u"desktop-application"_s, u"desktop"_s, u"console-application"_s, u"web-application"_s};
}

const QList<std::pair<QString, QStringList>> Catalog::Groups{
    {u"internet"_s, {u"Network"_s}},
    {u"office"_s, {u"Office"_s}},
    {u"graphics"_s, {u"Graphics"_s}},
    {u"media"_s, {u"AudioVideo"_s, u"Audio"_s, u"Video"_s}},
    {u"games"_s, {u"Game"_s}},
    {u"education"_s, {u"Education"_s, u"Science"_s}},
    {u"development"_s, {u"Development"_s}},
    {u"tools"_s, {u"Utility"_s}},
    {u"system"_s, {u"System"_s, u"Settings"_s}},
};

QString Catalog::fold(const QString &text)
{
    const QString apart = text.normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(apart.size());
    for (const QChar c : apart)
        if (!c.isMark())
            out += c.toLower();
    return out;
}

QString Catalog::key(const QString &id)
{
    QString out = id.toLower();
    if (out.endsWith(u".desktop"_s))
        out.chop(8);
    return out;
}

QList<Catalog::Feed> Catalog::feeds(const QString &swcatalog, const QStringList &repos, const QJsonArray &remotes)
{
    QList<Feed> out;
    for (const QString &repo : repos)
        for (const QString &end : {u".xml.gz"_s, u".xml"_s})
            if (const QString path = swcatalog + u"/xml/"_s + repo + end; QFile::exists(path)) {
                out.append({path, swcatalog + u"/icons/"_s, u"arch"_s, repo, {}});
                break;
            }
    for (const QJsonValue &one : remotes) {
        const QString folder = one[u"appstream"_s].toString();
        for (const QString &name : {u"/appstream.xml.gz"_s, u"/appstream.xml"_s})
            if (!folder.isEmpty() && QFile::exists(folder + name)) {
                out.append({folder + name, folder + u"/icons/"_s, u"flatpak"_s, one[u"name"_s].toString(), one[u"installation"_s].toString()});
                break;
            }
    }
    return out;
}

QString Catalog::stamp(const QList<Feed> &feeds, const QString &language)
{
    QString out = QString::number(Format) + u' ' + language;
    for (const Feed &feed : feeds) {
        const QFileInfo file(feed.path);
        out += u'\n' + feed.path + u' ' + feed.installation + u' ' + QString::number(file.lastModified().toMSecsSinceEpoch()) + u' ' + QString::number(file.size()) + u' ' + file.canonicalFilePath(); // Flatpak gives every file the same time, and each state a folder
    }
    return out;
}

Catalog::Data Catalog::build(const QList<Feed> &feeds, const QString &language, QIODevice *details, const std::atomic_bool *stop)
{
    const Language wanted{language, language.section(u'_', 0, 0)};
    Data out;
    out.stamp = stamp(feeds, language);
    QHash<QString, qsizetype> places; // of a key in out.apps
    qint64 at = 0;
    for (const Feed &feed : feeds) {
        Gunzip file(feed.path);
        if (!file.fine() || !file.open(QIODevice::ReadOnly))
            continue;
        QXmlStreamReader xml(&file);
        QString icons = feed.icons;
        while (!xml.atEnd() && !(stop && *stop)) {
            xml.readNext();
            if (!xml.isStartElement())
                continue;
            if (xml.name() == u"components") {
                if (const QString origin = xml.attributes().value(u"origin"_s).toString(); feed.kind == u"arch" && !origin.contains(u'/') && !origin.startsWith(u'.'))
                    icons += origin + u'/';
                continue;
            }
            if (xml.name() != u"component") {
                xml.skipCurrentElement();
                continue;
            }
            Component one = component(xml, wanted);
            Source source{feed.kind, feed.kind == u"arch" ? one.package : one.ref, feed.repo, feed.installation, one.version, at};
            if (xml.hasError() || one.id.isEmpty() || source.name.isEmpty() || source.name.startsWith(u"runtime/"_s))
                continue;
            const QByteArray text = QJsonDocument(QJsonObject{{u"blocks"_s, one.described}, {u"pictures"_s, one.pictures}, {u"links"_s, one.links}, {u"news"_s, one.news}, {u"launch"_s, one.launch.isEmpty() && one.id.endsWith(u".desktop"_s) ? one.id : one.launch}}).toJson(QJsonDocument::Compact) + '\n';
            if (details && details->write(text) == text.size())
                at += text.size();
            else
                source.details = -1;

            App app{key(one.id), one.name.text.isEmpty() ? one.id : one.name.text, one.summary.text, one.developer, one.license, one.cached.isEmpty() ? QString() : icons + one.cached, one.stock, one.categories, {}, one.released, Programs.contains(one.type), one.verified, {source}};
            QStringList lines{fold(app.name), key(one.id), fold(feed.kind == u"arch" ? one.package : QString()), fold(one.keywords.join(u' ')), fold(app.summary), fold(app.developer)};
            app.words = lines.join(u'\n');

            // the same app from another source: by its id, or by an older id that it says it had
            QStringList keys{app.id};
            for (const QString &id : one.ids)
                keys << key(id);
            // or by its name, when the package is called like the end of the id: Discord, discord and com.discordapp.Discord
            QString tail = fold(feed.kind == u"arch" ? one.package : app.id.section(u'.', -1));
            keys << fold(app.name) + u'\n' + tail.remove(u'-').remove(u'_');
            qsizetype place = -1;
            for (const QString &name : keys)
                if (const auto it = places.constFind(name); it != places.cend()) {
                    const App &there = out.apps[*it];
                    if (there.program == app.program && std::none_of(there.sources.cbegin(), there.sources.cend(), [&](const Source &s) { return s.kind == source.kind && s.repo == source.repo && s.installation == source.installation; })) {
                        place = *it;
                        break;
                    }
                }
            if (place < 0) {
                place = out.apps.size();
                out.apps.append(app);
            } else {
                App &there = out.apps[place];
                there.sources.append(source);
                there.released = qMax(there.released, app.released);
                there.verified = there.verified || app.verified;
                for (QString App::*field : {&App::icon, &App::summary, &App::developer, &App::license, &App::stock})
                    if ((there.*field).isEmpty())
                        there.*field = app.*field;
                for (const QString &category : app.categories)
                    if (!there.categories.contains(category))
                        there.categories << category;
            }
            for (const QString &name : keys)
                places.tryInsert(name, place);
        }
    }
    return out;
}

static QDataStream &operator<<(QDataStream &out, const Catalog::Source &s) { return out << s.kind << s.name << s.repo << s.installation << s.version << s.details; }
static QDataStream &operator>>(QDataStream &in, Catalog::Source &s) { return in >> s.kind >> s.name >> s.repo >> s.installation >> s.version >> s.details; }
static QDataStream &operator<<(QDataStream &out, const Catalog::App &a) { return out << a.id << a.name << a.summary << a.developer << a.license << a.icon << a.stock << a.categories << a.words << a.released << a.program << a.verified << a.sources; }
static QDataStream &operator>>(QDataStream &in, Catalog::App &a) { return in >> a.id >> a.name >> a.summary >> a.developer >> a.license >> a.icon >> a.stock >> a.categories >> a.words >> a.released >> a.program >> a.verified >> a.sources; }

bool Catalog::save(const Data &data, const QString &name)
{
    QSaveFile file(name);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    QDataStream out(&file);
    out.setVersion(QDataStream::Qt_6_9);
    out << Format << data.stamp << data.apps << Format;
    return out.status() == QDataStream::Ok && file.commit();
}

bool Catalog::load(Data &data, const QString &name)
{
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray all = file.readAll();
    QDataStream in(all);
    in.setVersion(QDataStream::Qt_6_9);
    quint32 first = 0, last = 0;
    in >> first;
    if (first != Format)
        return false;
    in >> data.stamp >> data.apps >> last;
    if (in.status() == QDataStream::Ok && last == Format)
        return true;
    data = {};
    return false;
}

QJsonObject Catalog::details(const QString &name, qint64 at)
{
    QFile file(name);
    if (at < 0 || !file.open(QIODevice::ReadOnly) || !file.seek(at))
        return {};
    return QJsonDocument::fromJson(file.readLine(4'000'000)).object();
}

int Catalog::rank(const QString &words, const QStringList &typed)
{
    // the lines of App::words, and what a word is worth there: whole, as the start of a word, anywhere
    static const int worth[][3] = {{100, 60, 30}, {50, 22, 12}, {90, 45, 25}, {40, 20, 0}, {16, 10, 3}, {14, 8, 0}};
    int all = 0;
    for (const QString &one : typed) {
        int best = 0, line = 0;
        for (qsizetype from = 0; from <= words.size() && line < 6; ++line) {
            qsizetype to = words.indexOf(u'\n', from);
            if (to < 0)
                to = words.size();
            const QStringView here = QStringView(words).mid(from, to - from);
            for (qsizetype i = here.indexOf(one); i >= 0; i = here.indexOf(one, i + 1)) {
                const bool starts = i == 0 || !here[i - 1].isLetterOrNumber(), ends = i + one.size() == here.size() || !here[i + one.size()].isLetterOrNumber();
                int points = worth[line][starts && ends ? 0 : starts ? 1 : 2];
                if (points && i == 0) // "code" is Code before it is Code::Blocks, and that before Visual Code
                    points += one.size() == here.size() ? 60 : 12;
                best = qMax(best, points);
                if (starts && ends)
                    break;
            }
            from = to + 1;
        }
        if (best == 0)
            return 0;
        all += best;
    }
    return typed.isEmpty() ? 0 : all / int(typed.size());
}
