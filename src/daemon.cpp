// SPDX-License-Identifier: GPL-3.0-or-later
// The service that looks for updates, and that does what the window was told to do.
#include "service.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QLocale>
#include <QStandardPaths>
#include <QTranslator>
#include <unistd.h>

using namespace Qt::StringLiterals;

int main(int argc, char *argv[])
{
    if (geteuid() == 0) {
        fputs("waldrich-stored doesn't run as root.\n", stderr);
        return 1;
    }
    QCoreApplication app(argc, argv);
    app.setApplicationName(u"waldrich-stored"_s);
    app.setApplicationVersion(QStringLiteral(APP_VERSION));
    QTranslator plurals, translator;
    if (plurals.load(u":/i18n/waldrich-store_en.qm"_s)) // "1 app", "2 apps"
        app.installTranslator(&plurals);
    if (translator.load(QLocale(), u"waldrich-store"_s, u"_"_s, u":/i18n"_s))
        app.installTranslator(&translator);
    QCommandLineParser parser;
    parser.setApplicationDescription(u"Looks for updates, and installs what Waldrich Store was told to"_s);
    parser.addHelpOption();
    parser.addVersionOption();
    parser.process(app);

    Service::Around around;
    around.cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/waldrich-store"_s;
    around.watched << QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/flatpak/.changed"_s;
    Service service(around);
    if (!service.claim()) {
        qWarning("There is no session bus, or another program has the name " APP_ID);
        return 1;
    }
    service.start();
    return app.exec();
}
