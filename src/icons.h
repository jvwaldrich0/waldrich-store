// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QQuickImageProvider>

// image://theme/NAME: an icon of the desktop's theme, or nothing if it has none of that name
class Icons : public QQuickImageProvider
{
public:
    Icons();
    QPixmap requestPixmap(const QString &id, QSize *size, const QSize &wanted) override;
};
