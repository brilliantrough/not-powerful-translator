#include "mouse_selection/MouseSelection.h"
#include <QClipboard>
#include <QGuiApplication>

MouseSelection::MouseSelection(QObject *parent) : QObject(parent) {
    auto* clipboard = QGuiApplication::clipboard();
    connect(clipboard, &QClipboard::selectionChanged, this, [this, clipboard]() {
        if (!if_mouse_select || clipboard->ownsSelection()) {
            return;
        }
        const auto text = clipboard->text(QClipboard::Selection);
        if (!text.isEmpty() && text != QString::fromStdString(last_selected_text)) {
            current_selected_text = text.toStdString();
            last_selected_text = current_selected_text;
            emit passSelectedText(text);
        }
    });
}

MouseSelection::~MouseSelection() = default;

void MouseSelection::setIfMouseSelect(bool enabled) {
    if_mouse_select = enabled;
}

bool MouseSelection::isAvailable() const {
    return QGuiApplication::clipboard()->supportsSelection();
}
