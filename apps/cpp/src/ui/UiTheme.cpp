#include "ui/UiTheme.h"

#include <QApplication>
#include <QEvent>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QMenu>
#include <QObject>
#include <QStringList>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#endif

namespace UiTheme {

namespace {

QStringList platformFontCandidates() {
#ifdef Q_OS_WIN
    return {QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Microsoft YaHei"), QStringLiteral("Segoe UI")};
#elif defined(Q_OS_MACOS)
    return {QStringLiteral("PingFang SC"), QStringLiteral("Hiragino Sans GB"), QStringLiteral("Helvetica Neue")};
#else
    return {
        QStringLiteral("Noto Sans CJK SC"),
        QStringLiteral("Source Han Sans SC"),
        QStringLiteral("Source Han Sans CN"),
        QStringLiteral("思源黑体"),
        QStringLiteral("Noto Sans SC"),
        QStringLiteral("WenQuanYi Micro Hei")
    };
#endif
}

const char *const kBundledFontResources[] = {
    ":/fonts/KaTeX_Main-Regular.ttf",
    ":/fonts/KaTeX_Main-Italic.ttf",
    ":/fonts/KaTeX_Main-Bold.ttf",
    ":/fonts/KaTeX_Main-BoldItalic.ttf",
    ":/fonts/KaTeX_Math-Italic.ttf",
    ":/fonts/KaTeX_Math-BoldItalic.ttf",
    ":/fonts/KaTeX_AMS-Regular.ttf",
};

const char *const kPerClassFontOverrides[] = {
    "QAbstractItemView",
    "QMenu",
    "QMenuBar",
    "QMessageBox",
    "QStatusBar"
};

#ifdef Q_OS_WIN
COLORREF hexToColorRef(const QString &hex) {
    QString clean = hex.trimmed();
    if (clean.startsWith('#'))
        clean.remove(0, 1);
    if (clean.size() != 6)
        return RGB(255, 255, 255);
    const int r = clean.mid(0, 2).toInt(nullptr, 16);
    const int g = clean.mid(2, 2).toInt(nullptr, 16);
    const int b = clean.mid(4, 2).toInt(nullptr, 16);
    return RGB(r, g, b);
}

class PopupPolishFilter final : public QObject {
public:
    explicit PopupPolishFilter(QObject *parent = nullptr) : QObject(parent) {}

protected:
    bool eventFilter(QObject *obj, QEvent *event) override {
        if (event->type() == QEvent::Show) {
            if (auto *widget = qobject_cast<QWidget *>(obj)) {
                const bool isPopup = qobject_cast<QMenu *>(widget) != nullptr
                    || ((widget->windowFlags() & Qt::WindowType_Mask) == Qt::Popup);
                if (isPopup)
                    applyWindowsRoundedCorners(widget);
            }
        }
        return false;
    }
};
#endif

} // namespace

void configureHighDpi() {
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
}

QStringList loadBundledFonts() {
    static QStringList cachedFamilies;
    static bool loaded = false;
    if (loaded)
        return cachedFamilies;
    loaded = true;
    for (const char *res : kBundledFontResources) {
        const int id = QFontDatabase::addApplicationFont(QString::fromLatin1(res));
        if (id < 0)
            continue;
        for (const QString &fam : QFontDatabase::applicationFontFamilies(id)) {
            if (!cachedFamilies.contains(fam))
                cachedFamilies << fam;
        }
    }
    return cachedFamilies;
}

QString resolveUiFontFamily() {
    const QStringList candidates = platformFontCandidates();
    const QStringList families = QFontDatabase::families();
    if (families.isEmpty())
        return candidates.first();
    for (const QString &candidate : candidates) {
        for (const QString &fam : families) {
            if (fam.compare(candidate, Qt::CaseInsensitive) == 0)
                return fam;
        }
    }
    return candidates.first();
}

QString buildCssFontStack(const QString &primary) {
    QStringList ordered;
    if (!primary.isEmpty())
        ordered << primary;
    for (const QString &item : platformFontCandidates()) {
        if (!ordered.contains(item))
            ordered << item;
    }
    ordered << QStringLiteral("sans-serif");
    QStringList quoted;
    quoted.reserve(ordered.size());
    for (const QString &name : ordered)
        quoted << (name.contains(' ') ? QStringLiteral("\"%1\"").arg(name) : name);
    return quoted.join(QStringLiteral(", "));
}

QFont makeUiFont(double pointSize, QFont::Weight weight) {
    QFont font(resolveUiFontFamily());
    font.setPointSizeF(pointSize);
    font.setWeight(weight);
    // Windows Qt6 默认 GDI FullHinting 在 125%/150% 缩放下易造成中文横画断笔；
    // PreferNoHinting 走原生 DirectWrite 平滑抗锯齿，观感与 Windows 11 设置一致。
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}

void applyWindowsTitlebarStyle(QWidget *widget, const QString &captionHex, const QString &borderHex) {
#ifdef Q_OS_WIN
    if (!widget)
        return;
    const auto hwnd = reinterpret_cast<HWND>(widget->winId());
    if (!hwnd)
        return;
    const BOOL dark = FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    const COLORREF caption = hexToColorRef(captionHex);
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    const COLORREF border = hexToColorRef(borderHex);
    DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
#else
    Q_UNUSED(widget);
    Q_UNUSED(captionHex);
    Q_UNUSED(borderHex);
#endif
}

void applyWindowsRoundedCorners(QWidget *widget) {
#ifdef Q_OS_WIN
    if (!widget)
        return;
    const auto hwnd = reinterpret_cast<HWND>(widget->winId());
    if (!hwnd)
        return;
    const DWORD pref = 2 /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &pref, sizeof(pref));
#else
    Q_UNUSED(widget);
#endif
}

QString buildAppStylesheet() {
    return QStringLiteral(R"QSS(
QWidget {
    color: #18181b;
}
QMainWindow, QDialog {
    background-color: #ffffff;
}
QMenu {
    background-color: #ffffff;
    border: 1px solid #d4d4d8;
    border-radius: 0px;
    padding: 5px;
    font-size: 13px;
    color: #18181b;
}
QMenu::item {
    padding: 6px 26px 6px 12px;
    margin: 1px 0;
    border-radius: 6px;
    background: transparent;
}
QMenu::item:selected {
    background-color: #eff6ff;
    color: #1d4ed8;
}
QMenu::item:disabled {
    color: #a1a1aa;
}
QMenu::separator {
    height: 1px;
    background: #eceef2;
    margin: 4px 8px;
}
QMenu::indicator {
    width: 15px;
    height: 15px;
    margin-left: 4px;
    border-radius: 4px;
    border: 1px solid #cbd5e1;
    background-color: #ffffff;
}
QMenu::indicator:checked {
    background-color: #2563eb;
    border-color: #2563eb;
    image: url(:/check.svg);
}
QWidget#appCanvas {
    background-color: #f6f7f9;
}
QFrame#appHeader {
    background-color: #ffffff;
    border-bottom: 1px solid #eceef2;
}
QFrame#modeSegment {
    background-color: #f4f4f5;
    border-radius: 9px;
}
QPushButton#modeSegmentBtn {
    background-color: transparent;
    color: #52525b;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 4px 12px;
    font-size: 13px;
}
QPushButton#modeSegmentBtn:hover {
    color: #18181b;
    background-color: #eceef2;
}
QPushButton#modeSegmentBtn:checked {
    background-color: #ffffff;
    color: #18181b;
    border: 1px solid #e4e4e7;
}
QComboBox#engineSelect {
    background-color: #f4f4f5;
    border: 1px solid #e4e4e7;
    border-radius: 8px;
    padding: 4px 26px 4px 11px;
    color: #18181b;
    font-size: 13px;
    min-height: 22px;
}
QComboBox#engineSelect:hover {
    background-color: #eceef2;
    border-color: #d4d4d8;
}
QComboBox#engineSelect:focus {
    background-color: #ffffff;
    border: 1px solid #2563eb;
}
QPushButton#chipToggle {
    background-color: #f4f4f5;
    color: #71717a;
    border: 1px solid #e4e4e7;
    border-radius: 8px;
    padding: 4px 11px;
    font-size: 13px;
}
QPushButton#chipToggle:hover {
    background-color: #eceef2;
    color: #18181b;
}
QPushButton#chipToggle:checked {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #bfdbfe;
}
QPushButton#chipToggle:checked:hover {
    background-color: #dbeafe;
}
QPushButton#dictTrigger {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #dbeafe;
    border-radius: 8px;
    padding: 4px 11px;
    font-size: 13px;
}
QPushButton#dictTrigger:hover {
    background-color: #dbeafe;
    border-color: #bfdbfe;
}
QPushButton#dictTrigger:pressed {
    background-color: #bfdbfe;
}
QPushButton#headerIconBtn {
    background-color: transparent;
    border: 1px solid transparent;
    border-radius: 8px;
    padding: 0px;
}
QPushButton#headerIconBtn:hover {
    background-color: #f4f4f5;
    border-color: #e4e4e7;
}
QPushButton#headerIconBtn:pressed {
    background-color: #e4e4e7;
}
QPushButton#headerIconBtn:checked {
    background-color: #eff6ff;
    border: 1px solid #bfdbfe;
}
QFrame#headerDivider {
    background-color: #e4e4e7;
    border: none;
}
QFrame#translateCard {
    background-color: #ffffff;
    border: 1px solid #e4e4e7;
    border-radius: 14px;
}
QWidget#sourcePane {
    background-color: transparent;
}
QWidget#targetPane {
    background-color: #fbfbfc;
    border-top-right-radius: 13px;
    border-bottom-right-radius: 13px;
}
QWidget#targetPane[fullWidth="true"] {
    border-top-left-radius: 13px;
    border-bottom-left-radius: 13px;
}
QFrame#paneDivider {
    background-color: #eceef2;
    border: none;
}
QFrame#paneHeaderDivider {
    background-color: #f1f1f4;
    border: none;
}
QLabel#paneLangLabel {
    color: #71717a;
    font-size: 12px;
}
QLabel#engineBadge {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #dbeafe;
    border-radius: 5px;
    padding: 1px 7px;
    font-size: 12px;
}
QPushButton#ghostMiniBtn {
    background-color: transparent;
    color: #52525b;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 3px 8px;
    font-size: 12px;
}
QPushButton#ghostMiniBtn:hover {
    background-color: #eceef2;
    color: #18181b;
}
QPushButton#ghostMiniBtn:pressed {
    background-color: #e4e4e7;
}
QPushButton#ghostMiniBtn:checked {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #bfdbfe;
}
QPushButton#ghostMiniBtn[copied="true"] {
    background-color: #ecfdf5;
    color: #15803d;
    border: 1px solid #bbf7d0;
}
QPushButton#translateActionBtn {
    background-color: #2563eb;
    color: #ffffff;
    border: 1px solid #2563eb;
    border-radius: 6px;
    padding: 3px 11px;
    font-size: 12px;
}
QPushButton#translateActionBtn:hover {
    background-color: #1d4ed8;
    border-color: #1d4ed8;
}
QPushButton#translateActionBtn:pressed {
    background-color: #1e40af;
}
QLabel#paneMetaHint {
    color: #a1a1aa;
    font-size: 12px;
}
QLabel#statusLabel {
    color: #71717a;
    font-size: 12px;
}
QLabel#statusLabel[state="busy"] {
    color: #2563eb;
}
QLabel#statusLabel[state="ok"] {
    color: #15803d;
}
QLabel#statusLabel[state="error"] {
    color: #dc2626;
}
QPlainTextEdit {
    background-color: #f7f7f9;
    border: 1px solid #e4e4e7;
    border-radius: 10px;
    padding: 10px 12px;
    color: #18181b;
    selection-background-color: #dbeafe;
    selection-color: #18181b;
}
QPlainTextEdit:focus {
    background-color: #ffffff;
    border: 1px solid #2563eb;
}
QTextBrowser {
    background-color: #ffffff;
    border: 1px solid #e4e4e7;
    border-radius: 10px;
    padding: 10px 12px;
    color: #18181b;
    selection-background-color: #dbeafe;
    selection-color: #18181b;
}
QPlainTextEdit#cardInput, QPlainTextEdit#cardInput:focus {
    background-color: transparent;
    border: none;
    border-radius: 0px;
    padding: 12px 16px;
}
QTextBrowser#cardOutput {
    background-color: transparent;
    border: none;
    border-radius: 0px;
    padding: 12px 16px;
}
QLineEdit, QComboBox, QSpinBox {
    background-color: #f7f7f9;
    border: 1px solid #e4e4e7;
    border-radius: 8px;
    padding: 6px 10px;
    color: #18181b;
    font-size: 13px;
    min-height: 20px;
}
QComboBox {
    padding: 5px 28px 5px 11px;
}
QSpinBox {
    padding: 5px 26px 5px 10px;
}
QLineEdit:hover, QComboBox:hover, QSpinBox:hover {
    border-color: #cbd5e1;
    background-color: #f4f4f6;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus {
    background-color: #ffffff;
    border: 1px solid #2563eb;
}
QComboBox::drop-down {
    border: none;
    width: 26px;
    subcontrol-origin: padding;
    subcontrol-position: top right;
}
QComboBox::down-arrow {
    image: url(:/chevron-down.svg);
    width: 12px;
    height: 12px;
}
QComboBox QAbstractItemView {
    background-color: #ffffff;
    border: 1px solid #d4d4d8;
    border-radius: 0px;
    padding: 4px;
    outline: none;
    selection-background-color: #eff6ff;
    selection-color: #1d4ed8;
}
QComboBox QAbstractItemView::item {
    min-height: 28px;
    padding: 4px 10px;
    border-radius: 5px;
}
QSpinBox::up-button, QSpinBox::down-button {
    subcontrol-origin: border;
    width: 22px;
    border: none;
    background: transparent;
}
QSpinBox::up-button {
    subcontrol-position: top right;
    border-top-right-radius: 7px;
}
QSpinBox::down-button {
    subcontrol-position: bottom right;
    border-bottom-right-radius: 7px;
}
QSpinBox::up-button:hover, QSpinBox::down-button:hover {
    background-color: #e4e4e7;
}
QSpinBox::up-arrow {
    image: url(:/chevron-up.svg);
    width: 10px;
    height: 10px;
}
QSpinBox::down-arrow {
    image: url(:/chevron-down.svg);
    width: 10px;
    height: 10px;
}
QCheckBox {
    spacing: 7px;
    font-size: 13px;
    color: #27272a;
}
QCheckBox::indicator {
    width: 16px;
    height: 16px;
    border-radius: 4px;
    border: 1px solid #cbd5e1;
    background-color: #ffffff;
}
QCheckBox::indicator:hover {
    border-color: #2563eb;
}
QCheckBox::indicator:checked {
    background-color: #2563eb;
    border-color: #2563eb;
    image: url(:/check.svg);
}
QPushButton {
    background-color: #f4f4f5;
    color: #18181b;
    border: 1px solid #e4e4e7;
    border-radius: 8px;
    padding: 6px 14px;
    font-size: 13px;
}
QPushButton:hover {
    background-color: #e4e4e7;
    border-color: #d4d4d8;
}
QPushButton:pressed {
    background-color: #d4d4d8;
}
QPushButton[primary="true"] {
    background-color: #2563eb;
    color: #ffffff;
    border: 1px solid #2563eb;
    font-weight: 700;
}
QPushButton[primary="true"]:hover {
    background-color: #1d4ed8;
    border-color: #1d4ed8;
}
QPushButton[primary="true"]:pressed {
    background-color: #1e40af;
}
QPushButton[primary="true"]:disabled {
    background-color: #93c5fd;
    border-color: #93c5fd;
}
QProgressBar {
    background-color: #f4f4f5;
    border: 1px solid #e4e4e7;
    border-radius: 6px;
    height: 10px;
    text-align: center;
    font-size: 11px;
    color: #52525b;
}
QProgressBar::chunk {
    background-color: #2563eb;
    border-radius: 5px;
}
QScrollBar:vertical {
    background: transparent;
    width: 7px;
    margin: 4px 1px;
}
QScrollBar::handle:vertical {
    background: #d4d4d8;
    border-radius: 3px;
    min-height: 28px;
}
QScrollBar::handle:vertical:hover {
    background: #a1a1aa;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
    background: none;
    height: 0px;
}
QScrollBar:horizontal {
    background: transparent;
    height: 7px;
    margin: 1px 4px;
}
QScrollBar::handle:horizontal {
    background: #d4d4d8;
    border-radius: 3px;
    min-width: 28px;
}
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal,
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
    background: none;
    width: 0px;
}
)QSS");
}

QString applyAppTheme(QApplication &app) {
    loadBundledFonts();
    const QString family = resolveUiFontFamily();
    const QFont font = makeUiFont(10.5);
    // 必须先 setStyleSheet 再按类名 setFont：Windows Qt6 的 setStyleSheet 会重刷系统类字体表
    app.setStyleSheet(buildAppStylesheet());
    app.setFont(font);
    for (const char *cls : kPerClassFontOverrides)
        app.setFont(font, cls);
#ifdef Q_OS_WIN
    if (!app.property("_npt_popup_filter_installed").toBool()) {
        app.installEventFilter(new PopupPolishFilter(&app));
        app.setProperty("_npt_popup_filter_installed", true);
    }
#endif
    return family;
}

} // namespace UiTheme
