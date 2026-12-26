"""检查双应用 5 层架构、命名规范、依赖方向、SDK 边界、平台隔离、桌面安全（D-001）与 OCR 目录同步。"""

from __future__ import annotations

import ast
import posixpath
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

PY_SKIP_DIRS = {".venv", "__pycache__"}
PY_GENERATED = {"mainwindow_ui.py", "icon_rc.py", "resources_rc.py"}
PY_FORBIDDEN_IMPORTS = {
    "PyQt5": "Python 应用已锁定 PySide6 6.12，禁止回退或混入 PyQt5。",
    "requests": "HTTP/SSE 已统一使用 Qt Network，禁止重新引入 requests。",
}
PY_CAPTURE_FILES = {
    "apps/python/desktop/capture.py",
    "apps/python/desktop/portal.py",
}
PY_CAPTURE_FORBIDDEN = {"ocr", "OCR", "engines", "trans_engine", "pytesseract", "PIL"}
PY_SELECTION_FILES = {
    "apps/python/desktop/selection_listener.py",
    "apps/python/desktop/win_selection.py",
}
PY_ALLOWED_TOP_DIRS = {"app", "assets", "core", "desktop", "ui"}
PY_CORE_FORBIDDEN_HEADS = {"ui", "desktop"}

CPP_ALLOWED_LAYERS = {"app", "core", "platform", "ui"}
CPP_WINDOWS_ONLY = {
    "apps/cpp/src/platform/selection/MouseSelectionWin.cpp",
}
CPP_GENERATED_PREFIXES = (
    "apps/cpp/src/platform/selection/wayland/",
)

SNAKE_CASE_RE = re.compile(r"^[a-z][a-z0-9_]*$")
PASCAL_CASE_RE = re.compile(r"^[A-Z][A-Za-z0-9]*$")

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
CPP_LOCAL_INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')
CPP_SPLIT_SENDINPUT_SLEEP_RE = re.compile(
    r"\bSendInput\s*\([^;]*;[^}]*?\b(?:Sleep|sleep_for|msleep)\s*\([^;]*;[^}]*?\bSendInput\s*\(",
    re.DOTALL,
)
CPP_GENERIC_VK_CTRL_RE = re.compile(r"\.wVk\s*=\s*VK_CONTROL\b")
CPP_SYNTHETIC_CTRL_C_RE = re.compile(
    r"(?:\.wVk\s*=\s*(?:'C'|0x43\b|67\b)|\bsendAtomicCopyShortcut\s*\(\s*(?:'C'|0x43\b|67\b))"
)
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


def _check_python_layout_and_naming(root: Path) -> list[str]:
    py_root = root / "apps" / "python"
    if not py_root.is_dir():
        return []
    errors: list[str] = []

    for path in sorted(py_root.rglob("*")):
        rel_parts = path.relative_to(py_root).parts
        if any(part in PY_SKIP_DIRS for part in rel_parts):
            continue
        rel = path.relative_to(root).as_posix()

        if path.is_dir():
            if len(rel_parts) == 1 and rel_parts[0] not in PY_ALLOWED_TOP_DIRS:
                errors.append(
                    f"{rel}: Python 顶层目录须属于 5 层架构（{', '.join(sorted(PY_ALLOWED_TOP_DIRS))}）。"
                )
            if not SNAKE_CASE_RE.match(path.name):
                errors.append(f"{rel}: Python 目录名须使用全小写 snake_case。")
            continue

        if path.suffix.lower() == ".ui":
            errors.append(f"{rel}: 禁止残留废弃 Qt Designer .ui 文件（界面统一由代码构建）。")
        if len(rel_parts) == 1 and path.suffix.lower() in {".svg", ".ico"}:
            errors.append(f"{rel}: 图标资源禁止散落根目录，请放入 apps/python/assets/。")
        if path.suffix == ".py" and path.name not in PY_GENERATED:
            stem = path.stem
            if stem != "__init__" and not SNAKE_CASE_RE.match(stem):
                errors.append(f"{rel}: Python 模块名须遵守 PEP 8 全小写 snake_case（禁止空格、驼峰或大写）。")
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


def _check_python_synthetic_ctrl_c(tree: ast.AST, rel: str) -> list[str]:
    """禁止 Python 划词模块模拟 Ctrl+C（0x43），避免向 Electron/IDE/网页终端发送 SIGINT。"""
    errors: list[str] = []
    for node in ast.walk(tree):
        if isinstance(node, ast.Assign):
            is_vk_c_name = any(
                isinstance(t, ast.Name) and t.id.upper() in {"_VK_C", "VK_C"}
                for t in node.targets
            )
            is_wvk_c_val = (
                any(isinstance(t, ast.Attribute) and t.attr == "wVk" for t in node.targets)
                and isinstance(node.value, ast.Constant)
                and node.value.value == 0x43
            )
            if is_vk_c_name or is_wvk_c_val:
                errors.append(
                    f"{rel}:{node.lineno}: 划词取词禁止模拟 Ctrl+C（会向 Electron/IDE/网页终端发送 SIGINT 杀掉运行中的进程）；"
                    "请仅使用原生选区/UIA 或 Ctrl+Insert。"
                )
    return errors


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
        is_selection = rel in PY_SELECTION_FILES
        is_core = rel.startswith("apps/python/core/")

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
                            "desktop/capture 与 desktop/portal 仅负责取图，OCR 与翻译编排留在 app/screenshot_tool.py。"
                        )
                if is_core and head in PY_CORE_FORBIDDEN_HEADS:
                    errors.append(
                        f"{rel}:{node.lineno}: `core/` 纯业务层禁止反向依赖 `{head}`，请保持单向依赖流。"
                    )
                if is_selection and head == "pyperclip":
                    errors.append(
                        f"{rel}:{node.lineno}: 划词监听禁止使用 `pyperclip`（纯文本恢复会销毁用户剪贴板中的图片/文件/富文本）；"
                        "Windows 请走 UIA + 多格式剪贴板快照，Linux 走原生主选区。"
                    )

        errors.extend(_check_python_modifier_sleep(tree, rel))
        if is_selection:
            errors.extend(_check_python_synthetic_ctrl_c(tree, rel))
    return errors


def _check_cpp_cmake(root: Path) -> list[str]:
    cmake_path = root / "apps" / "cpp" / "CMakeLists.txt"
    if not cmake_path.is_file():
        return []
    errors: list[str] = []
    rel = cmake_path.relative_to(root).as_posix()
    clean_lines: list[str] = []
    for lineno, raw in enumerate(cmake_path.read_text(encoding="utf-8").splitlines(), 1):
        code = _strip_cmake_comment(raw)
        clean_lines.append(code)
        for pattern, reason in CMAKE_FORBIDDEN_PATTERNS:
            if pattern.search(code):
                errors.append(f"{rel}:{lineno}: {reason}")

    cmake_text = "\n".join(clean_lines)
    src_root = root / "apps" / "cpp" / "src"
    if src_root.is_dir():
        for path in sorted(src_root.rglob("*.cpp")):
            sub = path.relative_to(root / "apps" / "cpp").as_posix()
            if sub not in cmake_text:
                errors.append(
                    f"apps/cpp/{sub}: 该 C++ 源文件未登记在 apps/cpp/CMakeLists.txt 中，禁止残留孤立/未构建源码。"
                )
    return errors


def _check_cpp_layout_and_naming(root: Path) -> list[str]:
    cpp_root = root / "apps" / "cpp"
    if not cpp_root.is_dir():
        return []
    errors: list[str] = []

    for path in sorted(cpp_root.rglob("*")):
        rel_parts = path.relative_to(cpp_root).parts
        rel = path.relative_to(root).as_posix()
        if any(rel.startswith(prefix) for prefix in CPP_GENERATED_PREFIXES):
            continue

        if path.is_file() and path.suffix.lower() == ".ui":
            errors.append(f"{rel}: 禁止残留废弃 Qt Designer .ui 文件（界面统一由代码构建）。")
        if path.is_file() and len(rel_parts) == 1 and path.suffix.lower() in {".svg", ".ico"}:
            errors.append(f"{rel}: 图标资源禁止散落根目录，请放入 apps/cpp/assets/。")

        if rel_parts[0] not in {"include", "src"}:
            continue

        sub_parts = rel_parts[1:]
        if not sub_parts:
            continue

        if path.is_dir():
            if len(sub_parts) == 1 and sub_parts[0] not in CPP_ALLOWED_LAYERS:
                errors.append(
                    f"{rel}: C++ {rel_parts[0]}/ 顶层目录须属于 4 层代码域（{', '.join(sorted(CPP_ALLOWED_LAYERS))}）。"
                )
            if not SNAKE_CASE_RE.match(path.name):
                errors.append(f"{rel}: C++ 目录名须使用全小写 snake_case。")
            continue

        if rel_parts[0] == "include":
            if path.suffix.lower() in {".cpp", ".cc", ".c"}:
                errors.append(f"{rel}: `include/` 严禁放置实现文件，请移至对应的 `src/` 镜像目录。")
            elif path.suffix.lower() in {".h", ".hpp"}:
                if len(sub_parts) < 2:
                    errors.append(f"{rel}: 头文件禁止平铺在 include/ 根目录，请归入 app/core/platform/ui 子层。")
                if not PASCAL_CASE_RE.match(path.stem):
                    errors.append(f"{rel}: C++ 头文件须使用 PascalCase 命名。")
        elif rel_parts[0] == "src":
            if path.suffix.lower() in {".h", ".hpp"}:
                errors.append(f"{rel}: 头文件须放入 `include/` 镜像目录，禁止与实现混放在 `src/`（生成协议除外）。")
            elif path.suffix.lower() in {".cpp", ".cc"}:
                if rel != "apps/cpp/src/main.cpp":
                    if len(sub_parts) < 2:
                        errors.append(f"{rel}: 除 src/main.cpp 外，实现文件须归入 app/core/platform/ui 子层。")
                    if not PASCAL_CASE_RE.match(path.stem):
                        errors.append(f"{rel}: C++ 实现文件须使用 PascalCase 命名。")
    return errors


def _strip_cpp_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", "", text)


def _check_cpp_sources(root: Path) -> list[str]:
    cpp_root = root / "apps" / "cpp"
    if not cpp_root.is_dir():
        return []
    errors: list[str] = []
    for path in sorted(cpp_root.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in {".h", ".hpp", ".cpp", ".cc"}:
            continue
        rel = path.relative_to(root).as_posix()
        if any(rel.startswith(prefix) for prefix in CPP_GENERATED_PREFIXES):
            continue
        win_only = rel in CPP_WINDOWS_ONLY
        is_core = rel.startswith(("apps/cpp/include/core/", "apps/cpp/src/core/"))
        is_capture = rel.startswith(("apps/cpp/include/platform/capture/", "apps/cpp/src/platform/capture/"))
        guard_stack: list[bool] = []
        raw_text = path.read_text(encoding="utf-8", errors="replace")

        for lineno, line in enumerate(raw_text.splitlines(), 1):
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
            inc_match = CPP_LOCAL_INCLUDE_RE.match(line)
            if inc_match:
                raw_target = inc_match.group(1).replace("\\", "/")
                candidates = [posixpath.normpath(raw_target)]
                # 同时按当前文件所在 include/src 子目录归一化相对路径（如 ../ui/MainWindow.h）
                rel_to_cpp = path.relative_to(cpp_root).as_posix()
                if rel_to_cpp.startswith(("include/", "src/")):
                    sub_dir = posixpath.dirname(rel_to_cpp.split("/", 1)[1])
                    candidates.append(posixpath.normpath(posixpath.join(sub_dir, raw_target)))
                for target in candidates:
                    if is_core and (target.startswith(("ui/", "platform/")) or "/ui/" in target or "/platform/" in target):
                        errors.append(
                            f"{rel}:{lineno}: `core/` 纯业务层禁止反向包含 `{raw_target}`，请保持单向依赖流。"
                        )
                        break
                    if is_capture and (target.startswith(("core/ocr/", "core/engines/")) or "/core/ocr/" in target or "/core/engines/" in target):
                        errors.append(
                            f"{rel}:{lineno}: 截图取图层禁止依赖 `{raw_target}`。"
                        )
                        break

        stripped = _strip_cpp_comments(raw_text)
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
            if CPP_SYNTHETIC_CTRL_C_RE.search(stripped):
                errors.append(
                    f"{rel}: 划词取词 `SendInput` 禁止模拟 Ctrl+C（会向 Electron/IDE/网页终端发送 SIGINT 杀掉运行中的进程）；"
                    "请仅使用 UIA/MSAA/EM_GETSEL 或 Ctrl+Insert。"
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
    py_path = root / "apps" / "python" / "core" / "ocr" / "backends.py"
    cpp_path = root / "apps" / "cpp" / "src" / "core" / "ocr" / "OcrBackend.cpp"
    if not py_path.is_file() or not cpp_path.is_file():
        return ["双应用目录同时存在时，缺少 OCR 后端目录文件（core/ocr/backends.py 或 src/core/ocr/OcrBackend.cpp）。"]
    errors: list[str] = []
    try:
        py_items = _parse_python_ocr_backends(py_path)
    except ValueError as exc:
        return [f"apps/python/core/ocr/backends.py:1: {exc}"]
    try:
        cpp_items = _parse_cpp_ocr_backends(cpp_path)
    except ValueError as exc:
        return [f"apps/cpp/src/core/ocr/OcrBackend.cpp:1: {exc}"]

    if py_items != cpp_items:
        errors.append(
            "apps/python/core/ocr/backends.py 与 apps/cpp/src/core/ocr/OcrBackend.cpp 的 OCR 后端目录不一致："
            f"Python={py_items}，C++={cpp_items}；双应用须保持相同后端 ID 顺序与 local/remote 属性。"
        )
    return errors


def check_repo(root: Path = ROOT) -> list[str]:
    errors: list[str] = []
    errors.extend(_check_python_layout_and_naming(root))
    errors.extend(_check_python_imports(root))
    errors.extend(_check_cpp_cmake(root))
    errors.extend(_check_cpp_layout_and_naming(root))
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
