"""Windows 11 无侵入划词取词模块（遵循 D-001，借鉴 0xfullex/selection-hook (MIT) 实机策略）：

1. 首选 Windows 原生 UI Automation（ElementFromHandle 探活 + 抬起点/焦点祖先链 TextPattern + U+FFFC 清洗 + Chromium 首次唤醒重试），零按键、零剪贴板触碰。
2. 仅当非控件区真实拖拽/双击、无窗口拖动/缩放、光标启发式通过且 UIA 无文本时，执行多格式剪贴板完整备份（跳过系统派生格式）+ 先 Ctrl+Insert 后 Ctrl+C 单次原子 SendInput(4)（先松功能键后松左 Ctrl，零 sleep 占键，终端跳过 Ctrl+C）+ 10ms 落盘等待 + 无条件恢复原剪贴板并标记屏蔽 Win+V 历史。
"""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import os
import sys
import threading
import time
import uuid

_VK_LBUTTON = 0x01
_VK_INSERT = 0x2D
_VK_LSHIFT = 0xA0
_VK_RSHIFT = 0xA1
_VK_LCONTROL = 0xA2
_VK_RCONTROL = 0xA3
_VK_LMENU = 0xA4
_VK_RMENU = 0xA5
_VK_LWIN = 0x5B
_VK_RWIN = 0x5C
_VK_C = 0x43

_INPUT_KEYBOARD = 1
_KEYEVENTF_EXTENDEDKEY = 0x0001
_KEYEVENTF_KEYUP = 0x0002
_MAPVK_VK_TO_VSC = 0

_CF_UNICODETEXT = 13
_GMEM_MOVEABLE = 0x0002
_CURSOR_SHOWING = 0x00000001
_IDC_ARROW = 32512
_IDC_IBEAM = 32513
_IDC_HAND = 32649
_GA_ROOT = 2

_MAX_SELECTION_CHARS = 32768
_MAX_SNAPSHOT_BYTES = 32 * 1024 * 1024
_WINDOW_MOVE_TOLERANCE_PX = 2

_SKIPPED_BACKUP_FORMATS = {
    1,       # CF_TEXT (synthesized)
    2,       # CF_BITMAP (synthesized)
    3,       # CF_METAFILEPICT (synthesized)
    7,       # CF_OEMTEXT (synthesized)
    9,       # CF_PALETTE (synthesized)
    14,      # CF_ENHMETAFILE (GDI handle)
    16,      # CF_LOCALE (synthesized)
    0x0080,  # CF_OWNERDISPLAY
    0x0081,  # CF_DSPTEXT
    0x0082,  # CF_DSPBITMAP
    0x0083,  # CF_DSPMETAFILEPICT
    0x008E,  # CF_DSPENHMETAFILE
}


def _is_skipped_backup_format(fmt: int) -> bool:
    return (
        fmt in _SKIPPED_BACKUP_FORMATS
        or (0x0200 <= fmt <= 0x02FF)  # CF_PRIVATEFIRST..CF_PRIVATELAST
        or (0x0300 <= fmt <= 0x03FF)  # CF_GDIOBJFIRST..CF_GDIOBJLAST
    )


_NON_TEXT_CONTROL_TYPES = {
    50010,  # MenuBar
    50011,  # MenuItem
    50014,  # ScrollBar
    50015,  # Slider
    50018,  # Tab
    50019,  # TabItem
    50021,  # ToolBar
    50027,  # Thumb
    50031,  # SplitButton
    50034,  # Header
    50035,  # HeaderItem
    50037,  # TitleBar
}
_TEXT_LIKELY_CONTROL_TYPES = {
    50004,  # Edit
    50005,  # Hyperlink
    50020,  # Text
    50026,  # Group (Chromium DevTools / WebView)
    50030,  # Document
}
_UIA_WINDOW_CONTROL_TYPE = 50032
_MAX_POINT_ANCESTOR_HOPS = 14
_MAX_FOCUS_ANCESTOR_HOPS = 10

_SHELL_DESKTOP_CLASSES = {
    "Progman",
    "WorkerW",
    "Shell_TrayWnd",
    "Shell_SecondaryTrayWnd",
}
_TERMINAL_CLASSES = {
    "ConsoleWindowClass",
    "CASCADIA_HOSTING_WINDOW_CLASS",
    "mintty",
}

_UIA_TEXT_PATTERN_ID = 10014
_CLSCTX_INPROC_SERVER = 0x1
_COINIT_MULTITHREADED = 0x0


def strip_object_replacement_chars(text: str) -> str:
    """清除 Chromium/UIA 为内联图标/嵌入对象插入的 U+FFFC 及紧邻的至多一个合成换行。"""
    if "\ufffc" not in text:
        return text
    out: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch != "\ufffc":
            out.append(ch)
            i += 1
            continue
        # 去掉紧邻前置的至多一个 CRLF / LF / CR
        if out and out[-1] == "\n":
            out.pop()
            if out and out[-1] == "\r":
                out.pop()
        elif out and out[-1] == "\r":
            out.pop()
        # 跳过紧邻后置的至多一个 CRLF / LF / CR
        i += 1
        if i < n and text[i] == "\r":
            i += 1
            if i < n and text[i] == "\n":
                i += 1
        elif i < n and text[i] == "\n":
            i += 1
    return "".join(out)


class _GUID(ctypes.Structure):
    _fields_ = [
        ("Data1", ctypes.c_uint32),
        ("Data2", ctypes.c_uint16),
        ("Data3", ctypes.c_uint16),
        ("Data4", ctypes.c_ubyte * 8),
    ]

    @classmethod
    def from_uuid(cls, value: str) -> _GUID:
        u = uuid.UUID(value)
        return cls.from_buffer_copy(u.bytes_le)


class _CURSORINFO(ctypes.Structure):
    _fields_ = [
        ("cbSize", wintypes.DWORD),
        ("flags", wintypes.DWORD),
        ("hCursor", wintypes.HANDLE),
        ("ptScreenPos", wintypes.POINT),
    ]


class _MOUSEINPUT(ctypes.Structure):
    _fields_ = [
        ("dx", wintypes.LONG),
        ("dy", wintypes.LONG),
        ("mouseData", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ctypes.c_size_t),
    ]


class _KEYBDINPUT(ctypes.Structure):
    _fields_ = [
        ("wVk", wintypes.WORD),
        ("wScan", wintypes.WORD),
        ("dwFlags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ctypes.c_size_t),
    ]


class _HARDWAREINPUT(ctypes.Structure):
    _fields_ = [
        ("uMsg", wintypes.DWORD),
        ("wParamL", wintypes.WORD),
        ("wParamH", wintypes.WORD),
    ]


class _INPUT_UNION(ctypes.Union):
    _fields_ = [
        ("mi", _MOUSEINPUT),
        ("ki", _KEYBDINPUT),
        ("hi", _HARDWAREINPUT),
    ]


class _INPUT(ctypes.Structure):
    _fields_ = [
        ("type", wintypes.DWORD),
        ("union", _INPUT_UNION),
    ]


_DLLS: dict[str, object] | None = None
_DLLS_LOCK = threading.Lock()


def _win_apis():
    global _DLLS
    if _DLLS is not None:
        return _DLLS
    if sys.platform != "win32":
        return None
    with _DLLS_LOCK:
        if _DLLS is not None:
            return _DLLS
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        ole32 = ctypes.WinDLL("ole32")
        oleaut32 = ctypes.WinDLL("oleaut32")

        user32.GetAsyncKeyState.argtypes = [ctypes.c_int]
        user32.GetAsyncKeyState.restype = ctypes.c_short
        user32.GetForegroundWindow.argtypes = []
        user32.GetForegroundWindow.restype = wintypes.HWND
        user32.WindowFromPoint.argtypes = [wintypes.POINT]
        user32.WindowFromPoint.restype = wintypes.HWND
        user32.GetAncestor.argtypes = [wintypes.HWND, wintypes.UINT]
        user32.GetAncestor.restype = wintypes.HWND
        user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
        user32.GetWindowRect.restype = wintypes.BOOL
        user32.GetCursorInfo.argtypes = [ctypes.POINTER(_CURSORINFO)]
        user32.GetCursorInfo.restype = wintypes.BOOL
        user32.LoadCursorW.argtypes = [wintypes.HINSTANCE, ctypes.c_void_p]
        user32.LoadCursorW.restype = wintypes.HANDLE
        user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        user32.GetClassNameW.restype = ctypes.c_int
        user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        user32.GetWindowThreadProcessId.restype = wintypes.DWORD
        user32.MapVirtualKeyW.argtypes = [wintypes.UINT, wintypes.UINT]
        user32.MapVirtualKeyW.restype = wintypes.UINT
        user32.SendInput.argtypes = [wintypes.UINT, ctypes.POINTER(_INPUT), ctypes.c_int]
        user32.SendInput.restype = wintypes.UINT
        user32.OpenClipboard.argtypes = [wintypes.HWND]
        user32.OpenClipboard.restype = wintypes.BOOL
        user32.CloseClipboard.argtypes = []
        user32.CloseClipboard.restype = wintypes.BOOL
        user32.EmptyClipboard.argtypes = []
        user32.EmptyClipboard.restype = wintypes.BOOL
        user32.CountClipboardFormats.argtypes = []
        user32.CountClipboardFormats.restype = ctypes.c_int
        user32.EnumClipboardFormats.argtypes = [wintypes.UINT]
        user32.EnumClipboardFormats.restype = wintypes.UINT
        user32.GetClipboardData.argtypes = [wintypes.UINT]
        user32.GetClipboardData.restype = wintypes.HANDLE
        user32.SetClipboardData.argtypes = [wintypes.UINT, wintypes.HANDLE]
        user32.SetClipboardData.restype = wintypes.HANDLE
        user32.GetClipboardSequenceNumber.argtypes = []
        user32.GetClipboardSequenceNumber.restype = wintypes.DWORD
        user32.RegisterClipboardFormatW.argtypes = [wintypes.LPCWSTR]
        user32.RegisterClipboardFormatW.restype = wintypes.UINT

        kernel32.GlobalAlloc.argtypes = [wintypes.UINT, ctypes.c_size_t]
        kernel32.GlobalAlloc.restype = wintypes.HGLOBAL
        kernel32.GlobalFree.argtypes = [wintypes.HGLOBAL]
        kernel32.GlobalFree.restype = wintypes.HGLOBAL
        kernel32.GlobalLock.argtypes = [wintypes.HGLOBAL]
        kernel32.GlobalLock.restype = ctypes.c_void_p
        kernel32.GlobalUnlock.argtypes = [wintypes.HGLOBAL]
        kernel32.GlobalUnlock.restype = wintypes.BOOL
        kernel32.GlobalSize.argtypes = [wintypes.HGLOBAL]
        kernel32.GlobalSize.restype = ctypes.c_size_t

        ole32.CoInitializeEx.argtypes = [ctypes.c_void_p, wintypes.DWORD]
        ole32.CoInitializeEx.restype = ctypes.c_long
        ole32.CoUninitialize.argtypes = []
        ole32.CoUninitialize.restype = None
        ole32.CoCreateInstance.argtypes = [
            ctypes.POINTER(_GUID),
            ctypes.c_void_p,
            wintypes.DWORD,
            ctypes.POINTER(_GUID),
            ctypes.POINTER(ctypes.c_void_p),
        ]
        ole32.CoCreateInstance.restype = ctypes.c_long

        oleaut32.SysStringLen.argtypes = [ctypes.c_void_p]
        oleaut32.SysStringLen.restype = wintypes.UINT
        oleaut32.SysFreeString.argtypes = [ctypes.c_void_p]
        oleaut32.SysFreeString.restype = None

        _DLLS = {
            "user32": user32,
            "kernel32": kernel32,
            "ole32": ole32,
            "oleaut32": oleaut32,
            "fmt_exclude": user32.RegisterClipboardFormatW("ExcludeClipboardContentFromMonitorProcessing"),
            "fmt_history": user32.RegisterClipboardFormatW("CanIncludeInClipboardHistory"),
            "fmt_cloud": user32.RegisterClipboardFormatW("CanUploadToCloudClipboard"),
        }
        return _DLLS


def _is_key_down(vk: int) -> bool:
    apis = _win_apis()
    if not apis:
        return False
    return bool(apis["user32"].GetAsyncKeyState(vk) & 0x8000)


def has_blocking_modifier_held() -> bool:
    if sys.platform != "win32":
        return False
    return any(
        _is_key_down(vk)
        for vk in (_VK_LCONTROL, _VK_RCONTROL, _VK_LMENU, _VK_RMENU, _VK_LWIN, _VK_RWIN)
    )


def has_any_modifier_for_synthetic_copy() -> bool:
    if sys.platform != "win32":
        return False
    return has_blocking_modifier_held() or _is_key_down(_VK_LSHIFT) or _is_key_down(_VK_RSHIFT)


def query_cursor_handle() -> int:
    apis = _win_apis()
    if not apis:
        return 0
    ci = _CURSORINFO()
    ci.cbSize = ctypes.sizeof(_CURSORINFO)
    if not apis["user32"].GetCursorInfo(ctypes.byref(ci)) or (ci.flags & _CURSOR_SHOWING) == 0:
        return 0
    return int(ci.hCursor or 0)


def snapshot_window_rect_at(x: int, y: int) -> tuple[int, tuple[int, int, int, int]] | None:
    apis = _win_apis()
    if not apis:
        return None
    user32 = apis["user32"]
    hit = user32.WindowFromPoint(wintypes.POINT(int(x), int(y)))
    root = user32.GetAncestor(hit, _GA_ROOT) if hit else user32.GetForegroundWindow()
    if not root:
        return None
    rc = wintypes.RECT()
    if not user32.GetWindowRect(root, ctypes.byref(rc)):
        return None
    return int(root), (rc.left, rc.top, rc.right, rc.bottom)


def has_window_moved(snapshot: tuple[int, tuple[int, int, int, int]] | None) -> bool:
    if not snapshot:
        return False
    apis = _win_apis()
    if not apis:
        return False
    hwnd, prev = snapshot
    rc = wintypes.RECT()
    if not apis["user32"].GetWindowRect(hwnd, ctypes.byref(rc)):
        return False
    cur = (rc.left, rc.top, rc.right, rc.bottom)
    return any(abs(a - b) > _WINDOW_MOVE_TOLERANCE_PX for a, b in zip(cur, prev))


def _window_class_name(apis, hwnd: int) -> str:
    if not hwnd:
        return ""
    buf = ctypes.create_unicode_buffer(64)
    if apis["user32"].GetClassNameW(hwnd, buf, 64) > 0:
        return buf.value
    return ""


def _is_chromium_class(cls: str) -> bool:
    return cls.startswith("Chrome_WidgetWin_") or cls == "MozillaWindowClass"


def is_own_or_shell_foreground() -> bool:
    apis = _win_apis()
    if not apis:
        return False
    user32 = apis["user32"]
    hwnd = user32.GetForegroundWindow()
    if not hwnd:
        return True
    pid = wintypes.DWORD(0)
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    if pid.value == os.getpid():
        return True
    if _window_class_name(apis, hwnd) in _SHELL_DESKTOP_CLASSES:
        return True
    return False


def _com_vtable_fn(obj_ptr: ctypes.c_void_p, slot: int, restype, *argtypes):
    vtbl = ctypes.cast(obj_ptr, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
    fn_type = ctypes.WINFUNCTYPE(restype, ctypes.c_void_p, *argtypes)
    return fn_type(vtbl[slot])


def _com_release(obj_ptr: ctypes.c_void_p | None) -> None:
    if obj_ptr and obj_ptr.value:
        try:
            _com_vtable_fn(obj_ptr, 2, ctypes.c_ulong)(obj_ptr)
        except Exception:
            pass


def _read_text_pattern(elem: ctypes.c_void_p, oleaut32) -> str:
    pat_unk = ctypes.c_void_p(0)
    pat_tp = ctypes.c_void_p(0)
    ranges = ctypes.c_void_p(0)
    try:
        if _com_vtable_fn(elem, 16, ctypes.c_long, ctypes.c_int, ctypes.POINTER(ctypes.c_void_p))(
            elem, _UIA_TEXT_PATTERN_ID, ctypes.byref(pat_unk)
        ) < 0 or not pat_unk.value:
            return ""
        iid_tp = _GUID.from_uuid("32EBA289-3583-42C9-9C59-3B6D9A1E9B6A")
        if _com_vtable_fn(pat_unk, 0, ctypes.c_long, ctypes.POINTER(_GUID), ctypes.POINTER(ctypes.c_void_p))(
            pat_unk, ctypes.byref(iid_tp), ctypes.byref(pat_tp)
        ) < 0 or not pat_tp.value:
            return ""
        if _com_vtable_fn(pat_tp, 5, ctypes.c_long, ctypes.POINTER(ctypes.c_void_p))(pat_tp, ctypes.byref(ranges)) < 0 or not ranges.value:
            return ""

        length = ctypes.c_int(0)
        if _com_vtable_fn(ranges, 3, ctypes.c_long, ctypes.POINTER(ctypes.c_int))(ranges, ctypes.byref(length)) < 0 or length.value <= 0:
            return ""

        parts: list[str] = []
        remaining = _MAX_SELECTION_CHARS
        get_elem = _com_vtable_fn(ranges, 4, ctypes.c_long, ctypes.c_int, ctypes.POINTER(ctypes.c_void_p))
        for idx in range(length.value):
            if remaining <= 0:
                break
            rng = ctypes.c_void_p(0)
            try:
                if get_elem(ranges, idx, ctypes.byref(rng)) < 0 or not rng.value:
                    continue
                bstr = ctypes.c_void_p(0)
                if _com_vtable_fn(rng, 12, ctypes.c_long, ctypes.c_int, ctypes.POINTER(ctypes.c_void_p))(
                    rng, remaining, ctypes.byref(bstr)
                ) >= 0 and bstr.value:
                    try:
                        blen = oleaut32.SysStringLen(bstr)
                        if blen > 0:
                            piece = strip_object_replacement_chars(ctypes.wstring_at(bstr.value, blen))
                            if piece:
                                parts.append(piece)
                                remaining = max(0, remaining - len(piece))
                    finally:
                        oleaut32.SysFreeString(bstr)
            finally:
                _com_release(rng)
        return "\n".join(parts).strip()
    finally:
        _com_release(ranges)
        _com_release(pat_tp)
        _com_release(pat_unk)


def _walk_ancestors_for_text(walker: ctypes.c_void_p, start: ctypes.c_void_p, max_hops: int, oleaut32) -> str:
    cur = start
    owns_cur = False
    try:
        for _ in range(max_hops):
            if not cur or not cur.value:
                break
            text = _read_text_pattern(cur, oleaut32)
            if text:
                return text
            ct = ctypes.c_int(0)
            hit_win = (
                _com_vtable_fn(cur, 21, ctypes.c_long, ctypes.POINTER(ctypes.c_int))(cur, ctypes.byref(ct)) >= 0
                and ct.value == _UIA_WINDOW_CONTROL_TYPE
            )
            if hit_win or not walker or not walker.value:
                break
            parent = ctypes.c_void_p(0)
            hr = _com_vtable_fn(walker, 3, ctypes.c_long, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p))(
                walker, cur, ctypes.byref(parent)
            )
            if owns_cur:
                _com_release(cur)
            cur = parent
            owns_cur = True
            if hr < 0 or not cur.value:
                break
        return ""
    finally:
        if owns_cur:
            _com_release(cur)


def _try_read_via_uia(fg_hwnd: int, up_x: int, up_y: int) -> tuple[str, bool, int]:
    """返回 (text, skip_fallback, observed_control_type)。"""
    apis = _win_apis()
    if not apis or not fg_hwnd:
        return "", False, _UIA_WINDOW_CONTROL_TYPE
    ole32 = apis["ole32"]
    oleaut32 = apis["oleaut32"]
    com_hr = ole32.CoInitializeEx(None, _COINIT_MULTITHREADED)
    com_owned = com_hr >= 0
    uia = ctypes.c_void_p(0)
    walker = ctypes.c_void_p(0)
    observed_ct = _UIA_WINDOW_CONTROL_TYPE
    try:
        clsid = _GUID.from_uuid("FF48DBA4-60EF-4201-AA87-54103EEF594E")
        iid_uia = _GUID.from_uuid("30CBE57D-D9D0-452A-AB13-7AC5AC4825EE")
        if ole32.CoCreateInstance(ctypes.byref(clsid), None, _CLSCTX_INPROC_SERVER, ctypes.byref(iid_uia), ctypes.byref(uia)) < 0 or not uia.value:
            return "", False, observed_ct

        # 先做一次 ElementFromHandle 探活（slot 6）
        win_elem = ctypes.c_void_p(0)
        try:
            _com_vtable_fn(uia, 6, ctypes.c_long, wintypes.HWND, ctypes.POINTER(ctypes.c_void_p))(
                uia, fg_hwnd, ctypes.byref(win_elem)
            )
        finally:
            _com_release(win_elem)

        _com_vtable_fn(uia, 14, ctypes.c_long, ctypes.POINTER(ctypes.c_void_p))(uia, ctypes.byref(walker))

        # 1. 从鼠标抬起点元素及祖先链读取，并排除非文本系统控件拖拽
        hit = ctypes.c_void_p(0)
        pt = wintypes.POINT(int(up_x), int(up_y))
        try:
            hr = _com_vtable_fn(uia, 7, ctypes.c_long, wintypes.POINT, ctypes.POINTER(ctypes.c_void_p))(uia, pt, ctypes.byref(hit))
            if hr >= 0 and hit.value:
                ct = ctypes.c_int(0)
                if _com_vtable_fn(hit, 21, ctypes.c_long, ctypes.POINTER(ctypes.c_int))(hit, ctypes.byref(ct)) >= 0:
                    observed_ct = ct.value
                    if ct.value in _NON_TEXT_CONTROL_TYPES:
                        return "", True, observed_ct
                text = _walk_ancestors_for_text(walker, hit, _MAX_POINT_ANCESTOR_HOPS, oleaut32)
                if text:
                    return text, False, observed_ct
        finally:
            _com_release(hit)

        # 2. 从焦点元素及祖先链读取
        focused = ctypes.c_void_p(0)
        try:
            if _com_vtable_fn(uia, 8, ctypes.c_long, ctypes.POINTER(ctypes.c_void_p))(uia, ctypes.byref(focused)) >= 0 and focused.value:
                ct = ctypes.c_int(0)
                if _com_vtable_fn(focused, 21, ctypes.c_long, ctypes.POINTER(ctypes.c_int))(focused, ctypes.byref(ct)) >= 0:
                    if observed_ct not in _TEXT_LIKELY_CONTROL_TYPES:
                        observed_ct = ct.value
                text = _walk_ancestors_for_text(walker, focused, _MAX_FOCUS_ANCESTOR_HOPS, oleaut32)
                if text:
                    return text, False, observed_ct
        finally:
            _com_release(focused)
        return "", False, observed_ct
    except Exception:
        return "", False, observed_ct
    finally:
        _com_release(walker)
        _com_release(uia)
        if com_owned:
            ole32.CoUninitialize()


def _allow_clipboard_fallback_by_cursor(apis, down_cursor: int, up_cursor: int, control_type: int) -> bool:
    user32 = apis["user32"]
    beam = int(user32.LoadCursorW(None, ctypes.c_void_p(_IDC_IBEAM)) or 0)
    if beam and (down_cursor == beam or up_cursor == beam):
        return True
    if not down_cursor and not up_cursor:
        return True
    arrow = int(user32.LoadCursorW(None, ctypes.c_void_p(_IDC_ARROW)) or 0)
    hand = int(user32.LoadCursorW(None, ctypes.c_void_p(_IDC_HAND)) or 0)
    if up_cursor not in (arrow, hand):
        return False
    return control_type in _TEXT_LIKELY_CONTROL_TYPES


def _open_clipboard_retry(user32) -> bool:
    for _ in range(6):
        if user32.OpenClipboard(None):
            return True
        time.sleep(0.005)
    return False


def _capture_clipboard_snapshot(apis) -> tuple[bool, bool, list[tuple[int, bytes]]]:
    """返回 (valid, was_empty, [(fmt, bytes), ...])。"""
    user32 = apis["user32"]
    kernel32 = apis["kernel32"]
    markers = {apis["fmt_exclude"], apis["fmt_history"], apis["fmt_cloud"]} - {0}
    if not _open_clipboard_retry(user32):
        return False, True, []
    try:
        if user32.CountClipboardFormats() == 0:
            return True, True, []
        items: list[tuple[int, bytes]] = []
        saw_non_marker = False
        total_bytes = 0
        fmt = 0
        while True:
            fmt = user32.EnumClipboardFormats(fmt)
            if fmt == 0:
                break
            if fmt in markers:
                continue
            saw_non_marker = True
            if _is_skipped_backup_format(fmt):
                continue
            hdata = user32.GetClipboardData(fmt)
            if not hdata:
                continue
            sz = int(kernel32.GlobalSize(hdata))
            if sz <= 0:
                continue
            if total_bytes + sz > _MAX_SNAPSHOT_BYTES:
                return False, False, []
            ptr = kernel32.GlobalLock(hdata)
            if not ptr:
                continue
            try:
                raw = ctypes.string_at(ptr, sz)
            finally:
                kernel32.GlobalUnlock(hdata)
            total_bytes += sz
            items.append((fmt, raw))
        if not saw_non_marker:
            return True, True, []
        if not items:
            return False, False, []
        return True, False, items
    finally:
        user32.CloseClipboard()


def _put_dword_format_locked(apis, fmt: int, value: int) -> None:
    if not fmt:
        return
    kernel32 = apis["kernel32"]
    user32 = apis["user32"]
    hmem = kernel32.GlobalAlloc(_GMEM_MOVEABLE, 4)
    if not hmem:
        return
    ptr = kernel32.GlobalLock(hmem)
    if not ptr:
        kernel32.GlobalFree(hmem)
        return
    try:
        ctypes.memmove(ptr, ctypes.byref(wintypes.DWORD(value)), 4)
    finally:
        kernel32.GlobalUnlock(hmem)
    if not user32.SetClipboardData(fmt, hmem):
        kernel32.GlobalFree(hmem)


def _restore_clipboard_locked(apis, was_empty: bool, items: list[tuple[int, bytes]]) -> None:
    user32 = apis["user32"]
    kernel32 = apis["kernel32"]
    if not user32.EmptyClipboard():
        return
    _put_dword_format_locked(apis, apis["fmt_exclude"], 1)
    _put_dword_format_locked(apis, apis["fmt_history"], 0)
    _put_dword_format_locked(apis, apis["fmt_cloud"], 0)
    if was_empty:
        return
    for fmt, raw in items:
        if not raw:
            continue
        hmem = kernel32.GlobalAlloc(_GMEM_MOVEABLE, len(raw))
        if not hmem:
            continue
        ptr = kernel32.GlobalLock(hmem)
        if not ptr:
            kernel32.GlobalFree(hmem)
            continue
        try:
            ctypes.memmove(ptr, raw, len(raw))
        finally:
            kernel32.GlobalUnlock(hmem)
        if not user32.SetClipboardData(fmt, hmem):
            kernel32.GlobalFree(hmem)


def _read_unicode_locked(apis) -> str:
    hdata = apis["user32"].GetClipboardData(_CF_UNICODETEXT)
    if not hdata:
        return ""
    kernel32 = apis["kernel32"]
    sz = int(kernel32.GlobalSize(hdata))
    if sz <= 0:
        return ""
    ptr = kernel32.GlobalLock(hdata)
    if not ptr:
        return ""
    try:
        max_chars = min(_MAX_SELECTION_CHARS, sz // 2)
        raw = ctypes.wstring_at(ptr, max_chars)
        nul = raw.find("\x00")
        return raw[:nul] if nul >= 0 else raw
    finally:
        kernel32.GlobalUnlock(hdata)


def _send_atomic_copy_shortcut(apis, key_vk: int, extended: bool = False) -> bool:
    user32 = apis["user32"]
    ctrl_scan = user32.MapVirtualKeyW(_VK_LCONTROL, _MAPVK_VK_TO_VSC)
    key_scan = user32.MapVirtualKeyW(key_vk, _MAPVK_VK_TO_VSC)
    ext_flag = _KEYEVENTF_EXTENDEDKEY if extended else 0
    arr = (_INPUT * 4)()

    arr[0].type = _INPUT_KEYBOARD
    arr[0].union.ki.wVk = _VK_LCONTROL
    arr[0].union.ki.wScan = ctrl_scan

    arr[1].type = _INPUT_KEYBOARD
    arr[1].union.ki.wVk = key_vk
    arr[1].union.ki.wScan = key_scan
    arr[1].union.ki.dwFlags = ext_flag

    arr[2].type = _INPUT_KEYBOARD
    arr[2].union.ki.wVk = key_vk
    arr[2].union.ki.wScan = key_scan
    arr[2].union.ki.dwFlags = ext_flag | _KEYEVENTF_KEYUP

    arr[3].type = _INPUT_KEYBOARD
    arr[3].union.ki.wVk = _VK_LCONTROL
    arr[3].union.ki.wScan = ctrl_scan
    arr[3].union.ki.dwFlags = _KEYEVENTF_KEYUP

    return int(user32.SendInput(4, arr, ctypes.sizeof(_INPUT))) == 4


def _poll_clipboard_changed(user32, seq_before: int, steps: int) -> bool:
    for _ in range(steps):
        if int(user32.GetClipboardSequenceNumber()) != seq_before:
            return True
        time.sleep(0.005)
    return int(user32.GetClipboardSequenceNumber()) != seq_before


def capture_windows_selection(up_x: int, up_y: int, down_cursor: int = 0, up_cursor: int = 0) -> str:
    """在真实拖拽或双/三击后安全读取 Windows 选中文本。"""
    apis = _win_apis()
    if not apis:
        return ""
    if _is_key_down(_VK_LBUTTON) or has_blocking_modifier_held() or is_own_or_shell_foreground():
        return ""

    user32 = apis["user32"]
    fg = user32.GetForegroundWindow()
    if not fg:
        return ""
    fg_cls = _window_class_name(apis, fg)

    # 1. 首选 UIA 零按键、零剪贴板读取（Chromium/Edge 首次唤醒支持 50ms 重试）
    text, skip_fallback, observed_ct = _try_read_via_uia(fg, up_x, up_y)
    if text:
        return text
    if skip_fallback:
        return ""

    if _is_chromium_class(fg_cls):
        time.sleep(0.05)
        if _is_key_down(_VK_LBUTTON) or has_blocking_modifier_held():
            return ""
        text, skip_fallback, observed_ct = _try_read_via_uia(fg, up_x, up_y)
        if text:
            return text
        if skip_fallback:
            return ""

    # 2. 受控回退：光标启发式 + 无物理修饰键 + 多格式快照
    if not _allow_clipboard_fallback_by_cursor(apis, down_cursor, up_cursor, observed_ct):
        return ""
    if has_any_modifier_for_synthetic_copy() or _is_key_down(_VK_LBUTTON):
        return ""
    valid, was_empty, items = _capture_clipboard_snapshot(apis)
    if not valid:
        return ""

    seq_before = int(user32.GetClipboardSequenceNumber())
    changed = False
    if _send_atomic_copy_shortcut(apis, _VK_INSERT, extended=True):
        changed = _poll_clipboard_changed(user32, seq_before, 20)

    if not changed and int(user32.GetClipboardSequenceNumber()) != seq_before:
        changed = True

    if not changed and fg_cls not in _TERMINAL_CLASSES and not has_any_modifier_for_synthetic_copy() and not _is_key_down(_VK_LBUTTON):
        if _send_atomic_copy_shortcut(apis, _VK_C, extended=False):
            changed = _poll_clipboard_changed(user32, seq_before, 36)

    if not changed and int(user32.GetClipboardSequenceNumber()) != seq_before:
        changed = True

    if not changed:
        return ""

    time.sleep(0.01)
    if not _open_clipboard_retry(user32):
        return ""
    try:
        copied = _read_unicode_locked(apis)
        _restore_clipboard_locked(apis, was_empty, items)
        return copied.strip()
    finally:
        user32.CloseClipboard()
