"""OCR 后端目录与识别结果；坐标为原图像素，置信度为 0–1 或 None。"""

from dataclasses import dataclass, field

from PySide6.QtCore import QSize
from PySide6.QtGui import QPolygonF


@dataclass
class BackendInfo:
    name: str
    remote: bool
    implemented: bool
    description: str


BACKENDS = {
    "tesseract": BackendInfo("Tesseract", False, True, "已接入；需要本机 Tesseract 和对应语言包。"),
    "rapidocr": BackendInfo("RapidOCR", False, False, "预留：本地 PP-OCR 推理，模型和运行库尚未接入。"),
    "rapidocrlite": BackendInfo("RapidOCRLite", False, False, "预留：共同 C++ 核心；Alpha 后端尚未接入。"),
    "paddleocr": BackendInfo("PaddleOCR", False, False, "预留：本地 PaddleOCR 推理，尚未接入。"),
    "windows_ocr": BackendInfo("Windows OCR", False, False, "预留：Windows 原生 OCR，尚未接入；不在 Linux 上回退。"),
    "google_vision": BackendInfo("Google Cloud Vision", True, False, "预留：图像 API，会上传图片，可能产生费用；尚未接入。"),
    "tencent_ocr": BackendInfo("腾讯云 OCR", True, False, "预留：图像 API，会上传图片，可能产生费用；尚未接入。"),
    "openai_vision": BackendInfo("OpenAI 兼容视觉模型", True, False, "预留：视觉模型 API，需确认服务的图片处理与计费；尚未接入。"),
}


@dataclass
class OcrWord:
    text: str
    polygon: QPolygonF
    confidence: float | None = None
    paragraph: int = 0
    line: int = 0


@dataclass
class OcrBlock:
    text: str
    words: list[OcrWord] = field(default_factory=list)


@dataclass
class OcrResult:
    image_size: QSize
    blocks: list[OcrBlock]


def recognize_text(image_name, backend="tesseract") -> OcrResult:
    info = BACKENDS.get(backend)
    if info is None:
        raise ValueError(f"未知 OCR 后端：{backend}")
    if backend == "tesseract":
        from .ocr_process import recognize_tesseract

        return recognize_tesseract(image_name)
    raise NotImplementedError(f"{info.name} 尚未接入，请在 OCR 设置中选择已接入的本地后端。")
