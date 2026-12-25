#include "app/AppInstance.h"

#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <memory>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

namespace {

constexpr int kMaxIpcPayloadBytes = 256 * 1024;
constexpr int kMaxSelectionBytes = 64 * 1024;

#ifndef Q_OS_WIN
QByteArray truncateUtf8Safe(QByteArray data, int maxBytes) {
    if (data.size() <= maxBytes)
        return data;
    int end = maxBytes;
    // 回退跳过被截断的多字节 UTF-8 续字节（10xxxxxx）
    while (end > 0 && (static_cast<unsigned char>(data.at(end)) & 0xC0) == 0x80)
        --end;
    data.truncate(end);
    return data;
}

QString runClipboardTool(const QString &program, const QStringList &args) {
    const QString exe = QStandardPaths::findExecutable(program);
    if (exe.isEmpty())
        return {};
    QProcess proc;
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(exe, args);
    if (!proc.waitForStarted(250))
        return {};
    if (!proc.waitForFinished(700)) {
        proc.kill();
        proc.waitForFinished(200);
        return {};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return {};
    const QByteArray out = truncateUtf8Safe(proc.readAllStandardOutput(), kMaxSelectionBytes);
    return QString::fromUtf8(out).trimmed();
}

QString runWlPasteText(bool primary) {
    QStringList baseArgs;
    if (primary)
        baseArgs << QStringLiteral("--primary");
    baseArgs << QStringLiteral("--no-newline");

    QString text = runClipboardTool(
        QStringLiteral("wl-paste"),
        QStringList(baseArgs) << QStringLiteral("--type") << QStringLiteral("text/plain;charset=utf-8"));
    if (!text.isEmpty())
        return text;
    return runClipboardTool(
        QStringLiteral("wl-paste"),
        QStringList(baseArgs) << QStringLiteral("--type") << QStringLiteral("text/plain"));
}
#endif

} // namespace

AppInstance::AppInstance(QObject *parent) : QObject(parent) {}

AppInstance::~AppInstance() {
    stopListening();
}

QString AppInstance::serverName() {
#ifdef Q_OS_WIN
    QString user = qEnvironmentVariable("USERNAME");
    user.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")));
    if (user.isEmpty())
        user = QStringLiteral("default");
    return QStringLiteral("not-powerful-translator-ipc-%1").arg(user);
#else
    const QString base = QStringLiteral("not-powerful-translator-ipc-%1")
        .arg(static_cast<qulonglong>(::getuid()));
    const QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (!runtimeDir.isEmpty() && QDir(runtimeDir).exists())
        return QDir(runtimeDir).filePath(base);
    return base;
#endif
}

QByteArray AppInstance::encodeCommand(const QString &cmd, const QString &text) {
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), cmd);
    obj.insert(QStringLiteral("text"), text);
    QByteArray raw = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    raw.append('\n');
    return raw;
}

bool AppInstance::decodeCommand(const QByteArray &payload, QString &cmdOut, QString &textOut) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload.trimmed(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const QJsonObject obj = doc.object();
    const QString cmd = obj.value(QStringLiteral("cmd")).toString().trimmed();
    if (cmd.isEmpty())
        return false;
    cmdOut = cmd;
    textOut = obj.value(QStringLiteral("text")).toString();
    return true;
}

bool AppInstance::trySendCommand(const QString &cmd, const QString &text) {
    const QByteArray payload = encodeCommand(cmd, text);
    if (payload.size() > kMaxIpcPayloadBytes)
        return false;

    QLocalSocket socket;
    socket.connectToServer(serverName(), QIODevice::WriteOnly);
    if (!socket.waitForConnected(350))
        return false;
    if (socket.write(payload) != payload.size())
        return false;
    socket.flush();

    QElapsedTimer deadline;
    deadline.start();
    while (socket.bytesToWrite() > 0 && deadline.elapsed() < 1500) {
        if (!socket.waitForBytesWritten(250))
            break;
    }
    const bool allWritten = (socket.bytesToWrite() == 0);
    socket.disconnectFromServer();
    return allWritten;
}

bool AppInstance::startListening() {
    stopListening();
    server_ = new QLocalServer(this);
    server_->setSocketOptions(QLocalServer::UserAccessOption);
    const QString name = serverName();
    if (!server_->listen(name)) {
        // 确认旧实例不可达后再清理残留 socket
        if (trySendCommand(QStringLiteral("ping"))) {
            delete server_;
            server_ = nullptr;
            return false;
        }
        QLocalServer::removeServer(name);
        if (!server_->listen(name)) {
            delete server_;
            server_ = nullptr;
            return false;
        }
    }
    connect(server_, &QLocalServer::newConnection, this, &AppInstance::onNewConnection);
    return true;
}

void AppInstance::stopListening() {
    if (server_) {
        server_->close();
        delete server_;
        server_ = nullptr;
    }
}

void AppInstance::onNewConnection() {
    while (server_ && server_->hasPendingConnections()) {
        QPointer<QLocalSocket> client(server_->nextPendingConnection());
        if (!client)
            continue;
        auto buffer = std::make_shared<QByteArray>();
        auto handled = std::make_shared<bool>(false);

        auto processIncoming = [this, client, buffer, handled]() {
            if (!client || *handled)
                return;
            if (buffer->size() < kMaxIpcPayloadBytes)
                buffer->append(client->read(kMaxIpcPayloadBytes - buffer->size()));
            const qsizetype nl = buffer->indexOf('\n');
            if (nl < 0) {
                if (buffer->size() >= kMaxIpcPayloadBytes) {
                    *handled = true;
                    client->disconnectFromServer();
                }
                return;
            }
            *handled = true;
            const QByteArray frame = buffer->left(nl);
            buffer->clear();
            client->disconnectFromServer();

            QString cmd;
            QString text;
            if (decodeCommand(frame, cmd, text) && cmd != QStringLiteral("ping"))
                emit commandReceived(cmd, text);
        };

        QTimer::singleShot(2000, client.data(), [client]() {
            if (client)
                client->disconnectFromServer();
        });
        connect(client.data(), &QLocalSocket::readyRead, this, processIncoming);
        connect(client.data(), &QLocalSocket::disconnected, client.data(), &QObject::deleteLater);
        if (client->bytesAvailable() > 0)
            processIncoming();
    }
}

QString AppInstance::readSystemSelection(bool fallbackToClipboard) {
#ifndef Q_OS_WIN
    const bool isWayland = !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty()
        || QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive);
    if (isWayland) {
        const QString text = runWlPasteText(true);
        if (!text.isEmpty())
            return text;
    } else {
        QString text = runClipboardTool(QStringLiteral("xclip"), {QStringLiteral("-o"), QStringLiteral("-selection"), QStringLiteral("primary")});
        if (!text.isEmpty())
            return text;
        text = runClipboardTool(QStringLiteral("xsel"), {QStringLiteral("-op")});
        if (!text.isEmpty())
            return text;
    }
#endif
    if (auto *clipboard = QGuiApplication::clipboard()) {
        if (clipboard->supportsSelection()) {
            const QString primary = clipboard->text(QClipboard::Selection).trimmed();
            if (!primary.isEmpty())
                return primary;
        }
        if (fallbackToClipboard) {
            const QString clip = clipboard->text(QClipboard::Clipboard).trimmed();
            if (!clip.isEmpty())
                return clip;
        }
    }
#ifndef Q_OS_WIN
    if (fallbackToClipboard && isWayland)
        return runWlPasteText(false);
#endif
    return {};
}

bool AppInstance::shouldTranslateEn2Zh(const QString &text) {
    int cjkCount = 0;
    int latinCount = 0;
    for (const QChar ch : text) {
        const ushort code = ch.unicode();
        if ((code >= 0x4E00 && code <= 0x9FFF)
            || (code >= 0x3400 && code <= 0x4DBF)
            || (code >= 0xF900 && code <= 0xFAFF)) {
            ++cjkCount;
        } else if ((code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z')) {
            ++latinCount;
        }
    }
    if (cjkCount == 0)
        return true;
    // 中文占主体（中文字符数 * 2 >= 英文字母数）时走汉译英，否则走英译汉
    return !(cjkCount * 2 >= latinCount);
}
