r"""
Author: brilliantrough pzyinnju@163.com
Date: 2023-06-29 03:20:09
LastEditors: brilliantrough pzyinnju@163.com
LastEditTime: 2023-06-29 04:12:17
FilePath: \googletranslate\translate_ui\mouse_listen.py
Description: 跨平台划词与全局热键监听（遵守 D-001：禁止普通单击触发复制、禁止持键 sleep 与纯文本覆盖剪贴板）。

Copyright (c) 2023 by {brilliantrough pzyinnju@163.com}, All Rights Reserved.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import threading
import time

from pynput import mouse
from pynput.keyboard import GlobalHotKeys
from PySide6.QtCore import QThread, Signal
from PySide6.QtGui import QCursor

from app.runtime_state import (
    GlobalConditionVariables,
    MutableSharedSettings,
    RuntimeSettings,
    get_MOUSE_LISTEN_KEEP_GOING,
    set_MOUSE_LISTEN_KEEP_GOING,
)
from core.dict_engine import parse_hotkey_to_pynput
from desktop.win_selection import (
    capture_windows_selection,
    has_blocking_modifier_held,
    has_window_moved,
    query_cursor_handle,
    snapshot_window_rect_at,
)

DRAG_THRESHOLD_PX = 8
DOUBLE_CLICK_WINDOW_SEC = 0.5
DOUBLE_CLICK_MAX_DELTA_PX = 6


def _read_linux_primary_selection() -> str:
    """被动读取 Linux PRIMARY 主选区（Wayland 优先 wl-paste，X11 使用 xsel），不模拟任何按键。"""
    is_wayland = bool(os.environ.get("WAYLAND_DISPLAY"))
    cmds: list[list[str]] = []
    if is_wayland and shutil.which("wl-paste"):
        cmds.append(["wl-paste", "--primary", "--no-newline", "--type", "text/plain;charset=utf-8"])
        cmds.append(["wl-paste", "--primary", "--no-newline", "--type", "text/plain"])
    if shutil.which("xsel"):
        cmds.append(["xsel", "-o", "-p"])
    for cmd in cmds:
        try:
            proc = subprocess.run(cmd, capture_output=True, text=True, timeout=0.35, check=False)
            if proc.returncode == 0 and proc.stdout:
                return proc.stdout.strip()
        except Exception:
            continue
    return ""


class MouseListener(QThread):
    selectText = Signal(str)
    popButton = Signal()
    triggerHotkey = Signal()
    triggerDictHotkey = Signal()
    clickOutsideButton = Signal(int, int)
    clickAutoHide = Signal(int, int)

    def __init__(self, select_hotkey: str = "Alt+Q", dict_hotkey: str = "Alt+D", suppress_check=None):
        super(MouseListener, self).__init__()
        self.listener = mouse.Listener(on_click=self.on_click)
        self._hotkey_lock = threading.Lock()
        self._keyboard_started = False
        self._left_press_active = False
        self._press_pos: tuple[int, int] | None = None
        self._press_mod_held = False
        self._press_window_snap = None
        self._press_cursor = 0
        self._last_up_time = 0.0
        self._last_up_pos: tuple[int, int] | None = None
        self._pending_up_pos: tuple[int, int] = (0, 0)
        self._pending_cursors: tuple[int, int] = (0, 0)
        self._suppress_check = suppress_check
        self._select_hotkey, self._dict_hotkey = self._resolve_hotkeys(select_hotkey, dict_hotkey)
        self.keyboard_listener = self._build_hotkey_listener()
        self.running: bool = True
        self.stop: bool = False
        self.triggerTranslate = False
        self.last_selected_text = ""
        self.selected_text = ""
        self.translate_num = 1
        if sys.platform == "win32":
            self.getSelectedText = self.getSelectedTextWin32
        else:
            self.getSelectedText = self.getSelectedTextLinux

    def run(self):
        self.listener.start()
        with self._hotkey_lock:
            if self.keyboard_listener is not None and not self._keyboard_started and not self.stop:
                self.keyboard_listener.start()
                self._keyboard_started = True
        self.last_selected_text = "" if sys.platform == "win32" else _read_linux_primary_selection()
        while not self.stop:
            if not self.running:
                time.sleep(1)
                continue
            with GlobalConditionVariables.CV_MOUSE_LISTEN:
                if self.stop:
                    break
                GlobalConditionVariables.CV_MOUSE_LISTEN.wait()
            if self.stop:
                break

            self.translateHotkeyCondition()
            self.getSelectedText()
            if not self.translateButtonCondition():
                continue
            self.translate()

    def translate(self):
        self.selectText.emit(self.selected_text)
        self.triggerTranslate = False

    def translateHotkeyCondition(self):
        if RuntimeSettings.USE_HOTKEY and not RuntimeSettings.USE_BUTTON:
            set_MOUSE_LISTEN_KEEP_GOING(True)
            with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
                if not self.stop:
                    GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.wait()

    def translateButtonCondition(self):
        if not self.triggerTranslate:
            return False
        if RuntimeSettings.USE_BUTTON and not MutableSharedSettings.POP_BUTTON:
            set_MOUSE_LISTEN_KEEP_GOING(True)
            MutableSharedSettings.POP_BUTTON = True
            self.popButton.emit()
            with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
                if not self.stop:
                    GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.wait()
        if not get_MOUSE_LISTEN_KEEP_GOING():
            set_MOUSE_LISTEN_KEEP_GOING(True)
            return False
        return True

    def getSelectedTextLinux(self):
        time.sleep(0.04)
        text = _read_linux_primary_selection()
        if text and text != self.last_selected_text:
            self.selected_text = text
            self.last_selected_text = text
            self.triggerTranslate = True
            self.translate_num += 1
        else:
            self.triggerTranslate = False

    def getSelectedTextWin32(self):
        time.sleep(0.025)
        up_x, up_y = getattr(self, "_pending_up_pos", (0, 0))
        down_cur, up_cur = getattr(self, "_pending_cursors", (0, 0))
        text = capture_windows_selection(up_x, up_y, down_cur, up_cur)
        if text:
            self.selected_text = text
            self.last_selected_text = text
            self.triggerTranslate = True
            self.translate_num += 1
        else:
            self.triggerTranslate = False

    @staticmethod
    def _resolve_hotkeys(select_hotkey: str, dict_hotkey: str) -> tuple[str, str]:
        select_key = parse_hotkey_to_pynput(select_hotkey, "<alt>+q")
        dict_key = parse_hotkey_to_pynput(dict_hotkey, "<alt>+d")
        if dict_key == select_key:
            dict_key = "<ctrl>+<alt>+d" if select_key == "<alt>+d" else "<alt>+d"
        return select_key, dict_key

    def _build_hotkey_listener(self):
        mapping = {
            self._select_hotkey: self.triggerHotkey.emit,
            self._dict_hotkey: self.triggerDictHotkey.emit,
        }
        try:
            return GlobalHotKeys(mapping)
        except Exception:
            self._select_hotkey, self._dict_hotkey = "<alt>+q", "<alt>+d"
            try:
                return GlobalHotKeys(
                    {"<alt>+q": self.triggerHotkey.emit, "<alt>+d": self.triggerDictHotkey.emit}
                )
            except Exception:
                return None

    def update_hotkeys(self, select_hotkey: str, dict_hotkey: str):
        new_select, new_dict = self._resolve_hotkeys(select_hotkey, dict_hotkey)
        with self._hotkey_lock:
            if new_select == self._select_hotkey and new_dict == self._dict_hotkey:
                return
            self._select_hotkey, self._dict_hotkey = new_select, new_dict
            old = self.keyboard_listener
            was_started = self._keyboard_started
            self._keyboard_started = False
            if old is not None and old.running:
                old.stop()
                try:
                    join_thread = threading.Thread(target=old.join, daemon=True)
                    join_thread.start()
                    join_thread.join(timeout=0.3)
                except Exception:
                    pass
            self.keyboard_listener = self._build_hotkey_listener()
            if was_started and not self.stop and self.keyboard_listener is not None:
                self.keyboard_listener.start()
                self._keyboard_started = True

    def pause(self):
        RuntimeSettings.USE_SELECT_TEXT = False
        RuntimeSettings.USE_MOUSE_LISTEN = False

    def resume(self):
        RuntimeSettings.USE_SELECT_TEXT = True
        RuntimeSettings.USE_MOUSE_LISTEN = True

    def quit(self):
        set_MOUSE_LISTEN_KEEP_GOING(False)
        self.stop = True

        with GlobalConditionVariables.CV_MOUSE_LISTEN:
            GlobalConditionVariables.CV_MOUSE_LISTEN.notify_all()
        with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
            GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.notify_all()

        if self.listener is not None and self.listener.running:
            self.listener.stop()
            try:
                join_thread = threading.Thread(target=self.listener.join, daemon=True)
                join_thread.start()
                join_thread.join(timeout=0.5)
            except Exception:
                pass

        with self._hotkey_lock:
            kb = self.keyboard_listener
            self._keyboard_started = False
        if kb is not None and kb.running:
            kb.stop()
            try:
                join_thread = threading.Thread(target=kb.join, daemon=True)
                join_thread.start()
                join_thread.join(timeout=0.5)
            except Exception:
                pass

        super().quit()

    def on_click(self, x, y, button, pressed):
        """仅在真实拖拽（>=8px）或双/三击且未按住修饰键时触发取词；普通单击只收起浮窗。"""
        if not RuntimeSettings.USE_MOUSE_LISTEN or not RuntimeSettings.USE_SELECT_TEXT:
            self._left_press_active = False
            self._press_pos = None
            return
        suppressed = False
        if self._suppress_check is not None:
            try:
                suppressed = bool(self._suppress_check(x, y))
            except Exception:
                suppressed = False
        if pressed and button == mouse.Button.left:
            if suppressed:
                self._left_press_active = False
                self._press_pos = None
                return
            self._left_press_active = True
            self._press_pos = (int(x), int(y))
            self._press_mod_held = has_blocking_modifier_held()
            self._press_window_snap = snapshot_window_rect_at(int(x), int(y))
            self._press_cursor = query_cursor_handle()
            if MutableSharedSettings.POP_BUTTON:
                self.clickOutsideButton.emit(QCursor.pos().x(), QCursor.pos().y())
            elif RuntimeSettings.USE_HOTKEY:
                set_MOUSE_LISTEN_KEEP_GOING(False)
                with GlobalConditionVariables.CV_BUTTON_KEY_LISTEN:
                    GlobalConditionVariables.CV_BUTTON_KEY_LISTEN.notify_all()
            if RuntimeSettings.AUTO_HIDE:
                self.clickAutoHide.emit(QCursor.pos().x(), QCursor.pos().y())
        elif not pressed and button == mouse.Button.left:
            if not self._left_press_active:
                return
            self._left_press_active = False
            press_pos = getattr(self, "_press_pos", None)
            press_win_snap = getattr(self, "_press_window_snap", None)
            press_cursor = getattr(self, "_press_cursor", 0)
            self._press_pos = None
            self._press_window_snap = None
            self._press_cursor = 0
            if (
                suppressed
                or getattr(self, "_press_mod_held", False)
                or has_blocking_modifier_held()
                or has_window_moved(press_win_snap)
            ):
                self._last_up_time = 0.0
                return

            now = time.monotonic()
            up_pos = (int(x), int(y))
            is_drag = press_pos is not None and (
                abs(up_pos[0] - press_pos[0]) >= DRAG_THRESHOLD_PX
                or abs(up_pos[1] - press_pos[1]) >= DRAG_THRESHOLD_PX
            )
            last_up_time = getattr(self, "_last_up_time", 0.0)
            last_up_pos = getattr(self, "_last_up_pos", None)
            is_multi_click = (
                last_up_time > 0.0
                and (now - last_up_time) <= DOUBLE_CLICK_WINDOW_SEC
                and last_up_pos is not None
                and abs(up_pos[0] - last_up_pos[0]) <= DOUBLE_CLICK_MAX_DELTA_PX
                and abs(up_pos[1] - last_up_pos[1]) <= DOUBLE_CLICK_MAX_DELTA_PX
            )
            self._last_up_time = now
            self._last_up_pos = up_pos

            if is_drag or is_multi_click:
                self._pending_up_pos = up_pos
                self._pending_cursors = (press_cursor, query_cursor_handle())
                with GlobalConditionVariables.CV_MOUSE_LISTEN:
                    GlobalConditionVariables.CV_MOUSE_LISTEN.notify_all()
            else:
                # 普通单击不触发取词，仅允许下次重新选中相同文本
                self.last_selected_text = ""
