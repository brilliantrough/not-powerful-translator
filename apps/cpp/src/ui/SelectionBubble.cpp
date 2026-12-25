#include "ui/SelectionBubble.h"

#include "ui/UiTheme.h"

#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPushButton>
#include <QScreen>
#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryFile>
#include <unistd.h>
#include "platform/selection/LinuxPointerState.h"
#endif

namespace {

constexpr const char *kBubbleWindowTitle = "npt-selection-bubble";
#ifndef Q_OS_WIN
constexpr const char *kKWinPluginName = "npt_bubble_placer";
constexpr const char *kKWinRuleId = "npt-selection-bubble-rule";
#endif

QString buildBubbleStylesheet() {
    return QStringLiteral(R"QSS(
QFrame#selectionBubbleCard {
    background-color: #ffffff;
    border: 1px solid #d4d4d8;
    border-radius: 8px;
}
QPushButton#bubblePrimaryBtn {
    background-color: #2563eb;
    color: #ffffff;
    border: none;
    border-radius: 6px;
    padding: 4px 10px;
    font-size: 12px;
    font-weight: 700;
}
QPushButton#bubblePrimaryBtn:hover {
    background-color: #1d4ed8;
}
QPushButton#bubbleSecondaryBtn {
    background-color: #f4f4f5;
    color: #27272a;
    border: 1px solid #e4e4e7;
    border-radius: 6px;
    padding: 4px 10px;
    font-size: 12px;
    font-weight: 600;
}
QPushButton#bubbleSecondaryBtn:hover {
    background-color: #eff6ff;
    color: #1d4ed8;
    border-color: #bfdbfe;
}
)QSS");
}

} // namespace

SelectionBubble::SelectionBubble(QWidget *parent) : QWidget(parent) {
    isWayland_ = QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    setWindowTitle(QString::fromLatin1(kBubbleWindowTitle));
    setWindowFlags(
        Qt::Tool
        | Qt::FramelessWindowHint
        | Qt::WindowStaysOnTopHint
        | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, true);

    auto *outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *card = new QFrame(this);
    card->setObjectName(QStringLiteral("selectionBubbleCard"));
    auto *hl = new QHBoxLayout(card);
    hl->setContentsMargins(5, 5, 5, 5);
    hl->setSpacing(5);

    translateBtn_ = new QPushButton(tr("译"), card);
    translateBtn_->setObjectName(QStringLiteral("bubblePrimaryBtn"));
    translateBtn_->setCursor(Qt::PointingHandCursor);
    translateBtn_->setToolTip(tr("翻译选中文本"));
    connect(translateBtn_, &QPushButton::clicked, this, [this] {
        const QString text = pendingText_;
        dismiss();
        if (!text.isEmpty())
            emit translateRequested(text);
    });
    hl->addWidget(translateBtn_);

    dictBtn_ = new QPushButton(tr("词"), card);
    dictBtn_->setObjectName(QStringLiteral("bubbleSecondaryBtn"));
    dictBtn_->setCursor(Qt::PointingHandCursor);
    dictBtn_->setToolTip(tr("词典查词"));
    connect(dictBtn_, &QPushButton::clicked, this, [this] {
        const QString text = pendingText_;
        dismiss();
        if (!text.isEmpty())
            emit dictRequested(text);
    });
    hl->addWidget(dictBtn_);

    outer->addWidget(card);
    setStyleSheet(buildBubbleStylesheet());
    adjustSize();

    autoHideTimer_.setSingleShot(true);
    connect(&autoHideTimer_, &QTimer::timeout, this, &SelectionBubble::dismiss);
    remapTimer_.setSingleShot(true);
    connect(&remapTimer_, &QTimer::timeout, this, &SelectionBubble::presentNow);
    outsideClickTimer_.setInterval(40);
    connect(&outsideClickTimer_, &QTimer::timeout, this, &SelectionBubble::pollOutsideClick);
    // 在 Wayland 启动阶段提前安装 KWin 规则与定位脚本，避免首次划词与 reconfigure 竞态导致失焦
    if (isWayland_)
        QTimer::singleShot(0, this, &SelectionBubble::ensureWaylandPlacerInstalled);
}

SelectionBubble::~SelectionBubble() {
    teardownWaylandPlacer();
}

void SelectionBubble::ensureKWinNoFocusRule() {
#ifdef Q_OS_WIN
    return;
#else
    const QString configDir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (configDir.isEmpty())
        return;
    const QString rcPath = QDir(configDir).filePath(QStringLiteral("kwinrulesrc"));

    QString content;
    if (QFile::exists(rcPath)) {
        QFile in(rcPath);
        if (!in.open(QIODevice::ReadOnly | QIODevice::Text))
            return;
        content = QString::fromUtf8(in.readAll());
    }

    const QString ruleId = QString::fromLatin1(kKWinRuleId);
    static const QRegularExpression ruleSectionRe(QStringLiteral("(?m)^\\[npt-selection-bubble-rule\\]\\s*$"));
    const bool hasSection = ruleSectionRe.match(content).hasMatch();
    static const QRegularExpression generalRe(QStringLiteral("(?ms)^\\[General\\]\\r?\\n(.*?)(?=^\\[|\\Z)"));
    const auto generalMatch = generalRe.match(content);

    QStringList ruleIds;
    if (generalMatch.hasMatch()) {
        const QString genBody = generalMatch.captured(1);
        bool hasRulesLine = false;
        int legacyCount = 0;
        for (const QString &line : genBody.split('\n')) {
            const QString trimmed = line.trimmed();
            if (trimmed.startsWith(QStringLiteral("rules="))) {
                hasRulesLine = true;
                const QString raw = trimmed.mid(6).trimmed();
                for (const QString &id : raw.split(',', Qt::SkipEmptyParts)) {
                    const QString clean = id.trimmed();
                    if (!clean.isEmpty() && !ruleIds.contains(clean))
                        ruleIds << clean;
                }
            } else if (trimmed.startsWith(QStringLiteral("count="))) {
                bool ok = false;
                const int parsed = trimmed.mid(6).trimmed().toInt(&ok);
                if (ok && parsed > 0)
                    legacyCount = parsed;
            }
        }
        // 兼容 Plasma 5 升级遗留的纯数字规则 [1]..[N]（无 rules= 行时保留它们）
        if (!hasRulesLine && legacyCount > 0) {
            for (int i = 1; i <= legacyCount; ++i) {
                const QString numId = QString::number(i);
                const QRegularExpression numRe(QStringLiteral("(?m)^\\[%1\\]\\s*$").arg(numId));
                if (numRe.match(content).hasMatch() && !ruleIds.contains(numId))
                    ruleIds << numId;
            }
        }
    }

    const bool alreadyActive = hasSection && ruleIds.contains(ruleId);
    if (alreadyActive)
        return;

    if (!ruleIds.contains(ruleId))
        ruleIds << ruleId;

    const QString newGeneralSection = QStringLiteral("[General]\ncount=%1\nrules=%2\n")
        .arg(ruleIds.size())
        .arg(ruleIds.join(','));

    QString updated = content;
    if (generalMatch.hasMatch()) {
        // 保留 [General] 中除 count/rules 外的其余键
        QStringList keptLines;
        for (const QString &line : generalMatch.captured(1).split('\n')) {
            if (line.isEmpty() || line.startsWith(QStringLiteral("count=")) || line.startsWith(QStringLiteral("rules=")))
                continue;
            keptLines << line;
        }
        QString replacement = newGeneralSection;
        if (!keptLines.isEmpty())
            replacement += keptLines.join('\n') + '\n';
        replacement += '\n';
        updated.replace(generalMatch.capturedStart(), generalMatch.capturedLength(), replacement);
    } else {
        if (!updated.isEmpty() && !updated.endsWith('\n'))
            updated += '\n';
        if (!updated.isEmpty())
            updated += '\n';
        updated += newGeneralSection;
    }

    if (!hasSection) {
        if (!updated.endsWith('\n'))
            updated += '\n';
        updated += QStringLiteral(
            "\n[%1]\n"
            "Description=Not Powerful Translator 划词浮窗（不抢焦点）\n"
            "above=true\n"
            "aboverule=2\n"
            "acceptfocus=false\n"
            "acceptfocusrule=2\n"
            "fsplevel=4\n"
            "fsplevelrule=2\n"
            "skippager=true\n"
            "skippagerrule=2\n"
            "skipswitcher=true\n"
            "skipswitcherrule=2\n"
            "skiptaskbar=true\n"
            "skiptaskbarrule=2\n"
            "title=%2\n"
            "titlematch=1\n")
            .arg(ruleId, QString::fromLatin1(kBubbleWindowTitle));
    }

    QDir().mkpath(configDir);
    QSaveFile out(rcPath);
    const QByteArray bytes = updated.toUtf8();
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text) || out.write(bytes) != bytes.size() || !out.commit())
        return;

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        QDBusInterface kwin(
            QStringLiteral("org.kde.KWin"),
            QStringLiteral("/KWin"),
            QStringLiteral("org.kde.KWin"),
            bus);
        if (kwin.isValid())
            kwin.call(QStringLiteral("reconfigure"));
    }
#endif
}

void SelectionBubble::ensureWaylandPlacerInstalled() {
#ifdef Q_OS_WIN
    return;
#else
    if (!isWayland_ || kwinPlacerLoaded_ || kwinPlacerAttempted_)
        return;
    kwinPlacerAttempted_ = true;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;

    QDBusInterface scripting(
        QStringLiteral("org.kde.KWin"),
        QStringLiteral("/Scripting"),
        QStringLiteral("org.kde.kwin.Scripting"),
        bus);
    if (!scripting.isValid())
        return;

    // 写入并重载 KWin acceptfocus=false 窗口规则，保证浮窗映射时永不抢占原窗口焦点
    ensureKWinNoFocusRule();

    // 清理异常退出可能遗留的同名脚本
    scripting.call(QStringLiteral("unloadScript"), QString::fromLatin1(kKWinPluginName));

    const QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const QString baseDir = (!runtimeDir.isEmpty() && QDir(runtimeDir).exists())
        ? runtimeDir
        : QDir::tempPath();

    auto scriptFile = std::make_unique<QTemporaryFile>(baseDir + QStringLiteral("/npt-kwin-bubble-XXXXXX.js"));
    if (!scriptFile->open())
        return;
    scriptFile->setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    const QByteArray js = QStringLiteral(R"JS(
function nptPlaceBubble(w) {
    if (!w || w.pid !== %1 || w.caption !== "npt-selection-bubble") return;
    var pos = workspace.cursorPos;
    var scr = (typeof workspace.screenAt === "function" && workspace.screenAt(pos)) ? workspace.screenAt(pos) : workspace.activeScreen;
    var area = workspace.clientArea(KWin.PlacementArea, scr, workspace.currentDesktop);
    var fw = w.frameGeometry.width || 96;
    var fh = w.frameGeometry.height || 38;
    var x = Math.round(pos.x + 12);
    var y = Math.round(pos.y + 14);
    if (x + fw > area.x + area.width - 8)
        x = Math.round(pos.x - fw - 12);
    if (y + fh > area.y + area.height - 8)
        y = Math.round(pos.y - fh - 12);
    x = Math.max(area.x + 8, x);
    y = Math.max(area.y + 8, y);
    w.keepAbove = true;
    w.skipTaskbar = true;
    w.skipPager = true;
    w.skipSwitcher = true;
    w.frameGeometry = { x: x, y: y, width: fw, height: fh };
}
workspace.windowAdded.connect(nptPlaceBubble);
)JS").arg(static_cast<qulonglong>(::getpid())).toUtf8();
    if (scriptFile->write(js) != js.size() || !scriptFile->flush())
        return;

    const QDBusReply<int> loadReply = scripting.call(
        QStringLiteral("loadScript"),
        scriptFile->fileName(),
        QString::fromLatin1(kKWinPluginName));
    if (!loadReply.isValid() || loadReply.value() < 0)
        return;

    QDBusInterface scriptObj(
        QStringLiteral("org.kde.KWin"),
        QStringLiteral("/Scripting/Script%1").arg(loadReply.value()),
        QStringLiteral("org.kde.kwin.Script"),
        bus);
    if (!scriptObj.isValid()) {
        scripting.call(QStringLiteral("unloadScript"), QString::fromLatin1(kKWinPluginName));
        return;
    }
    scriptObj.call(QStringLiteral("run"));

    kwinScriptFile_ = std::move(scriptFile);
    kwinPlacerLoaded_ = true;
#endif
}

void SelectionBubble::teardownWaylandPlacer() {
#ifndef Q_OS_WIN
    if (kwinPlacerLoaded_) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (bus.isConnected()) {
            QDBusInterface scripting(
                QStringLiteral("org.kde.KWin"),
                QStringLiteral("/Scripting"),
                QStringLiteral("org.kde.kwin.Scripting"),
                bus);
            if (scripting.isValid())
                scripting.call(QStringLiteral("unloadScript"), QString::fromLatin1(kKWinPluginName));
        }
        kwinPlacerLoaded_ = false;
    }
    kwinScriptFile_.reset();
#endif
}

void SelectionBubble::presentNow() {
    if (pendingText_.isEmpty())
        return;
    hovered_ = underMouse();
#ifdef Q_OS_WIN
    const bool anyPressed = ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)
        || ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0)
        || ((GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0);
    seenAllButtonsUp_ = !anyPressed;
    if (auto hwnd = reinterpret_cast<HWND>(winId())) {
        const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST);
    }
    show();
    UiTheme::applyWindowsRoundedCorners(this);
    if (auto hwnd = reinterpret_cast<HWND>(winId())) {
        // 用 SWP_NOACTIVATE + SWP_FRAMECHANGED 刷新扩展样式并置顶，避免触发前景窗口失焦
        SetWindowPos(
            hwnd,
            HWND_TOPMOST,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    }
#else
    seenAllButtonsUp_ = (LinuxPointerState::queryAnyMouseButton() == LinuxPointerState::ButtonState::Released);
    show();
    if (!isWayland_)
        raise();
#endif
    syncBoundsState(true);
    autoHideTimer_.start(3500);
    outsideClickTimer_.start();
}

void SelectionBubble::pollOutsideClick() {
    if (!isVisible()) {
        outsideClickTimer_.stop();
        return;
    }

#ifdef Q_OS_WIN
    const bool anyPressed = ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)
        || ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0)
        || ((GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0);
    if (!anyPressed) {
        seenAllButtonsUp_ = true;
        return;
    }
    if (!seenAllButtonsUp_)
        return;
    if (hovered_ || underMouse())
        return;
    POINT pt{};
    RECT rc{};
    if (GetCursorPos(&pt) && GetWindowRect(reinterpret_cast<HWND>(winId()), &rc)
        && pt.x >= rc.left && pt.x <= rc.right && pt.y >= rc.top && pt.y <= rc.bottom) {
        return;
    }
    dismiss();
#else
    const auto state = LinuxPointerState::queryAnyMouseButton();
    if (state == LinuxPointerState::ButtonState::Unknown) {
        // 当前环境无 /dev/input 读权限，停止轮询并依赖选区清空与自动超时隐藏
        outsideClickTimer_.stop();
        return;
    }
    if (state == LinuxPointerState::ButtonState::Released) {
        seenAllButtonsUp_ = true;
        return;
    }
    if (!seenAllButtonsUp_)
        return;
    if (hovered_ || underMouse())
        return;
    dismiss();
#endif
}

void SelectionBubble::showAt(const QString &text, const QPoint &cursorGlobalPos) {
    const QString cleaned = text.trimmed();
    if (cleaned.isEmpty())
        return;
    pendingText_ = cleaned;
    remapTimer_.stop();
    adjustSize();

    if (isWayland_) {
        ensureWaylandPlacerInstalled();
        // Wayland 需完成 unmap 再重新映射，才能触发 KWin windowAdded 重新定位到新光标位置
        if (isVisible()) {
            outsideClickTimer_.stop();
            hide();
            syncBoundsState(false);
            remapTimer_.start(20);
            return;
        }
    } else {
        QScreen *screen = QGuiApplication::screenAt(cursorGlobalPos);
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        if (screen) {
            const QRect avail = screen->availableGeometry();
            int x = cursorGlobalPos.x() + 12;
            int y = cursorGlobalPos.y() + 14;
            if (x + width() > avail.right() - 8)
                x = std::max(avail.left() + 8, cursorGlobalPos.x() - width() - 12);
            if (y + height() > avail.bottom() - 8)
                y = std::max(avail.top() + 8, cursorGlobalPos.y() - height() - 12);
            move(x, y);
        }
    }

    presentNow();
}

void SelectionBubble::dismiss() {
    outsideClickTimer_.stop();
    remapTimer_.stop();
    autoHideTimer_.stop();
    hovered_ = false;
    seenAllButtonsUp_ = false;
    pendingText_.clear();
    hide();
    syncBoundsState(false);
}

void SelectionBubble::syncBoundsState(bool visibleOverride) {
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
    visibleAtomic_.store(visibleOverride, std::memory_order_release);
}

void SelectionBubble::syncBoundsState() {
    syncBoundsState(isVisible());
}

bool SelectionBubble::shouldSuppressMouse(int x, int y) const {
    if (!visibleAtomic_.load(std::memory_order_acquire))
        return false;
    return x >= leftAtomic_.load(std::memory_order_relaxed)
        && x <= rightAtomic_.load(std::memory_order_relaxed)
        && y >= topAtomic_.load(std::memory_order_relaxed)
        && y <= bottomAtomic_.load(std::memory_order_relaxed);
}

void SelectionBubble::enterEvent(QEnterEvent *event) {
    hovered_ = true;
    autoHideTimer_.stop();
    QWidget::enterEvent(event);
}

void SelectionBubble::leaveEvent(QEvent *event) {
    hovered_ = false;
    if (isVisible())
        autoHideTimer_.start(1000);
    QWidget::leaveEvent(event);
}

void SelectionBubble::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        dismiss();
        return;
    }
    QWidget::keyPressEvent(event);
}

void SelectionBubble::moveEvent(QMoveEvent *event) {
    QWidget::moveEvent(event);
    syncBoundsState();
}

void SelectionBubble::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    syncBoundsState();
}

#ifdef Q_OS_WIN
bool SelectionBubble::nativeEvent(const QByteArray &eventType, void *message, qintptr *result) {
    if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
        auto *msg = static_cast<MSG *>(message);
        if (msg && msg->message == WM_MOUSEACTIVATE) {
            if (result)
                *result = MA_NOACTIVATE;
            return true;
        }
    }
    return QWidget::nativeEvent(eventType, message, result);
}
#endif
