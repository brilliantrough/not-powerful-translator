#include "ui/SettingsWindow.h"

#include "app/Settings.h"
#include "app/Version.h"
#include "core/engines/EngineRegistry.h"
#include "core/ocr/OcrBackend.h"
#include "ui/UiTheme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace {

QString buildSettingsStylesheet() {
    return QStringLiteral(R"QSS(
QFrame#settingsSidebar {
    background-color: #fafafa;
    border-right: 1px solid #eceef2;
}
QLabel#sidebarTitle {
    color: #71717a;
    font-size: 12px;
    padding: 4px 12px 6px 12px;
}
QListWidget#settingsNav {
    background: transparent;
    border: none;
    outline: none;
    font-size: 13px;
}
QListWidget#settingsNav::item {
    padding: 0px 12px;
    border-radius: 7px;
    color: #3f3f46;
}
QListWidget#settingsNav::item:hover {
    background-color: #f0f0f3;
    color: #18181b;
}
QListWidget#settingsNav::item:selected {
    background-color: #eff6ff;
    color: #1d4ed8;
}
QScrollArea#settingsScroll {
    background-color: #ffffff;
    border: none;
}
QWidget#settingsPage {
    background-color: #ffffff;
}
QLabel#pageTitle {
    font-size: 18px;
    font-weight: 700;
    color: #18181b;
}
QLabel#pageSubtitle {
    font-size: 12px;
    color: #71717a;
    margin-bottom: 4px;
}
QLabel#fieldHint {
    font-size: 12px;
    color: #52525b;
    background-color: #f8fafc;
    border: 1px solid #e2e8f0;
    border-radius: 8px;
    padding: 10px 12px;
}
QFrame#sectionDivider {
    background-color: #eceef2;
    border: none;
}
QFrame#settingsFooter {
    background-color: #fafafa;
    border-top: 1px solid #eceef2;
}
)QSS");
}

QLabel *makeFormLabel(const QString &text) {
    auto *lbl = new QLabel(text);
    lbl->setMinimumWidth(128);
    lbl->setStyleSheet(QStringLiteral("font-size: 13px; color: #27272a;"));
    return lbl;
}

QScrollArea *wrapScrollPage(
    const QString &title,
    const QString &subtitle,
    QFormLayout *form,
    const QList<QWidget *> &extraWidgets = {}) {
    auto *page = new QWidget();
    page->setObjectName(QStringLiteral("settingsPage"));
    auto *outer = new QVBoxLayout(page);
    outer->setContentsMargins(28, 18, 28, 18);
    outer->setSpacing(10);

    auto *titleLbl = new QLabel(title, page);
    titleLbl->setObjectName(QStringLiteral("pageTitle"));
    auto *subLbl = new QLabel(subtitle, page);
    subLbl->setObjectName(QStringLiteral("pageSubtitle"));
    subLbl->setWordWrap(true);
    auto *divider = new QFrame(page);
    divider->setObjectName(QStringLiteral("sectionDivider"));
    divider->setFixedHeight(1);

    outer->addWidget(titleLbl);
    outer->addWidget(subLbl);
    outer->addWidget(divider);

    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFormAlignment(Qt::AlignTop);
    form->setHorizontalSpacing(18);
    form->setVerticalSpacing(9);
    outer->addLayout(form);

    for (QWidget *w : extraWidgets)
        outer->addWidget(w);

    outer->addStretch();

    auto *scroll = new QScrollArea();
    scroll->setObjectName(QStringLiteral("settingsScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(page);
    return scroll;
}

} // namespace

SettingsWindow::SettingsWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle(tr("统一设置 · Not Powerful Translator"));
    setWindowIcon(QIcon(QStringLiteral(":/IDI_ICON1")));
    resize(780, 620);
    setMinimumSize(680, 500);
    buildUi();
    setStyleSheet(buildSettingsStylesheet());
    UiTheme::applyWindowsTitlebarStyle(this);
}

void SettingsWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    UiTheme::applyWindowsTitlebarStyle(this);
}

void SettingsWindow::buildUi() {
    auto *central = new QWidget(this);
    auto *mainLayout = new QVBoxLayout(central);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    auto *body = new QWidget(central);
    auto *bodyLayout = new QHBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(0);

    auto *sidebar = new QFrame(body);
    sidebar->setObjectName(QStringLiteral("settingsSidebar"));
    sidebar->setFixedWidth(176);
    auto *sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(12, 18, 12, 14);
    sideLayout->setSpacing(4);

    auto *sideTitle = new QLabel(tr("偏好设置"), sidebar);
    sideTitle->setObjectName(QStringLiteral("sidebarTitle"));
    sideLayout->addWidget(sideTitle);

    navList_ = new QListWidget(sidebar);
    navList_->setObjectName(QStringLiteral("settingsNav"));
    navList_->setFocusPolicy(Qt::NoFocus);
    navList_->setCursor(Qt::PointingHandCursor);
    navList_->setSpacing(2);
    for (const QString &label : {tr("服务与引擎"), tr("快捷键与更新"), tr("运行与外观"), tr("OCR（预留）")}) {
        auto *item = new QListWidgetItem(label);
        item->setSizeHint(QSize(0, 36));
        navList_->addItem(item);
    }
    sideLayout->addWidget(navList_, 1);

    pages_ = new QStackedWidget(body);

    // ---- 1. 服务与引擎 ----
    {
        auto *form = new QFormLayout();
        engineCombo_ = new QComboBox();
        engineCombo_->addItems(Engines::availableIds());
        const auto *curDesc = Engines::findById(QString::fromStdString(Settings::PREFFERED_ENGINE));
        const QString resolvedId = curDesc ? curDesc->id : Engines::defaultId();
        const int idx = engineCombo_->findText(resolvedId, Qt::MatchFixedString);
        engineCombo_->setCurrentIndex(idx >= 0 ? idx : 0);
        form->addRow(makeFormLabel(tr("默认翻译引擎")), engineCombo_);

        proxyEdit_ = new QLineEdit();
        proxyEdit_->setPlaceholderText(tr("例如 127.0.0.1:7890（留空则走系统代理）"));
        if (Settings::PROXY_FLAG && !Settings::PROXY_ADDRESS.empty() && Settings::PROXY_PORT > 0) {
            proxyEdit_->setText(QStringLiteral("%1:%2")
                .arg(QString::fromStdString(Settings::PROXY_ADDRESS))
                .arg(Settings::PROXY_PORT));
        }
        form->addRow(makeFormLabel(tr("HTTP 代理")), proxyEdit_);

        openaiBaseEdit_ = new QLineEdit();
        openaiBaseEdit_->setPlaceholderText(QString::fromStdString(Settings::resolve_openai_base_url()));
        openaiBaseEdit_->setText(QString::fromStdString(Settings::OPENAI_BASE_URL));
        form->addRow(makeFormLabel(QStringLiteral("OpenAI Base URL")), openaiBaseEdit_);

        openaiKeyEdit_ = new QLineEdit();
        openaiKeyEdit_->setEchoMode(QLineEdit::PasswordEchoOnEdit);
        openaiKeyEdit_->setPlaceholderText(QStringLiteral("sk-..."));
        openaiKeyEdit_->setText(QString::fromStdString(Settings::OPENAI_API_KEY));
        form->addRow(makeFormLabel(QStringLiteral("OpenAI API Key")), openaiKeyEdit_);

        openaiModelEdit_ = new QLineEdit();
        openaiModelEdit_->setPlaceholderText(QStringLiteral("gpt-4o-mini"));
        openaiModelEdit_->setText(QString::fromStdString(Settings::OPENAI_MODEL));
        form->addRow(makeFormLabel(QStringLiteral("OpenAI Model")), openaiModelEdit_);

        openaiPresetCombo_ = new QComboBox();
        openaiPresetCombo_->addItem(tr("网页 / 论文划词公式还原（推荐）"), QStringLiteral("web_academic"));
        openaiPresetCombo_->addItem(tr("通用流畅翻译（Markdown）"), QStringLiteral("general"));
        openaiPresetCombo_->addItem(tr("自定义系统提示词"), QStringLiteral("custom"));
        const int presetIdx = openaiPresetCombo_->findData(QString::fromStdString(Settings::OPENAI_PROMPT_PRESET));
        openaiPresetCombo_->setCurrentIndex(presetIdx >= 0 ? presetIdx : 0);
        form->addRow(makeFormLabel(tr("OpenAI 翻译预设")), openaiPresetCombo_);

        openaiCustomPromptEdit_ = new QPlainTextEdit();
        openaiCustomPromptEdit_->setFixedHeight(84);
        openaiCustomPromptEdit_->setPlaceholderText(tr("选择「自定义系统提示词」时生效；留空则自动回退到网页/论文公式还原预设。"));
        openaiCustomPromptEdit_->setPlainText(QString::fromStdString(Settings::OPENAI_CUSTOM_PROMPT));
        auto syncCustomPromptEnabled = [this]() {
            const bool isCustom = openaiPresetCombo_->currentData().toString() == QStringLiteral("custom");
            openaiCustomPromptEdit_->setEnabled(isCustom);
        };
        connect(openaiPresetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [syncCustomPromptEnabled](int) {
            syncCustomPromptEnabled();
        });
        syncCustomPromptEnabled();
        form->addRow(makeFormLabel(tr("自定义提示词")), openaiCustomPromptEdit_);

        baiduIdEdit_ = new QLineEdit();
        baiduIdEdit_->setText(QString::fromStdString(Settings::BAIDU_APPID));
        form->addRow(makeFormLabel(tr("百度 App ID")), baiduIdEdit_);

        baiduKeyEdit_ = new QLineEdit();
        baiduKeyEdit_->setEchoMode(QLineEdit::PasswordEchoOnEdit);
        baiduKeyEdit_->setText(QString::fromStdString(Settings::BAIDU_KEY));
        form->addRow(makeFormLabel(tr("百度密钥")), baiduKeyEdit_);

        auto *hint = new QLabel(tr("OpenAI Base URL 请填写完整 API 前缀（应用只追加 /chat/completions，不自动补 /v1）；查词面板的 AI 深化与兜底也共用此配置。"));
        hint->setObjectName(QStringLiteral("fieldHint"));
        hint->setWordWrap(true);
        pages_->addWidget(wrapScrollPage(
            tr("服务与引擎"),
            tr("配置翻译服务、网络代理及 OpenAI 兼容模型参数。"),
            form,
            {hint}));
    }

    // ---- 2. 快捷键与更新 ----
    {
        auto *form = new QFormLayout();
        dictHotkeyEdit_ = new QLineEdit();
        dictHotkeyEdit_->setPlaceholderText(QStringLiteral("Alt+D"));
        dictHotkeyEdit_->setText(QString::fromStdString(Settings::DICT_HOTKEY));
        form->addRow(makeFormLabel(tr("查词面板全局热键")), dictHotkeyEdit_);

        translateHotkeyEdit_ = new QLineEdit();
        translateHotkeyEdit_->setPlaceholderText(QStringLiteral("Alt+Q"));
        translateHotkeyEdit_->setText(QString::fromStdString(Settings::TRANSLATE_HOTKEY));
        form->addRow(makeFormLabel(tr("划词翻译全局热键")), translateHotkeyEdit_);

        autoUpdateCheck_ = new QCheckBox(tr("启动时自动从 GitHub Releases 检查新版本"));
        autoUpdateCheck_->setChecked(Settings::AUTO_CHECK_UPDATE);
        form->addRow(makeFormLabel(tr("自动更新")), autoUpdateCheck_);

        auto *updateRow = new QWidget();
        auto *uhl = new QHBoxLayout(updateRow);
        uhl->setContentsMargins(0, 0, 0, 0);
        uhl->setSpacing(10);
        auto *verLabel = new QLabel(tr("当前版本：v%1").arg(QStringLiteral(NPT_VERSION_STR)), updateRow);
        verLabel->setStyleSheet(QStringLiteral("font-size: 13px; color: #52525b;"));
        auto *checkNowBtn = new QPushButton(tr("立即检查更新"), updateRow);
        checkNowBtn->setCursor(Qt::PointingHandCursor);
        connect(checkNowBtn, &QPushButton::clicked, this, &SettingsWindow::checkUpdateRequested);
        uhl->addWidget(verLabel);
        uhl->addWidget(checkNowBtn);
        uhl->addStretch();
        form->addRow(makeFormLabel(tr("软件版本")), updateRow);

        auto *hint = new QLabel(tr("Windows 上通过原生 RegisterHotKey 注册（默认 Alt+D 查词、Alt+Q 划词翻译）；Linux KDE Wayland 桌面通过系统全局快捷键调用 --dict-selection / --translate-selection，安装脚本会自动配置好相同快捷键。\n发布新版本后，应用会自动比对 GitHub Releases 版本并支持一键下载与原地更新。"));
        hint->setObjectName(QStringLiteral("fieldHint"));
        hint->setWordWrap(true);
        pages_->addWidget(wrapScrollPage(
            tr("快捷键与更新"),
            tr("设置全局查词与划词翻译热键，并管理 GitHub 自动更新检查。"),
            form,
            {hint}));
    }

    // ---- 3. 运行与外观 ----
    {
        auto *form = new QFormLayout();
        selectTextCheck_ = new QCheckBox(tr("启用跨应用划词监听"));
        selectTextCheck_->setChecked(Settings::USE_SELECT_TEXT);
        form->addRow(makeFormLabel(tr("划词翻译")), selectTextCheck_);

        selectionBubbleCheck_ = new QCheckBox(tr("划词后先显示悬浮小图标（点击「译 / 词」再触发）"));
        selectionBubbleCheck_->setChecked(Settings::SHOW_SELECTION_BUBBLE);
        form->addRow(makeFormLabel(tr("触发方式")), selectionBubbleCheck_);

        autoCopyEnCheck_ = new QCheckBox(tr("汉译英完成后自动复制英文结果"));
        autoCopyEnCheck_->setChecked(Settings::AUTO_COPY_EN);
        form->addRow(makeFormLabel(tr("自动复制")), autoCopyEnCheck_);

        streamCheck_ = new QCheckBox(tr("OpenAI 翻译使用流式输出"));
        streamCheck_->setChecked(Settings::STREAM_OUTPUT);
        form->addRow(makeFormLabel(tr("流式响应")), streamCheck_);

        markdownRenderCheck_ = new QCheckBox(tr("译文区启用 Markdown 与数学公式渲染"));
        markdownRenderCheck_->setChecked(Settings::MARKDOWN_RENDER);
        form->addRow(makeFormLabel(tr("Markdown 渲染")), markdownRenderCheck_);

        alwaysOnTopCheck_ = new QCheckBox(tr("翻译主窗口始终置顶"));
        alwaysOnTopCheck_->setChecked(Settings::ON_TOP_FLAG);
        form->addRow(makeFormLabel(tr("窗口置顶")), alwaysOnTopCheck_);

        hideInputCheck_ = new QCheckBox(tr("默认隐藏原文输入栏（仅看译文）"));
        hideInputCheck_->setChecked(Settings::HIDE_INPUT_FLAG);
        form->addRow(makeFormLabel(tr("隐藏输入")), hideInputCheck_);

        minimalModeCheck_ = new QCheckBox(tr("启用极简模式（隐藏顶栏与底注）"));
        minimalModeCheck_->setChecked(Settings::MINIMAL_FLAG);
        form->addRow(makeFormLabel(tr("极简模式")), minimalModeCheck_);

        fontSizeSpin_ = new QSpinBox();
        fontSizeSpin_->setRange(10, 28);
        fontSizeSpin_->setSuffix(QStringLiteral(" pt"));
        fontSizeSpin_->setValue(Settings::FONT_SIZE);
        form->addRow(makeFormLabel(tr("译文区字号")), fontSizeSpin_);

        auto *sizeRow = new QWidget();
        auto *shl = new QHBoxLayout(sizeRow);
        shl->setContentsMargins(0, 0, 0, 0);
        shl->setSpacing(8);
        widthSpin_ = new QSpinBox(sizeRow);
        widthSpin_->setRange(620, 3840);
        widthSpin_->setSuffix(QStringLiteral(" px"));
        widthSpin_->setValue(Settings::SIZE.first);
        heightSpin_ = new QSpinBox(sizeRow);
        heightSpin_->setRange(360, 2160);
        heightSpin_->setSuffix(QStringLiteral(" px"));
        heightSpin_->setValue(Settings::SIZE.second);
        shl->addWidget(widthSpin_);
        shl->addWidget(new QLabel(QStringLiteral("×"), sizeRow));
        shl->addWidget(heightSpin_);
        shl->addStretch();
        form->addRow(makeFormLabel(tr("窗口尺寸")), sizeRow);

        auto *hint = new QLabel(tr("当前界面字体：%1（按操作系统自动匹配 DirectWrite / 原生清晰字体）。")
            .arg(UiTheme::resolveUiFontFamily()));
        hint->setObjectName(QStringLiteral("fieldHint"));
        hint->setWordWrap(true);
        pages_->addWidget(wrapScrollPage(
            tr("运行与外观"),
            tr("调整划词行为、译文区字号和默认窗口形态。"),
            form,
            {hint}));
    }

    // ---- 4. OCR（预留） ----
    {
        auto *form = new QFormLayout();
        ocrLocalCombo_ = new QComboBox();
        ocrEnhancementCombo_ = new QComboBox();
        ocrEnhancementCombo_->addItem(tr("不使用"), QString());
        for (const auto &info : Ocr::backends()) {
            auto *target = info.remote ? ocrEnhancementCombo_ : ocrLocalCombo_;
            target->addItem(info.name + (info.implemented ? QString() : tr("（预留）")), info.id);
        }
        auto selectId = [](QComboBox *combo, const std::string &id) {
            const QString val = QString::fromStdString(id);
            int idx = combo->findData(val);
            if (idx < 0) {
                combo->addItem(QStringLiteral("未知后端（%1）").arg(val), val);
                idx = combo->count() - 1;
            }
            combo->setCurrentIndex(idx);
        };
        selectId(ocrLocalCombo_, Settings::OCR_BACKEND);
        selectId(ocrEnhancementCombo_, Settings::OCR_ENHANCEMENT_BACKEND);
        form->addRow(makeFormLabel(tr("本地 OCR")), ocrLocalCombo_);
        form->addRow(makeFormLabel(tr("云端手动增强")), ocrEnhancementCombo_);

        auto *hint = new QLabel(tr("当前 C++ 版专注划词翻译与查词，截图保持基础预览与保存功能；OCR 后端配置预留，不会自动下载模型或静默上传截图。"));
        hint->setObjectName(QStringLiteral("fieldHint"));
        hint->setWordWrap(true);
        pages_->addWidget(wrapScrollPage(
            tr("OCR（预留）"),
            tr("保持与 Python 版一致的 OCR 后端目录约定，当前阶段搁置扩展。"),
            form,
            {hint}));
    }

    connect(navList_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    navList_->setCurrentRow(0);

    bodyLayout->addWidget(sidebar);
    bodyLayout->addWidget(pages_, 1);

    auto *footer = new QFrame(central);
    footer->setObjectName(QStringLiteral("settingsFooter"));
    auto *fl = new QHBoxLayout(footer);
    fl->setContentsMargins(20, 12, 20, 12);
    fl->setSpacing(10);
    fl->addStretch();

    auto *cancelBtn = new QPushButton(tr("取消"), footer);
    cancelBtn->setCursor(Qt::PointingHandCursor);
    connect(cancelBtn, &QPushButton::clicked, this, &QWidget::close);
    fl->addWidget(cancelBtn);

    auto *applyBtn = new QPushButton(tr("保存并应用"), footer);
    applyBtn->setProperty("primary", true);
    applyBtn->setCursor(Qt::PointingHandCursor);
    connect(applyBtn, &QPushButton::clicked, this, &SettingsWindow::applySettings);
    fl->addWidget(applyBtn);

    mainLayout->addWidget(body, 1);
    mainLayout->addWidget(footer);
    setCentralWidget(central);
}

void SettingsWindow::applySettings() {
    // 校验代理格式（允许留空走系统代理）
    QString rawProxy = proxyEdit_->text().trimmed();
    if (rawProxy.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive))
        rawProxy = rawProxy.mid(7);
    if (rawProxy.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive))
        rawProxy = rawProxy.mid(8);
    if (rawProxy.endsWith('/'))
        rawProxy.chop(1);

    std::string nextProxyAddr;
    int nextProxyPort = 0;
    bool nextProxyFlag = false;
    if (!rawProxy.isEmpty()) {
        const auto parts = rawProxy.split(':');
        bool ok = false;
        const int port = parts.size() == 2 ? parts.at(1).toInt(&ok) : 0;
        if (parts.size() != 2 || parts.at(0).trimmed().isEmpty() || !ok || port <= 0 || port > 65535) {
            QMessageBox::warning(this, tr("代理格式无效"), tr("请填写「主机:端口」格式，例如 127.0.0.1:7890，或留空使用系统代理。"));
            return;
        }
        nextProxyAddr = parts.at(0).trimmed().toStdString();
        nextProxyPort = port;
        nextProxyFlag = true;
    }

    auto nextData = Settings::data.is_object() ? Settings::data : json::object();
    nextData["PREFFERED_ENGINE"] = engineCombo_->currentText().toStdString();
    nextData["PROXY_FLAG"] = nextProxyFlag;
    nextData["PROXY_ADDRESS"] = nextProxyAddr;
    nextData["PROXY_PORT"] = nextProxyPort;
    nextData["OPENAI_BASE_URL"] = openaiBaseEdit_->text().trimmed().toStdString();
    nextData["OPENAI_API_KEY"] = openaiKeyEdit_->text().trimmed().toStdString();
    const QString model = openaiModelEdit_->text().trimmed();
    nextData["OPENAI_MODEL"] = (model.isEmpty() ? QStringLiteral("gpt-4o-mini") : model).toStdString();
    nextData["OPENAI_PROMPT_PRESET"] = openaiPresetCombo_->currentData().toString().toStdString();
    nextData["OPENAI_CUSTOM_PROMPT"] = openaiCustomPromptEdit_->toPlainText().trimmed().toStdString();
    nextData["BAIDU_APPID"] = baiduIdEdit_->text().trimmed().toStdString();
    nextData["BAIDU_KEY"] = baiduKeyEdit_->text().trimmed().toStdString();
    const QString hotkey = dictHotkeyEdit_->text().trimmed();
    nextData["DICT_HOTKEY"] = (hotkey.isEmpty() ? QStringLiteral("Alt+D") : hotkey).toStdString();
    const QString translateHotkey = translateHotkeyEdit_->text().trimmed();
    nextData["TRANSLATE_HOTKEY"] = (translateHotkey.isEmpty() ? QStringLiteral("Alt+Q") : translateHotkey).toStdString();
    nextData["AUTO_CHECK_UPDATE"] = autoUpdateCheck_->isChecked();
    nextData["USE_SELECT_TEXT"] = selectTextCheck_->isChecked();
    nextData["SHOW_SELECTION_BUBBLE"] = selectionBubbleCheck_->isChecked();
    nextData["AUTO_COPY_EN"] = autoCopyEnCheck_->isChecked();
    nextData["STREAM_OUTPUT"] = streamCheck_->isChecked();
    nextData["MARKDOWN_RENDER"] = markdownRenderCheck_->isChecked();
    nextData["ON_TOP_FLAG"] = alwaysOnTopCheck_->isChecked();
    nextData["HIDE_INPUT_FLAG"] = hideInputCheck_->isChecked();
    nextData["MINIMAL_FLAG"] = minimalModeCheck_->isChecked();
    nextData["FONT_SIZE"] = fontSizeSpin_->value();
    nextData["SIZE"] = {{"width", widthSpin_->value()}, {"height", heightSpin_->value()}};
    nextData["OCR_BACKEND"] = ocrLocalCombo_->currentData().toString().toStdString();
    nextData["OCR_ENHANCEMENT_BACKEND"] = ocrEnhancementCombo_->currentData().toString().toStdString();

    if (!Settings::save_settings(nextData)) {
        QMessageBox::warning(this, tr("保存失败"), tr("无法写入配置文件，请检查路径权限。"));
        return;
    }

    // 提交成功后同步静态字段
    Settings::PREFFERED_ENGINE = nextData["PREFFERED_ENGINE"];
    Settings::PROXY_FLAG = nextProxyFlag;
    Settings::PROXY_ADDRESS = nextProxyAddr;
    Settings::PROXY_PORT = nextProxyPort;
    Settings::OPENAI_BASE_URL = nextData["OPENAI_BASE_URL"];
    Settings::OPENAI_API_KEY = nextData["OPENAI_API_KEY"];
    Settings::OPENAI_MODEL = nextData["OPENAI_MODEL"];
    Settings::OPENAI_PROMPT_PRESET = nextData["OPENAI_PROMPT_PRESET"];
    Settings::OPENAI_CUSTOM_PROMPT = nextData["OPENAI_CUSTOM_PROMPT"];
    Settings::BAIDU_APPID = nextData["BAIDU_APPID"];
    Settings::BAIDU_KEY = nextData["BAIDU_KEY"];
    Settings::DICT_HOTKEY = nextData["DICT_HOTKEY"];
    Settings::TRANSLATE_HOTKEY = nextData["TRANSLATE_HOTKEY"];
    Settings::AUTO_CHECK_UPDATE = nextData["AUTO_CHECK_UPDATE"];
    Settings::USE_SELECT_TEXT = nextData["USE_SELECT_TEXT"];
    Settings::SHOW_SELECTION_BUBBLE = nextData["SHOW_SELECTION_BUBBLE"];
    Settings::AUTO_COPY_EN = nextData["AUTO_COPY_EN"];
    Settings::STREAM_OUTPUT = nextData["STREAM_OUTPUT"];
    Settings::MARKDOWN_RENDER = nextData["MARKDOWN_RENDER"];
    Settings::ON_TOP_FLAG = nextData["ON_TOP_FLAG"];
    Settings::HIDE_INPUT_FLAG = nextData["HIDE_INPUT_FLAG"];
    Settings::MINIMAL_FLAG = nextData["MINIMAL_FLAG"];
    Settings::FONT_SIZE = nextData["FONT_SIZE"];
    Settings::SIZE = {widthSpin_->value(), heightSpin_->value()};
    Settings::OCR_BACKEND = nextData["OCR_BACKEND"];
    Settings::OCR_ENHANCEMENT_BACKEND = nextData["OCR_ENHANCEMENT_BACKEND"];

    emit settingsApplied();
    close();
}
