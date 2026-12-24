// SPDX-License-Identifier: GPL-3.0-or-later
#include "review.h"
#include "words.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

Review::Review(Ask worker, QObject *parent)
    : QObject(parent)
    , m_worker(std::move(worker))
{
}

void Review::ask(const QString &title, const QVariantList &steps)
{
    m_title = title;
    m_steps.clear();
    for (const QVariant &one : steps) {
        const QVariantMap map = one.toMap();
        m_steps.append({map[u"kind"_s].toString(), map[u"title"_s].toString().isEmpty() ? title : map[u"title"_s].toString(), map[u"words"_s].toStringList(), {}});
    }
    m_open = true;
    again();
}

void Review::again()
{
    for (int i = 0; i < m_steps.size(); ++i)
        look(i);
    show();
}

void Review::look(int i)
{
    Step &step = m_steps[i];
    step.busy = true;
    step.turn = ++m_turn;
    const QStringList words = QStringList{step.kind == u"arch" ? u"plan"_s : step.kind + u"-plan"_s} + step.words;
    m_worker(words, [this, i, turn = step.turn](const QByteArray &answer) {
        if (i >= m_steps.size() || m_steps[i].turn != turn)
            return; // it was asked something else since
        m_steps[i].busy = false;
        m_steps[i].plan = QJsonDocument::fromJson(answer).object();
        if (m_steps[i].plan.isEmpty())
            m_steps[i].plan[u"problems"_s] = QJsonArray{QJsonObject{{u"code"_s, u"other"_s}}};
        show();
    });
}

void Review::choose(int step, const QString &old, const QString &name)
{
    if (step < 0 || step >= m_steps.size() || old == name)
        return;
    m_steps[step].words.removeAll(u"pick:"_s + old);
    m_steps[step].words << u"pick:"_s + name;
    look(step);
    show();
}

void Review::extra(int step, const QString &name, bool on)
{
    if (step < 0 || step >= m_steps.size())
        return;
    m_steps[step].words.removeAll(u"also:"_s + name);
    if (on)
        m_steps[step].words << u"also:"_s + name;
    look(step);
    show();
}

void Review::close()
{
    if (!m_open)
        return;
    m_open = false;
    ++m_turn;
    for (Step &step : m_steps)
        step.turn = 0;
    Q_EMIT changed();
}

bool Review::busy() const
{
    return std::any_of(m_steps.cbegin(), m_steps.cend(), [](const Step &one) { return one.busy; });
}

bool Review::ready() const
{
    return m_open && !m_steps.isEmpty() && std::all_of(m_steps.cbegin(), m_steps.cend(), [](const Step &one) { return !one.busy && one.plan[u"problems"_s].toArray().isEmpty() && one.plan[u"digest"_s].toString().size() == 64; });
}

bool Review::restart() const
{
    for (const Step &step : m_steps)
        for (const QJsonValue &one : step.plan[u"changes"_s].toArray())
            if (one[u"restart"_s].toBool())
                return true;
    return false;
}

double Review::download() const
{
    double out = 0;
    for (const Step &step : m_steps)
        out += step.plan[u"download"_s].toDouble();
    return out;
}

QJsonArray Review::agreed() const
{
    QJsonArray out;
    if (ready())
        for (const Step &step : m_steps)
            out.append(QJsonObject{{u"kind"_s, step.kind}, {u"digest"_s, step.plan[u"digest"_s]}, {u"words"_s, QJsonArray::fromStringList(step.words)}, {u"title"_s, step.title}});
    return out;
}

void Review::show()
{
    m_shown.clear();
    m_grave = false;
    for (const Step &step : std::as_const(m_steps)) {
        QVariantList problems, groups;
        for (const QJsonValue &one : step.plan[u"problems"_s].toArray()) {
            const QString code = one[u"code"_s].toString();
            const QStringList items = one[u"items"_s].toVariant().toStringList();
            const Words::Said said = Words::problem(code, items);
            problems << QVariantMap{{u"code"_s, code}, {u"title"_s, said.title}, {u"text"_s, said.text}, {u"items"_s, items}};
        }
        struct Group {
            QString name, glyph;
            QVariantList items;
            bool strong = false;
        };
        const bool arch = step.kind == u"arch", removing = step.words.value(0) == u"remove";
        // what matters most comes first: what goes away although nobody asked for it
        QList<Group> all{{tr("Removed, because something else takes its place"), u"swap"_s, {}, true}, {tr("Removed"), u"delete"_s, {}, false}, {tr("Removed too: nothing else needs it"), u"delete-sweep"_s, {}, false}, {tr("Goes back to an older version"), u"history"_s, {}, true}, {tr("Installed"), u"download"_s, {}, false}, {tr("Installed too, as it is needed"), u"account-tree"_s, {}, false}, {tr("Installed too, as you chose it"), u"add"_s, {}, false}, {tr("Updated"), u"refresh"_s, {}, false}, {tr("Installed again"), u"refresh"_s, {}, false}};
        for (const QJsonValue &one : step.plan[u"changes"_s].toArray()) {
            const QString action = one[u"action"_s].toString(), why = one[u"why"_s].toString(), name = one[u"name"_s].toString();
            const QString by = Words::plain(one[u"by"_s].toString(), 80);
            QVariantMap item;
            int group = 7;
            if (arch) {
                item = {{u"name"_s, name}, {u"note"_s, one[u"old"_s].toString().isEmpty() ? one[u"version"_s].toString() : one[u"old"_s].toString() + u" → "_s + one[u"version"_s].toString()}, {u"more"_s, Words::plain(one[u"text"_s].toString(), 200)}};
                group = action == u"remove" ? why == u"replaced" || why == u"conflict" ? 0 : why == u"asked" ? 1 : 2 : action == u"downgrade" ? 3 : action == u"reinstall" ? 8 : action == u"update" ? 7 : why == u"dependency" ? 5 : why == u"extra" ? 6 : 4;
                if (group == 0 && !by.isEmpty())
                    item[u"note"_s] = tr("%1 takes its place").arg(by);
                else if (action == u"remove")
                    item[u"note"_s] = one[u"version"_s].toString();
                else if (group == 5 && !by.isEmpty())
                    item[u"note"_s] = tr("%1, for %2").arg(one[u"version"_s].toString(), by);
            } else if (step.kind == u"flatpak") {
                QVariantList permissions, fresh;
                for (const QString &token : one[u"permissions"_s].toVariant().toStringList())
                    if (const Words::Permission p = Words::permission(token); p.weight > 0)
                        permissions << QVariantMap{{u"text"_s, p.text}, {u"glyph"_s, p.glyph}, {u"weight"_s, p.weight}};
                for (const QString &token : one[u"fresh"_s].toVariant().toStringList())
                    fresh << QVariantMap{{u"text"_s, Words::permission(token).text}};
                const bool app = name.startsWith(u"app/"_s);
                item = {{u"name"_s, name.section(u'/', 1, 1)}, {u"note"_s, name.section(u'/', 3, 3)}, {u"more"_s, app ? QString() : tr("What the app runs on")}, {u"permissions"_s, action == u"install" ? permissions : QVariantList()}, {u"fresh"_s, fresh}};
                group = action == u"remove" ? app || step.words.size() < 3 ? 1 : 2 : action == u"install" ? app ? 4 : 5 : 7;
            } else
                item = {{u"name"_s, Words::plain(one[u"name"_s].toString(), 100)}, {u"note"_s, one[u"old"_s].toString() + u" → "_s + one[u"version"_s].toString()}, {u"more"_s, Words::plain(one[u"text"_s].toString(), 300)}, {u"power"_s, one[u"power"_s].toBool()}, {u"encryption"_s, one[u"encryption"_s].toBool()}, {u"minutes"_s, one[u"minutes"_s].toInt()}};
            item[u"download"_s] = one[u"download"_s].toDouble();
            item[u"restart"_s] = one[u"restart"_s].toBool();
            all[group].items << item;
        }
        for (const Group &one : std::as_const(all))
            if (!one.items.isEmpty()) {
                groups << QVariantMap{{u"name"_s, one.name}, {u"glyph"_s, one.glyph}, {u"items"_s, one.items}, {u"strong"_s, one.strong}};
                m_grave = m_grave || one.strong;
            }
        m_shown << QVariantMap{{u"kind"_s, step.kind}, {u"title"_s, step.title}, {u"removing"_s, removing}, {u"names"_s, arch ? step.words.mid(1).filter(QRegularExpression(u"^[^:]+$"_s)) : QStringList()}, {u"busy"_s, step.busy}, {u"problems"_s, problems}, {u"groups"_s, groups}, {u"choices"_s, step.plan[u"choices"_s].toArray().toVariantList()}, {u"optionals"_s, step.plan[u"optionals"_s].toArray().toVariantList()}, {u"download"_s, step.plan[u"download"_s].toDouble()}, {u"disk"_s, step.plan[u"disk"_s].toDouble()}, {u"room"_s, step.plan[u"room"_s].toDouble()}, {u"boot"_s, step.plan[u"boot"_s].toDouble(-1)}};
    }
    Q_EMIT changed();
}
