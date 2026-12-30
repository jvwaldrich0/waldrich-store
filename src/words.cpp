// SPDX-License-Identifier: GPL-3.0-or-later
#include "words.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>

using namespace Qt::StringLiterals;

namespace
{
struct Tr {
    Q_DECLARE_TR_FUNCTIONS(Words)
};
QStringList parts(const QStringList &items, int at) // "package|file|other"
{
    QStringList out;
    for (const QString &item : items)
        if (const QString one = item.section(u'|', at, at); !one.isEmpty() && !out.contains(one))
            out << one;
    return out;
}
}

QString Words::plain(QString text, int most)
{
    text.truncate(most * 2);
    QString out;
    for (const QChar c : std::as_const(text)) {
        const auto u = c.unicode();
        const bool turns = (u >= 0x202a && u <= 0x202e) || (u >= 0x2066 && u <= 0x2069) || u == 0x200e || u == 0x200f || u == 0x061c;
        if (!turns)
            out += c.isSpace() || c.category() == QChar::Other_Control ? u' ' : c;
    }
    out = out.simplified();
    return out.size() > most ? out.left(most - 1) + u'…' : out;
}

QString Words::few(const QStringList &items, int most)
{
    QStringList out;
    for (const QString &one : items.mid(0, items.size() > most + 1 ? most : items.size()))
        out << plain(one, 160);
    const int left = int(items.size() - out.size());
    return left > 0 ? Tr::tr("%1 and %n more", "", left).arg(out.join(u", "_s)) : out.join(u", "_s);
}

Words::Said Words::problem(const QString &code, const QStringList &items)
{
    const QString all = few(items);
    const int n = int(items.size());
    if (code == u"missing")
        return {Tr::tr("It isn't in any source"), Tr::tr("No source has %1 any more. Look for updates, so that the list of apps is read again.").arg(all)};
    if (code == u"partial")
        return {Tr::tr("The system has to be updated first"), Tr::tr("%n package(s) wait for an update: %1. Arch Linux only works when everything is updated together, so nothing new is installed next to old packages.", "", n).arg(all)};
    if (code == u"needed")
        return {Tr::tr("Something else needs it"), Tr::tr("%1 needs what would be removed. Remove that first, or leave both.").arg(few(parts(items, 0)))};
    if (code == u"used")
        return {Tr::tr("An app needs it"), Tr::tr("It can go when these are gone: %1").arg(all)};
    if (code == u"depends")
        return {Tr::tr("Something that it needs is missing"), Tr::tr("%1 needs %2, and no source has it. This often is over in some hours, when the mirror has all of the new packages.").arg(few(parts(items, 0)), few(parts(items, 1)))};
    if (code == u"conflict")
        return {Tr::tr("These can't be installed together"), Tr::tr("%1 and %2 exclude each other, and it isn't clear which one should go.").arg(few(parts(items, 0)), few(parts(items, 1)))};
    if (code == u"protected")
        return {Tr::tr("The system needs it"), Tr::tr("%1 is protected: without it the computer may not start, or nothing could be installed any more.").arg(all)};
    if (code == u"kernel")
        return {Tr::tr("No kernel would be left"), Tr::tr("%1 is the last kernel of this computer. Without one it doesn't start.").arg(all)};
    if (code == u"busy")
        return {Tr::tr("Another program is changing packages"), Tr::tr("Wait until it is done, and try again. If no pacman and no other store is running, a change was interrupted and left its lock behind: %1").arg(all)};
    if (code == u"changed")
        return {Tr::tr("The list isn't the same any more"), Tr::tr("Between showing it and starting, something else would have been changed. Nothing was done. Look at the new list.")};
    if (code == u"files")
        return {Tr::tr("Files are in the way"), Tr::tr("%1 brings files that are there already and belong to another package, or to none: %2").arg(few(parts(items, 0)), few(parts(items, 1), 4))};
    if (code == u"space")
        return {Tr::tr("There isn't enough room"), Tr::tr("The disk is too full for this. Make room, and try again.")};
    if (code == u"key")
        return {Tr::tr("The key of a packager is missing"), Tr::tr("A package is signed with a key that this computer doesn't know, so it wasn't installed. Usually the package archlinux-keyring is too old. This app never imports keys by itself. %1").arg(all)};
    if (code == u"signature")
        return {Tr::tr("The signature isn't right"), Tr::tr("What was downloaded isn't signed by somebody whom this computer trusts. It wasn't installed. %1").arg(all)};
    if (code == u"corrupt")
        return {Tr::tr("A download is damaged"), Tr::tr("It isn't the file that the repository describes: %1. It wasn't installed.").arg(all)};
    if (code == u"network")
        return {Tr::tr("The download didn't work"), Tr::tr("Is the computer online? What is already here is kept for the next time. %1").arg(few(items, 2))};
    if (code == u"hook")
        return {Tr::tr("A program of the system said no"), Tr::tr("Something that has to run before a change failed, so nothing was changed. The log says what.")};
    if (code == u"nothing")
        return {Tr::tr("There is nothing to do"), Tr::tr("Everything is as you want it already.")};
    if (code == u"database")
        return {Tr::tr("The list of packages can't be read"), Tr::tr("%1. Look for updates to download it again.").arg(all)};
    if (code == u"machine")
        return {Tr::tr("It isn't for this kind of computer"), all};
    if (code == u"config")
        return {Tr::tr("The configuration of pacman can't be read"), Tr::tr("There is a mistake in %1, or pacman isn't installed.").arg(all)};
    if (code == u"denied")
        return {Tr::tr("It wasn't allowed"), Tr::tr("Without the password of an administrator nothing is changed.")};
    if (code == u"old")
        return {Tr::tr("Flatpak is too old for it"), all};
    if (code == u"power")
        return {Tr::tr("It needs the power supply"), Tr::tr("A device must not run out of power while its firmware is written. Plug the computer in, and try again. %1").arg(all)};
    if (code == u"engine")
        return {Tr::tr("One step is missing"), Tr::tr("Changing the packages of Arch needs a small part of Waldrich Store that runs as root, and it isn't installed. Flatpak apps and firmware work without it.")};
    if (code == u"rebuild")
        return {Tr::tr("Waldrich Store has to be built again"), Tr::tr("An update brought a newer version of a library that it uses. In the folder with its source: ./install.sh and ./install.sh --engine. Until then, pacman and flatpak work in a terminal.")};
    if (code == u"died")
        return {Tr::tr("It ended in the middle"), Tr::tr("The part that did the work is gone, and didn't say how far it came. Look at the log, and look for updates before anything else.")};
    if (code == u"service")
        return {Tr::tr("The service of Waldrich Store doesn't answer"), Tr::tr("It does the work, so that closing this window doesn't stop it. Start it with: systemctl --user start waldrich-store")};
    if (code == u"ignored")
        return {Tr::tr("It is told to stay as it is"), Tr::tr("pacman.conf says that %1 isn't touched.").arg(all)};
    return {Tr::tr("It didn't work"), all.isEmpty() ? Tr::tr("The log may say more.") : all};
}

Words::Permission Words::permission(const QString &token)
{
    const QString kind = token.section(u':', 0, 0), what = plain(token.section(u':', 1), 120), base = what.section(u':', 0, 0);
    const bool read = what.endsWith(u":ro"_s);
    if (kind == u"shared")
        return what == u"network" ? Permission{Tr::tr("The network"), u"wifi"_s, 1} : Permission{Tr::tr("Memory shared with other programs"), u"memory"_s, 0};
    if (kind == u"socket") {
        if (what == u"x11")
            return {Tr::tr("X11: it can see the other windows and what you type in them"), u"visibility"_s, 2};
        if (what == u"fallback-x11" || what == u"wayland")
            return {Tr::tr("Windows of its own"), u"window"_s, 0};
        if (what == u"pulseaudio")
            return {Tr::tr("Sound, and the microphone"), u"mic"_s, 1};
        if (what == u"session-bus" || what == u"system-bus")
            return {Tr::tr("Everything that programs say to each other (%1)").arg(what), u"warning"_s, 2};
        if (what == u"ssh-auth" || what == u"gpg-agent" || what == u"pcsc")
            return {Tr::tr("Your keys and cards (%1)").arg(what), u"key"_s, 2};
        if (what == u"cups")
            return {Tr::tr("Printers"), u"print"_s, 0};
    }
    if (kind == u"device") {
        if (what == u"dri")
            return {Tr::tr("The graphics card"), u"memory"_s, 0};
        if (what == u"all")
            return {Tr::tr("All devices, like cameras and controllers"), u"usb"_s, 2};
        return {Tr::tr("Devices: %1").arg(what), u"usb"_s, 1};
    }
    if (kind == u"feature")
        return {Tr::tr("Allows itself: %1").arg(what), u"tune"_s, what == u"devel" ? 1 : 0};
    if (kind == u"filesystem") {
        if (base == u"host" || base == u"host-root" || base == u"/")
            return {read ? Tr::tr("Reads all of your files") : Tr::tr("All of your files"), u"folder"_s, 2};
        if (base == u"home" || base == u"~")
            return {read ? Tr::tr("Reads everything in your home folder") : Tr::tr("Everything in your home folder"), u"folder"_s, 2};
        if (base == u"host-os" || base == u"host-etc")
            return {Tr::tr("Reads files of the system"), u"folder"_s, 1};
        return {(read ? Tr::tr("Reads the folder %1") : Tr::tr("The folder %1")).arg(base), u"folder"_s, base.startsWith(u"xdg-run"_s) ? 0 : 1};
    }
    const QString name = what.section(u'=', 0, 0), how = what.section(u'=', 1);
    if (name == u"org.freedesktop.Flatpak" || (name.endsWith(u".*"_s) && u"org.freedesktop.Flatpak"_s.startsWith(name.chopped(1)))) // "org.freedesktop.*" is that one too
        return {Tr::tr("Runs programs outside of its box"), u"warning"_s, 2};
    if (name == u"org.freedesktop.secrets" || name.startsWith(u"org.kde.kwalletd"_s))
        return {Tr::tr("The passwords that are kept for you"), u"key"_s, 1};
    if (name == u"org.freedesktop.Notifications" || name == u"org.kde.StatusNotifierWatcher")
        return {Tr::tr("Notices and the system tray"), u"notifications"_s, 0};
    return {(how == u"own" ? Tr::tr("Answers as %1") : kind == u"system" ? Tr::tr("Talks to the system service %1") : Tr::tr("Talks to %1")).arg(name), u"forum"_s, kind == u"system" || name.contains(u'*') ? 1 : 0};
}

QString Words::result(const QString &result)
{
    if (result == u"done")
        return Tr::tr("Done");
    if (result == u"errors")
        return Tr::tr("Done, but something didn't go well");
    if (result == u"stopped")
        return Tr::tr("Stopped. Nothing was changed after that");
    if (result == u"broken")
        return Tr::tr("It stopped halfway");
    return Tr::tr("Nothing was changed");
}

QString Words::size(qint64 bytes) { return QLocale().formattedDataSize(qAbs(bytes), qAbs(bytes) < 1'000'000 ? 0 : 1, QLocale::DataSizeSIFormat); }
QString Words::when(qint64 seconds) { return seconds > 0 ? QLocale().toString(QDateTime::fromSecsSinceEpoch(seconds).date(), u"d MMM yyyy"_s) : QString(); }
