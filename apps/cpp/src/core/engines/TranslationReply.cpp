#include "core/engines/TranslationReply.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>
#include <stdexcept>

namespace {
QJsonDocument parseJson(const QByteArray &body) {
    QJsonParseError error;
    auto data = QJsonDocument::fromJson(body, &error);
    if (error.error != QJsonParseError::NoError)
        throw std::runtime_error("无效的 JSON 响应");
    const auto apiError = data.object().value("error");
    if (!apiError.isUndefined()) {
        auto message = apiError.isObject() ? apiError.toObject().value("message").toString()
                                          : apiError.toString();
        throw std::runtime_error(message.isEmpty() ? "服务返回错误" : message.toStdString());
    }
    return data;
}
}

TranslationReply::TranslationReply(QNetworkAccessManager *manager, const QNetworkRequest &request,
                                 bool post, const QByteArray &body, Parser parser,
                                 bool stream, int attempts)
    : QObject(manager), manager(manager), request(request), post(post), body(body),
      parser(std::move(parser)), stream(stream), attempts(attempts) {
    this->request.setTransferTimeout(10000);
    start();
}

TranslationReply::~TranslationReply() {
    release();
}

void TranslationReply::start() {
    if (stopped)
        return;
    ++attempt;
    buffer.clear();
    eventData.clear();
    streamComplete = false;
    firstLine = true;
    isSse = false;
    reply = post ? manager->post(request, body) : manager->get(request);
    connect(reply, &QNetworkReply::readyRead, this, [this] { read(); });
    connect(reply, &QNetworkReply::finished, this, &TranslationReply::onFinished);
}

void TranslationReply::read(bool final) {
    if (reply->bytesAvailable())
        buffer += reply->readAll();
    isSse = stream && reply->rawHeader("Content-Type").toLower().split(';').first().trimmed() == "text/event-stream"
        && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
    if (!isSse)
        return;
    try {
        while (true) {
            const auto cr = buffer.indexOf('\r');
            const auto lf = buffer.indexOf('\n');
            const auto end = cr < 0 ? lf : (lf < 0 ? cr : qMin(cr, lf));
            if (end < 0 || (!final && end == buffer.size() - 1 && buffer[end] == '\r'))
                break;
            auto line = buffer.left(end);
            const auto length = buffer.mid(end, 2) == "\r\n" ? 2 : 1;
            buffer.remove(0, end + length);
            if (firstLine) {
                if (line.startsWith("\xef\xbb\xbf"))
                    line.remove(0, 3);
                firstLine = false;
            }
            if (line.isEmpty()) {
                if (!eventData.isEmpty()) {
                    const auto event = eventData.join('\n');
                    eventData.clear();
                    receiveEvent(event);
                    if (stopped)
                        return;
                }
            } else if (line.startsWith("data:") || line == "data") {
                auto data = line.mid(qMin(qsizetype(5), line.size()));
                if (data.startsWith(' '))
                    data.remove(0, 1);
                eventData.append(data);
            }
        }
    } catch (const std::exception &error) {
        finish("失败：" + QString::fromUtf8(error.what()));
    }
}

void TranslationReply::receiveEvent(const QByteArray &event) {
    if (event.trimmed() == "[DONE]") {
        finish("成功");
        return;
    }
    const auto data = parseJson(event).object();
    if (!data.value("choices").isArray())
        throw std::runtime_error("流式响应缺少 choices");
    const auto choices = data.value("choices").toArray();
    if (choices.isEmpty())
        return;
    const auto choice = choices.first().toObject();
    if (!choice.value("delta").isObject())
        throw std::runtime_error("流式响应缺少 delta");
    const auto content = choice.value("delta").toObject().value("content");
    if (!content.isNull() && !content.isUndefined()) {
        if (!content.isString())
            throw std::runtime_error("译文不是字符串");
        append(content.toString());
    }
    const auto reason = choice.value("finish_reason");
    if (!reason.isNull() && !reason.isUndefined())
        streamComplete = true;
}

void TranslationReply::append(const QString &text) {
    result += text;
    if (!text.isEmpty())
        emit this->text(text);
}

void TranslationReply::onFinished() {
    read(true);
    if (stopped)
        return;
    const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
        if (attempt < attempts && result.isEmpty() && (status == 0 || status >= 500)) {
            release();
            QTimer::singleShot(0, this, &TranslationReply::start);
            return;
        }
        auto message = status ? QString("HTTP %1").arg(status) : reply->errorString();
        try {
            const auto data = parseJson(buffer).object();
            if (data.contains("error_msg"))
                message += "：" + data.value("error_msg").toString();
        } catch (const std::exception &error) {
            if (buffer.trimmed().startsWith('{'))
                message += "：" + QString::fromUtf8(error.what());
        }
        finish("失败：" + message);
    } else if (isSse) {
        finish(streamComplete && buffer.isEmpty() && eventData.isEmpty()
               ? "成功" : "失败：流式响应提前结束");
    } else {
        try {
            append(parser(parseJson(buffer)));
            finish("成功");
        } catch (const std::exception &error) {
            finish("失败：" + QString::fromUtf8(error.what()));
        }
    }
}

void TranslationReply::release() {
    if (reply) {
        disconnect(reply, nullptr, this, nullptr);
        if (!reply->isFinished())
            reply->abort();
        reply->deleteLater();
        reply = nullptr;
    }
}

void TranslationReply::finish(const QString &status) {
    if (stopped)
        return;
    stopped = true;
    release();
    emit finished(result, status);
    deleteLater();
}

void TranslationReply::cancel() {
    finish("已取消");
}
