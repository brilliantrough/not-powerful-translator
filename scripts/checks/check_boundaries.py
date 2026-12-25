"""检查双应用架构、SDK、平台隔离与 OCR 目录同步边界。"""

from __future__ import annotations

import ast
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

PY_SKIP_DIRS = {".venv", "__pycache__"}
PY_GENERATED = {"mainwindow_ui.py", "icon_rc.py"}
PY_FORBIDDEN_IMPORTS = {
    "PyQt5": "Python 应用已锁定 PySide6 6.12，禁止回退或混入 PyQt5。",
    "requests": "HTTP/SSE 已统一使用 Qt Network，禁止重新引入 requests。",
}
PY_CAPTURE_FILES = {
    "apps/python/utils/sst/capture.py",
    "apps/python/utils/sst/portal.py",
}
PY_CAPTURE_FORBIDDEN = {"OCR", "trans_engine", "pytesseract", "PIL"}

CPP_WINDOWS_ONLY = {
    "apps/cpp/src/mouse_selection/MouseSelection.cpp",
    "apps/cpp/include/mouse_selection/EncodeConvert.h",
    "apps/cpp/src/mouse_selection/EncodeConvert.cpp",
}
CPP_LEGACY_UNBUILT_PREFIXES = (
    "apps/cpp/src/ScreenShot/ScreenShot_main/",
    "apps/cpp/src/TransEngine/test/",
)
CPP_LEGACY_UNBUILT_FILES = {
    "apps/cpp/src/mouse_selection/ms-main.cpp",
}
CMAKE_FORBIDDEN_PATTERNS = (
    (re.compile(r"\b(?:cpr|libcurl|CURL)\b", re.IGNORECASE), "C++ 网络层已迁移到 Qt6::Network，禁止重新引入 CPR/libcurl。"),
    (re.compile(r"(?:/home/|/Users/|(?<![A-Za-z0-9_])[A-Za-z]:[/\\])"), "CMakeLists.txt 禁止硬编码本机绝对路径，请使用 CMAKE_PREFIX_PATH 或系统查找。"),
)
CPP_WIN_GUARD_RE = re.compile(
    r"^\s*#\s*(?:ifdef\s+(?:_WIN32|WIN32|Q_OS_WIN(?:32)?)\b|if\b(?!.*!\s*defined\s*\(\s*(?:_WIN32|WIN32|Q_OS_WIN(?:32)?)\s*\)).*\bdefined\s*\(\s*(?:_WIN32|WIN32|Q_OS_WIN(?:32)?)\s*\))"
)
CPP_IF_RE = re.compile(r"^\s*#\s*if(?:def|ndef)?\b")
CPP_ELSE_RE = re.compile(r"^\s*#\s*(?:else|elif)\b")
CPP_ENDIF_RE = re.compile(r"^\s*#\s*endif\b")
CPP_WIN_INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]windows\.h[>"]', re.IGNORECASE)
CPP_FORBIDDEN_INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"](?:cpr|curl)/', re.IGNORECASE)
CPP_SPLIT_SENDINPUT_SLEEP_RE = re.compile(
    r"\bSendInput\s*\([^;]*;[^}]*?\b(?:Sleep|sleep_for|msleep)\s*\([^;]*;[^}]*?\bSendInput\s*\(",
    re.DOTALL,
)
CPP_GENERIC_VK_CTRL_RE = re.compile(r"\.wVk\s*=\s*VK_CONTROL\b")
CPP_GETKEYSTATE_LBUTTON_RE = re.compile(r"\bGetKeyState\s*\(\s*VK_LBUTTON\s*\)")
PY_MODIFIER_KEYS = {
    "ctrl", "ctrl_l", "ctrl_r",
    "alt", "alt_l", "alt_r", "alt_gr",
    "shift", "shift_l", "shift_r",
    "cmd", "cmd_l", "cmd_r",
}


def _strip_cmake_comment(line: str) -> str:
    in_quote = False
    escaped = False
    for idx, ch in enumerate(line):
        if escaped:
            escaped = False
            continue
        if ch == "\\" and in_quote:
            escaped = True
        elif ch == '"':
            in_quote = not in_quote
        elif ch == "#" and not in_quote:
            return line[:idx]
    return line


def _iter_python_files(root: Path):
    py_root = root / "apps" / "python"
    if not py_root.is_dir():
        return
    for path in sorted(py_root.rglob("*.py")):
        if any(part in PY_SKIP_DIRS for part in path.parts):
            continue
        if path.name in PY_GENERATED:
            continue
        yield path


def _check_python_imports(root: Path) -> list[str]:
    errors: list[str] = []
    for path in _iter_python_files(root):
        rel = path.relative_to(root).as_posix()
        try:
            tree = ast.parse(path.read_text(encoding="utf-8"), filename=rel)
        except SyntaxError as exc:
            errors.append(f"{rel}:{exc.lineno or 1}: Python 语法错误（{exc.msg}）")
            continue

        is_capture = rel in PY_CAPTURE_FILES
        for node in ast.walk(tree):
            modules: list[str] = []
            if isinstance(node, ast.Import):
                modules = [alias.name for alias in node.names]
            elif isinstance(node, ast.ImportFrom):
                if node.module:
                    modules.append(node.module)
                if node.level > 0:
                    modules.extend(alias.name for alias in node.names if alias.name != "*")
            else:
                continue

            for mod in modules:
                parts = [p for p in mod.split(".") if p]
                if not parts:
                    continue
                head = parts[0]
                if head in PY_FORBIDDEN_IMPORTS:
                    errors.append(f"{rel}:{node.lineno}: 禁止导入 `{head}` — {PY_FORBIDDEN_IMPORTS[head]}")
                if is_capture:
                    hit = next((p for p in parts if p in PY_CAPTURE_FORBIDDEN), None)
                    if hit:
                        errors.append(
                            f"{rel}:{node.lineno}: 截图层禁止依赖 `{hit}`；"
                            "capture/portal 仅负责取图，OCR 与翻译编排留在 Screenshot.py / OCR/。"
                        )
                if rel == "apps/python/mouse_listen.py" and head == "pyperclip":
                    errors.append(
                        f"{rel}:{node.lineno}: 划词监听禁止使用 `pyperclip`（纯文本恢复会销毁用户剪贴板中的图片/文件/富文本）；"
                        "Windows 请走 UIA + 多格式剪贴板快照，Linux 走原生主选区。"
                    )

        errors.extend(_check_python_modifier_sleep(tree, rel))
    return errors


def _call_name(node: ast.Call) -> str:
    if isinstance(node.func, ast.Name):
        return node.func.id
    if isinstance(node.func, ast.Attribute):
        return node.func.attr
    return ""


def _modifier_arg_name(call: ast.Call) -> str | None:
    if not call.args:
        return None
    arg = call.args[0]
    if isinstance(arg, ast.Attribute) and isinstance(arg.value, ast.Name) and arg.value.id == "Key":
        if arg.attr in PY_MODIFIER_KEYS:
            return arg.attr
    return None


def _scan_stmts_for_modifier_sleep(stmts: list[ast.stmt], rel: str, held: set[str], errors: list[str]) -> None:
    for stmt in stmts:
        if isinstance(stmt, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
            continue
        if isinstance(stmt, ast.Expr) and isinstance(stmt.value, ast.Call):
            name = _call_name(stmt.value)
            mod = _modifier_arg_name(stmt.value)
            if name == "press" and mod:
                held.add(mod)
            elif name == "release" and mod:
                held.discard(mod)
            elif name in {"sleep", "msleep"} and held:
                errors.append(
                    f"{rel}:{stmt.lineno}: 禁止在按住修饰键（{', '.join(sorted(held))}）期间调用 `{name}()`；"
                    "这会造成宿主按键粘连（如滚轮触发浏览器缩放），请改用无按键原生接口或单次原子 SendInput。"
                )
        if isinstance(stmt, (ast.With, ast.AsyncWith)):
            with_held = set(held)
            for item in stmt.items:
                if isinstance(item.context_expr, ast.Call) and _call_name(item.context_expr) == "pressed":
                    mod = _modifier_arg_name(item.context_expr)
                    if mod:
                        with_held.add(mod)
            _scan_stmts_for_modifier_sleep(stmt.body, rel, with_held, errors)
            continue
        for attr in ("body", "orelse", "finalbody"):
            sub = getattr(stmt, attr, None)
            if isinstance(sub, list) and sub and all(isinstance(x, ast.stmt) for x in sub):
                _scan_stmts_for_modifier_sleep(sub, rel, set(held), errors)
        if isinstance(stmt, ast.Try):
            for handler in stmt.handlers:
                _scan_stmts_for_modifier_sleep(handler.body, rel, set(held), errors)


def _check_python_modifier_sleep(tree: ast.AST, rel: str) -> list[str]:
    errors: list[str] = []
    for node in ast.walk(tree):
        if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)):
            _scan_stmts_for_modifier_sleep(node.body, rel, set(), errors)
    return errors


def _check_cpp_cmake(root: Path) -> list[str]:
    cmake_path = root / "apps" / "cpp" / "CMakeLists.txt"
    if not cmake_path.is_file():
        return []
    errors: list[str] = []
    rel = cmake_path.relative_to(root).as_posix()
    for lineno, raw in enumerate(cmake_path.read_text(encoding="utf-8").splitlines(), 1):
        code = _strip_cmake_comment(raw)
        for pattern, reason in CMAKE_FORBIDDEN_PATTERNS:
            if pattern.search(code):
                errors.append(f"{rel}:{lineno}: {reason}")
    return errors


def _check_cpp_sources(root: Path) -> list[str]:
    cpp_root = root / "apps" / "cpp"
    if not cpp_root.is_dir():
        return []
    errors: list[str] = []
    for path in sorted(cpp_root.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in {".h", ".hpp", ".cpp", ".cc"}:
            continue
        rel = path.relative_to(root).as_posix()
        if rel in CPP_LEGACY_UNBUILT_FILES or rel.startswith(CPP_LEGACY_UNBUILT_PREFIXES):
            continue
        win_only = rel in CPP_WINDOWS_ONLY
        guard_stack: list[bool] = []
        for lineno, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            if CPP_IF_RE.match(line):
                guard_stack.append(bool(CPP_WIN_GUARD_RE.match(line)))
            elif CPP_ELSE_RE.match(line) and guard_stack:
                guard_stack[-1] = bool(CPP_WIN_GUARD_RE.match(line))
            elif CPP_ENDIF_RE.match(line) and guard_stack:
                guard_stack.pop()

            if CPP_FORBIDDEN_INCLUDE_RE.search(line):
                errors.append(
                    f"{rel}:{lineno}: 禁止包含 CPR/libcurl 头文件，C++ 网络层须使用 Qt Network。"
                )
            if not win_only and CPP_WIN_INCLUDE_RE.search(line) and not any(guard_stack):
                errors.append(
                    f"{rel}:{lineno}: 跨平台 C++ 文件禁止无条件包含 `<Windows.h>`；"
                    "请移至 CMake `if(WIN32)` 专用源文件或放入 `#ifdef Q_OS_WIN` 分支。"
                )

        stripped = _strip_cpp_comments(path.read_text(encoding="utf-8", errors="replace"))
        if CPP_GETKEYSTATE_LBUTTON_RE.search(stripped):
            errors.append(
                f"{rel}: 禁止使用线程局部 `GetKeyState(VK_LBUTTON)` 检测全局划词状态；"
                "请使用 `WH_MOUSE_LL` 钩子或 `GetAsyncKeyState`。"
            )
        if re.search(r"\bOpenClipboard\s*\(", stripped) and not re.search(r"\bCloseClipboard\s*\(", stripped):
            errors.append(f"{rel}: 调用 `OpenClipboard` 必须配对调用 `CloseClipboard`（建议使用 RAII 守卫）。")
        if re.search(r"\bSendInput\s*\(", stripped):
            if CPP_SPLIT_SENDINPUT_SLEEP_RE.search(stripped):
                errors.append(
                    f"{rel}: 禁止在拆分的两段 `SendInput` 之间插入 `Sleep`/`sleep_for` 滞留修饰键；"
                    "请合并为单次原子 `SendInput`（先松功能键、再松 `VK_LCONTROL`）。"
                )
            if CPP_GENERIC_VK_CTRL_RE.search(stripped):
                errors.append(
                    f"{rel}: `SendInput` 禁止使用通用 `VK_CONTROL`；"
                    "请显式使用带扫描码的 `VK_LCONTROL` / `VK_RCONTROL` 并在同一次原子提交中释放。"
                )
            if re.search(r"\b(?:OpenClipboard|GetClipboardData)\s*\(", stripped):
                if not (
                    re.search(r"\bEnumClipboardFormats\s*\(", stripped)
                    and re.search(r"\bSetClipboardData\s*\(", stripped)
                ):
                    errors.append(
                        f"{rel}: 通过 `SendInput` 模拟复制读取剪贴板时，必须使用 `EnumClipboardFormats` + `SetClipboardData` 完整备份并恢复用户原有剪贴板。"
                    )
    return errors


def _parse_python_ocr_backends(path: Path) -> list[tuple[str, bool]]:
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    for node in tree.body:
        if not isinstance(node, ast.Assign):
            continue
        if not any(isinstance(t, ast.Name) and t.id == "BACKENDS" for t in node.targets):
            continue
        if not isinstance(node.value, ast.Dict):
            raise ValueError("BACKENDS 必须是字典字面量")
        result: list[tuple[str, bool]] = []
        for key_node, val_node in zip(node.value.keys, node.value.values):
            if not (isinstance(key_node, ast.Constant) and isinstance(key_node.value, str)):
                raise ValueError("BACKENDS 键必须是字符串字面量")
            if not isinstance(val_node, ast.Call):
                raise ValueError(f"BACKENDS[{key_node.value!r}] 必须是 BackendInfo(...) 调用")
            remote_node = None
            if len(val_node.args) >= 2:
                remote_node = val_node.args[1]
            else:
                for kw in val_node.keywords:
                    if kw.arg == "remote":
                        remote_node = kw.value
                        break
            if not (isinstance(remote_node, ast.Constant) and isinstance(remote_node.value, bool)):
                raise ValueError(f"BACKENDS[{key_node.value!r}] 缺少布尔 remote 字段")
            result.append((key_node.value, remote_node.value))
        return result
    raise ValueError("未找到 BACKENDS 定义")


def _strip_cpp_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", "", text)


def _parse_cpp_ocr_backends(path: Path) -> list[tuple[str, bool]]:
    text = _strip_cpp_comments(path.read_text(encoding="utf-8"))
    match = re.search(r"items\s*=\s*\{(.*?)\};", text, flags=re.DOTALL)
    if not match:
        raise ValueError("未找到 Ocr::backends() 的 items 初始化列表")
    body = match.group(1)
    entries = re.findall(
        r'\{\s*"([^"]+)"\s*,\s*"[^"]*"\s*,\s*(true|false)\s*,\s*(?:true|false)\s*,',
        body,
    )
    if not entries:
        raise ValueError("未能解析 Ocr::backends() 中的 BackendInfo 条目")
    return [(backend_id, remote == "true") for backend_id, remote in entries]


def _check_ocr_catalog_parity(root: Path) -> list[str]:
    if not (root / "apps" / "python").is_dir() or not (root / "apps" / "cpp").is_dir():
        return []
    py_path = root / "apps" / "python" / "utils" / "sst" / "OCR" / "backends.py"
    cpp_path = root / "apps" / "cpp" / "src" / "Ocr" / "OcrBackend.cpp"
    if not py_path.is_file() or not cpp_path.is_file():
        return ["双应用目录同时存在时，缺少 OCR 后端目录文件（backends.py 或 OcrBackend.cpp）。"]
    errors: list[str] = []
    try:
        py_items = _parse_python_ocr_backends(py_path)
    except ValueError as exc:
        return [f"apps/python/utils/sst/OCR/backends.py:1: {exc}"]
    try:
        cpp_items = _parse_cpp_ocr_backends(cpp_path)
    except ValueError as exc:
        return [f"apps/cpp/src/Ocr/OcrBackend.cpp:1: {exc}"]

    if py_items != cpp_items:
        errors.append(
            "apps/python/utils/sst/OCR/backends.py 与 apps/cpp/src/Ocr/OcrBackend.cpp 的 OCR 后端目录不一致："
            f"Python={py_items}，C++={cpp_items}；双应用须保持相同后端 ID 顺序与 local/remote 属性。"
        )
    return errors


def check_repo(root: Path = ROOT) -> list[str]:
    errors: list[str] = []
    errors.extend(_check_python_imports(root))
    errors.extend(_check_cpp_cmake(root))
    errors.extend(_check_cpp_sources(root))
    errors.extend(_check_ocr_catalog_parity(root))
    return errors


def main() -> int:
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT
    errors = check_repo(root)
    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
