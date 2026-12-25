"""独立轻量 Spotlight 查词浮窗：有道公开词典为主（含英/美点击发音与分块胶囊），OpenAI 模型一键深化/兜底。"""

from __future__ import annotations

import ctypes
import html
import os
import shutil
import sys
import time

from PySide6.QtCore import QDir, QEvent, QPoint, QProcess, QProcessEnvironment, QRect, QSize, Qt, QTemporaryDir, QTimer
from PySide6.QtGui import QCursor, QGuiApplication, QIcon, QKeyEvent
from PySide6.QtWidgets import (
    QApplication,
    QFrame,
    QHBoxLayout,
    QLabel,
    QLayout,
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
from utils.markdown_renderer import render_markdown_fragment
from utils.settings import setProxy
from utils.ui_theme import (
    apply_windows_rounded_corners,
    build_css_font_stack,
    make_ui_font,
    resolve_ui_font_family,
)

_PANEL_WIDTH = 660
_MAX_PANEL_HEIGHT = 680
_MAX_VOICE_CACHE = 64


def _has_ascii_letters(text: str) -> bool:
    return any(("A" <= ch <= "Z") or ("a" <= ch <= "z") for ch in (text or ""))


class _FlowLayout(QLayout):
    """轻量自动换行流式布局，用于独立音标按钮与考试等级胶囊标签。"""

    def __init__(self, parent=None, h_spacing: int = 6, v_spacing: int = 6):
        super().__init__(parent)
        self._items = []
        self._h_space = h_spacing
        self._v_space = v_spacing
        self.setContentsMargins(0, 0, 0, 0)

    def addItem(self, item):
        self._items.append(item)

    def count(self) -> int:
        return len(self._items)

    def itemAt(self, index: int):
        return self._items[index] if 0 <= index < len(self._items) else None

    def takeAt(self, index: int):
        return self._items.pop(index) if 0 <= index < len(self._items) else None

    def expandingDirections(self):
        return Qt.Orientation(0)

    def hasHeightForWidth(self) -> bool:
        return True

    def heightForWidth(self, width: int) -> int:
        return self._do_layout(QRect(0, 0, width, 0), test_only=True)

    def setGeometry(self, rect: QRect):
        super().setGeometry(rect)
        self._do_layout(rect, test_only=False)

    def sizeHint(self) -> QSize:
        return self.minimumSize()

    def minimumSize(self) -> QSize:
        size = QSize()
        for item in self._items:
            size = size.expandedTo(item.minimumSize())
        m = self.contentsMargins()
        size += QSize(m.left() + m.right(), m.top() + m.bottom())
        return size

    def _do_layout(self, rect: QRect, *, test_only: bool) -> int:
        m = self.contentsMargins()
        effective = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom())
        x = effective.x()
        y = effective.y()
        line_h = 0
        for item in self._items:
            hint = item.sizeHint()
            next_x = x + hint.width() + self._h_space
            if next_x - self._h_space > effective.right() + 1 and line_h > 0:
                x = effective.x()
                y += line_h + self._v_space
                next_x = x + hint.width() + self._h_space
                line_h = 0
            if not test_only:
                item.setGeometry(QRect(QPoint(x, y), hint))
            x = next_x
            line_h = max(line_h, hint.height())
        return y + line_h - rect.y() + m.bottom()


def _build_card_stylesheet() -> str:
    return """
QFrame#dictCard {
    background-color: #ffffff;
    border: 1px solid #d4d4d8;
    border-radius: 0px;
}
QWidget#dictTopBar {
    background-color: #ffffff;
}
QLabel#dictBadge {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #dbeafe;
    border-radius: 7px;
    padding: 4px 10px;
    font-size: 13px;
    font-weight: 700;
}
QLineEdit#dictInput {
    border: none;
    background: transparent;
    color: #18181b;
    font-size: 16px;
    padding: 6px 4px;
    selection-background-color: #dbeafe;
    selection-color: #18181b;
}
QPushButton#dictActionBtn {
    background-color: #f4f4f5;
    color: #27272a;
    border: 1px solid #e4e4e7;
    border-radius: 7px;
    padding: 6px 11px;
    font-size: 13px;
}
QPushButton#dictActionBtn:hover {
    background-color: #e4e4e7;
    color: #18181b;
}
QPushButton#dictActionBtn:checked {
    background-color: #eff6ff;
    border-color: #93c5fd;
    color: #1d4ed8;
}
QPushButton#dictAiBtn {
    background-color: #2563eb;
    color: #ffffff;
    border: 1px solid #2563eb;
    border-radius: 7px;
    padding: 6px 12px;
    font-size: 13px;
    font-weight: 700;
}
QPushButton#dictAiBtn:hover {
    background-color: #1d4ed8;
    border-color: #1d4ed8;
}
QPushButton#dictAiBtn:disabled {
    background-color: #93c5fd;
    border-color: #93c5fd;
}
QListWidget#dictSuggest {
    border: none;
    border-top: 1px solid #eceef2;
    background: #fafafa;
    outline: none;
    padding: 5px 8px;
    font-size: 14px;
}
QListWidget#dictSuggest::item {
    padding: 7px 10px;
    border-radius: 7px;
    color: #18181b;
}
QListWidget#dictSuggest::item:selected,
QListWidget#dictSuggest::item:hover {
    background-color: #eff6ff;
    color: #1d4ed8;
}
QFrame#dictMetaHeader {
    background-color: #fafafa;
    border: none;
    border-top: 1px solid #eceef2;
    border-bottom: 1px solid #eceef2;
}
QLabel#dictHeadword {
    color: #18181b;
    font-size: 22px;
    font-weight: 700;
}
QLabel#dictSourceChip {
    background-color: #f4f4f5;
    color: #71717a;
    border: 1px solid #e4e4e7;
    border-radius: 6px;
    padding: 2px 8px;
    font-size: 11px;
}
QPushButton#dictPhoneticBtn {
    background-color: #ffffff;
    color: #27272a;
    border: 1px solid #e4e4e7;
    border-radius: 6px;
    padding: 3px 10px;
    font-size: 12px;
}
QPushButton#dictPhoneticBtn:hover {
    background-color: #eff6ff;
    color: #1d4ed8;
    border-color: #93c5fd;
}
QPushButton#dictPhoneticBtn[playing="true"] {
    background-color: #dbeafe;
    color: #1d4ed8;
    border-color: #60a5fa;
}
QLabel#dictExamPill {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #bfdbfe;
    border-radius: 6px;
    padding: 2px 9px;
    font-size: 12px;
    font-weight: 600;
}
QTextBrowser#dictResult {
    border: none;
    border-radius: 0px;
    background: #ffffff;
    padding: 12px 18px 12px 18px;
    color: #18181b;
    font-size: 15px;
}
QTextBrowser#dictResult[hasMetaHeader="false"] {
    border-top: 1px solid #eceef2;
}
QLabel#dictStatus {
    color: #52525b;
    background-color: #fafafa;
    border-top: 1px solid #eceef2;
    font-size: 12px;
    padding: 6px 16px;
}
"""


def render_dict_card_html(
    entry: DictEntry | None,
    *,
    dict_status: str = "",
    ai_text: str = "",
    ai_status: str = "",
    font_family: str | None = None,
    include_meta_header: bool = True,
) -> str:
    """将词典条目与可选 AI 深化内容渲染为高清晰度 HTML 卡片。"""
    css_fonts = build_css_font_stack(font_family or resolve_ui_font_family())
    parts: list[str] = [
        "<style>"
        f"body {{ font-family: {css_fonts}; color: #18181b; margin: 0; }}"
        ".head { font-size: 24px; font-weight: 700; color: #18181b; }"
        ".tag { background: #eff6ff; color: #1d4ed8; font-size: 12px; font-weight: 700; }"
        ".phones { color: #3f3f46; font-size: 14px; margin: 5px 0 12px 0; }"
        ".sense { margin: 5px 0; font-size: 15px; line-height: 1.7; color: #18181b; }"
        ".pos { color: #1d4ed8; font-size: 14px; font-weight: 700; }"
        ".sec { margin-top: 12px; padding-top: 10px; border-top: 1px solid #eceef2; margin-bottom: 6px; font-size: 12px; font-weight: 700; color: #71717a; }"
        ".wfs { color: #3f3f46; font-size: 13px; margin-top: 8px; line-height: 1.6; }"
        ".phr { margin: 5px 0; font-size: 14px; line-height: 1.65; color: #3f3f46; }"
        ".phr-hw { font-weight: 700; color: #1d4ed8; }"
        ".ex-en { margin: 7px 0 2px 0; font-size: 14px; line-height: 1.6; color: #18181b; }"
        ".ex-zh { margin: 0 0 6px 0; font-size: 13px; line-height: 1.6; color: #52525b; }"
        ".empty { color: #52525b; font-size: 14px; margin: 6px 0; }"
        ".ai-box { margin-top: 14px; padding: 12px 14px; background: #f8fafc; border: 1px solid #e2e8f0; }"
        ".ai-title { font-size: 12px; font-weight: 700; color: #1d4ed8; margin-bottom: 8px; }"
        ".ai-body { font-size: 14px; line-height: 1.7; color: #18181b; }"
        "table.math-tbl { border: none; margin: 0; }"
        "table.math-tbl td { border: none; padding: 0; }"
        "</style>"
    ]

    if entry is not None:
        if include_meta_header:
            tags_html = "&nbsp;&nbsp;".join(
                f"<span class='tag'>&nbsp;{html.escape(t)}&nbsp;</span>" for t in entry.exam_tags[:8]
            )
            sep = "&nbsp;&nbsp;" if tags_html else ""
            parts.append(
                f"<div><span class='head'>{html.escape(entry.headword or entry.query)}</span>{sep}{tags_html}</div>"
            )
            phones = []
            if entry.uk_phone:
                phones.append(f"英 /{html.escape(entry.uk_phone)}/")
            if entry.us_phone:
                phones.append(f"美 /{html.escape(entry.us_phone)}/")
            if phones:
                parts.append(f"<div class='phones'>{' &nbsp;&nbsp; '.join(phones)}</div>")

        if entry.found:
            for sense in entry.senses:
                pos_html = f"<span class='pos'>{html.escape(sense.pos)}</span>&nbsp;&nbsp;" if sense.pos else ""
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
        body = render_markdown_fragment(ai_text) if ai_text else ""
        parts.append(
            f"<div class='ai-box'><div class='ai-title'>{html.escape(title)}</div>"
            f"<div class='ai-body'>{body}</div></div>"
        )
    return "".join(parts)


class DictPanel(QWidget):
    """独立 Spotlight 查词浮窗：原生 DirectWrite 平滑渲染、有道词典发音 + 独立胶囊 + AI 深化。"""

    def __init__(self, settings_manager):
        super().__init__(None)
        self.settings_manager = settings_manager
        self._font_family = resolve_ui_font_family()
        self.dict_engine = YoudaoDictEngine()
        self.dict_engine.setParent(self)
        setProxy(self.dict_engine)

        self._lookup_request = None
        self._suggest_request = None
        self._voice_request = None
        self._ai_engine = None
        self._ai_request = None
        self._current_entry: DictEntry | None = None
        self._dict_status = ""
        self._ai_text = ""
        self._ai_status = ""
        self._summoned_at = 0.0
        self._dragged_at = 0.0
        self._drag_offset: QPoint | None = None
        self._visible_state = False
        self._active_state = False
        self._rect_state = (0, 0, 0, 0)

        self._voice_cache_dir = QTemporaryDir()
        self._voice_cache: dict[str, str] = {}
        self._voice_seq = 0
        self._voice_proc: QProcess | None = None
        self._uk_voice_btn: QPushButton | None = None
        self._us_voice_btn: QPushButton | None = None

        self._suggest_timer = QTimer(self)
        self._suggest_timer.setSingleShot(True)
        self._suggest_timer.setInterval(180)
        self._suggest_timer.timeout.connect(self._run_suggest)

        self._copy_reset_timer = QTimer(self)
        self._copy_reset_timer.setSingleShot(True)
        self._copy_reset_timer.setInterval(1200)
        self._copy_reset_timer.timeout.connect(lambda: self.copy_btn.setText("复制"))

        self._voice_ui_reset_timer = QTimer(self)
        self._voice_ui_reset_timer.setSingleShot(True)
        self._voice_ui_reset_timer.timeout.connect(lambda: self._set_voice_playing(0))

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
        self.setFixedWidth(_PANEL_WIDTH)

    def _init_ui(self):
        outer = QVBoxLayout(self)
        outer.setContentsMargins(0, 0, 0, 0)

        self.card = QFrame(self)
        self.card.setObjectName("dictCard")
        self.card.setStyleSheet(_build_card_stylesheet())
        outer.addWidget(self.card)

        layout = QVBoxLayout(self.card)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        self.top_widget = QWidget(self.card)
        self.top_widget.setObjectName("dictTopBar")
        self.top_widget.setCursor(Qt.CursorShape.OpenHandCursor)
        top_layout = QHBoxLayout(self.top_widget)
        top_layout.setContentsMargins(14, 11, 14, 11)
        top_layout.setSpacing(8)

        self.badge_label = QLabel("词典", self.top_widget)
        self.badge_label.setObjectName("dictBadge")
        self.badge_label.setCursor(Qt.CursorShape.OpenHandCursor)
        self.badge_label.setToolTip("按住此处或顶栏空白处可拖动查词面板")
        top_layout.addWidget(self.badge_label)

        self.search_input = QLineEdit(self.top_widget)
        self.search_input.setObjectName("dictInput")
        self.search_input.setCursor(Qt.CursorShape.IBeamCursor)
        self.search_input.setPlaceholderText("输入单词、短语或中文…  Enter 查词 · Ctrl+Enter AI解析")
        self.search_input.setClearButtonEnabled(True)
        self.search_input.textEdited.connect(self._on_text_edited)
        top_layout.addWidget(self.search_input, 1)

        self.ai_btn = QPushButton("AI 深化", self.top_widget)
        self.ai_btn.setObjectName("dictAiBtn")
        self.ai_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.ai_btn.setToolTip("使用已配置的 OpenAI 兼容模型深化解析（Ctrl+Enter）")
        self.ai_btn.clicked.connect(lambda: self.request_ai_detail())
        top_layout.addWidget(self.ai_btn)

        self.copy_btn = QPushButton("复制", self.top_widget)
        self.copy_btn.setObjectName("dictActionBtn")
        self.copy_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.copy_btn.setToolTip("复制当前词典释义（Ctrl+Shift+C）")
        self.copy_btn.clicked.connect(self.copy_result)
        top_layout.addWidget(self.copy_btn)

        self.pin_btn = QPushButton("固定", self.top_widget)
        self.pin_btn.setObjectName("dictActionBtn")
        self.pin_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.pin_btn.setCheckable(True)
        self.pin_btn.setToolTip("固定浮窗，失焦时不自动收起")
        top_layout.addWidget(self.pin_btn)

        layout.addWidget(self.top_widget)

        self.suggest_list = QListWidget(self.card)
        self.suggest_list.setObjectName("dictSuggest")
        self.suggest_list.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.suggest_list.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.suggest_list.itemClicked.connect(self._on_suggest_clicked)
        self.suggest_list.hide()
        layout.addWidget(self.suggest_list)

        # 原生词头 + 音标发音按钮 + 考试等级独立分块胶囊区
        self.meta_header = QFrame(self.card)
        self.meta_header.setObjectName("dictMetaHeader")
        self.meta_header.setCursor(Qt.CursorShape.OpenHandCursor)
        for widget in (self.top_widget, self.badge_label, self.meta_header, self.search_input):
            widget.installEventFilter(self)
        meta_layout = QVBoxLayout(self.meta_header)
        meta_layout.setContentsMargins(18, 12, 18, 12)
        meta_layout.setSpacing(8)

        title_row = QHBoxLayout()
        title_row.setContentsMargins(0, 0, 0, 0)
        title_row.setSpacing(10)
        self.headword_label = QLabel(self.meta_header)
        self.headword_label.setObjectName("dictHeadword")
        self.headword_label.setWordWrap(True)
        self.headword_label.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        self.headword_label.setCursor(Qt.CursorShape.IBeamCursor)
        title_row.addWidget(self.headword_label, 1)

        self.source_label = QLabel(self.meta_header)
        self.source_label.setObjectName("dictSourceChip")
        title_row.addWidget(self.source_label, 0, Qt.AlignmentFlag.AlignTop)
        meta_layout.addLayout(title_row)

        self.phonetic_row = QWidget(self.meta_header)
        self.phonetic_layout = _FlowLayout(self.phonetic_row, 8, 6)
        self.phonetic_row.hide()
        meta_layout.addWidget(self.phonetic_row)

        self.exam_row = QWidget(self.meta_header)
        self.exam_layout = _FlowLayout(self.exam_row, 6, 6)
        self.exam_row.hide()
        meta_layout.addWidget(self.exam_row)

        self.meta_header.hide()
        layout.addWidget(self.meta_header)

        self.result_view = QTextBrowser(self.card)
        self.result_view.setObjectName("dictResult")
        self.result_view.setProperty("hasMetaHeader", False)
        self.result_view.setOpenLinks(False)
        self.result_view.setOpenExternalLinks(False)
        self.result_view.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        doc_font = make_ui_font(11)
        self.result_view.setFont(doc_font)
        self.result_view.document().setDefaultFont(doc_font)
        self.result_view.hide()
        layout.addWidget(self.result_view, 1)

        self.status_label = QLabel("Enter 查有道词典 · 点音标听发音 · Ctrl+Enter 模型深化 · Esc 收起", self.card)
        self.status_label.setObjectName("dictStatus")
        layout.addWidget(self.status_label)

    def _clear_layout(self, target_layout: QLayout):
        while target_layout.count() > 0:
            item = target_layout.takeAt(0)
            widget = item.widget() if item is not None else None
            if widget is not None:
                widget.hide()
                widget.setParent(None)
                widget.deleteLater()

    def _update_meta_header(self):
        self._uk_voice_btn = None
        self._us_voice_btn = None
        self._clear_layout(self.phonetic_layout)
        self._clear_layout(self.exam_layout)

        entry = self._current_entry
        if entry is None or not entry.found:
            self.meta_header.hide()
            self.result_view.setProperty("hasMetaHeader", False)
            self.result_view.style().unpolish(self.result_view)
            self.result_view.style().polish(self.result_view)
            return

        voice_word = (entry.headword or entry.query).strip()
        self.headword_label.setText(voice_word)
        self.source_label.setText(entry.source)
        self.source_label.setVisible(bool((entry.source or "").strip()))

        english_entry = _has_ascii_letters(voice_word)
        speaker_icon = QIcon(":/icon-speaker.svg")

        def _add_voice_btn(label: str, vtype: int, tip: str) -> QPushButton:
            btn = QPushButton(speaker_icon, label, self.phonetic_row)
            btn.setObjectName("dictPhoneticBtn")
            btn.setIconSize(QSize(13, 13))
            btn.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            btn.setCursor(Qt.CursorShape.PointingHandCursor)
            btn.setToolTip(tip)
            btn.setProperty("playing", False)
            btn.clicked.connect(lambda _=False, w=voice_word, t=vtype: self._play_pronunciation(w, t))
            self.phonetic_layout.addWidget(btn)
            return btn

        has_phones = False
        if entry.uk_phone:
            self._uk_voice_btn = _add_voice_btn(f"英  /{entry.uk_phone}/", 1, "点击播放英式发音")
            has_phones = True
        elif english_entry:
            self._uk_voice_btn = _add_voice_btn("英", 1, "点击播放英式发音")
            has_phones = True
        if entry.us_phone:
            self._us_voice_btn = _add_voice_btn(f"美  /{entry.us_phone}/", 2, "点击播放美式发音")
            has_phones = True
        elif english_entry:
            self._us_voice_btn = _add_voice_btn("美", 2, "点击播放美式发音")
            has_phones = True
        self.phonetic_row.setVisible(has_phones)

        has_exams = False
        for tag in entry.exam_tags[:8]:
            clean_tag = tag.strip()
            if not clean_tag:
                continue
            pill = QLabel(clean_tag, self.exam_row)
            pill.setObjectName("dictExamPill")
            self.exam_layout.addWidget(pill)
            has_exams = True
        self.exam_row.setVisible(has_exams)

        self.meta_header.show()
        self.meta_header.layout().activate()
        self.result_view.setProperty("hasMetaHeader", True)
        self.result_view.style().unpolish(self.result_view)
        self.result_view.style().polish(self.result_view)

    def _set_voice_playing(self, voice_type: int):
        for btn, active in ((self._uk_voice_btn, voice_type == 1), (self._us_voice_btn, voice_type == 2)):
            if btn is None:
                continue
            if btn.property("playing") != active:
                btn.setProperty("playing", active)
                btn.style().unpolish(btn)
                btn.style().polish(btn)

    @staticmethod
    def _mci_send(cmd: str) -> int:
        winmm = getattr(DictPanel, "_winmm_dll", None)
        if winmm is None:
            winmm = ctypes.WinDLL("winmm")
            winmm.mciSendStringW.argtypes = [
                ctypes.c_wchar_p,
                ctypes.c_wchar_p,
                ctypes.c_uint,
                ctypes.c_void_p,
            ]
            winmm.mciSendStringW.restype = ctypes.c_uint32
            DictPanel._winmm_dll = winmm
        return int(winmm.mciSendStringW(cmd, None, 0, None))

    def _stop_voice_playback(self):
        self._voice_ui_reset_timer.stop()
        self._set_voice_playing(0)
        if sys.platform == "win32":
            try:
                self._mci_send("close npt_py_voice")
            except Exception:
                pass
        elif self._voice_proc is not None:
            proc, self._voice_proc = self._voice_proc, None
            try:
                proc.finished.disconnect()
                proc.errorOccurred.disconnect()
            except Exception:
                pass
            if proc.state() != QProcess.ProcessState.NotRunning:
                proc.terminate()
                if not proc.waitForFinished(150):
                    proc.kill()
                    proc.waitForFinished(150)
            proc.deleteLater()

    def _play_pronunciation(self, word: str, voice_type: int):
        cleaned = (word or "").strip()
        if not cleaned:
            return
        vtype = 1 if voice_type == 1 else 2
        self._stop_voice_playback()
        self._cancel_voice()

        cache_key = f"{vtype}:{cleaned.lower()}"
        cached = self._voice_cache.get(cache_key)
        if cached and os.path.isfile(cached):
            self._play_voice_file(cached, vtype)
            return

        self._set_voice_playing(vtype)
        req = self.dict_engine.fetch_voice(cleaned, vtype)
        self._voice_request = req
        req.finished.connect(lambda data, status, r=req, w=cleaned, t=vtype: self._on_voice_finished(r, w, t, data, status))

    def _on_voice_finished(self, req, word: str, voice_type: int, audio: bytes, status: str):
        if self._voice_request is not req:
            return
        self._voice_request = None
        if not self.isVisible() or not audio or status != "成功":
            self._set_voice_playing(0)
            btn = self._uk_voice_btn if voice_type == 1 else self._us_voice_btn
            if btn is not None and status and status != "已取消":
                btn.setToolTip(status)
            return
        if not self._voice_cache_dir.isValid():
            self._set_voice_playing(0)
            return
        if len(self._voice_cache) >= _MAX_VOICE_CACHE:
            for old_path in list(self._voice_cache.values()):
                try:
                    os.remove(old_path)
                except OSError:
                    pass
            self._voice_cache.clear()
        self._voice_seq += 1
        fpath = self._voice_cache_dir.filePath(f"v{self._voice_seq}.mp3")
        try:
            with open(fpath, "wb") as out:
                out.write(audio)
        except OSError:
            self._set_voice_playing(0)
            return
        self._voice_cache[f"{voice_type}:{word.lower()}"] = fpath
        self._play_voice_file(fpath, voice_type)

    def _play_voice_file(self, file_path: str, voice_type: int):
        self._stop_voice_playback()
        self._set_voice_playing(voice_type)
        if sys.platform == "win32":
            native_path = QDir.toNativeSeparators(file_path)
            try:
                r1 = self._mci_send(f'open "{native_path}" type mpegvideo alias npt_py_voice')
                r2 = self._mci_send("play npt_py_voice") if r1 == 0 else r1
                if r2 != 0:
                    self._mci_send("close npt_py_voice")
                    self._set_voice_playing(0)
                    return
                self._voice_ui_reset_timer.start(1800)
            except Exception:
                self._set_voice_playing(0)
            return

        candidates = [
            ("pw-play", [file_path]),
            ("paplay", [file_path]),
            ("ffplay", ["-nodisp", "-autoexit", "-loglevel", "quiet", file_path]),
            ("mpg123", ["-q", file_path]),
            ("mpv", ["--no-video", "--really-quiet", file_path]),
            ("gst-play-1.0", ["--quiet", file_path]),
        ]
        exe = ""
        args: list[str] = []
        for bin_name, bin_args in candidates:
            found = shutil.which(bin_name)
            if found:
                exe = found
                args = bin_args
                break
        if not exe:
            self._set_voice_playing(0)
            return

        proc = QProcess(self)
        env = QProcessEnvironment.systemEnvironment()
        env.remove("LD_LIBRARY_PATH")
        env.remove("QT_PLUGIN_PATH")
        proc.setProcessEnvironment(env)
        proc.setProcessChannelMode(QProcess.ProcessChannelMode.MergedChannels)
        self._voice_proc = proc

        def _cleanup(*_):
            try:
                proc.finished.disconnect()
                proc.errorOccurred.disconnect()
            except Exception:
                pass
            if self._voice_proc is proc:
                self._voice_proc = None
                self._set_voice_playing(0)
            proc.deleteLater()

        proc.finished.connect(_cleanup)
        proc.errorOccurred.connect(_cleanup)
        proc.start(exe, args)

    def apply_settings(self):
        setProxy(self.dict_engine)

    def summon(self, initial_text: str = ""):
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
        apply_windows_rounded_corners(self)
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
        self._stop_voice_playback()
        self._cancel_voice()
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
            self.status_label.setText("有道词典 · 点音标听发音 · Ctrl+Enter 模型深化")
            self._refresh_card()
            return

        self._dict_status = "有道词典未收录该词条。" if status == "未收录" else status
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
            self._stop_voice_playback()
            self._cancel_voice()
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
        self.suggest_list.setFixedHeight(min(5, len(items)) * 38 + 12)
        self.suggest_list.show()
        self._update_panel_height()

    def _on_suggest_clicked(self, item: QListWidgetItem):
        word = item.data(Qt.ItemDataRole.UserRole) or item.text()
        self.search_input.setText(word)
        self.lookup_word(word)

    def copy_result(self):
        if self._current_entry is None and not self._ai_text:
            return
        entry = self._current_entry or DictEntry(
            query=self.search_input.text().strip(), headword=self.search_input.text().strip()
        )
        text = format_entry_plain_text(entry, self._ai_text)
        if not text:
            return
        clipboard = QApplication.clipboard()
        if clipboard is not None:
            clipboard.setText(text)
        self.copy_btn.setText("已复制")
        self._copy_reset_timer.start()

    def _refresh_card(self, *, scroll_bottom: bool = False):
        self._update_meta_header()
        using_native_meta = self.meta_header.isVisible()
        html_content = render_dict_card_html(
            self._current_entry,
            dict_status=self._dict_status,
            ai_text=self._ai_text,
            ai_status=self._ai_status,
            font_family=self._font_family,
            include_meta_header=not using_native_meta,
        )
        self.result_view.setHtml(html_content)
        self.result_view.show()
        self._update_panel_height()
        if scroll_bottom:
            bar = self.result_view.verticalScrollBar()
            bar.setValue(bar.maximum())

    def _update_panel_height(self):
        height = max(88, self.top_widget.sizeHint().height() + self.status_label.sizeHint().height() + 4)
        if self.suggest_list.isVisible():
            height += self.suggest_list.height()
        if self.meta_header.isVisible():
            inner_w = _PANEL_WIDTH - 2
            meta_h = self.meta_header.heightForWidth(inner_w) if self.meta_header.hasHeightForWidth() else self.meta_header.sizeHint().height()
            if meta_h <= 0:
                meta_h = self.meta_header.sizeHint().height()
            self.meta_header.setFixedHeight(meta_h)
            height += meta_h
        if self.result_view.isVisible():
            doc = self.result_view.document()
            doc.setTextWidth(_PANEL_WIDTH - 44)
            doc_height = int(doc.size().height()) + 38
            max_body = 420 if self.meta_header.isVisible() else 480
            remaining = max(100, _MAX_PANEL_HEIGHT - height)
            cap = min(max_body, remaining)
            view_height = max(min(100, cap), min(cap, doc_height))
            self.result_view.setFixedHeight(view_height)
            height += view_height
        self.setFixedHeight(min(_MAX_PANEL_HEIGHT, height))

    def dismiss(self):
        self._drag_offset = None
        self._suggest_timer.stop()
        self._stop_voice_playback()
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
        if not self._visible_state:
            return False
        if self._active_state:
            return True
        left, top, right, bottom = self._rect_state
        return left <= x <= right and top <= y <= bottom

    def shutdown(self):
        self._copy_reset_timer.stop()
        self.dismiss()
        if self._voice_cache_dir.isValid():
            self._voice_cache_dir.remove()
        self._voice_cache.clear()
        self.close()

    def _cancel_lookup(self):
        req, self._lookup_request = self._lookup_request, None
        if req is not None:
            req.cancel()

    def _cancel_suggest(self):
        req, self._suggest_request = self._suggest_request, None
        if req is not None:
            req.cancel()

    def _cancel_voice(self):
        req, self._voice_request = self._voice_request, None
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
        self._cancel_voice()
        self._cancel_ai()

    def _begin_drag(self, global_pos: QPoint):
        self._dragged_at = time.monotonic()
        wh = self.windowHandle()
        if wh is not None and wh.startSystemMove():
            self._drag_offset = None
            return
        self._drag_offset = global_pos - self.frameGeometry().topLeft()

    def eventFilter(self, obj, event):
        if obj in (self.top_widget, self.badge_label, self.meta_header):
            if event.type() == QEvent.Type.MouseButtonPress and event.button() == Qt.MouseButton.LeftButton:
                self._begin_drag(event.globalPosition().toPoint())
                return True
            if event.type() == QEvent.Type.MouseMove and self._drag_offset is not None:
                if event.buttons() & Qt.MouseButton.LeftButton:
                    self.move(event.globalPosition().toPoint() - self._drag_offset)
                    return True
            if event.type() == QEvent.Type.MouseButtonRelease and self._drag_offset is not None:
                self._drag_offset = None
                return True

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
            now = time.monotonic()
            in_grace = (
                self._drag_offset is not None
                or (now - self._summoned_at) <= 0.22
                or (now - self._dragged_at) <= 0.35
            )
            if not active and not self.pin_btn.isChecked() and not in_grace:
                self.dismiss()
        super().changeEvent(event)

    def moveEvent(self, event):
        super().moveEvent(event)
        self._sync_bounds_state()

    def resizeEvent(self, event):
        super().resizeEvent(event)
        self._sync_bounds_state()

    def mousePressEvent(self, event):
        pt = event.position().toPoint()
        in_top = self.top_widget.geometry().contains(pt)
        in_meta = self.meta_header.isVisible() and self.meta_header.geometry().contains(pt)
        if event.button() == Qt.MouseButton.LeftButton and (in_top or in_meta):
            self._begin_drag(event.globalPosition().toPoint())
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event):
        if self._drag_offset is not None and (event.buttons() & Qt.MouseButton.LeftButton):
            self.move(event.globalPosition().toPoint() - self._drag_offset)
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event):
        self._drag_offset = None
        super().mouseReleaseEvent(event)


__all__ = ["DictPanel", "render_dict_card_html"]
