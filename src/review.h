// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QVariant>
#include <QtQmlIntegration/qqmlintegration.h>
#include <functional>

// Everything that a change would do, before anything is done. The worker makes the lists, and what starts later is exactly
// what is in them: each list has a digest, which the engine compares with its own.
class Review : public QObject
{
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(bool open READ open NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed) // a list is being made
    Q_PROPERTY(bool ready READ ready NOTIFY changed) // it could start
    // [{kind, title, names, busy, problems: [{code, title, text}], groups: [{name, glyph, items: [{name, note, more, strong}]}], choices, optionals, download, disk, room}]
    Q_PROPERTY(QVariantList steps READ steps NOTIFY changed)
    Q_PROPERTY(bool restart READ restart NOTIFY changed)
    Q_PROPERTY(bool grave READ grave NOTIFY changed) // it takes something away that wasn't asked for
    Q_PROPERTY(double download READ download NOTIFY changed)

public:
    using Ask = std::function<void(const QStringList &words, std::function<void(const QByteArray &)> answer)>;
    Review(Ask worker, QObject *parent = nullptr);
    QString title() const { return m_title; }
    bool open() const { return m_open; }
    bool busy() const;
    bool ready() const;
    QVariantList steps() const { return m_shown; }
    bool restart() const;
    bool grave() const { return m_grave; }
    double download() const;

    // [{kind: arch|flatpak|firmware, words: […], title}]
    Q_INVOKABLE void ask(const QString &title, const QVariantList &steps);
    Q_INVOKABLE void again(); // makes the lists again
    Q_INVOKABLE void choose(int step, const QString &old, const QString &name); // another one that provides the same
    Q_INVOKABLE void extra(int step, const QString &name, bool on); // an optional dependency too
    Q_INVOKABLE void close();
    QJsonArray agreed() const; // for the service: with the digests of what was shown

Q_SIGNALS:
    void changed();

private:
    struct Step {
        QString kind, title;
        QStringList words;
        QJsonObject plan;
        bool busy = true;
        int turn = 0;
    };
    void look(int i);
    void show();

    const Ask m_worker;
    QString m_title;
    QList<Step> m_steps;
    QVariantList m_shown;
    bool m_open = false, m_grave = false;
    int m_turn = 0;
};
