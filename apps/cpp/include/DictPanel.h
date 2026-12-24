#ifndef NOT_POWERFUL_TRANSLATOR_DICTPANEL_H
#define NOT_POWERFUL_TRANSLATOR_DICTPANEL_H

#include "DictEngine.h"
#include "TransEngine/OpenAIEngine.h"

#include <QElapsedTimer>
#include <QPoint>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <memory>

class QFrame;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QTextBrowser;

class DictPanel : public QWidget {
    Q_OBJECT
public:
    explicit DictPanel(std::shared_ptr<OpenAIEngine> openaiEngine, QWidget *parent = nullptr);
    ~DictPanel() override;

    static QString renderDictCardHtml(
        const DictEntry *entry,
        const QString &dictStatus,
        const QString &aiText,
        const QString &aiStatus,
        const QString &fontFamily);

    void summon(const QString &initialQuery = {});
    void dismiss();
    void shutdown();
    void applySettings();

    // 线程安全：供 Windows 划词后台线程判断是否应抑制点击触发
    bool shouldSuppressMouse(int x, int y) const;

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void changeEvent(QEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private slots:
    void onTextChanged(const QString &text);
    void fireSuggest();
    void onSuggestReady(const QString &prefix, const QVector<DictSuggestion> &items);
    void onSuggestionPicked(QListWidgetItem *item);
    void onLookupDone(const DictEntry &entry);
    void onLookupFailed(const QString &query, const QString &error);
    void triggerLookup();
    void requestAiDetail(bool autoFallback = false);
    void copyResult();

private:
    void buildUi();
    void syncBoundsState(bool visibleOverride, bool activeOverride);
    void syncBoundsState();
    void renderCard();
    void updatePanelHeight();
    void cancelAi();

    std::shared_ptr<OpenAIEngine> openaiEngine_;
    YoudaoDictEngine *dictEngine_ = nullptr;
    QPointer<TranslationReply> aiReply_;
    QTimer suggestTimer_;
    QElapsedTimer summonTimer_;
    bool hasSummoned_ = false;
    QString fontFamily_;

    QFrame *card_ = nullptr;
    QLineEdit *searchInput_ = nullptr;
    QPushButton *aiBtn_ = nullptr;
    QPushButton *copyBtn_ = nullptr;
    QPushButton *pinBtn_ = nullptr;
    QListWidget *suggestList_ = nullptr;
    QTextBrowser *resultView_ = nullptr;

    QString currentQuery_;
    bool hasEntry_ = false;
    DictEntry currentEntry_;
    QString dictStatus_;
    QString aiText_;
    QString aiStatus_;

    bool dragging_ = false;
    QPoint dragOffset_;

    std::atomic<bool> visibleAtomic_{false};
    std::atomic<bool> activeAtomic_{false};
    std::atomic<int> leftAtomic_{0};
    std::atomic<int> topAtomic_{0};
    std::atomic<int> rightAtomic_{0};
    std::atomic<int> bottomAtomic_{0};
};

#endif // NOT_POWERFUL_TRANSLATOR_DICTPANEL_H
