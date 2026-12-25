#include "core/DictEngine.h"

#include "core/engines/BasicEngine.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

namespace {

QString stripHtmlTags(const QString &raw) {
    static const QRegularExpression tagRe(QStringLiteral("<[^>]+>"));
    static const QRegularExpression spaceRe(QStringLiteral("\\s+"));
    QString clean = raw;
    clean.remove(tagRe);
    clean.replace(spaceRe, QStringLiteral(" "));
    return clean.trimmed();
}

void splitPosMeaning(const QString &raw, QString &posOut, QString &meaningOut) {
    static const QRegularExpression posRe(
        QStringLiteral("^((?:n|v|vt|vi|adj|adv|prep|conj|pron|art|int|num|abbr|aux)\\.(?:/(?:n|v|vt|vi|adj|adv|prep|conj|pron|art|int|num|abbr|aux)\\.)*)\\s*(.+)$"));
    const QString text = raw.trimmed();
    const auto match = posRe.match(text);
    if (match.hasMatch()) {
        posOut = match.captured(1);
        meaningOut = match.captured(2).trimmed();
    } else {
        posOut.clear();
        meaningOut = text;
    }
}

void parseEnglishWord(const QJsonObject &ecWord, DictEntry &entry) {
    if (const QString rf = ecWord.value(QStringLiteral("return-phrase")).toString().trimmed(); !rf.isEmpty())
        entry.headword = rf;
    entry.ukPhonetic = ecWord.value(QStringLiteral("ukphone")).toString().trimmed();
    entry.usPhonetic = ecWord.value(QStringLiteral("usphone")).toString().trimmed();
    if (entry.ukPhonetic.isEmpty() && entry.usPhonetic.isEmpty())
        entry.usPhonetic = ecWord.value(QStringLiteral("phone")).toString().trimmed();

    const QJsonArray trs = ecWord.value(QStringLiteral("trs")).toArray();
    for (const QJsonValue &trVal : trs) {
        const QJsonObject trObj = trVal.toObject();
        QString pos = trObj.value(QStringLiteral("pos")).toString().trimmed();
        QString text = trObj.value(QStringLiteral("tran")).toString().trimmed();
        if (text.isEmpty()) {
            const QJsonArray nestedTr = trObj.value(QStringLiteral("tr")).toArray();
            if (!nestedTr.isEmpty()) {
                const QJsonArray lArray = nestedTr.first().toObject().value(QStringLiteral("l")).toObject().value(QStringLiteral("i")).toArray();
                QStringList parts;
                for (const QJsonValue &iv : lArray) {
                    if (iv.isString() && !iv.toString().trimmed().isEmpty())
                        parts << iv.toString().trimmed();
                }
                text = parts.join(QStringLiteral(" "));
            }
        }
        if (text.isEmpty())
            continue;
        if (pos.isEmpty()) {
            QString parsedPos;
            QString parsedMeaning;
            splitPosMeaning(text, parsedPos, parsedMeaning);
            entry.senses.push_back({parsedPos, parsedMeaning});
        } else {
            entry.senses.push_back({pos, text});
        }
    }
}

void parseChineseWord(const QJsonObject &ceWord, DictEntry &entry) {
    if (const QString rf = ceWord.value(QStringLiteral("return-phrase")).toString().trimmed(); !rf.isEmpty())
        entry.headword = rf;
    if (entry.usPhonetic.isEmpty())
        entry.usPhonetic = ceWord.value(QStringLiteral("phone")).toString().trimmed();

    const QJsonArray trs = ceWord.value(QStringLiteral("trs")).toArray();
    for (const QJsonValue &trVal : trs) {
        const QJsonObject trObj = trVal.toObject();
        QString text = trObj.value(QStringLiteral("voice")).toString().trimmed();
        if (text.isEmpty())
            text = trObj.value(QStringLiteral("#text")).toString().trimmed();
        if (text.isEmpty()) {
            const QJsonArray nested = trObj.value(QStringLiteral("tr")).toArray();
            if (!nested.isEmpty()) {
                const QJsonArray iArr = nested.first().toObject().value(QStringLiteral("l")).toObject().value(QStringLiteral("i")).toArray();
                QStringList words;
                for (const QJsonValue &item : iArr) {
                    if (item.isObject()) {
                        const QString w = item.toObject().value(QStringLiteral("#text")).toString().trimmed();
                        if (!w.isEmpty())
                            words << w;
                    } else if (item.isString() && !item.toString().trimmed().isEmpty()) {
                        words << item.toString().trimmed();
                    }
                }
                text = words.join(QStringLiteral(" "));
            }
        }
        if (!text.isEmpty())
            entry.senses.push_back({QString(), text});
    }
}

} // namespace

YoudaoDictEngine::YoudaoDictEngine(QObject *parent) : QObject(parent), network_(this) {
    applyProxy();
}

YoudaoDictEngine::~YoudaoDictEngine() {
    cancelAll();
}

void YoudaoDictEngine::applyProxy() {
    network_.setProxy(BasicEngine::proxy_flag
        ? QNetworkProxy(QNetworkProxy::HttpProxy, QString::fromStdString(BasicEngine::proxy_address), BasicEngine::proxy_port)
        : QNetworkProxy());
}

QString YoudaoDictEngine::aiDictSystemPrompt() {
    return QStringLiteral(
        "你是一本简洁准确的英汉/汉英双语词典与语言顾问。请针对用户输入的单词或短语，用清晰的中文直接输出：\n"
        "1. 核心释义（按词性分条，简明扼要）\n"
        "2. 常见搭配与用法辨析（2-3 条）\n"
        "3. 地道例句（2 句，附中文翻译）\n"
        "不要寒暄，不要重复提问。");
}

DictEntry YoudaoDictEngine::parseYoudaoPayload(const QByteArray &rawBytes, const QString &query) {
    DictEntry entry;
    entry.query = query.trimmed();
    entry.headword = entry.query;

    const QJsonDocument doc = QJsonDocument::fromJson(rawBytes);
    if (!doc.isObject())
        return entry;
    const QJsonObject root = doc.object();

    // 1. 英汉词典（ec）
    const QJsonObject ec = root.value(QStringLiteral("ec")).toObject();
    const QJsonArray examTypes = ec.value(QStringLiteral("exam_type")).toArray();
    for (const QJsonValue &ev : examTypes) {
        if (ev.isString() && !ev.toString().trimmed().isEmpty())
            entry.examTypes << ev.toString().trimmed();
    }
    const QJsonValue ecWordVal = ec.value(QStringLiteral("word"));
    if (ecWordVal.isObject()) {
        parseEnglishWord(ecWordVal.toObject(), entry);
    } else if (ecWordVal.isArray() && !ecWordVal.toArray().isEmpty()) {
        parseEnglishWord(ecWordVal.toArray().first().toObject(), entry);
    }

    // 2. 汉英词典（ce）
    if (entry.senses.isEmpty()) {
        const QJsonObject ce = root.value(QStringLiteral("ce")).toObject();
        const QJsonValue ceWordVal = ce.value(QStringLiteral("word"));
        if (ceWordVal.isObject()) {
            parseChineseWord(ceWordVal.toObject(), entry);
        } else if (ceWordVal.isArray() && !ceWordVal.toArray().isEmpty()) {
            parseChineseWord(ceWordVal.toArray().first().toObject(), entry);
        }
    }

    // 3. 简明 / 网络释义兜底（simple / web_trans）
    if (entry.senses.isEmpty()) {
        const QJsonArray webTrans = root.value(QStringLiteral("web_trans")).toObject().value(QStringLiteral("web-translation")).toArray();
        for (const QJsonValue &itemVal : webTrans) {
            const QJsonObject item = itemVal.toObject();
            const QString key = item.value(QStringLiteral("key")).toString().trimmed();
            const QJsonArray trans = item.value(QStringLiteral("trans")).toArray();
            QStringList vals;
            for (const QJsonValue &tv : trans) {
                const QString v = tv.toObject().value(QStringLiteral("value")).toString().trimmed();
                if (!v.isEmpty())
                    vals << v;
            }
            if (!vals.isEmpty()) {
                entry.senses.push_back({QStringLiteral("网络"), key.isEmpty() ? vals.join(QStringLiteral("；")) : QStringLiteral("%1：%2").arg(key, vals.join(QStringLiteral("；")))});
                if (entry.senses.size() >= 4)
                    break;
            }
        }
    }

    // 4. 常用短语（phrs）
    const QJsonArray phrs = root.value(QStringLiteral("phrs")).toObject().value(QStringLiteral("phrs")).toArray();
    for (const QJsonValue &pv : phrs) {
        const QJsonObject po = pv.toObject();
        const QString hw = po.value(QStringLiteral("headword")).toString().trimmed();
        const QString tr = po.value(QStringLiteral("translation")).toString().trimmed();
        if (!hw.isEmpty() && !tr.isEmpty()) {
            entry.phrases.push_back({hw, tr});
            if (entry.phrases.size() >= 5)
                break;
        }
    }

    // 5. 双语例句（blng_sents_part）
    const QJsonArray sents = root.value(QStringLiteral("blng_sents_part")).toObject().value(QStringLiteral("sentence-pair")).toArray();
    for (const QJsonValue &sv : sents) {
        const QJsonObject so = sv.toObject();
        const QString src = stripHtmlTags(so.value(QStringLiteral("sentence")).toString());
        const QString dst = stripHtmlTags(so.value(QStringLiteral("sentence-translation")).toString());
        if (!src.isEmpty() && !dst.isEmpty()) {
            entry.examples.push_back({src, dst});
            if (entry.examples.size() >= 3)
                break;
        }
    }

    entry.found = entry.hasContent();
    return entry;
}

QVector<DictSuggestion> YoudaoDictEngine::parseSuggestPayload(const QByteArray &rawBytes) {
    QVector<DictSuggestion> result;
    const QJsonDocument doc = QJsonDocument::fromJson(rawBytes);
    if (!doc.isObject())
        return result;
    const QJsonArray entries = doc.object().value(QStringLiteral("data")).toObject().value(QStringLiteral("entries")).toArray();
    for (const QJsonValue &val : entries) {
        const QJsonObject obj = val.toObject();
        const QString word = obj.value(QStringLiteral("entry")).toString().trimmed();
        const QString explain = obj.value(QStringLiteral("explain")).toString().trimmed();
        if (!word.isEmpty()) {
            result.push_back({word, explain});
            if (result.size() >= 6)
                break;
        }
    }
    return result;
}

QString YoudaoDictEngine::formatEntryPlainText(const DictEntry &entry, const QString &aiText) {
    QStringList lines;
    if (!entry.headword.isEmpty())
        lines << entry.headword;
    QStringList phones;
    if (!entry.ukPhonetic.isEmpty())
        phones << QStringLiteral("英 /%1/").arg(entry.ukPhonetic);
    if (!entry.usPhonetic.isEmpty())
        phones << QStringLiteral("美 /%1/").arg(entry.usPhonetic);
    if (!phones.isEmpty())
        lines << phones.join(QStringLiteral("  "));
    for (const auto &s : entry.senses)
        lines << (s.pos.isEmpty() ? s.meaning : QStringLiteral("%1 %2").arg(s.pos, s.meaning));
    if (!entry.phrases.isEmpty()) {
        lines << QString() << QStringLiteral("常用短语：");
        for (const auto &p : entry.phrases)
            lines << QStringLiteral("- %1：%2").arg(p.text, p.translation);
    }
    if (!entry.examples.isEmpty()) {
        lines << QString() << QStringLiteral("双语例句：");
        for (const auto &ex : entry.examples) {
            lines << ex.src;
            lines << ex.dst;
        }
    }
    if (!aiText.trimmed().isEmpty()) {
        lines << QString() << QStringLiteral("AI 深化解释：") << aiText.trimmed();
    }
    return lines.join(QStringLiteral("\n")).trimmed();
}

void YoudaoDictEngine::lookup(const QString &word) {
    cancelLookup();
    const QString cleaned = word.trimmed();
    if (cleaned.isEmpty())
        return;
    applyProxy();

    QUrl url(QStringLiteral("https://dict.youdao.com/jsonapi_s"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("doctype"), QStringLiteral("json"));
    q.addQueryItem(QStringLiteral("jsonversion"), QStringLiteral("4"));
    q.addQueryItem(QStringLiteral("q"), cleaned);
    url.setQuery(q);

    QNetworkRequest req(url);
    req.setTransferTimeout(10000);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (NotPowerfulTranslator/3.2)"));

    QNetworkReply *reply = network_.get(req);
    lookupReply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, cleaned] {
        const bool isCurrent = (lookupReply_ == reply);
        if (isCurrent)
            lookupReply_.clear();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray payload = reply->readAll();
        reply->deleteLater();
        if (!isCurrent)
            return;
        if (err == QNetworkReply::OperationCanceledError)
            return;
        if (err != QNetworkReply::NoError) {
            emit lookupFailed(cleaned, QStringLiteral("有道词典查询失败：%1").arg(errStr));
            return;
        }
        emit lookupFinished(parseYoudaoPayload(payload, cleaned));
    });
}

void YoudaoDictEngine::suggest(const QString &prefix) {
    cancelSuggest();
    const QString cleaned = prefix.trimmed();
    if (cleaned.isEmpty())
        return;
    applyProxy();

    QUrl url(QStringLiteral("https://dict.youdao.com/suggest"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("num"), QStringLiteral("6"));
    q.addQueryItem(QStringLiteral("ver"), QStringLiteral("3.0"));
    q.addQueryItem(QStringLiteral("doctype"), QStringLiteral("json"));
    q.addQueryItem(QStringLiteral("cache"), QStringLiteral("false"));
    q.addQueryItem(QStringLiteral("le"), QStringLiteral("en"));
    q.addQueryItem(QStringLiteral("q"), cleaned);
    url.setQuery(q);

    QNetworkRequest req(url);
    req.setTransferTimeout(5000);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (NotPowerfulTranslator/3.2)"));

    QNetworkReply *reply = network_.get(req);
    suggestReply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, cleaned] {
        const bool isCurrent = (suggestReply_ == reply);
        if (isCurrent)
            suggestReply_.clear();
        const auto err = reply->error();
        const QByteArray payload = reply->readAll();
        reply->deleteLater();
        if (!isCurrent || err != QNetworkReply::NoError)
            return;
        emit suggestFinished(cleaned, parseSuggestPayload(payload));
    });
}

QUrl YoudaoDictEngine::buildPronunciationUrl(const QString &word, int type) {
    const QString cleaned = word.trimmed();
    const int voiceType = (type == 1) ? 1 : 2; // 1 = 英式，2 = 美式
    QUrl url(QStringLiteral("https://dict.youdao.com/dictvoice"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("audio"), cleaned);
    q.addQueryItem(QStringLiteral("type"), QString::number(voiceType));
    url.setQuery(q);
    return url;
}

void YoudaoDictEngine::fetchPronunciation(const QString &word, int type) {
    cancelPronunciation();
    const QString cleaned = word.trimmed();
    if (cleaned.isEmpty())
        return;
    const int voiceType = (type == 1) ? 1 : 2;
    applyProxy();

    QNetworkRequest req(buildPronunciationUrl(cleaned, voiceType));
    req.setTransferTimeout(8000);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (NotPowerfulTranslator/3.2)"));

    QNetworkReply *reply = network_.get(req);
    voiceReply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, cleaned, voiceType] {
        const bool isCurrent = (voiceReply_ == reply);
        if (isCurrent)
            voiceReply_.clear();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
        const QByteArray audioBytes = reply->readAll();
        reply->deleteLater();

        if (!isCurrent || err == QNetworkReply::OperationCanceledError)
            return;
        if (err != QNetworkReply::NoError || (httpStatus != 0 && httpStatus != 200)) {
            emit pronunciationFailed(cleaned, voiceType, QStringLiteral("获取发音失败：%1").arg(errStr));
            return;
        }
        constexpr qsizetype kMaxVoiceBytes = 2 * 1024 * 1024;
        const bool contentOk = contentType.isEmpty()
            || contentType.startsWith(QStringLiteral("audio/"))
            || contentType.startsWith(QStringLiteral("application/octet-stream"));
        if (audioBytes.isEmpty() || audioBytes.size() > kMaxVoiceBytes || !contentOk) {
            emit pronunciationFailed(cleaned, voiceType, QStringLiteral("未获取到有效音频"));
            return;
        }
        emit pronunciationReady(cleaned, voiceType, audioBytes);
    });
}

void YoudaoDictEngine::cancelLookup() {
    if (lookupReply_) {
        auto *r = lookupReply_.data();
        lookupReply_.clear();
        r->abort();
    }
}

void YoudaoDictEngine::cancelSuggest() {
    if (suggestReply_) {
        auto *r = suggestReply_.data();
        suggestReply_.clear();
        r->abort();
    }
}

void YoudaoDictEngine::cancelPronunciation() {
    if (voiceReply_) {
        auto *r = voiceReply_.data();
        voiceReply_.clear();
        r->abort();
    }
}

void YoudaoDictEngine::cancelAll() {
    cancelLookup();
    cancelSuggest();
    cancelPronunciation();
}
