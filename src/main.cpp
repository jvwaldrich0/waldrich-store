// SPDX-License-Identifier: GPL-3.0-or-later
#include "icons.h"
#include "store.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QTranslator>
#include <cstdio>
#include <unistd.h>

using namespace Qt::StringLiterals;

// There is one window. The service and a second start ask it to show itself.
class Door : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.jvwaldrich0.VitroStore.Window")

public:
    using QObject::QObject;

public Q_SLOTS:
    Q_SCRIPTABLE void Show(const QString &page) { Q_EMIT asked(page); } // updates, installed, job, "?words" to search, or nothing

Q_SIGNALS:
    void asked(const QString &page);
};

int main(int argc, char *argv[])
{
    if (geteuid() == 0) {
        fputs("Vitro Store doesn't run as root. What needs that is done by a small part of it, which asks for the password.\n", stderr);
        return 1;
    }
    QApplication app(argc, argv); // the file dialog of KDE is only for programs with widgets
    app.setOrganizationName(u"vitro-store"_s);
    app.setApplicationName(u"vitro-store"_s);
    app.setApplicationVersion(QStringLiteral(APP_VERSION));
    app.setDesktopFileName(QStringLiteral(APP_ID));
    app.setApplicationDisplayName(u"Vitro Store"_s);
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral(APP_ID), QIcon(u":/icon.svg"_s)));

    QTranslator plurals, translator;
    if (plurals.load(u":/i18n/vitro-store_en.qm"_s)) // "1 file", "2 files"
        app.installTranslator(&plurals);
    if (translator.load(QLocale(), u"vitro-store"_s, u"_"_s, u":/i18n"_s))
        app.installTranslator(&translator);

    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption updates(u"updates"_s, u"Show the updates"_s);
    parser.addOption(updates);
    parser.addPositionalArgument(u"words"_s, u"Search for an app"_s, u"[words]"_s);
    parser.process(app);
    const QString page = parser.isSet(updates) ? u"updates"_s : parser.positionalArguments().isEmpty() ? QString() : u'?' + parser.positionalArguments().join(u' ');

    Door door;
    const QString name = QStringLiteral(APP_ID) + u".Window"_s;
    auto bus = QDBusConnection::sessionBus();
    bus.registerObject(u"/Window"_s, &door, QDBusConnection::ExportScriptableContents);
    if (bus.isConnected() && !bus.registerService(name)) {
        bus.call(QDBusMessage::createMethodCall(name, u"/Window"_s, name, u"Show"_s) << page);
        return 0;
    }
    Store store;
    QQmlApplicationEngine engine;
    engine.addImageProvider(u"theme"_s, new Icons);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.setInitialProperties({{u"store"_s, QVariant::fromValue(&store)}});
    engine.loadFromModule("VitroStore", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    const auto come = [&](const QString &page) { QMetaObject::invokeMethod(engine.rootObjects().constFirst(), "come", QVariant(page)); };
    QObject::connect(&door, &Door::asked, &app, come);
    if (!page.isEmpty())
        come(page);
    return app.exec();
}

#include "main.moc"
