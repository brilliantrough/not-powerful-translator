"""应用运行态设置与共享同步原语（Python 端，与 C++ app/Settings 对称）。"""

from __future__ import annotations

import sys
from threading import Condition

from PySide6.QtCore import QUrl

from core.engines.network import NetworkEngine

FONT_SST = "simsun.ttc" if sys.platform == "win32" else "NotoSansCJK-Regular.ttc"


class RuntimeSettings:
    AUTO_HIDE = False
    CANCEL_MOUSE_BACKSTAGE = False
    USE_SELECT_TEXT = False
    USE_MOUSE_LISTEN = False
    USE_BUTTON = True
    USE_HOTKEY = True


class WindowSettings:
    WIDTH = 677
    HEIGHT = 408
    ALWAYS_ON_TOP = True
    HIDE_INPUT = True
    HIDE_OUTPUT = True
    SIMPLE_MODE = True


class Settings:
    OPENAI_API_KEY = ""
    OPENAI_BASE_URL = ""
    BAIDU_APP_ID = ""
    BAIDU_API_KEY = ""
    PROXY = ""
    STREAM = True
    PROXY_ADDRESS = ""
    PROXY_PORT = 0
    OPENAI_MODEL = "gpt-4o-mini"
    OPENAI_PROMPT_PRESET = "web_academic"
    OPENAI_CUSTOM_PROMPT = ""
    MARKDOWN_RENDER = True


class MutableSharedSettings:
    POP_BUTTON = False
    MOUSE_LISTEN_KEEP_GOING = False


class GlobalConditionVariables:
    CV_MOUSE_LISTEN = Condition()
    CV_BUTTON_KEY_LISTEN = Condition()


def set_MOUSE_LISTEN_KEEP_GOING(value: bool):
    MutableSharedSettings.MOUSE_LISTEN_KEEP_GOING = value


def get_MOUSE_LISTEN_KEEP_GOING():
    return MutableSharedSettings.MOUSE_LISTEN_KEEP_GOING


def setProxy(engine: NetworkEngine):
    """设置代理，如果地址无效则恢复默认系统代理。"""
    address = Settings.PROXY or ""
    proxy = QUrl(address if "://" in address else "http://" + address)
    if proxy.host() and 0 < proxy.port() <= 65535:
        engine.setProxy(address=proxy.host(), port=proxy.port())
    else:
        engine.setProxy(unset=True)
