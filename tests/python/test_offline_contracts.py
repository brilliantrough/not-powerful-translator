"""Python 应用核心离线契约回归测试（不访问公网或真实桌面）。"""

from __future__ import annotations

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "apps" / "python"))

from PySide6.QtCore import QCoreApplication  # noqa: E402

from menu.settings_manager import SettingsManager  # noqa: E402
from utils.sst.OCR.backends import BACKENDS, recognize_text  # noqa: E402
from utils.trans_engine.chatgpt_trans import ChatGPT  # noqa: E402
from utils.trans_engine.network import SSEDecoder  # noqa: E402


class SettingsAndUrlContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._app = QCoreApplication.instance() or QCoreApplication([])

    def test_openai_base_url_precedence_and_no_auto_v1(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            cfg = Path(tmp) / "settings.json"
            cfg.write_text(
                json.dumps(
                    {
                        "service_settings": {
                            "OPENAI_BASE_URL": "",
                            "OPENAI_API_BASE": "https://legacy.example.com/custom?api=1",
                            "OPENAI_API_KEY": "sk-test-keep",
                        },
                        "custom_unknown": {"keep": 123},
                    }
                ),
                encoding="utf-8",
            )
            env = {
                "OPENAI_BASE_URL": "https://env-new.example.com/prefix/",
                "OPENAI_API_BASE": "https://env-old.example.com/old",
            }
            with mock.patch.dict(os.environ, env, clear=False):
                mgr = SettingsManager(str(cfg))
                # 新环境变量优先于旧配置字段
                self.assertEqual(mgr.get_openai_base_url(), "https://env-new.example.com/prefix/")
                # 不自动补 /v1，只追加 /chat/completions
                engine = ChatGPT(api_base=mgr.get_openai_base_url(), api_key="sk-test-keep")
                self.assertEqual(engine.url, "https://env-new.example.com/prefix/chat/completions")

            with mock.patch.dict(os.environ, {"OPENAI_BASE_URL": "", "OPENAI_API_BASE": ""}, clear=False):
                # 无新配置和新环境变量时，回退到旧配置字段并保留查询参数
                self.assertEqual(mgr.get_openai_base_url(), "https://legacy.example.com/custom?api=1")
                engine = ChatGPT(api_base=mgr.get_openai_base_url(), api_key="sk-test-keep")
                self.assertEqual(engine.url, "https://legacy.example.com/custom/chat/completions?api=1")

            # 保存设置时保留既有密钥与未知字段
            mgr.set_setting("ocr_settings", "backend", "tesseract")
            mgr.save_settings()
            reloaded = json.loads(cfg.read_text(encoding="utf-8"))
            self.assertEqual(reloaded["service_settings"]["OPENAI_API_KEY"], "sk-test-keep")
            self.assertEqual(reloaded["custom_unknown"], {"keep": 123})


class SSEDecoderContractTests(unittest.TestCase):
    def test_splits_utf8_crlf_and_multiline_events(self) -> None:
        decoder = SSEDecoder()
        chinese = "你好世界".encode("utf-8")
        # 故意把 UTF-8 中文拆跨两个分片，并混用 BOM / CRLF / 多行 data
        part1 = b"\xef\xbb\xbfdata: " + chinese[:4]
        part2 = chinese[4:] + b"\r\ndata: line2\r\n\r\ndata: [DONE]\n\n"
        self.assertEqual(decoder.feed(part1), [])
        self.assertEqual(decoder.feed(part2), ["你好世界\nline2", "[DONE]"])


class OcrBackendContractTests(unittest.TestCase):
    def test_reserved_and_unknown_backends_fail_explicitly(self) -> None:
        for backend_id, info in BACKENDS.items():
            if not info.implemented:
                with self.assertRaises(NotImplementedError):
                    recognize_text("nonexistent.png", backend=backend_id)
        with self.assertRaises(ValueError):
            recognize_text("nonexistent.png", backend="nonexistent_backend")


if __name__ == "__main__":
    unittest.main()
