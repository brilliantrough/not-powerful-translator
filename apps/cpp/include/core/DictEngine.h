#ifndef NOT_POWERFUL_TRANSLATOR_DICTENGINE_H
#define NOT_POWERFUL_TRANSLATOR_DICTENGINE_H

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

class QNetworkReply;

struct DictSense {
    QString pos;
    QString meaning;
};

struct DictPhrase {
    QString text;
    QString translation;
};

struct DictExample {
    QString src;
    QString dst;
};

struct DictSuggestion {
    QString word;
    QString explain;
};

struct DictEntry {
    QString query;
    QString headword;
    QString ukPhonetic;
    QString usPhonetic;
    QVector<DictSense> senses;
    QStringList examTypes;
    QVector<DictPhrase> phrases;
    QVector<DictExample> examples;
    QString source = QStringLiteral("有道词典");
    bool found = false;

    bool hasContent() const {
        return !senses.isEmpty() || !phrases.isEmpty() || !examples.isEmpty();
    }
};

class YoudaoDictEngine : public QObject {
    Q_OBJECT
public:
    explicit YoudaoDictEngine(QObject *parent = nullptr);
    ~YoudaoDictEngine() override;

    static DictEntry parseYoudaoPayload(const QByteArray &rawBytes, const QString &query);
    static QVector<DictSuggestion> parseSuggestPayload(const QByteArray &rawBytes);
    static QString formatEntryPlainText(const DictEntry &entry, const QString &aiText = {});
    static QString aiDictSystemPrompt();
    static QUrl buildPronunciationUrl(const QString &word, int type);

    void applyProxy();
    void lookup(const QString &word);
    void suggest(const QString &prefix);
    void fetchPronunciation(const QString &word, int type);
    void cancelLookup();
    void cancelSuggest();
    void cancelPronunciation();
    void cancelAll();

signals:
    void lookupFinished(const DictEntry &entry);
    void lookupFailed(const QString &query, const QString &error);
    void suggestFinished(const QString &prefix, const QVector<DictSuggestion> &items);
    void pronunciationReady(const QString &word, int type, const QByteArray &audioBytes);
    void pronunciationFailed(const QString &word, int type, const QString &error);

private:
    QNetworkAccessManager network_;
    QPointer<QNetworkReply> lookupReply_;
    QPointer<QNetworkReply> suggestReply_;
    QPointer<QNetworkReply> voiceReply_;
};

#endif // NOT_POWERFUL_TRANSLATOR_DICTENGINE_H
