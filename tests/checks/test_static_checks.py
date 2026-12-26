"""静态检查器的合法例、违规例与例外回归测试。"""

from __future__ import annotations

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts" / "checks"))

import check_boundaries  # noqa: E402
import check_repo_hygiene  # noqa: E402


def _write(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")


class BoundaryCheckerTests(unittest.TestCase):
    def test_real_repo_passes(self) -> None:
        self.assertEqual(check_boundaries.check_repo(ROOT), [])

    def test_rejects_pyqt5_and_requests_imports(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(root / "apps/python/ui/bad_ui.py", "from PyQt5.QtWidgets import QWidget\n")
            _write(root / "apps/python/core/bad_http.py", "import requests\n")
            errors = check_boundaries.check_repo(root)
            self.assertTrue(any("PyQt5" in e for e in errors), errors)
            self.assertTrue(any("requests" in e for e in errors), errors)

    def test_skips_generated_python_files(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(root / "apps/python/assets/resources_rc.py", "from PyQt5 import QtCore\nimport requests\n")
            self.assertEqual(check_boundaries.check_repo(root), [])

    def test_rejects_capture_coupling_and_core_reverse_dependencies(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(root / "apps/python/desktop/capture.py", "from core.ocr import backends\n")
            _write(root / "apps/python/desktop/portal.py", "from core.engines import network\n")
            _write(root / "apps/python/core/bad_core.py", "from ui.theme import make_ui_font\n")
            errors = check_boundaries.check_repo(root)
            self.assertEqual(len(errors), 3, errors)

    def test_rejects_cmake_cpr_hardcoded_paths_and_orphan_cpp(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(
                root / "apps/cpp/CMakeLists.txt",
                '# /home/ok/in/comment\n'
                'GIT_REPOSITORY https://github.com/nlohmann/json.git\n'
                'set(CMAKE_PREFIX_PATH "/home/user/Qt")\n'
                'set(QT_WIN "C:/Qt/6.12.0/msvc2022_64")\n'
                'find_package(cpr REQUIRED)\n',
            )
            _write(root / "apps/cpp/src/core/OrphanUnit.cpp", "void orphan() {}\n")
            errors = check_boundaries.check_repo(root)
            self.assertEqual(len(errors), 4, errors)
            self.assertTrue(any("OrphanUnit.cpp" in e for e in errors), errors)

    def test_cpp_windows_header_guard_and_windows_only_exception(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(
                root / "apps/cpp/CMakeLists.txt",
                "add_executable(app src/platform/capture/ScreenCapture.cpp src/core/engines/BaiduEngine.cpp "
                "src/app/Settings.cpp src/platform/selection/MouseSelectionWin.cpp)\n",
            )
            _write(root / "apps/cpp/src/platform/capture/ScreenCapture.cpp", "#include <Windows.h>\n")
            _write(
                root / "apps/cpp/src/core/engines/BaiduEngine.cpp",
                "#if !defined(_WIN32)\n#include <Windows.h>\n#endif\n",
            )
            _write(
                root / "apps/cpp/src/app/Settings.cpp",
                "#ifdef Q_OS_WIN\n#include <Windows.h>\n#endif\n",
            )
            _write(root / "apps/cpp/src/platform/selection/MouseSelectionWin.cpp", "#include <Windows.h>\n")
            errors = check_boundaries.check_repo(root)
            self.assertEqual(len(errors), 2, errors)
            self.assertTrue(any("ScreenCapture.cpp:1" in e for e in errors), errors)
            self.assertTrue(any("BaiduEngine.cpp:2" in e for e in errors), errors)

    def test_enforces_5_layer_naming_dual_tree_and_dependency_direction(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(root / "apps/cpp/CMakeLists.txt", "add_executable(app src/core/bad_name.cpp src/core/BadBypass.cpp)\n")
            _write(root / "apps/cpp/include/app/WrongImpl.cpp", "void x() {}\n")
            _write(root / "apps/cpp/src/core/bad_name.cpp", '#include "ui/MainWindow.h"\n')
            _write(
                root / "apps/cpp/src/core/BadBypass.cpp",
                '#include "../ui/MainWindow.h"\n#include <platform/GlobalHotkey.h>\n',
            )
            _write(root / "apps/cpp/mainwindow.ui", "<ui/>\n")
            _write(root / "apps/python/ui/BadCamel.py", "x = 1\n")
            _write(root / "apps/python/misc/foo.py", "x = 1\n")
            errors = check_boundaries.check_repo(root)
            self.assertTrue(any("WrongImpl.cpp" in e and "include/" in e for e in errors), errors)
            self.assertTrue(any("bad_name.cpp" in e and "PascalCase" in e for e in errors), errors)
            self.assertTrue(any("bad_name.cpp" in e and "ui/MainWindow.h" in e for e in errors), errors)
            self.assertTrue(any("BadBypass.cpp:1" in e and "../ui/MainWindow.h" in e for e in errors), errors)
            self.assertTrue(any("BadBypass.cpp:2" in e and "platform/GlobalHotkey.h" in e for e in errors), errors)
            self.assertTrue(any("mainwindow.ui" in e for e in errors), errors)
            self.assertTrue(any("BadCamel.py" in e and "snake_case" in e for e in errors), errors)
            self.assertTrue(any("apps/python/misc" in e and "5 层架构" in e for e in errors), errors)

    def test_detects_ocr_catalog_drift(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(
                root / "apps/python/core/ocr/backends.py",
                'BACKENDS = {"tesseract": BackendInfo("Tesseract", False, True, "")}\n',
            )
            _write(root / "apps/cpp/CMakeLists.txt", "add_executable(app src/core/ocr/OcrBackend.cpp)\n")
            _write(
                root / "apps/cpp/src/core/ocr/OcrBackend.cpp",
                'const QList<BackendInfo> &backends() {\n'
                '  static const QList<BackendInfo> items = {\n'
                '    {"tesseract", "Tesseract", true, false, ""},\n'
                '  };\n'
                '  return items;\n'
                '}\n',
            )
            errors = check_boundaries.check_repo(root)
            self.assertEqual(len(errors), 1, errors)
            self.assertIn("OCR 后端目录不一致", errors[0])

    def test_rejects_desktop_hostile_ctrl_sleep_and_clipboard_clobber(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(root / "apps/cpp/CMakeLists.txt", "add_executable(app src/platform/selection/MouseSelectionWin.cpp)\n")
            _write(
                root / "apps/cpp/src/platform/selection/MouseSelectionWin.cpp",
                "#include <Windows.h>\n"
                "void bad() {\n"
                "  if (GetKeyState(VK_LBUTTON) & 0x8000) {}\n"
                "  INPUT inputs[2] = {};\n"
                "  inputs[0].ki.wVk = VK_CONTROL;\n"
                "  inputs[1].ki.wVk = 'C';\n"
                "  SendInput(2, inputs, sizeof(INPUT));\n"
                "  Sleep(100);\n"
                "  SendInput(2, inputs, sizeof(INPUT));\n"
                "  if (OpenClipboard(nullptr)) { GetClipboardData(CF_UNICODETEXT); CloseClipboard(); }\n"
                "}\n",
            )
            _write(
                root / "apps/python/desktop/selection_listener.py",
                "import time\n"
                "from pyperclip import copy, paste\n"
                "def bad(kb, Key):\n"
                "    kb.press(Key.ctrl)\n"
                "    time.sleep(0.1)\n"
                "    kb.release(Key.ctrl)\n"
                "def bad_ctx(kb, Key):\n"
                "    with kb.pressed(Key.ctrl):\n"
                "        time.sleep(0.05)\n",
            )
            _write(
                root / "apps/python/desktop/win_selection.py",
                "_VK_C = 0x43\n",
            )
            errors = check_boundaries.check_repo(root)
            self.assertTrue(any("GetKeyState(VK_LBUTTON)" in e for e in errors), errors)
            self.assertTrue(any("Sleep" in e and "SendInput" in e for e in errors), errors)
            self.assertTrue(any("VK_CONTROL" in e for e in errors), errors)
            self.assertTrue(any("Ctrl+C" in e and "MouseSelectionWin.cpp" in e for e in errors), errors)
            self.assertTrue(any("Ctrl+C" in e and "win_selection.py" in e for e in errors), errors)
            self.assertTrue(any("EnumClipboardFormats" in e for e in errors), errors)
            self.assertTrue(any("pyperclip" in e for e in errors), errors)
            self.assertEqual(sum(1 for e in errors if "按住修饰键" in e), 2, errors)

    def test_accepts_atomic_sendinput_and_clipboard_restore(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            _write(root / "apps/cpp/CMakeLists.txt", "add_executable(app src/platform/selection/MouseSelectionWin.cpp)\n")
            _write(
                root / "apps/cpp/src/platform/selection/MouseSelectionWin.cpp",
                "#include <Windows.h>\n"
                "void good() {\n"
                "  if (GetAsyncKeyState(VK_CONTROL) & 0x8000) return;\n"
                "  INPUT inputs[4] = {};\n"
                "  inputs[0].ki.wVk = VK_LCONTROL;\n"
                "  inputs[1].ki.wVk = VK_INSERT;\n"
                "  inputs[2].ki.wVk = VK_INSERT; inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;\n"
                "  inputs[3].ki.wVk = VK_LCONTROL; inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;\n"
                "  SendInput(4, inputs, sizeof(INPUT));\n"
                "  if (OpenClipboard(nullptr)) {\n"
                "    EnumClipboardFormats(0);\n"
                "    SetClipboardData(CF_UNICODETEXT, nullptr);\n"
                "    CloseClipboard();\n"
                "  }\n"
                "}\n",
            )
            self.assertEqual(check_boundaries.check_repo(root), [])


class RepoHygieneCheckerTests(unittest.TestCase):
    def test_real_repo_passes(self) -> None:
        self.assertEqual(check_repo_hygiene.check_repo(ROOT), [])

    def test_rejects_forbidden_indexed_files_and_bad_symlinks(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            subprocess.run(["git", "init", "-q"], cwd=root, check=True)
            _write(root / "README.md", "# ok\n")
            _write(root / "settings.json", "{}\n")
            _write(root / "AGENTS.md", "local\n")
            _write(root / "docs/note.sdoc", "local\n")
            _write(root / "apps/python/assets/resources_rc.py", "# generated\n")
            subprocess.run(
                ["git", "add", "-f", "README.md", "settings.json", "AGENTS.md", "docs/note.sdoc", "apps/python/assets/resources_rc.py"],
                cwd=root,
                check=True,
            )
            (root / "broken_link").symlink_to(root / "does_not_exist")
            with tempfile.TemporaryDirectory() as outside:
                outside_file = Path(outside) / "ext.txt"
                outside_file.write_text("x", encoding="utf-8")
                (root / "escape_link").symlink_to(outside_file)
                errors = check_repo_hygiene.check_repo(root)

            self.assertTrue(any("settings.json" in e for e in errors), errors)
            self.assertTrue(any("AGENTS.md" in e for e in errors), errors)
            self.assertTrue(any("docs/note.sdoc" in e for e in errors), errors)
            self.assertTrue(any("resources_rc.py" in e for e in errors), errors)
            self.assertTrue(any("broken_link" in e for e in errors), errors)
            self.assertTrue(any("escape_link" in e for e in errors), errors)
            self.assertFalse(any("README.md" in e for e in errors), errors)


if __name__ == "__main__":
    unittest.main()
