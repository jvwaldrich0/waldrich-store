// SPDX-License-Identifier: GPL-3.0-or-later
#include "net.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QXmlStreamReader>

using namespace Qt::StringLiterals;

Net::Net(QString cache, QObject *parent)
    : QObject(parent)
    , m_cache(std::move(cache))
{
}

void Net::get(const QUrl &address, qint64 most, Answer answer)
{
    if (!address.isValid() || (address.scheme() != u"https"_s && !(plain && address.scheme() == u"http"_s))) {
        answer({}, u"https"_s);
        return;
    }
    if (!m_manager) {
        m_manager = std::make_unique<QNetworkAccessManager>();
    }
    QNetworkRequest request(address);
    request.setHeader(QNetworkRequest::UserAgentHeader, u"waldrich-store/" APP_VERSION ""_s);
    request.setRawHeader("Accept-Language", "en"); // not the language of the person
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setMaximumRedirectsAllowed(4);
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_manager->get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply, most](qint64 done, qint64 total) {
        if (done > most || total > most)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [reply, most, answer = std::move(answer)] {
        reply->deleteLater();
        const QByteArray data = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        answer(data.size() > most ? QByteArray() : data, reply->error() == QNetworkReply::NoError ? QString() : reply->errorString());
    });
}

void Net::stop()
{
    if (m_manager)
        for (QNetworkReply *reply : m_manager->findChildren<QNetworkReply *>())
            reply->abort();
}

QString Net::kindOf(const QByteArray &data)
{
    return data.startsWith("\x89PNG\r\n\x1a\n") ? u"png"_s : data.startsWith("\xff\xd8\xff") ? u"jpg"_s : data.startsWith("RIFF") && data.mid(8, 4) == "WEBP" ? u"webp"_s : QString();
}

void Net::picture(const QString &address, std::function<void(const QString &)> answer)
{
    QDir().mkpath(m_cache);
    const QString name = m_cache + u'/' + QString::fromLatin1(QCryptographicHash::hash(address.toUtf8(), QCryptographicHash::Sha256).toHex().left(32));
    for (const QString &end : {u".png"_s, u".jpg"_s, u".webp"_s})
        if (QFile::exists(name + end))
            return answer(name + end);
    get(QUrl(address), 12'000'000, [name, answer = std::move(answer)](const QByteArray &data, const QString &) {
        const QString kind = kindOf(data);
        QSaveFile file(name + u'.' + kind);
        if (kind.isEmpty() || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
            return answer({});
        answer(file.fileName());
    });
}

QJsonArray Net::blocks(const QString &html)
{
    QJsonArray out;
    QString text, kind = u"p"_s;
    bool pre = false;
    const auto flush = [&] {
        const QString one = pre ? text.trimmed() : text.simplified();
        if (!one.isEmpty() && out.size() < 300)
            out.append(QJsonObject{{u"kind"_s, kind}, {u"text"_s, one.left(6000)}});
        text.clear();
    };
    for (qsizetype i = 0; i < html.size(); ++i) {
        const QChar c = html[i];
        if (c == u'<') {
            const qsizetype end = html.indexOf(u'>', i);
            if (end < 0)
                break;
            static const QRegularExpression word(u"^/?[a-zA-Z0-9]+"_s);
            const QString tag = word.match(html.mid(i + 1, qMin<qsizetype>(end - i - 1, 20))).captured().toLower();
            const QString name = tag.startsWith(u'/') ? tag.mid(1) : tag;
            if (name == u"script" || name == u"style") { // nothing of it is text
                const qsizetype over = tag == name ? html.indexOf(u"</"_s + name, end, Qt::CaseInsensitive) : -1;
                if (tag == name) {
                    if (over < 0)
                        break;
                    i = over - 1;
                    continue;
                }
            } else if (QStringList{u"p"_s, u"li"_s, u"ul"_s, u"ol"_s, u"pre"_s, u"br"_s, u"div"_s, u"h1"_s, u"h2"_s, u"h3"_s, u"h4"_s, u"blockquote"_s}.contains(name)) {
                flush();
                if (name == u"pre")
                    pre = tag == name;
                kind = tag == u"li" ? u"li"_s : pre ? u"code"_s : u"p"_s;
            }
            i = end;
        } else if (c == u'&') {
            const qsizetype end = html.indexOf(u';', i);
            const QString name = end > i && end - i < 10 ? html.mid(i + 1, end - i - 1) : QString();
            static const QHash<QString, QString> names{{u"lt"_s, u"<"_s}, {u"gt"_s, u">"_s}, {u"amp"_s, u"&"_s}, {u"quot"_s, u"\""_s}, {u"apos"_s, u"'"_s}, {u"nbsp"_s, u" "_s}, {u"ndash"_s, u"–"_s}, {u"mdash"_s, u"—"_s}, {u"hellip"_s, u"…"_s}, {u"rsquo"_s, u"’"_s}};
            bool number = false;
            const uint code = name.startsWith(u"#x"_s) ? name.mid(2).toUInt(&number, 16) : name.startsWith(u'#') ? name.mid(1).toUInt(&number) : 0;
            if (names.contains(name))
                text += names[name];
            else if (number && code >= 0x20 && code < 0x110000 && (code < 0xd800 || code > 0xdfff))
                text += QString::fromUcs4(reinterpret_cast<const char32_t *>(&code), 1);
            else {
                text += c;
                continue;
            }
            i = end;
        } else
            text += c;
    }
    flush();
    return out;
}

QJsonArray Net::news(const QByteArray &rss)
{
    static const QRegularExpression manual(u"manual intervention|requires? (manual|user|some|an? )|intervention (is )?(required|needed)|action required|before upgrading|must be (removed|installed|run)"_s, QRegularExpression::CaseInsensitiveOption);
    QJsonArray out;
    QXmlStreamReader xml(rss);
    while (!xml.atEnd() && out.size() < 40) {
        xml.readNext();
        if (!xml.isStartElement() || xml.name() != u"item")
            continue;
        QString title, link, text;
        qint64 at = 0;
        while (xml.readNextStartElement())
            if (xml.name() == u"title")
                title = xml.readElementText().simplified().left(300);
            else if (xml.name() == u"link")
                link = xml.readElementText().trimmed();
            else if (xml.name() == u"description")
                text = xml.readElementText();
            else if (xml.name() == u"pubDate")
                at = QDateTime::fromString(xml.readElementText().trimmed(), Qt::RFC2822Date).toSecsSinceEpoch();
            else
                xml.skipCurrentElement();
        const QJsonArray lines = blocks(text);
        QString all = title;
        for (const QJsonValue &one : lines)
            all += u' ' + one[u"text"_s].toString();
        if (!title.isEmpty())
            out.append(QJsonObject{{u"title"_s, title}, {u"at"_s, qMax(0LL, at)}, {u"link"_s, link.startsWith(u"https://"_s) ? link : QString()}, {u"blocks"_s, lines}, {u"manual"_s, manual.match(all).hasMatch()}});
    }
    return out;
}
