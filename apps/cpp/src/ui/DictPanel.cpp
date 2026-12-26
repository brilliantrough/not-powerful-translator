#include "ui/DictPanel.h"

#include "core/MarkdownRenderer.h"
#include "app/Settings.h"
#include "ui/UiTheme.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QStandardPaths>
#include <QStyle>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#include <mmsystem.h>
#endif

namespace {

constexpr int kPanelWidth = 660;
constexpr int kMaxVoiceCacheEntries = 64;

bool hasAsciiLetters(const QString &text) {
    for (const QChar ch : text) {
        const ushort code = ch.unicode();
        if ((code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z'))
            return true;
    }
    return false;
}

// 轻量自动换行流式布局，用于音标与考试等级独立胶囊标签
class FlowLayout final : public QLayout {
public:
    explicit FlowLayout(QWidget *parent = nullptr, int hSpacing = 6, int vSpacing = 6)
        : QLayout(parent), hSpace_(hSpacing), vSpace_(vSpacing) {
        setContentsMargins(0, 0, 0, 0);
    }

    ~FlowLayout() override {
        while (auto *item = takeAt(0))
            delete item;
    }

    void addItem(QLayoutItem *item) override { items_.append(item); }
    int count() const override { return items_.size(); }
    QLayoutItem *itemAt(int index) const override { return items_.value(index); }
    QLayoutItem *takeAt(int index) override {
        return (index >= 0 && index < items_.size()) ? items_.takeAt(index) : nullptr;
    }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override {
        return doLayout(QRect(0, 0, width, 0), true);
    }
    void setGeometry(const QRect &rect) override {
        QLayout::setGeometry(rect);
        doLayout(rect, false);
    }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override {
        QSize size;
        for (const QLayoutItem *item : items_)
            size = size.expandedTo(item->minimumSize());
        const QMargins m = contentsMargins();
        size += QSize(m.left() + m.right(), m.top() + m.bottom());
        return size;
    }

private:
    int doLayout(const QRect &rect, bool testOnly) const {
        const QMargins m = contentsMargins();
        const QRect effective = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
        int x = effective.x();
        int y = effective.y();
        int lineHeight = 0;

        for (QLayoutItem *item : items_) {
            const QSize hint = item->sizeHint();
            int nextX = x + hint.width() + hSpace_;
            if (nextX - hSpace_ > effective.right() + 1 && lineHeight > 0) {
                x = effective.x();
                y += lineHeight + vSpace_;
                nextX = x + hint.width() + hSpace_;
                lineHeight = 0;
            }
            if (!testOnly)
                item->setGeometry(QRect(QPoint(x, y), hint));
            x = nextX;
            lineHeight = std::max(lineHeight, hint.height());
        }
        return y + lineHeight - rect.y() + m.bottom();
    }

    QList<QLayoutItem *> items_;
    int hSpace_;
    int vSpace_;
};

QString buildCardStylesheet() {
    return QStringLiteral(R"QSS(
QFrame#dictCard {
    background-color: #ffffff;
    border: 1px solid #d4d4d8;
    border-radius: 0px;
}
QWidget#dictTopBar {
    background-color: #ffffff;
}
QLabel#dictBadge {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #dbeafe;
    border-radius: 7px;
    padding: 4px 10px;
    font-size: 13px;
    font-weight: 700;
}
QLineEdit#dictInput {
    border: none;
    background: transparent;
    color: #18181b;
    font-size: 16px;
    padding: 6px 4px;
    selection-background-color: #dbeafe;
    selection-color: #18181b;
}
QPushButton#dictActionBtn {
    background-color: #f4f4f5;
    color: #27272a;
    border: 1px solid #e4e4e7;
    border-radius: 7px;
    padding: 6px 11px;
    font-size: 13px;
}
QPushButton#dictActionBtn:hover {
    background-color: #e4e4e7;
    color: #18181b;
}
QPushButton#dictActionBtn:checked {
    background-color: #eff6ff;
    color: #1d4ed8;
    border-color: #93c5fd;
}
QPushButton#dictActionBtn:disabled {
    color: #a1a1aa;
    background-color: #fafafa;
}
QListWidget#dictSuggest {
    border: none;
    border-top: 1px solid #eceef2;
    background-color: #fafafa;
    color: #18181b;
    font-size: 14px;
    outline: none;
    padding: 4px 6px;
}
QListWidget#dictSuggest::item {
    padding: 8px 12px;
    border-radius: 7px;
}
QListWidget#dictSuggest::item:selected,
QListWidget#dictSuggest::item:hover {
    background-color: #eff6ff;
    color: #1d4ed8;
}
QFrame#dictMetaHeader {
    background-color: #fafafa;
    border: none;
    border-top: 1px solid #eceef2;
    border-bottom: 1px solid #eceef2;
}
QLabel#dictHeadword {
    color: #18181b;
    font-size: 22px;
    font-weight: 700;
}
QLabel#dictSourceChip {
    background-color: #f4f4f5;
    color: #71717a;
    border: 1px solid #e4e4e7;
    border-radius: 6px;
    padding: 2px 8px;
    font-size: 11px;
}
QPushButton#dictPhoneticBtn {
    background-color: #ffffff;
    color: #27272a;
    border: 1px solid #e4e4e7;
    border-radius: 6px;
    padding: 3px 10px;
    font-size: 12px;
}
QPushButton#dictPhoneticBtn:hover {
    background-color: #eff6ff;
    color: #1d4ed8;
    border-color: #93c5fd;
}
QPushButton#dictPhoneticBtn[playing="true"] {
    background-color: #dbeafe;
    color: #1d4ed8;
    border-color: #60a5fa;
}
QLabel#dictExamPill {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #bfdbfe;
    border-radius: 6px;
    padding: 2px 9px;
    font-size: 12px;
    font-weight: 600;
}
QTextBrowser#dictResult {
    border: none;
    background-color: #ffffff;
    color: #18181b;
    padding: 12px 18px 16px 18px;
    border-radius: 0px;
}
QTextBrowser#dictResult[hasMetaHeader="false"] {
    border-top: 1px solid #eceef2;
}
)QSS");
}

} // namespace

DictPanel::DictPanel(std::shared_ptr<OpenAIEngine> openaiEngine, QWidget *parent)
    : QWidget(parent), openaiEngine_(std::move(openaiEngine)), fontFamily_(UiTheme::resolveUiFontFamily()) {
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setFixedWidth(kPanelWidth);

    dictEngine_ = new YoudaoDictEngine(this);
    connect(dictEngine_, &YoudaoDictEngine::lookupFinished, this, &DictPanel::onLookupDone);
    connect(dictEngine_, &YoudaoDictEngine::lookupFailed, this, &DictPanel::onLookupFailed);
    connect(dictEngine_, &YoudaoDictEngine::suggestFinished, this, &DictPanel::onSuggestReady);
    connect(dictEngine_, &YoudaoDictEngine::pronunciationReady, this, &DictPanel::onPronunciationReady);
    connect(dictEngine_, &YoudaoDictEngine::pronunciationFailed, this, &DictPanel::onPronunciationFailed);

    suggestTimer_.setSingleShot(true);
    suggestTimer_.setInterval(180);
    connect(&suggestTimer_, &QTimer::timeout, this, &DictPanel::fireSuggest);

    voiceUiResetTimer_.setSingleShot(true);
    connect(&voiceUiResetTimer_, &QTimer::timeout, this, [this] { setVoiceButtonPlaying(0); });

    buildUi();
    setStyleSheet(buildCardStylesheet());
    updatePanelHeight();
}

DictPanel::~DictPanel() {
    shutdown();
}

void DictPanel::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    card_ = new QFrame(this);
    card_->setObjectName(QStringLiteral("dictCard"));

    auto *cardLayout = new QVBoxLayout(card_);
    cardLayout->setContentsMargins(0, 0, 0, 0);
    cardLayout->setSpacing(0);

    topBarWidget_ = new QWidget(card_);
    topBarWidget_->setObjectName(QStringLiteral("dictTopBar"));
    topBarWidget_->setCursor(Qt::OpenHandCursor);
    topBarWidget_->installEventFilter(this);

    auto *topBar = new QHBoxLayout(topBarWidget_);
    topBar->setContentsMargins(16, 12, 14, 12);
    topBar->setSpacing(8);

    badgeLabel_ = new QLabel(tr("词典"), topBarWidget_);
    badgeLabel_->setObjectName(QStringLiteral("dictBadge"));
    badgeLabel_->setCursor(Qt::OpenHandCursor);
    badgeLabel_->setToolTip(tr("按住此处或顶栏空白处可拖动查词面板"));
    badgeLabel_->installEventFilter(this);
    topBar->addWidget(badgeLabel_);

    searchInput_ = new QLineEdit(topBarWidget_);
    searchInput_->setObjectName(QStringLiteral("dictInput"));
    searchInput_->setPlaceholderText(tr("输入英文或中文词汇，Enter 查词 · Esc 关闭"));
    searchInput_->setCursor(Qt::IBeamCursor);
    searchInput_->installEventFilter(this);
    connect(searchInput_, &QLineEdit::textChanged, this, &DictPanel::onTextChanged);
    connect(searchInput_, &QLineEdit::returnPressed, this, &DictPanel::triggerLookup);
    topBar->addWidget(searchInput_, 1);

    aiBtn_ = new QPushButton(tr("AI 深化"), topBarWidget_);
    aiBtn_->setObjectName(QStringLiteral("dictActionBtn"));
    aiBtn_->setToolTip(tr("用已配置的 OpenAI 模型补充用法辨析与地道例句"));
    aiBtn_->setCursor(Qt::PointingHandCursor);
    connect(aiBtn_, &QPushButton::clicked, this, [this] { requestAiDetail(false); });
    topBar->addWidget(aiBtn_);

    copyBtn_ = new QPushButton(tr("复制"), topBarWidget_);
    copyBtn_->setObjectName(QStringLiteral("dictActionBtn"));
    copyBtn_->setToolTip(tr("复制当前释义 (Ctrl+Shift+C)"));
    copyBtn_->setCursor(Qt::PointingHandCursor);
    connect(copyBtn_, &QPushButton::clicked, this, &DictPanel::copyResult);
    topBar->addWidget(copyBtn_);

    pinBtn_ = new QPushButton(tr("固定"), topBarWidget_);
    pinBtn_->setObjectName(QStringLiteral("dictActionBtn"));
    pinBtn_->setCheckable(true);
    pinBtn_->setToolTip(tr("固定面板，失焦时不自动隐藏"));
    pinBtn_->setCursor(Qt::PointingHandCursor);
    topBar->addWidget(pinBtn_);

    cardLayout->addWidget(topBarWidget_);

    suggestList_ = new QListWidget(card_);
    suggestList_->setObjectName(QStringLiteral("dictSuggest"));
    suggestList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    suggestList_->setFocusPolicy(Qt::NoFocus);
    connect(suggestList_, &QListWidget::itemClicked, this, &DictPanel::onSuggestionPicked);
    suggestList_->hide();
    cardLayout->addWidget(suggestList_);

    // 原生词头 + 音标胶囊 + 考试等级独立分块胶囊区（规避 QTextDocument 忽略 span padding/margin/radius）
    metaHeader_ = new QFrame(card_);
    metaHeader_->setObjectName(QStringLiteral("dictMetaHeader"));
    metaHeader_->setCursor(Qt::OpenHandCursor);
    metaHeader_->installEventFilter(this);
    auto *metaLayout = new QVBoxLayout(metaHeader_);
    metaLayout->setContentsMargins(18, 12, 18, 12);
    metaLayout->setSpacing(8);

    auto *titleRow = new QHBoxLayout();
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(10);
    headwordLabel_ = new QLabel(metaHeader_);
    headwordLabel_->setObjectName(QStringLiteral("dictHeadword"));
    headwordLabel_->setWordWrap(true);
    headwordLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    headwordLabel_->setCursor(Qt::IBeamCursor);
    titleRow->addWidget(headwordLabel_, 1);

    sourceLabel_ = new QLabel(metaHeader_);
    sourceLabel_->setObjectName(QStringLiteral("dictSourceChip"));
    titleRow->addWidget(sourceLabel_, 0, Qt::AlignTop);
    metaLayout->addLayout(titleRow);

    phoneticRow_ = new QWidget(metaHeader_);
    phoneticLayout_ = new FlowLayout(phoneticRow_, 8, 6);
    phoneticRow_->hide();
    metaLayout->addWidget(phoneticRow_);

    examRow_ = new QWidget(metaHeader_);
    examLayout_ = new FlowLayout(examRow_, 6, 6);
    examRow_->hide();
    metaLayout->addWidget(examRow_);

    metaHeader_->hide();
    cardLayout->addWidget(metaHeader_);

    resultView_ = new QTextBrowser(card_);
    resultView_->setObjectName(QStringLiteral("dictResult"));
    resultView_->setProperty("hasMetaHeader", false);
    resultView_->setOpenLinks(false);
    resultView_->setOpenExternalLinks(false);
    resultView_->setFrameShape(QFrame::NoFrame);
    resultView_->document()->setDefaultFont(UiTheme::makeUiFont(11.0));
    resultView_->hide();
    cardLayout->addWidget(resultView_);

    outer->addWidget(card_);
}

void DictPanel::clearLayoutItems(QLayout *layout) {
    if (!layout)
        return;
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete item;
    }
}

void DictPanel::updateMetaHeader() {
    ukVoiceBtn_.clear();
    usVoiceBtn_.clear();
    clearLayoutItems(phoneticLayout_);
    clearLayoutItems(examLayout_);

    const bool showMeta = hasEntry_ && currentEntry_.found;
    if (!showMeta) {
        metaHeader_->hide();
        resultView_->setProperty("hasMetaHeader", false);
        resultView_->style()->unpolish(resultView_);
        resultView_->style()->polish(resultView_);
        return;
    }

    headwordLabel_->setText(currentEntry_.headword);
    sourceLabel_->setText(currentEntry_.source);
    sourceLabel_->setVisible(!currentEntry_.source.trimmed().isEmpty());

    const QString voiceWord = currentEntry_.headword.trimmed().isEmpty()
        ? currentEntry_.query.trimmed()
        : currentEntry_.headword.trimmed();
    const bool englishEntry = hasAsciiLetters(voiceWord);
    const QIcon speakerIcon(QStringLiteral(":/icon-speaker.svg"));

    auto addVoiceBtn = [&](const QString &label, int voiceType, const QString &tooltip) -> QPushButton * {
        auto *btn = new QPushButton(speakerIcon, label, phoneticRow_);
        btn->setObjectName(QStringLiteral("dictPhoneticBtn"));
        btn->setIconSize(QSize(13, 13));
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(tooltip);
        btn->setProperty("playing", false);
        connect(btn, &QPushButton::clicked, this, [this, voiceWord, voiceType] {
            playPronunciation(voiceWord, voiceType);
        });
        phoneticLayout_->addWidget(btn);
        return btn;
    };

    bool hasPhonetics = false;
    if (!currentEntry_.ukPhonetic.isEmpty()) {
        ukVoiceBtn_ = addVoiceBtn(
            QStringLiteral("英  /%1/").arg(currentEntry_.ukPhonetic),
            1,
            tr("点击播放英式发音"));
        hasPhonetics = true;
    } else if (englishEntry) {
        ukVoiceBtn_ = addVoiceBtn(QStringLiteral("英"), 1, tr("点击播放英式发音"));
        hasPhonetics = true;
    }
    if (!currentEntry_.usPhonetic.isEmpty()) {
        usVoiceBtn_ = addVoiceBtn(
            QStringLiteral("美  /%1/").arg(currentEntry_.usPhonetic),
            2,
            tr("点击播放美式发音"));
        hasPhonetics = true;
    } else if (englishEntry) {
        usVoiceBtn_ = addVoiceBtn(QStringLiteral("美"), 2, tr("点击播放美式发音"));
        hasPhonetics = true;
    }
    phoneticRow_->setVisible(hasPhonetics);

    bool hasExams = false;
    for (int i = 0; i < currentEntry_.examTypes.size() && i < 8; ++i) {
        const QString tag = currentEntry_.examTypes.at(i).trimmed();
        if (tag.isEmpty())
            continue;
        auto *pill = new QLabel(tag, examRow_);
        pill->setObjectName(QStringLiteral("dictExamPill"));
        examLayout_->addWidget(pill);
        hasExams = true;
    }
    examRow_->setVisible(hasExams);

    metaHeader_->show();
    metaHeader_->layout()->activate();
    resultView_->setProperty("hasMetaHeader", true);
    resultView_->style()->unpolish(resultView_);
    resultView_->style()->polish(resultView_);
}

QString DictPanel::renderDictCardHtml(
    const DictEntry *entry,
    const QString &dictStatus,
    const QString &aiText,
    const QString &aiStatus,
    const QString &fontFamily,
    bool includeMetaHeader) {
    const QString fontStack = UiTheme::buildCssFontStack(fontFamily);
    QStringList blocks;

    if (entry && entry->found) {
        if (includeMetaHeader) {
            QStringList meta;
            if (!entry->ukPhonetic.isEmpty()) {
                meta << QStringLiteral("<span style='background:#f4f4f5;color:#27272a;font-size:13px;'>&nbsp;英 /%1/&nbsp;</span>")
                            .arg(entry->ukPhonetic.toHtmlEscaped());
            }
            if (!entry->usPhonetic.isEmpty()) {
                meta << QStringLiteral("<span style='background:#f4f4f5;color:#27272a;font-size:13px;'>&nbsp;美 /%1/&nbsp;</span>")
                            .arg(entry->usPhonetic.toHtmlEscaped());
            }
            for (int i = 0; i < entry->examTypes.size() && i < 8; ++i) {
                meta << QStringLiteral("<span style='background:#eff6ff;color:#1d4ed8;font-size:12px;'>&nbsp;%1&nbsp;</span>")
                            .arg(entry->examTypes.at(i).toHtmlEscaped());
            }

            blocks << QStringLiteral(
                "<div style='margin-bottom:10px;'>"
                "<span style='font-size:24px;font-weight:700;color:#18181b;'>%1</span>"
                "<span style='font-size:12px;color:#71717a;'>&nbsp;&nbsp;%2</span>"
                "</div>").arg(entry->headword.toHtmlEscaped(), entry->source.toHtmlEscaped());

            if (!meta.isEmpty())
                blocks << QStringLiteral("<div style='margin-bottom:14px;line-height:1.9;'>%1</div>").arg(meta.join(QStringLiteral("&nbsp;&nbsp;")));
        }

        if (!entry->senses.isEmpty()) {
            QStringList rows;
            for (const auto &s : entry->senses) {
                const QString posHtml = s.pos.isEmpty()
                    ? QString()
                    : QStringLiteral("<span style='color:#1d4ed8;font-weight:700;font-size:14px;'>%1</span>&nbsp;&nbsp;")
                          .arg(s.pos.toHtmlEscaped());
                rows << QStringLiteral("<div style='margin:6px 0;font-size:15px;line-height:1.7;color:#18181b;'>%1%2</div>")
                            .arg(posHtml, s.meaning.toHtmlEscaped());
            }
            blocks << QStringLiteral("<div style='margin-bottom:12px;'>%1</div>").arg(rows.join(QString()));
        }

        if (!entry->phrases.isEmpty()) {
            QStringList phraseHtml;
            for (const auto &p : entry->phrases) {
                phraseHtml << QStringLiteral(
                    "<div style='margin:5px 0;font-size:14px;line-height:1.65;'>"
                    "<span style='color:#1d4ed8;font-weight:700;'>%1</span>"
                    "<span style='color:#3f3f46;'>&nbsp;—&nbsp;%2</span></div>")
                    .arg(p.text.toHtmlEscaped(), p.translation.toHtmlEscaped());
            }
            blocks << QStringLiteral(
                "<div style='margin-top:12px;padding-top:10px;border-top:1px solid #eceef2;'>"
                "<div style='font-size:12px;font-weight:700;color:#71717a;margin-bottom:6px;'>常用短语</div>%1</div>")
                .arg(phraseHtml.join(QString()));
        }

        if (!entry->examples.isEmpty()) {
            QStringList exHtml;
            for (const auto &ex : entry->examples) {
                exHtml << QStringLiteral(
                    "<div style='margin:7px 0 9px 0;line-height:1.65;'>"
                    "<div style='font-size:14px;color:#18181b;'>%1</div>"
                    "<div style='font-size:13px;color:#52525b;margin-top:2px;'>%2</div></div>")
                    .arg(ex.src.toHtmlEscaped(), ex.dst.toHtmlEscaped());
            }
            blocks << QStringLiteral(
                "<div style='margin-top:12px;padding-top:10px;border-top:1px solid #eceef2;'>"
                "<div style='font-size:12px;font-weight:700;color:#71717a;margin-bottom:6px;'>双语例句</div>%1</div>")
                .arg(exHtml.join(QString()));
        }
    } else if (!dictStatus.isEmpty()) {
        blocks << QStringLiteral("<div style='font-size:14px;color:#52525b;padding:4px 0;'>%1</div>")
                      .arg(dictStatus.toHtmlEscaped());
    }

    if (!aiStatus.isEmpty() || !aiText.isEmpty()) {
        const QString heading = aiStatus.isEmpty() ? QStringLiteral("AI 深化解释") : aiStatus;
        QString bodyHtml;
        if (!aiText.isEmpty()) {
            bodyHtml = QStringLiteral("<div style='font-size:14px;color:#18181b;line-height:1.7;'>%1</div>")
                           .arg(MarkdownRenderer::renderMarkdownFragment(aiText));
        } else {
            bodyHtml = QStringLiteral("<div style='font-size:13px;color:#71717a;'>正在生成…</div>");
        }
        blocks << QStringLiteral(
            "<div style='margin-top:14px;padding:12px 14px;background:#f8fafc;border:1px solid #e2e8f0;'>"
            "<div style='font-size:12px;font-weight:700;color:#1d4ed8;margin-bottom:8px;'>%1</div>%2</div>")
            .arg(heading.toHtmlEscaped(), bodyHtml);
    }

    return QStringLiteral(
        "<html><head><style>"
        "body { font-family: %1; margin: 0; padding: 0; color: #18181b; background: #ffffff; }"
        "%2"
        "</style></head><body>%3</body></html>")
        .arg(fontStack, MarkdownRenderer::sharedStylesheet(), blocks.join(QString()));
}

void DictPanel::applySettings() {
    dictEngine_->applyProxy();
}

void DictPanel::syncBoundsState(bool visibleOverride, bool activeOverride) {
    int left = 0, top = 0, right = 0, bottom = 0;
#ifdef Q_OS_WIN
    RECT rc{};
    if (visibleOverride && GetWindowRect(reinterpret_cast<HWND>(winId()), &rc)) {
        left = rc.left;
        top = rc.top;
        right = rc.right;
        bottom = rc.bottom;
    } else {
        const QRect rect = frameGeometry();
        left = rect.left();
        top = rect.top();
        right = rect.right();
        bottom = rect.bottom();
    }
#else
    const QRect rect = frameGeometry();
    left = rect.left();
    top = rect.top();
    right = rect.right();
    bottom = rect.bottom();
#endif
    leftAtomic_.store(left, std::memory_order_relaxed);
    topAtomic_.store(top, std::memory_order_relaxed);
    rightAtomic_.store(right, std::memory_order_relaxed);
    bottomAtomic_.store(bottom, std::memory_order_relaxed);
    activeAtomic_.store(activeOverride, std::memory_order_relaxed);
    visibleAtomic_.store(visibleOverride, std::memory_order_release);
}

void DictPanel::syncBoundsState() {
    syncBoundsState(isVisible(), isActiveWindow());
}

bool DictPanel::shouldSuppressMouse(int x, int y) const {
    if (!visibleAtomic_.load(std::memory_order_acquire))
        return false;
    if (activeAtomic_.load(std::memory_order_relaxed))
        return true;
    return x >= leftAtomic_.load(std::memory_order_relaxed)
        && x <= rightAtomic_.load(std::memory_order_relaxed)
        && y >= topAtomic_.load(std::memory_order_relaxed)
        && y <= bottomAtomic_.load(std::memory_order_relaxed);
}

void DictPanel::summon(const QString &initialQuery) {
    const QPoint cursorPos = QCursor::pos();
    QScreen *screen = QGuiApplication::screenAt(cursorPos);
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (screen) {
        const QRect avail = screen->availableGeometry();
        const int x = avail.x() + (avail.width() - width()) / 2;
        const int y = avail.y() + std::max(48, static_cast<int>(avail.height() * 0.16));
        move(x, y);
    }

    summonTimer_.restart();
    hasSummoned_ = true;
    show();
    UiTheme::applyWindowsRoundedCorners(this);
    raise();
    activateWindow();
    syncBoundsState(true, true);

    if (!initialQuery.trimmed().isEmpty()) {
        searchInput_->setText(initialQuery.trimmed());
        searchInput_->selectAll();
        triggerLookup();
    } else {
        searchInput_->selectAll();
    }
    searchInput_->setFocus(Qt::ActiveWindowFocusReason);
}

void DictPanel::dismiss() {
    dragging_ = false;
    suggestTimer_.stop();
    stopVoicePlayback();
    dictEngine_->cancelAll();
    cancelAi();
    suggestList_->hide();
    hide();
    syncBoundsState(false, false);
}

void DictPanel::shutdown() {
    dismiss();
}

void DictPanel::setVoiceButtonPlaying(int type) {
    auto updateBtn = [](QPushButton *btn, bool playing) {
        if (!btn)
            return;
        if (btn->property("playing").toBool() != playing) {
            btn->setProperty("playing", playing);
            btn->style()->unpolish(btn);
            btn->style()->polish(btn);
        }
    };
    updateBtn(ukVoiceBtn_.data(), type == 1);
    updateBtn(usVoiceBtn_.data(), type == 2);
}

void DictPanel::stopVoicePlayback() {
    voiceUiResetTimer_.stop();
    setVoiceButtonPlaying(0);
#ifdef Q_OS_WIN
    mciSendStringW(L"close npt_dict_voice", nullptr, 0, nullptr);
#else
    if (voiceProcess_) {
        auto *proc = voiceProcess_.data();
        voiceProcess_.clear();
        disconnect(proc, nullptr, this, nullptr);
        if (proc->state() != QProcess::NotRunning) {
            proc->terminate();
            if (!proc->waitForFinished(150)) {
                proc->kill();
                proc->waitForFinished(150);
            }
        }
        proc->deleteLater();
    }
#endif
}

void DictPanel::playPronunciation(const QString &word, int type) {
    const QString cleaned = word.trimmed();
    if (cleaned.isEmpty())
        return;
    const int voiceType = (type == 1) ? 1 : 2;
    stopVoicePlayback();
    dictEngine_->cancelPronunciation();

    const QString cacheKey = QStringLiteral("%1:%2").arg(voiceType).arg(cleaned.toLower());
    const auto it = voiceCache_.constFind(cacheKey);
    if (it != voiceCache_.constEnd() && QFile::exists(it.value())) {
        playVoiceFile(it.value(), voiceType);
        return;
    }

    setVoiceButtonPlaying(voiceType);
    dictEngine_->fetchPronunciation(cleaned, voiceType);
}

void DictPanel::onPronunciationReady(const QString &word, int type, const QByteArray &audioBytes) {
    if (!isVisible() || audioBytes.isEmpty()) {
        setVoiceButtonPlaying(0);
        return;
    }
    if (!voiceCacheDir_.isValid()) {
        setVoiceButtonPlaying(0);
        return;
    }
    if (voiceCache_.size() >= kMaxVoiceCacheEntries) {
        for (const QString &oldPath : std::as_const(voiceCache_))
            QFile::remove(oldPath);
        voiceCache_.clear();
    }
    const QString filePath = voiceCacheDir_.filePath(QStringLiteral("v%1.mp3").arg(++voiceFileSeq_));
    QFile out(filePath);
    if (!out.open(QIODevice::WriteOnly) || out.write(audioBytes) != audioBytes.size()) {
        out.close();
        QFile::remove(filePath);
        setVoiceButtonPlaying(0);
        return;
    }
    out.close();

    const QString cacheKey = QStringLiteral("%1:%2").arg(type).arg(word.trimmed().toLower());
    voiceCache_.insert(cacheKey, filePath);
    playVoiceFile(filePath, type);
}

void DictPanel::onPronunciationFailed(const QString &, int type, const QString &error) {
    setVoiceButtonPlaying(0);
    if (auto *btn = (type == 1) ? ukVoiceBtn_.data() : usVoiceBtn_.data())
        btn->setToolTip(error);
}

void DictPanel::playVoiceFile(const QString &filePath, int type) {
    stopVoicePlayback();
    setVoiceButtonPlaying(type);
#ifdef Q_OS_WIN
    const QString nativePath = QDir::toNativeSeparators(filePath);
    const QString openCmd = QStringLiteral("open \"%1\" type mpegvideo alias npt_dict_voice").arg(nativePath);
    if (mciSendStringW(reinterpret_cast<const wchar_t *>(openCmd.utf16()), nullptr, 0, nullptr) != 0
        || mciSendStringW(L"play npt_dict_voice", nullptr, 0, nullptr) != 0) {
        mciSendStringW(L"close npt_dict_voice", nullptr, 0, nullptr);
        setVoiceButtonPlaying(0);
        return;
    }
    voiceUiResetTimer_.start(1800);
#else
    struct PlayerSpec {
        const char *bin;
        QStringList args;
    };
    const QList<PlayerSpec> candidates = {
        {"pw-play", {filePath}},
        {"paplay", {filePath}},
        {"ffplay", {QStringLiteral("-nodisp"), QStringLiteral("-autoexit"), QStringLiteral("-loglevel"), QStringLiteral("quiet"), filePath}},
        {"mpg123", {QStringLiteral("-q"), filePath}},
        {"mpv", {QStringLiteral("--no-video"), QStringLiteral("--really-quiet"), filePath}},
        {"gst-play-1.0", {QStringLiteral("--quiet"), filePath}},
    };

    QString exe;
    QStringList args;
    for (const auto &spec : candidates) {
        const QString found = QStandardPaths::findExecutable(QString::fromLatin1(spec.bin));
        if (!found.isEmpty()) {
            exe = found;
            args = spec.args;
            break;
        }
    }
    if (exe.isEmpty()) {
        setVoiceButtonPlaying(0);
        if (auto *btn = (type == 1) ? ukVoiceBtn_.data() : usVoiceBtn_.data())
            btn->setToolTip(tr("未找到系统音频播放器（需 pw-play / paplay / ffplay / mpg123 之一）"));
        return;
    }

    auto *proc = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // 清理打包运行时的 Qt 库路径，避免干扰系统播放器加载系统动态库
    env.remove(QStringLiteral("LD_LIBRARY_PATH"));
    env.remove(QStringLiteral("QT_PLUGIN_PATH"));
    proc->setProcessEnvironment(env);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    voiceProcess_ = proc;

    auto cleanup = [this, proc]() {
        disconnect(proc, nullptr, this, nullptr);
        if (voiceProcess_ == proc) {
            voiceProcess_.clear();
            setVoiceButtonPlaying(0);
        }
        proc->deleteLater();
    };
    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, [cleanup](int, QProcess::ExitStatus) {
        cleanup();
    });
    connect(proc, &QProcess::errorOccurred, this, [cleanup](QProcess::ProcessError) {
        cleanup();
    });
    proc->start(exe, args);
#endif
}

void DictPanel::onTextChanged(const QString &text) {
    const QString cleaned = text.trimmed();
    if (cleaned.isEmpty()) {
        suggestTimer_.stop();
        stopVoicePlayback();
        dictEngine_->cancelAll();
        cancelAi();
        suggestList_->clear();
        suggestList_->hide();
        metaHeader_->hide();
        resultView_->hide();
        hasEntry_ = false;
        currentQuery_.clear();
        dictStatus_.clear();
        aiText_.clear();
        aiStatus_.clear();
        updatePanelHeight();
        return;
    }
    suggestTimer_.start();
}

void DictPanel::fireSuggest() {
    const QString query = searchInput_->text().trimmed();
    if (!query.isEmpty())
        dictEngine_->suggest(query);
}

void DictPanel::onSuggestReady(const QString &prefix, const QVector<DictSuggestion> &items) {
    if (searchInput_->text().trimmed() != prefix || !isVisible())
        return;
    if (items.isEmpty() || prefix == currentQuery_) {
        suggestList_->hide();
        updatePanelHeight();
        return;
    }
    suggestList_->clear();
    for (const auto &item : items) {
        const QString label = item.explain.isEmpty()
            ? item.word
            : QStringLiteral("%1   —   %2").arg(item.word, item.explain);
        auto *listItem = new QListWidgetItem(label);
        listItem->setData(Qt::UserRole, item.word);
        suggestList_->addItem(listItem);
    }
    const int count = std::min<int>(5, items.size());
    suggestList_->setFixedHeight(count * 38 + 12);
    suggestList_->show();
    updatePanelHeight();
}

void DictPanel::onSuggestionPicked(QListWidgetItem *item) {
    if (!item)
        return;
    const QString word = item->data(Qt::UserRole).toString();
    if (word.isEmpty())
        return;
    searchInput_->setText(word);
    triggerLookup();
}

void DictPanel::triggerLookup() {
    const QString query = searchInput_->text().trimmed();
    if (query.isEmpty())
        return;
    suggestTimer_.stop();
    suggestList_->hide();
    stopVoicePlayback();
    dictEngine_->cancelPronunciation();
    cancelAi();
    currentQuery_ = query;
    hasEntry_ = false;
    dictStatus_ = QStringLiteral("正在查询「%1」…").arg(query);
    aiText_.clear();
    aiStatus_.clear();
    renderCard();
    dictEngine_->lookup(query);
}

void DictPanel::onLookupDone(const DictEntry &entry) {
    if (entry.query != currentQuery_)
        return;
    currentEntry_ = entry;
    hasEntry_ = true;
    if (entry.found) {
        dictStatus_.clear();
        renderCard();
        return;
    }
    if (Settings::check_openai_api()) {
        dictStatus_ = tr("词典未收录该词条，已自动使用 OpenAI 补充解释：");
        renderCard();
        requestAiDetail(true);
    } else {
        dictStatus_ = tr("词典未收录「%1」。配置 OpenAI API Key 后可自动使用模型兜底解释。").arg(entry.query);
        renderCard();
    }
}

void DictPanel::onLookupFailed(const QString &query, const QString &error) {
    if (query != currentQuery_)
        return;
    hasEntry_ = false;
    if (Settings::check_openai_api()) {
        dictStatus_ = QStringLiteral("%1，正在尝试使用 OpenAI 兜底…").arg(error);
        renderCard();
        requestAiDetail(true);
    } else {
        dictStatus_ = error;
        renderCard();
    }
}

void DictPanel::requestAiDetail(bool autoFallback) {
    const QString query = searchInput_->text().trimmed();
    if (query.isEmpty())
        return;
    if (!Settings::check_openai_api()) {
        aiText_.clear();
        aiStatus_ = tr("未配置 OpenAI API Key，请先在「统一设置 → 服务与引擎」填写。");
        renderCard();
        return;
    }
    if (query != currentQuery_) {
        suggestTimer_.stop();
        suggestList_->hide();
        dictEngine_->cancelAll();
        currentQuery_ = query;
        hasEntry_ = false;
        dictStatus_.clear();
    }
    cancelAi();
    aiText_.clear();
    aiStatus_ = autoFallback ? tr("AI 兜底释义（生成中…）") : tr("AI 深化解释（生成中…）");
    aiBtn_->setEnabled(false);
    renderCard();

    auto *reply = openaiEngine_->chatWithPrompt(
        YoudaoDictEngine::aiDictSystemPrompt(),
        QStringLiteral("请解释词汇/短语：%1").arg(query),
        true);
    aiReply_ = reply;

    connect(reply, &TranslationReply::text, this, [this, reply](const QString &chunk) {
        if (aiReply_ != reply)
            return;
        aiText_ += chunk;
        renderCard();
    });
    connect(reply, &TranslationReply::finished, this, [this, reply, autoFallback](const QString &, const QString &status) {
        if (aiReply_ != reply)
            return;
        aiReply_.clear();
        aiBtn_->setEnabled(true);
        if (aiText_.trimmed().isEmpty()) {
            aiStatus_ = QStringLiteral("AI 解释失败：%1").arg(status);
        } else {
            aiStatus_ = autoFallback ? tr("AI 兜底释义") : tr("AI 深化解释");
        }
        renderCard();
    });
}

void DictPanel::cancelAi() {
    if (aiReply_) {
        auto *r = aiReply_.data();
        aiReply_.clear();
        r->cancel();
    }
    if (aiBtn_)
        aiBtn_->setEnabled(true);
}

void DictPanel::copyResult() {
    QString text;
    if (hasEntry_ && currentEntry_.found) {
        text = YoudaoDictEngine::formatEntryPlainText(currentEntry_, aiText_);
    } else if (!aiText_.trimmed().isEmpty()) {
        text = aiText_.trimmed();
    }
    if (text.isEmpty())
        return;
    QApplication::clipboard()->setText(text);
    copyBtn_->setText(tr("已复制"));
    QTimer::singleShot(1200, this, [this] {
        if (copyBtn_)
            copyBtn_->setText(tr("复制"));
    });
}

void DictPanel::renderCard() {
    updateMetaHeader();
    const bool usingNativeMeta = metaHeader_->isVisible();
    const QString html = renderDictCardHtml(
        hasEntry_ ? &currentEntry_ : nullptr,
        dictStatus_,
        aiText_,
        aiStatus_,
        fontFamily_,
        !usingNativeMeta);
    resultView_->setHtml(html);
    resultView_->show();
    updatePanelHeight();
    if (auto *bar = resultView_->verticalScrollBar(); bar && aiReply_)
        bar->setValue(bar->maximum());
}

void DictPanel::updatePanelHeight() {
    constexpr int kMaxPanelHeight = 680;
    int height = std::max(58, topBarWidget_->sizeHint().height() + 4);
    if (suggestList_->isVisible())
        height += suggestList_->height();
    if (metaHeader_->isVisible()) {
        const int innerW = kPanelWidth - 2;
        int metaH = metaHeader_->hasHeightForWidth()
            ? metaHeader_->heightForWidth(innerW)
            : metaHeader_->sizeHint().height();
        if (metaH <= 0)
            metaH = metaHeader_->sizeHint().height();
        metaHeader_->setFixedHeight(metaH);
        height += metaH;
    }
    if (resultView_->isVisible()) {
        auto *doc = resultView_->document();
        doc->setTextWidth(kPanelWidth - 44);
        const int docHeight = static_cast<int>(doc->size().height()) + 38;
        const int maxBody = metaHeader_->isVisible() ? 420 : 480;
        const int remaining = std::max(100, kMaxPanelHeight - height);
        const int cap = std::min(maxBody, remaining);
        const int viewHeight = std::clamp(docHeight, std::min(100, cap), cap);
        resultView_->setFixedHeight(viewHeight);
        height += viewHeight;
    }
    setFixedHeight(std::min(kMaxPanelHeight, height));
}

void DictPanel::beginDrag(const QPoint &globalPos) {
    dragTimer_.restart();
    hasDragged_ = true;
    // Wayland 禁止客户端调用 move()，优先交给合成器原生 startSystemMove()（同时兼容 X11 与 Windows）
    if (QWindow *wh = windowHandle(); wh && wh->startSystemMove()) {
        dragging_ = false;
        return;
    }
    dragging_ = true;
    dragOffset_ = globalPos - frameGeometry().topLeft();
}

bool DictPanel::eventFilter(QObject *obj, QEvent *event) {
    if (obj == topBarWidget_ || obj == badgeLabel_ || obj == metaHeader_) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                beginDrag(me->globalPosition().toPoint());
                return true;
            }
        }
        if (event->type() == QEvent::MouseMove && dragging_) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->buttons() & Qt::LeftButton) {
                move(me->globalPosition().toPoint() - dragOffset_);
                return true;
            }
        }
        if (event->type() == QEvent::MouseButtonRelease && dragging_) {
            dragging_ = false;
            return true;
        }
    }

    if (obj == searchInput_ && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        const int key = ke->key();
        const auto mods = ke->modifiers();
        if (key == Qt::Key_Escape) {
            dismiss();
            return true;
        }
        if (key == Qt::Key_Down && suggestList_->isVisible() && suggestList_->count() > 0) {
            const int nxt = (suggestList_->currentRow() + 1) % suggestList_->count();
            suggestList_->setCurrentRow(nxt);
            return true;
        }
        if (key == Qt::Key_Up && suggestList_->isVisible() && suggestList_->count() > 0) {
            const int cur = suggestList_->currentRow();
            const int prev = cur <= 0 ? (suggestList_->count() - 1) : (cur - 1);
            suggestList_->setCurrentRow(prev);
            return true;
        }
        if ((key == Qt::Key_Return || key == Qt::Key_Enter) && suggestList_->isVisible()) {
            if (auto *curItem = suggestList_->currentItem()) {
                onSuggestionPicked(curItem);
                return true;
            }
        }
        if (key == Qt::Key_C && (mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier)) {
            copyResult();
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void DictPanel::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        dismiss();
        return;
    }
    QWidget::keyPressEvent(event);
}

void DictPanel::changeEvent(QEvent *event) {
    if (event->type() == QEvent::ActivationChange) {
        const bool active = isActiveWindow();
        syncBoundsState(isVisible(), active);
        const bool inGracePeriod = dragging_
            || (hasSummoned_ && summonTimer_.elapsed() <= 220)
            || (hasDragged_ && dragTimer_.elapsed() <= 350);
        if (!active && !pinBtn_->isChecked() && !inGracePeriod)
            dismiss();
    }
    QWidget::changeEvent(event);
}

void DictPanel::moveEvent(QMoveEvent *event) {
    QWidget::moveEvent(event);
    syncBoundsState();
}

void DictPanel::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    syncBoundsState();
}

void DictPanel::mousePressEvent(QMouseEvent *event) {
    const QPoint pt = event->position().toPoint();
    const bool inTopBar = topBarWidget_ && topBarWidget_->geometry().contains(pt);
    const bool inMetaHeader = metaHeader_ && metaHeader_->isVisible() && metaHeader_->geometry().contains(pt);
    if (event->button() == Qt::LeftButton && (inTopBar || inMetaHeader)) {
        beginDrag(event->globalPosition().toPoint());
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void DictPanel::mouseMoveEvent(QMouseEvent *event) {
    if (dragging_ && (event->buttons() & Qt::LeftButton))
        move(event->globalPosition().toPoint() - dragOffset_);
    QWidget::mouseMoveEvent(event);
}

void DictPanel::mouseReleaseEvent(QMouseEvent *event) {
    dragging_ = false;
    QWidget::mouseReleaseEvent(event);
}
