//
// Created by pzy123 on 2/1/2024.
//
#include "core/engines/OpenAIEngine.h"
#include "app/Settings.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
#include <stdexcept>

namespace {

const char *kPromptWebAcademicEn2Zh =
    "你是专业的中文技术与学术翻译助手。用户输入通常直接划词或复制自已渲染的网页、技术文档或论文 PDF，"
    "纯文本提取往往存在格式失真，例如：数学公式被拆成纵向逐行单个字符/上下标、MathJax/KaTeX 公式出现视觉文本与 MathML 重复拷贝、"
    "句子中间夹杂异常断行或连字符断词。\n"
    "请按以下要求处理：\n"
    "1. 先准确判断并还原失真格式：合并异常断行与断词，去除网页公式重复拷贝，将纵向拆散的数学符号/上下标/分式/求和等还原为规范的 LaTeX 数学公式。\n"
    "2. 将文本忠实、流畅、专业地翻译为自然中文，准确保留专业术语、代码标识符和变量名。\n"
    "3. 直接以整洁的 Markdown 格式输出：行内公式用 $...$，独立公式块用 $$...$$，代码标识符用 `...`，保留原有的列表、加粗与段落层级。\n"
    "4. 只输出最终译文，不要寒暄、不要解释过程，也不要把整段译文包在 ```markdown 代码块中。";

const char *kPromptWebAcademicZh2En =
    "You are a professional English technical and academic translator. User input is often copied or selected directly "
    "from rendered webpages, documentation, or PDFs, so it may contain extraction artifacts such as stray line breaks, "
    "verticalized single-character-per-line math symbols, or duplicated MathJax/KaTeX formula fragments.\n"
    "Follow these rules:\n"
    "1. First reconstruct broken prose and deduplicate/reassemble broken math fragments into clean LaTeX.\n"
    "2. Translate faithfully into idiomatic, natural English while preserving technical terminology and symbols.\n"
    "3. Output clean Markdown directly: use $...$ for inline math, $$...$$ for display equations, and `...` for code identifiers.\n"
    "4. Output ONLY the final translated Markdown—no preamble, no explanations, and do not wrap the entire output in a ```markdown fence.";

const char *kPromptGeneralEn2Zh =
    "你是专业的中文翻译助手。请将用户输入流畅、准确地翻译为自然中文，自动合并复制产生的多余断行，"
    "保留原有段落、列表、加粗、代码与数学公式（使用 Markdown 与 $...$/$$...$$ 表示）。"
    "只输出最终译文，不要附加解释或寒暄，也不要用 ```markdown 包裹整段译文。";

const char *kPromptGeneralZh2En =
    "You are a professional English translator. Translate the user's text into smooth, idiomatic English, "
    "fixing stray line breaks while preserving paragraphs, lists, emphasis, code, and LaTeX math ($...$ / $$...$$) in clean Markdown. "
    "Output only the translation without explanations or outer ```markdown fences.";

} // namespace

OpenAIEngine::OpenAIEngine() {
    setAPI();
}

QString OpenAIEngine::buildSystemPrompt(const QString &src, const QString &preset, const QString &customPrompt) {
    const bool en2zh = (src == QStringLiteral("en"));
    const QString mode = preset.trimmed().toLower();
    if (mode == QStringLiteral("custom") && !customPrompt.trimmed().isEmpty())
        return customPrompt.trimmed();
    if (mode == QStringLiteral("general"))
        return QString::fromUtf8(en2zh ? kPromptGeneralEn2Zh : kPromptGeneralZh2En);
    return QString::fromUtf8(en2zh ? kPromptWebAcademicEn2Zh : kPromptWebAcademicZh2En);
}

TranslationReply *OpenAIEngine::translate(const QString &text, const QString &src, const QString &, bool stream) {
    const QString prompt = buildSystemPrompt(
        src,
        QString::fromStdString(Settings::OPENAI_PROMPT_PRESET),
        QString::fromStdString(Settings::OPENAI_CUSTOM_PROMPT));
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
