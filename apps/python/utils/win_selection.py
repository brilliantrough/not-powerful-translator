"""Windows 11 无侵入划词取词模块（遵循 D-001）：

1. 首选 Windows 原生 UI Automation (IUIAutomation TextPattern::GetSelection) 直接读选区，零按键、零剪贴板触碰。
2. 仅当非控件区真实拖拽/双击且 UIA 无文本时，执行多格式剪贴板完整备份 + 单次原子 SendInput(4)（先松 'C' 后松左 Ctrl，零 sleep 占键）+ 立即恢复原剪贴板并标记屏蔽 Win+V 历史。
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
_KEYEVENTF_KEYUP = 0x0002
_MAPVK_VK_TO_VSC = 0

_CF_UNICODETEXT = 13
_GMEM_MOVEABLE = 0x0002
_MAX_SELECTION_CHARS = 32768
_MAX_SNAPSHOT_BYTES = 32 * 1024 * 1024

_NON_HGLOBAL_FORMATS = {
    2,       # CF_BITMAP
    3,       # CF_METAFILEPICT
    9,       # CF_PALETTE
    14,      # CF_ENHMETAFILE
    0x0080,  # CF_OWNERDISPLAY
    0x0082,  # CF_DSPBITMAP
    0x0083,  # CF_DSPMETAFILEPICT
    0x008E,  # CF_DSPENHMETAFILE
}


def _is_non_hglobal_format(fmt: int) -> bool:
    return (
        fmt in _NON_HGLOBAL_FORMATS
        or (0x0200 <= fmt <= 0x02FF)  # CF_PRIVATEFIRST..CF_PRIVATELAST
        or (0x0300 <= fmt <= 0x03FF)  # CF_GDIOBJFIRST..CF_GDIOBJLAST
    )

_NON_TEXT_CONTROL_TYPES = {
    50000,  # Button
    50006,  # Header
    50007,  # HeaderItem
    50010,  # MenuBar
    50011,  # MenuItem
    50014,  # ScrollBar
    50015,  # Slider
    50018,  # Tab
    50019,  # TabItem
    50021,  # ToolBar
    50027,  # Thumb
    50031,  # SplitButton
    50037,  # TitleBar
}

_SHELL_DESKTOP_CLASSES = {
    "Progman",
    "WorkerW",
    "Shell_TrayWnd",
    "Shell_SecondaryTrayWnd",
}

_UIA_TEXT_PATTERN_ID = 10014
_CLSCTX_INPROC_SERVER = 0x1
_COINIT_MULTITHREADED = 0x0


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
    buf = ctypes.create_unicode_buffer(64)
    if user32.GetClassNameW(hwnd, buf, 64) > 0 and buf.value in _SHELL_DESKTOP_CLASSES:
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


def _try_read_via_uia(up_x: int, up_y: int) -> tuple[str, bool]:
    """返回 (text, skip_fallback)。命中系统非文本控件时 skip_fallback=True。"""
    apis = _win_apis()
    if not apis:
        return "", False
    ole32 = apis["ole32"]
    oleaut32 = apis["oleaut32"]
    com_hr = ole32.CoInitializeEx(None, _COINIT_MULTITHREADED)
    com_owned = com_hr >= 0
    uia = ctypes.c_void_p(0)
    try:
        clsid = _GUID.from_uuid("FF48DBA4-60EF-4201-AA87-54103EEF594E")
        iid_uia = _GUID.from_uuid("30CBE57D-D9D0-452A-AB13-7AC5AC4825EE")
        if ole32.CoCreateInstance(ctypes.byref(clsid), None, _CLSCTX_INPROC_SERVER, ctypes.byref(iid_uia), ctypes.byref(uia)) < 0 or not uia.value:
            return "", False

        # 检查抬起点下控件类型，避免拖拽滚动条/标签页/标题栏触发回退复制
        hit = ctypes.c_void_p(0)
        pt = wintypes.POINT(int(up_x), int(up_y))
        try:
            hr = _com_vtable_fn(uia, 7, ctypes.c_long, wintypes.POINT, ctypes.POINTER(ctypes.c_void_p))(uia, pt, ctypes.byref(hit))
            if hr >= 0 and hit.value:
                ct = ctypes.c_int(0)
                if _com_vtable_fn(hit, 21, ctypes.c_long, ctypes.POINTER(ctypes.c_int))(hit, ctypes.byref(ct)) >= 0:
                    if ct.value in _NON_TEXT_CONTROL_TYPES:
                        return "", True
        finally:
            _com_release(hit)

        focused = ctypes.c_void_p(0)
        try:
            if _com_vtable_fn(uia, 8, ctypes.c_long, ctypes.POINTER(ctypes.c_void_p))(uia, ctypes.byref(focused)) < 0 or not focused.value:
                return "", False

            pat_unk = ctypes.c_void_p(0)
            pat_tp = ctypes.c_void_p(0)
            ranges = ctypes.c_void_p(0)
            try:
                if _com_vtable_fn(focused, 16, ctypes.c_long, ctypes.c_int, ctypes.POINTER(ctypes.c_void_p))(
                    focused, _UIA_TEXT_PATTERN_ID, ctypes.byref(pat_unk)
                ) < 0 or not pat_unk.value:
                    return "", False
                iid_tp = _GUID.from_uuid("32EBA289-3583-42C9-9C59-3B6D9A1E9B6A")
                if _com_vtable_fn(pat_unk, 0, ctypes.c_long, ctypes.POINTER(_GUID), ctypes.POINTER(ctypes.c_void_p))(
                    pat_unk, ctypes.byref(iid_tp), ctypes.byref(pat_tp)
                ) < 0 or not pat_tp.value:
                    return "", False
                if _com_vtable_fn(pat_tp, 5, ctypes.c_long, ctypes.POINTER(ctypes.c_void_p))(pat_tp, ctypes.byref(ranges)) < 0 or not ranges.value:
                    return "", False

                length = ctypes.c_int(0)
                if _com_vtable_fn(ranges, 3, ctypes.c_long, ctypes.POINTER(ctypes.c_int))(ranges, ctypes.byref(length)) < 0 or length.value <= 0:
                    return "", False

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
                                    piece = ctypes.wstring_at(bstr.value, blen)
                                    parts.append(piece)
                                    remaining = max(0, remaining - blen)
                            finally:
                                oleaut32.SysFreeString(bstr)
                    finally:
                        _com_release(rng)
                return "\n".join(parts).strip(), False
            finally:
                _com_release(ranges)
                _com_release(pat_tp)
                _com_release(pat_unk)
        finally:
            _com_release(focused)
    except Exception:
        return "", False
    finally:
        _com_release(uia)
        if com_owned:
            ole32.CoUninitialize()


def _open_clipboard_retry(user32) -> bool:
    for _ in range(6):
        if user32.OpenClipboard(None):
            return True
        time.sleep(0.01)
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
            if _is_non_hglobal_format(fmt):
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


def _send_atomic_ctrl_c(apis) -> bool:
    user32 = apis["user32"]
    ctrl_scan = user32.MapVirtualKeyW(_VK_LCONTROL, _MAPVK_VK_TO_VSC)
    c_scan = user32.MapVirtualKeyW(_VK_C, _MAPVK_VK_TO_VSC)
    arr = (_INPUT * 4)()

    arr[0].type = _INPUT_KEYBOARD
    arr[0].union.ki.wVk = _VK_LCONTROL
    arr[0].union.ki.wScan = ctrl_scan

    arr[1].type = _INPUT_KEYBOARD
    arr[1].union.ki.wVk = _VK_C
    arr[1].union.ki.wScan = c_scan

    arr[2].type = _INPUT_KEYBOARD
    arr[2].union.ki.wVk = _VK_C
    arr[2].union.ki.wScan = c_scan
    arr[2].union.ki.dwFlags = _KEYEVENTF_KEYUP

    arr[3].type = _INPUT_KEYBOARD
    arr[3].union.ki.wVk = _VK_LCONTROL
    arr[3].union.ki.wScan = ctrl_scan
    arr[3].union.ki.dwFlags = _KEYEVENTF_KEYUP

    return int(user32.SendInput(4, arr, ctypes.sizeof(_INPUT))) == 4


def capture_windows_selection(up_x: int, up_y: int) -> str:
    """在真实拖拽或双/三击后安全读取 Windows 选中文本。"""
    apis = _win_apis()
    if not apis:
        return ""
    if _is_key_down(_VK_LBUTTON) or has_blocking_modifier_held() or is_own_or_shell_foreground():
        return ""

    # 1. 首选 UIA 零按键、零剪贴板读取
    text, skip_fallback = _try_read_via_uia(up_x, up_y)
    if text:
        return text
    if skip_fallback:
        return ""

    # 2. 受控回退：仅在无任何物理修饰键按下、且原剪贴板可安全完整备份时执行原子 Ctrl+C
    if has_any_modifier_for_synthetic_copy() or _is_key_down(_VK_LBUTTON):
        return ""
    valid, was_empty, items = _capture_clipboard_snapshot(apis)
    if not valid:
        return ""

    user32 = apis["user32"]
    seq_before = int(user32.GetClipboardSequenceNumber())
    if not _send_atomic_ctrl_c(apis):
        return ""

    changed = False
    for _ in range(8):
        if int(user32.GetClipboardSequenceNumber()) != seq_before:
            changed = True
            break
        time.sleep(0.015)
    if not changed:
        return ""

    if not _open_clipboard_retry(user32):
        return ""
    try:
        copied = _read_unicode_locked(apis)
        _restore_clipboard_locked(apis, was_empty, items)
        return copied.strip()
    finally:
        user32.CloseClipboard()
