"""独立轻量 Spotlight 查词浮窗：有道公开词典为主，OpenAI 模型一键深化/兜底。"""

from __future__ import annotations

import html
import time

from PySide6.QtCore import QEvent, QPoint, Qt, QTimer
from PySide6.QtGui import QColor, QCursor, QGuiApplication, QKeyEvent
from PySide6.QtWidgets import (
    QApplication,
    QFrame,
    QGraphicsDropShadowEffect,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QPushButton,
    QTextBrowser,
    QVBoxLayout,
    QWidget,
)

from utils.dict_engine import (
    DICT_AI_PROMPT,
    DictEntry,
    YoudaoDictEngine,
    create_ai_dict_engine,
    format_entry_plain_text,
    has_configured_openai_key,
)
from utils.settings import setProxy

_PANEL_WIDTH = 620
_CARD_STYLE = """
QFrame#dictCard {
    background-color: #ffffff;
    border: 1px solid #dce2ea;
    border-radius: 14px;
}
QLabel#dictBadge {
    background-color: #eef2ff;
    color: #3730a3;
    border-radius: 7px;
    padding: 4px 9px;
    font-size: 12px;
    font-weight: 600;
}
QLineEdit#dictInput {
    border: none;
    background: transparent;
    color: #0f172a;
    font-size: 16px;
    padding: 6px 4px;
    selection-background-color: #c7d2fe;
    selection-color: #0f172a;
}
QPushButton#dictActionBtn {
    background-color: #f1f5f9;
    color: #334155;
    border: 1px solid #e2e8f0;
    border-radius: 7px;
    padding: 5px 10px;
    font-size: 12px;
    font-weight: 500;
}
QPushButton#dictActionBtn:hover {
    background-color: #e2e8f0;
    color: #0f172a;
}
QPushButton#dictActionBtn:checked {
    background-color: #e0e7ff;
    border-color: #818cf8;
    color: #3730a3;
}
QPushButton#dictAiBtn {
    background-color: #4f46e5;
    color: #ffffff;
    border: none;
    border-radius: 7px;
    padding: 5px 11px;
    font-size: 12px;
    font-weight: 600;
}
QPushButton#dictAiBtn:hover {
    background-color: #4338ca;
}
QPushButton#dictAiBtn:disabled {
    background-color: #a5b4fc;
}
QListWidget#dictSuggest {
    border: none;
    border-top: 1px solid #f1f5f9;
    background: transparent;
    outline: none;
    padding: 4px 6px;
    font-size: 13px;
}
QListWidget#dictSuggest::item {
    padding: 6px 10px;
    border-radius: 6px;
    color: #1e293b;
}
QListWidget#dictSuggest::item:selected,
QListWidget#dictSuggest::item:hover {
    background-color: #eef2ff;
    color: #1e1b4b;
}
QTextBrowser#dictResult {
    border: none;
    border-top: 1px solid #f1f5f9;
    background: transparent;
    padding: 8px 14px 10px 14px;
    color: #1e293b;
    font-size: 14px;
}
QLabel#dictStatus {
    color: #64748b;
    font-size: 11px;
    padding: 2px 14px 8px 14px;
}
"""


def render_dict_card_html(
    entry: DictEntry | None,
    *,
    dict_status: str = "",
    ai_text: str = "",
    ai_status: str = "",
) -> str:
    """将词典条目与可选 AI 深化内容渲染为简洁 HTML 卡片。"""
    parts: list[str] = [
        "<style>"
        "body { font-family: 'Microsoft YaHei UI', 'PingFang SC', 'Noto Sans CJK SC', sans-serif; color: #1e293b; margin: 0; }"
        ".head { font-size: 22px; font-weight: 700; color: #0f172a; }"
        ".tag { background: #eef2ff; color: #4338ca; font-size: 11px; padding: 1px 6px; border-radius: 4px; }"
        ".phones { color: #475569; font-size: 13px; margin: 4px 0 10px 0; }"
        ".sense { margin: 4px 0; line-height: 1.5; }"
        ".pos { color: #4f46e5; font-weight: 700; margin-right: 6px; }"
        ".sec { margin-top: 11px; font-size: 12px; font-weight: 700; color: #64748b; }"
        ".wfs { color: #475569; font-size: 12px; margin-top: 8px; }"
        ".phr { margin: 3px 0; font-size: 13px; }"
        ".phr-hw { font-weight: 600; color: #0f172a; }"
        ".ex-en { margin: 5px 0 1px 0; font-size: 13px; color: #0f172a; }"
        ".ex-zh { margin: 0 0 4px 0; font-size: 12px; color: #64748b; }"
        ".empty { color: #64748b; font-size: 13px; margin: 6px 0; }"
        ".ai-box { margin-top: 12px; padding-top: 10px; border-top: 1px dashed #cbd5e1; }"
        ".ai-title { font-size: 12px; font-weight: 700; color: #4338ca; margin-bottom: 6px; }"
        ".ai-body { font-size: 13px; line-height: 1.6; color: #1e293b; white-space: pre-wrap; }"
        "</style>"
    ]

    if entry is not None:
        tags_html = " ".join(f"<span class='tag'>{html.escape(t)}</span>" for t in entry.exam_tags[:5])
        parts.append(f"<div><span class='head'>{html.escape(entry.headword or entry.query)}</span> {tags_html}</div>")
        phones = []
        if entry.us_phone:
            phones.append(f"美 /{html.escape(entry.us_phone)}/")
        if entry.uk_phone:
            phones.append(f"英 /{html.escape(entry.uk_phone)}/")
        if phones:
            parts.append(f"<div class='phones'>{' &nbsp;&nbsp; '.join(phones)}</div>")

        if entry.found:
            for sense in entry.senses:
                pos_html = f"<span class='pos'>{html.escape(sense.pos)}</span>" if sense.pos else ""
                parts.append(f"<div class='sense'>{pos_html}{html.escape(sense.meaning)}</div>")
            if entry.word_forms:
                parts.append(f"<div class='wfs'>词形：{' · '.join(html.escape(w) for w in entry.word_forms)}</div>")
            if entry.phrases:
                parts.append("<div class='sec'>常用短语</div>")
                for p in entry.phrases:
                    parts.append(
                        f"<div class='phr'><span class='phr-hw'>{html.escape(p.phrase)}</span>"
                        f" — {html.escape(p.meaning)}</div>"
                    )
            if entry.examples:
                parts.append("<div class='sec'>双语例句</div>")
                for ex in entry.examples:
                    parts.append(f"<div class='ex-en'>{html.escape(ex.en)}</div>")
                    parts.append(f"<div class='ex-zh'>{html.escape(ex.zh)}</div>")
        elif dict_status:
            parts.append(f"<div class='empty'>{html.escape(dict_status)}</div>")
    elif dict_status:
        parts.append(f"<div class='empty'>{html.escape(dict_status)}</div>")

    if ai_text or ai_status:
        title = "AI 深化解析" + (f"（{ai_status}）" if ai_status and ai_status != "成功" else "")
        body = html.escape(ai_text) if ai_text else ""
        parts.append(
            f"<div class='ai-box'><div class='ai-title'>{html.escape(title)}</div>"
            f"<div class='ai-body'>{body}</div></div>"
        )
    return "".join(parts)


class DictPanel(QWidget):
    """独立 Spotlight 查词浮窗：热键呼出聚焦、自动补全、词典卡片 + AI 一键深化。"""

    def __init__(self, settings_manager):
        super().__init__(None)
        self.settings_manager = settings_manager
        self.dict_engine = YoudaoDictEngine()
        self.dict_engine.setParent(self)
        setProxy(self.dict_engine)

        self._lookup_request = None
        self._suggest_request = None
        self._ai_engine = None
        self._ai_request = None
        self._current_entry: DictEntry | None = None
        self._dict_status = ""
        self._ai_text = ""
        self._ai_status = ""
        self._summoned_at = 0.0
        self._drag_offset: QPoint | None = None
        self._visible_state = False
        self._active_state = False
        self._rect_state = (0, 0, 0, 0)

        self._suggest_timer = QTimer(self)
        self._suggest_timer.setSingleShot(True)
        self._suggest_timer.setInterval(180)
        self._suggest_timer.timeout.connect(self._run_suggest)

        self._copy_reset_timer = QTimer(self)
        self._copy_reset_timer.setSingleShot(True)
        self._copy_reset_timer.setInterval(1200)
        self._copy_reset_timer.timeout.connect(lambda: self.copy_btn.setText("复制"))

        self._init_window()
        self._init_ui()
        self._update_panel_height()

    def _init_window(self):
        self.setWindowTitle("查词面板")
        self.setWindowFlags(
            Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint
            | Qt.WindowType.Tool
        )
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setFixedWidth(_PANEL_WIDTH + 24)

    def _init_ui(self):
        outer = QVBoxLayout(self)
        outer.setContentsMargins(12, 12, 12, 12)

        self.card = QFrame(self)
        self.card.setObjectName("dictCard")
        self.card.setStyleSheet(_CARD_STYLE)
        shadow = QGraphicsDropShadowEffect(self.card)
        shadow.setBlurRadius(24)
        shadow.setOffset(0, 6)
        shadow.setColor(QColor(15, 23, 42, 48))
        self.card.setGraphicsEffect(shadow)
        outer.addWidget(self.card)

        layout = QVBoxLayout(self.card)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        # 顶部搜索栏
        top_widget = QWidget(self.card)
        top_layout = QHBoxLayout(top_widget)
        top_layout.setContentsMargins(12, 10, 12, 10)
        top_layout.setSpacing(8)

        badge = QLabel("词典", top_widget)
        badge.setObjectName("dictBadge")
        top_layout.addWidget(badge)

        self.search_input = QLineEdit(top_widget)
        self.search_input.setObjectName("dictInput")
        self.search_input.setPlaceholderText("输入单词、短语或中文…  Enter 查词 · Ctrl+Enter AI解析")
        self.search_input.setClearButtonEnabled(True)
        self.search_input.textEdited.connect(self._on_text_edited)
        self.search_input.installEventFilter(self)
        top_layout.addWidget(self.search_input, 1)

        self.ai_btn = QPushButton("AI 深化", top_widget)
        self.ai_btn.setObjectName("dictAiBtn")
        self.ai_btn.setToolTip("使用已配置的 OpenAI 兼容模型深化解析（Ctrl+Enter）")
        self.ai_btn.clicked.connect(lambda: self.request_ai_detail())
        top_layout.addWidget(self.ai_btn)

        self.copy_btn = QPushButton("复制", top_widget)
        self.copy_btn.setObjectName("dictActionBtn")
        self.copy_btn.setToolTip("复制当前词典释义（Ctrl+Shift+C）")
        self.copy_btn.clicked.connect(self.copy_result)
        top_layout.addWidget(self.copy_btn)

        self.pin_btn = QPushButton("固定", top_widget)
        self.pin_btn.setObjectName("dictActionBtn")
        self.pin_btn.setCheckable(True)
        self.pin_btn.setToolTip("固定浮窗，失焦时不自动收起")
        top_layout.addWidget(self.pin_btn)

        layout.addWidget(top_widget)

        # 自动补全建议列表
        self.suggest_list = QListWidget(self.card)
        self.suggest_list.setObjectName("dictSuggest")
        self.suggest_list.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.suggest_list.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.suggest_list.itemClicked.connect(self._on_suggest_clicked)
        self.suggest_list.hide()
        layout.addWidget(self.suggest_list)

        # 词典结果展示区
        self.result_view = QTextBrowser(self.card)
        self.result_view.setObjectName("dictResult")
        self.result_view.setOpenExternalLinks(False)
        self.result_view.hide()
        layout.addWidget(self.result_view, 1)

        # 底部状态条
        self.status_label = QLabel("Enter 查有道词典 · Ctrl+Enter 调用模型深化 · Esc 收起", self.card)
        self.status_label.setObjectName("dictStatus")
        layout.addWidget(self.status_label)

    def apply_settings(self):
        setProxy(self.dict_engine)

    def summon(self, initial_text: str = ""):
        """在鼠标所在屏幕中上方唤起查词面板并聚焦输入框；已激活时再按热键则收起。"""
        cleaned = initial_text.strip()
        if not cleaned and self.isVisible() and self.isActiveWindow():
            self.dismiss()
            return
        self._summoned_at = time.monotonic()
        screen = QGuiApplication.screenAt(QCursor.pos()) or QGuiApplication.primaryScreen()
        if screen is not None:
            geo = screen.availableGeometry()
            x = geo.x() + (geo.width() - self.width()) // 2
            y = geo.y() + max(48, int(geo.height() * 0.16))
            self.move(x, y)

        self.showNormal()
        self.raise_()
        self.activateWindow()
        self._sync_bounds_state(visible=True, active=True)
        self.search_input.setFocus(Qt.FocusReason.ShortcutFocusReason)

        if cleaned:
            self.search_input.setText(cleaned)
            self.lookup_word(cleaned)
        else:
            self.search_input.selectAll()

    def lookup_word(self, query: str | None = None):
        word = (query if query is not None else self.search_input.text()).strip()
        if not word:
            return
        self._suggest_timer.stop()
        self.suggest_list.hide()
        self._cancel_lookup()
        self._cancel_ai()

        self._current_entry = DictEntry(query=word, headword=word, found=False)
        self._dict_status = "正在查询有道词典…"
        self._ai_text = ""
        self._ai_status = ""
        self.status_label.setText(f"正在查询 “{word}”…")
        self._refresh_card()

        req = self.dict_engine.lookup(word)
        self._lookup_request = req
        req.finished.connect(lambda entry, status, r=req: self._on_lookup_finished(r, entry, status))

    def _on_lookup_finished(self, req, entry: DictEntry, status: str):
        if self._lookup_request is not req:
            return
        self._lookup_request = None
        self._current_entry = entry

        if entry.found:
            self._dict_status = ""
            self.status_label.setText("有道词典 · 按 Ctrl+Enter 可用模型继续深化解析")
            self._refresh_card()
            return

        if status == "未收录":
            self._dict_status = "有道词典未收录该词条。"
        else:
            self._dict_status = status

        if self._ai_request is not None or self._ai_text:
            self._refresh_card()
            return
        if has_configured_openai_key(self.settings_manager):
            self.status_label.setText(f"{self._dict_status} 正在自动切换模型解析…")
            self._refresh_card()
            self.request_ai_detail(entry.query)
        else:
            self.status_label.setText(f"{self._dict_status} 配置 OPENAI_API_KEY 后支持自动模型兜底。")
            self._refresh_card()

    def request_ai_detail(self, query: str | None = None):
        word = (query if isinstance(query, str) and query.strip() else self.search_input.text()).strip()
        if not word:
            return
        self._suggest_timer.stop()
        self.suggest_list.hide()
        self._cancel_ai()

        if self._current_entry is None or self._current_entry.query != word:
            self._cancel_lookup()
            self._current_entry = DictEntry(query=word, headword=word, found=False)
            self._dict_status = ""
        elif self._lookup_request is not None:
            self._cancel_lookup()
            self._dict_status = ""

        engine, err = create_ai_dict_engine(self.settings_manager, proxy_setter=setProxy)
        if engine is None:
            self._ai_text = err
            self._ai_status = "未配置"
            self.status_label.setText(err)
            self._refresh_card()
            return

        self._ai_engine = engine
        self._ai_text = ""
        self._ai_status = "生成中…"
        self.ai_btn.setEnabled(False)
        self.status_label.setText(f"正在调用模型（{engine.model}）解析 “{word}”…")
        self._refresh_card()

        req = engine.chatgpt(DICT_AI_PROMPT, word, stream=True)
        self._ai_request = req
        req.text.connect(lambda chunk, r=req: self._on_ai_chunk(r, chunk))
        req.finished.connect(lambda result, status, r=req: self._on_ai_finished(r, result, status))

    def _on_ai_chunk(self, req, chunk: str):
        if self._ai_request is not req:
            return
        self._ai_text += chunk
        self._refresh_card(scroll_bottom=True)

    def _on_ai_finished(self, req, _result: str, status: str):
        if self._ai_request is not req:
            return
        self._ai_request = None
        if self._ai_engine is not None:
            self._ai_engine.deleteLater()
            self._ai_engine = None
        self.ai_btn.setEnabled(True)
        self._ai_status = status
        if status == "成功":
            self.status_label.setText("模型解析完成 · Ctrl+Shift+C 复制 · Esc 收起")
        else:
            if not self._ai_text:
                self._ai_text = status
            self.status_label.setText(status)
        self._refresh_card()

    def _on_text_edited(self, text: str):
        if not text.strip():
            self._suggest_timer.stop()
            self._cancel_suggest()
            self.suggest_list.clear()
            self.suggest_list.hide()
            self._update_panel_height()
            return
        self._suggest_timer.start()

    def _run_suggest(self):
        prefix = self.search_input.text().strip()
        if not prefix or len(prefix) > 40:
            self.suggest_list.hide()
            self._update_panel_height()
            return
        self._cancel_suggest()
        req = self.dict_engine.suggest(prefix)
        self._suggest_request = req
        req.finished.connect(lambda items, r=req: self._on_suggest_finished(r, items))

    def _on_suggest_finished(self, req, items: list[tuple[str, str]]):
        if self._suggest_request is not req:
            return
        self._suggest_request = None
        self.suggest_list.clear()
        if not items or not self.search_input.text().strip():
            self.suggest_list.hide()
            self._update_panel_height()
            return
        for word, explain in items[:5]:
            label = f"{word}   {explain}" if explain else word
            item = QListWidgetItem(label)
            item.setData(Qt.ItemDataRole.UserRole, word)
            self.suggest_list.addItem(item)
        self.suggest_list.setFixedHeight(min(5, len(items)) * 34 + 10)
        self.suggest_list.show()
        self._update_panel_height()

    def _on_suggest_clicked(self, item: QListWidgetItem):
        word = item.data(Qt.ItemDataRole.UserRole) or item.text()
        self.search_input.setText(word)
        self.lookup_word(word)

    def copy_result(self):
        if self._current_entry is None and not self._ai_text:
            return
        entry = self._current_entry or DictEntry(query=self.search_input.text().strip(), headword=self.search_input.text().strip())
        text = format_entry_plain_text(entry, self._ai_text)
        if not text:
            return
        clipboard = QApplication.clipboard()
        if clipboard is not None:
            clipboard.setText(text)
        self.copy_btn.setText("已复制")
        self._copy_reset_timer.start()

    def _refresh_card(self, *, scroll_bottom: bool = False):
        html_content = render_dict_card_html(
            self._current_entry,
            dict_status=self._dict_status,
            ai_text=self._ai_text,
            ai_status=self._ai_status,
        )
        self.result_view.setHtml(html_content)
        self.result_view.show()
        self._update_panel_height()
        if scroll_bottom:
            bar = self.result_view.verticalScrollBar()
            bar.setValue(bar.maximum())

    def _update_panel_height(self):
        height = 96
        if self.suggest_list.isVisible():
            height += self.suggest_list.height()
        if self.result_view.isVisible():
            doc = self.result_view.document()
            doc.setTextWidth(_PANEL_WIDTH - 34)
            doc_height = int(doc.size().height()) + 28
            view_height = max(120, min(420, doc_height))
            self.result_view.setFixedHeight(view_height)
            height += view_height
        self.setFixedHeight(min(600, height))

    def dismiss(self):
        self._suggest_timer.stop()
        had_pending = self._lookup_request is not None or self._ai_request is not None
        self._cancel_all()
        if had_pending:
            if self._dict_status == "正在查询有道词典…":
                self._dict_status = "已取消"
            if self._ai_status == "生成中…":
                self._ai_status = "已取消"
            if self.result_view.isVisible():
                self._refresh_card()
            self.status_label.setText("已取消 · Enter 重新查询 · Esc 收起")
        self.suggest_list.hide()
        self.hide()
        self._sync_bounds_state(visible=False, active=False)

    def _sync_bounds_state(self, *, visible: bool | None = None, active: bool | None = None):
        if visible is not None:
            self._visible_state = visible
        if active is not None:
            self._active_state = active
        geo = self.frameGeometry()
        self._rect_state = (geo.left(), geo.top(), geo.right(), geo.bottom())

    def should_suppress_mouse(self, x: int, y: int) -> bool:
        """供 pynput 非 GUI 线程调用的纯 Python 区域/激活状态判断。"""
        if not self._visible_state:
            return False
        if self._active_state:
            return True
        left, top, right, bottom = self._rect_state
        return left <= x <= right and top <= y <= bottom

    def shutdown(self):
        self._copy_reset_timer.stop()
        self.dismiss()
        self.close()

    def _cancel_lookup(self):
        req, self._lookup_request = self._lookup_request, None
        if req is not None:
            req.cancel()

    def _cancel_suggest(self):
        req, self._suggest_request = self._suggest_request, None
        if req is not None:
            req.cancel()

    def _cancel_ai(self):
        req, self._ai_request = self._ai_request, None
        if req is not None:
            req.cancel()
        if self._ai_engine is not None:
            self._ai_engine.deleteLater()
            self._ai_engine = None
        self.ai_btn.setEnabled(True)

    def _cancel_all(self):
        self._cancel_lookup()
        self._cancel_suggest()
        self._cancel_ai()

    def eventFilter(self, obj, event):
        if obj is self.search_input and event.type() == QEvent.Type.KeyPress:
            key_event: QKeyEvent = event
            key = key_event.key()
            mods = key_event.modifiers()

            if key == Qt.Key.Key_Escape:
                if self.suggest_list.isVisible():
                    self.suggest_list.hide()
                    self._update_panel_height()
                else:
                    self.dismiss()
                return True

            if key in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
                if mods & Qt.KeyboardModifier.ControlModifier:
                    self.request_ai_detail()
                    return True
                if self.suggest_list.isVisible() and self.suggest_list.currentRow() >= 0:
                    item = self.suggest_list.currentItem()
                    if item is not None:
                        self._on_suggest_clicked(item)
                        return True
                self.lookup_word()
                return True

            if key == Qt.Key.Key_Down and self.suggest_list.isVisible() and self.suggest_list.count() > 0:
                next_row = (self.suggest_list.currentRow() + 1) % self.suggest_list.count()
                self.suggest_list.setCurrentRow(next_row)
                return True

            if key == Qt.Key.Key_Up and self.suggest_list.isVisible() and self.suggest_list.count() > 0:
                cur = self.suggest_list.currentRow()
                prev_row = (self.suggest_list.count() - 1) if cur <= 0 else (cur - 1)
                self.suggest_list.setCurrentRow(prev_row)
                return True

            if (
                key == Qt.Key.Key_C
                and (mods & Qt.KeyboardModifier.ControlModifier)
                and (mods & Qt.KeyboardModifier.ShiftModifier)
            ):
                self.copy_result()
                return True
        return super().eventFilter(obj, event)

    def keyPressEvent(self, event: QKeyEvent):
        if event.key() == Qt.Key.Key_Escape:
            self.dismiss()
            return
        super().keyPressEvent(event)

    def changeEvent(self, event):
        if event.type() == QEvent.Type.ActivationChange:
            active = self.isActiveWindow()
            self._sync_bounds_state(visible=self.isVisible(), active=active)
            # 刚通过全局热键呼出时留 200ms 宽限，避免 Windows 焦点切换竞态误关面板
            if not active and not self.pin_btn.isChecked() and (time.monotonic() - self._summoned_at) > 0.2:
                self.dismiss()
        super().changeEvent(event)

    def moveEvent(self, event):
        super().moveEvent(event)
        self._sync_bounds_state()

    def resizeEvent(self, event):
        super().resizeEvent(event)
        self._sync_bounds_state()

    def mousePressEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton and event.position().y() <= 56:
            self._drag_offset = event.globalPosition().toPoint() - self.frameGeometry().topLeft()
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event):
        if self._drag_offset is not None and (event.buttons() & Qt.MouseButton.LeftButton):
            self.move(event.globalPosition().toPoint() - self._drag_offset)
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event):
        self._drag_offset = None
        super().mouseReleaseEvent(event)


__all__ = ["DictPanel", "render_dict_card_html"]
