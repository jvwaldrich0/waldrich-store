// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "arch.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

// A small Arch system in a temporary folder: a root, a repository with signed packages and a key made for this. Nothing of
// the computer is read or written, and nobody needs to be root.
class Little
{
public:
    struct Package {
        QByteArray name, version = "1-1", more = {}; // more: lines of .PKGINFO
        QMap<QByteArray, QByteArray> files = {};
        QByteArray install = {};
        QByteArray file() const { return name + '-' + version + "-any.pkg.tar.zst"; }
    };

    // Why the tests can't run here, or nothing
    static QByteArray missing()
    {
        for (const char *tool : {"bsdtar", "repo-add", "gpg", "gpgconf", "pacman-conf"})
            if (QStandardPaths::findExecutable(QString::fromLatin1(tool)).isEmpty())
                return QByteArray("there is no ") + tool;
        return {};
    }

    explicit Little(const QByteArray &options = {})
    {
        keys();
        for (const char *one : {"root/var/lib/pacman/local", "root/var/lib/pacman/sync", "root/etc", "root/cache", "server"})
            QDir().mkpath(at(one));
        write("pacman.conf", "[options]\nRootDir = " + path("root") + "/\nDBPath = " + path("root") + "/var/lib/pacman/\nCacheDir = " + path("root") + "/cache/\nLogFile = " + path("root") + "/log\nGPGDir = " + QFile::encodeName(keys() + QStringLiteral("/pub/")) + "\nHookDir = " + path("root") + "/hooks/\nArchitecture = x86_64\nSigLevel = Required DatabaseOptional\nHoldPkg = held\n" + options + "\n[test]\nServer = file://" + path("server") + "\n");
        if (!Arch::Conf::read(conf, path("pacman.conf").toStdString()))
            qFatal("pacman-conf didn't read the test's file");
    }

    // Made once: the library of pacman keeps the first keyring that a program uses. "gpg" is the packager, whom "pub" (the
    // keyring of the system) trusts, and "stranger" is somebody else
    static QString keys()
    {
        struct Keys {
            QTemporaryDir dir{QStringLiteral("/tmp/vkXXXXXX")}; // short: the sockets of gpg have to fit
            QString at(const char *name) const { return dir.path() + QLatin1Char('/') + QLatin1String(name); }
            const pid_t owner = getpid(); // the library of pacman leaves its children with exit(), which comes by here too
            Keys()
            {
                dir.setAutoRemove(false);
                for (const char *one : {"gpg", "pub", "stranger"}) {
                    QDir().mkpath(at(one));
                    chmod(QFile::encodeName(at(one)), 0700);
                    if (QFile old(at(one) + QStringLiteral("/pubring.gpg")); one[0] == 'p' && !old.open(QIODevice::WriteOnly)) // as pacman-key makes it
                        qFatal("no keyring");
                    if (one[0] != 'p')
                        run("gpg", {QStringLiteral("--homedir"), at(one), QStringLiteral("--batch"), QStringLiteral("--pinentry-mode"), QStringLiteral("loopback"), QStringLiteral("--passphrase"), QString(), QStringLiteral("--quick-gen-key"), QStringLiteral("Test packager <test@example.org>"), QStringLiteral("ed25519"), QStringLiteral("sign"), QStringLiteral("never")});
                }
                run("gpg", {QStringLiteral("--homedir"), at("gpg"), QStringLiteral("--batch"), QStringLiteral("--output"), at("key"), QStringLiteral("--export")});
                run("gpg", {QStringLiteral("--homedir"), at("pub"), QStringLiteral("--batch"), QStringLiteral("--import"), at("key")});
                for (const QByteArray &line : run("gpg", {QStringLiteral("--homedir"), at("gpg"), QStringLiteral("--batch"), QStringLiteral("--with-colons"), QStringLiteral("--list-keys")}).split('\n'))
                    if (QFile file(at("trust")); line.startsWith("fpr:") && file.open(QIODevice::WriteOnly))
                        file.write(line.split(':').value(9) + ":6:\n");
                run("gpg", {QStringLiteral("--homedir"), at("pub"), QStringLiteral("--batch"), QStringLiteral("--import-ownertrust"), at("trust")});
            }
            ~Keys()
            {
                if (getpid() != owner)
                    return;
                for (const char *one : {"gpg", "pub", "stranger"})
                    run("gpgconf", {QStringLiteral("--homedir"), at(one), QStringLiteral("--kill"), QStringLiteral("all")}, false);
                dir.remove();
            }
        };
        static const Keys all;
        return all.dir.path();
    }

    QString at(const char *name) const { return dir.path() + QLatin1Char('/') + QLatin1String(name); }
    QByteArray path(const char *name) const { return QFile::encodeName(at(name)); }
    std::string db() const { return conf.db; }
    void write(const char *name, const QByteArray &text)
    {
        QDir().mkpath(QFileInfo(at(name)).path());
        QFile file(at(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size())
            qFatal("can't write %s", name);
    }
    QByteArray read(const char *name) const
    {
        QFile file(at(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(none)");
    }
    bool there(const char *name) const { return QFile::exists(at(name)); }

    void make(const Package &one, bool sign = true, const char *by = "gpg")
    {
        const QTemporaryDir box(dir.path() + QStringLiteral("/pXXXXXX"));
        qint64 size = 0;
        QStringList names{QStringLiteral(".PKGINFO")};
        const auto put = [&](const QByteArray &name, const QByteArray &text) {
            const QString to = box.path() + QLatin1Char('/') + QString::fromUtf8(name);
            QDir().mkpath(QFileInfo(to).path());
            QFile file(to);
            if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size())
                qFatal("can't write a package");
        };
        for (const auto &[name, text] : one.files.asKeyValueRange()) {
            put(name, text);
            size += text.size();
            if (const QString top = QString::fromUtf8(name).section(QLatin1Char('/'), 0, 0); !names.contains(top))
                names << top;
        }
        if (!one.install.isEmpty()) {
            put(".INSTALL", one.install);
            names << QStringLiteral(".INSTALL");
        }
        put(".PKGINFO", "pkgname = " + one.name + "\npkgbase = " + one.name + "\npkgver = " + one.version + "\npkgdesc = The " + one.name + " package\nurl = https://example.org\nbuilddate = 1700000000\npackager = Test packager <test@example.org>\nsize = " + QByteArray::number(size) + "\narch = any\nlicense = MIT\n" + one.more + "\n");
        const QString to = at("server/") + QString::fromUtf8(one.file());
        run("bsdtar", QStringList{QStringLiteral("--uid=0"), QStringLiteral("--gid=0"), QStringLiteral("--zstd"), QStringLiteral("-cf"), to, QStringLiteral("-C"), box.path()} + names);
        QFile::remove(to + QStringLiteral(".sig"));
        if (sign)
            run("gpg", {QStringLiteral("--homedir"), keys() + QLatin1Char('/') + QLatin1String(by), QStringLiteral("--batch"), QStringLiteral("--detach-sign"), QStringLiteral("--no-armor"), to});
    }
    // The repository has these now, and only these
    void publish(const QList<Package> &all, bool sign = true)
    {
        QStringList files{QStringLiteral("--nocolor"), at("server/test.db.tar.zst")};
        for (const char *old : {"server/test.db.tar.zst", "server/test.files.tar.zst", "server/test.db", "server/test.files"})
            QFile::remove(at(old));
        for (const Package &one : all) {
            if (!there(("server/" + one.file()).constData()))
                make(one, sign);
            files << at("server/") + QString::fromUtf8(one.file());
        }
        run("repo-add", files);
        // each publication is newer than the one before, also within a second
        timespec times[2] = {{++m_time, 0}, {m_time, 0}};
        utimensat(AT_FDCWD, path("server/test.db.tar.zst"), times, 0);
    }
    void sync() // as pacman -Sy, only for the start of a test
    {
        Arch::Session session(conf, db());
        QVERIFY(session.refresh());
    }
    // Everything that a transaction may change
    QByteArray state() const { return run("bash", {QStringLiteral("-c"), QStringLiteral("cd \"$1\" && find . -path ./cache -prune -o -path ./log -prune -o -printf '%p %s %l\\n' | sort"), QStringLiteral("x"), at("root")}); }

    static QByteArray run(const char *program, const QStringList &arguments, bool must = true)
    {
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
        environment.insert(QStringLiteral("GPG_AGENT_INFO"), {});
        process.setProcessEnvironment(environment);
        process.start(QString::fromLatin1(program), arguments);
        if ((!process.waitForFinished(60000) || process.exitCode() != 0) && must)
            qFatal("%s failed: %s", program, process.readAllStandardError().constData());
        return process.readAllStandardOutput();
    }
    static QByteArray run(const char *program, std::initializer_list<QString> arguments, bool must = true) { return run(program, QStringList(arguments), must); }

    QTemporaryDir dir;
    Arch::Conf conf;

private:
    time_t m_time = 1700000000;
};
