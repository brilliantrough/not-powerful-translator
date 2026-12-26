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

from PySide6.QtCore import Qt  # noqa: E402
from PySide6.QtGui import QKeyEvent  # noqa: E402
from PySide6.QtWidgets import QApplication  # noqa: E402

from app.settings_store import SettingsManager  # noqa: E402
from core.dict_engine import (  # noqa: E402
    DictEntry,
    DictSense,
    format_entry_plain_text,
    parse_hotkey_to_pynput,
    parse_youdao_response,
    parse_youdao_suggest,
)
from core.engines.network import SSEDecoder  # noqa: E402
from core.engines.openai import ChatGPT  # noqa: E402
from core.ocr.backends import BACKENDS, recognize_text  # noqa: E402
from ui.dict_panel import DictPanel, render_dict_card_html  # noqa: E402


class SettingsAndUrlContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._app = QApplication.instance() or QApplication([])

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


class DictEngineAndPanelContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._app = QApplication.instance() or QApplication([])

    def test_parse_youdao_english_chinese_and_miss(self) -> None:
        en_payload = {
            "ec": {
                "exam_type": ["TOEFL", "GRE"],
                "word": {
                    "return-phrase": "ephemeral",
                    "usphone": "ɪˈfemərəl",
                    "ukphone": "ɪˈfemərəl",
                    "trs": [{"pos": "adj.", "tran": "短暂的"}],
                    "wfs": [{"wf": {"name": "比较级", "value": "more ephemeral"}}],
                },
            },
            "blng_sents_part": {
                "sentence-pair": [
                    {"sentence": "<b>Ephemeral</b> joy.", "sentence-translation": "短暂的快乐。"}
                ]
            },
        }
        entry = parse_youdao_response("ephemeral", en_payload)
        self.assertTrue(entry.found)
        self.assertEqual(entry.headword, "ephemeral")
        self.assertEqual(entry.us_phone, "ɪˈfemərəl")
        self.assertEqual(entry.exam_tags, ("TOEFL", "GRE"))
        self.assertEqual(entry.senses, (DictSense("adj.", "短暂的"),))
        self.assertEqual(entry.word_forms, ("比较级: more ephemeral",))
        self.assertEqual(entry.examples[0].en, "Ephemeral joy.")

        zh_payload = {
            "ce": {
                "word": {
                    "return-phrase": "苹果",
                    "trs": [{"#text": "apple", "#tran": "苹果；苹果树"}, {"#text": "malus"}],
                }
            }
        }
        zh_entry = parse_youdao_response("苹果", zh_payload)
        self.assertTrue(zh_entry.found)
        self.assertEqual(zh_entry.senses[0], DictSense("apple", "苹果；苹果树"))
        self.assertEqual(zh_entry.senses[1], DictSense("", "malus"))

        miss = parse_youdao_response("xyznotaword", {"input": "xyznotaword", "meta": {}})
        self.assertFalse(miss.found)

        # 畸形/null 嵌套字段不应抛 AttributeError/TypeError
        malformed = {
            "ec": None,
            "ce": {"word": None},
            "phrs": {"phrs": [None, {"phr": {"headword": {"l": None}, "trs": [{"tr": {"l": None}}]}}]},
            "blng_sents_part": {"sentence-pair": None},
            "web_trans": {"web-translation": [{"trans": None}]},
        }
        self.assertFalse(parse_youdao_response("broken", malformed).found)
        self.assertEqual(parse_youdao_suggest({"data": None}), [])

        suggest = parse_youdao_suggest(
            {"data": {"entries": [{"entry": "ephemeral", "explain": "adj. 短暂的"}]}}
        )
        self.assertEqual(suggest, [("ephemeral", "adj. 短暂的")])

    def test_parse_hotkey_and_html_escaping(self) -> None:
        self.assertEqual(parse_hotkey_to_pynput("Alt+D"), "<alt>+d")
        self.assertEqual(parse_hotkey_to_pynput("Ctrl+Shift+Space"), "<ctrl>+<shift>+<space>")
        self.assertEqual(parse_hotkey_to_pynput("Alt+Ctrl+D"), parse_hotkey_to_pynput("Ctrl+Alt+D"))
        self.assertEqual(parse_hotkey_to_pynput("D", default="<alt>+d"), "<alt>+d")

        entry = DictEntry(
            query="<script>",
            headword="<script>",
            senses=(DictSense("n.", "<b>test</b>"),),
            found=True,
        )
        rendered = render_dict_card_html(entry)
        self.assertNotIn("<script>", rendered)
        self.assertIn("&lt;script&gt;", rendered)
        self.assertIn("<script>", format_entry_plain_text(entry))

    def test_dict_panel_offscreen_summon_race_and_esc_dismiss(self) -> None:
        class _FakeReq:
            def __init__(self):
                self.canceled = False

            def cancel(self):
                self.canceled = True

        with tempfile.TemporaryDirectory() as tmp:
            cfg = Path(tmp) / "settings.json"
            mgr = SettingsManager(str(cfg))
            panel = DictPanel(mgr)
            try:
                panel.summon()
                self.assertTrue(panel.isVisible())
                # 手动 AI 解析必须取消在途有道查询，防止晚到结果覆盖
                stale_lookup = _FakeReq()
                panel._lookup_request = stale_lookup
                panel.search_input.setText("beta")
                panel.request_ai_detail()
                self.assertTrue(stale_lookup.canceled)
                self.assertIsNone(panel._lookup_request)

                # 模拟收到有道未收录且未配有效密钥时的提示渲染
                miss = DictEntry(query="foo", headword="foo", found=False)
                req = _FakeReq()
                panel._lookup_request = req
                panel._ai_text = ""
                panel._on_lookup_finished(req, miss, "未收录")
                self.assertTrue(panel.result_view.isVisible())
                self.assertIn("OPENAI_API_KEY", panel.status_label.text())

                # 复制后立刻关闭不应留悬空定时器
                panel.copy_result()
                self.assertTrue(panel._copy_reset_timer.isActive())

                # 模拟在途状态被 Esc 取消时清除“正在查询”文案
                pending = _FakeReq()
                panel._lookup_request = pending
                panel._dict_status = "正在查询有道词典…"
                esc = QKeyEvent(QKeyEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier)
                panel.eventFilter(panel.search_input, esc)
                self.assertFalse(panel.isVisible())
                self.assertTrue(pending.canceled)
                self.assertEqual(panel._dict_status, "已取消")
                self.assertFalse(panel.should_suppress_mouse(0, 0))
            finally:
                panel.shutdown()
                self.assertFalse(panel._copy_reset_timer.isActive())

    def test_mouse_listener_ignores_dismiss_click_without_stale_drag(self) -> None:
        from app.runtime_state import GlobalConditionVariables, RuntimeSettings
        from desktop import selection_listener
        from pynput import mouse

        panel_open = True
        listener = selection_listener.MouseListener.__new__(selection_listener.MouseListener)
        listener._left_press_active = False
        listener._suppress_check = lambda _x, _y: panel_open

        orig_listen = RuntimeSettings.USE_MOUSE_LISTEN
        orig_select = RuntimeSettings.USE_SELECT_TEXT
        RuntimeSettings.USE_MOUSE_LISTEN = True
        RuntimeSettings.USE_SELECT_TEXT = True
        try:
            with mock.patch.object(GlobalConditionVariables.CV_MOUSE_LISTEN, "notify_all") as notify:
                # 按下时浮窗仍处于激活态 -> 抑制；随后浮窗隐藏，抬起不应误判为长按拖拽
                listener.on_click(10, 10, mouse.Button.left, True)
                panel_open = False
                listener.on_click(10, 10, mouse.Button.left, False)
                notify.assert_not_called()

                # 普通单击（无拖拽位移、非双击）绝不触发划词取词
                listener.on_click(100, 100, mouse.Button.left, True)
                listener.on_click(102, 101, mouse.Button.left, False)
                notify.assert_not_called()

                # 真实拖拽（>=8px）触发取词
                listener.on_click(100, 100, mouse.Button.left, True)
                listener.on_click(130, 100, mouse.Button.left, False)
                self.assertEqual(notify.call_count, 1)

                # 按住物理修饰键（如 Ctrl）期间拖拽必须跳过，防止宿主快捷键冲突
                with mock.patch.object(selection_listener, "has_blocking_modifier_held", return_value=True):
                    listener.on_click(200, 200, mouse.Button.left, True)
                    listener.on_click(260, 200, mouse.Button.left, False)
                self.assertEqual(notify.call_count, 1)

                # 拖动或缩放窗口本身时绝不触发划词取词
                with mock.patch.object(selection_listener, "has_window_moved", return_value=True):
                    listener.on_click(300, 300, mouse.Button.left, True)
                    listener.on_click(380, 300, mouse.Button.left, False)
                self.assertEqual(notify.call_count, 1)
        finally:
            RuntimeSettings.USE_MOUSE_LISTEN = orig_listen
            RuntimeSettings.USE_SELECT_TEXT = orig_select

    def test_win_selection_strips_chromium_object_replacement_markers(self) -> None:
        from desktop import win_selection

        self.assertEqual(win_selection.strip_object_replacement_chars("plain text"), "plain text")
        self.assertEqual(win_selection.strip_object_replacement_chars("hello\n\ufffc\nworld"), "helloworld")
        self.assertEqual(win_selection.strip_object_replacement_chars("a\r\n\ufffc\r\nb"), "ab")
        self.assertEqual(win_selection.strip_object_replacement_chars("line1\n\n\ufffc\nline2"), "line1\nline2")
        self.assertEqual(win_selection.strip_object_replacement_chars("foo\ufffcbar"), "foobar")

        # 50006(Image) / 50007(ListItem) 不得误拦，真正的 Header(50034)/HeaderItem(50035) 必须被过滤
        self.assertNotIn(50006, win_selection._NON_TEXT_CONTROL_TYPES)
        self.assertNotIn(50007, win_selection._NON_TEXT_CONTROL_TYPES)
        self.assertIn(50034, win_selection._NON_TEXT_CONTROL_TYPES)
        self.assertIn(50035, win_selection._NON_TEXT_CONTROL_TYPES)

    def test_win_selection_restores_clipboard_on_delayed_ctrl_insert(self) -> None:
        from desktop import win_selection

        # 第一次调用：采样 10 -> 轮询后慢应用落盘变为 11（须读出并恢复剪贴板）
        # 第二次调用：采样 42 -> 轮询后仍为 42（如 Orca/Electron 终端不响应 Ctrl+Insert，静默退出且绝不发 Ctrl+C）
        seq_values = iter((10, 11, 42, 42))

        class _FakeUser32:
            def GetForegroundWindow(self):
                return 100

            def GetClipboardSequenceNumber(self):
                return next(seq_values)

            def CloseClipboard(self):
                return True

        fake_apis = {"user32": _FakeUser32()}
        self.assertFalse(hasattr(win_selection, "_VK_C"))
        restored = []
        with (
            mock.patch.object(win_selection, "_win_apis", return_value=fake_apis),
            mock.patch.object(win_selection, "_is_key_down", return_value=False),
            mock.patch.object(win_selection, "has_blocking_modifier_held", return_value=False),
            mock.patch.object(win_selection, "has_any_modifier_for_synthetic_copy", return_value=False),
            mock.patch.object(win_selection, "is_own_or_shell_foreground", return_value=False),
            mock.patch.object(win_selection, "_window_class_name", return_value="Chrome_WidgetWin_1"),
            mock.patch.object(win_selection, "_try_read_via_uia", return_value=("", False, 50030)),
            mock.patch.object(win_selection, "_allow_clipboard_fallback_by_cursor", return_value=True),
            mock.patch.object(win_selection, "_capture_clipboard_snapshot", return_value=(True, False, [(13, b"old")])),
            mock.patch.object(win_selection, "_send_atomic_ctrl_insert", return_value=True) as send_mock,
            mock.patch.object(win_selection, "_poll_clipboard_changed", return_value=False),
            mock.patch.object(win_selection, "_open_clipboard_retry", return_value=True),
            mock.patch.object(win_selection, "_read_unicode_locked", return_value="late text"),
            mock.patch.object(
                win_selection,
                "_restore_clipboard_locked",
                side_effect=lambda _apis, was_empty, items: restored.append((was_empty, items)),
            ),
            mock.patch.object(win_selection.time, "sleep", return_value=None),
        ):
            text = win_selection.capture_windows_selection(10, 20)
            self.assertEqual(text, "late text")
            self.assertEqual(send_mock.call_count, 1)  # 仅发一次 Ctrl+Insert，绝不回退 Ctrl+C
            self.assertEqual(restored, [(False, [(13, b"old")])])

            send_mock.reset_mock()
            self.assertEqual(win_selection.capture_windows_selection(10, 20), "")
            self.assertEqual(send_mock.call_count, 1)
            self.assertEqual(len(restored), 1)


class UiThemeAndSettingsContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._app = QApplication.instance() or QApplication([])

    def test_resolve_platform_native_font_priority(self) -> None:
        from PySide6.QtGui import QFont
        from ui.theme import make_ui_font, resolve_ui_font_family

        self.assertEqual(
            resolve_ui_font_family(["SimSun", "Noto Sans SC", "Microsoft YaHei UI"], platform="win32"),
            "Microsoft YaHei UI",
        )
        self.assertEqual(
            resolve_ui_font_family(["Noto Sans SC", "PingFang SC"], platform="darwin"),
            "PingFang SC",
        )
        self.assertEqual(
            resolve_ui_font_family(["Microsoft YaHei UI", "Noto Sans CJK SC"], platform="linux"),
            "Noto Sans CJK SC",
        )
        self.assertEqual(
            make_ui_font(12).hintingPreference(),
            QFont.HintingPreference.PreferNoHinting,
        )

    def test_settings_window_builds_without_bing_and_preserves_ocr(self) -> None:
        from PySide6.QtGui import QFont
        from PySide6.QtWidgets import QPlainTextEdit
        from ui.settings_window import SettingsWindow
        from ui.theme import apply_app_theme, make_ui_font

        apply_app_theme(self._app)
        for cls_name in ("QAbstractItemView", "QMenu", "QMenuBar", "QMessageBox", "QStatusBar"):
            self.assertEqual(
                self._app.font(cls_name).hintingPreference(),
                QFont.HintingPreference.PreferNoHinting,
            )
        editor = QPlainTextEdit()
        editor.setFont(make_ui_font(20))
        self.assertGreaterEqual(editor.fontMetrics().height(), 24)

        with tempfile.TemporaryDirectory() as tmp:
            cfg = Path(tmp) / "settings.json"
            mgr = SettingsManager(str(cfg))
            mgr.set_setting("service_settings", "OPENAI_API_KEY", "sk-keep-original")
            mgr.save_settings()

            win = SettingsWindow(mgr)
            try:
                engines = [
                    win.settings_panel.engine_combo.itemText(i)
                    for i in range(win.settings_panel.engine_combo.count())
                ]
                self.assertEqual(engines, ["Google", "DeepL", "Baidu", "ChatGPT"])
                self.assertIsNone(win.settings_panel.graphicsEffect())
                self.assertEqual(
                    win.settings_panel.list_widget.font().hintingPreference(),
                    QFont.HintingPreference.PreferNoHinting,
                )
                self.assertEqual(
                    win.menuBar().font().hintingPreference(),
                    QFont.HintingPreference.PreferNoHinting,
                )
                # 编辑密钥后点击取消，内存中的 settings_manager 不应保留未保存修改
                win.settings_panel.update_setting("service_settings", "OPENAI_API_KEY", "sk-should-revert")
            finally:
                win.close()
            self.assertEqual(
                mgr.get_setting("service_settings", "OPENAI_API_KEY"),
                "sk-keep-original",
            )

    def test_modern_translate_pair_card_states(self) -> None:
        from ui.main_window import _TranslatePairCard, _classify_status_state

        copied: list[bool] = []
        card = _TranslatePairCard(
            source_title="英文 · 原文",
            target_title="中文 · 译文",
            input_placeholder="in",
            output_placeholder="out",
            on_translate=lambda: None,
            on_copy=lambda: copied.append(True),
            on_exit_minimal=lambda: None,
        )
        try:
            self.assertEqual(_classify_status_state("正在翻译…"), "busy")
            self.assertEqual(_classify_status_state("翻译完成"), "ok")
            self.assertEqual(_classify_status_state("请求失败"), "error")
            card.input_edit.setPlainText("hello")
            self.assertEqual(card.char_count_label.text(), "5 字符")
            card.set_input_hidden(True)
            self.assertTrue(card.source_pane.isHidden())
            self.assertTrue(card.target_pane.property("fullWidth"))
            card.set_minimalist(True)
            self.assertFalse(card.exit_minimal_btn.isHidden())
            self.assertTrue(card.source_footer.isHidden())
            # 空译文时点击复制不应覆盖剪贴板或误报已复制
            card.copy_btn.click()
            self.assertEqual(copied, [])
            self.assertEqual(card.copy_btn.text(), "复制")
            card.output_view.setPlainText("你好")
            card.copy_btn.click()
            self.assertEqual(copied, [True])
            self.assertEqual(card.copy_btn.text(), "已复制")

            # Markdown 渲染模式下，raw_output_text 始终保留原始 Markdown 源码
            card.clear_output()
            card.append_output_chunk("**公式**：$x^2 + y^2$", flush_immediately=True)
            self.assertEqual(card.raw_output_text(), "**公式**：$x^2 + y^2$")
            self.assertIn("KaTeX_Main", card.output_view.toHtml())
            card.set_markdown_enabled(False)
            self.assertEqual(card.output_view.toPlainText(), "**公式**：$x^2 + y^2$")
        finally:
            card.close()

    def test_markdown_math_and_prompt_and_voice_contracts(self) -> None:
        from PySide6.QtGui import QTextDocument

        from app.runtime_state import Settings
        from core.dict_engine import build_youdao_voice_url
        from core.engines.registry import available_specs, create_engine, find_engine_spec
        from core.markdown_renderer import render_markdown_document
        from core.engines.openai import build_system_prompt
        from ui.theme import load_bundled_fonts

        bundled = load_bundled_fonts()
        self.assertIn("KaTeX_Main", bundled)
        self.assertIn("KaTeX_Math", bundled)
        self.assertIn("KaTeX_AMS", bundled)

        html = render_markdown_document(
            r"当 $x_i + 123 > 0$ 时，$$S = \sum_{i=1}^{n} \frac{x_i}{2}$$ 且价格 $5 到 $10 不变，行内代码 `foo_bar 中文`。"
            + "\n\n```python\n# 中文注释\nx = 1\n\ny = 2\n```\n"
        )
        self.assertIn('style="font-family:\'KaTeX_Main\'', html)
        self.assertIn("'Cambria Math'", html)
        self.assertIn('<i class="math-var">x</i><sub><i class="math-var">i</i></sub> + 123 &gt; 0', html)
        self.assertIn("∑", html)
        self.assertIn('<i class="math-var">i</i>=1', html)
        self.assertIn("$5 到 $10", html)
        self.assertIn('<code class="code-inline">foo_bar 中文</code>', html)
        self.assertEqual(html.count('<pre class="code-block"'), 1)
        self.assertIn("# 中文注释\nx = 1\n\ny = 2", html)
        self.assertNotIn("font-family:'Courier New'", html)
        self.assertNotIn("font-family:'monospace'", html)

        # 实测 QTextDocument 解析后的子标签字体继承与代码回退链
        doc = QTextDocument()
        doc.setHtml(html)
        saw_var = saw_digit = saw_inline = saw_block = False
        blk = doc.begin()
        while blk.isValid():
            it = blk.begin()
            while not it.atEnd():
                frag = it.fragment()
                if frag.isValid():
                    txt = frag.text()
                    fams = list(frag.charFormat().fontFamilies() or [])
                    if txt == "x" and frag.charFormat().fontItalic():
                        self.assertEqual(fams[0], "KaTeX_Math")
                        saw_var = True
                    elif "+ 123" in txt:
                        self.assertEqual(fams[0], "KaTeX_Main")
                        saw_digit = True
                    elif "foo_bar 中文" in txt:
                        self.assertEqual(fams[0], "Consolas")
                        self.assertIn("Microsoft YaHei UI", fams)
                        self.assertIn("Noto Sans CJK SC", fams)
                        saw_inline = True
                    elif "# 中文注释" in txt:
                        self.assertEqual(fams[0], "Consolas")
                        self.assertIn("Microsoft YaHei UI", fams)
                        self.assertIn("Noto Sans CJK SC", fams)
                        saw_block = True
                it += 1
            blk = blk.next()
        self.assertTrue(saw_var and saw_digit and saw_inline and saw_block)

        # 嵌套不同环境与代码围栏保护
        nested = render_markdown_document(
            r"```python" + "\n" + r"x = '$a^2$'" + "\n```\n"
            + r"\[\begin{aligned} A &= \begin{pmatrix} 1 & 2 \\ 3 & 4 \end{pmatrix} \end{aligned}\]"
        )
        self.assertIn("$a^2$", nested)
        self.assertIn('class="math-tbl"', nested)

        # 流式未闭合公式不应崩溃
        partial = render_markdown_document("正在输出 $$\\alpha + ")
        self.assertIn("正在输出", partial)

        # OpenAI 预设提示词与有道发音 URL
        web_prompt = build_system_prompt("en", "web_academic")
        self.assertIn("Markdown", web_prompt)
        self.assertIn("公式", web_prompt)
        gen_prompt = build_system_prompt("zh", "general")
        self.assertIn("English", gen_prompt)
        custom_prompt = build_system_prompt("en", "custom", "只输出 JSON")
        self.assertEqual(custom_prompt, "只输出 JSON")

        self.assertEqual(
            build_youdao_voice_url("hello world", 1),
            "https://dict.youdao.com/dictvoice?audio=hello%20world&type=1",
        )
        self.assertEqual(
            build_youdao_voice_url("apple", 2),
            "https://dict.youdao.com/dictvoice?audio=apple&type=2",
        )

        # 引擎注册表：统一列出引擎、兼容历史 ChatGPT 键名并安全回退
        self.assertEqual([s.id for s in available_specs()], ["Google", "DeepL", "Baidu", "OpenAI"])
        self.assertEqual(find_engine_spec("ChatGPT").id, "OpenAI")
        self.assertEqual(find_engine_spec("unknown").id, "Google")
        self.assertIsNotNone(create_engine("OpenAI", Settings))


if __name__ == "__main__":
    unittest.main()
