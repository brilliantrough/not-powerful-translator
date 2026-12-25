import json
import os
from PySide6.QtCore import QIODevice, QSaveFile


class SettingsManager:
    def __init__(self, filepath="settings.json"):
        self.filepath = filepath
        self.settings = {}
        self.load_settings()

    def load_settings(self):
        if not os.path.exists(self.filepath):
            self.create_default_settings()
        with open(self.filepath, "r", encoding="utf-8") as f:
            self.settings = json.load(f)

    def create_default_settings(self):
        default_settings = {
            "shortcut_settings": {
                "save": "Ctrl+S",
                "open": "Ctrl+O",
                "hotkey": "Alt+Q",
                "dict_hotkey": "Alt+D",
            },
            "general_settings": {
                "language": "English",
                "theme": "Light",
                "font_size": 12,
            },
            "service_settings": {
                "proxy": "http://localhost:7890",
                "translation_engine": "Google",
                "OPENAI_BASE_URL": "",
                "OPENAI_API_KEY": "sk-xxxxxxxx",
                "BAIDU_APP_ID": "xxxxxxxx",
                "BAIDU_KEY": "xxxxxxxx",
                "OPENAI_MODEL": "gpt-4o-mini",
                "OPENAI_PROMPT_PRESET": "web_academic",
                "OPENAI_CUSTOM_PROMPT": "",
            },
            "runtime_settings": {
                "use_select_text": True,
                "use_mouse_listen": True,
                "use_button": True,
                "use_hotkey": True,
                "auto_hide": False,
                "cancel_mouse_backstage": False,
                "markdown_render": True,
            },
            "ocr_settings": {
                "backend": "tesseract",
                "enhancement_backend": "",
            },
        }
        with open(self.filepath, "w", encoding="utf-8") as f:
            json.dump(default_settings, f, indent=4, ensure_ascii=False)

    def get_setting(self, category, key, default=None):
        return self.settings.get(category, {}).get(key, default)

    def get_openai_base_url(self):
        return (
            self.get_setting("service_settings", "OPENAI_BASE_URL")
            or os.environ.get("OPENAI_BASE_URL")
            or self.get_setting("service_settings", "OPENAI_API_BASE")
            or os.environ.get("OPENAI_API_BASE")
            or "https://api.openai.com/v1"
        )

    def set_setting(self, category, key, value):
        if category not in self.settings:
            self.settings[category] = {}
        self.settings[category][key] = value
        # self.save_settings()

    def save_settings(self):
        data = json.dumps(self.settings, indent=4, ensure_ascii=False).encode("utf-8")
        output = QSaveFile(self.filepath)
        if (not output.open(QIODevice.WriteOnly)
                or output.write(data) != len(data) or not output.commit()):
            raise OSError("无法保存设置：" + output.errorString())
