from PySide6.QtCore import Qt
from PySide6.QtWidgets import QPushButton, QTextBrowser


class CustomTextBrowser(QTextBrowser):
    def __init__(self, parent=None, *, show_floating_copy: bool = True):
        super(CustomTextBrowser, self).__init__(parent)
        self._show_floating_copy = show_floating_copy
        self.copyButton = QPushButton(self)
        self.copyButton.setFixedSize(28, 28)
        self.copyButton.setToolTip("复制译文")
        self.copyButton.setStyleSheet(
            """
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
        """
        )
        self.copyButton.setCursor(Qt.PointingHandCursor)
        self.copyButton.clicked.connect(self.copyText)
        self.copyButton.hide()

    def enterEvent(self, event):
        if self._show_floating_copy:
            self.adjustButtonPosition()
            self.copyButton.show()
        super(CustomTextBrowser, self).enterEvent(event)

    def leaveEvent(self, event):
        self.copyButton.hide()
        super(CustomTextBrowser, self).leaveEvent(event)

    def resizeEvent(self, event):
        self.adjustButtonPosition()
        super(CustomTextBrowser, self).resizeEvent(event)

    def adjustButtonPosition(self):
        scrollbar_width = 10 if self.verticalScrollBar().isVisible() else 0
        self.copyButton.move(
            max(0, self.width() - self.copyButton.width() - scrollbar_width - 8),
            8,
        )

    def copyText(self):
        self.selectAll()
        self.copy()
        self.moveCursor(self.textCursor().End)
