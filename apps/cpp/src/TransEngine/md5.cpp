#include "TransEngine/md5.h"
#include <QByteArray>
#include <QCryptographicHash>

std::string computeMD5(const std::string& input) {
    return QCryptographicHash::hash(QByteArray::fromStdString(input), QCryptographicHash::Md5)
        .toHex().toStdString();
}
