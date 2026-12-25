import sys

from PySide6.QtCore import Qt, Signal
from PySide6.QtGui import QIcon
from PySide6.QtWidgets import (
    QApplication,
    QFormLayout,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from assets import resources_rc  # noqa: F401  # registers Qt :/ resources
from ui.theme import apply_app_theme, apply_windows_titlebar_style

API_CLASS: list = [
    ["百度 App ID", "百度密钥"],
    ["OpenAI Base URL", "OpenAI API Key"],
]
API_TITLES: tuple[str, str] = ("配置百度 API", "配置 OpenAI API")
API_PLACEHOLDERS: tuple[tuple[str, str], tuple[str, str]] = (
    ("填写百度翻译 App ID", "填写百度翻译密钥"),
    ("https://api.openai.com/v1", "sk-..."),
)


class InfoPopup(QWidget):
    submitted = Signal(str, str, int)

    def __init__(self, api_class: int):
        super().__init__()
        self.api_class = api_class
        self.initUI()

    def initUI(self):
        title = API_TITLES[self.api_class] if 0 <= self.api_class < len(API_TITLES) else "配置 API"
        self.setWindowTitle(title)
        self.setWindowIcon(QIcon(":/candy.ico"))
        self.setFixedSize(440, 210)

        layout = QVBoxLayout(self)
        layout.setContentsMargins(24, 20, 24, 18)
        layout.setSpacing(14)

        form = QFormLayout()
        form.setLabelAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter)
        form.setHorizontalSpacing(14)
        form.setVerticalSpacing(12)

        self.idLabel = QLabel(API_CLASS[self.api_class][0])
        self.idInput = QLineEdit(self)
        self.idInput.setPlaceholderText(API_PLACEHOLDERS[self.api_class][0])
        form.addRow(self.idLabel, self.idInput)

        self.keyLabel = QLabel(API_CLASS[self.api_class][1])
        self.keyInput = QLineEdit(self)
        self.keyInput.setPlaceholderText(API_PLACEHOLDERS[self.api_class][1])
        form.addRow(self.keyLabel, self.keyInput)

        layout.addLayout(form)
        layout.addStretch()

        sublayout = QHBoxLayout()
        sublayout.setSpacing(10)
        sublayout.addStretch()
        self.cancelBtn = QPushButton("取消", self)
        self.cancelBtn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.cancelBtn.clicked.connect(self.onCancel)
        sublayout.addWidget(self.cancelBtn)

        self.submitBtn = QPushButton("保存", self)
        self.submitBtn.setProperty("primary", True)
        self.submitBtn.setCursor(Qt.CursorShape.PointingHandCursor)
        self.submitBtn.clicked.connect(self.onSubmit)
        sublayout.addWidget(self.submitBtn)
        layout.addLayout(sublayout)
        apply_windows_titlebar_style(self)

    def onSubmit(self):
        self.submitted.emit(self.idInput.text().strip(), self.keyInput.text().strip(), self.api_class)
        self.close()

    def onCancel(self):
        self.submitted.emit("", "", self.api_class)
        self.close()


if __name__ == "__main__":
    app = QApplication(sys.argv)
    apply_app_theme(app)
    ex = InfoPopup(1)
    ex.show()
    sys.exit(app.exec())
