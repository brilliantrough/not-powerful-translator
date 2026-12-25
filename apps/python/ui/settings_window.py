"""现代化统一设置窗口：左侧极简导航栏 + 右侧对齐表单 + 原生平滑字体排版。"""

from __future__ import annotations

import copy
import sys

from PySide6.QtCore import QSize, Qt, Signal
from PySide6.QtGui import QIcon
from PySide6.QtWidgets import (
    QApplication,
    QCheckBox,
    QComboBox,
    QFormLayout,
    QFrame,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QMainWindow,
    QMessageBox,
    QPlainTextEdit,
    QPushButton,
    QScrollArea,
    QSpinBox,
    QStackedWidget,
    QVBoxLayout,
    QWidget,
)

from app.runtime_state import WindowSettings
from app.settings_store import SettingsManager
from core.engines.registry import available_specs, find_engine_spec
from core.ocr.backends import BACKENDS
from ui.theme import apply_app_theme, apply_windows_titlebar_style, resolve_ui_font_family


def _build_settings_stylesheet() -> str:
    return """
QFrame#settingsSidebar {
    background-color: #fafafa;
    border-right: 1px solid #eceef2;
}
QLabel#sidebarTitle {
    color: #71717a;
    font-size: 12px;
    padding: 4px 12px 6px 12px;
}
QListWidget#settingsNav {
    background: transparent;
    border: none;
    outline: none;
    font-size: 13px;
}
QListWidget#settingsNav::item {
    padding: 0px 12px;
    border-radius: 7px;
    color: #3f3f46;
}
QListWidget#settingsNav::item:hover {
    background-color: #f0f0f3;
    color: #18181b;
}
QListWidget#settingsNav::item:selected {
    background-color: #eff6ff;
    color: #1d4ed8;
}
QListWidget#settingsNav::item:selected:active,
QListWidget#settingsNav::item:focus {
    outline: none;
}
QScrollArea#settingsScroll {
    background-color: #ffffff;
    border: none;
}
QWidget#settingsPage {
    background-color: #ffffff;
}
QLabel#pageTitle {
    font-size: 18px;
    font-weight: 700;
    color: #18181b;
}
QLabel#pageSubtitle {
    font-size: 12px;
    color: #71717a;
    margin-bottom: 4px;
}
QLabel#fieldHint {
    font-size: 12px;
    color: #52525b;
    background-color: #f8fafc;
    border: 1px solid #e2e8f0;
    border-radius: 8px;
    padding: 10px 12px;
}
QFrame#sectionDivider {
    background-color: #eceef2;
    border: none;
}
QFrame#settingsFooter {
    background-color: #fafafa;
    border-top: 1px solid #eceef2;
}
"""


def _wrap_scroll_page(title: str, subtitle: str, form: QFormLayout, extra_widgets: list[QWidget] | None = None) -> QScrollArea:
    page = QWidget()
    page.setObjectName("settingsPage")
    outer = QVBoxLayout(page)
    outer.setContentsMargins(28, 18, 28, 18)
    outer.setSpacing(10)

    title_lbl = QLabel(title)
    title_lbl.setObjectName("pageTitle")
    sub_lbl = QLabel(subtitle)
    sub_lbl.setObjectName("pageSubtitle")
    sub_lbl.setWordWrap(True)
    divider = QFrame()
    divider.setObjectName("sectionDivider")
    divider.setFixedHeight(1)

    outer.addWidget(title_lbl)
    outer.addWidget(sub_lbl)
    outer.addWidget(divider)

    form.setLabelAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)
    form.setFormAlignment(Qt.AlignmentFlag.AlignTop)
    form.setHorizontalSpacing(18)
    form.setVerticalSpacing(9)
    outer.addLayout(form)

    for w in extra_widgets or []:
        outer.addWidget(w)

    outer.addStretch()

    scroll = QScrollArea()
    scroll.setObjectName("settingsScroll")
    scroll.setWidgetResizable(True)
    scroll.setFrameShape(QFrame.Shape.NoFrame)
    scroll.setWidget(page)
    return scroll


def _form_label(text: str) -> QLabel:
    lbl = QLabel(text)
    lbl.setMinimumWidth(128)
    lbl.setStyleSheet("font-size: 13px; color: #27272a;")
    return lbl


class SettingsPanel(QWidget):
    def __init__(self, settings_manager):
        super().__init__()
        self.settings_manager = settings_manager
        self._font_family = resolve_ui_font_family()
        self.setStyleSheet(_build_settings_stylesheet())
        self.init_ui()

    def init_ui(self):
        root = QHBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(0)

        sidebar = QFrame(self)
        sidebar.setObjectName("settingsSidebar")
        sidebar.setFixedWidth(176)
        side_layout = QVBoxLayout(sidebar)
        side_layout.setContentsMargins(12, 18, 12, 14)
        side_layout.setSpacing(4)

        side_title = QLabel("偏好设置", sidebar)
        side_title.setObjectName("sidebarTitle")
        side_layout.addWidget(side_title)

        self.list_widget = QListWidget(sidebar)
        self.list_widget.setObjectName("settingsNav")
        self.list_widget.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.list_widget.setCursor(Qt.CursorShape.PointingHandCursor)
        self.list_widget.setSpacing(2)
        for label in ("服务与引擎", "快捷键", "运行与划词", "窗口与外观", "通用", "OCR（预留）"):
            item = QListWidgetItem(label)
            item.setSizeHint(QSize(0, 36))
            self.list_widget.addItem(item)
        self.list_widget.currentRowChanged.connect(self.display_settings)
        side_layout.addWidget(self.list_widget, 1)

        self.stacked_widget = QStackedWidget(self)
        self.create_service_settings()
        self.create_shortcut_settings()
        self.create_runtime_settings()
        self.create_window_settings()
        self.create_general_settings()
        self.create_ocr_settings()

        root.addWidget(sidebar)
        root.addWidget(self.stacked_widget, 1)
        self.list_widget.setCurrentRow(0)

    def create_service_settings(self):
        form = QFormLayout()

        self.engine_combo = QComboBox()
        self.engine_combo.addItems([spec.config_value for spec in available_specs()])
        engine_value = self.settings_manager.get_setting("service_settings", "translation_engine", "Google")
        resolved = find_engine_spec(engine_value)
        index = self.engine_combo.findText(resolved.config_value)
        if index >= 0:
            self.engine_combo.setCurrentIndex(index)
        self.engine_combo.currentTextChanged.connect(
            lambda text: self.update_setting("service_settings", "translation_engine", text)
        )
        form.addRow(_form_label("默认翻译引擎"), self.engine_combo)

        self.proxy_edit = QLineEdit()
        self.proxy_edit.setPlaceholderText("例如 127.0.0.1:7890（留空则走系统代理）")
        self.proxy_edit.setText(self.settings_manager.get_setting("service_settings", "proxy", "") or "")
        self.proxy_edit.editingFinished.connect(
            lambda: self.update_setting("service_settings", "proxy", self.proxy_edit.text().strip())
        )
        form.addRow(_form_label("HTTP 代理"), self.proxy_edit)

        self.openai_base_edit = QLineEdit()
        self.openai_base_edit.setText(self.settings_manager.get_openai_base_url())
        self.openai_base_edit.setPlaceholderText("https://api.openai.com/v1")
        self.openai_base_edit.editingFinished.connect(
            lambda: self.update_setting("service_settings", "OPENAI_BASE_URL", self.openai_base_edit.text().strip())
        )
        form.addRow(_form_label("OpenAI Base URL"), self.openai_base_edit)

        self.openai_key_edit = QLineEdit()
        self.openai_key_edit.setPlaceholderText("sk-...")
        self.openai_key_edit.setText(self.settings_manager.get_setting("service_settings", "OPENAI_API_KEY", "") or "")
        self.openai_key_edit.editingFinished.connect(
            lambda: self.update_setting("service_settings", "OPENAI_API_KEY", self.openai_key_edit.text().strip())
        )
        form.addRow(_form_label("OpenAI API Key"), self.openai_key_edit)

        self.openai_model_edit = QLineEdit()
        self.openai_model_edit.setPlaceholderText("gpt-4o-mini")
        self.openai_model_edit.setText(self.settings_manager.get_setting("service_settings", "OPENAI_MODEL", "gpt-4o-mini") or "")
        self.openai_model_edit.editingFinished.connect(
            lambda: self.update_setting("service_settings", "OPENAI_MODEL", self.openai_model_edit.text().strip())
        )
        form.addRow(_form_label("OpenAI Model"), self.openai_model_edit)

        self.openai_preset_combo = QComboBox()
        self.openai_preset_combo.addItem("网页学术 / 公式还原 + Markdown（推荐）", "web_academic")
        self.openai_preset_combo.addItem("通用简洁翻译", "general")
        self.openai_preset_combo.addItem("自定义系统提示词", "custom")
        preset_val = self.settings_manager.get_setting("service_settings", "OPENAI_PROMPT_PRESET", "web_academic") or "web_academic"
        preset_idx = self.openai_preset_combo.findData(preset_val)
        self.openai_preset_combo.setCurrentIndex(preset_idx if preset_idx >= 0 else 0)
        form.addRow(_form_label("OpenAI 提示词预设"), self.openai_preset_combo)

        self.openai_custom_prompt_edit = QPlainTextEdit()
        self.openai_custom_prompt_edit.setFixedHeight(78)
        self.openai_custom_prompt_edit.setPlaceholderText("仅在“自定义系统提示词”模式生效；留空则回退到网页学术 / 公式还原预设。")
        self.openai_custom_prompt_edit.setPlainText(
            self.settings_manager.get_setting("service_settings", "OPENAI_CUSTOM_PROMPT", "") or ""
        )
        self.openai_custom_prompt_edit.setEnabled(self.openai_preset_combo.currentData() == "custom")
        self.openai_custom_prompt_edit.textChanged.connect(
            lambda: self.update_setting(
                "service_settings",
                "OPENAI_CUSTOM_PROMPT",
                self.openai_custom_prompt_edit.toPlainText().strip(),
            )
        )

        def _on_preset_changed(_idx: int) -> None:
            preset_id = self.openai_preset_combo.currentData() or "web_academic"
            self.update_setting("service_settings", "OPENAI_PROMPT_PRESET", preset_id)
            self.openai_custom_prompt_edit.setEnabled(preset_id == "custom")

        self.openai_preset_combo.currentIndexChanged.connect(_on_preset_changed)
        form.addRow(_form_label("自定义系统提示词"), self.openai_custom_prompt_edit)

        self.baidu_app_id_edit = QLineEdit()
        self.baidu_app_id_edit.setText(self.settings_manager.get_setting("service_settings", "BAIDU_APP_ID", "") or "")
        self.baidu_app_id_edit.editingFinished.connect(
            lambda: self.update_setting("service_settings", "BAIDU_APP_ID", self.baidu_app_id_edit.text().strip())
        )
        form.addRow(_form_label("百度 App ID"), self.baidu_app_id_edit)

        self.baidu_key_edit = QLineEdit()
        self.baidu_key_edit.setText(self.settings_manager.get_setting("service_settings", "BAIDU_KEY", "") or "")
        self.baidu_key_edit.editingFinished.connect(
            lambda: self.update_setting("service_settings", "BAIDU_KEY", self.baidu_key_edit.text().strip())
        )
        form.addRow(_form_label("百度密钥"), self.baidu_key_edit)

        hint = QLabel("OpenAI Base URL 请填写完整 API 前缀（应用只追加 /chat/completions，不自动补 /v1）；查词面板的 AI 深化与兜底也共用此配置。")
        hint.setObjectName("fieldHint")
        hint.setWordWrap(True)

        self.stacked_widget.addWidget(
            _wrap_scroll_page("服务与引擎", "配置翻译服务、网络代理及 OpenAI 兼容模型参数。", form, [hint])
        )

    def create_shortcut_settings(self):
        form = QFormLayout()

        self.dict_hotkey_shortcut = QLineEdit()
        self.dict_hotkey_shortcut.setText(self.settings_manager.get_setting("shortcut_settings", "dict_hotkey", "Alt+D") or "Alt+D")
        self.dict_hotkey_shortcut.setPlaceholderText("Alt+D")
        self.dict_hotkey_shortcut.editingFinished.connect(
            lambda: self.update_setting("shortcut_settings", "dict_hotkey", self.dict_hotkey_shortcut.text().strip())
        )
        form.addRow(_form_label("查词面板热键"), self.dict_hotkey_shortcut)

        self.hotkey_shortcut = QLineEdit()
        self.hotkey_shortcut.setText(self.settings_manager.get_setting("shortcut_settings", "hotkey", "Alt+Q") or "Alt+Q")
        self.hotkey_shortcut.setPlaceholderText("Alt+Q")
        self.hotkey_shortcut.editingFinished.connect(
            lambda: self.update_setting("shortcut_settings", "hotkey", self.hotkey_shortcut.text().strip())
        )
        form.addRow(_form_label("划词翻译热键"), self.hotkey_shortcut)

        self.save_shortcut = QLineEdit()
        self.save_shortcut.setText(self.settings_manager.get_setting("shortcut_settings", "save", "Ctrl+S") or "Ctrl+S")
        self.save_shortcut.editingFinished.connect(
            lambda: self.update_setting("shortcut_settings", "save", self.save_shortcut.text().strip())
        )
        form.addRow(_form_label("保存快捷键"), self.save_shortcut)

        self.open_shortcut = QLineEdit()
        self.open_shortcut.setText(self.settings_manager.get_setting("shortcut_settings", "open", "Ctrl+O") or "Ctrl+O")
        self.open_shortcut.editingFinished.connect(
            lambda: self.update_setting("shortcut_settings", "open", self.open_shortcut.text().strip())
        )
        form.addRow(_form_label("打开快捷键"), self.open_shortcut)

        hint = QLabel("全局热键支持 Alt+D、Ctrl+Shift+D 等组合键，点击“保存并应用”后立即生效。")
        hint.setObjectName("fieldHint")
        hint.setWordWrap(True)

        self.stacked_widget.addWidget(
            _wrap_scroll_page("快捷键", "自定义全局呼出查词浮窗与划词翻译热键。", form, [hint])
        )

    def create_runtime_settings(self):
        form = QFormLayout()

        def _make_check(key: str, text: str, default: bool = False) -> QCheckBox:
            cb = QCheckBox(text)
            cb.setChecked(bool(self.settings_manager.get_setting("runtime_settings", key, default)))
            cb.checkStateChanged.connect(lambda: self.update_setting("runtime_settings", key, cb.isChecked()))
            return cb

        self.use_select_text_check = _make_check("use_select_text", "启用划词自动捕获", True)
        self.use_mouse_listen_check = _make_check("use_mouse_listen", "启用鼠标拖拽监听", True)
        self.use_button_check = _make_check("use_button", "划词后弹出悬浮翻译按钮", True)
        self.use_hotkey_check = _make_check("use_hotkey", "支持全局热键触发划词翻译", True)
        self.auto_hide_check = _make_check("auto_hide", "点击主窗口外自动最小化", False)
        self.cancel_mouse_backstage_check = _make_check("cancel_mouse_backstage", "主窗口隐藏时暂停划词监听", False)
        self.markdown_render_check = _make_check("markdown_render", "启用译文 Markdown 与公式排版渲染（复制仍保留原文）", True)

        form.addRow(_form_label("划词捕获"), self.use_select_text_check)
        form.addRow(_form_label("鼠标监听"), self.use_mouse_listen_check)
        form.addRow(_form_label("悬浮按钮"), self.use_button_check)
        form.addRow(_form_label("热键触发"), self.use_hotkey_check)
        form.addRow(_form_label("自动最小化"), self.auto_hide_check)
        form.addRow(_form_label("后台禁用划词"), self.cancel_mouse_backstage_check)
        form.addRow(_form_label("Markdown 渲染"), self.markdown_render_check)

        self.stacked_widget.addWidget(
            _wrap_scroll_page("运行与划词", "控制鼠标选区、悬浮按钮与主窗口后台行为。", form)
        )

    def create_window_settings(self):
        form = QFormLayout()

        self.width_spin = QSpinBox()
        self.width_spin.setRange(300, 1920)
        self.width_spin.setSuffix(" px")
        width_val = self.settings_manager.get_setting("window_settings", "width", WindowSettings.WIDTH)
        self.width_spin.setValue(int(width_val if width_val is not None else WindowSettings.WIDTH))
        self.width_spin.valueChanged.connect(lambda val: self.update_setting("window_settings", "width", val))
        form.addRow(_form_label("主窗口宽度"), self.width_spin)

        self.height_spin = QSpinBox()
        self.height_spin.setRange(240, 1080)
        self.height_spin.setSuffix(" px")
        height_val = self.settings_manager.get_setting("window_settings", "height", WindowSettings.HEIGHT)
        self.height_spin.setValue(int(height_val if height_val is not None else WindowSettings.HEIGHT))
        self.height_spin.valueChanged.connect(lambda val: self.update_setting("window_settings", "height", val))
        form.addRow(_form_label("主窗口高度"), self.height_spin)

        self.always_on_top_check = QCheckBox("主翻译窗口始终置顶")
        self.always_on_top_check.setChecked(bool(self.settings_manager.get_setting("window_settings", "always_on_top", WindowSettings.ALWAYS_ON_TOP)))
        self.always_on_top_check.checkStateChanged.connect(
            lambda: self.update_setting("window_settings", "always_on_top", self.always_on_top_check.isChecked())
        )
        form.addRow(_form_label("窗口置顶"), self.always_on_top_check)

        self.hide_input_check = QCheckBox("默认隐藏左侧原文输入框")
        self.hide_input_check.setChecked(bool(self.settings_manager.get_setting("window_settings", "hide_input", WindowSettings.HIDE_INPUT)))
        self.hide_input_check.checkStateChanged.connect(
            lambda: self.update_setting("window_settings", "hide_input", self.hide_input_check.isChecked())
        )
        form.addRow(_form_label("隐藏输入"), self.hide_input_check)

        self.hide_output_check = QCheckBox("保留隐藏输出选项")
        self.hide_output_check.setChecked(bool(self.settings_manager.get_setting("window_settings", "hide_output", WindowSettings.HIDE_OUTPUT)))
        self.hide_output_check.checkStateChanged.connect(
            lambda: self.update_setting("window_settings", "hide_output", self.hide_output_check.isChecked())
        )
        form.addRow(_form_label("隐藏输出"), self.hide_output_check)

        self.simple_mode_check = QCheckBox("启用极简模式（隐藏顶部与底部控制栏）")
        self.simple_mode_check.setChecked(bool(self.settings_manager.get_setting("window_settings", "simple_mode", WindowSettings.SIMPLE_MODE)))
        self.simple_mode_check.checkStateChanged.connect(
            lambda: self.update_setting("window_settings", "simple_mode", self.simple_mode_check.isChecked())
        )
        form.addRow(_form_label("极简模式"), self.simple_mode_check)

        self.stacked_widget.addWidget(
            _wrap_scroll_page("窗口与外观", "调整主翻译窗口尺寸、置顶与显示模式。", form)
        )

    def create_general_settings(self):
        form = QFormLayout()

        self.language_combo = QComboBox()
        self.language_combo.addItems(["中文", "English", "Español"])
        lang_val = self.settings_manager.get_setting("general_settings", "language", "中文")
        idx = self.language_combo.findText(lang_val or "中文")
        if idx >= 0:
            self.language_combo.setCurrentIndex(idx)
        self.language_combo.currentTextChanged.connect(
            lambda text: self.update_setting("general_settings", "language", text)
        )
        form.addRow(_form_label("界面语言"), self.language_combo)

        self.theme_combo = QComboBox()
        self.theme_combo.addItems(["Light", "Dark"])
        theme_val = self.settings_manager.get_setting("general_settings", "theme", "Light")
        idx = self.theme_combo.findText(theme_val or "Light")
        if idx >= 0:
            self.theme_combo.setCurrentIndex(idx)
        self.theme_combo.currentTextChanged.connect(
            lambda text: self.update_setting("general_settings", "theme", text)
        )
        form.addRow(_form_label("主题风格"), self.theme_combo)

        self.font_spin = QSpinBox()
        self.font_spin.setRange(10, 28)
        self.font_spin.setSuffix(" pt")
        font_val = self.settings_manager.get_setting("general_settings", "font_size", 12)
        self.font_spin.setValue(int(font_val if font_val is not None else 12))
        self.font_spin.valueChanged.connect(lambda val: self.update_setting("general_settings", "font_size", val))
        form.addRow(_form_label("翻译正文字号"), self.font_spin)

        font_info = QLabel(f"当前界面字体：{self._font_family}（按当前系统自动匹配原生清晰字体）。")
        font_info.setObjectName("fieldHint")
        font_info.setWordWrap(True)

        self.stacked_widget.addWidget(
            _wrap_scroll_page("通用", "界面字体与通用偏好设置。", form, [font_info])
        )

    def create_ocr_settings(self):
        form = QFormLayout()
        self.ocr_backend_combo = QComboBox()
        self.ocr_enhancement_combo = QComboBox()
        for combo, title, key, remote, default in (
            (self.ocr_backend_combo, "本地 OCR", "backend", False, "tesseract"),
            (self.ocr_enhancement_combo, "手动 API 增强", "enhancement_backend", True, ""),
        ):
            combo.setAccessibleName(title)
            if remote:
                combo.addItem("不使用", "")
            for backend, info in BACKENDS.items():
                if info.remote == remote:
                    combo.addItem(info.name + ("（预留）" if not info.implemented else ""), backend)
            current = self.settings_manager.get_setting("ocr_settings", key, default)
            index = combo.findData(current)
            if index < 0:
                combo.addItem(f"未知后端（{current}）", current)
                index = combo.count() - 1
            combo.setCurrentIndex(index)
            combo.currentIndexChanged.connect(
                lambda _, combo=combo, key=key: self.update_setting("ocr_settings", key, combo.currentData())
            )
            form.addRow(_form_label(title), combo)

        self.ocr_status = QLabel()
        self.ocr_status.setObjectName("fieldHint")
        self.ocr_status.setWordWrap(True)

        note = QLabel("选择只保存配置，不会安装模型或发出请求。API 增强仅预留手动入口，不自动上传或回退；其余后端尚未接入。")
        note.setWordWrap(True)
        note.setStyleSheet("font-size: 12px; color: #71717a;")

        self.ocr_backend_combo.currentIndexChanged.connect(self.update_ocr_status)
        self.ocr_enhancement_combo.currentIndexChanged.connect(self.update_ocr_status)
        self.update_ocr_status()

        self.stacked_widget.addWidget(
            _wrap_scroll_page("OCR 设置（预留）", "当前截图翻译仅保留基础可用，多后端入口预留备用。", form, [self.ocr_status, note])
        )

    def update_ocr_status(self):
        descriptions = []
        for combo in (self.ocr_backend_combo, self.ocr_enhancement_combo):
            backend = combo.currentData()
            if backend:
                info = BACKENDS.get(backend)
                descriptions.append(f"{info.name}：{info.description}" if info else f"未知 OCR 后端：{backend}")
        self.ocr_status.setText("\n".join(descriptions) or "当前未启用额外 OCR 后端。")

    def display_settings(self, index):
        self.stacked_widget.setCurrentIndex(index)

    def update_setting(self, category, key, value):
        self.settings_manager.set_setting(category, key, value)


class SettingsWindow(QMainWindow):
    closed = Signal()
    settings_applied = Signal()

    def __init__(self, settings_manager):
        super().__init__()
        self.settings_manager = settings_manager
        self._snapshot = copy.deepcopy(settings_manager.settings)
        self._applied = False
        self.setWindowTitle("设置 · Not Powerful Translator")
        icon = QIcon()
        icon.addFile(":/candy.ico", QSize(), QIcon.Normal, QIcon.On)
        self.setWindowIcon(icon)
        self.resize(780, 620)
        self.setMinimumSize(680, 500)

        self.settings_panel = SettingsPanel(settings_manager)

        footer = QFrame(self)
        footer.setObjectName("settingsFooter")
        footer_layout = QHBoxLayout(footer)
        footer_layout.setContentsMargins(20, 12, 20, 12)
        footer_layout.setSpacing(10)
        footer_layout.addStretch()

        self.cancel_button = QPushButton("取消", footer)
        self.cancel_button.setCursor(Qt.CursorShape.PointingHandCursor)
        self.cancel_button.clicked.connect(self.close)
        footer_layout.addWidget(self.cancel_button)

        self.apply_button = QPushButton("保存并应用", footer)
        self.apply_button.setProperty("primary", True)
        self.apply_button.setCursor(Qt.CursorShape.PointingHandCursor)
        self.apply_button.clicked.connect(self.applySettings)
        footer_layout.addWidget(self.apply_button)

        central = QWidget(self)
        main_layout = QVBoxLayout(central)
        main_layout.setContentsMargins(0, 0, 0, 0)
        main_layout.setSpacing(0)
        main_layout.addWidget(self.settings_panel, 1)
        main_layout.addWidget(footer)
        self.setCentralWidget(central)
        apply_windows_titlebar_style(self)

    def closeEvent(self, event):
        if not self._applied:
            self.settings_manager.settings = copy.deepcopy(self._snapshot)
        self.closed.emit()
        super().closeEvent(event)

    def applySettings(self):
        try:
            self.settings_panel.settings_manager.save_settings()
        except OSError as error:
            QMessageBox.warning(self, "保存失败", str(error))
            return
        self._applied = True
        self.settings_applied.emit()
        self.close()


if __name__ == "__main__":
    app = QApplication(sys.argv)
    apply_app_theme(app)
    win = SettingsWindow(SettingsManager())
    win.show()
    sys.exit(app.exec())
