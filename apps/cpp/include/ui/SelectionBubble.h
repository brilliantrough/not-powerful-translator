#ifndef NOT_POWERFUL_TRANSLATOR_SELECTIONBUBBLE_H
#define NOT_POWERFUL_TRANSLATOR_SELECTIONBUBBLE_H

#include <QPoint>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <memory>

class QPushButton;
class QTemporaryFile;

class SelectionBubble : public QWidget {
    Q_OBJECT
public:
    explicit SelectionBubble(QWidget *parent = nullptr);
    ~SelectionBubble() override;

    void showAt(const QString &text, const QPoint &cursorGlobalPos);
    void dismiss();

    // 线程安全：供 Windows 划词后台线程判断是否应抑制点击触发
    bool shouldSuppressMouse(int x, int y) const;

signals:
    void translateRequested(const QString &text);
    void dictRequested(const QString &text);

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
#endif

private:
    void presentNow();
    void pollOutsideClick();
    void ensureWaylandPlacerInstalled();
    void ensureKWinNoFocusRule();
    void teardownWaylandPlacer();
    void syncBoundsState(bool visibleOverride);
    void syncBoundsState();

    QPushButton *translateBtn_ = nullptr;
    QPushButton *dictBtn_ = nullptr;
    QTimer autoHideTimer_;
    QTimer remapTimer_;
    QTimer outsideClickTimer_;
    QString pendingText_;
    bool isWayland_ = false;
    bool hovered_ = false;
    bool seenAllButtonsUp_ = false;
#ifndef Q_OS_WIN
    bool kwinPlacerAttempted_ = false;
    bool kwinPlacerLoaded_ = false;
    std::unique_ptr<QTemporaryFile> kwinScriptFile_;
#endif

    std::atomic<bool> visibleAtomic_{false};
    std::atomic<int> leftAtomic_{0};
    std::atomic<int> topAtomic_{0};
    std::atomic<int> rightAtomic_{0};
    std::atomic<int> bottomAtomic_{0};
};

#endif // NOT_POWERFUL_TRANSLATOR_SELECTIONBUBBLE_H
