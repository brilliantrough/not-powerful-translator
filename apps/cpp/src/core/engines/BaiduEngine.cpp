//
// Created by pzy123 on 4/16/2024.
//
#include "core/engines/BaiduEngine.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrlQuery>
#include <random>
#include <stdexcept>

BaiduEngine::BaiduEngine() {
    url = QUrl("https://api.fanyi.baidu.com/api/trans/vip/translate");
    setAPI();
}

void BaiduEngine::setAPI() {
    appid = _BAIDU_APPID;
    appkey = _BAIDU_KEY;
}

int BaiduEngine::random_int(int min, int max) {
    std::random_device rd;
    std::mt19937 eng(rd());
    std::uniform_int_distribution<> distr(min, max);
    return distr(eng);
}

TranslationReply *BaiduEngine::translate(const QString &text, const QString &src, const QString &dst, bool) {
    applyProxy();
    setAPI();
    auto salt = std::to_string(random_int(32768, 65536));
    const QByteArray rawSign = QByteArray::fromStdString(appid + text.toStdString() + salt + appkey);
    auto sign = QCryptographicHash::hash(rawSign, QCryptographicHash::Md5).toHex().toStdString();
    QUrlQuery payload;
    payload.addQueryItem("appid", QString::fromLatin1(QUrl::toPercentEncoding(QString::fromStdString(appid))));
    payload.addQueryItem("q", QString::fromLatin1(QUrl::toPercentEncoding(text)));
    payload.addQueryItem("from", src);
    payload.addQueryItem("to", dst);
    payload.addQueryItem("salt", QString::fromStdString(salt));
    payload.addQueryItem("sign", QString::fromStdString(sign));
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    const auto body = payload.query(QUrl::FullyEncoded).toUtf8();
    return new TranslationReply(&network, request, true, body, [](const QJsonDocument &data) {
        const auto root = data.object();
        if (root.contains("error_code"))
            throw std::runtime_error(root.value("error_msg").toString().toStdString());
        if (!root.value("trans_result").isArray())
            throw std::runtime_error("百度响应缺少译文");
        QStringList translated;
        for (const auto &part : root.value("trans_result").toArray()) {
            const auto text = part.toObject().value("dst");
            if (!text.isString())
                throw std::runtime_error("百度译文格式错误");
            translated.append(text.toString());
        }
        return translated.join('\n');
    });
}

BaiduEngine::~BaiduEngine() = default;
