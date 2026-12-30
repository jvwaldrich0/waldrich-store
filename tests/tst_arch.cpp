#include <csignal>
#include <unistd.h>
#include <sys/resource.h>
// SPDX-License-Identifier: GPL-3.0-or-later
// Arch packages: real packages, signatures and transactions of libalpm, in a small system of their own.
#include "json.h"
#include "repo.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtConcurrentRun>
#include <clocale>

using namespace Arch;
using Request = Arch::Request;

namespace
{
Request words(const char *text)
{
    Request out;
    std::vector<std::string> all;
    for (const QByteArray &one : QByteArray(text).split(' '))
        all.push_back(one.toStdString());
    if (!Request::parse(all, out))
        qFatal("not a request: %s", text);
    return out;
}
// "install a 1-1, remove b 1-1", in the order of the names
QByteArray told(const Plan &plan)
{
    QList<QByteArray> out;
    for (const Change &one : plan.changes)
        out << QByteArray::fromStdString(one.action + ' ' + one.name + ' ' + one.version);
    std::sort(out.begin(), out.end());
    return out.join(", ");
}
QByteArray codes(const std::vector<Problem> &all)
{
    QList<QByteArray> out;
    for (const Problem &one : all) {
        out << QByteArray::fromStdString(one.code);
        if (one.code == "other")
            for (const std::string &item : one.items)
                qInfo("%s", item.c_str());
    }
    return out.join(' ');
}
const Change *find(const Plan &plan, const char *name)
{
    for (const Change &one : plan.changes)
        if (one.name == name)
            return &one;
    qFatal("%s isn't in the plan", name);
}
// What the engine does, without the lock and the places that belong to root
Outcome apply(Little &repo, const char *text)
{
    Session session(repo.conf, repo.conf.db, true);
    const Plan plan = session.plan(words(text));
    if (!plan.problems.empty())
        return {"failed", plan.problems};
    return session.commit();
}
}

class TestArch : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        if (const QByteArray why = Little::missing(); !why.isEmpty())
            QSKIP(why.constData());
        setlocale(LC_MESSAGES, "C"); // as in the engine
    }

    void names()
    {
        for (const char *good : {"a", "gtk4", "libstdc++", "python-a.b_c", "lib32-x@2", "0ad"})
            QVERIFY(isName(good));
        for (const char *bad : {"", "-Rdd", "--root", ".x", "a b", "a/b", "../x", "/etc", "a;b", "a\nb", "a:b", "https://x", "a=1", "ä", "a>1"})
            QVERIFY2(!isName(bad), bad);
        QVERIFY(!isName(std::string(256, 'a')));
    }

    void requests()
    {
        Request out;
        QVERIFY(Request::parse({"install", "a", "pick:b", "also:c"}, out));
        QCOMPARE(out.words(), (std::vector<std::string>{"install", "a", "pick:b", "also:c"}));
        QVERIFY(Request::parse({"upgrade"}, out));
        for (const std::vector<std::string> &bad : {std::vector<std::string>{}, {"install"}, {"remove"}, {"sync", "a"}, {"install", "--overwrite=*"}, {"install", "/tmp/a.pkg.tar.zst"}, {"install", "http://x/a.pkg.tar.zst"}, {"install", "pick:-a"}, {"remove", "a", "also:b"}, {"install", "pick:pick:a"}, {"Install", "a"}, {"install", ""}})
            QVERIFY(!Request::parse(bad, out));
    }

    void json()
    {
        const std::string text = Json::object({{"a", Json::text("\"\\\n\x01 ção 🎉 \xff\xc0\xaf\xed\xa0\x80 \xe2\x82")}, {"b", Json::array({"1", Json::yes(true)})}});
        QJsonParseError error;
        const QJsonObject read = QJsonDocument::fromJson(QByteArray::fromStdString(text), &error).object();
        QCOMPARE(error.error, QJsonParseError::NoError);
        QCOMPARE(read[QStringLiteral("a")].toString(), QString::fromUtf8("\"\\\n\x01 ção 🎉 ?????? ??"));
        QCOMPARE(read[QStringLiteral("b")].toArray().size(), 2);
    }

    void configuration()
    {
        Little repo("IgnorePkg = one two*\nNoUpgrade = etc/x\nParallelDownloads = 7\n[other]\nSigLevel = Never\nUsage = Search\nServer = http://a/$repo\nServer = http://b/$arch");
        QCOMPARE(repo.conf.repos.size(), 2u);
        QCOMPARE(repo.conf.repos[0].name, std::string("other"));
        QCOMPARE(repo.conf.repos[0].servers, (std::vector<std::string>{"http://a/other", "http://b/x86_64"}));
        QCOMPARE(repo.conf.repos[0].usage, int(ALPM_DB_USAGE_SEARCH));
        QVERIFY(!(repo.conf.repos[0].signatures & ALPM_SIG_PACKAGE));
        QCOMPARE(repo.conf.repos[1].signatures, int(ALPM_SIG_USE_DEFAULT));
        QVERIFY((repo.conf.signatures & ALPM_SIG_PACKAGE) && !(repo.conf.signatures & (ALPM_SIG_PACKAGE_OPTIONAL | ALPM_SIG_PACKAGE_MARGINAL_OK | ALPM_SIG_PACKAGE_UNKNOWN_OK)));
        QVERIFY((repo.conf.signatures & ALPM_SIG_DATABASE) && (repo.conf.signatures & ALPM_SIG_DATABASE_OPTIONAL));
        QCOMPARE(repo.conf.ignore, (std::vector<std::string>{"one", "two*"}));
        QCOMPARE(repo.conf.parallel, 7);
        QCOMPARE(repo.conf.hold, std::vector<std::string>{"held"});
        Conf none;
        QVERIFY(!Conf::read(none, "/nonexistent"));
    }

    void installs()
    {
        Little repo;
        repo.publish({{"app", "2-1", "depend = lib\ndepend = engine\noptdepend = nice: looks better\noptdepend = gone: isn't there", {{"opt/app", "hello"}}}, {"lib", "1-1", "", {{"opt/lib", "lib"}}}, {"fast", "1-1", "provides = engine", {{"opt/engine", "fast"}}}, {"slow", "1-1", "provides = engine", {{"opt/engine", "slow"}}}, {"nice"}});
        repo.sync();
        const QByteArray before = repo.state();
        Session session(repo.conf, repo.db());
        Plan plan = session.plan(words("install app"));
        QCOMPARE(codes(plan.problems), "");
        QCOMPARE(told(plan), "install app 2-1, install fast 1-1, install lib 1-1");
        QCOMPARE(find(plan, "app")->why, std::string("asked"));
        QCOMPARE(find(plan, "lib")->why, std::string("dependency"));
        QCOMPARE(find(plan, "lib")->by, std::string("app"));
        QCOMPARE(find(plan, "app")->disk, 5);
        QVERIFY(plan.download > 0 && plan.room > 0);
        QCOMPARE(plan.choices.size(), 1u);
        QCOMPARE(plan.choices[0].chosen, std::string("fast"));
        QCOMPARE(plan.choices[0].options.size(), 2u);
        QCOMPARE(plan.optionals.size(), 1u);
        QCOMPARE(plan.optionals[0].name, std::string("nice"));
        QCOMPARE(plan.optionals[0].text, std::string("looks better"));
        QCOMPARE(repo.state(), before); // looking changes nothing
        QVERIFY(copy(repo.conf, repo.path("beside").toStdString(), true));
        Session work(repo.conf, repo.path("beside").toStdString(), true);

        const Plan other = session.plan(words("install app pick:slow also:nice"));
        QCOMPARE(told(other), "install app 2-1, install lib 1-1, install nice 1-1, install slow 1-1");
        QVERIFY(other.digest != plan.digest && other.digest.size() == 64);
        QCOMPARE(session.plan(words("install app")).digest, plan.digest); // the same list, the same digest

        const Plan again = work.plan(words("install app pick:slow also:nice"));
        std::vector<Problem> problems;
        QVERIFY(work.download(problems));
        QCOMPARE(repo.state(), before); // downloading too
        QCOMPARE(work.plan(words("install app pick:slow also:nice")).digest, again.digest);
        const Outcome done = work.commit();
        QCOMPARE(done.result, std::string("done"));
        QCOMPARE(done.changed, 4);
        QCOMPARE(repo.read("root/opt/engine"), "slow");
        Session after(repo.conf, repo.db());
        const auto reason = [&](const char *name) { return alpm_pkg_get_reason(alpm_db_get_pkg(alpm_get_localdb(after.handle()), name)); };
        QCOMPARE(reason("app"), ALPM_PKG_REASON_EXPLICIT);
        QCOMPARE(reason("lib"), ALPM_PKG_REASON_DEPEND);
        QCOMPARE(reason("nice"), ALPM_PKG_REASON_DEPEND);
        QCOMPARE(codes(after.plan(words("install app")).problems), "nothing");
        QCOMPARE(told(after.plan(words("remove app"))), "remove app 2-1, remove lib 1-1, remove slow 1-1");
    }

    void listChangesWithThePackages() // same names and versions, other contents
    {
        Little repo;
        repo.publish({{"app", "1-1", "", {{"opt/app", "good"}}}});
        repo.sync();
        const std::string first = Session(repo.conf, repo.db()).plan(words("install app")).digest;
        QFile::remove(repo.at("server/app-1-1-any.pkg.tar.zst"));
        repo.publish({{"app", "1-1", "", {{"opt/app", "other"}}}});
        repo.sync();
        QVERIFY(Session(repo.conf, repo.db()).plan(words("install app")).digest != first);
    }

    void neverAPart() // new databases and old packages: everything first, or nothing
    {
        Little repo;
        repo.publish({{"lib", "1-1"}, {"app"}});
        repo.sync();
        QCOMPARE(apply(repo, "install lib").result, std::string("done"));
        repo.publish({{"lib", "2-1"}, {"app"}});
        repo.sync();
        Session session(repo.conf, repo.db());
        const Plan plan = session.plan(words("install app"));
        QCOMPARE(codes(plan.problems), "partial");
        QCOMPARE(plan.problems[0].items, std::vector<std::string>{"lib"});
        QVERIFY(plan.changes.empty() && plan.digest.empty());
        QCOMPARE(told(session.plan(words("upgrade app"))), "install app 1-1, update lib 2-1");
        QCOMPARE(told(session.plan(words("remove lib"))), "remove lib 1-1"); // removing needs no databases
        // unless the person holds it back in pacman.conf
        repo.conf.ignore = {"lib"};
        Session held(repo.conf, repo.db());
        QCOMPARE(told(held.plan(words("install app"))), "install app 1-1");
        QCOMPARE(held.held().size(), 1u);
        QCOMPARE(held.held()[0].version, std::string("2-1"));
        QVERIFY(held.updates().empty());
    }

    void whatIsIgnoredStaysOut()
    {
        Little repo("IgnorePkg = lib");
        repo.publish({{"app", "1-1", "depend = lib"}, {"lib"}});
        repo.sync();
        const Plan plan = Session(repo.conf, repo.db()).plan(words("install app"));
        QCOMPARE(codes(plan.problems), "ignored"); // it isn't brought in silently
    }

    void halfwayIsSaid()
    {
        Little repo;
        repo.publish({{"a", "1-1", "", {{"opt/a", "1"}}}, {"b", "1-1", "depend = a"}});
        repo.sync();
        QFile blocked(QString::fromStdString(repo.db()) + QStringLiteral("/local/b-1-1")); // where pacman wants to write what it knows about b
        QVERIFY(blocked.open(QFile::WriteOnly));
        const Outcome out = apply(repo, "install b");
        QCOMPARE(out.result, std::string("broken"));
        QCOMPARE(out.planned, 2);
        QVERIFY(QFile::exists(repo.at("root/opt/a")));
    }

    void aFileThatWasntWritten() // libalpm only warns, and goes on
    {
        Little repo;
        repo.publish({{"a", "1-1", "", {{"opt/a", QByteArray(900000, 'x')}}}});
        repo.sync();
        rlimit before;
        getrlimit(RLIMIT_FSIZE, &before);
        const rlimit little{500000, before.rlim_max};
        signal(SIGXFSZ, SIG_IGN);
        setrlimit(RLIMIT_FSIZE, &little);
        const Outcome out = apply(repo, "install a");
        setrlimit(RLIMIT_FSIZE, &before);
        QCOMPARE(out.result, std::string("errors"));
        QVERIFY(!out.errors.empty() && out.errors[0].find("opt/a") != std::string::npos);
    }

    void looksOnACopy()
    {
        Little repo;
        repo.publish({{"app"}, {"old", "1-1", "", {{"opt/x", "1"}}}, {"rival"}});
        repo.sync();
        QCOMPARE(apply(repo, "install app old rival").result, std::string("done"));
        repo.make({"own"});
        repo.publish({{"app", "2-1", "conflict = rival"}, {"new", "1-1", "replaces = old\nconflict = old", {{"opt/x", "2"}}}, {"rival"}});
        const QByteArray before = repo.state(), stamp = QByteArray::number(QFileInfo(repo.at("root/var/lib/pacman/sync/test.db")).lastModified().toMSecsSinceEpoch());
        const std::string folder = repo.path("copy").toStdString();
        QVERIFY(copy(repo.conf, folder));
        Session session(repo.conf, folder);
        QVERIFY(session.refresh());
        QCOMPARE(session.updates().size(), 1u);
        const Plan plan = session.plan(words("upgrade"));
        QCOMPARE(told(plan), "install new 1-1, remove old 1-1, remove rival 1-1, update app 2-1");
        QCOMPARE(find(plan, "old")->why, std::string("replaced"));
        QCOMPARE(find(plan, "old")->by, std::string("new"));
        QCOMPARE(find(plan, "new")->why, std::string("replaced"));
        QCOMPARE(find(plan, "rival")->why, std::string("conflict"));
        QCOMPARE(find(plan, "rival")->by, std::string("app"));
        QCOMPARE(find(plan, "app")->old, std::string("1-1"));
        QCOMPARE(repo.state(), before);
        QCOMPARE(QByteArray::number(QFileInfo(repo.at("root/var/lib/pacman/sync/test.db")).lastModified().toMSecsSinceEpoch()), stamp);
        QCOMPARE(session.foreign(), std::vector<std::string>{"old"});
        // a copy that is older than the real one is renewed
        repo.sync();
        QVERIFY(copy(repo.conf, folder));
        QCOMPARE(QFileInfo(repo.at("copy/sync/test.db")).lastModified(), QFileInfo(repo.at("root/var/lib/pacman/sync/test.db")).lastModified());
    }

    void removes()
    {
        Little repo;
        repo.publish({{"app", "1-1", "depend = lib"}, {"lib"}, {"other", "1-1", "depend = lib"}, {"held"}, {"systemd"}, {"base", "1-1", "depend = systemd"}});
        repo.sync();
        QCOMPARE(apply(repo, "install app other held base").result, std::string("done"));
        Session session(repo.conf, repo.db());
        Plan plan = session.plan(words("remove lib"));
        QCOMPARE(codes(plan.problems), "needed");
        QCOMPARE(plan.problems[0].items, (std::vector<std::string>{"app|lib|lib", "other|lib|lib"}));
        QCOMPARE(told(session.plan(words("remove app"))), "remove app 1-1"); // other needs lib
        plan = session.plan(words("remove app other"));
        QCOMPARE(told(plan), "remove app 1-1, remove lib 1-1, remove other 1-1");
        QCOMPARE(find(plan, "lib")->why, std::string("unneeded"));
        QCOMPARE(codes(session.plan(words("remove held")).problems), "protected"); // HoldPkg
        QCOMPARE(codes(session.plan(words("remove base")).problems), "protected protected"); // and what goes with it
        QCOMPARE(codes(session.plan(words("remove nothere")).problems), "missing");
        QCOMPARE(codes(session.plan(words("remove app nothere")).problems), "missing");
    }

    void aKernelStays()
    {
        Little repo;
        repo.publish({{"linux", "1-1", "", {{"usr/lib/modules/1/vmlinuz", "k"}}}, {"linux-lts", "1-1", "", {{"usr/lib/modules/2/vmlinuz", "k"}}}, {"thief", "1-1", "conflict = linux\nconflict = linux-lts"}});
        repo.sync();
        QCOMPARE(apply(repo, "install linux linux-lts").result, std::string("done"));
        const Plan plan = Session(repo.conf, repo.db()).plan(words("remove linux"));
        QCOMPARE(codes(plan.problems), "");
        QVERIFY(plan.changes[0].vital);
        QCOMPARE(codes(Session(repo.conf, repo.db()).plan(words("remove linux linux-lts")).problems), "kernel");
        QCOMPARE(codes(Session(repo.conf, repo.db()).plan(words("install thief")).problems), "kernel");
        QCOMPARE(apply(repo, "remove linux").result, std::string("done"));
        QCOMPARE(codes(Session(repo.conf, repo.db()).plan(words("remove linux-lts")).problems), "kernel");
        repo.publish({{"linux-lts", "2-1", "", {{"usr/lib/modules/3/vmlinuz", "k"}}}});
        repo.sync();
        const Plan next = Session(repo.conf, repo.db()).plan(words("upgrade"));
        QVERIFY(next.changes[0].restart);
    }

    void signatures_data()
    {
        QTest::addColumn<QByteArray>("how");
        QTest::addColumn<QByteArray>("code");
        QTest::newRow("no signature") << QByteArray("none") << QByteArray("signature");
        QTest::newRow("a key nobody knows") << QByteArray("stranger") << QByteArray("key");
        QTest::newRow("the signature of another package") << QByteArray("other") << QByteArray("signature");
        QTest::newRow("changed on the way") << QByteArray("changed") << QByteArray("corrupt");
        QTest::newRow("replaced, with its checksum in the database") << QByteArray("evil") << QByteArray("signature");
    }
    void signatures()
    {
        QFETCH(QByteArray, how);
        QFETCH(QByteArray, code);
        Little repo;
        const Little::Package good{"app", "1-1", "", {{"opt/app", "good"}}}, bad{"app", "1-1", "", {{"opt/app", "evil"}}};
        const char *file = "server/app-1-1-any.pkg.tar.zst", *sign = "server/app-1-1-any.pkg.tar.zst.sig";
        repo.make(good, how != "none", how == "stranger" ? "stranger" : "gpg");
        if (how == "evil") {
            const QByteArray signature = repo.read(sign);
            repo.make(bad, false);
            repo.write(sign, signature);
        }
        repo.publish({good});
        if (how == "other") {
            repo.make({"else"});
            repo.write(sign, repo.read("server/else-1-1-any.pkg.tar.zst.sig"));
        } else if (how == "changed") {
            QByteArray bytes = repo.read(file);
            bytes[bytes.size() / 2] = char(bytes[bytes.size() / 2] ^ 1);
            repo.write(file, bytes);
        }
        repo.sync();
        const QByteArray before = repo.state();
        QVERIFY(copy(repo.conf, repo.path("beside").toStdString(), true));
        Session session(repo.conf, repo.path("beside").toStdString(), true);
        QCOMPARE(codes(session.plan(words("install app")).problems), "");
        std::vector<Problem> problems;
        QVERIFY(!session.download(problems));
        QCOMPARE(codes(problems), code);
        QCOMPARE(repo.state(), before);
        // and the whole transaction says the same, if somebody left the step out
        const Outcome out = apply(repo, "install app");
        QCOMPARE(out.result, std::string("failed"));
        QCOMPARE(out.changed, 0);
        QCOMPARE(repo.state(), before);
    }

    // The library turns links on the way to its files into folders: with a link as its database, what it installs with a script
    // in it would be known nowhere. And the databases of an upgrade come and go under the lock
    void placesAndLock()
    {
        Little repo;
        repo.publish({{"app", "1-1", "", {{"opt/app", "x"}}, "post_install() { true; }\n"}});
        repo.sync();
        QVERIFY(apply(repo, "install app").changed == 1);
        QVERIFY(repo.there("root/var/lib/pacman/local/app-1-1/install"));

        const QByteArray before = repo.state();
        QStringList heard;
        const auto lock = [&] { return repo.there("root/var/lib/pacman/db.lck") ? QStringLiteral(" locked") : QStringLiteral(" open"); };
        for (const bool fine : {true, false}) {
            Session session(repo.conf, repo.conf.db, true);
            session.locked = [&] {
                heard << QStringLiteral("in") + lock();
                return fine;
            };
            session.undo = [&] { heard << QStringLiteral("out") + lock(); };
            QCOMPARE(codes(session.plan(words("remove app")).problems), fine ? "" : "other");
            session.drop();
        }
        QCOMPARE(heard.join(u','), QStringLiteral("in locked,out locked,in locked,out locked"));
        QCOMPARE(lock(), QStringLiteral(" open"));
        QCOMPARE(repo.state(), before);
    }

    void networkHalfway()
    {
        Little repo;
        repo.publish({{"app", "1-1", "", {{"opt/app", QByteArray(200000, 'x')}}}});
        repo.sync();
        QFile::remove(repo.at("server/app-1-1-any.pkg.tar.zst"));
        const QByteArray before = repo.state();
        std::vector<Problem> problems;
        const std::string folder = repo.path("beside").toStdString();
        QVERIFY(copy(repo.conf, folder, true));
        {
            Session session(repo.conf, folder, true);
            QCOMPARE(codes(session.plan(words("install app")).problems), "");
            QVERIFY(!session.download(problems));
            QCOMPARE(codes(problems), "network");
        }
        // the connection ends in the middle of the file
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 100000\r\n\r\n" + QByteArray(5000, 'x'));
                socket->flush();
                socket->disconnectFromHost();
            });
        });
        repo.conf.repos[0].servers = {"http://127.0.0.1:" + std::to_string(server.serverPort())};
        problems.clear();
        bool fine = true;
        auto work = QtConcurrent::run([&] {
            Session session(repo.conf, folder, true);
            session.plan(words("install app"));
            fine = session.download(problems);
        });
        QTRY_VERIFY_WITH_TIMEOUT(work.isFinished(), 30000);
        QVERIFY(!fine);
        QCOMPARE(codes(problems), "network");
        QCOMPARE(repo.state(), before);
        // and the databases, when there is no server at all
        server.close();
        QVERIFY(copy(repo.conf, repo.path("copy").toStdString()));
        Session session(repo.conf, repo.path("copy").toStdString());
        QVERIFY(!session.refresh());
        QCOMPARE(codes(session.problems()), "network");
        QCOMPARE(repo.state(), before);
    }

    void filesInTheWay()
    {
        Little repo;
        repo.publish({{"app", "1-1", "", {{"opt/app", "new"}}}, {"twin", "1-1", "", {{"opt/app", "twin"}}}});
        repo.sync();
        repo.write("root/opt/app", "mine");
        const QByteArray before = repo.state();
        Outcome out = apply(repo, "install app");
        QCOMPARE(out.result, std::string("failed"));
        QCOMPARE(codes(out.problems), "files");
        QVERIFY(out.problems[0].items[0].starts_with("app|"));
        QCOMPARE(repo.state(), before);
        QCOMPARE(repo.read("root/opt/app"), "mine");
        out = apply(repo, "install app twin");
        QCOMPARE(codes(out.problems), "files");
        QCOMPARE(repo.state(), before);
    }

    void dependencies()
    {
        Little repo;
        repo.publish({{"app", "1-1", "depend = ghost>=3"}, {"a", "1-1", "conflict = b"}, {"b"}, {"old", "1-1", "depend = lib=1"}, {"lib", "1-1"}});
        repo.sync();
        Session session(repo.conf, repo.db());
        Plan plan = session.plan(words("install app"));
        QCOMPARE(codes(plan.problems), "depends"); // pacman offers to go on without it. This doesn't
        QCOMPARE(plan.problems[0].items, (std::vector<std::string>{"app|ghost>=3|"}));
        QCOMPARE(codes(session.plan(words("install a b")).problems), "conflict");
        QCOMPARE(codes(session.plan(words("install nothere")).problems), "missing");
        QCOMPARE(apply(repo, "install old").result, std::string("done"));
        repo.publish({{"old", "1-1", "depend = lib=1"}, {"lib", "2-1"}});
        repo.sync();
        QCOMPARE(codes(Session(repo.conf, repo.db()).plan(words("upgrade")).problems), "depends");
    }

    void leavesYourFiles()
    {
        Little repo;
        repo.publish({{"app", "1-1", "backup = etc/app.conf", {{"etc/app.conf", "default"}}}});
        repo.sync();
        QCOMPARE(apply(repo, "install app").result, std::string("done"));
        QVERIFY(leftovers(repo.conf).empty());
        repo.write("root/etc/app.conf", "mine");
        repo.publish({{"app", "2-1", "backup = etc/app.conf", {{"etc/app.conf", "default 2"}}}});
        repo.sync();
        const Outcome out = apply(repo, "upgrade");
        QCOMPARE(out.result, std::string("done"));
        QCOMPARE(out.newer.size(), 1u);
        QVERIFY(out.newer[0].ends_with("etc/app.conf.pacnew"));
        QCOMPARE(repo.read("root/etc/app.conf"), "mine");
        QCOMPARE(leftovers(repo.conf).size(), 1u);
    }

    void locked()
    {
        Little repo;
        QVERIFY(!lock(repo.conf).there);
        repo.write("root/var/lib/pacman/db.lck", "");
        repo.write("proc/12/comm", "bash\n");
        Lock now = lock(repo.conf, repo.path("proc").toStdString());
        QVERIFY(now.there && !now.held && now.since > 0);
        repo.write("proc/13/comm", "pacman\n");
        now = lock(repo.conf, repo.path("proc").toStdString());
        QVERIFY(now.held);
        QCOMPARE(now.by, std::string("pacman"));
        // the engine, as the kernel cuts its name to 15 characters, is known by its command line
        Little other;
        other.write("root/var/lib/pacman/db.lck", "");
        other.write("proc/14/comm", "waldrich-store-\n");
        other.write("proc/14/cmdline", QByteArray("/usr/lib/waldrich-store-engine\0--x\0", 34));
        now = lock(other.conf, other.path("proc").toStdString());
        QVERIFY(now.held);
        QCOMPARE(now.by, std::string("waldrich-store-engine"));
        // and the worker, with the same comm, is not the engine
        Little worker;
        worker.write("root/var/lib/pacman/db.lck", "");
        worker.write("proc/15/comm", "waldrich-store-\n");
        worker.write("proc/15/cmdline", QByteArray("waldrich-store-worker\0", 22));
        QVERIFY(!lock(worker.conf, worker.path("proc").toStdString()).held);
        // nor are we ourselves
        worker.write(QStringLiteral("proc/%1/comm").arg(getpid()).toStdString().c_str(), "pacman\n");
        QVERIFY(!lock(worker.conf, worker.path("proc").toStdString()).held);
        QVERIFY(repo.there("root/var/lib/pacman/db.lck"));
    }

    void restarts()
    {
        for (const char *yes : {"linux", "linux-lts", "nvidia-open-dkms", "systemd", "glibc", "amd-ucode", "mesa"})
            QVERIFY2(needsRestart(yes), yes);
        for (const char *no : {"linux-headers", "linux-docs", "linux-api-headers", "firefox", "systemd-ui", "kate", "mesa-utils"})
            QVERIFY2(!needsRestart(no), no);
    }

    void report()
    {
        const QTemporaryDir dir;
        const std::string folder = dir.path().toStdString() + "/state";
        umask(077);
        Report report(folder, "abc", "arch");
        umask(022);
        const auto state = [&] {
            QFile file(QString::fromStdString(folder + "/state.json"));
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        QCOMPARE(state()[QStringLiteral("stage")].toString(), QStringLiteral("preparing"));
        QCOMPARE(QFileInfo(QString::fromStdString(folder + "/state.json")).permissions() & QFileDevice::ReadOther, QFileDevice::ReadOther);
        report.stage("changing", false);
        QCOMPARE(state()[QStringLiteral("stoppable")].toBool(true), false);
        report.log("a line");
        report.end("done", "{\"changed\":3}");
        QCOMPARE(state()[QStringLiteral("details")].toObject()[QStringLiteral("changed")].toInt(), 3);
        QVERIFY(state()[QStringLiteral("ended")].toInteger() > 0);
        QFile log(QString::fromStdString(folder + "/log"));
        QVERIFY(log.open(QIODevice::ReadOnly));
        QCOMPARE(log.readAll(), "a line\n");
    }
};

QTEST_GUILESS_MAIN(TestArch)
#include "tst_arch.moc"
