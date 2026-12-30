// SPDX-License-Identifier: GPL-3.0-or-later
// The worker with real Flatpaks: tiny ones, in a repository and an installation that only live during the test.
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestFlatpak : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir{u"/tmp/vfXXXXXX"_s};
    QProcessEnvironment m_env = QProcessEnvironment::systemEnvironment();

    QByteArray run(const QString &program, const QStringList &words, bool fine = true, int *code = nullptr)
    {
        QProcess p;
        p.setProcessEnvironment(m_env);
        p.start(program, words);
        if (!p.waitForFinished(60000) || (fine && p.exitCode() != 0))
            qWarning("%s %s: %s", qPrintable(program), qPrintable(words.join(u' ')), p.readAllStandardError().constData());
        if (code)
            *code = p.exitCode();
        return p.readAllStandardOutput();
    }
    QJsonObject worker(const QStringList &words) { return QJsonDocument::fromJson(run(QStringLiteral(WORKER), words)).object(); }
    QJsonObject state()
    {
        QFile file(m_dir.filePath(u"run/waldrich-store/state.json"_s));
        return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
    }
    static QString problems(const QJsonObject &o)
    {
        QStringList out;
        for (const QJsonValue &one : o[u"problems"_s].toArray())
            out << one[u"code"_s].toString();
        return out.join(u' ');
    }
    static QStringList changes(const QJsonObject &o)
    {
        QStringList out;
        for (const QJsonValue &one : o[u"changes"_s].toArray())
            out << one[u"action"_s].toString() + u' ' + one[u"name"_s].toString().section(u'/', 0, 1);
        out.sort();
        return out;
    }
    void put(const QString &name, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(m_dir.filePath(name)).path());
        QFile file(m_dir.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }
    void publish(const QString &id, const QByteArray &metadata, const QByteArray &content, bool runtime = false)
    {
        const QString folder = u"build/"_s + id;
        QDir(m_dir.filePath(folder)).removeRecursively();
        put(folder + u"/metadata"_s, metadata);
        put(folder + (runtime ? u"/usr/file"_s : u"/files/file"_s), content);
        QDir().mkpath(m_dir.filePath(folder + u"/files"_s));
        QDir().mkpath(m_dir.filePath(folder + u"/export"_s));
        QStringList words{u"build-export"_s, u"--disable-sandbox"_s};
        if (runtime)
            words << u"--runtime"_s;
        run(u"flatpak"_s, words << m_dir.filePath(u"repo"_s) << m_dir.filePath(folder) << u"stable"_s);
    }
    static QByteArray app(const QByteArray &context) { return "[Application]\nname=org.example.App\nruntime=org.example.Platform/" + arch() + "/stable\ncommand=true\n\n[Context]\n" + context; }
    static QByteArray arch() { return QSysInfo::currentCpuArchitecture().toLatin1(); }
    const QString App = u"app/org.example.App/"_s + QString::fromLatin1(arch()) + u"/stable"_s;

private Q_SLOTS:
    void initTestCase()
    {
        if (QStandardPaths::findExecutable(u"flatpak"_s).isEmpty())
            QSKIP("flatpak isn't installed");
        for (const char *one : {"run", "home", "system", "etc"})
            QDir().mkpath(m_dir.filePath(QString::fromLatin1(one)));
        QFile::setPermissions(m_dir.filePath(u"run"_s), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        for (const auto &[name, value] : {std::pair{"HOME", "home"}, {"XDG_DATA_HOME", "home/data"}, {"XDG_CACHE_HOME", "home/cache"}, {"XDG_CONFIG_HOME", "home/config"}, {"XDG_RUNTIME_DIR", "run"}, {"FLATPAK_USER_DIR", "user"}, {"FLATPAK_SYSTEM_DIR", "system"}, {"FLATPAK_SYSTEM_CACHE_DIR", "home/cache/flatpak"}, {"FLATPAK_CONFIG_DIR", "etc"}})
            m_env.insert(QString::fromLatin1(name), m_dir.filePath(QString::fromLatin1(value)));
        m_env.insert(u"DBUS_SYSTEM_BUS_ADDRESS"_s, u"unix:path=/nonexistent"_s); // the helper of the real installation, fwupd, polkit
        m_env.insert(u"LC_ALL"_s, u"C.UTF-8"_s);
        publish(u"org.example.Platform"_s, "[Runtime]\nname=org.example.Platform\n", "runtime", true);
        publish(u"org.example.App"_s, app("shared=network;\nfilesystems=home;!host;\n\n[Session Bus Policy]\norg.example.Bus=talk\norg.example.Quiet=none\n"), "one");
        run(u"flatpak"_s, {u"build-update-repo"_s, m_dir.filePath(u"repo"_s)});
        int code = 1;
        run(u"flatpak"_s, {u"remote-add"_s, u"--user"_s, u"--no-gpg-verify"_s, u"here"_s, m_dir.filePath(u"repo"_s)}, true, &code);
        if (code != 0)
            QSKIP("flatpak can't make an installation here");
    }

    void wrongWords()
    {
        QCOMPARE(problems(worker({u"flatpak-plan"_s})), u"request"_s);
        QCOMPARE(problems(worker({u"flatpak-plan"_s, u"install"_s, u"user"_s, u"here"_s})), u"request"_s);
        QCOMPARE(problems(worker({u"flatpak-plan"_s, u"override"_s, u"user"_s, u"here"_s, App})), u"request"_s);
        QCOMPARE(problems(worker({u"flatpak-plan"_s, u"install"_s, u"nowhere"_s, u"here"_s, App})), u"missing"_s);
        QCOMPARE(problems(worker({u"flatpak-plan"_s, u"install"_s, u"user"_s, u"other"_s, App})), u"missing"_s);
        QVERIFY(!problems(worker({u"flatpak-plan"_s, u"install"_s, u"user"_s, u"here"_s, u"--reinstall"_s})).isEmpty());
        QVERIFY(!problems(worker({u"flatpak-plan"_s, u"install"_s, u"user"_s, u"here"_s, u"/etc/passwd"_s})).isEmpty());
    }

    void about()
    {
        const QJsonObject o = worker({u"flatpak-about"_s, u"user"_s, u"here"_s, App});
        QVERIFY(o[u"known"_s].toBool());
        QVERIFY(o[u"size"_s].toDouble() > 0);
        QCOMPARE(o[u"permissions"_s].toVariant().toStringList(), (QStringList{u"filesystem:home"_s, u"session:org.example.Bus=talk"_s, u"shared:network"_s}));
    }

    void installUpdateRemove()
    {
        const QStringList install{u"install"_s, u"user"_s, u"here"_s, App};
        QJsonObject plan = worker(QStringList{u"flatpak-plan"_s} + install);
        QCOMPARE(problems(plan), QString());
        QCOMPARE(changes(plan), (QStringList{u"install app/org.example.App"_s, u"install runtime/org.example.Platform"_s}));
        QVERIFY(worker({u"flatpak-list"_s})[u"installed"_s].toArray().isEmpty()); // looking installs nothing
        QCOMPARE(worker({u"flatpak-list"_s})[u"remotes"_s][0][u"name"_s].toString(), u"here"_s);

        // not what was shown
        run(QStringLiteral(WORKER), QStringList{u"flatpak-run"_s, u"id"_s, QString(64, u'0')} + install);
        QCOMPARE(state()[u"result"_s].toString(), u"failed"_s);
        QCOMPARE(problems(state()[u"details"_s].toObject()), u"changed"_s);
        QVERIFY(worker({u"flatpak-list"_s})[u"installed"_s].toArray().isEmpty());

        run(QStringLiteral(WORKER), QStringList{u"flatpak-run"_s, u"id"_s, plan[u"digest"_s].toString()} + install);
        QCOMPARE(state()[u"result"_s].toString(), u"done"_s);
        QCOMPARE(state()[u"details"_s][u"changed"_s].toInt(), 2);
        QCOMPARE(worker({u"flatpak-list"_s})[u"installed"_s].toArray().size(), 2);

        // an update that wants more says so, and agreeing to the one without it isn't agreeing to this
        publish(u"org.example.App"_s, app("shared=network;\nfilesystems=home;\n"), "two");
        run(u"flatpak"_s, {u"build-update-repo"_s, m_dir.filePath(u"repo"_s)});
        const QStringList update{u"update"_s, u"user"_s, App};
        const QString calm = worker(QStringList{u"flatpak-plan"_s} + update)[u"digest"_s].toString();
        publish(u"org.example.App"_s, app("shared=network;\nfilesystems=home;host;\ndevices=all;\n"), "two");
        run(u"flatpak"_s, {u"build-update-repo"_s, m_dir.filePath(u"repo"_s)});
        const QJsonObject news = worker({u"updates"_s, u"online"_s})[u"flatpak"_s].toObject();
        QCOMPARE(news[u"updates"_s].toArray().size(), 1);
        QCOMPARE(news[u"updates"_s][0][u"id"_s].toString(), u"org.example.App"_s);
        plan = worker(QStringList{u"flatpak-plan"_s} + update);
        QCOMPARE(changes(plan), QStringList{u"update app/org.example.App"_s});
        QCOMPARE(plan[u"changes"_s][0][u"fresh"_s].toVariant().toStringList(), (QStringList{u"device:all"_s, u"filesystem:host"_s}));
        QVERIFY(plan[u"digest"_s].toString() != calm);
        run(QStringLiteral(WORKER), QStringList{u"flatpak-run"_s, u"id"_s, calm} + update);
        QCOMPARE(problems(state()[u"details"_s].toObject()), u"changed"_s);
        run(QStringLiteral(WORKER), QStringList{u"flatpak-run"_s, u"id"_s, plan[u"digest"_s].toString()} + update);
        QCOMPARE(state()[u"result"_s].toString(), u"done"_s);
        QVERIFY(worker({u"updates"_s, u"online"_s})[u"flatpak"_s][u"updates"_s].toArray().isEmpty());
        QCOMPARE(problems(worker(QStringList{u"flatpak-plan"_s} + update)), u"nothing"_s);

        // the runtime is needed, and goes with the last app that needs it
        QCOMPARE(problems(worker({u"flatpak-plan"_s, u"remove"_s, u"user"_s, u"runtime/org.example.Platform/"_s + QString::fromLatin1(arch()) + u"/stable"_s})), u"used"_s);
        const QStringList remove{u"remove"_s, u"user"_s, App};
        plan = worker(QStringList{u"flatpak-plan"_s} + remove);
        QCOMPARE(problems(plan), QString());
        QVERIFY(changes(plan).contains(u"remove app/org.example.App"_s));
        run(QStringLiteral(WORKER), QStringList{u"flatpak-run"_s, u"id"_s, plan[u"digest"_s].toString()} + remove);
        QCOMPARE(state()[u"result"_s].toString(), u"done"_s);
        for (const QJsonValue &one : worker({u"flatpak-list"_s})[u"installed"_s].toArray())
            QVERIFY(!one[u"app"_s].toBool());
    }

    void sourceIsGone()
    {
        const QStringList install{u"install"_s, u"user"_s, u"here"_s, App};
        const QJsonObject plan = worker(QStringList{u"flatpak-plan"_s} + install);
        QCOMPARE(problems(plan), QString());
        QVERIFY(QDir().rename(m_dir.filePath(u"repo"_s), m_dir.filePath(u"away"_s)));
        run(QStringLiteral(WORKER), QStringList{u"flatpak-run"_s, u"id"_s, plan[u"digest"_s].toString()} + install);
        QVERIFY(QDir().rename(m_dir.filePath(u"away"_s), m_dir.filePath(u"repo"_s)));
        QCOMPARE(state()[u"result"_s].toString(), u"failed"_s);
        QVERIFY(!problems(state()[u"details"_s].toObject()).isEmpty());
        for (const QJsonValue &one : worker({u"flatpak-list"_s})[u"installed"_s].toArray())
            QVERIFY(!one[u"app"_s].toBool());
    }
};

QTEST_GUILESS_MAIN(TestFlatpak)
#include "tst_flatpak.moc"
