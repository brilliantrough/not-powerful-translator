import os
import sys

from PySide6.QtCore import QObject, QPoint, QPointF, QRectF, Qt, QTimer, Signal
from PySide6.QtGui import QColor, QCursor, QImage, QPainter, QPen
from PySide6.QtWidgets import QApplication, QWidget


class RegionSelector(QWidget):
    selected = Signal(QImage)
    canceled = Signal()

    def __init__(self, screen, image):
        super().__init__(None, Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint)
        self.setScreen(screen)
        self.setGeometry(screen.geometry())
        self.setCursor(Qt.CrossCursor)
        self.setFocusPolicy(Qt.StrongFocus)
        self.setAccessibleName("截图选区，拖动或方向键选择，Enter 确认，Esc 或右键取消")
        self.image = image
        self.origin = QPointF()
        self.endpoint = QPointF()
        self.selecting = False

    def selection(self):
        return QRectF(self.origin, self.endpoint).normalized().intersected(QRectF(self.rect()))

    def mousePressEvent(self, event):
        if event.button() == Qt.RightButton:
            self.canceled.emit()
        elif event.button() == Qt.LeftButton:
            self.origin = self.endpoint = event.position()
            self.selecting = True
            self.setFocus()
            self.update()

    def mouseMoveEvent(self, event):
        if self.selecting:
            self.endpoint = event.position()
            self.update()

    def mouseReleaseEvent(self, event):
        if event.button() != Qt.LeftButton or not self.selecting:
            return
        self.endpoint = event.position()
        self._accept_selection()

    def _accept_selection(self):
        area = self.selection()
        if area.width() < 1 or area.height() < 1:
            self.selecting = False
            self.update()
            return
        scale = self.image.devicePixelRatio()
        pixels = QRectF(area.topLeft() * scale, area.bottomRight() * scale).toRect().intersected(self.image.rect())
        self.selected.emit(self.image.copy(pixels))

    def keyPressEvent(self, event):
        if event.key() == Qt.Key_Escape:
            self.canceled.emit()
        elif event.key() in (Qt.Key_Return, Qt.Key_Enter):
            if self.selecting:
                self._accept_selection()
        elif event.key() in (Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down):
            if not self.selecting:
                point = self.mapFromGlobal(QCursor.pos())
                self.origin = self.endpoint = QPointF(point if self.rect().contains(point) else self.rect().center())
                self.selecting = True
            step = 10 if event.modifiers() & Qt.ShiftModifier else 1
            dx = step * ((event.key() == Qt.Key_Right) - (event.key() == Qt.Key_Left))
            dy = step * ((event.key() == Qt.Key_Down) - (event.key() == Qt.Key_Up))
            self.endpoint = QPointF(min(self.width(), max(0, self.endpoint.x() + dx)),
                                   min(self.height(), max(0, self.endpoint.y() + dy)))
            self.update()
        else:
            super().keyPressEvent(event)

    def closeEvent(self, event):
        self.canceled.emit()
        event.accept()

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.drawImage(QPointF(), self.image)
        painter.fillRect(self.rect(), QColor(0, 0, 0, 125))
        area = self.selection()
        if self.selecting and not area.isEmpty():
            painter.save()
            painter.setClipRect(area)
            painter.drawImage(QPointF(), self.image)
            painter.restore()
            painter.setPen(QPen(QColor("#66b5ff"), 2))
            painter.drawRect(area)
        hint = "拖动 / 方向键选区 · Enter 确认 · Esc / 右键取消"
        box = painter.fontMetrics().boundingRect(hint).adjusted(-12, -8, 12, 8)
        box.moveTopLeft(QPoint(16, 16))
        painter.fillRect(box, QColor(24, 28, 34))
        painter.setPen(Qt.white)
        painter.drawText(box, Qt.AlignCenter, hint)


class ScreenCapture(QObject):
    captured = Signal(QImage)
    canceled = Signal()
    failed = Signal(str)

    def __init__(self, parent=None):
        super().__init__(parent)
        self.active = False
        self.owner = None
        self.overlays = []
        self.portal = None
        self.timer = QTimer(self)
        self.timer.setSingleShot(True)
        self.timer.setInterval(150)
        self.timer.timeout.connect(self._capture)
        QApplication.instance().screenAdded.connect(lambda screen: self.cancel())
        QApplication.instance().screenRemoved.connect(lambda screen: self.cancel())

    def start(self, owner=None):
        if self.active:
            return
        self.active = True
        self.owner = owner if owner is not None and owner.isVisible() else None
        if self.owner is not None:
            self.owner.hide()
        self.timer.start()

    def _capture(self):
        wayland = sys.platform.startswith("linux") and (
            QApplication.platformName().startswith("wayland")
            or os.environ.get("XDG_SESSION_TYPE", "").lower() == "wayland"
            or bool(os.environ.get("WAYLAND_DISPLAY"))
        )
        if wayland:
            from .portal import PortalScreenshot

            self.portal = PortalScreenshot(self)
            self.portal.captured.connect(self._captured)
            self.portal.canceled.connect(self.cancel)
            self.portal.failed.connect(self._failed)
            self.portal.start()
            return
        screens = QApplication.screens()
        images = [screen.grabWindow(0).toImage() for screen in screens]
        if not screens or any(image.isNull() for image in images):
            self._failed("无法读取屏幕，请检查当前桌面的截图权限")
            return
        for screen, image in zip(screens, images):
            overlay = RegionSelector(screen, image)
            overlay.selected.connect(self._captured)
            overlay.canceled.connect(self.cancel)
            self.overlays.append(overlay)
        for overlay in self.overlays:
            overlay.show()
        target = QApplication.screenAt(QCursor.pos())
        for overlay in self.overlays:
            if overlay.screen() == target:
                overlay.raise_()
                overlay.activateWindow()
                overlay.setFocus()

    def _finish(self, restore=True):
        self.active = False
        self.timer.stop()
        owner, self.owner = self.owner, None
        if restore and owner is not None:
            owner.show()
            owner.raise_()
            owner.activateWindow()
        overlays, self.overlays = self.overlays, []
        for overlay in overlays:
            overlay.close()
            overlay.deleteLater()
        if self.portal is not None:
            portal, self.portal = self.portal, None
            portal.cancel()

    def _captured(self, image):
        if self.active:
            self._finish()
            if image.isNull():
                self.failed.emit("截图为空")
            else:
                image.setDevicePixelRatio(1)
                self.captured.emit(image)

    def _failed(self, message):
        if self.active:
            self._finish()
            self.failed.emit(message)

    def cancel(self, restore=True):
        if self.active:
            self._finish(restore)
            self.canceled.emit()
