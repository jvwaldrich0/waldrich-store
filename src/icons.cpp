// SPDX-License-Identifier: GPL-3.0-or-later
#include "icons.h"

#include <QIcon>
#include <QUrl>

Icons::Icons()
    : QQuickImageProvider(QQuickImageProvider::Pixmap)
{
}

QPixmap Icons::requestPixmap(const QString &id, QSize *size, const QSize &wanted)
{
    const QString name = QUrl::fromPercentEncoding(id.toLatin1());
    if (name.contains(QLatin1Char('/')) || !QIcon::hasThemeIcon(name)) // a name, and never a file
        return {};
    const QPixmap out = QIcon::fromTheme(name).pixmap(wanted.isValid() ? wanted : QSize(64, 64));
    if (size)
        *size = out.size();
    return out;
}
