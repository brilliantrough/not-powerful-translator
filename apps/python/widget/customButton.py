from PySide6.QtCore import QPoint, QSize, Qt
from PySide6.QtGui import QCursor, QIcon
from PySide6.QtWidgets import QPushButton

import icon_rc  # noqa: F401  # registers Qt :/ resources
from utils.settings import (
    GlobalConditionVariables,
    MutableSharedSettings,
    set_MOUSE_LISTEN_KEEP_GOING,
)


class CustomButton(QPushButton):
    def __init__(self, parent, mouse_listener):
        super().__init__()
        self.parent = parent

        # Connect the signal from MouseListener
        mouse_listener.clickOutsideButton.connect(self.handleFocusLoss)

        # 设置无边框和总是在最前
        self.setWindowFlags(Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint)
        # 设置窗口透明属性
        self.setAttribute(Qt.WA_TranslucentBackground)  # 添加这行来设置窗口透明
        self.setStyleSheet(
            """
            QPushButton {
                background-color: rgba(255, 255, 255, 0.96);
                border: 1px solid #d4d4d8;
                border-radius: 18px;
            }
            QPushButton:hover {
                background-color: #eff6ff;
                border-color: #93c5fd;
            }
            QPushButton:pressed {
                background-color: #dbeafe;
                border-color: #2563eb;
            }
            """
        )

        self.setFixedSize(36, 36)
        self.setCursor(Qt.PointingHandCursor)

        self.setIcon(QIcon(":/candy.ico"))
        self.setIconSize(QSize(22, 22))

    def moveToMousePosition(self):
        pos = QCursor.pos()
        self.move(pos.x(), pos.y())
        self.showNormal()  # Restore the window if it is minimized

    def onClick(self):
        self.hide()

    def handleFocusLoss(self, x, y):
        # Logic to handle focus loss
        if not self.frameGeometry().contains(QPoint(x, y)):
            # print("handleFocusLoss", self.pos(), self.size(), x, y)
            self.hide()
            set_MOUSE_LISTEN_KEEP_GOING(False)
            with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
                GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.notify_all()
            MutableSharedSettings.POP_BUTTON = False
