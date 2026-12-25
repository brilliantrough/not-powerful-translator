import uuid

from PySide6.QtCore import QObject, QTimer, QUrl, Signal, Slot, SLOT
from PySide6.QtDBus import QDBusConnection, QDBusMessage, QDBusObjectPath, QDBusPendingCallWatcher
from PySide6.QtGui import QImage


class PortalScreenshot(QObject):
    captured = Signal(QImage)
    canceled = Signal()
    failed = Signal(str)

    service = "org.freedesktop.portal.Desktop"
    interface = "org.freedesktop.portal.Request"

    def __init__(self, parent):
        super().__init__(parent)
        self.bus = QDBusConnection.sessionBus()
        self.path = ""
        self.done = False
        self.timer = QTimer(self)
        self.timer.setSingleShot(True)
        self.timer.setInterval(120000)
        self.timer.timeout.connect(lambda: self._fail("等待系统截图超时"))

    def start(self):
        if not self.bus.isConnected():
            self._fail("无法连接桌面 D-Bus，系统截图不可用")
            return
        token = "npt_" + uuid.uuid4().hex
        sender = self.bus.baseService()[1:].replace(".", "_")
        self.path = f"/org/freedesktop/portal/desktop/request/{sender}/{token}"
        if not self._connect():
            self._fail("无法订阅系统截图结果")
            return
        message = QDBusMessage.createMethodCall(
            self.service, "/org/freedesktop/portal/desktop",
            "org.freedesktop.portal.Screenshot", "Screenshot")
        message.setArguments(["", {"interactive": True, "handle_token": token}])
        watcher = QDBusPendingCallWatcher(self.bus.asyncCall(message), self)
        watcher.finished.connect(self._requested)
        self.timer.start()

    def _connect(self):
        return self.bus.connect(self.service, self.path, self.interface, "Response",
                                self, SLOT("response(uint,QVariantMap)"))

    def _disconnect(self):
        if self.path:
            self.bus.disconnect(self.service, self.path, self.interface, "Response",
                                self, SLOT("response(uint,QVariantMap)"))

    @Slot(QDBusPendingCallWatcher)
    def _requested(self, watcher):
        reply = watcher.reply()
        watcher.deleteLater()
        if self.done:
            return
        if reply.type() == QDBusMessage.ErrorMessage:
            self._fail("系统截图不可用：" + reply.errorMessage())
            return
        arguments = reply.arguments()
        if len(arguments) != 1 or not isinstance(arguments[0], QDBusObjectPath) or not arguments[0].path():
            self._fail("系统返回了无效的截图请求")
            return
        path = arguments[0].path()
        if path != self.path:
            self._disconnect()
            self.path = path
            if not self._connect():
                self._fail("无法订阅系统截图结果")

    @Slot("uint", "QVariantMap")
    def response(self, status, results):
        if self.done:
            return
        if status == 1:
            self.cancel()
        elif status != 0:
            self._fail("系统拒绝截图或截图失败")
        else:
            uri = results.get("uri", "")
            url = QUrl(uri) if isinstance(uri, str) else QUrl()
            if not url.isLocalFile():
                self._fail("系统未返回本地截图文件")
                return
            image = QImage(url.toLocalFile())
            if image.isNull():
                self._fail("无法读取系统截图")
                return
            self._finish()
            self.captured.emit(image)

    def _finish(self, abort=False):
        self.done = True
        self.timer.stop()
        self._disconnect()
        if abort and self.path:
            message = QDBusMessage.createMethodCall(self.service, self.path, self.interface, "Close")
            self.bus.asyncCall(message)
        self.deleteLater()

    def _fail(self, message):
        if not self.done:
            self._finish(abort=True)
            self.failed.emit(message)

    def cancel(self):
        if not self.done:
            self._finish(abort=True)
            self.canceled.emit()
