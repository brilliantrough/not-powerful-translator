#pragma once

#include <QImage>
#include <QList>
#include <QPolygonF>
#include <QSize>
#include <QString>
#include <optional>

namespace Ocr {

struct BackendInfo {
    QString id;
    QString name;
    bool remote;
    bool implemented;
    QString description;
};

// 文字多边形使用原图像素坐标，置信度为 0–1 或缺省。
struct Word {
    QString text;
    QPolygonF polygon;
    std::optional<double> confidence;
    int paragraph = 0;
    int line = 0;
};

struct Block {
    QString text;
    QList<Word> words;
};

struct Result {
    QSize imageSize;
    QList<Block> blocks;
};

const QList<BackendInfo> &backends();
const BackendInfo *backendInfo(const QString &id);
Result recognize(const QImage &image, const QString &backend);

}
