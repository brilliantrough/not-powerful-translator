import json
import re

from PySide6.QtCore import QObject, QTimer, QUrl, QUrlQuery, Signal
from PySide6.QtNetwork import QNetworkAccessManager, QNetworkProxy, QNetworkReply, QNetworkRequest


class SSEDecoder:
    def __init__(self):
        self.buffer = b""
        self.data = []
        self.first_line = True

    def feed(self, chunk, final=False):
        self.buffer += chunk
        events = []
        while match := re.search(rb"[\r\n]", self.buffer):
            index = match.start()
            if self.buffer[index:] == b"\r" and not final:
                break
            end = index + (2 if self.buffer[index:index + 2] == b"\r\n" else 1)
            line, self.buffer = self.buffer[:index], self.buffer[end:]
            if self.first_line:
                line = line.removeprefix(b"\xef\xbb\xbf")
                self.first_line = False
            if not line:
                if self.data:
                    events.append(b"\n".join(self.data).decode("utf-8"))
                    self.data.clear()
            elif line.startswith(b"data:"):
                self.data.append(line[5:].removeprefix(b" "))
            elif line == b"data":
                self.data.append(b"")
        return events


class TranslationRequest(QObject):
    text = Signal(str)
    finished = Signal(str, str)

    def __init__(self, engine, method, url, parser, *, params=None, body=None,
                 headers=None, stream=False, attempts=1):
        super().__init__(engine)
        address = QUrl(url)
        if params:
            query = QUrlQuery(address)
            for key, value in params.items():
                query.addQueryItem(key, bytes(QUrl.toPercentEncoding(str(value))).decode("ascii"))
            address.setQuery(query)
        self.request = QNetworkRequest(address)
        self.request.setTransferTimeout(10000)
        for key, value in (headers or {}).items():
            self.request.setRawHeader(key.encode(), value.encode())
        self.engine = engine
        self.method = method
        self.body = body or b""
        self.parser = parser
        self.stream = stream
        self.attempts = attempts
        self.attempt = 0
        self.reply = None
        self.result = ""
        self.stopped = False
        self._start()

    def _start(self):
        if self.stopped:
            return
        self.attempt += 1
        self.buffer = bytearray()
        self.decoder = SSEDecoder()
        self.stream_complete = False
        self.is_sse = False
        self.reply = (self.engine.network.get(self.request) if self.method == "GET"
                      else self.engine.network.post(self.request, self.body))
        self.reply.readyRead.connect(self._read)
        self.reply.finished.connect(self._on_finished)

    def _read(self, final=False):
        reply = self.reply
        chunk = bytes(reply.readAll()) if reply.bytesAvailable() else b""
        content_type = bytes(reply.rawHeader("Content-Type")).lower()
        self.is_sse = (self.stream and content_type.split(b";", 1)[0].strip() == b"text/event-stream"
                       and reply.attribute(QNetworkRequest.Attribute.HttpStatusCodeAttribute) == 200)
        if not self.is_sse:
            self.buffer.extend(chunk)
            return
        try:
            for event in self.decoder.feed(chunk, final):
                if event.strip() == "[DONE]":
                    self._finish("成功")
                    return
                data = json.loads(event)
                self._check_error(data)
                choices = data["choices"]
                if not isinstance(choices, list):
                    raise ValueError("流式响应缺少 choices")
                if not choices:
                    continue
                choice = choices[0]
                if not isinstance(choice, dict) or not isinstance(choice.get("delta"), dict):
                    raise ValueError("流式响应缺少 delta")
                content = choice["delta"].get("content")
                if content is not None:
                    self._text(content)
                    if self.stopped:
                        return
                if choice.get("finish_reason") is not None:
                    self.stream_complete = True
        except (ValueError, KeyError, IndexError, TypeError) as error:
            self._finish(f"失败：无效的流式响应（{error}）")

    @staticmethod
    def _check_error(data):
        if isinstance(data, dict) and "error" in data:
            error = data["error"]
            raise ValueError(error.get("message", str(error)) if isinstance(error, dict) else str(error))

    def _text(self, text):
        if not isinstance(text, str):
            raise ValueError("译文不是字符串")
        self.result += text
        if text:
            self.text.emit(text)

    def _on_finished(self):
        self._read(final=True)
        if self.stopped:
            return
        reply = self.reply
        status = reply.attribute(QNetworkRequest.Attribute.HttpStatusCodeAttribute) or 0
        if reply.error() != QNetworkReply.NetworkError.NoError or status != 200:
            if self.attempt < self.attempts and not self.result and (status == 0 or status >= 500):
                self._release()
                QTimer.singleShot(0, self._start)
                return
            message = f"HTTP {status}" if status else reply.errorString()
            try:
                data = json.loads(self.buffer)
                self._check_error(data)
                if isinstance(data, dict) and "error_msg" in data:
                    message += "：" + str(data["error_msg"])
            except ValueError as error:
                if not isinstance(error, json.JSONDecodeError):
                    message += "：" + str(error)
            self._finish("失败：" + message)
        elif self.is_sse:
            complete = self.stream_complete and not self.decoder.buffer and not self.decoder.data
            self._finish("成功" if complete else "失败：流式响应提前结束")
        else:
            try:
                data = json.loads(self.buffer)
                self._check_error(data)
                self._text(self.parser(data))
                self._finish("成功")
            except (ValueError, KeyError, IndexError, TypeError) as error:
                self._finish(f"失败：无效的服务响应（{error}）")

    def _release(self):
        reply, self.reply = self.reply, None
        if reply is not None:
            reply.readyRead.disconnect(self._read)
            reply.finished.disconnect(self._on_finished)
            if not reply.isFinished():
                reply.abort()
            reply.deleteLater()

    def _finish(self, status):
        if self.stopped:
            return
        self.stopped = True
        self._release()
        self.finished.emit(self.result, status)
        self.deleteLater()

    def cancel(self):
        self._finish("已取消")


class NetworkEngine(QObject):
    def __init__(self):
        super().__init__()
        self.network = QNetworkAccessManager(self)

    def setProxy(self, address="127.0.0.1", port=7890, unset=False):
        proxy = QNetworkProxy() if unset else QNetworkProxy(
            QNetworkProxy.ProxyType.HttpProxy, address, port)
        self.network.setProxy(proxy)

    def send(self, method, parser, **kwargs):
        """返回异步请求：text 为增量，finished 为累计译文和最终状态；cancel 中止请求。"""
        return TranslationRequest(self, method, self.url, parser, **kwargs)
