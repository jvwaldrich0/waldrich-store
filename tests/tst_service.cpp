// SPDX-License-Identifier: GPL-3.0-or-later
// The service: jobs that go on without it, what it looks for, and the few notices. The engine and the worker are small
// scripts here, and so is the bell of the desktop.
#include "service.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QDBusObjectPath>
#include <QTemporaryDir>
#include <QTest>
#include <csignal>

using namespace Qt::StringLiterals;

class Bell : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")

public:
    QStringList titles, texts;

public Q_SLOTS:
    Q_SCRIPTABLE uint Notify(const QString &, uint, const QString &, const QString &title, const QString &text, const QStringList &, const QVariantMap &, int)
    {
        titles << title;
        texts << text;
        return uint(titles.size());
    }

Q_SIGNALS:
    Q_SCRIPTABLE void ActionInvoked(uint number, const QString &action);
    Q_SCRIPTABLE void NotificationClosed(uint number, uint reason);
};

class Window : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.jvwaldrich0.VitroStore.Window")

public:
    QStringList pages;

public Q_SLOTS:
    Q_SCRIPTABLE void Show(const QString &page) { pages << page; }
};

// Plasma's list of running jobs, with one place in it
class Desk : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.JobViewServerV2")

public:
    QVariantMap about;
    int asked = 0;

public Q_SLOTS:
    Q_SCRIPTABLE QDBusObjectPath requestView(const QString &, int can, const QVariantMap &hints)
    {
        ++asked;
        about = hints;
        about[u"can"_s] = can;
        return QDBusObjectPath(u"/view"_s);
    }
};

class View : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.JobViewV3")

public:
    QVariantMap last;
    QList<uint> ended;

public Q_SLOTS:
    Q_SCRIPTABLE void update(const QVariantMap &what) { last = what; }
    Q_SCRIPTABLE void terminate(uint code, const QString &, const QVariantMap &) { ended << code; }
};

static const QString Digest = QStringLiteral("a").repeated(64);

struct Place {
    QTemporaryDir dir;
    bool installed = true;
    Watch::Now now;

    Place()
    {
        for (const char *one : {"engine", "own", "cache", "packages"})
            QDir(dir.path()).mkpath(QString::fromLatin1(one));
        write(u"boot"_s, "first\n");
        write(u"news.json"_s, "{}");
        // both write what they were asked for, and how far they are, where the real ones do
        script(u"worker"_s, "echo \"$@\" >> '" + path() + "/asked'\ncase $1 in updates) cat '" + path() + "/news.json';; *-run) kind=$1; id=$2; shift 3; " + job("own") + ";; esac\n");
        script(u"pkexec"_s, "echo \"$@\" >> '" + path() + "/started'\nid=$2\n[ -f '" + path() + "/deny' ] && exit 126\n[ -f '" + path() + "/wait' ] && exec sleep 60\necho started\n(" + job("engine") + ") <&0 & while read -r line; do echo $line > '" + path() + "/told'; done\nwait\n");
        write(u"part"_s, "");
    }
    QByteArray path() const { return QFile::encodeName(dir.path()); }
    QByteArray job(const QByteArray &folder) const
    {
        const QByteArray to = "'" + path() + "/" + folder + "/";
        return "say() { printf '{\"id\":\"%s\",\"pid\":%s,\"stage\":\"%s\",\"what\":\"x\",\"done\":%s,\"total\":10,\"stoppable\":true,\"result\":\"%s\",\"details\":%s}' $id $(exec sh -c 'echo $PPID') $1 $2 \"$3\" \"${4:-{\\}}\" > " + to + "n'; mv " + to + "n' " + to + "state.json'; }; trap 'say changing 5 stopped; exit' INT; echo hello > " + to + "log'; say downloading 5; while [ -f '" + path() + "/hold' ]; do sleep .05; done; [ -f '" + path() + "/die' ] && exit; say finishing 10 \"$(cat '" + path() + "/result' 2>/dev/null || echo done)\" '{\"restart\":true}'";
    }
    void write(const QString &name, const QByteArray &text) const
    {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size())
            qFatal("not written");
    }
    void script(const QString &name, const QByteArray &text) const
    {
        write(name, "#!/bin/sh\n" + text);
        QFile::setPermissions(dir.filePath(name), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    QStringList lines(const QString &name) const
    {
        QFile file(dir.filePath(name));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split(u'\n', Qt::SkipEmptyParts) : QStringList();
    }
    Job::Places places() const { return {{dir.filePath(u"pkexec"_s), installed ? dir.filePath(u"worker"_s) : u"/nowhere"_s}, dir.filePath(u"worker"_s), dir.filePath(u"engine"_s), dir.filePath(u"own"_s)}; }
    Service::Around around() const
    {
        Service::Around out;
        out.job = places();
        out.now = [this] { return now; };
        out.cache = dir.filePath(u"cache"_s);
        out.watched = {dir.filePath(u"packages"_s)};
        out.boot = dir.filePath(u"boot"_s);
        out.pause = 100000;
        return out;
    }
    void updates(const QStringList &names, const QStringList &restart = {}, bool online = true) const
    {
        QJsonArray all;
        for (const QString &name : names)
            all.append(QJsonObject{{u"name"_s, name}, {u"version"_s, u"2-1"_s}});
        QJsonObject out{{u"arch"_s, QJsonObject{{u"updates"_s, all}, {u"restart"_s, QJsonArray::fromStringList(restart)}}}, {u"online"_s, online}, {u"at"_s, 5}};
        write(u"news.json"_s, QJsonDocument(out).toJson());
    }
    static QJsonArray steps(const QStringList &kinds)
    {
        QJsonArray out;
        for (const QString &kind : kinds)
            out.append(QJsonObject{{u"kind"_s, kind}, {u"digest"_s, Digest}, {u"words"_s, QJsonArray{u"install"_s, u"x"_s}}, {u"title"_s, u"Install x"_s}});
        return out;
    }
};

static QString compact(const QJsonArray &a) { return QString::fromUtf8(QJsonDocument(a).toJson()); }

class TestService : public QObject
{
    Q_OBJECT
    QTemporaryDir m_config;
    Bell m_bell;
    QString file() const { return m_config.path() + u"/vitro-store/vitro-stored.conf"_s; }

private Q_SLOTS:
    void initTestCase()
    {
        auto bus = QDBusConnection::sessionBus();
        if (!bus.isConnected() || bus.interface()->isServiceRegistered(u"org.kde.KWin"_s) || bus.interface()->isServiceRegistered(u"org.freedesktop.Notifications"_s))
            QSKIP("this needs a session bus of its own: dbus-run-session --config-file=tests/bus.conf");
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config.path());
        QVERIFY(bus.registerObject(u"/org/freedesktop/Notifications"_s, &m_bell, QDBusConnection::ExportScriptableContents));
        QVERIFY(bus.registerService(u"org.freedesktop.Notifications"_s));
    }
    void init()
    {
        QFile::remove(file());
        m_bell.titles.clear();
        m_bell.texts.clear();
    }

    // ---- Jobs
    void oneAfterTheOther()
    {
        Place place;
        Job job(place.places());
        QSignalSpy ended(&job, &Job::ended);
        QCOMPARE(job.start(Place::steps({u"arch"_s, u"flatpak"_s})), QString());
        QVERIFY(job.active());
        QVERIFY(job.state()[u"asking"_s].toBool()); // for the password
        QVERIFY(ended.wait(10000));
        QCOMPARE(job.state()[u"result"_s].toString(), u"done"_s);
        QVERIFY(job.state()[u"restart"_s].toBool());
        QCOMPARE(job.state()[u"steps"_s][1][u"result"_s].toString(), u"done"_s);
        const QStringList started = place.lines(u"started"_s);
        QCOMPARE(started.size(), 1);
        QVERIFY2(started[0].contains(u' ' + Digest + u" install x"_s), qPrintable(started[0])); // what was agreed on, and nothing else
        QVERIFY(place.lines(u"asked"_s).constLast().startsWith(u"flatpak-run "_s));
        QVERIFY(job.log().contains(u"hello"_s));
    }
    void refusals()
    {
        Place place;
        Job job(place.places());
        QCOMPARE(job.start({}), u"request"_s);
        QJsonArray bad = Place::steps({u"arch"_s});
        const auto with = [&](const char *name, const QJsonValue &value) {
            QJsonObject one = bad[0].toObject();
            one[QLatin1String(name)] = value;
            return QJsonArray{one};
        };
        QCOMPARE(job.start(with("digest", u"short"_s)), u"request"_s);
        QCOMPARE(job.start(with("digest", QJsonValue())), u"request"_s);
        QCOMPARE(job.start(with("kind", u"shell"_s)), u"request"_s);
        QCOMPARE(job.start(with("words", QJsonArray())), u"request"_s);
        QCOMPARE(job.start(with("words", QJsonArray{u"install"_s, QString()})), u"request"_s);
        QVERIFY(!job.active());
        place.installed = false;
        Job without(place.places());
        QCOMPARE(without.start(bad), u"engine"_s);
        QCOMPARE(without.start(Place::steps({u"flatpak"_s})), QString()); // that works without it
        QCOMPARE(without.start(Place::steps({u"flatpak"_s})), u"busy"_s);
        QTRY_VERIFY(!without.active());
        QVERIFY(place.lines(u"started"_s).isEmpty());
    }
    void noPasswordNoChange()
    {
        Place place;
        place.write(u"deny"_s, {});
        Job job(place.places());
        QSignalSpy ended(&job, &Job::ended);
        job.start(Place::steps({u"arch"_s, u"flatpak"_s}));
        QVERIFY(ended.wait(10000));
        QCOMPARE(job.state()[u"result"_s].toString(), u"failed"_s);
        QCOMPARE(job.state()[u"steps"_s][0][u"details"_s][u"problems"_s][0][u"code"_s].toString(), u"denied"_s);
        QVERIFY(place.lines(u"asked"_s).isEmpty()); // the second wasn't started
    }
    void afterANewLibrary()
    {
        Place place;
        place.script(u"pkexec"_s, "echo 'engine: error while loading shared libraries: libalpm.so.99: cannot open' >&2; exit 127\n");
        Job job(place.places());
        job.start(Place::steps({u"arch"_s}));
        QTRY_VERIFY(!job.active());
        QCOMPARE(job.state()[u"steps"_s][0][u"details"_s][u"problems"_s][0][u"code"_s].toString(), u"rebuild"_s);
        place.script(u"worker"_s, "exit 127\n");
        Service service(place.around());
        service.Check(false);
        QTRY_COMPARE(QJsonDocument::fromJson(service.State().toUtf8())[u"problem"_s].toString(), u"rebuild"_s);
    }
    void stopping()
    {
        Place place;
        place.write(u"wait"_s, {});
        Job job(place.places());
        QSignalSpy ended(&job, &Job::ended);
        job.start(Place::steps({u"arch"_s})); // while the password is asked for
        QTRY_COMPARE(place.lines(u"started"_s).size(), 1);
        job.stop();
        QVERIFY(ended.count() || ended.wait(10000));
        QCOMPARE(job.state()[u"result"_s].toString(), u"stopped"_s);
        QFile::remove(place.dir.filePath(u"wait"_s));
        place.write(u"hold"_s, {});
        job.start(Place::steps({u"arch"_s})); // while it works: only the engine decides
        QTRY_VERIFY(job.state()[u"stoppable"_s].toBool() && !job.state()[u"asking"_s].toBool() && job.state()[u"stage"_s] == u"downloading"_s);
        job.stop();
        QTRY_COMPARE(place.lines(u"told"_s), QStringList{u"stop"_s});
        QVERIFY(job.active());
        QFile::remove(place.dir.filePath(u"hold"_s));
        QTRY_VERIFY(!job.active());
        place.write(u"hold"_s, {});
        job.start(Place::steps({u"flatpak"_s}));
        QTRY_VERIFY(job.state()[u"stage"_s] == u"downloading"_s);
        job.stop();
        QTRY_VERIFY(!job.active());
        QCOMPARE(job.state()[u"result"_s].toString(), u"stopped"_s);
    }
    void aServiceThatStartsAgain()
    {
        for (const QString &kind : {u"arch"_s, u"flatpak"_s}) {
            Place place;
            place.write(u"hold"_s, {});
            {
                Job job(place.places());
                job.start(Place::steps({kind}));
                QTRY_VERIFY(job.state()[u"stage"_s] == u"downloading"_s);
                for (QProcess *front : job.findChildren<QProcess *>()) // what KillMode=process leaves alone
                    front->setParent(nullptr);
            }
            Job again(place.places());
            again.resume();
            QVERIFY(again.active());
            QTRY_COMPARE(again.state()[u"done"_s].toInt(), 5);
            QCOMPARE(again.start(Place::steps({kind})), u"busy"_s);
            if (kind == u"arch")
                QVERIFY(!again.state()[u"stoppable"_s].toBool()); // the wish couldn't reach it any more
            QFile::remove(place.dir.filePath(u"hold"_s));
            QTRY_VERIFY(!again.active());
            QCOMPARE(again.state()[u"result"_s].toString(), u"done"_s);
        }
    }
    void aWorkerThatDies()
    {
        Place place;
        place.write(u"hold"_s, {});
        place.write(u"die"_s, {});
        Job job(place.places());
        job.start(Place::steps({u"flatpak"_s, u"flatpak"_s}));
        QTRY_VERIFY(job.state()[u"stage"_s] == u"downloading"_s);
        QFile::remove(place.dir.filePath(u"hold"_s));
        QTRY_VERIFY_WITH_TIMEOUT(!job.active(), 10000);
        QCOMPARE(job.state()[u"result"_s].toString(), u"broken"_s); // not "done", and what follows isn't tried
        QCOMPARE(job.state()[u"steps"_s][0][u"details"_s][u"problems"_s][0][u"code"_s].toString(), u"died"_s);
        QVERIFY(job.state()[u"steps"_s][1][u"result"_s].isUndefined());
    }
    void seen()
    {
        Place place;
        Job job(place.places());
        job.start(Place::steps({u"flatpak"_s}));
        job.forget();
        QVERIFY(job.active()); // not while it runs
        QTRY_VERIFY(!job.active());
        QCOMPARE(QFile::permissions(job.logFile()) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
        job.forget();
        QVERIFY(job.state().isEmpty());
        Job again(place.places());
        again.resume();
        QVERIFY(again.state().isEmpty());
    }

    // ---- Looking, and saying it
    void oneNotice()
    {
        Place place;
        place.updates({u"a"_s, u"b"_s});
        Service service(place.around());
        QSignalSpy found(&service, &Service::Found);
        service.Check(false);
        QTRY_COMPARE(m_bell.titles.size(), 1);
        QVERIFY2(m_bell.texts[0].contains(u'2'), qPrintable(m_bell.texts[0]));
        QCOMPARE(place.lines(u"asked"_s), QStringList{u"updates online"_s});
        QCOMPARE(found.count(), 1);
        service.Check(false); // the same again
        QTRY_COMPARE(place.lines(u"asked"_s).size(), 2);
        place.updates({u"c"_s}); // others, on the same day
        QTest::qWait(300);
        service.Check(false);
        QTRY_COMPARE(QJsonDocument::fromJson(service.State().toUtf8())[u"count"_s].toInt(), 1);
        QTest::qWait(200);
        QCOMPARE(m_bell.titles.size(), 1);
    }
    void silence()
    {
        Place place;
        place.updates({u"a"_s});
        Service service(place.around());
        service.Set(u"notices"_s, 0);
        service.Set(u"days"_s, 1000);
        service.Set(u"nonsense"_s, 5);
        const QJsonObject options = QJsonDocument::fromJson(service.State().toUtf8())[u"options"_s].toObject();
        QCOMPARE(options, (QJsonObject{{u"automatic"_s, true}, {u"notices"_s, false}, {u"days"_s, 60}}));
        service.Check(false);
        QTRY_COMPARE(QJsonDocument::fromJson(service.State().toUtf8())[u"count"_s].toInt(), 1);
        QTest::qWait(200);
        QVERIFY(m_bell.titles.isEmpty());
    }
    void anOpenWindowIsEnough()
    {
        Place place;
        place.updates({u"a"_s}, {u"linux"_s});
        Window window;
        auto bus = QDBusConnection::sessionBus();
        QVERIFY(bus.registerObject(u"/Window"_s, &window, QDBusConnection::ExportScriptableContents) && bus.registerService(u"io.github.jvwaldrich0.VitroStore.Window"_s));
        Service service(place.around());
        service.Check(false);
        QTRY_COMPARE(QJsonDocument::fromJson(service.State().toUtf8())[u"count"_s].toInt(), 1);
        QTest::qWait(200);
        QVERIFY(m_bell.titles.isEmpty());
        service.Open(u"updates"_s);
        QTRY_COMPARE(window.pages, QStringList{u"updates"_s});
        bus.unregisterService(u"io.github.jvwaldrich0.VitroStore.Window"_s);
        bus.unregisterObject(u"/Window"_s);
    }
    void theDesktopSeesIt() // while the window is closed
    {
        Place place;
        place.write(u"hold"_s, "");
        Desk desk;
        View view;
        Window window;
        auto bus = QDBusConnection::sessionBus();
        QVERIFY(bus.registerObject(u"/JobViewServer"_s, &desk, QDBusConnection::ExportScriptableContents) && bus.registerObject(u"/view"_s, &view, QDBusConnection::ExportScriptableContents) && bus.registerObject(u"/Window"_s, &window, QDBusConnection::ExportScriptableContents) && bus.registerService(u"org.kde.kuiserver"_s));
        Service service(place.around());
        QCOMPARE(service.Start(compact(Place::steps({u"arch"_s}))), QString());
        QTRY_COMPARE(view.last[u"percent"_s].toInt(), 50);
        QCOMPARE(view.last[u"title"_s].toString(), u"Install x"_s);
        QCOMPARE(desk.about[u"vitroJob"_s].toString(), u"install"_s);
        QCOMPARE(desk.about[u"can"_s].toInt(), 0); // stopping is for the window, which knows when it may
        QFile::remove(place.dir.filePath(u"hold"_s));
        QTRY_COMPARE(view.ended, QList<uint>{1}); // the service tells how it ended
        QTRY_COMPARE(m_bell.titles.size(), 1);
        // an open window shows it itself
        place.write(u"hold"_s, "");
        QVERIFY(bus.registerService(u"io.github.jvwaldrich0.VitroStore.Window"_s));
        QCOMPARE(service.Start(compact(Place::steps({u"arch"_s}))), QString());
        QTRY_COMPARE(QJsonDocument::fromJson(service.State().toUtf8())[u"percent"_s].toInt(), 50);
        QTest::qWait(700);
        QCOMPARE(desk.asked, 1);
        QFile::remove(place.dir.filePath(u"hold"_s));
        QTRY_VERIFY(!QJsonDocument::fromJson(service.State().toUtf8())[u"job"_s][u"active"_s].toBool());
        for (const QString &name : {u"io.github.jvwaldrich0.VitroStore.Window"_s, u"org.kde.kuiserver"_s})
            bus.unregisterService(name);
        for (const QString &path : {u"/JobViewServer"_s, u"/view"_s, u"/Window"_s})
            bus.unregisterObject(path);
    }
    void looksByItself_data()
    {
        QTest::addColumn<bool>("battery");
        QTest::addColumn<bool>("metered");
        QTest::addColumn<bool>("online");
        QTest::addColumn<bool>("automatic");
        QTest::addColumn<bool>("looks");
        QTest::newRow("plugged in") << false << false << true << true << true;
        QTest::newRow("battery") << true << false << true << true << false;
        QTest::newRow("metered") << false << true << true << true << false;
        QTest::newRow("offline") << false << false << false << true << false;
        QTest::newRow("told not to") << false << false << true << false << false;
    }
    void looksByItself()
    {
        QFETCH(bool, battery);
        QFETCH(bool, metered);
        QFETCH(bool, online);
        QFETCH(bool, automatic);
        Place place;
        place.now = {battery, metered, online};
        Service::Around around = place.around();
        around.pause = 0;
        Service service(around);
        service.Set(u"automatic"_s, automatic);
        service.start();
        QTRY_VERIFY(place.lines(u"asked"_s).contains(u"updates arch"_s)); // from what is here: always
        QTest::qWait(1600);
        QTEST(place.lines(u"asked"_s).contains(u"updates online"_s), "looks");
    }
    void notBeforeADay()
    {
        Place place;
        {
            QSettings settings(QSettings::NativeFormat, QSettings::UserScope, u"vitro-store"_s, u"vitro-stored"_s);
            settings.setValue(u"looked"_s, QDateTime::currentSecsSinceEpoch() - 3600);
        }
        Service::Around around = place.around();
        around.pause = 0;
        Service service(around);
        service.start();
        QTest::qWait(1600);
        QCOMPARE(place.lines(u"asked"_s), QStringList{u"updates arch"_s});
    }
    void otherProgramsChangePackages()
    {
        Place place;
        Service service(place.around());
        service.start();
        QTRY_COMPARE(place.lines(u"asked"_s).size(), 1);
        place.updates({u"a"_s}, {}, false);
        place.write(u"packages/new"_s, {});
        QTRY_COMPARE_WITH_TIMEOUT(place.lines(u"asked"_s).size(), 2, 9000);
        QTRY_COMPARE(QJsonDocument::fromJson(service.State().toUtf8())[u"count"_s].toInt(), 1);
        QVERIFY(m_bell.titles.isEmpty()); // nobody asked a server
    }
    void restartOnceForEachStart()
    {
        Place place;
        place.updates({}, {u"linux"_s}, false);
        {
            Service service(place.around());
            service.start();
            QTRY_COMPARE(m_bell.texts, QStringList{u"linux"_s});
        }
        Service second(place.around());
        second.start();
        QTRY_COMPARE(place.lines(u"asked"_s).size(), 2);
        QTest::qWait(200);
        QCOMPARE(m_bell.titles.size(), 1);
        place.write(u"boot"_s, "second\n");
        Service third(place.around());
        third.start();
        QTRY_COMPARE(m_bell.titles.size(), 2);
    }
    void whatWasUpdatedIsGone()
    {
        Place place;
        const auto ref = [](const char *name) { return QJsonObject{{u"installation"_s, u"user"_s}, {u"ref"_s, QString::fromLatin1(name)}, {u"app"_s, true}}; };
        place.write(u"news.json"_s, QJsonDocument(QJsonObject{{u"online"_s, true}, {u"at"_s, 5}, {u"flatpak"_s, QJsonObject{{u"updates"_s, QJsonArray{ref("app/a"), ref("app/b")}}}}}).toJson());
        Service service(place.around());
        service.Check(false);
        QTRY_COMPARE(QJsonDocument::fromJson(service.State().toUtf8())[u"count"_s].toInt(), 2);
        place.write(u"news.json"_s, "{}");
        QCOMPARE(service.Start(compact({QJsonObject{{u"kind"_s, u"flatpak"_s}, {u"digest"_s, Digest}, {u"words"_s, QJsonArray{u"update"_s, u"user"_s, u"app/a"_s}}, {u"title"_s, u"Update A"_s}}})), QString());
        QTRY_VERIFY(!QJsonDocument::fromJson(service.State().toUtf8())[u"job"_s][u"active"_s].toBool());
        QCOMPARE(QJsonDocument::fromJson(service.State().toUtf8())[u"count"_s].toInt(), 1);
        QTRY_VERIFY(m_bell.texts.contains(u"Update A"_s)); // nobody had the window open
    }
    void hostileWords()
    {
        Place place;
        Service service(place.around());
        QCOMPARE(service.Start(u"not json"_s), u"request"_s);
        QCOMPARE(service.Start(u"{}"_s), u"request"_s);
        QCOMPARE(service.Start(u"[1,null,[]]"_s), u"request"_s);
        QJsonArray steps = Place::steps({u"flatpak"_s});
        QJsonObject one = steps[0].toObject();
        one[u"title"_s] = u"<img src=x>&"_s;
        service.Start(compact({one}));
        QTRY_VERIFY(!m_bell.texts.isEmpty());
        QCOMPARE(m_bell.texts[0], u"&lt;img src=x&gt;&amp;"_s);
    }
    void overTheBus()
    {
        Place place;
        place.updates({u"a"_s});
        Service service(place.around());
        QVERIFY(service.claim());
        Service second(place.around());
        QVERIFY(!second.claim());
        QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral(APP_ID), u"/Store"_s, QStringLiteral(APP_ID), u"State"_s);
        const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::BlockWithGui, 5000);
        QVERIFY2(QJsonDocument::fromJson(reply.arguments().value(0).toString().toUtf8()).object().contains(u"options"_s), qPrintable(reply.errorMessage()));
    }
};

QTEST_GUILESS_MAIN(TestService)
#include "tst_service.moc"
