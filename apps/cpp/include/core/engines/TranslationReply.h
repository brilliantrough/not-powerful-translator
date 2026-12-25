#ifndef NOT_POWERFUL_TRANSLATOR_TRANSLATIONREPLY_H
#define NOT_POWERFUL_TRANSLATOR_TRANSLATIONREPLY_H

#include <QJsonDocument>
#include <QByteArrayList>
#include <QPointer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <functional>

class TranslationReply : public QObject {
    Q_OBJECT
public:
    using Parser = std::function<QString(const QJsonDocument &)>;
    TranslationReply(QNetworkAccessManager *manager, const QNetworkRequest &request,
                     bool post, const QByteArray &body, Parser parser,
                     bool stream = false, int attempts = 1);
    ~TranslationReply() override;
    void cancel();

signals:
    void text(const QString &delta);
    void finished(const QString &result, const QString &status);

private:
    void start();
    void read(bool final = false);
    void receiveEvent(const QByteArray &event);
    void onFinished();
    void append(const QString &text);
    void finish(const QString &status);
    void release();

    QNetworkAccessManager *manager;
    QNetworkRequest request;
    QPointer<QNetworkReply> reply;
    bool post;
    QByteArray body;
    Parser parser;
    bool stream;
    int attempts;
    int attempt = 0;
    bool stopped = false;
    bool isSse = false;
    bool streamComplete = false;
    bool firstLine = true;
    QByteArray buffer;
    QList<QByteArray> eventData;
    QString result;
};

#endif
