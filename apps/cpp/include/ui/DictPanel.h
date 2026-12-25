#ifndef NOT_POWERFUL_TRANSLATOR_DICTPANEL_H
#define NOT_POWERFUL_TRANSLATOR_DICTPANEL_H

#include "core/DictEngine.h"
#include "core/engines/OpenAIEngine.h"

#include <QElapsedTimer>
#include <QHash>
#include <QPoint>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <memory>

class QFrame;
class QLabel;
class QLayout;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QProcess;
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
        const QString &fontFamily,
        bool includeMetaHeader = true);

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
    void onPronunciationReady(const QString &word, int type, const QByteArray &audioBytes);
    void onPronunciationFailed(const QString &word, int type, const QString &error);
    void triggerLookup();
    void requestAiDetail(bool autoFallback = false);
    void copyResult();

private:
    void buildUi();
    void beginDrag(const QPoint &globalPos);
    void updateMetaHeader();
    void playPronunciation(const QString &word, int type);
    void playVoiceFile(const QString &filePath, int type);
    void stopVoicePlayback();
    void setVoiceButtonPlaying(int type);
    void clearLayoutItems(QLayout *layout);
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
    QElapsedTimer dragTimer_;
    bool hasSummoned_ = false;
    bool hasDragged_ = false;
    QString fontFamily_;

    QFrame *card_ = nullptr;
    QWidget *topBarWidget_ = nullptr;
    QLabel *badgeLabel_ = nullptr;
    QLineEdit *searchInput_ = nullptr;
    QPushButton *aiBtn_ = nullptr;
    QPushButton *copyBtn_ = nullptr;
    QPushButton *pinBtn_ = nullptr;
    QListWidget *suggestList_ = nullptr;

    QFrame *metaHeader_ = nullptr;
    QLabel *headwordLabel_ = nullptr;
    QLabel *sourceLabel_ = nullptr;
    QWidget *phoneticRow_ = nullptr;
    QLayout *phoneticLayout_ = nullptr;
    QPointer<QPushButton> ukVoiceBtn_;
    QPointer<QPushButton> usVoiceBtn_;
    QWidget *examRow_ = nullptr;
    QLayout *examLayout_ = nullptr;

    QTextBrowser *resultView_ = nullptr;

    QTemporaryDir voiceCacheDir_;
    QHash<QString, QString> voiceCache_;
    int voiceFileSeq_ = 0;
    QPointer<QProcess> voiceProcess_;
    QTimer voiceUiResetTimer_;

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
