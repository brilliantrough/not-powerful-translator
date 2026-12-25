//
// Created by pzy123 on 1/6/2024.
//
#include "core/engines/GoogleEngine.h"
#include <QJsonArray>
#include <QUrlQuery>
#include <stdexcept>

GoogleEngine::GoogleEngine() {
	url = QUrl("https://translate.googleapis.com/translate_a/single");
}

TranslationReply *GoogleEngine::translate(const QString &text, const QString &src, const QString &dst, bool) {
    applyProxy();
    auto address = url;
    QUrlQuery query;
    query.addQueryItem("sl", src);
    query.addQueryItem("tl", dst);
    query.addQueryItem("client", "gtx");
    query.addQueryItem("dt", "t");
    query.addQueryItem("q", QString::fromLatin1(QUrl::toPercentEncoding(text)));
    address.setQuery(query);
    return new TranslationReply(&network, QNetworkRequest(address), false, {}, [](const QJsonDocument &data) {
        const auto root = data.array();
        if (root.isEmpty() || !root.first().isArray())
            throw std::runtime_error("Google 响应缺少译文");
        QString result;
        for (const auto &part : root.first().toArray()) {
            const auto segment = part.toArray();
            if (segment.isEmpty() || !segment.first().isString())
                throw std::runtime_error("Google 译文格式错误");
            result += segment.first().toString();
        }
        return result;
    }, false, 3);
}

void GoogleEngine::setAPI() {
    // do nothing
}

GoogleEngine::~GoogleEngine() = default;
