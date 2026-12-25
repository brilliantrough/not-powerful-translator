"""在线查词（有道公开接口）与模型深化适配器，统一复用 Qt Network。"""

from __future__ import annotations

from dataclasses import dataclass
import html
import json
import re

from PySide6.QtCore import QObject, QUrl, QUrlQuery, Signal
from PySide6.QtNetwork import QNetworkReply, QNetworkRequest

from utils.trans_engine.chatgpt_trans import ChatGPT
from utils.trans_engine.network import NetworkEngine

YOUDAO_DICT_URL = "https://dict.youdao.com/jsonapi_s"
YOUDAO_SUGGEST_URL = "https://dict.youdao.com/suggest"
YOUDAO_VOICE_URL = "https://dict.youdao.com/dictvoice"
USER_AGENT = b"Mozilla/5.0"

DICT_AI_PROMPT = (
    "你是一本简洁、地道的英汉双语词典助手。针对用户输入的单词、短语或中文词汇，"
    "用清晰的中文直接输出结构化释义（不要寒暄或客套）：\n"
    "1. 词头与音标（若为英文单词）\n"
    "2. 核心词性与中文释义（按常见度排序）\n"
    "3. 常见搭配或用法要点（2-3条）\n"
    "4. 地道双语例句（2条）\n"
    "5. 易混词辨析或语境提示（仅在有帮助时简要补充）"
)

_HTML_TAG_RE = re.compile(r"<[^>]+>")
_PLACEHOLDER_KEYS = {"", "sk-xxxxxxx", "sk-xxxxxxxx"}
_MODIFIER_MAP = {
    "ctrl": "<ctrl>",
    "control": "<ctrl>",
    "alt": "<alt>",
    "shift": "<shift>",
    "cmd": "<cmd>",
    "win": "<cmd>",
    "super": "<cmd>",
    "meta": "<cmd>",
}
_SPECIAL_KEYS = {
    "space": "<space>",
    "tab": "<tab>",
    "enter": "<enter>",
    "return": "<enter>",
    "esc": "<esc>",
    "escape": "<esc>",
    "backspace": "<backspace>",
    "delete": "<delete>",
    "insert": "<insert>",
    "home": "<home>",
    "end": "<end>",
    "pageup": "<page_up>",
    "pagedown": "<page_down>",
    "up": "<up>",
    "down": "<down>",
    "left": "<left>",
    "right": "<right>",
    **{f"f{i}": f"<f{i}>" for i in range(1, 13)},
}


@dataclass(frozen=True)
class DictSense:
    pos: str
    meaning: str


@dataclass(frozen=True)
class DictPhrase:
    phrase: str
    meaning: str


@dataclass(frozen=True)
class DictExample:
    en: str
    zh: str


@dataclass(frozen=True)
class DictEntry:
    query: str
    headword: str
    us_phone: str = ""
    uk_phone: str = ""
    exam_tags: tuple[str, ...] = ()
    senses: tuple[DictSense, ...] = ()
    word_forms: tuple[str, ...] = ()
    phrases: tuple[DictPhrase, ...] = ()
    examples: tuple[DictExample, ...] = ()
    source: str = "有道词典"
    found: bool = False


def _clean_text(value: object) -> str:
    if not isinstance(value, str):
        return ""
    return html.unescape(_HTML_TAG_RE.sub("", value)).strip()


def _as_dict(obj: object) -> dict:
    return obj if isinstance(obj, dict) else {}


def _as_list(obj: object) -> list:
    return obj if isinstance(obj, list) else []


def _first_dict(obj: object) -> dict:
    if isinstance(obj, dict):
        return obj
    if isinstance(obj, list) and obj and isinstance(obj[0], dict):
        return obj[0]
    return {}


_MODIFIER_ORDER = ("<ctrl>", "<alt>", "<shift>", "<cmd>")


def parse_hotkey_to_pynput(shortcut: str | None, default: str = "<alt>+d") -> str:
    """将 'Alt+D' / 'Ctrl+Shift+D' 等配置转为规范顺序的 pynput GlobalHotKeys 语法。"""
    if not shortcut or not isinstance(shortcut, str):
        return default
    raw_parts = [part.strip().lower() for part in shortcut.split("+") if part.strip()]
    if len(raw_parts) < 2:
        return default
    modifiers: set[str] = set()
    key_token: str | None = None
    for part in raw_parts:
        unwrapped = part[1:-1] if part.startswith("<") and part.endswith(">") else part
        if unwrapped in _MODIFIER_MAP:
            modifiers.add(_MODIFIER_MAP[unwrapped])
        elif key_token is None:
            if unwrapped in _SPECIAL_KEYS:
                key_token = _SPECIAL_KEYS[unwrapped]
            elif len(unwrapped) == 1 and unwrapped.isascii() and unwrapped.isalnum():
                key_token = unwrapped
            else:
                return default
        else:
            return default
    if not modifiers or key_token is None:
        return default
    ordered_mods = [m for m in _MODIFIER_ORDER if m in modifiers]
    return "+".join([*ordered_mods, key_token])


def parse_youdao_suggest(data: object) -> list[tuple[str, str]]:
    entries = _as_list(_as_dict(_as_dict(data).get("data")).get("entries"))
    result: list[tuple[str, str]] = []
    for item in entries[:6]:
        if not isinstance(item, dict):
            continue
        word = _clean_text(item.get("entry", ""))
        if not word:
            continue
        explain = _clean_text(item.get("explain", ""))
        result.append((word, explain))
    return result


def _parse_phrases(data: dict) -> list[DictPhrase]:
    raw_phrs = _as_list(_as_dict(data.get("phrs")).get("phrs"))
    phrases: list[DictPhrase] = []
    for item in raw_phrs:
        if not isinstance(item, dict):
            continue
        if "headword" in item and "translation" in item:
            hw = _clean_text(item.get("headword"))
            tr = _clean_text(item.get("translation"))
        else:
            phr = _as_dict(item.get("phr"))
            hw = _clean_text(_as_dict(_as_dict(phr.get("headword")).get("l")).get("i"))
            trs = _as_list(phr.get("trs"))
            first_tr = _as_dict(trs[0]) if trs else {}
            tr = _clean_text(_as_dict(_as_dict(first_tr.get("tr")).get("l")).get("i"))
        if hw and tr:
            phrases.append(DictPhrase(hw, tr))
            if len(phrases) >= 4:
                break
    return phrases


def _parse_examples(data: dict, inline_examples: list[DictExample]) -> list[DictExample]:
    examples: list[DictExample] = []
    pairs = _as_list(_as_dict(data.get("blng_sents_part")).get("sentence-pair"))
    for pair in pairs:
        if not isinstance(pair, dict):
            continue
        en = _clean_text(pair.get("sentence"))
        zh = _clean_text(pair.get("sentence-translation"))
        if en and zh:
            examples.append(DictExample(en, zh))
            if len(examples) >= 3:
                break
    if not examples and inline_examples:
        examples.extend(inline_examples[:3])
    return examples


def parse_youdao_response(query: str, data: object) -> DictEntry:
    """解析有道 jsonapi_s 响应为统一词典条目（支持英汉、短语与汉英）。"""
    clean_query = query.strip()
    if not isinstance(data, dict):
        return DictEntry(query=clean_query, headword=clean_query, found=False)

    headword = clean_query
    us_phone = ""
    uk_phone = ""
    exam_tags: list[str] = []
    senses: list[DictSense] = []
    word_forms: list[str] = []
    inline_examples: list[DictExample] = []

    ec = data.get("ec")
    if isinstance(ec, dict):
        raw_tags = ec.get("exam_type")
        if isinstance(raw_tags, list):
            exam_tags = [t.strip() for t in raw_tags if isinstance(t, str) and t.strip()]
        word = _first_dict(ec.get("word"))
        if word:
            headword = _clean_text(word.get("return-phrase")) or headword
            us_phone = _clean_text(word.get("usphone"))
            uk_phone = _clean_text(word.get("ukphone"))
            for tr in word.get("trs", []) if isinstance(word.get("trs"), list) else []:
                if not isinstance(tr, dict):
                    continue
                pos = _clean_text(tr.get("pos"))
                meaning = _clean_text(tr.get("tran"))
                if meaning:
                    senses.append(DictSense(pos=pos, meaning=meaning))
                for sent in tr.get("sentence", []) if isinstance(tr.get("sentence"), list) else []:
                    if not isinstance(sent, dict):
                        continue
                    en = _clean_text(sent.get("en") or sent.get("enShow"))
                    zh = _clean_text(sent.get("zh"))
                    if en and zh:
                        inline_examples.append(DictExample(en, zh))
            for item in word.get("wfs", []) if isinstance(word.get("wfs"), list) else []:
                wf = item.get("wf") if isinstance(item, dict) else None
                if isinstance(wf, dict):
                    name = _clean_text(wf.get("name"))
                    val = _clean_text(wf.get("value"))
                    if name and val:
                        word_forms.append(f"{name}: {val}")

    if not senses and isinstance(data.get("ce"), dict):
        ce_word = _first_dict(data["ce"].get("word"))
        if ce_word:
            headword = _clean_text(ce_word.get("return-phrase")) or headword
            for tr in _as_list(ce_word.get("trs")):
                if not isinstance(tr, dict):
                    continue
                en_word = _clean_text(tr.get("#text"))
                tran = _clean_text(tr.get("#tran"))
                if en_word and tran:
                    senses.append(DictSense(pos=en_word, meaning=tran))
                elif en_word or tran:
                    senses.append(DictSense(pos="", meaning=en_word or tran))

    if not senses and isinstance(data.get("web_trans"), dict):
        web_items = _as_list(data["web_trans"].get("web-translation"))
        if web_items and isinstance(web_items[0], dict):
            values = [
                _clean_text(t.get("value"))
                for t in _as_list(web_items[0].get("trans"))
                if isinstance(t, dict) and _clean_text(t.get("value"))
            ]
            if values:
                senses.append(DictSense(pos="网络", meaning="；".join(values[:4])))

    phrases = _parse_phrases(data)
    examples = _parse_examples(data, inline_examples)
    found = bool(senses or phrases or examples)

    return DictEntry(
        query=clean_query,
        headword=headword,
        us_phone=us_phone,
        uk_phone=uk_phone,
        exam_tags=tuple(exam_tags),
        senses=tuple(senses),
        word_forms=tuple(word_forms),
        phrases=tuple(phrases),
        examples=tuple(examples),
        source="有道词典",
        found=found,
    )


def format_entry_plain_text(entry: DictEntry, ai_text: str = "") -> str:
    """将词典条目与可选 AI 解析格式化为可复制的纯文本。"""
    lines = [entry.headword or entry.query]
    phones = []
    if entry.us_phone:
        phones.append(f"美 /{entry.us_phone}/")
    if entry.uk_phone:
        phones.append(f"英 /{entry.uk_phone}/")
    if phones:
        lines.append("  ".join(phones))
    for sense in entry.senses:
        prefix = f"{sense.pos} " if sense.pos else ""
        lines.append(f"{prefix}{sense.meaning}")
    if entry.word_forms:
        lines.append("词形: " + " | ".join(entry.word_forms))
    if ai_text.strip():
        lines.append("")
        lines.append("[AI 解析]")
        lines.append(ai_text.strip())
    return "\n".join(lines).strip()


class YoudaoLookupRequest(QObject):
    finished = Signal(object, str)

    def __init__(self, engine: YoudaoDictEngine, query: str):
        super().__init__(engine)
        self.query = query.strip()
        self.stopped = False
        url = QUrl(YOUDAO_DICT_URL)
        params = QUrlQuery()
        params.addQueryItem("doctype", "json")
        params.addQueryItem("jsonversion", "4")
        params.addQueryItem("le", "en")
        params.addQueryItem("q", bytes(QUrl.toPercentEncoding(self.query)).decode("ascii"))
        url.setQuery(params)
        request = QNetworkRequest(url)
        request.setTransferTimeout(8000)
        request.setRawHeader(b"User-Agent", USER_AGENT)
        self.reply = engine.network.get(request)
        self.reply.finished.connect(self._on_finished)

    def _on_finished(self):
        if self.stopped:
            return
        reply = self.reply
        status = reply.attribute(QNetworkRequest.Attribute.HttpStatusCodeAttribute) or 0
        raw = bytes(reply.readAll())
        if reply.error() != QNetworkReply.NetworkError.NoError or status != 200:
            msg = f"HTTP {status}" if status else reply.errorString()
            self._finish(DictEntry(query=self.query, headword=self.query, found=False), f"词典请求失败：{msg}")
            return
        try:
            data = json.loads(raw.decode("utf-8"))
            entry = parse_youdao_response(self.query, data)
        except Exception as error:
            self._finish(DictEntry(query=self.query, headword=self.query, found=False), f"词典响应解析失败：{error}")
            return
        self._finish(entry, "成功" if entry.found else "未收录")

    def _release(self):
        reply, self.reply = self.reply, None
        if reply is not None:
            reply.finished.disconnect(self._on_finished)
            if not reply.isFinished():
                reply.abort()
            reply.deleteLater()

    def _finish(self, entry: DictEntry, status: str):
        if self.stopped:
            return
        self.stopped = True
        self._release()
        self.finished.emit(entry, status)
        self.deleteLater()

    def cancel(self):
        self._finish(DictEntry(query=self.query, headword=self.query, found=False), "已取消")


class YoudaoSuggestRequest(QObject):
    finished = Signal(list)

    def __init__(self, engine: YoudaoDictEngine, prefix: str):
        super().__init__(engine)
        self.stopped = False
        url = QUrl(YOUDAO_SUGGEST_URL)
        params = QUrlQuery()
        params.addQueryItem("num", "6")
        params.addQueryItem("ver", "3.0")
        params.addQueryItem("doctype", "json")
        params.addQueryItem("cache", "false")
        params.addQueryItem("le", "en")
        params.addQueryItem("q", bytes(QUrl.toPercentEncoding(prefix.strip())).decode("ascii"))
        url.setQuery(params)
        request = QNetworkRequest(url)
        request.setTransferTimeout(4000)
        request.setRawHeader(b"User-Agent", USER_AGENT)
        self.reply = engine.network.get(request)
        self.reply.finished.connect(self._on_finished)

    def _on_finished(self):
        if self.stopped:
            return
        reply = self.reply
        status = reply.attribute(QNetworkRequest.Attribute.HttpStatusCodeAttribute) or 0
        raw = bytes(reply.readAll())
        items: list[tuple[str, str]] = []
        if reply.error() == QNetworkReply.NetworkError.NoError and status == 200:
            try:
                items = parse_youdao_suggest(json.loads(raw.decode("utf-8")))
            except Exception:
                items = []
        self._finish(items)

    def _release(self):
        reply, self.reply = self.reply, None
        if reply is not None:
            reply.finished.disconnect(self._on_finished)
            if not reply.isFinished():
                reply.abort()
            reply.deleteLater()

    def _finish(self, items: list[tuple[str, str]]):
        if self.stopped:
            return
        self.stopped = True
        self._release()
        self.finished.emit(items)
        self.deleteLater()

    def cancel(self):
        self._finish([])


def build_youdao_voice_url(word: str, voice_type: int = 2) -> QUrl:
    """构建有道词典语音 URL（type=1 英式，type=2 美式）。"""
    vtype = 1 if voice_type == 1 else 2
    url = QUrl(YOUDAO_VOICE_URL)
    params = QUrlQuery()
    params.addQueryItem("audio", (word or "").strip())
    params.addQueryItem("type", str(vtype))
    url.setQuery(params)
    return url


class YoudaoVoiceRequest(QObject):
    finished = Signal(bytes, str)

    def __init__(self, engine: YoudaoDictEngine, word: str, voice_type: int = 2):
        super().__init__(engine)
        self.stopped = False
        request = QNetworkRequest(build_youdao_voice_url(word, voice_type))
        request.setTransferTimeout(8000)
        request.setRawHeader(b"User-Agent", USER_AGENT)
        self.reply = engine.network.get(request)
        self.reply.finished.connect(self._on_finished)

    def _on_finished(self):
        if self.stopped:
            return
        reply = self.reply
        status = reply.attribute(QNetworkRequest.Attribute.HttpStatusCodeAttribute) or 0
        content_type = str(reply.header(QNetworkRequest.KnownHeaders.ContentTypeHeader) or "").lower()
        raw = bytes(reply.readAll())
        if reply.error() != QNetworkReply.NetworkError.NoError or (status and status != 200):
            msg = f"HTTP {status}" if status else reply.errorString()
            self._finish(b"", f"获取发音失败：{msg}")
            return
        content_ok = (
            not content_type
            or content_type.startswith("audio/")
            or content_type.startswith("application/octet-stream")
        )
        if not raw or len(raw) > 2 * 1024 * 1024 or not content_ok:
            self._finish(b"", "未获取到有效音频")
            return
        self._finish(raw, "成功")

    def _release(self):
        reply, self.reply = self.reply, None
        if reply is not None:
            reply.finished.disconnect(self._on_finished)
            if not reply.isFinished():
                reply.abort()
            reply.deleteLater()

    def _finish(self, audio: bytes, status: str):
        if self.stopped:
            return
        self.stopped = True
        self._release()
        self.finished.emit(audio, status)
        self.deleteLater()

    def cancel(self):
        self._finish(b"", "已取消")


class YoudaoDictEngine(NetworkEngine):
    def lookup(self, query: str) -> YoudaoLookupRequest:
        return YoudaoLookupRequest(self, query)

    def suggest(self, prefix: str) -> YoudaoSuggestRequest:
        return YoudaoSuggestRequest(self, prefix)

    def fetch_voice(self, word: str, voice_type: int = 2) -> YoudaoVoiceRequest:
        return YoudaoVoiceRequest(self, word, voice_type)


def has_configured_openai_key(settings_manager) -> bool:
    key = (settings_manager.get_setting("service_settings", "OPENAI_API_KEY", "") or "").strip()
    return key not in _PLACEHOLDER_KEYS


def create_ai_dict_engine(settings_manager, proxy_setter=None) -> tuple[ChatGPT | None, str]:
    """基于现有 OpenAI 配置构建词典深化引擎；未配置有效密钥时返回明确提示。"""
    key = (settings_manager.get_setting("service_settings", "OPENAI_API_KEY", "") or "").strip()
    if key in _PLACEHOLDER_KEYS:
        return None, "未配置有效的 OPENAI_API_KEY，请在统一设置中填写后使用 AI 解析。"
    base_url = settings_manager.get_openai_base_url()
    model = (settings_manager.get_setting("service_settings", "OPENAI_MODEL", "gpt-4o-mini") or "gpt-4o-mini").strip()
    engine = ChatGPT(api_base=base_url, api_key=key, stream_flag=True, model=model)
    if proxy_setter is not None:
        proxy_setter(engine)
    return engine, ""


__all__ = [
    "DICT_AI_PROMPT",
    "DictEntry",
    "DictExample",
    "DictPhrase",
    "DictSense",
    "YoudaoDictEngine",
    "build_youdao_voice_url",
    "create_ai_dict_engine",
    "format_entry_plain_text",
    "has_configured_openai_key",
    "parse_hotkey_to_pynput",
    "parse_youdao_response",
    "parse_youdao_suggest",
]
