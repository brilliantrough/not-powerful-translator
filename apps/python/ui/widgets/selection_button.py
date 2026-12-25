import time

from PySide6.QtCore import QPoint, QSize, Qt
from PySide6.QtGui import QCursor, QIcon
from PySide6.QtWidgets import QPushButton

from app.runtime_state import (
    GlobalConditionVariables,
    MutableSharedSettings,
    set_MOUSE_LISTEN_KEEP_GOING,
)
from assets import resources_rc  # noqa: F401  # registers Qt :/ resources


class CustomButton(QPushButton):
    def __init__(self, parent, mouse_listener):
        super().__init__()
        self.parent = parent

        mouse_listener.clickOutsideButton.connect(self.handleFocusLoss)

        self.setWindowFlags(Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint)
        self.setAttribute(Qt.WA_TranslucentBackground)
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
        self.clicked.connect(self.onClick)

    def moveToMousePosition(self):
        pos = QCursor.pos()
        self.move(pos.x(), pos.y())
        self.showNormal()

    def onClick(self):
        self.hide()
        set_MOUSE_LISTEN_KEEP_GOING(True)
        MutableSharedSettings.POP_BUTTON = False
        with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
            GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.notify_all()
        if self.parent.isHidden() or self.parent.isMinimized():
            time.sleep(0.15)
            self.parent.moveToMousePosition()

    def handleFocusLoss(self, x, y):
        if not self.frameGeometry().contains(QPoint(x, y)):
            self.hide()
            set_MOUSE_LISTEN_KEEP_GOING(False)
            with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
                GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.notify_all()
            MutableSharedSettings.POP_BUTTON = False
