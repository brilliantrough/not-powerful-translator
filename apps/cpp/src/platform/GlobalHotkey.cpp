#include "platform/GlobalHotkey.h"

#include <QCoreApplication>
#include <QStringList>

#ifdef Q_OS_WIN
#include <windows.h>

namespace {

bool parseWinShortcut(const QString &shortcut, UINT &modifiers, UINT &vk) {
    modifiers = 0;
    vk = 0;
    const QStringList parts = shortcut.split('+', Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return false;
    for (const QString &raw : parts) {
        const QString token = raw.trimmed().toLower();
        if (token == QStringLiteral("alt")) {
            modifiers |= MOD_ALT;
        } else if (token == QStringLiteral("ctrl") || token == QStringLiteral("control")) {
            modifiers |= MOD_CONTROL;
        } else if (token == QStringLiteral("shift")) {
            modifiers |= MOD_SHIFT;
        } else if (token == QStringLiteral("win") || token == QStringLiteral("meta") || token == QStringLiteral("super")) {
            modifiers |= MOD_WIN;
        } else if (token == QStringLiteral("space")) {
            vk = VK_SPACE;
        } else if (token.size() == 1) {
            const QChar ch = token.at(0).toUpper();
            if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))
                vk = static_cast<UINT>(ch.unicode());
        } else if (token.startsWith('f')) {
            bool ok = false;
            const int fn = token.mid(1).toInt(&ok);
            if (ok && fn >= 1 && fn <= 12)
                vk = static_cast<UINT>(VK_F1 + fn - 1);
        }
    }
    return modifiers != 0 && vk != 0;
}

} // namespace
#endif

GlobalHotkey::GlobalHotkey(int id, QObject *parent) : QObject(parent), id_(id) {
    if (auto *app = QCoreApplication::instance())
        app->installNativeEventFilter(this);
}

GlobalHotkey::~GlobalHotkey() {
    unregister();
    if (auto *app = QCoreApplication::instance())
        app->removeNativeEventFilter(this);
}

bool GlobalHotkey::registerShortcut(const QString &shortcut) {
    unregister();
    shortcut_ = shortcut.trimmed();
#ifdef Q_OS_WIN
    UINT mods = 0;
    UINT vk = 0;
    if (!parseWinShortcut(shortcut_, mods, vk))
        return false;
    registered_ = RegisterHotKey(nullptr, id_, mods | MOD_NOREPEAT, vk) != FALSE;
    return registered_;
#else
    return false;
#endif
}

void GlobalHotkey::unregister() {
#ifdef Q_OS_WIN
    if (registered_) {
        UnregisterHotKey(nullptr, id_);
        registered_ = false;
    }
#else
    registered_ = false;
#endif
}

bool GlobalHotkey::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) {
    Q_UNUSED(result);
#ifdef Q_OS_WIN
    if (registered_ && (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG")) {
        auto *msg = static_cast<MSG *>(message);
        if (msg && msg->message == WM_HOTKEY && static_cast<int>(msg->wParam) == id_) {
            emit activated();
            return true;
        }
    }
#else
    Q_UNUSED(eventType);
    Q_UNUSED(message);
#endif
    return false;
}
