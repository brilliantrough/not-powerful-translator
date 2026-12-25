r"""
Author: brilliantrough pzyinnju@163.com
Date: 2023-06-29 00:09:28
LastEditors: brilliantrough pzyinnju@163.com
LastEditTime: 2023-06-30 22:05:09
FilePath: \googletranslate\translate_ui\mainwindow.py
Description: 

Copyright (c) 2023 by {brilliantrough pzyinnju@163.com}, All Rights Reserved.  """

import re
import sys
import time
import warnings
from types import MethodType

sys.path.append(".")

from PySide6.QtCore import (
    QObject,
    QPoint,
    QSize,
    Qt,
    QThread,
    QTimer,
    QUrl,
    Signal,
    Slot,
)
from PySide6.QtGui import (
    QAction,
    QCursor,
    QDesktopServices,
    QFocusEvent,
    QHideEvent,
    QIcon,
    QKeyEvent,
    QShowEvent,
    QTextBlockFormat,
    QTextCursor,
)
from PySide6.QtNetwork import QNetworkProxyFactory
from PySide6.QtWidgets import (
    QApplication,
    QButtonGroup,
    QComboBox,
    QFontDialog,
    QFrame,
    QHBoxLayout,
    QInputDialog,
    QLabel,
    QMainWindow,
    QMenu,
    QMessageBox,
    QPlainTextEdit,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

import icon_rc  # noqa: F401  # registers Qt :/ resources
from getinfo import InfoPopup
from menu.settings_manager import SettingsManager
from menu.settings_window import SettingsWindow
from mouse_listen import MouseListener
from utils.func import clickFunc
from utils.markdown_renderer import render_markdown_document
from utils.settings import (
    ARGS_TUPLE,
    ENGINE_NAME_DICT,
    ENGINE_TUPLE,
    Engine,
    GlobalConditionVariables,
    MutableSharedSettings,
    RuntimeSettings,
    Settings,
    WindowSettings,
    set_MOUSE_LISTEN_KEEP_GOING,
    setProxy,
)
from utils.sst import ScreenCaptureTool
from utils.ui_theme import (
    apply_app_theme,
    apply_windows_titlebar_style,
    configure_high_dpi,
    make_ui_font,
)
from widget.customButton import CustomButton
from widget.customtextbrowser import CustomTextBrowser
from widget.dict_panel import DictPanel


def check_ip(string: str = None) -> bool:
    """判断是否为 ip 地址加端口号的形式"""
    pattern = r"(\b(?:[0-9]{1,3}\.){3}[0-9]{1,3}\b|[a-zA-Z0-9.-]+\.[a-zA-Z]{2,}|localhost):([0-9]+)"
    return re.match(pattern, str(string)) is not None


warnings.filterwarnings("ignore")

version = "3.0.0"
proxies = None
BAIDU = 0
OPENAI = 1
SUCCESS = "成功"
FAILED = "失败"

ABOUT = f"""
<p style='font-size: 14px; font-weight: 700;'>不太全能的翻译 (Not Powerful Translator) {version}</p>
<p style='font-size: 13px; color: #52525b;'>暂无任何许可证</p>
<p style='font-size: 13px; color: #52525b;'>作者：brilliantrough / pezayo</p>
"""


def _classify_status_state(status: str) -> str:
    text = (status or "").strip()
    if not text or text == "就绪":
        return "idle"
    if any(token in text for token in ("正在", "翻译中", "截图")):
        if "完成" in text:
            return "ok"
        if "取消" in text:
            return "idle"
        return "busy"
    if any(token in text for token in ("失败", "错误", "超时", "未配置", "异常", "Error", "error")):
        return "error"
    if any(token in text for token in ("完成", "成功", "已复制")):
        return "ok"
    return "idle"


def _should_translate_en2zh(text: str) -> bool:
    cjk = sum(
        1
        for ch in text
        if ("\u4e00" <= ch <= "\u9fff") or ("\u3400" <= ch <= "\u4dbf") or ("\uf900" <= ch <= "\ufaff")
    )
    latin = sum(1 for ch in text if ("a" <= ch <= "z") or ("A" <= ch <= "Z"))
    return not (cjk > 0 and cjk * 2 >= latin)


class _TranslatePairCard(QFrame):
    """现代双栏翻译卡片：左侧原文输入 + 右侧译文结果与状态。"""

    def __init__(
        self,
        source_title: str,
        target_title: str,
        input_placeholder: str,
        output_placeholder: str,
        on_translate,
        on_copy,
        on_exit_minimal,
        on_markdown_toggled=None,
        parent=None,
    ):
        super().__init__(parent)
        self.setObjectName("translateCard")
        self._on_markdown_toggled = on_markdown_toggled
        self._raw_output: str = ""
        self._markdown_enabled: bool = True
        self._font_size_pt: float = 12.0
        self._render_timer = QTimer(self)
        self._render_timer.setSingleShot(True)
        self._render_timer.setInterval(55)
        self._render_timer.timeout.connect(self._render_output)
        self._copy_reset_timer = QTimer(self)
        self._copy_reset_timer.setSingleShot(True)
        self._copy_reset_timer.timeout.connect(self._reset_copy_state)

        root = QHBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        # ---- 左侧原文栏 ----
        self.source_pane = QWidget(self)
        self.source_pane.setObjectName("sourcePane")
        src_layout = QVBoxLayout(self.source_pane)
        src_layout.setContentsMargins(0, 0, 0, 0)
        src_layout.setSpacing(0)

        src_header = QWidget(self.source_pane)
        src_header.setFixedHeight(40)
        src_hl = QHBoxLayout(src_header)
        src_hl.setContentsMargins(16, 6, 12, 6)
        src_hl.setSpacing(6)

        src_label = QLabel(source_title, src_header)
        src_label.setObjectName("paneLangLabel")
        src_hl.addWidget(src_label)
        src_hl.addStretch()

        self.clear_btn = QPushButton("清空", src_header)
        self.clear_btn.setObjectName("ghostMiniBtn")
        self.clear_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.clear_btn.clicked.connect(self._clear_input)
        src_hl.addWidget(self.clear_btn)

        self.translate_btn = QPushButton("翻译", src_header)
        self.translate_btn.setObjectName("translateActionBtn")
        self.translate_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.translate_btn.setToolTip("立即翻译 (Enter)")
        self.translate_btn.clicked.connect(on_translate)
        src_hl.addWidget(self.translate_btn)

        src_divider = QFrame(self.source_pane)
        src_divider.setObjectName("paneHeaderDivider")
        src_divider.setFixedHeight(1)

        self.input_edit = QPlainTextEdit(self.source_pane)
        self.input_edit.setObjectName("cardInput")
        self.input_edit.setPlaceholderText(input_placeholder)
        self.input_edit.textChanged.connect(self._update_char_count)

        self.source_footer = QWidget(self.source_pane)
        self.source_footer.setFixedHeight(30)
        src_fl = QHBoxLayout(self.source_footer)
        src_fl.setContentsMargins(16, 0, 14, 6)
        src_fl.setSpacing(8)
        self.char_count_label = QLabel("0 字符", self.source_footer)
        self.char_count_label.setObjectName("paneMetaHint")
        src_fl.addWidget(self.char_count_label)
        src_fl.addStretch()
        enter_hint = QLabel("Enter 翻译 · Shift+Enter 换行", self.source_footer)
        enter_hint.setObjectName("paneMetaHint")
        src_fl.addWidget(enter_hint)

        src_layout.addWidget(src_header)
        src_layout.addWidget(src_divider)
        src_layout.addWidget(self.input_edit, 1)
        src_layout.addWidget(self.source_footer)

        # ---- 中间细分隔线 ----
        self.pane_divider = QFrame(self)
        self.pane_divider.setObjectName("paneDivider")
        self.pane_divider.setFixedWidth(1)

        # ---- 右侧译文栏 ----
        self.target_pane = QWidget(self)
        self.target_pane.setObjectName("targetPane")
        tgt_layout = QVBoxLayout(self.target_pane)
        tgt_layout.setContentsMargins(0, 0, 0, 0)
        tgt_layout.setSpacing(0)

        tgt_header = QWidget(self.target_pane)
        tgt_header.setFixedHeight(40)
        tgt_hl = QHBoxLayout(tgt_header)
        tgt_hl.setContentsMargins(16, 6, 12, 6)
        tgt_hl.setSpacing(8)

        tgt_label = QLabel(target_title, tgt_header)
        tgt_label.setObjectName("paneLangLabel")
        tgt_hl.addWidget(tgt_label)

        self.engine_badge = QLabel("Google", tgt_header)
        self.engine_badge.setObjectName("engineBadge")
        tgt_hl.addWidget(self.engine_badge)
        tgt_hl.addStretch()

        self.exit_minimal_btn = QPushButton("退出极简", tgt_header)
        self.exit_minimal_btn.setObjectName("ghostMiniBtn")
        self.exit_minimal_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.exit_minimal_btn.clicked.connect(on_exit_minimal)
        self.exit_minimal_btn.hide()
        tgt_hl.addWidget(self.exit_minimal_btn)

        self.markdown_btn = QPushButton("MD", tgt_header)
        self.markdown_btn.setObjectName("ghostMiniBtn")
        self.markdown_btn.setCheckable(True)
        self.markdown_btn.setChecked(True)
        self.markdown_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.markdown_btn.setToolTip("切换 Markdown 与公式渲染 / 纯文本源码（复制始终保留原始 Markdown）")
        self.markdown_btn.toggled.connect(self._on_markdown_btn_toggled)
        tgt_hl.addWidget(self.markdown_btn)

        self.copy_btn = QPushButton("复制", tgt_header)
        self.copy_btn.setObjectName("ghostMiniBtn")
        self.copy_btn.setIcon(QIcon(":/icon-copy.svg"))
        self.copy_btn.setIconSize(QSize(14, 14))
        self.copy_btn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.copy_btn.setToolTip("复制译文（保留原始 Markdown）")
        self.copy_btn.clicked.connect(lambda: self._handle_copy(on_copy))
        tgt_hl.addWidget(self.copy_btn)

        tgt_divider = QFrame(self.target_pane)
        tgt_divider.setObjectName("paneHeaderDivider")
        tgt_divider.setFixedHeight(1)

        self.output_view = CustomTextBrowser(self.target_pane, show_floating_copy=False)
        self.output_view.setObjectName("cardOutput")
        self.output_view.setOpenLinks(False)
        self.output_view.setOpenExternalLinks(False)
        self.output_view.setPlaceholderText(output_placeholder)

        self.target_footer = QWidget(self.target_pane)
        self.target_footer.setFixedHeight(30)
        tgt_fl = QHBoxLayout(self.target_footer)
        tgt_fl.setContentsMargins(16, 0, 14, 6)
        tgt_fl.setSpacing(8)
        self.status_label = QLabel("就绪", self.target_footer)
        self.status_label.setObjectName("statusLabel")
        self.status_label.setProperty("state", "idle")
        tgt_fl.addWidget(self.status_label)
        tgt_fl.addStretch()
        self.hotkey_hint = QLabel("Alt+D 查词", self.target_footer)
        self.hotkey_hint.setObjectName("paneMetaHint")
        tgt_fl.addWidget(self.hotkey_hint)

        tgt_layout.addWidget(tgt_header)
        tgt_layout.addWidget(tgt_divider)
        tgt_layout.addWidget(self.output_view, 1)
        tgt_layout.addWidget(self.target_footer)

        root.addWidget(self.source_pane, 1)
        root.addWidget(self.pane_divider)
        root.addWidget(self.target_pane, 1)

    def _clear_input(self) -> None:
        self.input_edit.clear()
        self.input_edit.setFocus()

    def _update_char_count(self) -> None:
        count = len(self.input_edit.toPlainText())
        self.char_count_label.setText(f"{count} 字符")

    def _on_markdown_btn_toggled(self, checked: bool) -> None:
        self.set_markdown_enabled(checked)
        if self._on_markdown_toggled is not None:
            self._on_markdown_toggled(checked)

    def raw_output_text(self) -> str:
        return self._raw_output if self._raw_output else self.output_view.toPlainText()

    def clear_output(self) -> None:
        self._render_timer.stop()
        self._raw_output = ""
        self.output_view.clear()

    def append_output_chunk(self, chunk: str, *, flush_immediately: bool = False) -> None:
        if chunk:
            self._raw_output += chunk
        if flush_immediately:
            self._render_timer.stop()
            self._render_output()
        elif not self._render_timer.isActive():
            self._render_timer.start()

    def set_markdown_enabled(self, enabled: bool) -> None:
        enabled = bool(enabled)
        if self.markdown_btn.isChecked() != enabled:
            self.markdown_btn.blockSignals(True)
            self.markdown_btn.setChecked(enabled)
            self.markdown_btn.blockSignals(False)
        if self._markdown_enabled != enabled:
            self._markdown_enabled = enabled
            if self._raw_output:
                self._render_timer.stop()
                self._render_output()

    def set_font_size_pt(self, pt: float) -> None:
        self._font_size_pt = max(9.0, float(pt))
        if self._markdown_enabled and self._raw_output:
            self._render_output()

    def _render_output(self) -> None:
        vbar = self.output_view.verticalScrollBar()
        was_at_bottom = vbar.value() >= vbar.maximum() - 4
        prev_val = vbar.value()
        if self._markdown_enabled and self._raw_output:
            self.output_view.setHtml(
                render_markdown_document(self._raw_output, font_size_pt=self._font_size_pt)
            )
        else:
            self.output_view.setPlainText(self._raw_output)
            if self._raw_output:
                cursor = self.output_view.textCursor()
                cursor.select(QTextCursor.SelectionType.Document)
                block_format = QTextBlockFormat()
                block_format.setLineHeight(150, QTextBlockFormat.ProportionalHeight.value)
                cursor.setBlockFormat(block_format)
        vbar.setValue(vbar.maximum() if was_at_bottom else min(prev_val, vbar.maximum()))

    def _handle_copy(self, on_copy) -> None:
        if not self.raw_output_text():
            return
        on_copy()
        self.copy_btn.setText("已复制")
        self.copy_btn.setProperty("copied", True)
        self.copy_btn.style().unpolish(self.copy_btn)
        self.copy_btn.style().polish(self.copy_btn)
        self._copy_reset_timer.start(1200)

    def _reset_copy_state(self) -> None:
        self.copy_btn.setText("复制")
        self.copy_btn.setProperty("copied", False)
        self.copy_btn.style().unpolish(self.copy_btn)
        self.copy_btn.style().polish(self.copy_btn)

    def set_status(self, text: str) -> None:
        label = (text or "").strip() or "就绪"
        self.status_label.setText(label)
        state = _classify_status_state(label)
        if self.status_label.property("state") != state:
            self.status_label.setProperty("state", state)
            self.status_label.style().unpolish(self.status_label)
            self.status_label.style().polish(self.status_label)

    def set_input_hidden(self, hidden: bool) -> None:
        self.source_pane.setVisible(not hidden)
        self.pane_divider.setVisible(not hidden)
        if self.target_pane.property("fullWidth") != hidden:
            self.target_pane.setProperty("fullWidth", hidden)
            self.target_pane.style().unpolish(self.target_pane)
            self.target_pane.style().polish(self.target_pane)

    def set_minimalist(self, enabled: bool) -> None:
        self.source_footer.setVisible(not enabled)
        self.target_footer.setVisible(not enabled)
        self.exit_minimal_btn.setVisible(enabled)


class MainWindow(QMainWindow):
    def __init__(self, parent=None):
        super(MainWindow, self).__init__(parent)
        self.closing = False
        self.screenshot = ScreenCaptureTool(self)
        self.clipboard = None
        self.engine = None
        self.reserve_flag: bool = False
        self.settings_manager = SettingsManager()
        self.dict_panel = DictPanel(self.settings_manager)
        self._current_mode: int = 0

        self._build_modern_ui()
        self.initSettings()
        self.initMenu()
        self.initVariables()
        self.initSelectTextThread()
        self.initButtons()
        self.initActions()
        self.initWindows()

    def _build_modern_ui(self) -> None:
        self.setWindowTitle("Not Powerful Translator")
        self.resize(840, 480)
        self.setMinimumSize(620, 360)

        root_widget = QWidget(self)
        root_widget.setObjectName("appCanvas")
        root_layout = QVBoxLayout(root_widget)
        root_layout.setContentsMargins(0, 0, 0, 0)
        root_layout.setSpacing(0)

        # ---- 单行现代顶栏 ----
        self.app_header = QFrame(root_widget)
        self.app_header.setObjectName("appHeader")
        self.app_header.setFixedHeight(50)
        header_layout = QHBoxLayout(self.app_header)
        header_layout.setContentsMargins(16, 8, 16, 8)
        header_layout.setSpacing(8)

        # 分段模式切换（英译汉 | 汉译英 | 双语）
        mode_segment = QFrame(self.app_header)
        mode_segment.setObjectName("modeSegment")
        seg_layout = QHBoxLayout(mode_segment)
        seg_layout.setContentsMargins(3, 3, 3, 3)
        seg_layout.setSpacing(2)

        self.mode_group = QButtonGroup(self)
        self.mode_group.setExclusive(True)
        self._mode_buttons: list[QPushButton] = []
        for idx, text in enumerate(("英译汉", "汉译英", "双语")):
            btn = QPushButton(text, mode_segment)
            btn.setObjectName("modeSegmentBtn")
            btn.setCheckable(True)
            btn.setCursor(Qt.CursorShape.PointingHandCursor)
            self.mode_group.addButton(btn, idx)
            seg_layout.addWidget(btn)
            self._mode_buttons.append(btn)
        self._mode_buttons[0].setChecked(True)
        header_layout.addWidget(mode_segment)

        # 翻译引擎选择
        self.engineBox = QComboBox(self.app_header)
        self.engineBox.setObjectName("engineSelect")
        self.engineBox.addItems(["Google", "DeepL", "Baidu", "OpenAI"])
        self.engineBox.setMinimumWidth(104)
        self.engineBox.setCursor(Qt.CursorShape.PointingHandCursor)
        header_layout.addWidget(self.engineBox)

        header_layout.addStretch()

        # 划词开关胶囊
        self.selectionBtn = QPushButton("划词", self.app_header)
        self.selectionBtn.setObjectName("chipToggle")
        self.selectionBtn.setCheckable(True)
        self.selectionBtn.setChecked(True)
        self.selectionBtn.setFixedHeight(32)
        self.selectionBtn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.selectionBtn.setToolTip("开启/暂停划词翻译 (Shift+Space)")
        header_layout.addWidget(self.selectionBtn)

        # 查词入口胶囊
        self.dictBtn = QPushButton("查词", self.app_header)
        self.dictBtn.setObjectName("dictTrigger")
        self.dictBtn.setIcon(QIcon(":/icon-search.svg"))
        self.dictBtn.setIconSize(QSize(14, 14))
        self.dictBtn.setFixedHeight(32)
        self.dictBtn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.dictBtn.setToolTip("呼出独立查词面板（全局热键默认 Alt+D）")
        header_layout.addWidget(self.dictBtn)

        # 分隔线
        header_divider = QFrame(self.app_header)
        header_divider.setObjectName("headerDivider")
        header_divider.setFixedSize(1, 18)
        header_layout.addWidget(header_divider)

        # 置顶 / 截图 / 设置 / 更多 图标按钮
        self.onTopBtn = self._make_icon_button(":/icon-pin.svg", "始终置顶", checkable=True)
        self.screenshotBtn = self._make_icon_button(":/icon-capture.svg", "截图翻译")
        self.settingsBtn = self._make_icon_button(":/icon-settings.svg", "统一设置")
        self.moreBtn = self._make_icon_button(":/icon-more.svg", "更多选项")
        header_layout.addWidget(self.onTopBtn)
        header_layout.addWidget(self.screenshotBtn)
        header_layout.addWidget(self.settingsBtn)
        header_layout.addWidget(self.moreBtn)

        root_layout.addWidget(self.app_header)

        # ---- 主翻译画布（双栏现代卡片） ----
        canvas_body = QWidget(root_widget)
        body_layout = QVBoxLayout(canvas_body)
        body_layout.setContentsMargins(16, 14, 16, 16)
        body_layout.setSpacing(12)

        self.card_en2zh = _TranslatePairCard(
            source_title="英文 · 原文",
            target_title="中文 · 译文",
            input_placeholder="输入英文，Enter 翻译，Shift+Enter 换行",
            output_placeholder="译文将显示在这里",
            on_translate=self.en2zhTranslate,
            on_copy=self.copyZH,
            on_exit_minimal=lambda: self.actionMinimalist_Mode.setChecked(False),
            on_markdown_toggled=self.setMarkdownRender,
            parent=canvas_body,
        )
        self.card_zh2en = _TranslatePairCard(
            source_title="中文 · 原文",
            target_title="English · 译文",
            input_placeholder="输入中文，Enter 翻译，Shift+Enter 换行",
            output_placeholder="Translation will appear here",
            on_translate=self.zh2enTranslate,
            on_copy=self.copyEN,
            on_exit_minimal=lambda: self.actionMinimalist_Mode.setChecked(False),
            on_markdown_toggled=self.setMarkdownRender,
            parent=canvas_body,
        )
        self.inputEN = self.card_en2zh.input_edit
        self.outputZH = self.card_en2zh.output_view
        self.inputZH = self.card_zh2en.input_edit
        self.outputEN = self.card_zh2en.output_view

        body_layout.addWidget(self.card_en2zh, 1)
        body_layout.addWidget(self.card_zh2en, 1)
        self.card_zh2en.hide()

        root_layout.addWidget(canvas_body, 1)
        self.setCentralWidget(root_widget)
        apply_windows_titlebar_style(self)

    def _make_icon_button(self, icon_path: str, tooltip: str, *, checkable: bool = False) -> QPushButton:
        btn = QPushButton(self.app_header)
        btn.setObjectName("headerIconBtn")
        btn.setIcon(QIcon(icon_path))
        btn.setIconSize(QSize(16, 16))
        btn.setFixedSize(32, 32)
        btn.setCheckable(checkable)
        btn.setCursor(Qt.CursorShape.PointingHandCursor)
        btn.setToolTip(tooltip)
        return btn

    def initSettings(self):
        self.settings = self.settings_manager.settings
        proxy = self.settings_manager.get_setting("service_settings", "proxy")
        Settings.PROXY = proxy
        if check_ip(proxy):
            self.address = proxy.split(":")[0]
            self.port = int(proxy.split(":")[1])
            Settings.PROXY_ADDRESS, Settings.PROXY_PORT = self.address, self.port
        self.baiduid = self.settings_manager.get_setting(
            "service_settings", "BAIDU_APP_ID", "xxxxxxxx"
        )
        self.baidukey = self.settings_manager.get_setting(
            "service_settings", "BAIDU_KEY", "xxxxxxxx"
        )
        self.openaibase = self.settings_manager.get_openai_base_url()
        self.openaikey = self.settings_manager.get_setting(
            "service_settings", "OPENAI_API_KEY", "sk-xxxxxxx"
        )
        self.proxy = self.settings_manager.get_setting(
            "service_settings", "proxy", "http://localhost:7890"
        )
        self.translation_engine = self.settings_manager.get_setting(
            "service_settings", "translation_engine", "Google"
        )
        self.updateServiceSettings()
        self.setFocusPolicy(Qt.ClickFocus)
        self.setWindowTitle("Not Powerful Translator")

    def saveSettings(self):
        self.settings_manager.save_settings()

    def initVariables(self):
        self.en2zh = Translation(self, en2zh=True)
        self.zh2en = Translation(self, en2zh=False)
        self.engine: int = Engine.GOOGLE
        self.clipboard = QApplication.clipboard()
        self.address: str = ""
        self.port: int = 7890
        self.focused_flag: bool = False

    def initMenu(self):
        self.more_menu = QMenu(self)

        dict_hotkey = self.settings_manager.get_setting("shortcut_settings", "dict_hotkey", "Alt+D") or "Alt+D"
        self.open_dict_action = QAction(f"查单词面板 ({dict_hotkey})", self)
        self.open_dict_action.setShortcut("Ctrl+Shift+D")
        self.open_dict_action.triggered.connect(self.summonDictPanel)
        self.addAction(self.open_dict_action)
        self.more_menu.addAction(self.open_dict_action)

        open_settings_action = QAction("统一设置…", self)
        open_settings_action.triggered.connect(self.openSettingsWindow)
        self.more_menu.addAction(open_settings_action)

        self.more_menu.addSeparator()

        self.actionHide_Input = QAction("隐藏输入框", self)
        self.actionHide_Input.setCheckable(True)
        self.more_menu.addAction(self.actionHide_Input)

        self.actionMinimalist_Mode = QAction("极简模式", self)
        self.actionMinimalist_Mode.setCheckable(True)
        self.actionMinimalist_Mode.setShortcut("Ctrl+Shift+M")
        self.addAction(self.actionMinimalist_Mode)
        self.more_menu.addAction(self.actionMinimalist_Mode)

        self.actionAuto_Copy_EN = QAction("自动复制英文输出", self)
        self.actionAuto_Copy_EN.setCheckable(True)
        self.actionAuto_Copy_EN.setChecked(True)
        self.more_menu.addAction(self.actionAuto_Copy_EN)

        self.actionChatGPT_Stream = QAction("ChatGPT 流式输出", self)
        self.actionChatGPT_Stream.setCheckable(True)
        self.actionChatGPT_Stream.setChecked(True)
        self.more_menu.addAction(self.actionChatGPT_Stream)

        self.actionMarkdown_Render = QAction("译文 Markdown 与公式渲染", self)
        self.actionMarkdown_Render.setCheckable(True)
        self.actionMarkdown_Render.setChecked(True)
        self.more_menu.addAction(self.actionMarkdown_Render)

        self.actionCancel_Mouse_Backstage = QAction("后台暂停划词监听", self)
        self.actionCancel_Mouse_Backstage.setCheckable(True)
        self.more_menu.addAction(self.actionCancel_Mouse_Backstage)

        self.more_menu.addSeparator()

        font_menu = self.more_menu.addMenu("字体设置")
        self.actionFontZH = QAction("中文字体…", self)
        self.actionFontEN = QAction("英文字体…", self)
        font_menu.addAction(self.actionFontZH)
        font_menu.addAction(self.actionFontEN)

        self.actionProxy = QAction("设置代理…", self)
        self.actionCheck_Proxy = QAction("检查代理", self)
        self.actionModify_OpenAI_API = QAction("修改 OpenAI API…", self)
        self.actionModify_Baidu_API = QAction("修改百度 API…", self)
        self.more_menu.addAction(self.actionProxy)
        self.more_menu.addAction(self.actionCheck_Proxy)
        self.more_menu.addAction(self.actionModify_OpenAI_API)
        self.more_menu.addAction(self.actionModify_Baidu_API)

        self.more_menu.addSeparator()

        self.actionManual = QAction("帮助手册", self)
        self.actionAbout = QAction("关于", self)
        self.more_menu.addAction(self.actionManual)
        self.more_menu.addAction(self.actionAbout)

    def _show_more_menu(self) -> None:
        anchor = self.moreBtn.mapToGlobal(QPoint(self.moreBtn.width(), self.moreBtn.height() + 4))
        menu_w = self.more_menu.sizeHint().width()
        self.more_menu.exec(QPoint(anchor.x() - menu_w, anchor.y()))

    def initActions(self):
        self.actionHide_Input.toggled.connect(self.hideInputChanged)
        self.actionChatGPT_Stream.toggled.connect(self.setChatGPTStream)
        self.setChatGPTStream()
        self.actionMarkdown_Render.toggled.connect(self.setMarkdownRender)
        self.actionProxy.triggered.connect(self.setProxy)
        self.actionCheck_Proxy.triggered.connect(self.checkProxy)
        self.actionAbout.triggered.connect(self.aboutPopup)
        self.actionManual.triggered.connect(self.openManual)
        self.actionFontZH.triggered.connect(self.setFontZH)
        self.actionFontEN.triggered.connect(self.setFontEN)
        self.actionModify_Baidu_API.triggered.connect(self.modifyBaiduAPI)
        self.actionModify_OpenAI_API.triggered.connect(self.modifyOpenAIAPI)
        self.actionMinimalist_Mode.toggled.connect(self.minimalistMode)
        self.actionCancel_Mouse_Backstage.toggled.connect(self.cancelMouseBackstage)

    def initButtons(self):
        self.inputEN.installEventFilter(self)
        self.inputZH.installEventFilter(self)
        self.mode_group.idClicked.connect(self._on_mode_selected)
        self.engineBox.currentIndexChanged.connect(self.selectEngine)
        self.selectionBtn.toggled.connect(self.selectionToggled)
        self.onTopBtn.toggled.connect(self.onTopToggled)
        self.dictBtn.clicked.connect(self.summonDictPanel)
        self.screenshotBtn.clicked.connect(self.screenshotTranslate)
        self.settingsBtn.clicked.connect(self.openSettingsWindow)
        self.moreBtn.clicked.connect(self._show_more_menu)

        self.customButton = CustomButton(self, self.selectTextThread.mouseListener)
        self.customButton.onClick = MethodType(clickFunc, self.customButton)
        self.customButton.clicked.connect(self.customButton.onClick)

    def initWindows(self):
        self.setWindowTitle("Not Powerful Translator")
        self.setIcon(":/candy.ico")
        self.updateWindowSettings()
        self.updateRuntimeSettings()
        self._refresh_engine_badges()

    def resizeEvent(self, event):
        self.width = self.size().width()
        self.height = self.size().height()
        self.settings_manager.set_setting("window_settings", "width", self.width)
        self.settings_manager.set_setting("window_settings", "height", self.height)
        super().resizeEvent(event)

    def _on_mode_selected(self, mode_index: int) -> None:
        self._current_mode = mode_index
        self.updateWindow()

    def _format_engine_badge(self) -> str:
        idx = self.engineBox.currentIndex()
        if idx == 3:
            model = (Settings.OPENAI_MODEL or "").strip()
            return f"OpenAI · {model}" if model else "OpenAI"
        return self.engineBox.currentText() or "Google"

    def _refresh_engine_badges(self) -> None:
        badge = self._format_engine_badge()
        self.card_en2zh.engine_badge.setText(badge)
        self.card_zh2en.engine_badge.setText(badge)

    def selectEngine(self):
        if self.engineBox.currentIndex() == 0:
            self.setGoogleEngine()
            self.settings_manager.set_setting(
                "service_settings", "translation_engine", "Google"
            )
        elif self.engineBox.currentIndex() == 1:
            self.setDeepLEngine()
            self.settings_manager.set_setting(
                "service_settings", "translation_engine", "DeepL"
            )
        elif self.engineBox.currentIndex() == 2:
            self.setBaiduEngine()
            self.settings_manager.set_setting(
                "service_settings", "translation_engine", "Baidu"
            )
        else:
            self.setChatGPTEngine()
            self.settings_manager.set_setting(
                "service_settings", "translation_engine", "ChatGPT"
            )
        self._refresh_engine_badges()

    def updateWindow(self):
        hide_input = self.actionHide_Input.isChecked()
        self.card_en2zh.set_input_hidden(hide_input)
        self.card_zh2en.set_input_hidden(hide_input)
        if self._current_mode == 0:
            self.card_en2zh.show()
            self.card_zh2en.hide()
        elif self._current_mode == 1:
            self.card_en2zh.hide()
            self.card_zh2en.show()
        else:
            self.card_en2zh.show()
            self.card_zh2en.show()

    def initSelectTextThread(self):
        select_hotkey = self.settings_manager.get_setting("shortcut_settings", "hotkey", "Alt+Q")
        dict_hotkey = self.settings_manager.get_setting("shortcut_settings", "dict_hotkey", "Alt+D")
        self.selectTextThread = SelectTextThread(
            self,
            select_hotkey=select_hotkey,
            dict_hotkey=dict_hotkey,
            suppress_check=self.dict_panel.should_suppress_mouse,
        )
        self.selectTextThread.select_finished.connect(self.translateSelectedText)
        self.selectTextThread.triggerDictHotkey.connect(self.summonDictPanel)
        self.selectTextThread.start()

    def _is_pointer_in_dict_panel(self) -> bool:
        pos = QCursor.pos()
        return self.dict_panel.should_suppress_mouse(pos.x(), pos.y())

    @Slot()
    def summonDictPanel(self):
        if self.closing or self.screenshot.busy:
            return
        self.dict_panel.summon()

    def endSelectTextThread(self):
        print("endSelectTextThread")
        self.selectTextThread.quit()
        self.selectTextThread.wait()

    def setIcon(self, icon_path: str) -> None:
        icon = QIcon()
        icon.addFile(icon_path, QSize(), QIcon.Normal, QIcon.On)
        self.setWindowIcon(icon)

    def zh2enTranslate(self):
        text = self.inputZH.toPlainText()
        if not text.strip():
            self.card_zh2en.set_status("请输入要翻译的中文")
            return
        self.card_zh2en.set_status("正在翻译…")
        self.card_zh2en.clear_output()
        self.zh2en.translate(self.engine, text)

    def en2zhTranslate(self):
        text = self.inputEN.toPlainText()
        if not text.strip():
            self.card_en2zh.set_status("请输入要翻译的英文")
            return
        self.card_en2zh.set_status("正在翻译…")
        self.card_en2zh.clear_output()
        self.en2zh.translate(self.engine, text)

    def translateAll(self):
        self.zh2enTranslate()
        self.en2zhTranslate()

    def _ensure_en2zh_visible(self) -> None:
        if self._current_mode == 1:
            self._mode_buttons[0].setChecked(True)
            self._on_mode_selected(0)

    def _ensure_zh2en_visible(self) -> None:
        if self._current_mode == 0:
            self._mode_buttons[1].setChecked(True)
            self._on_mode_selected(1)

    def translateSelectedText(self, text):
        if self.closing or self.screenshot.busy or self.dict_panel.isActiveWindow():
            return
        if _should_translate_en2zh(text):
            self._ensure_en2zh_visible()
            self.inputEN.setPlainText(text)
            self.en2zhTranslate()
        else:
            self._ensure_zh2en_visible()
            self.inputZH.setPlainText(text)
            self.zh2enTranslate()

    def setGoogleEngine(self):
        self.engine = Engine.GOOGLE
        self.screenshot.engine = Engine.GOOGLE

    def setDeepLEngine(self):
        self.engine = Engine.DEEPL
        self.screenshot.engine = Engine.DEEPL

    def setBaiduEngine(self):
        self.engine = Engine.BAIDU
        self.screenshot.engine = Engine.BAIDU
        if not (self.baidukey and self.baiduid):
            self.modifyBaiduAPI()

    def setChatGPTEngine(self):
        self.engine = Engine.OPENAI
        self.screenshot.engine = Engine.OPENAI
        if not self.openaikey:
            self.modifyOpenAIAPI()

    @Slot(str, str, int)
    def getIdKey(self, base_or_id: str, api_key: str, api_class: int):
        if api_class == BAIDU:
            self.getBaiduIdKey(baidu_id=base_or_id, baidu_key=api_key)
        elif api_class == OPENAI:
            self.getOpenAIAPI(api_base=base_or_id, api_key=api_key)

    def getOpenAIAPI(self, api_base, api_key):
        if not api_key:
            self.engineBox.setCurrentIndex(0)
            self.engine = Engine.GOOGLE
            self.screenshot.engine = Engine.GOOGLE
            del self.popup
            return
        self.settings_manager.set_setting("service_settings", "OPENAI_BASE_URL", api_base)
        self.settings_manager.set_setting("service_settings", "OPENAI_API_KEY", api_key)
        self.openaibase = Settings.OPENAI_BASE_URL = self.settings_manager.get_openai_base_url()
        self.openaikey = Settings.OPENAI_API_KEY = api_key
        del self.popup
        self.selectTextThread.resume()

    def getBaiduIdKey(self, baidu_id: str, baidu_key: str):
        if not (baidu_id and baidu_key):
            self.engineBox.setCurrentIndex(0)
            self.engine = Engine.GOOGLE
            self.screenshot.engine = Engine.GOOGLE
            del self.popup
            return
        self.baiduid, self.baidukey = baidu_id, baidu_key
        Settings.BAIDU_APP_ID, Settings.BAIDU_API_KEY = baidu_id, baidu_key
        self.settings_manager.set_setting("service_settings", "BAIDU_APP_ID", baidu_id)
        self.settings_manager.set_setting("service_settings", "BAIDU_KEY", baidu_key)
        del self.popup
        self.selectTextThread.resume()

    @Slot()
    def modifyBaiduAPI(self):
        self.modifyAPIGeneral(BAIDU)

    @Slot()
    def modifyOpenAIAPI(self):
        self.modifyAPIGeneral(OPENAI)

    def modifyAPIGeneral(self, api_class: int):
        self.selectTextThread.pause()
        self.popup = InfoPopup(api_class=api_class)
        self.popup.submitted.connect(self.getIdKey)
        self.popup.show()

    @Slot(str, str)
    def getOutputZH(self, result: str, status: str):
        self.card_en2zh.append_output_chunk(result, flush_immediately=(status != "正在翻译…"))
        self.card_en2zh.set_status(status)

    @Slot(str, str)
    def getOutputEN(self, result: str, status: str):
        is_final = status != "正在翻译…"
        self.card_zh2en.append_output_chunk(result, flush_immediately=is_final)
        self.card_zh2en.set_status(status)
        if is_final and self.card_zh2en.raw_output_text():
            self.autoCopyEN()

    def onTopToggled(self, checked: bool):
        self.onTopBtn.setIcon(QIcon(":/icon-pin-active.svg" if checked else ":/icon-pin.svg"))
        WindowSettings.ALWAYS_ON_TOP = checked
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, checked)
        self.settings_manager.set_setting("window_settings", "always_on_top", checked)
        if checked and sys.platform != "win32":
            time.sleep(0.2)  # Linux WM 需要短暂间隔使置顶标志生效
        self.show()
        apply_windows_titlebar_style(self)

    def hideInputChanged(self, checked: bool):
        WindowSettings.HIDE_INPUT = checked
        self.settings_manager.set_setting("window_settings", "hide_input", checked)
        self.updateWindow()

    def selectionToggled(self, checked: bool):
        RuntimeSettings.USE_SELECT_TEXT = checked
        self.settings_manager.set_setting(
            "runtime_settings", "use_select_text", RuntimeSettings.USE_SELECT_TEXT
        )
        if RuntimeSettings.USE_SELECT_TEXT:
            self.selectTextThread.resume()
        else:
            self.selectTextThread.pause()

    def autoCopyEN(self):
        if self.actionAuto_Copy_EN.isChecked():
            self.copyEN()

    def copyZH(self):
        self.clipboard.setText(self.card_en2zh.raw_output_text())

    def copyEN(self):
        self.clipboard.setText(self.card_zh2en.raw_output_text())

    def setMarkdownRender(self, enabled: bool):
        enabled = bool(enabled)
        Settings.MARKDOWN_RENDER = enabled
        self.settings_manager.set_setting("runtime_settings", "markdown_render", enabled)
        if hasattr(self, "actionMarkdown_Render") and self.actionMarkdown_Render.isChecked() != enabled:
            self.actionMarkdown_Render.blockSignals(True)
            self.actionMarkdown_Render.setChecked(enabled)
            self.actionMarkdown_Render.blockSignals(False)
        self.card_en2zh.set_markdown_enabled(enabled)
        self.card_zh2en.set_markdown_enabled(enabled)

    def setChatGPTStream(self):
        Settings.STREAM = self.actionChatGPT_Stream.isChecked()

    def setProxy(self):
        proxy, ok = QInputDialog.getText(
            self,
            "设置代理",
            "请输入代理地址，例如：127.0.0.1:7890",
        )
        proxy = str(proxy)
        if ok and check_ip(proxy):
            self.settings_manager.set_setting("service_settings", "proxy", proxy)
            self.address = proxy.split(":")[0]
            self.port = int(proxy.split(":")[1])
            Settings.PROXY, Settings.PROXY_ADDRESS, Settings.PROXY_PORT = (
                proxy,
                self.address,
                self.port,
            )
            self.dict_panel.apply_settings()
            self.msgBox(
                "设置代理", "代理成功设置为：http://" + proxy, QMessageBox.Information
            )
        elif ok:
            self.msgBox(
                "设置代理",
                "代理不合法，设置失败：http://" + proxy,
                QMessageBox.Information,
            )

    def msgBox(self, title, text, icon):
        msg_box = QMessageBox(self)
        msg_box.setText(text)
        msg_box.setWindowTitle(title)
        msg_box.setStandardButtons(QMessageBox.Ok)
        msg_box.setIcon(icon)
        msg_box.exec()

    def checkProxy(self):
        proxy = self.settings_manager.get_setting(
            "service_settings", "proxy", "http://localhost:7890"
        )
        self.msgBox(
            "检查代理",
            "当前代理为：" + (proxy if check_ip(proxy) else "使用系统代理"),
            QMessageBox.Information,
        )

    def aboutPopup(self):
        QMessageBox.about(self, "关于", ABOUT)

    def openManual(self):
        QDesktopServices.openUrl(
            QUrl("https://github.com/brilliantrough/not-powerful-translator")
        )

    def minimalistMode(self):
        WindowSettings.SIMPLE_MODE = self.actionMinimalist_Mode.isChecked()
        self.settings_manager.set_setting(
            "window_settings", "simple_mode", WindowSettings.SIMPLE_MODE
        )
        self.app_header.setVisible(not WindowSettings.SIMPLE_MODE)
        self.card_en2zh.set_minimalist(WindowSettings.SIMPLE_MODE)
        self.card_zh2en.set_minimalist(WindowSettings.SIMPLE_MODE)

    def setFontZH(self):
        ok, font = QFontDialog.getFont(parent=self)
        if ok:
            self.inputZH.setFont(font)
            self.outputZH.setFont(font)

    def setFontEN(self):
        ok, font = QFontDialog.getFont(parent=self)
        if ok:
            self.inputEN.setFont(font)
            self.outputEN.setFont(font)

    def screenshotTranslate(self):
        """截图翻译"""
        if self.screenshot.busy or self.closing:
            return
        self.auto_hide_flag = RuntimeSettings.AUTO_HIDE
        self.mouse_listen_flag = RuntimeSettings.USE_MOUSE_LISTEN
        RuntimeSettings.AUTO_HIDE = False
        RuntimeSettings.USE_MOUSE_LISTEN = False
        self.customButton.hide()
        self._ensure_en2zh_visible()
        self.card_en2zh.set_status("正在截图，Esc 或右键取消…")
        self.screenshot.start()

    @Slot()
    def sst_finished_slot(self):
        self.inputEN.setPlainText(self.screenshot.text_todo)
        self.card_en2zh.clear_output()
        self.card_en2zh.append_output_chunk(self.screenshot.text_trans, flush_immediately=True)
        self.card_en2zh.set_status("截图翻译完成")
        RuntimeSettings.AUTO_HIDE = self.auto_hide_flag
        RuntimeSettings.USE_MOUSE_LISTEN = self.mouse_listen_flag

    @Slot()
    def sst_begin_slot(self):
        self.card_en2zh.set_status("正在截图翻译…")
        if self.isMinimized() or self.isHidden():
            self.showNormal()

    @Slot(str)
    def sst_failed_slot(self, status):
        self.card_en2zh.set_status(status)
        RuntimeSettings.AUTO_HIDE = self.auto_hide_flag
        RuntimeSettings.USE_MOUSE_LISTEN = self.mouse_listen_flag

    @Slot()
    def sst_canceled_slot(self):
        self.card_en2zh.set_status("已取消截图")
        RuntimeSettings.AUTO_HIDE = self.auto_hide_flag
        RuntimeSettings.USE_MOUSE_LISTEN = self.mouse_listen_flag

    def eventFilter(self, obj, event):
        """事件过滤器：Shift+Space 切划词，Shift+Enter 换行，Enter 翻译。"""
        if event.type() == 17 or event.type() == 18:
            return False
        if (
            event.type() == QKeyEvent.KeyPress
            and event.key() == Qt.Key_Space
            and event.modifiers() == (Qt.ShiftModifier)
        ):
            RuntimeSettings.USE_SELECT_TEXT = not RuntimeSettings.USE_SELECT_TEXT
            self.selectionBtn.setChecked(RuntimeSettings.USE_SELECT_TEXT)
            return True
        if obj == self.inputZH or obj == self.inputEN:
            if (
                event.type() == QKeyEvent.KeyPress
                and event.key() == Qt.Key_Return
                and event.modifiers() == Qt.ShiftModifier
            ):
                obj.insertPlainText("\n")
                return True
            elif event.type() == QKeyEvent.KeyPress and event.key() == Qt.Key_Return:
                if obj == self.inputZH:
                    self.zh2enTranslate()
                    self.clearFocus()
                else:
                    self.en2zhTranslate()
                    self.clearFocus()
                return True
        return False

    def focusInEvent(self, event: QFocusEvent):
        self.focused_flag = True

    def focusOutEvent(self, event: QFocusEvent):
        self.focused_flag = False

    def autoHideEvent(self, x, y):
        if RuntimeSettings.AUTO_HIDE:
            if not self.frameGeometry().contains(QPoint(x, y)):
                self.showMinimized()

    def hideEvent(self, event: QHideEvent) -> None:
        if RuntimeSettings.CANCEL_MOUSE_BACKSTAGE and not self.screenshot.busy and not self.closing:
            self.selectTextThread.pause()
        super().hideEvent(event)

    def showEvent(self, event: QShowEvent) -> None:
        if RuntimeSettings.CANCEL_MOUSE_BACKSTAGE and not self.screenshot.busy and not self.closing:
            self.selectTextThread.resume()
        super().showEvent(event)
        apply_windows_titlebar_style(self)

    def closeEvent(self, event) -> None:
        self.closing = True
        self.zh2en.cancel()
        self.en2zh.cancel()
        self.dict_panel.shutdown()
        self.screenshot.shutdown()
        self.card_en2zh.set_status("正在关闭…")
        self.card_zh2en.set_status("正在关闭…")
        self.settings_manager.save_settings()
        print("closeEvent")
        self.endSelectTextThread()
        super().closeEvent(event)
        QApplication.instance().quit()

    def cancelMouseBackstage(self):
        RuntimeSettings.CANCEL_MOUSE_BACKSTAGE = (
            self.actionCancel_Mouse_Backstage.isChecked()
        )

    def openSettingsWindow(self):
        self.settings_window = SettingsWindow(self.settings_manager)
        self.settings_window.settings_applied.connect(self.onSettingsChanged)
        self.settings_window.show()

    @Slot()
    def onSettingsChanged(self):
        """Handle settings changes."""
        self.updateWindowSettings()
        self.updateRuntimeSettings()
        self.updateServiceSettings()
        self.releaseConditionVariables()
        self.setFocus()
        if self.isMinimized() or self.isHidden():
            self.showNormal()

    def releaseConditionVariables(self):
        set_MOUSE_LISTEN_KEEP_GOING(False)
        with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
            GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.notify_all()
        with GlobalConditionVariables.CV_MOUSE_LISTEN:
            GlobalConditionVariables.CV_MOUSE_LISTEN.notify_all()

    def updateWindowSettings(self):
        """Update window settings from the settings manager."""
        WindowSettings.WIDTH = self.settings_manager.get_setting(
            "window_settings", "width", WindowSettings.WIDTH
        )
        WindowSettings.HEIGHT = self.settings_manager.get_setting(
            "window_settings", "height", WindowSettings.HEIGHT
        )
        WindowSettings.ALWAYS_ON_TOP = self.settings_manager.get_setting(
            "window_settings", "always_on_top", WindowSettings.ALWAYS_ON_TOP
        )
        WindowSettings.HIDE_INPUT = self.settings_manager.get_setting(
            "window_settings", "hide_input", WindowSettings.HIDE_INPUT
        )
        WindowSettings.HIDE_OUTPUT = self.settings_manager.get_setting(
            "window_settings", "hide_output", WindowSettings.HIDE_OUTPUT
        )
        WindowSettings.SIMPLE_MODE = self.settings_manager.get_setting(
            "window_settings", "simple_mode", WindowSettings.SIMPLE_MODE
        )
        self.resize(WindowSettings.WIDTH, WindowSettings.HEIGHT)
        self.actionMinimalist_Mode.setChecked(bool(WindowSettings.SIMPLE_MODE))
        self.onTopBtn.setChecked(bool(WindowSettings.ALWAYS_ON_TOP))
        self.actionHide_Input.setChecked(bool(WindowSettings.HIDE_INPUT))
        font_size = self.settings_manager.get_setting("general_settings", "font_size", 12)
        font_pt = max(10, min(28, int(font_size if font_size is not None else 12)))
        editor_font = make_ui_font(font_pt)
        for editor in (self.inputEN, self.inputZH, self.outputEN, self.outputZH):
            editor.setFont(editor_font)
            editor.document().setDefaultFont(editor_font)
        self.card_en2zh.set_font_size_pt(float(font_pt))
        self.card_zh2en.set_font_size_pt(float(font_pt))
        engine_name = self.settings_manager.get_setting("service_settings", "translation_engine", "Google")
        self.engineBox.setCurrentIndex(ENGINE_NAME_DICT.get(engine_name, Engine.GOOGLE))
        self.selectEngine()
        self.updateWindow()
        self.show()

    def updateRuntimeSettings(self):
        RuntimeSettings.USE_SELECT_TEXT = self.settings_manager.get_setting(
            "runtime_settings", "use_select_text"
        )
        RuntimeSettings.USE_MOUSE_LISTEN = self.settings_manager.get_setting(
            "runtime_settings", "use_mouse_listen"
        )
        RuntimeSettings.USE_BUTTON = self.settings_manager.get_setting(
            "runtime_settings", "use_button"
        )
        RuntimeSettings.USE_HOTKEY = self.settings_manager.get_setting(
            "runtime_settings", "use_hotkey"
        )
        RuntimeSettings.AUTO_HIDE = self.settings_manager.get_setting(
            "runtime_settings", "auto_hide"
        )
        RuntimeSettings.CANCEL_MOUSE_BACKSTAGE = self.settings_manager.get_setting(
            "runtime_settings", "cancel_mouse_backstage"
        )
        self.auto_hide_flag = RuntimeSettings.AUTO_HIDE
        self.selectionBtn.setChecked(bool(RuntimeSettings.USE_SELECT_TEXT))
        self.mouse_listen_flag = RuntimeSettings.USE_MOUSE_LISTEN
        self.actionCancel_Mouse_Backstage.setChecked(
            bool(RuntimeSettings.CANCEL_MOUSE_BACKSTAGE)
        )
        md_val = self.settings_manager.get_setting("runtime_settings", "markdown_render", True)
        self.setMarkdownRender(True if md_val is None else bool(md_val))

    def updateServiceSettings(self):
        self.screenshot.ocr_backend = self.settings_manager.get_setting(
            "ocr_settings", "backend", "tesseract"
        )
        Settings.OPENAI_MODEL = self.settings_manager.get_setting(
            "service_settings", "OPENAI_MODEL"
        )
        Settings.OPENAI_PROMPT_PRESET = (
            self.settings_manager.get_setting("service_settings", "OPENAI_PROMPT_PRESET", "web_academic")
            or "web_academic"
        )
        Settings.OPENAI_CUSTOM_PROMPT = (
            self.settings_manager.get_setting("service_settings", "OPENAI_CUSTOM_PROMPT", "") or ""
        )
        Settings.OPENAI_API_KEY = self.settings_manager.get_setting(
            "service_settings", "OPENAI_API_KEY"
        )
        self.openaikey = Settings.OPENAI_API_KEY
        Settings.OPENAI_BASE_URL = self.settings_manager.get_openai_base_url()
        self.openaibase = Settings.OPENAI_BASE_URL
        Settings.BAIDU_APP_ID = self.settings_manager.get_setting(
            "service_settings", "BAIDU_APP_ID"
        )
        Settings.BAIDU_API_KEY = self.settings_manager.get_setting(
            "service_settings", "BAIDU_KEY"
        )
        self.baiduid = Settings.BAIDU_APP_ID
        self.baidukey = Settings.BAIDU_API_KEY
        Settings.PROXY = self.settings_manager.get_setting("service_settings", "proxy")
        self.dict_panel.apply_settings()
        select_hotkey = self.settings_manager.get_setting("shortcut_settings", "hotkey", "Alt+Q") or "Alt+Q"
        dict_hotkey = self.settings_manager.get_setting("shortcut_settings", "dict_hotkey", "Alt+D") or "Alt+D"
        if hasattr(self, "open_dict_action"):
            self.open_dict_action.setText(f"查单词面板 ({dict_hotkey})")
        if hasattr(self, "dictBtn"):
            self.dictBtn.setToolTip(f"呼出独立查词面板（全局热键 {dict_hotkey}）")
        if hasattr(self, "card_en2zh"):
            self.card_en2zh.hotkey_hint.setText(f"{dict_hotkey} 查词")
            self.card_zh2en.hotkey_hint.setText(f"{dict_hotkey} 查词")
            self._refresh_engine_badges()
        if hasattr(self, "selectTextThread"):
            self.selectTextThread.mouseListener.update_hotkeys(select_hotkey, dict_hotkey)

    def moveToMousePosition(self):
        """Move the window to the current mouse position and show it."""
        if self.closing or self.screenshot.busy:
            return
        pos = QCursor.pos()
        self.move(pos.x(), pos.y())
        self.showNormal()


class Translation(QObject):
    def __init__(self, parent, en2zh):
        super().__init__(parent)
        self.en2zh = en2zh
        self.output = parent.getOutputZH if en2zh else parent.getOutputEN
        self.translator = None
        self.request = None

    def translate(self, engine, text):
        if self.parent().closing:
            return
        self.cancel()
        self.translator = ENGINE_TUPLE[engine](*ARGS_TUPLE[engine](0))
        setProxy(self.translator)
        request = self.translator.en2zh(text) if self.en2zh else self.translator.zh2en(text)
        self.request = request
        request.text.connect(
            lambda text: self.output(text, "正在翻译…") if self.request is request else None
        )
        request.finished.connect(lambda result, status: self._finished(request, status))

    def _finished(self, request, status):
        if self.request is request:
            self.output("", status)
            self.request = None
            self.translator.deleteLater()
            self.translator = None

    def cancel(self):
        request, self.request = self.request, None
        if request is not None:
            request.cancel()
        if self.translator is not None:
            self.translator.deleteLater()
            self.translator = None


class SelectTextThread(QThread):
    select_finished = Signal(str)
    triggerHotkey = Signal()
    triggerDictHotkey = Signal()

    def __init__(
        self,
        parent=None,
        select_hotkey: str = "Alt+Q",
        dict_hotkey: str = "Alt+D",
        suppress_check=None,
    ):
        super(SelectTextThread, self).__init__(parent)
        self.parent = parent
        self.mouseListener = MouseListener(
            select_hotkey=select_hotkey,
            dict_hotkey=dict_hotkey,
            suppress_check=suppress_check,
        )
        self.mouseListener.selectText.connect(self.selectTextFinished)
        self.mouseListener.triggerHotkey.connect(self.moveToMousePosition)
        self.mouseListener.triggerDictHotkey.connect(self.triggerDictHotkey.emit)
        self.mouseListener.popButton.connect(self.moveToMousePositionByMouse)
        self.mouseListener.clickAutoHide.connect(self.parent.autoHideEvent)

    def selectTextFinished(self, text):
        if RuntimeSettings.USE_SELECT_TEXT:
            self.select_finished.emit(text)

    def moveToMousePosition(self):
        if self.parent.closing or self.parent.screenshot.busy:
            return
        with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
            GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.notify_all()
        if RuntimeSettings.USE_MOUSE_LISTEN and RuntimeSettings.USE_SELECT_TEXT:
            if self.parent.isMinimized() or self.parent.isHidden():
                time.sleep(0.2)
                self.parent.moveToMousePosition()

    def moveToMousePositionByMouse(self):
        if self.parent.closing or self.parent.screenshot.busy or self.parent._is_pointer_in_dict_panel():
            MutableSharedSettings.POP_BUTTON = False
            set_MOUSE_LISTEN_KEEP_GOING(False)
            with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
                GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.notify_all()
            return
        self.parent.customButton.moveToMousePosition()

    def run(self):
        self.mouseListener.start()

    def pause(self):
        RuntimeSettings.USE_MOUSE_LISTEN = False

    def resume(self):
        RuntimeSettings.USE_MOUSE_LISTEN = True

    def quit(self):
        print("selectTextThread quit")
        self.mouseListener.quit()
        self.mouseListener.wait()
        super().quit()


def main():
    configure_high_dpi()
    app = QApplication([])
    apply_app_theme(app)
    QNetworkProxyFactory.setUseSystemConfiguration(True)
    window = MainWindow()
    window.show()

    app.exec()


if __name__ == "__main__":
    main()
