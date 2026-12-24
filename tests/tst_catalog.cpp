// SPDX-License-Identifier: GPL-3.0-or-later
// The list of apps, the words that are shown, what comes from the network, and when to say something.
#include "catalog.h"
#include "net.h"
#include "watch.h"
#include "words.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

struct Feeds {
    QTemporaryDir dir;
    QString arch, flat;
    Feeds()
    {
        QDir(dir.path()).mkpath(u"arch/xml"_s);
        QDir(dir.path()).mkpath(u"flat"_s);
        arch = dir.filePath(u"arch"_s);
        flat = dir.filePath(u"flat"_s);
    }
    static void write(const QString &path, const QByteArray &text)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size())
            qFatal("not written");
    }
    void put(const QByteArray &ofArch, const QByteArray &ofFlat) const
    {
        write(arch + u"/xml/extra.xml"_s, "<?xml version=\"1.0\"?><components version=\"1.0\" origin=\"archlinux-extra\">" + ofArch + "</components>");
        write(flat + u"/appstream.xml"_s, "<?xml version=\"1.0\"?><components version=\"1.0\" origin=\"flatpak\">" + ofFlat + "</components>");
    }
    QList<Catalog::Feed> feeds() const
    {
        return Catalog::feeds(arch, {u"extra"_s}, {QJsonObject{{u"installation"_s, u"default"_s}, {u"name"_s, u"hub"_s}, {u"appstream"_s, flat}}});
    }
    Catalog::Data build(const QString &language = u"en_US"_s, QIODevice *details = nullptr) const { return Catalog::build(feeds(), language, details); }
};


static QByteArray read(const char *name)
{
    QFile file(QStringLiteral(SOURCE "/tests/") + QLatin1String(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
static const QByteArray Paint = read("paint.xml"), PaintFlat = read("paint-flatpak.xml");

class TestCatalog : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void oneEntryForEachApp()
    {
        Feeds feeds;
        feeds.put(Paint, PaintFlat);
        const Catalog::Data data = feeds.build();
        QCOMPARE(data.apps.size(), 1);
        const Catalog::App &app = data.apps[0];
        QCOMPARE(app.sources.size(), 2);
        QCOMPARE(app.sources[0].kind, u"arch"_s);
        QCOMPARE(app.sources[0].name, u"paint"_s);
        QCOMPARE(app.sources[1].name, u"app/org.example.Paint/x86_64/stable"_s);
        QCOMPARE(app.sources[1].version, u"2.1"_s);
        QCOMPARE(app.released, 1800000000);
        QVERIFY(app.verified && app.program);
        QCOMPARE(app.developer, u"Painters"_s);
        QCOMPARE(app.icon, feeds.arch + u"/icons/archlinux-extra/128x128/paint.png"_s);
    }
    void languages()
    {
        Feeds feeds;
        feeds.put(Paint, {});
        QCOMPARE(feeds.build().apps[0].name, u"Paint"_s);
        const Catalog::App pt = feeds.build(u"pt_BR"_s).apps[0];
        QCOMPARE(pt.name, u"Pintura"_s);
        QCOMPARE(pt.summary, u"Desenhe coisas"_s);
        QVERIFY(Catalog::rank(pt.words, {u"rabisco"_s}) > 0 && Catalog::rank(pt.words, {u"sketch"_s}) > 0);
    }
    void merging_data()
    {
        QTest::addColumn<QByteArray>("arch");
        QTest::addColumn<QByteArray>("flat");
        QTest::addColumn<int>("entries");
        const auto a = [](const char *id, const char *package, const char *name, const char *more = "", const char *type = "desktop-application") { return QByteArray("<component type=\"") + type + "\"><id>" + id + "</id><pkgname>" + package + "</pkgname><name>" + name + "</name>" + more + "</component>"; };
        const auto f = [](const char *id, const char *name, const char *more = "", const char *type = "desktop") { return QByteArray("<component type=\"") + type + "\"><id>" + id + "</id><name>" + name + "</name>" + more + "<bundle type=\"flatpak\">app/" + id + "/x86_64/stable</bundle></component>"; };
        QTest::newRow("other capitals") << a("org.example.Kite.desktop", "kite", "Kite") << f("org.example.kite", "Kite") << 1;
        QTest::newRow("an older id") << a("kite.desktop", "kite", "Kite 5") << f("org.example.Kite", "Kite", "<provides><id>kite.desktop</id></provides>") << 1;
        QTest::newRow("name and package") << a("discord.desktop", "discord", "Discord") << f("com.discordapp.Discord", "Discord") << 1;
        QTest::newRow("only the name") << a("notes-a.desktop", "notes-a", "Notes") << f("com.other.Pad", "Notes") << 2;
        QTest::newRow("an addon isn't the app") << a("org.example.kite", "kite-plugin", "Kite", "", "addon") << f("org.example.kite", "Kite") << 2;
        QTest::newRow("twice in one source") << a("org.example.kite", "kite", "Kite") + a("org.example.kite", "kite-git", "Kite") << QByteArray() << 2;
        QTest::newRow("a runtime isn't an app") << QByteArray() << QByteArray("<component type=\"runtime\"><id>org.P</id><name>P</name><bundle type=\"flatpak\">runtime/org.P/x86_64/1</bundle></component>") << 0;
        QTest::newRow("without a package") << QByteArray("<component type=\"desktop\"><id>x</id><name>X</name></component>") << QByteArray() << 0;
    }
    void merging()
    {
        QFETCH(QByteArray, arch);
        QFETCH(QByteArray, flat);
        Feeds feeds;
        feeds.put(arch, flat);
        QTEST(int(feeds.build().apps.size()), "entries");
    }
    void detailsAreOnlyText()
    {
        Feeds feeds;
        feeds.put(PaintFlat, Paint); // the first has no package there, the second no bundle: nothing
        QCOMPARE(feeds.build().apps.size(), 0);
        feeds.put(Paint, PaintFlat);
        QFile out(feeds.dir.filePath(u"details"_s));
        QVERIFY(out.open(QIODevice::WriteOnly));
        const Catalog::Data data = feeds.build(u"en"_s, &out);
        out.close();
        const QJsonObject all = Catalog::details(out.fileName(), data.apps[0].sources[0].details);
        const QJsonArray blocks = all[u"blocks"_s].toArray();
        QCOMPARE(blocks.size(), 4);
        QCOMPARE(blocks[0][u"text"_s].toString(), u"It is good."_s);
        QCOMPARE(blocks[2][u"kind"_s].toString(), u"li"_s);
        QCOMPARE(blocks[3][u"text"_s].toString(), u"Three <b>"_s); // shown as it is
        QCOMPARE(all[u"pictures"_s].toArray().size(), 1); // only https
        QCOMPARE(all[u"pictures"_s][0][u"small"_s].toString(), u"https://p.example.org/752.png"_s);
        QCOMPARE(all[u"pictures"_s][0][u"large"_s].toString(), u"https://p.example.org/big.png"_s);
        QCOMPARE(all[u"links"_s].toObject().keys(), QStringList{u"homepage"_s}); // no javascript: and no file:
        QCOMPARE(all[u"news"_s].toArray().size(), 2);
        QCOMPARE(all[u"launch"_s].toString(), u"org.example.Paint.desktop"_s);
        QVERIFY(Catalog::details(out.fileName(), data.apps[0].sources[1].details).contains(u"blocks"_s));
        QVERIFY(Catalog::details(out.fileName(), -1).isEmpty());
        QVERIFY(Catalog::details(out.fileName(), 1 << 20).isEmpty());
    }
    void damagedFeeds()
    {
        Feeds feeds;
        feeds.put(Paint + "<component type=\"desktop\"><id>half</id><pkgname>half</pkgname><name>Ha", PaintFlat);
        QCOMPARE(feeds.build().apps.size(), 1); // what came before the damage, and the other source
        Feeds::write(feeds.arch + u"/xml/extra.xml"_s, QByteArray(100'000, '\xff'));
        QCOMPARE(feeds.build().apps.size(), 1);
        Feeds::write(feeds.arch + u"/xml/extra.xml"_s, "<!DOCTYPE x [<!ENTITY a \"aaaaaaaaaa\"><!ENTITY b \"&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;\"><!ENTITY c \"&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;\"><!ENTITY d \"&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;\"><!ENTITY e SYSTEM \"file:///etc/passwd\">]><components><component type=\"desktop\"><id>bomb</id><pkgname>bomb</pkgname><name>&d;&d;&d;&e;</name></component></components>");
        for (const Catalog::App &app : feeds.build().apps)
            QVERIFY(app.name.size() <= 400 && !app.name.contains(u"root:"_s));
    }
    void compressed()
    {
        if (QStandardPaths::findExecutable(u"gzip"_s).isEmpty())
            QSKIP("there is no gzip");
        Feeds feeds;
        feeds.put(Paint, {});
        QCOMPARE(QProcess::execute(u"gzip"_s, {feeds.arch + u"/xml/extra.xml"_s}), 0);
        QCOMPARE(feeds.build().apps.size(), 1);
        QFile file(feeds.arch + u"/xml/extra.xml.gz"_s); // cut in the middle
        QVERIFY(file.open(QIODevice::ReadWrite) && file.resize(file.size() / 2));
        QVERIFY(feeds.build().apps.size() <= 1);
    }
    void kept()
    {
        Feeds feeds;
        feeds.put(Paint, PaintFlat);
        const Catalog::Data data = feeds.build();
        const QString file = feeds.dir.filePath(u"catalog"_s);
        QVERIFY(Catalog::save(data, file));
        Catalog::Data again;
        QVERIFY(Catalog::load(again, file));
        QCOMPARE(again.stamp, data.stamp);
        QCOMPARE(again.apps[0].words, data.apps[0].words);
        QCOMPARE(again.apps[0].sources[1].name, data.apps[0].sources[1].name);
        QFile cut(file); // the disk was full, or the computer went off
        QVERIFY(cut.open(QIODevice::ReadWrite));
        for (qint64 size = cut.size() - 1; size > 0; size -= 7) {
            QVERIFY(cut.resize(size));
            QVERIFY(!Catalog::load(again, file));
            QVERIFY(again.apps.isEmpty());
        }
    }
    void newDescriptionsAreNoticed()
    {
        Feeds feeds;
        feeds.put(Paint, PaintFlat);
        const QString before = Catalog::stamp(feeds.feeds(), u"en"_s);
        QCOMPARE(Catalog::stamp(feeds.feeds(), u"en"_s), before);
        QVERIFY(Catalog::stamp(feeds.feeds(), u"pt"_s) != before);
        feeds.put(Paint + Paint, PaintFlat);
        QVERIFY(Catalog::stamp(feeds.feeds(), u"en"_s) != before);
    }
    void searching()
    {
        const auto points = [](const QString &name, const QString &package, const QString &summary, const QString &typed) { return Catalog::rank(Catalog::fold(name) + u"\norg.x\n"_s + package + u"\n\n"_s + Catalog::fold(summary) + u'\n', Catalog::fold(typed).split(u' ', Qt::SkipEmptyParts)); };
        QVERIFY(points(u"Code"_s, u"code"_s, {}, u"code"_s) > points(u"Code::Blocks"_s, u"codeblocks"_s, {}, u"code"_s));
        QVERIFY(points(u"Code::Blocks"_s, u"codeblocks"_s, {}, u"code"_s) > points(u"Barcode"_s, u"barcode"_s, {}, u"code"_s));
        QVERIFY(points(u"Firefox"_s, u"firefox"_s, {}, u"fire"_s) > points(u"Wall"_s, u"wall"_s, u"Keeps fire out"_s, u"fire"_s));
        QVERIFY(points(u"Café"_s, u"cafe"_s, {}, u"CAFE"_s) > 0);
        QVERIFY(points(u"Paint"_s, u"paint"_s, u"Draw with a pen"_s, u"paint pen"_s) > 0);
        QCOMPARE(points(u"Paint"_s, u"paint"_s, u"Draw with a pen"_s, u"paint gun"_s), 0); // every word
        QCOMPARE(points(u"Paint"_s, u"paint"_s, {}, {}), 0);
    }

    // ---- What is shown
    void plainText()
    {
        QCOMPARE(Words::plain(u"a\n\tb\u202Ecod.exe\u200F \u0000"_s), u"a bcod.exe"_s);
        QCOMPARE(Words::plain(u"x"_s.repeated(1000), 10).size(), 10);
        QCOMPARE(Words::few({u"a"_s, u"b"_s, u"c"_s, u"d"_s}, 2).left(4), u"a, b"_s);
        QCOMPARE(Words::few({u"a"_s, u"b"_s, u"c"_s}, 2), u"a, b, c"_s); // "and 1 more" would be longer
    }
    void everyCodeHasWords()
    {
        // every code that the engine and the worker can answer, taken from their sources
        QSet<QString> codes;
        for (const QString &name : {u"/engine/main.cpp"_s, u"/arch/arch.cpp"_s, u"/worker/flat.cpp"_s, u"/worker/firmware.cpp"_s, u"/worker/main.cpp"_s}) {
            QFile file(QStringLiteral(SOURCE) + name);
            QVERIFY(file.open(QIODevice::ReadOnly));
            static const QRegularExpression code(u"\\{\"([a-z]+)\", \\{"_s);
            for (auto it = code.globalMatch(QString::fromUtf8(file.readAll())); it.hasNext();)
                codes.insert(it.next().captured(1));
        }
        QVERIFY2(codes.size() > 8, qPrintable(QStringList(codes.values()).join(u' ')));
        const QString other = Words::problem(u"other"_s, {}).title;
        for (const QString &one : std::as_const(codes))
            if (one != u"other" && one != u"request" && one != u"failed") // "request" never reaches the window, "failed" is a result
                QVERIFY2(Words::problem(one, {u"x"_s}).title != other, qPrintable(one));
    }
    void permissions()
    {
        QCOMPARE(Words::permission(u"filesystem:host"_s).weight, 2);
        QCOMPARE(Words::permission(u"filesystem:home"_s).weight, 2);
        QCOMPARE(Words::permission(u"filesystem:home:ro"_s).weight, 2);
        QCOMPARE(Words::permission(u"device:all"_s).weight, 2);
        QCOMPARE(Words::permission(u"socket:x11"_s).weight, 2);
        QCOMPARE(Words::permission(u"socket:session-bus"_s).weight, 2);
        QCOMPARE(Words::permission(u"socket:wayland"_s).weight, 0);
        QCOMPARE(Words::permission(u"session:org.freedesktop.Flatpak=talk"_s).weight, 2); // the way out of the box
        QCOMPARE(Words::permission(u"session:org.freedesktop.*=talk"_s).weight, 2);
        QCOMPARE(Words::permission(u"session:org.freedesktop.Notifications=talk"_s).weight, 0);
        QVERIFY(!Words::permission(u"something:nobody:knows"_s).text.isEmpty());
    }

    // ---- What comes from the network
    void blocks()
    {
        const QJsonArray all = Net::blocks(u"<p>Run <code>pacman -Syu</code> &amp; wait<br/>then</p><pre><code>a\n  b</code></pre><ul><li>x &#60;y&#x3e;</li></ul><script>evil()</script><img src='http://t/x'><a href='javascript:1'>go</a>&bogus; <"_s);
        QStringList out;
        for (const QJsonValue &one : all)
            out << one[u"kind"_s].toString() + u':' + one[u"text"_s].toString();
        QCOMPARE(out, (QStringList{u"p:Run pacman -Syu & wait"_s, u"p:then"_s, u"code:a\n  b"_s, u"li:x <y>"_s, u"p:go&bogus;"_s}));
        QVERIFY(Net::blocks(u"<p>"_s.repeated(100'000)).size() <= 300);
        QVERIFY(Net::blocks(u"<script>never closed"_s).isEmpty());
        Net::blocks(u"&#0;&#xD800;&#x110000;&#99999999999999;"_s); // doesn't fall over
    }
    void news()
    {
        const QByteArray item = "<item><title>%1</title><link>%2</link><description>&lt;p&gt;%3&lt;/p&gt;</description><pubDate>Mon, 21 Dec 2026 10:00:00 +0000</pubDate></item>";
        const auto one = [&](const char *title, const char *link, const char *text) { return QByteArray(item).replace("%1", title).replace("%2", link).replace("%3", text); };
        const QJsonArray all = Net::news("<rss><channel><title>Arch</title>" + one("glib &gt;= 2 requires manual intervention", "https://archlinux.org/news/a/", "Do it") + one("New wallpapers", "http://plain/", "Look") + "</channel></rss>");
        QCOMPARE(all.size(), 2);
        QVERIFY(all[0][u"manual"_s].toBool());
        QCOMPARE(all[0][u"title"_s].toString(), u"glib >= 2 requires manual intervention"_s);
        QCOMPARE(all[0][u"at"_s].toInteger(), 1797847200);
        QVERIFY(!all[1][u"manual"_s].toBool());
        QCOMPARE(all[1][u"link"_s].toString(), QString());
        QVERIFY(Net::news("<html>login first").isEmpty());
    }
    void pictures()
    {
        QCOMPARE(Net::kindOf("\x89PNG\r\n\x1a\nxxxx"), u"png"_s);
        QCOMPARE(Net::kindOf("<svg xmlns='http://www.w3.org/2000/svg'/>"), QString()); // it could ask for more files
        QCOMPARE(Net::kindOf("<html>"), QString());
        QTemporaryDir dir;
        Net net(dir.path());
        for (const QString &address : {u"file:///etc/passwd"_s, u"http://example.org/x.png"_s, u"ftp://x/y"_s, u"nonsense"_s, QString()}) {
            QString said = u"nothing"_s;
            net.picture(address, [&](const QString &file) { said = file; });
            QCOMPARE(said, QString()); // at once, without the network
        }
    }

    // ---- When
    void whenToLook()
    {
        QCOMPARE(Watch::next(1000, 0), 1000 + Watch::Day);
        QCOMPARE(Watch::next(1000, 1), 1000 + Watch::Day + 6 * 3600);
        QVERIFY(Watch::may({false, false, true}));
        QVERIFY(!Watch::may({true, false, true}));
        QVERIFY(!Watch::may({false, true, true}));
        QVERIFY(!Watch::may({false, false, false}));
    }
    void whenToTell()
    {
        const auto updates = [](const QStringList &names) {
            QJsonArray all;
            for (const QString &name : names)
                all.append(QJsonObject{{u"name"_s, name}, {u"version"_s, u"2-1"_s}});
            return QJsonObject{{u"arch"_s, QJsonObject{{u"updates"_s, all}}}};
        };
        const QString a = Watch::sign(updates({u"a"_s, u"b"_s})), b = Watch::sign(updates({u"a"_s, u"c"_s}));
        QCOMPARE(Watch::sign(updates({u"b"_s, u"a"_s})), a);
        QVERIFY(a != b && !a.isEmpty() && Watch::sign(updates({})).isEmpty());
        const qint64 now = 1'000'000'000, day = Watch::Day;
        QVERIFY(Watch::tell(a, 2, {}, now, 7));
        QVERIFY(!Watch::tell(a, 2, {a, now - 30 * day}, now, 7)); // the same ones
        QVERIFY(!Watch::tell(b, 2, {a, now - 2 * day}, now, 7)); // others, but too soon
        QVERIFY(Watch::tell(b, 2, {a, now - 8 * day}, now, 7));
        QVERIFY(Watch::tell(b, 2, {a, now + 100 * day}, now, 7)); // the clock was wrong
        QVERIFY(!Watch::tell({}, 0, {a, 1}, now, 7));
    }
    void count()
    {
        const QJsonArray runtime{QJsonObject{{u"app"_s, false}}}, both{QJsonObject{{u"app"_s, false}}, QJsonObject{{u"app"_s, true}}};
        QCOMPARE(Watch::count({{u"flatpak"_s, QJsonObject{{u"updates"_s, runtime}}}}).all(), 1);
        QCOMPARE(Watch::count({{u"flatpak"_s, QJsonObject{{u"updates"_s, both}}}}).all(), 1);
        QCOMPARE(Watch::count({}).all(), 0);
    }
};

QTEST_GUILESS_MAIN(TestCatalog)
#include "tst_catalog.moc"
