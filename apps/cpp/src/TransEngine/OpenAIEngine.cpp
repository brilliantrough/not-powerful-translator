//
// Created by pzy123 on 2/1/2024.
//
#include "TransEngine/OpenAIEngine.h"
#include "Settings.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
#include <stdexcept>

namespace {
const char *kPromptEn2Zh =
    "You should act as a Chinese translator, spelling corrector and improver. The user will speak to you in any "
    "language and you will detect the language, translate it and answer in the corrected and improved version of my "
    "text, in Chinese. You should only reply the correction, the improvements and nothing else, do not write "
    "explanations. Your goal is to ensure that the translation is as smooth and natural as possible, while not "
    "changing the meaning of the text.";

const char *kPromptZh2En =
    "You should act as an English translator, spelling corrector and improver. The user will speak to you in any "
    "language and you will detect the language, translate it and answer in the corrected and improved version of my "
    "text, in English. You should only reply the correction, the improvements and nothing else, do not write "
    "explanations. Your goal is to ensure that the translation is as smooth and natural as possible, while not "
    "changing the meaning of the text.";
} // namespace

OpenAIEngine::OpenAIEngine() {
    setAPI();
}

TranslationReply *OpenAIEngine::translate(const QString &text, const QString &src, const QString &, bool stream) {
    const auto prompt = QString::fromUtf8(src == "en" ? kPromptEn2Zh : kPromptZh2En);
    return chatWithPrompt(prompt, text, stream);
}

TranslationReply *OpenAIEngine::chatWithPrompt(const QString &systemPrompt, const QString &userText, bool stream) {
    applyProxy();
    setAPI();
    const QString activeModel = model.empty() ? QStringLiteral("gpt-4o-mini") : QString::fromStdString(model);
    QJsonObject data{
        {"model", activeModel},
        {"messages", QJsonArray{
            QJsonObject{{"role", "system"}, {"content", systemPrompt}},
            QJsonObject{{"role", "user"}, {"content", userText}}
        }},
        {"stream", stream}
    };
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Authorization", QByteArray::fromStdString("Bearer " + key));
    request.setRawHeader("Accept", stream ? "text/event-stream" : "application/json");
    return new TranslationReply(
        &network,
        request,
        true,
        QJsonDocument(data).toJson(QJsonDocument::Compact),
        [](const QJsonDocument &doc) {
            const auto choices = doc.object().value("choices").toArray();
            if (choices.isEmpty())
                throw std::runtime_error("OpenAI 响应缺少 choices");
            const auto content = choices.first().toObject().value("message").toObject().value("content");
            if (!content.isString())
                throw std::runtime_error("OpenAI 响应缺少译文");
            return content.toString();
        },
        stream,
        3);
}

void OpenAIEngine::setAPI() {
    QUrl endpoint(QString::fromStdString(Settings::resolve_openai_base_url()));
    auto path = endpoint.path();
    while (path.endsWith('/'))
        path.chop(1);
    endpoint.setPath(path + "/chat/completions");
    url = endpoint;
    key = _OPENAI_API_KEY;
    model = _OPENAI_MODEL.empty() ? "gpt-4o-mini" : _OPENAI_MODEL;
}

OpenAIEngine::~OpenAIEngine() = default;
