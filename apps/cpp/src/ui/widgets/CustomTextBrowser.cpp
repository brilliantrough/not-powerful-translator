//
// Created by pzy123 on 4/15/2024.
//
#include "ui/widgets/CustomTextBrowser.h"

#include <QEnterEvent>
#include <algorithm>

CustomTextBrowser::CustomTextBrowser(QWidget *parent, bool showFloatingCopy)
    : QTextBrowser(parent), showFloatingCopy_(showFloatingCopy) {
    copyButton = new QPushButton(this);
    copyButton->setFixedSize(28, 28);
    copyButton->setToolTip(tr("复制译文"));
    copyButton->setCursor(Qt::PointingHandCursor);
    copyButton->setStyleSheet(QStringLiteral(R"QSS(
        QPushButton {
            image: url(:/copy.svg);
            background-color: rgba(255, 255, 255, 0.92);
            border: 1px solid #e4e4e7;
            border-radius: 6px;
            padding: 4px;
        }
        QPushButton:hover {
            background-color: #f4f4f5;
            border-color: #cbd5e1;
        }
        QPushButton:pressed {
            background-color: #e4e4e7;
            border-color: #a1a1aa;
        }
    )QSS"));
    connect(copyButton, &QPushButton::clicked, this, &CustomTextBrowser::copyText);
    copyButton->hide();
}

void CustomTextBrowser::adjustCopyButtonPosition() {
    const int scrollbarWidth = verticalScrollBar()->isVisible() ? 10 : 0;
    const int x = std::max(0, width() - copyButton->width() - scrollbarWidth - 8);
    copyButton->move(x, 8);
}

void CustomTextBrowser::enterEvent(QEnterEvent *event) {
    QTextBrowser::enterEvent(event);
    if (showFloatingCopy_) {
        adjustCopyButtonPosition();
        copyButton->show();
    }
}

void CustomTextBrowser::leaveEvent(QEvent *event) {
    QTextBrowser::leaveEvent(event);
    copyButton->hide();
}

void CustomTextBrowser::resizeEvent(QResizeEvent *event) {
    QTextBrowser::resizeEvent(event);
    adjustCopyButtonPosition();
}

void CustomTextBrowser::copyText() {
    selectAll();
    copy();
    moveCursor(QTextCursor::End);
}
