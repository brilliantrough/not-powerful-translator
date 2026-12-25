//
// Created by pzy123 on 1/6/2024.
//

#include "ui/MainWindow.h"

#include "core/MarkdownRenderer.h"
#include "core/ocr/OcrBackend.h"
#include "ui/UiTheme.h"
#include "app/Version.h"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStyle>
#include <QTextBlockFormat>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

// ============================================================================
// TranslatePairCard
// ============================================================================

QString TranslatePairCard::classifyStatusState(const QString &status) {
    const QString text = status.trimmed();
    if (text.isEmpty() || text == QStringLiteral("就绪"))
        return QStringLiteral("idle");
    if (text.contains(QStringLiteral("正在")) || text.contains(QStringLiteral("翻译中")) || text.contains(QStringLiteral("截图"))) {
        if (text.contains(QStringLiteral("完成")))
            return QStringLiteral("ok");
        if (text.contains(QStringLiteral("取消")))
            return QStringLiteral("idle");
        return QStringLiteral("busy");
    }
    if (text.contains(QStringLiteral("失败"))
        || text.contains(QStringLiteral("错误"))
        || text.contains(QStringLiteral("超时"))
        || text.contains(QStringLiteral("未配置"))
        || text.contains(QStringLiteral("异常"))
        || text.contains(QStringLiteral("error"), Qt::CaseInsensitive)) {
        return QStringLiteral("error");
    }
    if (text.contains(QStringLiteral("完成")) || text.contains(QStringLiteral("成功")) || text.contains(QStringLiteral("已复制")))
        return QStringLiteral("ok");
    return QStringLiteral("idle");
}

TranslatePairCard::TranslatePairCard(
    const QString &sourceTitle,
    const QString &targetTitle,
    const QString &inputPlaceholder,
    const QString &outputPlaceholder,
    std::function<void()> onTranslate,
    std::function<void()> onCopy,
    std::function<void()> onExitMinimal,
    std::function<void(bool)> onMarkdownToggle,
    QWidget *parent)
    : QFrame(parent) {
    setObjectName(QStringLiteral("translateCard"));
    copyResetTimer_.setSingleShot(true);
    connect(&copyResetTimer_, &QTimer::timeout, this, [this] {
        copyBtn->setText(tr("复制"));
        copyBtn->setProperty("copied", false);
        copyBtn->style()->unpolish(copyBtn);
        copyBtn->style()->polish(copyBtn);
    });
    renderThrottleTimer_.setSingleShot(true);
    renderThrottleTimer_.setInterval(55);
    connect(&renderThrottleTimer_, &QTimer::timeout, this, &TranslatePairCard::renderOutputNow);

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- 左侧原文栏 ----
    sourcePane = new QWidget(this);
    sourcePane->setObjectName(QStringLiteral("sourcePane"));
    auto *srcLayout = new QVBoxLayout(sourcePane);
    srcLayout->setContentsMargins(0, 0, 0, 0);
    srcLayout->setSpacing(0);

    auto *srcHeader = new QWidget(sourcePane);
    srcHeader->setFixedHeight(40);
    auto *srcHl = new QHBoxLayout(srcHeader);
    srcHl->setContentsMargins(16, 6, 12, 6);
    srcHl->setSpacing(6);

    auto *srcLabel = new QLabel(sourceTitle, srcHeader);
    srcLabel->setObjectName(QStringLiteral("paneLangLabel"));
    srcHl->addWidget(srcLabel);
    srcHl->addStretch();

    clearBtn = new QPushButton(tr("清空"), srcHeader);
    clearBtn->setObjectName(QStringLiteral("ghostMiniBtn"));
    clearBtn->setCursor(Qt::PointingHandCursor);
    connect(clearBtn, &QPushButton::clicked, this, [this] {
        inputEdit->clear();
        inputEdit->setFocus();
    });
    srcHl->addWidget(clearBtn);

    translateBtn = new QPushButton(tr("翻译"), srcHeader);
    translateBtn->setObjectName(QStringLiteral("translateActionBtn"));
    translateBtn->setCursor(Qt::PointingHandCursor);
    translateBtn->setToolTip(tr("立即翻译 (Enter)"));
    connect(translateBtn, &QPushButton::clicked, this, [cb = std::move(onTranslate)] {
        if (cb)
            cb();
    });
    srcHl->addWidget(translateBtn);

    auto *srcDivider = new QFrame(sourcePane);
    srcDivider->setObjectName(QStringLiteral("paneHeaderDivider"));
    srcDivider->setFixedHeight(1);

    inputEdit = new QPlainTextEdit(sourcePane);
    inputEdit->setObjectName(QStringLiteral("cardInput"));
    inputEdit->setPlaceholderText(inputPlaceholder);
    connect(inputEdit, &QPlainTextEdit::textChanged, this, [this] {
        charCountLabel->setText(tr("%1 字符").arg(inputEdit->toPlainText().size()));
    });

    sourceFooter = new QWidget(sourcePane);
    sourceFooter->setFixedHeight(30);
    auto *srcFl = new QHBoxLayout(sourceFooter);
    srcFl->setContentsMargins(16, 0, 14, 6);
    srcFl->setSpacing(8);
    charCountLabel = new QLabel(tr("0 字符"), sourceFooter);
    charCountLabel->setObjectName(QStringLiteral("paneMetaHint"));
    srcFl->addWidget(charCountLabel);
    srcFl->addStretch();
    auto *enterHint = new QLabel(tr("Enter 翻译 · Shift+Enter 换行"), sourceFooter);
    enterHint->setObjectName(QStringLiteral("paneMetaHint"));
    srcFl->addWidget(enterHint);

    srcLayout->addWidget(srcHeader);
    srcLayout->addWidget(srcDivider);
    srcLayout->addWidget(inputEdit, 1);
    srcLayout->addWidget(sourceFooter);

    // ---- 中间细分隔线 ----
    paneDivider = new QFrame(this);
    paneDivider->setObjectName(QStringLiteral("paneDivider"));
    paneDivider->setFixedWidth(1);

    // ---- 右侧译文栏 ----
    targetPane = new QWidget(this);
    targetPane->setObjectName(QStringLiteral("targetPane"));
    auto *tgtLayout = new QVBoxLayout(targetPane);
    tgtLayout->setContentsMargins(0, 0, 0, 0);
    tgtLayout->setSpacing(0);

    auto *tgtHeader = new QWidget(targetPane);
    tgtHeader->setFixedHeight(40);
    auto *tgtHl = new QHBoxLayout(tgtHeader);
    tgtHl->setContentsMargins(16, 6, 12, 6);
    tgtHl->setSpacing(8);

    auto *tgtLabel = new QLabel(targetTitle, tgtHeader);
    tgtLabel->setObjectName(QStringLiteral("paneLangLabel"));
    tgtHl->addWidget(tgtLabel);

    engineBadge = new QLabel(QStringLiteral("Google"), tgtHeader);
    engineBadge->setObjectName(QStringLiteral("engineBadge"));
    tgtHl->addWidget(engineBadge);
    tgtHl->addStretch();

    exitMinimalBtn = new QPushButton(tr("退出极简"), tgtHeader);
    exitMinimalBtn->setObjectName(QStringLiteral("ghostMiniBtn"));
    exitMinimalBtn->setCursor(Qt::PointingHandCursor);
    connect(exitMinimalBtn, &QPushButton::clicked, this, [cb = std::move(onExitMinimal)] {
        if (cb)
            cb();
    });
    exitMinimalBtn->hide();
    tgtHl->addWidget(exitMinimalBtn);

    markdownBtn = new QPushButton(QStringLiteral("MD"), tgtHeader);
    markdownBtn->setObjectName(QStringLiteral("ghostMiniBtn"));
    markdownBtn->setCheckable(true);
    markdownBtn->setChecked(true);
    markdownBtn->setCursor(Qt::PointingHandCursor);
    markdownBtn->setToolTip(tr("切换 Markdown 与数学公式渲染 / 纯文本原文"));
    connect(markdownBtn, &QPushButton::toggled, this, [cb = std::move(onMarkdownToggle)](bool checked) {
        if (cb)
            cb(checked);
    });
    tgtHl->addWidget(markdownBtn);

    copyBtn = new QPushButton(tr("复制"), tgtHeader);
    copyBtn->setObjectName(QStringLiteral("ghostMiniBtn"));
    copyBtn->setIcon(QIcon(QStringLiteral(":/icon-copy.svg")));
    copyBtn->setIconSize(QSize(14, 14));
    copyBtn->setCursor(Qt::PointingHandCursor);
    copyBtn->setToolTip(tr("复制译文（保留原始 Markdown / LaTeX）"));
    connect(copyBtn, &QPushButton::clicked, this, [this, cb = std::move(onCopy)] {
        if (rawOutputText_.isEmpty() && outputView->toPlainText().isEmpty())
            return;
        if (cb)
            cb();
        copyBtn->setText(tr("已复制"));
        copyBtn->setProperty("copied", true);
        copyBtn->style()->unpolish(copyBtn);
        copyBtn->style()->polish(copyBtn);
        copyResetTimer_.start(1200);
    });
    tgtHl->addWidget(copyBtn);

    auto *tgtDivider = new QFrame(targetPane);
    tgtDivider->setObjectName(QStringLiteral("paneHeaderDivider"));
    tgtDivider->setFixedHeight(1);

    outputView = new CustomTextBrowser(targetPane, false);
    outputView->setObjectName(QStringLiteral("cardOutput"));
    outputView->setOpenLinks(false);
    outputView->setOpenExternalLinks(false);
    outputView->setPlaceholderText(outputPlaceholder);

    targetFooter = new QWidget(targetPane);
    targetFooter->setFixedHeight(30);
    auto *tgtFl = new QHBoxLayout(targetFooter);
    tgtFl->setContentsMargins(16, 0, 14, 6);
    tgtFl->setSpacing(8);
    statusLabel = new QLabel(tr("就绪"), targetFooter);
    statusLabel->setObjectName(QStringLiteral("statusLabel"));
    statusLabel->setProperty("state", QStringLiteral("idle"));
    tgtFl->addWidget(statusLabel);
    tgtFl->addStretch();
    hotkeyHint = new QLabel(tr("Alt+D 查词"), targetFooter);
    hotkeyHint->setObjectName(QStringLiteral("paneMetaHint"));
    tgtFl->addWidget(hotkeyHint);

    tgtLayout->addWidget(tgtHeader);
    tgtLayout->addWidget(tgtDivider);
    tgtLayout->addWidget(outputView, 1);
    tgtLayout->addWidget(targetFooter);

    root->addWidget(sourcePane, 1);
    root->addWidget(paneDivider);
    root->addWidget(targetPane, 1);
}

void TranslatePairCard::setStatus(const QString &text) {
    const QString label = text.trimmed().isEmpty() ? tr("就绪") : text.trimmed();
    statusLabel->setText(label);
    const QString state = classifyStatusState(label);
    if (statusLabel->property("state").toString() != state) {
        statusLabel->setProperty("state", state);
        statusLabel->style()->unpolish(statusLabel);
        statusLabel->style()->polish(statusLabel);
    }
}

void TranslatePairCard::setInputHidden(bool hidden) {
    sourcePane->setVisible(!hidden);
    paneDivider->setVisible(!hidden);
    if (targetPane->property("fullWidth").toBool() != hidden) {
        targetPane->setProperty("fullWidth", hidden);
        targetPane->style()->unpolish(targetPane);
        targetPane->style()->polish(targetPane);
    }
}

void TranslatePairCard::setMinimalist(bool enabled) {
    sourceFooter->setVisible(!enabled);
    targetFooter->setVisible(!enabled);
    exitMinimalBtn->setVisible(enabled);
}

void TranslatePairCard::setMarkdownEnabled(bool enabled) {
    markdownEnabled_ = enabled;
    if (markdownBtn) {
        const QSignalBlocker blocker(markdownBtn);
        markdownBtn->setChecked(enabled);
    }
    renderOutputNow();
}

void TranslatePairCard::setFontSizePt(double pt) {
    fontSizePt_ = std::clamp(pt, 10.0, 28.0);
    if (markdownEnabled_ && !rawOutputText_.isEmpty())
        renderOutputNow();
}

void TranslatePairCard::clearOutput() {
    renderThrottleTimer_.stop();
    rawOutputText_.clear();
    outputView->clear();
}

QString TranslatePairCard::rawOutputText() const {
    return rawOutputText_.isEmpty() ? outputView->toPlainText() : rawOutputText_;
}

void TranslatePairCard::appendOutputChunk(const QString &chunk, bool flushImmediately) {
    if (!chunk.isEmpty())
        rawOutputText_ += chunk;
    if (!markdownEnabled_) {
        if (!chunk.isEmpty()) {
            QTextCursor cursor(outputView->document());
            cursor.movePosition(QTextCursor::End);
            QTextBlockFormat fmt;
            fmt.setLineHeight(150, QTextBlockFormat::ProportionalHeight);
            cursor.mergeBlockFormat(fmt);
            cursor.insertText(chunk);
        }
        return;
    }
    if (flushImmediately) {
        renderThrottleTimer_.stop();
        renderOutputNow();
    } else if (!renderThrottleTimer_.isActive()) {
        renderThrottleTimer_.start();
    }
}

void TranslatePairCard::renderOutputNow() {
    auto *vbar = outputView->verticalScrollBar();
    const int prevVal = vbar ? vbar->value() : 0;
    const bool atBottom = vbar ? (prevVal >= vbar->maximum() - 12) : true;

    if (rawOutputText_.isEmpty()) {
        outputView->clear();
        return;
    }

    if (markdownEnabled_) {
        outputView->setHtml(MarkdownRenderer::renderMarkdownDocument(
            rawOutputText_, UiTheme::resolveUiFontFamily(), fontSizePt_));
    } else {
        outputView->clear();
        QTextCursor cursor(outputView->document());
        cursor.movePosition(QTextCursor::Start);
        QTextBlockFormat fmt;
        fmt.setLineHeight(150, QTextBlockFormat::ProportionalHeight);
        cursor.setBlockFormat(fmt);
        cursor.insertText(rawOutputText_);
    }

    if (vbar)
        vbar->setValue(atBottom ? vbar->maximum() : std::min(prevVal, vbar->maximum()));
}

// ============================================================================
// MainWindow
// ============================================================================

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    READ_SETTINGS();
    buildModernUi();
    initVariables();
    initMenu();
    initSignalSlot();
    initWindows();
    initializing_ = false;

    if (Settings::AUTO_CHECK_UPDATE) {
        QTimer::singleShot(2500, this, [this] {
            if (!closing_ && updateManager_)
                updateManager_->checkForUpdates(true);
        });
    }
}

MainWindow::~MainWindow() {
    closing_ = true;
    if (mouseListener_)
        mouseListener_->setIfMouseSelect(false);
    if (dictHotkey_)
        dictHotkey_->unregister();
    if (translateHotkey_)
        translateHotkey_->unregister();
    // 必须先停止并回收后台划词线程，再销毁 dictPanel_ / selectionBubble_，防止后台线程回调悬空指针
    if (mouseListener_) {
        mouseListener_->setSuppressCheck({});
        delete mouseListener_;
        mouseListener_ = nullptr;
    }
    if (selectionBubble_) {
        selectionBubble_->dismiss();
        delete selectionBubble_;
        selectionBubble_ = nullptr;
    }
    if (dictPanel_) {
        dictPanel_->shutdown();
        delete dictPanel_;
        dictPanel_ = nullptr;
    }
    if (screenshot_)
        screenshot_->cancel(false);
    if (updateManager_)
        updateManager_->cancelAll();
    cancelTranslations();
}

void MainWindow::buildModernUi() {
    setWindowTitle(QStringLiteral("Not Powerful Translator"));
    setWindowIcon(QIcon(QStringLiteral(":/IDI_ICON1")));
    setMinimumSize(620, 360);
    resize(840, 480);

    auto *rootWidget = new QWidget(this);
    rootWidget->setObjectName(QStringLiteral("appCanvas"));
    auto *rootLayout = new QVBoxLayout(rootWidget);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // ---- 单行现代顶栏 ----
    appHeader_ = new QFrame(rootWidget);
    appHeader_->setObjectName(QStringLiteral("appHeader"));
    appHeader_->setFixedHeight(50);
    auto *headerLayout = new QHBoxLayout(appHeader_);
    headerLayout->setContentsMargins(16, 8, 16, 8);
    headerLayout->setSpacing(8);

    auto *modeSegment = new QFrame(appHeader_);
    modeSegment->setObjectName(QStringLiteral("modeSegment"));
    auto *segLayout = new QHBoxLayout(modeSegment);
    segLayout->setContentsMargins(3, 3, 3, 3);
    segLayout->setSpacing(2);

    modeGroup_ = new QButtonGroup(this);
    modeGroup_->setExclusive(true);
    const QString labels[3] = {tr("英译汉"), tr("汉译英"), tr("双语")};
    for (int i = 0; i < 3; ++i) {
        auto *btn = new QPushButton(labels[i], modeSegment);
        btn->setObjectName(QStringLiteral("modeSegmentBtn"));
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        modeGroup_->addButton(btn, i);
        segLayout->addWidget(btn);
        modeButtons_[i] = btn;
    }
    modeButtons_[0]->setChecked(true);
    headerLayout->addWidget(modeSegment);

    engineBox_ = new QComboBox(appHeader_);
    engineBox_->setObjectName(QStringLiteral("engineSelect"));
    engineBox_->addItems(Engines::availableIds());
    engineBox_->setMinimumWidth(104);
    engineBox_->setCursor(Qt::PointingHandCursor);
    headerLayout->addWidget(engineBox_);

    headerLayout->addStretch();

    selectionBtn_ = new QPushButton(tr("划词"), appHeader_);
    selectionBtn_->setObjectName(QStringLiteral("chipToggle"));
    selectionBtn_->setCheckable(true);
    selectionBtn_->setChecked(true);
    selectionBtn_->setFixedHeight(32);
    selectionBtn_->setCursor(Qt::PointingHandCursor);
    selectionBtn_->setToolTip(tr("开启/暂停跨应用划词翻译"));
    headerLayout->addWidget(selectionBtn_);

    dictBtn_ = new QPushButton(tr("查词"), appHeader_);
    dictBtn_->setObjectName(QStringLiteral("dictTrigger"));
    dictBtn_->setIcon(QIcon(QStringLiteral(":/icon-search.svg")));
    dictBtn_->setIconSize(QSize(14, 14));
    dictBtn_->setFixedHeight(32);
    dictBtn_->setCursor(Qt::PointingHandCursor);
    dictBtn_->setToolTip(tr("呼出独立查词面板（全局热键默认 Alt+D）"));
    headerLayout->addWidget(dictBtn_);

    auto *headerDivider = new QFrame(appHeader_);
    headerDivider->setObjectName(QStringLiteral("headerDivider"));
    headerDivider->setFixedSize(1, 18);
    headerLayout->addWidget(headerDivider);

    onTopBtn_ = makeIconButton(QStringLiteral(":/icon-pin.svg"), tr("始终置顶"), true);
    screenshotBtn_ = makeIconButton(QStringLiteral(":/icon-capture.svg"), tr("区域截图预览"));
    settingsBtn_ = makeIconButton(QStringLiteral(":/icon-settings.svg"), tr("统一设置"));
    moreBtn_ = makeIconButton(QStringLiteral(":/icon-more.svg"), tr("更多选项"));
    headerLayout->addWidget(onTopBtn_);
    headerLayout->addWidget(screenshotBtn_);
    headerLayout->addWidget(settingsBtn_);
    headerLayout->addWidget(moreBtn_);

    rootLayout->addWidget(appHeader_);

    // ---- 主翻译画布 ----
    auto *canvasBody = new QWidget(rootWidget);
    auto *bodyLayout = new QVBoxLayout(canvasBody);
    bodyLayout->setContentsMargins(16, 14, 16, 16);
    bodyLayout->setSpacing(12);

    cardEn2Zh_ = new TranslatePairCard(
        tr("英文 · 原文"),
        tr("中文 · 译文"),
        tr("输入英文，Enter 翻译，Shift+Enter 换行"),
        tr("译文将显示在这里"),
        [this] { en2zhTranslate(); },
        [this] { clipboard_->setText(cardEn2Zh_->rawOutputText()); },
        [this] { actionMinimalist_->setChecked(false); },
        [this](bool checked) {
            if (actionMarkdownRender_)
                actionMarkdownRender_->setChecked(checked);
        },
        canvasBody);

    cardZh2En_ = new TranslatePairCard(
        tr("中文 · 原文"),
        tr("English · 译文"),
        tr("输入中文，Enter 翻译，Shift+Enter 换行"),
        tr("Translation will appear here"),
        [this] { zh2enTranslate(); },
        [this] { clipboard_->setText(cardZh2En_->rawOutputText()); },
        [this] { actionMinimalist_->setChecked(false); },
        [this](bool checked) {
            if (actionMarkdownRender_)
                actionMarkdownRender_->setChecked(checked);
        },
        canvasBody);

    bodyLayout->addWidget(cardEn2Zh_, 1);
    bodyLayout->addWidget(cardZh2En_, 1);
    cardZh2En_->hide();

    rootLayout->addWidget(canvasBody, 1);
    setCentralWidget(rootWidget);
    UiTheme::applyWindowsTitlebarStyle(this);
}

QPushButton *MainWindow::makeIconButton(const QString &iconPath, const QString &tooltip, bool checkable) {
    auto *btn = new QPushButton(appHeader_);
    btn->setObjectName(QStringLiteral("headerIconBtn"));
    btn->setIcon(QIcon(iconPath));
    btn->setIconSize(QSize(16, 16));
    btn->setFixedSize(32, 32);
    btn->setCheckable(checkable);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(tooltip);
    return btn;
}

void MainWindow::initVariables() {
    for (const auto &desc : Engines::descriptors()) {
        engines_.insert(desc.id, desc.create());
    }
    openaiEngine_ = std::dynamic_pointer_cast<OpenAIEngine>(engines_.value(QStringLiteral("OpenAI")));
    engine_ = engines_.value(Engines::defaultId());
    clipboard_ = QGuiApplication::clipboard();
    screenshot_ = new ScreenCapture(this);
    dictPanel_ = new DictPanel(openaiEngine_);
    selectionBubble_ = new SelectionBubble();
    dictHotkey_ = new GlobalHotkey(1, this);
    translateHotkey_ = new GlobalHotkey(2, this);
    updateManager_ = new UpdateManager(this);

    mouseListener_ = new MouseSelection();
    mouseListener_->setSuppressCheck([this](int x, int y) {
        return (dictPanel_ && dictPanel_->shouldSuppressMouse(x, y))
            || (selectionBubble_ && selectionBubble_->shouldSuppressMouse(x, y));
    });
}

void MainWindow::initMenu() {
    moreMenu_ = new QMenu(this);

    const QString hotkey = QString::fromStdString(Settings::DICT_HOTKEY);
    actionOpenDict_ = new QAction(tr("查单词面板 (%1)").arg(hotkey), this);
    actionOpenDict_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+D")));
    addAction(actionOpenDict_);
    moreMenu_->addAction(actionOpenDict_);

    auto *openSettingsAction = new QAction(tr("统一设置…"), this);
    connect(openSettingsAction, &QAction::triggered, this, &MainWindow::openSettingsWindow);
    moreMenu_->addAction(openSettingsAction);

    moreMenu_->addSeparator();

    actionHideInput_ = new QAction(tr("隐藏输入框"), this);
    actionHideInput_->setCheckable(true);
    moreMenu_->addAction(actionHideInput_);

    actionMinimalist_ = new QAction(tr("极简模式"), this);
    actionMinimalist_->setCheckable(true);
    actionMinimalist_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+M")));
    addAction(actionMinimalist_);
    moreMenu_->addAction(actionMinimalist_);

    actionAutoCopyEn_ = new QAction(tr("自动复制英文输出"), this);
    actionAutoCopyEn_->setCheckable(true);
    actionAutoCopyEn_->setChecked(Settings::AUTO_COPY_EN);
    moreMenu_->addAction(actionAutoCopyEn_);

    actionStream_ = new QAction(tr("OpenAI 流式输出"), this);
    actionStream_->setCheckable(true);
    actionStream_->setChecked(Settings::STREAM_OUTPUT);
    moreMenu_->addAction(actionStream_);

    actionMarkdownRender_ = new QAction(tr("Markdown 与公式渲染"), this);
    actionMarkdownRender_->setCheckable(true);
    actionMarkdownRender_->setChecked(Settings::MARKDOWN_RENDER);
    moreMenu_->addAction(actionMarkdownRender_);

    moreMenu_->addSeparator();

    auto *fontMenu = moreMenu_->addMenu(tr("字体设置"));
    actionFontZH_ = new QAction(tr("中文字体…"), this);
    actionFontEN_ = new QAction(tr("英文字体…"), this);
    fontMenu->addAction(actionFontZH_);
    fontMenu->addAction(actionFontEN_);

    actionSetProxy_ = new QAction(tr("设置代理…"), this);
    actionCheckProxy_ = new QAction(tr("检查代理"), this);
    actionOpenAIAPI_ = new QAction(tr("修改 OpenAI API…"), this);
    actionBaiduAPI_ = new QAction(tr("修改百度 API…"), this);
    moreMenu_->addAction(actionSetProxy_);
    moreMenu_->addAction(actionCheckProxy_);
    moreMenu_->addAction(actionOpenAIAPI_);
    moreMenu_->addAction(actionBaiduAPI_);

    moreMenu_->addSeparator();

    actionCheckUpdate_ = new QAction(tr("检查更新…"), this);
    actionManual_ = new QAction(tr("帮助手册"), this);
    actionAbout_ = new QAction(tr("关于"), this);
    moreMenu_->addAction(actionCheckUpdate_);
    moreMenu_->addAction(actionManual_);
    moreMenu_->addAction(actionAbout_);
}

void MainWindow::initSignalSlot() {
    cardEn2Zh_->inputEdit->installEventFilter(this);
    cardZh2En_->inputEdit->installEventFilter(this);

    connect(modeGroup_, &QButtonGroup::idClicked, this, &MainWindow::onModeSelected);
    connect(engineBox_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::engineBoxChanged);
    connect(selectionBtn_, &QPushButton::toggled, this, &MainWindow::selectionToggled);
    connect(onTopBtn_, &QPushButton::toggled, this, &MainWindow::onTopToggled);
    connect(dictBtn_, &QPushButton::clicked, this, &MainWindow::summonDictPanel);
    connect(screenshotBtn_, &QPushButton::clicked, this, &MainWindow::screenshotTranslate);
    connect(settingsBtn_, &QPushButton::clicked, this, &MainWindow::openSettingsWindow);
    connect(moreBtn_, &QPushButton::clicked, this, &MainWindow::showMoreMenu);

    connect(mouseListener_, &MouseSelection::passSelectedText, this, &MainWindow::recvFromMouseListener);
    connect(mouseListener_, &MouseSelection::selectionCleared, this, [this]() {
        if (selectionBubble_)
            selectionBubble_->dismiss();
    });
    connect(selectionBubble_, &SelectionBubble::translateRequested, this, [this](const QString &text) {
        handleExternalCommand(QStringLiteral("translate"), text);
    });
    connect(selectionBubble_, &SelectionBubble::dictRequested, this, [this](const QString &text) {
        handleExternalCommand(QStringLiteral("dict"), text);
    });
    connect(dictHotkey_, &GlobalHotkey::activated, this, &MainWindow::summonDictPanel);
    connect(translateHotkey_, &GlobalHotkey::activated, this, [this] {
        handleExternalCommand(QStringLiteral("translate"), AppInstance::readSystemSelection());
    });

    connect(actionOpenDict_, &QAction::triggered, this, &MainWindow::summonDictPanel);
    connect(actionHideInput_, &QAction::toggled, this, &MainWindow::hideInputToggled);
    connect(actionMinimalist_, &QAction::toggled, this, &MainWindow::minimalistToggled);
    connect(actionAutoCopyEn_, &QAction::toggled, this, [](bool checked) {
        Settings::AUTO_COPY_EN = checked;
    });
    connect(actionStream_, &QAction::toggled, this, [](bool checked) {
        Settings::STREAM_OUTPUT = checked;
    });
    connect(actionMarkdownRender_, &QAction::toggled, this, &MainWindow::markdownRenderToggled);
    connect(actionFontZH_, &QAction::triggered, this, &MainWindow::setFontZH);
    connect(actionFontEN_, &QAction::triggered, this, &MainWindow::setFontEN);
    connect(actionSetProxy_, &QAction::triggered, this, &MainWindow::setProxy);
    connect(actionCheckProxy_, &QAction::triggered, this, &MainWindow::checkProxy);
    connect(actionOpenAIAPI_, &QAction::triggered, this, &MainWindow::enterOpenAIAPI);
    connect(actionBaiduAPI_, &QAction::triggered, this, &MainWindow::enterBaiduAPI);
    connect(actionCheckUpdate_, &QAction::triggered, this, &MainWindow::checkUpdatesManual);
    connect(actionManual_, &QAction::triggered, this, &MainWindow::openManual);
    connect(actionAbout_, &QAction::triggered, this, &MainWindow::about);

    // 截图保持轻量预览与保存
    connect(screenshot_, &ScreenCapture::canceled, this, [this] {
        if (!closing_) {
            mouseListener_->setIfMouseSelect(selectionBtn_->isChecked());
            cardEn2Zh_->setStatus(tr("已取消截图"));
        }
    });
    connect(screenshot_, &ScreenCapture::failed, this, [this](const QString &message) {
        mouseListener_->setIfMouseSelect(selectionBtn_->isChecked());
        cardEn2Zh_->setStatus(message);
    });
    connect(screenshot_, &ScreenCapture::captured, this, [this](const QImage &image) {
        mouseListener_->setIfMouseSelect(selectionBtn_->isChecked());
        const auto backend = QString::fromStdString(Settings::OCR_BACKEND);
        const auto *info = Ocr::backendInfo(backend);
        cardEn2Zh_->setStatus(tr("截图完成；%1 尚未接入，当前仅预览").arg(info ? info->name : backend));

        auto *viewer = new QDialog(this);
        viewer->setAttribute(Qt::WA_DeleteOnClose);
        viewer->setWindowTitle(tr("截图预览"));
        auto *layout = new QVBoxLayout(viewer);
        layout->setContentsMargins(16, 16, 16, 14);
        layout->setSpacing(12);
        auto *label = new QLabel(viewer);
        label->setPixmap(QPixmap::fromImage(image));
        auto *scroll = new QScrollArea(viewer);
        scroll->setWidget(label);
        layout->addWidget(scroll, 1);

        auto *btnRow = new QHBoxLayout();
        btnRow->addStretch();
        auto *closeBtn = new QPushButton(tr("关闭"), viewer);
        connect(closeBtn, &QPushButton::clicked, viewer, &QDialog::close);
        btnRow->addWidget(closeBtn);
        auto *saveBtn = new QPushButton(tr("保存图片…"), viewer);
        saveBtn->setProperty("primary", true);
        connect(saveBtn, &QPushButton::clicked, viewer, [viewer, image] {
            const auto path = QFileDialog::getSaveFileName(
                viewer, tr("保存截图"), QStringLiteral("screenshot.png"), tr("PNG 图片 (*.png)"));
            if (path.isEmpty())
                return;
            QSaveFile output(path);
            if (!output.open(QIODevice::WriteOnly) || !image.save(&output, "PNG") || !output.commit())
                QMessageBox::warning(viewer, tr("保存失败"), tr("无法写入图片，请检查路径和权限。"));
        });
        btnRow->addWidget(saveBtn);
        layout->addLayout(btnRow);

        const auto available = screen()->availableGeometry().size();
        viewer->resize(qMin(900, int(available.width() * 0.85)), qMin(650, int(available.height() * 0.85)));
        UiTheme::applyWindowsTitlebarStyle(viewer);
        viewer->show();
    });

    // 自动更新回调
    connect(updateManager_, &UpdateManager::updateAvailable, this, [this](const ReleaseInfo &info, bool) {
        updateManager_->showUpdateDialog(info, this);
    });
    connect(updateManager_, &UpdateManager::upToDate, this, [this](const QString &current, bool silent) {
        if (!silent) {
            QMessageBox::information(this, tr("检查更新"), tr("当前已是最新版本（v%1）。").arg(current));
        }
    });
    connect(updateManager_, &UpdateManager::checkFailed, this, [this](const QString &error, bool silent) {
        if (!silent)
            QMessageBox::warning(this, tr("检查更新失败"), error);
    });
    connect(updateManager_, &UpdateManager::restartRequiredForUpdate, this, [this] {
        closing_ = true;
        close();
    });
}

void MainWindow::initWindows() {
    resize(std::max(620, _SIZE_WIDTH), std::max(360, _SIZE_HEIGHT));
    applyEditorFont();

    const auto *prefDesc = Engines::findById(QString::fromStdString(Settings::PREFFERED_ENGINE));
    const QString resolvedId = prefDesc ? prefDesc->id : Engines::defaultId();
    const int engIdx = engineBox_->findText(resolvedId, Qt::MatchFixedString);
    engineBox_->setCurrentIndex(engIdx >= 0 ? engIdx : 0);
    engineBoxChanged(engineBox_->currentIndex());

    onTopBtn_->setChecked(_ON_TOP_FLAG);
    actionHideInput_->setChecked(_HIDE_INPUT_FLAG);
    actionMinimalist_->setChecked(_MINIMAL_FLAG);
    markdownRenderToggled(Settings::MARKDOWN_RENDER);

    if (!mouseListener_->isAvailable()) {
        selectionBtn_->setChecked(false);
        selectionBtn_->setEnabled(false);
        selectionBtn_->setToolTip(tr("当前桌面未提供 Qt 主选区，跨应用划词尚未适配"));
    } else {
        selectionBtn_->setChecked(Settings::USE_SELECT_TEXT);
        mouseListener_->setIfMouseSelect(Settings::USE_SELECT_TEXT);
    }

    applyGlobalHotkey();
    refreshEngineBadges();
    updateWindow();
}

void MainWindow::applyEditorFont() {
    const int sizePt = std::clamp(Settings::FONT_SIZE, 10, 28);
    const QFont edFont = UiTheme::makeUiFont(sizePt);
    for (auto *card : {cardEn2Zh_, cardZh2En_}) {
        card->inputEdit->setFont(edFont);
        card->inputEdit->document()->setDefaultFont(edFont);
        card->outputView->setFont(edFont);
        card->outputView->document()->setDefaultFont(edFont);
        card->setFontSizePt(sizePt);
    }
}

void MainWindow::applyGlobalHotkey() {
    const QString hk = Settings::DICT_HOTKEY.empty()
        ? QStringLiteral("Alt+D")
        : QString::fromStdString(Settings::DICT_HOTKEY);
    const QString transHk = Settings::TRANSLATE_HOTKEY.empty()
        ? QStringLiteral("Alt+Q")
        : QString::fromStdString(Settings::TRANSLATE_HOTKEY);
    const bool ok = dictHotkey_->registerShortcut(hk);
    const bool transOk = (translateHotkey_ && transHk.compare(hk, Qt::CaseInsensitive) != 0)
        ? translateHotkey_->registerShortcut(transHk)
        : false;
    if (translateHotkey_ && transHk.compare(hk, Qt::CaseInsensitive) == 0)
        translateHotkey_->unregister();
    actionOpenDict_->setText(tr("查单词面板 (%1)").arg(hk));
#ifdef Q_OS_WIN
    if (ok) {
        dictBtn_->setToolTip(tr("呼出独立查词面板（全局热键 %1）").arg(hk));
        const QString transHint = transOk ? tr("%1 剪贴板翻译").arg(transHk) : tr("翻译热键冲突");
        cardEn2Zh_->hotkeyHint->setText(tr("%1 查词 · %2").arg(hk, transHint));
        cardZh2En_->hotkeyHint->setText(tr("%1 查词 · %2").arg(hk, transHint));
    } else {
        dictBtn_->setToolTip(tr("全局热键 %1 注册失败（可能被占用），可点击此按钮或按 Ctrl+Shift+D").arg(hk));
        cardEn2Zh_->hotkeyHint->setText(tr("热键冲突 · 点顶部查词"));
        cardZh2En_->hotkeyHint->setText(tr("热键冲突 · 点顶部查词"));
    }
#else
    Q_UNUSED(ok);
    Q_UNUSED(transOk);
    dictBtn_->setToolTip(tr("呼出独立查词面板（KDE 全局快捷键 %1，窗口内 Ctrl+Shift+D）").arg(hk));
    cardEn2Zh_->hotkeyHint->setText(tr("%1 查词 · %2 划词翻译").arg(hk, transHk));
    cardZh2En_->hotkeyHint->setText(tr("%1 查词 · %2 划词翻译").arg(hk, transHk));
#endif
}

void MainWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    UiTheme::applyWindowsTitlebarStyle(this);
}

void MainWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    if (!initializing_)
        SET_SIZE(width(), height());
}

void MainWindow::closeEvent(QCloseEvent *event) {
    closing_ = true;
    SET_SIZE(width(), height());
    SET_PROXY_FLAG(BasicEngine::proxy_flag);
    SET_PROXY_ADDRESS(BasicEngine::proxy_address);
    SET_PROXY_PORT(BasicEngine::proxy_port);
    WRITE_SETTINGS();

    if (mouseListener_)
        mouseListener_->setIfMouseSelect(false);
    if (dictHotkey_)
        dictHotkey_->unregister();
    if (translateHotkey_)
        translateHotkey_->unregister();
    if (selectionBubble_)
        selectionBubble_->dismiss();
    if (dictPanel_)
        dictPanel_->shutdown();
    if (screenshot_)
        screenshot_->cancel(false);
    if (updateManager_)
        updateManager_->cancelAll();
    cancelTranslations();
    event->accept();
    QApplication::quit();
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event) {
    if (event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->key() == Qt::Key_Return && keyEvent->modifiers() == Qt::ShiftModifier) {
            if (obj == cardZh2En_->inputEdit || obj == cardEn2Zh_->inputEdit) {
                if (auto *textEdit = qobject_cast<QPlainTextEdit *>(obj))
                    textEdit->insertPlainText(QStringLiteral("\n"));
                return true;
            }
        } else if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
            if (obj == cardZh2En_->inputEdit) {
                zh2enTranslate();
                clearFocus();
                return true;
            }
            if (obj == cardEn2Zh_->inputEdit) {
                en2zhTranslate();
                clearFocus();
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(obj, event);
}

void MainWindow::onModeSelected(int modeIndex) {
    currentMode_ = modeIndex;
    updateWindow();
}

void MainWindow::updateWindow() {
    const bool hideInput = actionHideInput_->isChecked();
    cardEn2Zh_->setInputHidden(hideInput);
    cardZh2En_->setInputHidden(hideInput);
    if (currentMode_ == 0) {
        cardEn2Zh_->show();
        cardZh2En_->hide();
    } else if (currentMode_ == 1) {
        cardEn2Zh_->hide();
        cardZh2En_->show();
    } else {
        cardEn2Zh_->show();
        cardZh2En_->show();
    }
}

void MainWindow::ensureEn2ZhVisible() {
    if (currentMode_ == 1) {
        modeButtons_[0]->setChecked(true);
        onModeSelected(0);
    }
}

void MainWindow::ensureZh2EnVisible() {
    if (currentMode_ == 0) {
        modeButtons_[1]->setChecked(true);
        onModeSelected(1);
    }
}

void MainWindow::translateTextAutoDirection(const QString &text) {
    const QString cleaned = text.trimmed();
    if (cleaned.isEmpty())
        return;
    if (AppInstance::shouldTranslateEn2Zh(cleaned)) {
        ensureEn2ZhVisible();
        cardEn2Zh_->inputEdit->setPlainText(cleaned);
        en2zhTranslate();
    } else {
        ensureZh2EnVisible();
        cardZh2En_->inputEdit->setPlainText(cleaned);
        zh2enTranslate();
    }
}

void MainWindow::handleExternalCommand(const QString &cmd, const QString &text) {
    if (closing_)
        return;
    if (selectionBubble_)
        selectionBubble_->dismiss();

    if (cmd == QStringLiteral("dict")) {
        if (!screenshot_->isActive())
            dictPanel_->summon(text.trimmed());
        return;
    }

    if (isMinimized())
        showNormal();
    else
        show();
    raise();
    activateWindow();

    if (cmd == QStringLiteral("translate")) {
        const QString cleaned = text.trimmed();
        if (!cleaned.isEmpty()) {
            translateTextAutoDirection(cleaned);
        } else {
            auto *card = (currentMode_ == 1) ? cardZh2En_ : cardEn2Zh_;
            card->setStatus(tr("未读取到选中文本，可直接输入或粘贴翻译"));
            if (!actionHideInput_->isChecked())
                card->inputEdit->setFocus();
        }
    }
}

void MainWindow::refreshEngineBadges() {
    const QString id = engineBox_->currentText();
    const auto *desc = Engines::findById(id);
    const QString badge = (desc && desc->badgeLabel) ? desc->badgeLabel() : id;
    cardEn2Zh_->engineBadge->setText(badge);
    cardZh2En_->engineBadge->setText(badge);
}

void MainWindow::en2zhTranslate() {
    const QString text = cardEn2Zh_->inputEdit->toPlainText();
    if (text.trimmed().isEmpty()) {
        cardEn2Zh_->setStatus(tr("请输入要翻译的英文"));
        return;
    }
    startTranslation(text, true);
}

void MainWindow::zh2enTranslate() {
    const QString text = cardZh2En_->inputEdit->toPlainText();
    if (text.trimmed().isEmpty()) {
        cardZh2En_->setStatus(tr("请输入要翻译的中文"));
        return;
    }
    startTranslation(text, false);
}

void MainWindow::startTranslation(const QString &text, bool en2zh) {
    auto &pending = en2zh ? en2zhRequest_ : zh2enRequest_;
    auto old = pending;
    pending.clear();
    if (old)
        old->cancel();

    auto *card = en2zh ? cardEn2Zh_ : cardZh2En_;
    card->clearOutput();
    card->setStatus(tr("正在翻译…"));

    const bool stream = actionStream_->isChecked();
    auto *request = en2zh ? engine_->en2zh(text, stream) : engine_->zh2en(text, stream);
    pending = request;

    connect(request, &TranslationReply::text, this, [this, request, en2zh](const QString &chunk) {
        if ((en2zh ? en2zhRequest_ : zh2enRequest_) == request)
            display_status_result(chunk, tr("正在翻译…"), en2zh);
    });
    connect(request, &TranslationReply::finished, this, [this, request, en2zh](const QString &, const QString &status) {
        auto &slot = en2zh ? en2zhRequest_ : zh2enRequest_;
        if (slot == request) {
            display_status_result({}, status, en2zh);
            slot.clear();
        }
    });
}

void MainWindow::cancelTranslations() {
    for (auto *pending : {&en2zhRequest_, &zh2enRequest_}) {
        auto request = *pending;
        pending->clear();
        if (request)
            request->cancel();
    }
}

void MainWindow::display_status_result(const QString &output, const QString &status, bool en2zh) {
    const bool flushNow = (status != tr("正在翻译…"));
    if (en2zh) {
        cardEn2Zh_->setStatus(status);
        cardEn2Zh_->appendOutputChunk(output, flushNow);
    } else {
        cardZh2En_->setStatus(status);
        cardZh2En_->appendOutputChunk(output, flushNow);
        if (flushNow && actionAutoCopyEn_->isChecked() && !cardZh2En_->rawOutputText().isEmpty())
            clipboard_->setText(cardZh2En_->rawOutputText());
    }
}

void MainWindow::recvFromMouseListener(const QString &text) {
    if (closing_ || screenshot_->isActive() || (dictPanel_ && dictPanel_->isActiveWindow()))
        return;
    const QString cleaned = text.trimmed();
    if (cleaned.isEmpty())
        return;
    if (Settings::SHOW_SELECTION_BUBBLE && selectionBubble_) {
        selectionBubble_->showAt(cleaned, QCursor::pos());
        return;
    }
    translateTextAutoDirection(cleaned);
}

void MainWindow::selectionToggled(bool checked) {
    Settings::USE_SELECT_TEXT = checked;
    if (mouseListener_)
        mouseListener_->setIfMouseSelect(checked);
    if (!checked && selectionBubble_)
        selectionBubble_->dismiss();
}

void MainWindow::onTopToggled(bool checked) {
    onTopBtn_->setIcon(QIcon(checked ? QStringLiteral(":/icon-pin-active.svg") : QStringLiteral(":/icon-pin.svg")));
    SET_ON_TOP_FLAG(checked);
    setWindowFlag(Qt::WindowStaysOnTopHint, checked);
    if (!initializing_) {
        show();
        UiTheme::applyWindowsTitlebarStyle(this);
    }
}

void MainWindow::hideInputToggled(bool checked) {
    SET_HIDE_INPUT_FLAG(checked);
    updateWindow();
}

void MainWindow::minimalistToggled(bool checked) {
    SET_MINIMAL_FLAG(checked);
    appHeader_->setVisible(!checked);
    cardEn2Zh_->setMinimalist(checked);
    cardZh2En_->setMinimalist(checked);
}

void MainWindow::markdownRenderToggled(bool checked) {
    Settings::MARKDOWN_RENDER = checked;
    if (actionMarkdownRender_) {
        const QSignalBlocker blocker(actionMarkdownRender_);
        actionMarkdownRender_->setChecked(checked);
    }
    if (cardEn2Zh_)
        cardEn2Zh_->setMarkdownEnabled(checked);
    if (cardZh2En_)
        cardZh2En_->setMarkdownEnabled(checked);
}

void MainWindow::engineBoxChanged(int index) {
    const QString selectedId = engineBox_->itemText(index);
    const auto *desc = Engines::findById(selectedId);
    if (!desc)
        desc = Engines::findById(Engines::defaultId());

    if (desc->requiresCredentials && desc->hasCredentials && !desc->hasCredentials()) {
        if (!initializing_) {
            if (desc->id == QStringLiteral("OpenAI"))
                enterOpenAIAPI();
            else if (desc->id == QStringLiteral("Baidu"))
                enterBaiduAPI();
        }
        if (!desc->hasCredentials()) {
            const int fallbackIdx = engineBox_->findText(Engines::defaultId(), Qt::MatchFixedString);
            if (fallbackIdx >= 0 && fallbackIdx != index) {
                engineBox_->setCurrentIndex(fallbackIdx);
                return;
            }
            desc = Engines::findById(Engines::defaultId());
        }
    }

    auto inst = engines_.value(desc->id);
    if (!inst) {
        inst = desc->create();
        engines_.insert(desc->id, inst);
    }
    engine_ = inst;
    if (engine_)
        engine_->setAPI();
    SET_PREFFERED_ENGINE(desc->id.toStdString());
    refreshEngineBadges();
}

void MainWindow::summonDictPanel() {
    if (closing_ || screenshot_->isActive())
        return;
    dictPanel_->summon();
}

void MainWindow::openSettingsWindow() {
    if (settingsWindow_) {
        settingsWindow_->raise();
        settingsWindow_->activateWindow();
        return;
    }
    auto *win = new SettingsWindow(this);
    win->setAttribute(Qt::WA_DeleteOnClose);
    connect(win, &SettingsWindow::settingsApplied, this, &MainWindow::onSettingsApplied);
    connect(win, &SettingsWindow::checkUpdateRequested, this, &MainWindow::checkUpdatesManual);
    settingsWindow_ = win;
    win->show();
}

void MainWindow::onSettingsApplied() {
    BasicEngine::setProxy(Settings::PROXY_ADDRESS, Settings::PROXY_PORT, !Settings::PROXY_FLAG);
    for (auto &eng : engines_) {
        if (eng)
            eng->setAPI();
    }
    dictPanel_->applySettings();
    updateManager_->applyProxy();

    applyEditorFont();
    applyGlobalHotkey();

    const auto *prefDesc = Engines::findById(QString::fromStdString(Settings::PREFFERED_ENGINE));
    const QString resolvedId = prefDesc ? prefDesc->id : Engines::defaultId();
    const int engIdx = engineBox_->findText(resolvedId, Qt::MatchFixedString);
    if (engIdx >= 0 && engIdx != engineBox_->currentIndex())
        engineBox_->setCurrentIndex(engIdx);
    refreshEngineBadges();

    if (selectionBtn_->isEnabled())
        selectionBtn_->setChecked(Settings::USE_SELECT_TEXT);
    actionAutoCopyEn_->setChecked(Settings::AUTO_COPY_EN);
    actionStream_->setChecked(Settings::STREAM_OUTPUT);
    actionMarkdownRender_->setChecked(Settings::MARKDOWN_RENDER);
    onTopBtn_->setChecked(Settings::ON_TOP_FLAG);
    actionHideInput_->setChecked(Settings::HIDE_INPUT_FLAG);
    actionMinimalist_->setChecked(Settings::MINIMAL_FLAG);
    resize(std::max(620, _SIZE_WIDTH), std::max(360, _SIZE_HEIGHT));
}

void MainWindow::showMoreMenu() {
    const QPoint anchor = moreBtn_->mapToGlobal(QPoint(moreBtn_->width(), moreBtn_->height() + 4));
    const int menuW = moreMenu_->sizeHint().width();
    moreMenu_->exec(QPoint(anchor.x() - menuW, anchor.y()));
}

void MainWindow::screenshotTranslate() {
    if (closing_ || screenshot_->isActive())
        return;
    ensureEn2ZhVisible();
    cardEn2Zh_->setStatus(tr("正在截图，Esc 或右键取消…"));
    mouseListener_->setIfMouseSelect(false);
    screenshot_->start(this);
}

void MainWindow::checkUpdatesManual() {
    updateManager_->checkForUpdates(false);
}

void MainWindow::checkProxy() {
    const std::string proxy = BasicEngine::getProxy();
    QMessageBox::information(this, tr("检查代理"), tr("当前代理为：%1").arg(QString::fromStdString(proxy)));
}

void MainWindow::setProxy() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("设置 HTTP 代理"));
    dialog.setFixedSize(420, 195);
    UiTheme::applyWindowsTitlebarStyle(&dialog);

    auto *root = new QVBoxLayout(&dialog);
    root->setContentsMargins(24, 20, 24, 18);
    root->setSpacing(14);

    auto *form = new QFormLayout();
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(10);
    auto *proxyEdit = new QLineEdit(&dialog);
    proxyEdit->setPlaceholderText(QStringLiteral("127.0.0.1"));
    proxyEdit->setText(QString::fromStdString(BasicEngine::proxy_address));
    auto *portEdit = new QLineEdit(&dialog);
    portEdit->setPlaceholderText(QStringLiteral("7890"));
    if (BasicEngine::proxy_port > 0)
        portEdit->setText(QString::number(BasicEngine::proxy_port));
    form->addRow(tr("代理地址"), proxyEdit);
    form->addRow(tr("端口"), portEdit);
    root->addLayout(form);
    root->addStretch();

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto *clearBtn = new QPushButton(tr("使用系统代理"), &dialog);
    connect(clearBtn, &QPushButton::clicked, &dialog, [&] {
        BasicEngine::setProxy("", 0, true);
        WRITE_SETTINGS();
        dictPanel_->applySettings();
        updateManager_->applyProxy();
        dialog.accept();
    });
    auto *saveBtn = new QPushButton(tr("保存"), &dialog);
    saveBtn->setProperty("primary", true);
    connect(saveBtn, &QPushButton::clicked, &dialog, [&] {
        const QString addr = proxyEdit->text().trimmed();
        bool ok = false;
        const int port = portEdit->text().trimmed().toInt(&ok);
        if (addr.isEmpty() || !ok || port <= 0 || port > 65535) {
            QMessageBox::warning(&dialog, tr("代理无效"), tr("请输入有效的代理地址与端口。"));
            return;
        }
        BasicEngine::setProxy(addr.toStdString(), port, false);
        WRITE_SETTINGS();
        dictPanel_->applySettings();
        updateManager_->applyProxy();
        dialog.accept();
    });
    btnRow->addWidget(clearBtn);
    btnRow->addWidget(saveBtn);
    root->addLayout(btnRow);
    dialog.exec();
}

void MainWindow::enterOpenAIAPI() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("配置 OpenAI API"));
    dialog.setFixedSize(460, 240);
    UiTheme::applyWindowsTitlebarStyle(&dialog);

    auto *root = new QVBoxLayout(&dialog);
    root->setContentsMargins(24, 20, 24, 18);
    root->setSpacing(12);

    auto *form = new QFormLayout();
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(10);
    auto *baseEdit = new QLineEdit(&dialog);
    baseEdit->setPlaceholderText(QString::fromStdString(Settings::resolve_openai_base_url()));
    baseEdit->setText(QString::fromStdString(_OPENAI_BASE_URL));
    auto *keyEdit = new QLineEdit(&dialog);
    keyEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    keyEdit->setPlaceholderText(QStringLiteral("sk-..."));
    keyEdit->setText(QString::fromStdString(_OPENAI_API_KEY));
    auto *modelEdit = new QLineEdit(&dialog);
    modelEdit->setPlaceholderText(QStringLiteral("gpt-4o-mini"));
    modelEdit->setText(QString::fromStdString(_OPENAI_MODEL));
    form->addRow(QStringLiteral("OpenAI Base URL"), baseEdit);
    form->addRow(QStringLiteral("OpenAI API Key"), keyEdit);
    form->addRow(QStringLiteral("OpenAI Model"), modelEdit);
    root->addLayout(form);
    root->addStretch();

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto *cancelBtn = new QPushButton(tr("取消"), &dialog);
    connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    auto *saveBtn = new QPushButton(tr("保存"), &dialog);
    saveBtn->setProperty("primary", true);
    connect(saveBtn, &QPushButton::clicked, &dialog, [&] {
        SET_OPENAI_BASE_URL(baseEdit->text().trimmed().toStdString());
        SET_OPENAI_API_KEY(keyEdit->text().trimmed().toStdString());
        const QString model = modelEdit->text().trimmed();
        SET_OPENAI_MODEL((model.isEmpty() ? QStringLiteral("gpt-4o-mini") : model).toStdString());
        openaiEngine_->setAPI();
        refreshEngineBadges();
        WRITE_SETTINGS();
        dialog.accept();
    });
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    root->addLayout(btnRow);
    dialog.exec();
}

void MainWindow::enterBaiduAPI() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("配置百度 API"));
    dialog.setFixedSize(440, 200);
    UiTheme::applyWindowsTitlebarStyle(&dialog);

    auto *root = new QVBoxLayout(&dialog);
    root->setContentsMargins(24, 20, 24, 18);
    root->setSpacing(12);

    auto *form = new QFormLayout();
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(10);
    auto *idEdit = new QLineEdit(&dialog);
    idEdit->setText(QString::fromStdString(_BAIDU_APPID));
    auto *keyEdit = new QLineEdit(&dialog);
    keyEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    keyEdit->setText(QString::fromStdString(_BAIDU_KEY));
    form->addRow(tr("百度 App ID"), idEdit);
    form->addRow(tr("百度密钥"), keyEdit);
    root->addLayout(form);
    root->addStretch();

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto *cancelBtn = new QPushButton(tr("取消"), &dialog);
    connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    auto *saveBtn = new QPushButton(tr("保存"), &dialog);
    saveBtn->setProperty("primary", true);
    connect(saveBtn, &QPushButton::clicked, &dialog, [&] {
        SET_BAIDU_APPID(idEdit->text().trimmed().toStdString());
        SET_BAIDU_KEY(keyEdit->text().trimmed().toStdString());
        if (auto eng = engines_.value(QStringLiteral("Baidu")))
            eng->setAPI();
        WRITE_SETTINGS();
        dialog.accept();
    });
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    root->addLayout(btnRow);
    dialog.exec();
}

void MainWindow::setFontZH() {
    bool ok = false;
    const QFont font = QFontDialog::getFont(&ok, cardEn2Zh_->outputView->font(), this, tr("选择中文字体"));
    if (ok) {
        cardZh2En_->inputEdit->setFont(font);
        cardEn2Zh_->outputView->setFont(font);
        cardEn2Zh_->outputView->document()->setDefaultFont(font);
    }
}

void MainWindow::setFontEN() {
    bool ok = false;
    const QFont font = QFontDialog::getFont(&ok, cardEn2Zh_->inputEdit->font(), this, tr("选择英文字体"));
    if (ok) {
        cardEn2Zh_->inputEdit->setFont(font);
        cardZh2En_->outputView->setFont(font);
        cardZh2En_->outputView->document()->setDefaultFont(font);
    }
}

void MainWindow::about() {
    QMessageBox::about(
        this,
        tr("关于"),
        tr("<p style='font-size: 14px; font-weight: 700;'>不太全能的翻译 (Not Powerful Translator) v%1</p>"
           "<p style='font-size: 13px; color: #52525b;'>C++ / Qt 6 原生轻量桌面翻译与查词工具</p>"
           "<p style='font-size: 13px; color: #52525b;'>作者：brilliantrough / pezayo</p>")
            .arg(QStringLiteral(NPT_VERSION_STR)));
}

void MainWindow::openManual() {
    QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/%1/%2")
        .arg(QStringLiteral(NPT_GITHUB_OWNER), QStringLiteral(NPT_GITHUB_REPO))));
}
