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
