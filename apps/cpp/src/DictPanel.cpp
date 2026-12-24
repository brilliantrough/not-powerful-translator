#include "DictPanel.h"

#include "Settings.h"
#include "UiTheme.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

constexpr int kPanelWidth = 660;

QString buildCardStylesheet() {
    return QStringLiteral(R"QSS(
QFrame#dictCard {
    background-color: #ffffff;
    border: 1px solid #d4d4d8;
    border-radius: 0px;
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
QTextBrowser#dictResult {
    border: none;
    border-top: 1px solid #eceef2;
    background-color: #ffffff;
    color: #18181b;
    padding: 12px 18px 16px 18px;
    border-radius: 0px;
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

    suggestTimer_.setSingleShot(true);
    suggestTimer_.setInterval(180);
    connect(&suggestTimer_, &QTimer::timeout, this, &DictPanel::fireSuggest);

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

    auto *topBar = new QHBoxLayout();
    topBar->setContentsMargins(16, 12, 14, 12);
    topBar->setSpacing(8);

    auto *badge = new QLabel(tr("词典"), card_);
    badge->setObjectName(QStringLiteral("dictBadge"));
    topBar->addWidget(badge);

    searchInput_ = new QLineEdit(card_);
    searchInput_->setObjectName(QStringLiteral("dictInput"));
    searchInput_->setPlaceholderText(tr("输入英文或中文词汇，Enter 查词 · Esc 关闭"));
    searchInput_->installEventFilter(this);
    connect(searchInput_, &QLineEdit::textChanged, this, &DictPanel::onTextChanged);
    connect(searchInput_, &QLineEdit::returnPressed, this, &DictPanel::triggerLookup);
    topBar->addWidget(searchInput_, 1);

    aiBtn_ = new QPushButton(tr("AI 深化"), card_);
    aiBtn_->setObjectName(QStringLiteral("dictActionBtn"));
    aiBtn_->setToolTip(tr("用已配置的 OpenAI 模型补充用法辨析与地道例句"));
    aiBtn_->setCursor(Qt::PointingHandCursor);
    connect(aiBtn_, &QPushButton::clicked, this, [this] { requestAiDetail(false); });
    topBar->addWidget(aiBtn_);

    copyBtn_ = new QPushButton(tr("复制"), card_);
    copyBtn_->setObjectName(QStringLiteral("dictActionBtn"));
    copyBtn_->setToolTip(tr("复制当前释义 (Ctrl+Shift+C)"));
    copyBtn_->setCursor(Qt::PointingHandCursor);
    connect(copyBtn_, &QPushButton::clicked, this, &DictPanel::copyResult);
    topBar->addWidget(copyBtn_);

    pinBtn_ = new QPushButton(tr("固定"), card_);
    pinBtn_->setObjectName(QStringLiteral("dictActionBtn"));
    pinBtn_->setCheckable(true);
    pinBtn_->setToolTip(tr("固定面板，失焦时不自动隐藏"));
    pinBtn_->setCursor(Qt::PointingHandCursor);
    topBar->addWidget(pinBtn_);

    cardLayout->addLayout(topBar);

    suggestList_ = new QListWidget(card_);
    suggestList_->setObjectName(QStringLiteral("dictSuggest"));
    suggestList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    suggestList_->setFocusPolicy(Qt::NoFocus);
    connect(suggestList_, &QListWidget::itemClicked, this, &DictPanel::onSuggestionPicked);
    suggestList_->hide();
    cardLayout->addWidget(suggestList_);

    resultView_ = new QTextBrowser(card_);
    resultView_->setObjectName(QStringLiteral("dictResult"));
    resultView_->setOpenExternalLinks(false);
    resultView_->setFrameShape(QFrame::NoFrame);
    resultView_->document()->setDefaultFont(UiTheme::makeUiFont(11.0));
    resultView_->hide();
    cardLayout->addWidget(resultView_);

    outer->addWidget(card_);
}

QString DictPanel::renderDictCardHtml(
    const DictEntry *entry,
    const QString &dictStatus,
    const QString &aiText,
    const QString &aiStatus,
    const QString &fontFamily) {
    const QString fontStack = UiTheme::buildCssFontStack(fontFamily);
    QStringList blocks;

    if (entry && entry->found) {
        QStringList meta;
        if (!entry->ukPhonetic.isEmpty()) {
            meta << QStringLiteral("<span style='background:#f4f4f5;color:#27272a;padding:3px 9px;border-radius:6px;margin-right:8px;font-size:13px;'>英 /%1/</span>")
                        .arg(entry->ukPhonetic.toHtmlEscaped());
        }
        if (!entry->usPhonetic.isEmpty()) {
            meta << QStringLiteral("<span style='background:#f4f4f5;color:#27272a;padding:3px 9px;border-radius:6px;margin-right:8px;font-size:13px;'>美 /%1/</span>")
                        .arg(entry->usPhonetic.toHtmlEscaped());
        }
        for (int i = 0; i < entry->examTypes.size() && i < 4; ++i) {
            meta << QStringLiteral("<span style='background:#eff6ff;color:#1d4ed8;padding:3px 8px;border-radius:6px;margin-right:6px;font-size:12px;'>%1</span>")
                        .arg(entry->examTypes.at(i).toHtmlEscaped());
        }

        blocks << QStringLiteral(
            "<div style='margin-bottom:10px;'>"
            "<span style='font-size:24px;font-weight:700;color:#18181b;'>%1</span>"
            "<span style='font-size:12px;color:#71717a;margin-left:10px;'>%2</span>"
            "</div>").arg(entry->headword.toHtmlEscaped(), entry->source.toHtmlEscaped());

        if (!meta.isEmpty())
            blocks << QStringLiteral("<div style='margin-bottom:14px;line-height:1.9;'>%1</div>").arg(meta.join(QString()));

        if (!entry->senses.isEmpty()) {
            QStringList rows;
            for (const auto &s : entry->senses) {
                const QString posHtml = s.pos.isEmpty()
                    ? QString()
                    : QStringLiteral("<span style='display:inline-block;color:#1d4ed8;font-weight:700;min-width:44px;margin-right:8px;font-size:15px;'>%1</span>")
                          .arg(s.pos.toHtmlEscaped());
                rows << QStringLiteral("<div style='margin:6px 0;font-size:16px;line-height:1.65;color:#18181b;'>%1%2</div>")
                            .arg(posHtml, s.meaning.toHtmlEscaped());
            }
            blocks << QStringLiteral("<div style='margin-bottom:14px;'>%1</div>").arg(rows.join(QString()));
        }

        if (!entry->phrases.isEmpty()) {
            QStringList phraseHtml;
            for (const auto &p : entry->phrases) {
                phraseHtml << QStringLiteral(
                    "<div style='margin:4px 0;font-size:15px;line-height:1.6;'>"
                    "<span style='color:#1d4ed8;font-weight:700;'>%1</span>"
                    "<span style='color:#3f3f46;'> — %2</span></div>")
                    .arg(p.text.toHtmlEscaped(), p.translation.toHtmlEscaped());
            }
            blocks << QStringLiteral(
                "<div style='margin-top:12px;padding-top:10px;border-top:1px solid #eceef2;'>"
                "<div style='font-size:13px;font-weight:700;color:#71717a;margin-bottom:6px;'>常用短语</div>%1</div>")
                .arg(phraseHtml.join(QString()));
        }

        if (!entry->examples.isEmpty()) {
            QStringList exHtml;
            for (const auto &ex : entry->examples) {
                exHtml << QStringLiteral(
                    "<div style='margin:6px 0 8px 0;line-height:1.6;'>"
                    "<div style='font-size:15px;color:#18181b;'>%1</div>"
                    "<div style='font-size:14px;color:#52525b;margin-top:2px;'>%2</div></div>")
                    .arg(ex.src.toHtmlEscaped(), ex.dst.toHtmlEscaped());
            }
            blocks << QStringLiteral(
                "<div style='margin-top:12px;padding-top:10px;border-top:1px solid #eceef2;'>"
                "<div style='font-size:13px;font-weight:700;color:#71717a;margin-bottom:6px;'>双语例句</div>%1</div>")
                .arg(exHtml.join(QString()));
        }
    } else if (!dictStatus.isEmpty()) {
        blocks << QStringLiteral("<div style='font-size:15px;color:#52525b;padding:4px 0;'>%1</div>")
                      .arg(dictStatus.toHtmlEscaped());
    }

    if (!aiStatus.isEmpty() || !aiText.isEmpty()) {
        const QString heading = aiStatus.isEmpty() ? QStringLiteral("AI 深化解释") : aiStatus;
        QString bodyHtml;
        if (!aiText.isEmpty()) {
            bodyHtml = QStringLiteral("<div style='font-size:15px;color:#18181b;line-height:1.7;white-space:pre-wrap;'>%1</div>")
                           .arg(aiText.toHtmlEscaped().replace(QStringLiteral("\n"), QStringLiteral("<br>")));
        } else {
            bodyHtml = QStringLiteral("<div style='font-size:14px;color:#71717a;'>正在生成…</div>");
        }
        blocks << QStringLiteral(
            "<div style='margin-top:14px;padding:12px 14px;background:#f8fafc;border:1px solid #e2e8f0;border-radius:10px;'>"
            "<div style='font-size:13px;font-weight:700;color:#1d4ed8;margin-bottom:8px;'>%1</div>%2</div>")
            .arg(heading.toHtmlEscaped(), bodyHtml);
    }

    return QStringLiteral(
        "<html><body style='font-family:%1;margin:0;padding:0;color:#18181b;background:#ffffff;'>%2</body></html>")
        .arg(fontStack, blocks.join(QString()));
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
    visibleAtomic_.store(visibleOverride, std::memory_order_relaxed);
    activeAtomic_.store(activeOverride, std::memory_order_relaxed);
    leftAtomic_.store(left, std::memory_order_relaxed);
    topAtomic_.store(top, std::memory_order_relaxed);
    rightAtomic_.store(right, std::memory_order_relaxed);
    bottomAtomic_.store(bottom, std::memory_order_relaxed);
}

void DictPanel::syncBoundsState() {
    syncBoundsState(isVisible(), isActiveWindow());
}

bool DictPanel::shouldSuppressMouse(int x, int y) const {
    if (!visibleAtomic_.load(std::memory_order_relaxed))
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
    suggestTimer_.stop();
    dictEngine_->cancelAll();
    cancelAi();
    suggestList_->hide();
    hide();
    syncBoundsState(false, false);
}

void DictPanel::shutdown() {
    dismiss();
}

void DictPanel::onTextChanged(const QString &text) {
    const QString cleaned = text.trimmed();
    if (cleaned.isEmpty()) {
        suggestTimer_.stop();
        dictEngine_->cancelAll();
        cancelAi();
        suggestList_->clear();
        suggestList_->hide();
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
    const QString html = renderDictCardHtml(
        hasEntry_ ? &currentEntry_ : nullptr,
        dictStatus_,
        aiText_,
        aiStatus_,
        fontFamily_);
    resultView_->setHtml(html);
    resultView_->show();
    updatePanelHeight();
    if (auto *bar = resultView_->verticalScrollBar(); bar && aiReply_)
        bar->setValue(bar->maximum());
}

void DictPanel::updatePanelHeight() {
    int height = std::max(58, card_->layout()->itemAt(0)->sizeHint().height() + 4);
    if (suggestList_->isVisible())
        height += suggestList_->height();
    if (resultView_->isVisible()) {
        auto *doc = resultView_->document();
        doc->setTextWidth(kPanelWidth - 48);
        const int docHeight = static_cast<int>(doc->size().height()) + 44;
        const int viewHeight = std::clamp(docHeight, 130, 480);
        resultView_->setFixedHeight(viewHeight);
        height += viewHeight;
    }
    setFixedHeight(std::min(660, height));
}

bool DictPanel::eventFilter(QObject *obj, QEvent *event) {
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
        if (!active && !pinBtn_->isChecked() && (!hasSummoned_ || summonTimer_.elapsed() > 200))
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
    if (event->button() == Qt::LeftButton && event->position().y() <= 58) {
        dragging_ = true;
        dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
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
