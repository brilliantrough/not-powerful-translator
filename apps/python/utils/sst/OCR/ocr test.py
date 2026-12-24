"""用截图翻译的正式异步流程处理当前目录的 screenshot.png。"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))

from PySide6.QtWidgets import QApplication
from PySide6.QtNetwork import QNetworkProxyFactory
from utils.sst import ScreenCaptureTool


if __name__ == "__main__":
    app = QApplication([])
    QNetworkProxyFactory.setUseSystemConfiguration(True)
    tool = ScreenCaptureTool()
    tool.sst_failed.connect(lambda status: (print(status), app.exit(1)))
    tool.performOCR("screenshot.png")
    app.aboutToQuit.connect(tool.shutdown)
    sys.exit(app.exec())
