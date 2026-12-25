#ifndef NOT_POWERFUL_TRANSLATOR_GLOBALHOTKEY_H
#define NOT_POWERFUL_TRANSLATOR_GLOBALHOTKEY_H

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QString>

class GlobalHotkey : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit GlobalHotkey(int id = 1, QObject *parent = nullptr);
    ~GlobalHotkey() override;

    bool registerShortcut(const QString &shortcut);
    void unregister();
    bool isRegistered() const { return registered_; }
    QString currentShortcut() const { return shortcut_; }

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

signals:
    void activated();

private:
    int id_ = 1;
    bool registered_ = false;
    QString shortcut_;
};

#endif // NOT_POWERFUL_TRANSLATOR_GLOBALHOTKEY_H
