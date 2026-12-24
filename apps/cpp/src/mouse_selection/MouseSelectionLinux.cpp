#include "mouse_selection/MouseSelection.h"

#include <QClipboard>
#include <QCursor>
#include <QGuiApplication>

MouseSelection::MouseSelection(QObject *parent) : QObject(parent) {
    auto *clipboard = QGuiApplication::clipboard();
    connect(clipboard, &QClipboard::selectionChanged, this, [this, clipboard]() {
        if (!if_mouse_select || clipboard->ownsSelection())
            return;
        const QPoint pos = QCursor::pos();
        if (shouldSuppress(pos.x(), pos.y()))
            return;
        const auto selected = clipboard->text(QClipboard::Selection);
        if (!selected.isEmpty() && selected != QString::fromStdString(last_selected_text)) {
            current_selected_text = selected.toStdString();
            last_selected_text = current_selected_text;
            emit passSelectedText(selected);
        }
    });
}

MouseSelection::~MouseSelection() = default;

void MouseSelection::setSuppressCheck(SuppressCallback callback) {
    std::lock_guard<std::mutex> lock(suppressMutex_);
    suppressCheck_ = std::move(callback);
}

bool MouseSelection::shouldSuppress(int x, int y) const {
    SuppressCallback cb;
    {
        std::lock_guard<std::mutex> lock(suppressMutex_);
        cb = suppressCheck_;
    }
    return cb ? cb(x, y) : false;
}

void MouseSelection::setIfMouseSelect(bool enabled) {
    if_mouse_select = enabled;
}

bool MouseSelection::isAvailable() const {
    return QGuiApplication::clipboard()->supportsSelection();
}
