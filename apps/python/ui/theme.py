"""应用统一字体（按操作系统选用原生清晰字体）与克制现代浅色 Qt 主题。"""

from __future__ import annotations

import ctypes
from pathlib import Path
import sys

from PySide6.QtCore import QEvent, QObject, Qt
from PySide6.QtGui import QFont, QFontDatabase, QGuiApplication
from PySide6.QtWidgets import QMenu

try:
    from assets import resources_rc  # noqa: F401  # registers Qt :/ icons (check/chevron SVGs)
except ImportError:
    pass

PLATFORM_FONT_CANDIDATES: dict[str, tuple[str, ...]] = {
    "win32": ("Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI"),
    "darwin": ("PingFang SC", "Hiragino Sans GB", "Helvetica Neue"),
    "linux": (
        "Noto Sans CJK SC",
        "Source Han Sans SC",
        "Source Han Sans CN",
        "思源黑体",
        "Noto Sans SC",
        "WenQuanYi Micro Hei",
    ),
}


_PER_CLASS_FONT_OVERRIDES = (
    "QAbstractItemView",
    "QMenu",
    "QMenuBar",
    "QMessageBox",
    "QStatusBar",
)


def _platform_candidates(platform: str | None = None) -> tuple[str, ...]:
    plat = platform or sys.platform
    if plat == "win32":
        return PLATFORM_FONT_CANDIDATES["win32"]
    if plat == "darwin":
        return PLATFORM_FONT_CANDIDATES["darwin"]
    return PLATFORM_FONT_CANDIDATES["linux"]


def resolve_ui_font_family(
    available_families: list[str] | None = None,
    platform: str | None = None,
) -> str:
    """按平台优先选用本机清晰原生字体（Win 微软雅黑 / macOS 苹方 / Linux 思源黑体）。"""
    candidates = _platform_candidates(platform)
    families = available_families if available_families is not None else list(QFontDatabase.families())
    if not families:
        return candidates[0]
    by_lower = {name.lower(): name for name in families}
    for candidate in candidates:
        hit = by_lower.get(candidate.lower())
        if hit:
            return hit
    return candidates[0]


def build_css_font_stack(primary: str | None = None, platform: str | None = None) -> str:
    """生成用于 QTextBrowser HTML 的按平台字体回退链。"""
    ordered: list[str] = []
    if primary:
        ordered.append(primary)
    for item in (*_platform_candidates(platform), "sans-serif"):
        if item not in ordered:
            ordered.append(item)
    return ", ".join(f'"{name}"' if " " in name else name for name in ordered)


_BUNDLED_FONT_FILES = (
    "KaTeX_Main-Regular.ttf",
    "KaTeX_Main-Italic.ttf",
    "KaTeX_Main-Bold.ttf",
    "KaTeX_Main-BoldItalic.ttf",
    "KaTeX_Math-Italic.ttf",
    "KaTeX_Math-BoldItalic.ttf",
    "KaTeX_AMS-Regular.ttf",
)
_BUNDLED_FONTS_LOADED = False
_BUNDLED_FONT_FAMILIES: list[str] = []


def load_bundled_fonts() -> list[str]:
    """加载随应用内置的 KaTeX 数学字体（幂等），确保跨平台一致的公式排版。"""
    global _BUNDLED_FONTS_LOADED
    if _BUNDLED_FONTS_LOADED:
        return list(_BUNDLED_FONT_FAMILIES)
    _BUNDLED_FONTS_LOADED = True
    fonts_dir = Path(__file__).resolve().parents[1] / "assets" / "fonts"
    for filename in _BUNDLED_FONT_FILES:
        path = fonts_dir / filename
        if not path.is_file():
            continue
        font_id = QFontDatabase.addApplicationFont(str(path))
        if font_id < 0:
            continue
        for fam in QFontDatabase.applicationFontFamilies(font_id):
            if fam not in _BUNDLED_FONT_FAMILIES:
                _BUNDLED_FONT_FAMILIES.append(fam)
    return list(_BUNDLED_FONT_FAMILIES)


def configure_high_dpi() -> None:
    """在创建 QApplication 前配置精确分数倍 DPI 透传，避免 Windows 125%/150% 缩放发糊。"""
    QGuiApplication.setHighDpiScaleFactorRoundingPolicy(
        Qt.HighDpiScaleFactorRoundingPolicy.PassThrough
    )


def make_ui_font(point_size: float = 10.5, *, weight: QFont.Weight = QFont.Weight.Normal) -> QFont:
    font = QFont(resolve_ui_font_family())
    font.setPointSizeF(point_size)
    font.setWeight(weight)
    # Windows Qt6 默认 GDI FullHinting 在 125%/150% 缩放下易造成中文横画断笔；
    # PreferNoHinting 走原生 DirectWrite 平滑抗锯齿，观感与 Windows 11 设置一致。
    font.setHintingPreference(QFont.HintingPreference.PreferNoHinting)
    font.setStyleStrategy(QFont.StyleStrategy.PreferAntialias)
    return font


def _hex_to_colorref(hex_color: str) -> int:
    value = hex_color.lstrip("#")
    r = int(value[0:2], 16)
    g = int(value[2:4], 16)
    b = int(value[4:6], 16)
    return r | (g << 8) | (b << 16)


def apply_windows_titlebar_style(
    widget,
    caption_hex: str = "#ffffff",
    border_hex: str = "#e4e4e7",
) -> None:
    """在 Windows 11 上将原生标题栏与边框融入浅色现代顶栏，消除传统灰条割裂感。"""
    if sys.platform != "win32":
        return
    try:
        hwnd = ctypes.c_void_p(int(widget.winId()))
        dwmapi = ctypes.windll.dwmapi
        dwmapi.DwmSetWindowAttribute.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_uint]
        dark = ctypes.c_int(0)
        dwmapi.DwmSetWindowAttribute(hwnd, 20, ctypes.byref(dark), ctypes.sizeof(dark))
        caption = ctypes.c_uint(_hex_to_colorref(caption_hex))
        dwmapi.DwmSetWindowAttribute(hwnd, 35, ctypes.byref(caption), ctypes.sizeof(caption))
        border = ctypes.c_uint(_hex_to_colorref(border_hex))
        dwmapi.DwmSetWindowAttribute(hwnd, 34, ctypes.byref(border), ctypes.sizeof(border))
    except Exception:
        pass


def apply_windows_rounded_corners(widget) -> None:
    """在 Windows 11 上为无边框/弹出不透明窗口启用原生 DWM 圆角与投影，不破坏 ClearType 渲染。"""
    if sys.platform != "win32":
        return
    try:
        hwnd = ctypes.c_void_p(int(widget.winId()))
        # DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2
        pref = ctypes.c_int(2)
        dwmapi = ctypes.windll.dwmapi
        dwmapi.DwmSetWindowAttribute.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_void_p, ctypes.c_uint]
        dwmapi.DwmSetWindowAttribute(hwnd, 33, ctypes.byref(pref), ctypes.sizeof(pref))
    except Exception:
        pass


class _PopupPolishFilter(QObject):
    """在 Windows 11 上自动为 QMenu / 下拉弹出层启用原生 DWM 圆角，消除直角外露毛边。"""

    def eventFilter(self, obj, event):
        if event.type() == QEvent.Type.Show:
            if isinstance(obj, QMenu) or (
                hasattr(obj, "windowFlags")
                and (obj.windowFlags() & Qt.WindowType.WindowType_Mask) == Qt.WindowType.Popup
            ):
                apply_windows_rounded_corners(obj)
        return False


def build_app_stylesheet() -> str:
    # 字体族与 Hinting 通过 app.setFont() 继承，不在 QWidget 全局规则中硬编码，避免覆盖 setFont()
    return """
QWidget {
    color: #18181b;
}
QMainWindow, QDialog {
    background-color: #ffffff;
}
QMenuBar {
    background-color: #fafafa;
    border-bottom: 1px solid #eceef2;
    padding: 4px 8px;
    spacing: 2px;
    font-size: 13px;
    color: #27272a;
}
QMenuBar::item {
    background: transparent;
    padding: 5px 10px;
    border-radius: 6px;
}
QMenuBar::item:selected {
    background-color: #eceef2;
    color: #18181b;
}
QMenuBar::item:pressed {
    background-color: #eff6ff;
    color: #1d4ed8;
}
QMenu {
    background-color: #ffffff;
    border: 1px solid #d4d4d8;
    border-radius: 0px;
    padding: 5px;
    font-size: 13px;
    color: #18181b;
}
QMenu::item {
    padding: 6px 26px 6px 12px;
    margin: 1px 0;
    border-radius: 6px;
    background: transparent;
}
QMenu::item:selected {
    background-color: #eff6ff;
    color: #1d4ed8;
}
QMenu::item:disabled {
    color: #a1a1aa;
}
QMenu::separator {
    height: 1px;
    background: #eceef2;
    margin: 4px 8px;
}
QMenu::indicator {
    width: 15px;
    height: 15px;
    margin-left: 4px;
    border-radius: 4px;
    border: 1px solid #cbd5e1;
    background-color: #ffffff;
}
QMenu::indicator:checked {
    background-color: #2563eb;
    border-color: #2563eb;
    image: url(:/check.svg);
}
QWidget#appCanvas {
    background-color: #f6f7f9;
}
QFrame#appHeader {
    background-color: #ffffff;
    border-bottom: 1px solid #eceef2;
}
QFrame#modeSegment {
    background-color: #f4f4f5;
    border-radius: 9px;
}
QPushButton#modeSegmentBtn {
    background-color: transparent;
    color: #52525b;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 4px 12px;
    font-size: 13px;
}
QPushButton#modeSegmentBtn:hover {
    color: #18181b;
    background-color: #eceef2;
}
QPushButton#modeSegmentBtn:checked {
    background-color: #ffffff;
    color: #18181b;
    border: 1px solid #e4e4e7;
}
QComboBox#engineSelect {
    background-color: #f4f4f5;
    border: 1px solid #e4e4e7;
    border-radius: 8px;
    padding: 4px 26px 4px 11px;
    color: #18181b;
    font-size: 13px;
    min-height: 22px;
}
QComboBox#engineSelect:hover {
    background-color: #eceef2;
    border-color: #d4d4d8;
}
QComboBox#engineSelect:focus {
    background-color: #ffffff;
    border: 1px solid #2563eb;
}
QPushButton#chipToggle {
    background-color: #f4f4f5;
    color: #71717a;
    border: 1px solid #e4e4e7;
    border-radius: 8px;
    padding: 4px 11px;
    font-size: 13px;
}
QPushButton#chipToggle:hover {
    background-color: #eceef2;
    color: #18181b;
}
QPushButton#chipToggle:checked {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #bfdbfe;
}
QPushButton#chipToggle:checked:hover {
    background-color: #dbeafe;
}
QPushButton#dictTrigger {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #dbeafe;
    border-radius: 8px;
    padding: 4px 11px;
    font-size: 13px;
}
QPushButton#dictTrigger:hover {
    background-color: #dbeafe;
    border-color: #bfdbfe;
}
QPushButton#dictTrigger:pressed {
    background-color: #bfdbfe;
}
QPushButton#headerIconBtn {
    background-color: transparent;
    border: 1px solid transparent;
    border-radius: 8px;
    padding: 0px;
}
QPushButton#headerIconBtn:hover {
    background-color: #f4f4f5;
    border-color: #e4e4e7;
}
QPushButton#headerIconBtn:pressed {
    background-color: #e4e4e7;
}
QPushButton#headerIconBtn:checked {
    background-color: #eff6ff;
    border: 1px solid #bfdbfe;
}
QFrame#headerDivider {
    background-color: #e4e4e7;
    border: none;
}
QFrame#translateCard {
    background-color: #ffffff;
    border: 1px solid #e4e4e7;
    border-radius: 14px;
}
QWidget#sourcePane {
    background-color: transparent;
}
QWidget#targetPane {
    background-color: #fbfbfc;
    border-top-right-radius: 13px;
    border-bottom-right-radius: 13px;
}
QWidget#targetPane[fullWidth="true"] {
    border-top-left-radius: 13px;
    border-bottom-left-radius: 13px;
}
QFrame#paneDivider {
    background-color: #eceef2;
    border: none;
}
QFrame#paneHeaderDivider {
    background-color: #f1f1f4;
    border: none;
}
QLabel#paneLangLabel {
    color: #71717a;
    font-size: 12px;
}
QLabel#engineBadge {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #dbeafe;
    border-radius: 5px;
    padding: 1px 7px;
    font-size: 12px;
}
QPushButton#ghostMiniBtn {
    background-color: transparent;
    color: #52525b;
    border: 1px solid transparent;
    border-radius: 6px;
    padding: 3px 8px;
    font-size: 12px;
}
QPushButton#ghostMiniBtn:hover {
    background-color: #eceef2;
    color: #18181b;
}
QPushButton#ghostMiniBtn:pressed {
    background-color: #e4e4e7;
}
QPushButton#ghostMiniBtn:checked {
    background-color: #eff6ff;
    color: #1d4ed8;
    border: 1px solid #bfdbfe;
}
QPushButton#ghostMiniBtn[copied="true"] {
    background-color: #ecfdf5;
    color: #15803d;
    border: 1px solid #bbf7d0;
}
QPushButton#translateActionBtn {
    background-color: #2563eb;
    color: #ffffff;
    border: 1px solid #2563eb;
    border-radius: 6px;
    padding: 3px 11px;
    font-size: 12px;
}
QPushButton#translateActionBtn:hover {
    background-color: #1d4ed8;
    border-color: #1d4ed8;
}
QPushButton#translateActionBtn:pressed {
    background-color: #1e40af;
}
QLabel#paneMetaHint {
    color: #a1a1aa;
    font-size: 12px;
}
QLabel#statusLabel {
    color: #71717a;
    font-size: 12px;
}
QLabel#statusLabel[state="busy"] {
    color: #2563eb;
}
QLabel#statusLabel[state="ok"] {
    color: #15803d;
}
QLabel#statusLabel[state="error"] {
    color: #dc2626;
}
QPlainTextEdit {
    background-color: #f7f7f9;
    border: 1px solid #e4e4e7;
    border-radius: 10px;
    padding: 10px 12px;
    color: #18181b;
    selection-background-color: #dbeafe;
    selection-color: #18181b;
}
QPlainTextEdit:focus {
    background-color: #ffffff;
    border: 1px solid #2563eb;
}
QTextBrowser {
    background-color: #ffffff;
    border: 1px solid #e4e4e7;
    border-radius: 10px;
    padding: 10px 12px;
    color: #18181b;
    selection-background-color: #dbeafe;
    selection-color: #18181b;
}
QPlainTextEdit#cardInput, QPlainTextEdit#cardInput:focus {
    background-color: transparent;
    border: none;
    border-radius: 0px;
    padding: 12px 16px;
}
QTextBrowser#cardOutput {
    background-color: transparent;
    border: none;
    border-radius: 0px;
    padding: 12px 16px;
}
QLineEdit, QComboBox, QSpinBox {
    background-color: #f7f7f9;
    border: 1px solid #e4e4e7;
    border-radius: 8px;
    padding: 6px 10px;
    color: #18181b;
    font-size: 13px;
    min-height: 20px;
}
QComboBox {
    padding: 5px 28px 5px 11px;
}
QSpinBox {
    padding: 5px 26px 5px 10px;
}
QLineEdit:hover, QComboBox:hover, QSpinBox:hover {
    border-color: #cbd5e1;
    background-color: #f4f4f6;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus {
    background-color: #ffffff;
    border: 1px solid #2563eb;
}
QComboBox::drop-down {
    border: none;
    width: 26px;
    subcontrol-origin: padding;
    subcontrol-position: top right;
}
QComboBox::down-arrow {
    image: url(:/chevron-down.svg);
    width: 12px;
    height: 12px;
}
QComboBox QAbstractItemView {
    background-color: #ffffff;
    border: 1px solid #d4d4d8;
    border-radius: 0px;
    padding: 4px;
    outline: none;
    selection-background-color: #eff6ff;
    selection-color: #1d4ed8;
}
QComboBox QAbstractItemView::item {
    min-height: 28px;
    padding: 4px 10px;
    border-radius: 5px;
}
QSpinBox::up-button, QSpinBox::down-button {
    subcontrol-origin: border;
    width: 22px;
    border: none;
    background: transparent;
}
QSpinBox::up-button {
    subcontrol-position: top right;
    border-top-right-radius: 7px;
}
QSpinBox::down-button {
    subcontrol-position: bottom right;
    border-bottom-right-radius: 7px;
}
QSpinBox::up-button:hover, QSpinBox::down-button:hover {
    background-color: #e4e4e7;
}
QSpinBox::up-arrow {
    image: url(:/chevron-up.svg);
    width: 10px;
    height: 10px;
}
QSpinBox::down-arrow {
    image: url(:/chevron-down.svg);
    width: 10px;
    height: 10px;
}
QCheckBox {
    spacing: 7px;
    font-size: 13px;
    color: #27272a;
}
QCheckBox::indicator {
    width: 16px;
    height: 16px;
    border-radius: 4px;
    border: 1px solid #cbd5e1;
    background-color: #ffffff;
}
QCheckBox::indicator:hover {
    border-color: #2563eb;
}
QCheckBox::indicator:checked {
    background-color: #2563eb;
    border-color: #2563eb;
    image: url(:/check.svg);
}
QPushButton {
    background-color: #f4f4f5;
    color: #18181b;
    border: 1px solid #e4e4e7;
    border-radius: 8px;
    padding: 6px 14px;
    font-size: 13px;
}
QPushButton:hover {
    background-color: #e4e4e7;
    border-color: #d4d4d8;
}
QPushButton:pressed {
    background-color: #d4d4d8;
}
QPushButton[primary="true"] {
    background-color: #2563eb;
    color: #ffffff;
    border: 1px solid #2563eb;
    font-weight: 700;
}
QPushButton[primary="true"]:hover {
    background-color: #1d4ed8;
    border-color: #1d4ed8;
}
QPushButton[primary="true"]:pressed {
    background-color: #1e40af;
}
QPushButton[primary="true"]:disabled {
    background-color: #93c5fd;
    border-color: #93c5fd;
}
QScrollBar:vertical {
    background: transparent;
    width: 7px;
    margin: 4px 1px;
}
QScrollBar::handle:vertical {
    background: #d4d4d8;
    border-radius: 3px;
    min-height: 28px;
}
QScrollBar::handle:vertical:hover {
    background: #a1a1aa;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
    background: none;
    height: 0px;
}
QScrollBar:horizontal {
    background: transparent;
    height: 7px;
    margin: 1px 4px;
}
QScrollBar::handle:horizontal {
    background: #d4d4d8;
    border-radius: 3px;
    min-width: 28px;
}
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal,
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {
    background: none;
    width: 0px;
}
"""


def apply_app_theme(app) -> str:
    """为整个 QApplication 按平台应用原生清晰字体（DirectWrite/无断笔）与现代浅色主题。"""
    load_bundled_fonts()
    family = resolve_ui_font_family()
    font = make_ui_font(10.5)
    # 必须先 setStyleSheet 再按类名 setFont：Windows Qt6 的 setStyleSheet 会重刷系统类字体表，
    # 若顺序颠倒，QMenuBar / QMenu / QAbstractItemView 会被重置回 PreferDefaultHinting（旧 GDI）。
    app.setStyleSheet(build_app_stylesheet())
    app.setFont(font)
    for class_name in _PER_CLASS_FONT_OVERRIDES:
        app.setFont(font, class_name)
    if sys.platform == "win32" and getattr(app, "_npt_popup_filter", None) is None:
        flt = _PopupPolishFilter(app)
        app.installEventFilter(flt)
        app._npt_popup_filter = flt
    return family


__all__ = [
    "PLATFORM_FONT_CANDIDATES",
    "apply_app_theme",
    "apply_windows_rounded_corners",
    "apply_windows_titlebar_style",
    "build_app_stylesheet",
    "build_css_font_stack",
    "configure_high_dpi",
    "load_bundled_fonts",
    "make_ui_font",
    "resolve_ui_font_family",
]
