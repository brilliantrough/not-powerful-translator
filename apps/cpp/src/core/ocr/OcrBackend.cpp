#include "core/ocr/OcrBackend.h"

#include <stdexcept>

namespace Ocr {

const QList<BackendInfo> &backends() {
    static const QList<BackendInfo> items = {
        {"tesseract", "Tesseract", false, false, "预留：需要本机 Tesseract 和语言包；C++ 识别尚未接入。"},
        {"rapidocr", "RapidOCR", false, false, "预留：本地 PP-OCR 推理，模型和运行库尚未接入。"},
        {"rapidocrlite", "RapidOCRLite", false, false, "预留：共同 C++ 核心；Alpha 后端尚未接入。"},
        {"paddleocr", "PaddleOCR", false, false, "预留：本地 PaddleOCR 推理，尚未接入。"},
        {"windows_ocr", "Windows OCR", false, false, "预留：Windows 原生 OCR，尚未接入；不在 Linux 上回退。"},
        {"google_vision", "Google Cloud Vision", true, false, "预留：图像 API，会上传图片，可能产生费用；尚未接入。"},
        {"tencent_ocr", "腾讯云 OCR", true, false, "预留：图像 API，会上传图片，可能产生费用；尚未接入。"},
        {"openai_vision", "OpenAI 兼容视觉模型", true, false, "预留：视觉模型 API，需确认服务的图片处理与计费；尚未接入。"},
    };
    return items;
}

const BackendInfo *backendInfo(const QString &id) {
    for (const auto &info : backends()) {
        if (info.id == id)
            return &info;
    }
    return nullptr;
}

Result recognize(const QImage &, const QString &backend) {
    const auto *info = backendInfo(backend);
    if (!info)
        throw std::invalid_argument(("未知 OCR 后端：" + backend).toStdString());
    throw std::runtime_error((info->name + " 尚未接入 C++ 识别流程，当前截图仅预览和保存。").toStdString());
}

}
