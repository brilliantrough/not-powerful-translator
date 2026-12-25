"""可扩展翻译引擎注册表：统一管理引擎 ID、显示名、配置绑定与实例工厂。"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Callable

from .baidu import Baidu
from .deepl import DeepL
from .google import Google
from .network import NetworkEngine
from .openai import ChatGPT


@dataclass(frozen=True)
class EngineSpec:
    id: str
    display_name: str
    config_value: str
    requires_credentials: bool
    factory: Callable[[object], NetworkEngine]
    badge_formatter: Callable[[object], str]


def _make_google(_settings) -> NetworkEngine:
    return Google()


def _make_deepl(_settings) -> NetworkEngine:
    return DeepL()


def _make_baidu(settings) -> NetworkEngine:
    return Baidu(settings.BAIDU_APP_ID, settings.BAIDU_API_KEY)


def _make_openai(settings) -> NetworkEngine:
    return ChatGPT(
        settings.OPENAI_BASE_URL,
        settings.OPENAI_API_KEY,
        settings.STREAM,
        settings.OPENAI_MODEL,
        settings.OPENAI_PROMPT_PRESET,
        settings.OPENAI_CUSTOM_PROMPT,
    )


def _format_openai_badge(settings) -> str:
    model = (getattr(settings, "OPENAI_MODEL", "") or "").strip()
    return f"OpenAI · {model}" if model else "OpenAI"


ENGINE_SPECS: tuple[EngineSpec, ...] = (
    EngineSpec("Google", "Google", "Google", False, _make_google, lambda _s: "Google"),
    EngineSpec("DeepL", "DeepL", "DeepL", False, _make_deepl, lambda _s: "DeepL"),
    EngineSpec("Baidu", "Baidu", "Baidu", True, _make_baidu, lambda _s: "Baidu"),
    EngineSpec("OpenAI", "OpenAI", "ChatGPT", True, _make_openai, _format_openai_badge),
)

_ALIAS_MAP: dict[str, EngineSpec] = {}
for _spec in ENGINE_SPECS:
    _ALIAS_MAP[_spec.id.lower()] = _spec
    _ALIAS_MAP[_spec.config_value.lower()] = _spec


def available_specs() -> tuple[EngineSpec, ...]:
    return ENGINE_SPECS


def find_engine_spec(name: str | None) -> EngineSpec:
    key = (name or "").strip().lower()
    return _ALIAS_MAP.get(key, ENGINE_SPECS[0])


def create_engine(name: str | None, settings) -> NetworkEngine:
    return find_engine_spec(name).factory(settings)
