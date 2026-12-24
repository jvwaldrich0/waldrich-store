// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "catalog.h"
#include "net.h"
#include "review.h"

#include <QAbstractListModel>
#include <QFuture>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QTimer>

struct Package { // of Arch, as pacman knows it
    QString repo, version, installed, licenses, address, text; // repo is empty: in none
    qint64 download = 0, size = 0, at = 0;
    bool asked = false; // installed because somebody wanted it
};

struct Flatpak { // an installed one
    QString installation, ref, id, name, version, remote, end;
    qint64 size = 0;
    bool app = false;
};

// One line of a list: an app of the catalog, a package, or an installed Flatpak that no catalog has
struct Row {
    int app = -1;
    QString package;
    int flatpak = -1;
    bool operator==(const Row &) const = default;
};

class Store;
class Rows : public QAbstractListModel
{
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    explicit Rows(Store *store);
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole, "app"}}; }
    int count() const { return int(m_rows.size()); }
    void set(const QList<Row> &rows);
    void refresh(); // the same rows, with other states
    Q_INVOKABLE QVariantMap at(int i) const;

Q_SIGNALS:
    void countChanged();

private:
    Store *const m_store;
    QList<Row> m_rows;
};

// What the window works with. The reading is done by the worker and by threads, the changing by the service.
class Store : public QObject
{
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(Review *review READ review CONSTANT)
    Q_PROPERTY(Rows *rows READ rows CONSTANT)
    Q_PROPERTY(qreal pace READ pace CONSTANT)
    Q_PROPERTY(bool ready READ ready NOTIFY catalogChanged) // there is a list of apps
    Q_PROPERTY(bool reading READ reading NOTIFY catalogChanged) // a newer one is being read
    Q_PROPERTY(QVariantList groups READ groups NOTIFY catalogChanged) // [{id, name, glyph, count}]
    Q_PROPERTY(QVariantMap home READ home NOTIFY catalogChanged) // {picks: […], fresh: […]}
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged) // of the service, empty without it
    Q_PROPERTY(QVariantMap updates READ updates NOTIFY updatesChanged)
    Q_PROPERTY(QVariantMap page READ page NOTIFY pageChanged) // the app that is open
    Q_PROPERTY(QVariantMap news READ news NOTIFY newsChanged) // {items: […], problem, at}
    Q_PROPERTY(QVariantMap aur READ aur NOTIFY aurChanged) // {query, busy, problem, items, open: {…}}
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(QStringList sources READ sources NOTIFY catalogChanged)

public:
    struct Around { // the tests have their own
        QString worker, cache, swcatalog = QStringLiteral("/usr/share/swcatalog"), language;
        QString news = QStringLiteral("https://archlinux.org/feeds/news/"), aur = QStringLiteral("https://aur.archlinux.org");
        bool plain = false;
        static Around real();
    };
    explicit Store(Around around = Around::real(), QObject *parent = nullptr);
    ~Store() override;

    Review *review() { return &m_review; }
    Rows *rows() { return &m_rows; }
    qreal pace() const;
    bool ready() const { return !m_data.apps.isEmpty() || !m_packages.isEmpty(); }
    bool reading() const { return m_building.isRunning(); }
    QVariantList groups() const;
    QVariantMap home() const { return m_home; }
    QVariantMap state() const { return m_state; }
    QVariantMap updates() const { return m_updates; }
    QVariantMap page() const { return m_page; }
    QVariantMap news() const { return m_news; }
    QVariantMap aur() const { return m_aur; }
    QString log() const { return m_log; }
    QStringList sources() const;
    QVariantMap row(const Row &row) const;

    // ---- Lists
    Q_INVOKABLE void search(const QString &text);
    Q_INVOKABLE void group(const QString &id);
    Q_INVOKABLE void installed(const QString &filter, const QString &sort, bool packages); // sort: name, size, date
    Q_INVOKABLE bool more() const { return m_cut; } // the list was cut
    // ---- One app
    Q_INVOKABLE void open(const QString &key);
    Q_INVOKABLE void close();
    Q_INVOKABLE void source(int i); // of the open page
    Q_INVOKABLE void enlarge(int i); // reads the picture in full size
    Q_INVOKABLE bool launch(const QString &key);
    // ---- Changes: they fill the review, and nothing starts before start()
    Q_INVOKABLE void install(const QString &key);
    Q_INVOKABLE void remove(const QString &key);
    Q_INVOKABLE void updateAll();
    Q_INVOKABLE void updateSystem(const QStringList &with = {}); // and install these
    Q_INVOKABLE void updateFlatpaks();
    Q_INVOKABLE void updateFlatpak(const QString &installation, const QString &ref);
    Q_INVOKABLE void updateFirmware(const QString &device, const QString &version, const QString &name);
    Q_INVOKABLE void start();
    // ---- The service
    Q_INVOKABLE void tell(const QString &method, const QVariantList &arguments = {});
    Q_INVOKABLE void readLog();
    // ---- News and the AUR
    Q_INVOKABLE void readNews();
    Q_INVOKABLE void searchAur(const QString &text);
    Q_INVOKABLE void askAur(); // about the installed packages that are in no repository
    Q_INVOKABLE void openAur(const QString &name);
    Q_INVOKABLE void closeAur();
    Q_INVOKABLE QString paru(const QString &name) const; // the command that builds it. Empty name: that updates all of them
    Q_INVOKABLE bool terminal(const QString &name); // starts that in a terminal
    Q_INVOKABLE bool canBuild() const;
    // ---- Words
    Q_INVOKABLE QString size(double bytes) const;
    Q_INVOKABLE QString date(double seconds) const;
    Q_INVOKABLE QString ago(double seconds) const;
    Q_INVOKABLE QVariantMap problem(const QString &code, const QStringList &items = {}) const; // {title, text}
    Q_INVOKABLE QString result(const QString &result) const;
    Q_INVOKABLE QString host(const QString &address) const; // for people: without tricks in it
    Q_INVOKABLE bool visit(const QString &address) const; // in the browser
    Q_INVOKABLE void copy(const QString &text) const;
    void refresh(); // what is installed

Q_SIGNALS:
    void catalogChanged();
    void stateChanged();
    void updatesChanged();
    void pageChanged();
    void newsChanged();
    void aurChanged();
    void logChanged();
    void refused(const QString &title, const QString &text); // the service said no

private Q_SLOTS:
    void fetch();
    void fetchUpdates();

private:
    void ask(const QStringList &words, std::function<void(const QByteArray &)> answer);
    void rebuild();
    void index();
    void dress(); // what the home page and the updates show
    void again(); // the list that is shown
    void show(QList<Row> rows, qsizetype most);
    void fill(); // the open page
    void details(int turn);
    bool isInstalled(const Catalog::Source &source) const;
    QVariantMap sourceMap(const Catalog::Source &source) const;
    QString iconOf(const Catalog::App &app) const;
    QString titleOf(const QString &key) const;
    const Row *find(const QString &key) const;
    void steps(const QString &title, const QVariantList &steps);

    const Around m_around;
    Net m_net;
    Review m_review;
    Rows m_rows;
    Catalog::Data m_data;
    QHash<QString, Package> m_packages;
    QList<Flatpak> m_flatpaks;
    QJsonArray m_remotes;
    QHash<QString, Row> m_places; // of a key: kind:installation:name
    QHash<QString, int> m_flatpakAt; // installation:ref
    QSet<QString> m_waiting; // keys with an update
    QFuture<Catalog::Data> m_building;
    std::atomic_bool m_stop = false;
    QVariantMap m_home, m_state, m_updates, m_page, m_news, m_aur;
    QString m_log;
    std::function<void()> m_list;
    QTimer m_soon;
    bool m_cut = false, m_havePackages = false, m_haveFlatpaks = false, m_starting = false;
    int m_pageTurn = 0, m_aurTurn = 0;
};
