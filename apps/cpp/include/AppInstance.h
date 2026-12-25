#ifndef NOT_POWERFUL_TRANSLATOR_APPINSTANCE_H
#define NOT_POWERFUL_TRANSLATOR_APPINSTANCE_H

#include <QObject>
#include <QString>

class QLocalServer;

class AppInstance : public QObject {
    Q_OBJECT
public:
    explicit AppInstance(QObject *parent = nullptr);
    ~AppInstance() override;

    static QString serverName();
    static bool trySendCommand(const QString &cmd, const QString &text = {});
    static QString readSystemSelection(bool fallbackToClipboard = true);
    static bool shouldTranslateEn2Zh(const QString &text);
    static QByteArray encodeCommand(const QString &cmd, const QString &text);
    static bool decodeCommand(const QByteArray &payload, QString &cmdOut, QString &textOut);

    bool startListening();
    void stopListening();

signals:
    void commandReceived(const QString &cmd, const QString &text);

private slots:
    void onNewConnection();

private:
    QLocalServer *server_ = nullptr;
};

#endif // NOT_POWERFUL_TRANSLATOR_APPINSTANCE_H
