// SPDX-License-Identifier: GPL-3.0-or-later
#include "tracker.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

using namespace Qt::StringLiterals;

static const QString Server = u"org.kde.kuiserver"_s, View = u"org.kde.JobViewV3"_s;

Tracker::Tracker(const QString &kind, const QString &title, QObject *parent)
    : QObject(parent)
    , m_about{{u"title"_s, title}, {u"vitroJob"_s, kind}, {u"descriptionLabel1"_s, u"Vitro Store"_s}, {u"descriptionValue1"_s, title}, {u"percent"_s, 0u}}
{
    m_wait.setSingleShot(true); // what is done in a moment isn't worth a notice
    connect(&m_wait, &QTimer::timeout, this, &Tracker::begin);
    m_wait.start(500);
}

Tracker::~Tracker()
{
    if (m_view.isEmpty())
        return;
    QDBusMessage call = QDBusMessage::createMethodCall(Server, m_view, View, u"terminate"_s);
    call << 1u << QString() << QVariantMap(); // 1 is KDE's "cancelled", which says nothing more
    QDBusConnection::sessionBus().call(call, QDBus::NoBlock);
}

void Tracker::begin()
{
    auto bus = QDBusConnection::sessionBus();
    QDBusMessage call = QDBusMessage::createMethodCall(Server, u"/JobViewServer"_s, u"org.kde.JobViewServerV2"_s, u"requestView"_s);
    call << QStringLiteral(APP_ID) << 0 << QVariantMap(m_about); // it can't be cancelled from there: most of the time it must not
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        const QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (reply.isError())
            return;
        m_view = reply.value().path();
        send(m_about);
    });
}

void Tracker::send(const QVariantMap &what)
{
    if (m_view.isEmpty())
        return;
    QDBusMessage call = QDBusMessage::createMethodCall(Server, m_view, View, u"update"_s);
    call << what;
    QDBusConnection::sessionBus().call(call, QDBus::NoBlock);
}

void Tracker::progress(const QString &title, int percent)
{
    const bool other = m_about[u"title"_s] != title;
    m_about[u"title"_s] = m_about[u"descriptionValue1"_s] = title;
    m_about[u"percent"_s] = uint(qMax(0, percent));
    if (m_view.isEmpty() || (!other && m_clock.isValid() && m_clock.elapsed() < 250))
        return;
    m_clock.start();
    send(m_about);
}
