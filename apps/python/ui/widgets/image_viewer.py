from PySide6.QtWidgets import (
    QWidget,
    QLabel,
    QVBoxLayout,
    QPushButton,
    QHBoxLayout,
    QSpacerItem,
    QSizePolicy,
    QScrollArea,
    QFileDialog,
    QMessageBox,
)
from PySide6.QtGui import QPixmap, QIcon
from PySide6.QtCore import Qt, QIODevice, QSaveFile
from assets import resources_rc  # noqa: F401  # registers Qt :/ resources


class SwitchImage(QWidget):
    def __init__(self, original, translated, parent=None):
        super().__init__(parent, Qt.Window)
        self.setAttribute(Qt.WA_DeleteOnClose)
        self.current_image = 0
        self.pixmap_tuple = (QPixmap.fromImage(original), QPixmap.fromImage(translated))
        self.initUI()

    def initUI(self):
        self.setWindowTitle("截图翻译 · 原图")
        self.setWindowIcon(QIcon(":/candy.ico"))
        self.layout = QVBoxLayout(self)
        self.layout.setContentsMargins(14, 14, 14, 12)
        self.layout.setSpacing(10)

        self.image_label = QLabel(self)
        self.image_label.setAccessibleName("截图原图或译图")
        self.image_label.setPixmap(self.pixmap_tuple[self.current_image])
        scroll = QScrollArea(self)
        scroll.setStyleSheet("QScrollArea { border: 1px solid #e4e4e7; border-radius: 8px; background: #fafafa; }")
        scroll.setWidget(self.image_label)
        self.layout.addWidget(scroll)
        self.button_layout = QHBoxLayout()
        self.button_layout.setSpacing(8)
        self.layout.addLayout(self.button_layout)

        spacer = QSpacerItem(40, 20, QSizePolicy.Expanding, QSizePolicy.Minimum)
        self.button_layout.addItem(spacer)

        self.toggle_button = QPushButton("切换原图 / 译图", self)
        self.toggle_button.setCursor(Qt.PointingHandCursor)
        self.toggle_button.clicked.connect(self.toggle_image)
        self.button_layout.addWidget(self.toggle_button)

        self.save_button = QPushButton("保存当前图片…", self)
        self.save_button.setProperty("primary", True)
        self.save_button.setCursor(Qt.PointingHandCursor)
        self.save_button.clicked.connect(self.save_image)
        self.button_layout.addWidget(self.save_button)

        self.close_button = QPushButton("关闭", self)
        self.close_button.setCursor(Qt.PointingHandCursor)
        self.close_button.clicked.connect(self.close)
        self.button_layout.addWidget(self.close_button)
        available = self.screen().availableGeometry().size()
        self.resize(min(900, int(available.width() * 0.85)), min(650, int(available.height() * 0.85)))

    def toggle_image(self):
        self.current_image = 1 - self.current_image
        self.image_label.setPixmap(self.pixmap_tuple[self.current_image])
        self.image_label.adjustSize()
        self.setWindowTitle("截图翻译 · " + ("原图" if self.current_image == 0 else "译图"))

    def save_image(self):
        name = "screenshot.png" if self.current_image == 0 else "translation.png"
        path, _ = QFileDialog.getSaveFileName(self, "保存当前图片", name, "PNG 图片 (*.png)")
        if not path:
            return
        output = QSaveFile(path)
        if (not output.open(QIODevice.WriteOnly)
                or not self.pixmap_tuple[self.current_image].save(output, "PNG")
                or not output.commit()):
            QMessageBox.warning(self, "保存失败", "无法写入图片，请检查路径和权限。")
