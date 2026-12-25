from PySide6.QtCore import QDir, QObject, QTemporaryDir, QThread, Signal
from PySide6.QtGui import QImage

from app.runtime_state import Settings, setProxy
from core.engines.registry import create_engine, find_engine_spec
from core.ocr import recognize_text, render_translation
from desktop.capture import ScreenCapture
from ui.widgets.image_viewer import SwitchImage


class ImageWorker(QThread):
    def __init__(self, work, parent):
        super().__init__(parent)
        self.work = work
        self.result = None
        self.error = ""

    def run(self):
        try:
            self.result = self.work()
        except Exception as error:
            self.error = str(error)


class ScreenCaptureTool(QObject):
    sst_finished = Signal()
    sst_begin = Signal()
    sst_failed = Signal(str)
    sst_canceled = Signal()

    def __init__(self, parent=None):
        super().__init__(parent)
        self.window = parent
        self.engine: str = "Google"
        self.ocr_backend = "tesseract"
        self.text_todo = ""
        self.text_trans = ""
        self.show_image_pool = set()
        self.busy = False
        self.closing = False
        self.worker = None
        self.requests = {}
        self.translator = None
        self.work_dir = None
        self.capture = ScreenCapture(self)
        self.capture.captured.connect(self._captured)
        self.capture.failed.connect(self._failed)
        self.capture.canceled.connect(self._canceled)
        if parent:
            self.sst_finished.connect(parent.sst_finished_slot)
            self.sst_begin.connect(parent.sst_begin_slot)
            self.sst_failed.connect(parent.sst_failed_slot)
            self.sst_canceled.connect(parent.sst_canceled_slot)

    def start(self):
        if not self.busy and not self.closing:
            self.busy = True
            self.capture.start(self.window)

    def _captured(self, image):
        self.busy = False
        self.performOCR(image)

    def _canceled(self):
        self.busy = False
        if not self.closing:
            self.sst_canceled.emit()

    def performOCR(self, image):
        if self.busy or self.closing:
            return
        self.busy = True
        self.original_image = QImage(image) if isinstance(image, QImage) else QImage(str(image))
        self.work_dir = QTemporaryDir(QDir.tempPath() + "/npt-capture-XXXXXX")
        self.image_path = self.work_dir.filePath("screenshot.png")
        if not self.work_dir.isValid() or not self.original_image.save(self.image_path):
            self._failed("无法准备 OCR 图片")
            return
        self.translation_engine = self.engine
        backend = self.ocr_backend
        self.sst_begin.emit()
        self._run_image_work(lambda: recognize_text(self.image_path, backend), self._recognized)

    def _run_image_work(self, work, completed):
        worker = ImageWorker(work, self)
        self.worker = worker
        worker.finished.connect(lambda: self._image_work_finished(worker, completed))
        worker.start()

    def _image_work_finished(self, worker, completed):
        self.worker = None
        worker.deleteLater()
        if self.closing:
            return
        if worker.error:
            self._failed("截图翻译失败：" + worker.error)
        else:
            completed(worker.result)

    def _recognized(self, result):
        self.ocr_result = result
        self.blocks = [block.text for block in result.blocks]
        if not self.blocks:
            self._failed("未识别到文字")
            return
        self.translations = [""] * len(self.blocks)
        spec = find_engine_spec(self.translation_engine)
        self.translator = create_engine(spec.id, Settings)
        if spec.id == "OpenAI":
            self.translator.stream_flag = False
        setProxy(self.translator)
        for index, text in enumerate(self.blocks):
            request = self.translator.en2zh(text)
            self.requests[index] = request
            request.finished.connect(lambda text, status, index=index: self._translated(index, text, status))

    def _translated(self, index, text, status):
        if index not in self.requests:
            return
        self.requests.pop(index)
        if status != "成功":
            self._failed(status)
            return
        self.translations[index] = text
        if not self.requests:
            self.translator.deleteLater()
            self.translator = None
            self._run_image_work(lambda: render_translation(
                self.image_path, self.ocr_result, self.translations, self.work_dir.path()), self._rendered)

    def _rendered(self, result):
        self.text_todo, self.text_trans = result
        translated = QImage(self.work_dir.filePath("screenshot_text.png"))
        if translated.isNull():
            self._failed("无法读取译图")
            return
        viewer = SwitchImage(self.original_image, translated, self.window)
        self.show_image_pool.add(viewer)
        viewer.destroyed.connect(lambda: self.show_image_pool.discard(viewer))
        self._clean_images()
        self.busy = False
        viewer.show()
        self.sst_finished.emit()

    def _cancel_requests(self):
        requests, self.requests = self.requests, {}
        for request in requests.values():
            request.cancel()
        if self.translator is not None:
            self.translator.deleteLater()
            self.translator = None

    def _failed(self, status):
        self._cancel_requests()
        self._clean_images()
        self.busy = False
        if not self.closing:
            self.sst_failed.emit(status)

    def _clean_images(self):
        if self.work_dir is not None:
            self.work_dir.remove()
            self.work_dir = None
        self.original_image = QImage()

    def shutdown(self):
        self.closing = True
        self.capture.cancel(restore=False)
        self._cancel_requests()
        if self.worker is not None:
            self.worker.wait()
        self._clean_images()
        for viewer in list(self.show_image_pool):
            viewer.close()
