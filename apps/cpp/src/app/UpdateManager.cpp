#include "app/UpdateManager.h"

#include "app/Settings.h"
#include "core/engines/BasicEngine.h"
#include "ui/UiTheme.h"
#include "app/Version.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QShowEvent>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

namespace {

QString formatSizeMb(qint64 bytes) {
    if (bytes <= 0)
        return QString();
    return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB");
}

QNetworkProxy currentAppProxy() {
    return BasicEngine::proxy_flag
        ? QNetworkProxy(QNetworkProxy::HttpProxy, QString::fromStdString(BasicEngine::proxy_address), BasicEngine::proxy_port)
        : QNetworkProxy();
}

} // namespace

ReleaseAssetInfo ReleaseInfo::preferredAssetForPlatform(bool isWindows, bool runningAsAppImage) const {
    if (isWindows) {
        if (!installerAsset.downloadUrl.isEmpty())
            return installerAsset;
        return portableAsset;
    }
    if (runningAsAppImage && !linuxAppImageAsset.downloadUrl.isEmpty())
        return linuxAppImageAsset;
    if (!linuxPortableAsset.downloadUrl.isEmpty())
        return linuxPortableAsset;
    return linuxAppImageAsset;
}

ReleaseAssetInfo ReleaseInfo::preferredAsset() const {
#ifdef Q_OS_WIN
    return preferredAssetForPlatform(true, false);
#else
    const bool runningAsAppImage = !qEnvironmentVariable("APPIMAGE").trimmed().isEmpty();
    return preferredAssetForPlatform(false, runningAsAppImage);
#endif
}

UpdateManager::UpdateManager(QObject *parent) : QObject(parent), network_(this) {
    applyProxy();
}

UpdateManager::~UpdateManager() {
    cancelAll();
}

void UpdateManager::applyProxy() {
    network_.setProxy(currentAppProxy());
}

QString UpdateManager::normalizeVersion(const QString &raw) {
    QString v = raw.trimmed();
    if (v.startsWith('v') || v.startsWith('V'))
        v.remove(0, 1);
    const int dash = v.indexOf('-');
    if (dash > 0)
        v = v.left(dash);
    return v.trimmed();
}

int UpdateManager::compareVersions(const QString &a, const QString &b) {
    const QStringList pa = normalizeVersion(a).split('.');
    const QStringList pb = normalizeVersion(b).split('.');
    const int count = std::max(pa.size(), pb.size());
    for (int i = 0; i < count; ++i) {
        const int va = i < pa.size() ? pa.at(i).toInt() : 0;
        const int vb = i < pb.size() ? pb.at(i).toInt() : 0;
        if (va != vb)
            return va < vb ? -1 : 1;
    }
    return 0;
}

bool UpdateManager::isNewerVersion(const QString &remoteVersion, const QString &currentVersion) {
    return compareVersions(remoteVersion, currentVersion) > 0;
}

QString UpdateManager::sanitizeAssetFileName(const QString &rawName) {
    const QString trimmed = rawName.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > 128)
        return {};
    if (trimmed == QStringLiteral(".") || trimmed == QStringLiteral("..") || trimmed.contains(QStringLiteral("..")))
        return {};
    if (trimmed.contains('/') || trimmed.contains('\\') || trimmed.contains(':'))
        return {};
    static const QRegularExpression safeRe(QStringLiteral("^[A-Za-z0-9._-]+$"));
    if (!safeRe.match(trimmed).hasMatch())
        return {};
    return trimmed;
}

bool UpdateManager::isAllowedHttpsUrl(const QUrl &url, bool githubHostOnly) {
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0)
        return false;
    const QString host = url.host().toLower();
    if (host.isEmpty())
        return false;
    if (!githubHostOnly)
        return true;
    return host == QStringLiteral("github.com")
        || host.endsWith(QStringLiteral(".github.com"))
        || host.endsWith(QStringLiteral(".githubusercontent.com"));
}

ReleaseInfo UpdateManager::parseGitHubRelease(const QByteArray &jsonBytes) {
    ReleaseInfo info;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes);
    if (!doc.isObject())
        return info;
    const QJsonObject root = doc.object();
    info.tagName = root.value(QStringLiteral("tag_name")).toString().trimmed();
    info.version = normalizeVersion(info.tagName);
    info.title = root.value(QStringLiteral("name")).toString().trimmed();
    if (info.title.isEmpty())
        info.title = info.tagName;
    info.notes = root.value(QStringLiteral("body")).toString().trimmed();

    const QUrl htmlUrl(root.value(QStringLiteral("html_url")).toString().trimmed());
    if (isAllowedHttpsUrl(htmlUrl, true))
        info.htmlUrl = htmlUrl.toString();

    const QJsonArray assets = root.value(QStringLiteral("assets")).toArray();
    for (const QJsonValue &val : assets) {
        const QJsonObject obj = val.toObject();
        const QString safeName = sanitizeAssetFileName(obj.value(QStringLiteral("name")).toString());
        const QUrl downloadUrl(obj.value(QStringLiteral("browser_download_url")).toString().trimmed());
        const qint64 sz = static_cast<qint64>(obj.value(QStringLiteral("size")).toDouble(0));
        if (safeName.isEmpty() || !isAllowedHttpsUrl(downloadUrl, false))
            continue;
        const QString low = safeName.toLower();
        if (low == QStringLiteral("sha256sums.txt") || low.endsWith(QStringLiteral("sha256.txt"))) {
            info.checksumAsset = {safeName, downloadUrl.toString(), sz};
        } else if (low.endsWith(QStringLiteral(".exe"))
                   && (low.contains(QStringLiteral("setup")) || low.contains(QStringLiteral("installer")))) {
            info.installerAsset = {safeName, downloadUrl.toString(), sz};
        } else if (low.endsWith(QStringLiteral(".zip"))
                   && (low.contains(QStringLiteral("win")) || low.contains(QStringLiteral("portable")))) {
            info.portableAsset = {safeName, downloadUrl.toString(), sz};
        } else if (low.endsWith(QStringLiteral(".appimage"))) {
            info.linuxAppImageAsset = {safeName, downloadUrl.toString(), sz};
        } else if (low.endsWith(QStringLiteral(".tar.gz")) && low.contains(QStringLiteral("linux"))) {
            info.linuxPortableAsset = {safeName, downloadUrl.toString(), sz};
        }
    }
    return info;
}

QString UpdateManager::parseSha256ForFile(const QByteArray &sumsBytes, const QString &fileName) {
    const QString text = QString::fromUtf8(sumsBytes);
    const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
    static const QRegularExpression re(QStringLiteral("^([0-9a-fA-F]{64})\\s+\\*?(.+)$"));
    for (const QString &line : lines) {
        const auto m = re.match(line.trimmed());
        if (!m.hasMatch())
            continue;
        const QString hash = m.captured(1).toLower();
        const QString name = QFileInfo(m.captured(2).trimmed()).fileName();
        if (name.compare(fileName, Qt::CaseInsensitive) == 0)
            return hash;
    }
    return {};
}

void UpdateManager::checkForUpdates(bool silent) {
    cancelAll();
    applyProxy();

    const QUrl url(QStringLiteral("https://api.github.com/repos/%1/%2/releases/latest")
                       .arg(QStringLiteral(NPT_GITHUB_OWNER), QStringLiteral(NPT_GITHUB_REPO)));
    QNetworkRequest req(url);
    req.setTransferTimeout(12000);
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("NotPowerfulTranslator/%1").arg(QStringLiteral(NPT_VERSION_STR)));

    QNetworkReply *reply = network_.get(req);
    checkReply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, silent] {
        const bool isCurrent = (checkReply_ == reply);
        if (isCurrent)
            checkReply_.clear();
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        reply->deleteLater();

        if (!isCurrent || err == QNetworkReply::OperationCanceledError)
            return;

        if (httpCode == 404) {
            emit upToDate(QStringLiteral(NPT_VERSION_STR), silent);
            return;
        }
        if (err != QNetworkReply::NoError) {
            emit checkFailed(QStringLiteral("检查更新失败：%1").arg(errStr), silent);
            return;
        }

        const ReleaseInfo info = parseGitHubRelease(body);
        if (info.version.isEmpty()) {
            emit checkFailed(QStringLiteral("GitHub Release 响应缺少版本号。"), silent);
            return;
        }

        if (isNewerVersion(info.version, QStringLiteral(NPT_VERSION_STR))) {
            if (silent && info.version.toStdString() == Settings::SKIPPED_UPDATE_VERSION) {
                emit upToDate(QStringLiteral(NPT_VERSION_STR), silent);
                return;
            }
            emit updateAvailable(info, silent);
        } else {
            emit upToDate(QStringLiteral(NPT_VERSION_STR), silent);
        }
    });
}

void UpdateManager::cancelAll() {
    if (checkReply_) {
        auto *r = checkReply_.data();
        checkReply_.clear();
        r->abort();
    }
}

void UpdateManager::showUpdateDialog(const ReleaseInfo &info, QWidget *parentWidget) {
    if (activeDialog_) {
        activeDialog_->raise();
        activeDialog_->activateWindow();
        return;
    }
    auto *dlg = new UpdateDialog(info, parentWidget);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    activeDialog_ = dlg;
    connect(dlg, &UpdateDialog::installStartedAndShouldQuit, this, &UpdateManager::restartRequiredForUpdate);
    dlg->show();
}

// ============================================================================
// UpdateDialog
// ============================================================================

UpdateDialog::UpdateDialog(const ReleaseInfo &info, QWidget *parent)
    : QDialog(parent), info_(info), network_(this) {
    setWindowTitle(tr("发现新版本 · Not Powerful Translator"));
    setWindowIcon(QIcon(QStringLiteral(":/IDI_ICON1")));
    setMinimumSize(520, 380);
    resize(540, 420);
    applyProxy();

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 18);
    root->setSpacing(12);

    auto *titleRow = new QHBoxLayout();
    titleRow->setSpacing(10);
    auto *titleLbl = new QLabel(tr("发现新版本 v%1").arg(info_.version), this);
    titleLbl->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700; color: #18181b;"));
    auto *verBadge = new QLabel(tr("当前 v%1 → v%2").arg(QStringLiteral(NPT_VERSION_STR), info_.version), this);
    verBadge->setObjectName(QStringLiteral("engineBadge"));
    titleRow->addWidget(titleLbl);
    titleRow->addWidget(verBadge);
    titleRow->addStretch();
    root->addLayout(titleRow);

    auto *notesLabel = new QLabel(tr("更新说明："), this);
    notesLabel->setStyleSheet(QStringLiteral("font-size: 12px; color: #71717a;"));
    root->addWidget(notesLabel);

    auto *notesView = new QTextBrowser(this);
    notesView->setOpenExternalLinks(true);
    notesView->document()->setDefaultFont(UiTheme::makeUiFont(10.0));
    notesView->setPlainText(info_.notes.isEmpty() ? tr("此版本未附带详细更新日志。") : info_.notes);
    root->addWidget(notesView, 1);

    statusLabel_ = new QLabel(this);
    statusLabel_->setWordWrap(true);
    statusLabel_->setStyleSheet(QStringLiteral("font-size: 12px; color: #52525b;"));
    const ReleaseAssetInfo chosen = info_.preferredAsset();
    if (!chosen.name.isEmpty()) {
        const QString sz = formatSizeMb(chosen.sizeBytes);
        statusLabel_->setText(sz.isEmpty()
            ? tr("更新包：%1").arg(chosen.name)
            : tr("更新包：%1（%2）").arg(chosen.name, sz));
    } else {
        statusLabel_->setText(tr("此 Release 未附带当前平台的安装包，可前往 GitHub 发布页手动下载。"));
    }
    root->addWidget(statusLabel_);

    progressBar_ = new QProgressBar(this);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->hide();
    root->addWidget(progressBar_);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);

    skipBtn_ = new QPushButton(tr("跳过此版本"), this);
    skipBtn_->setCursor(Qt::PointingHandCursor);
    connect(skipBtn_, &QPushButton::clicked, this, [this] {
        Settings::SKIPPED_UPDATE_VERSION = info_.version.toStdString();
        Settings::write_settings();
        close();
    });
    btnRow->addWidget(skipBtn_);

    openWebBtn_ = new QPushButton(tr("打开发布页"), this);
    openWebBtn_->setCursor(Qt::PointingHandCursor);
    openWebBtn_->setEnabled(!info_.htmlUrl.isEmpty());
    connect(openWebBtn_, &QPushButton::clicked, this, [this] {
        const QUrl url(info_.htmlUrl);
        if (UpdateManager::isAllowedHttpsUrl(url, true))
            QDesktopServices::openUrl(url);
    });
    btnRow->addWidget(openWebBtn_);
    btnRow->addStretch();

    laterBtn_ = new QPushButton(tr("稍后提醒"), this);
    laterBtn_->setCursor(Qt::PointingHandCursor);
    connect(laterBtn_, &QPushButton::clicked, this, [this] {
        if (activeReply_) {
            cancelDownload();
        } else {
            close();
        }
    });
    btnRow->addWidget(laterBtn_);

    updateBtn_ = new QPushButton(tr("立即更新"), this);
    updateBtn_->setProperty("primary", true);
    updateBtn_->setCursor(Qt::PointingHandCursor);
    updateBtn_->setEnabled(info_.hasDirectDownload());
    connect(updateBtn_, &QPushButton::clicked, this, &UpdateDialog::startDownload);
    btnRow->addWidget(updateBtn_);

    root->addLayout(btnRow);
    UiTheme::applyWindowsTitlebarStyle(this);
}

UpdateDialog::~UpdateDialog() {
    abortActiveReply();
}

void UpdateDialog::abortActiveReply() {
    if (activeReply_) {
        auto *r = activeReply_.data();
        activeReply_.clear();
        r->abort();
    }
}

void UpdateDialog::resetUiAfterFailure(const QString &message) {
    progressBar_->hide();
    updateBtn_->setEnabled(info_.hasDirectDownload());
    skipBtn_->setEnabled(true);
    laterBtn_->setText(tr("稍后提醒"));
    statusLabel_->setText(message);
}

void UpdateDialog::showEvent(QShowEvent *event) {
    QDialog::showEvent(event);
    UiTheme::applyWindowsTitlebarStyle(this);
}

void UpdateDialog::closeEvent(QCloseEvent *event) {
    abortActiveReply();
    QDialog::closeEvent(event);
}

void UpdateDialog::reject() {
    abortActiveReply();
    QDialog::reject();
    deleteLater();
}

void UpdateDialog::applyProxy() {
    network_.setProxy(currentAppProxy());
}

void UpdateDialog::startDownload() {
    const ReleaseAssetInfo asset = info_.preferredAsset();
    if (asset.downloadUrl.isEmpty() || UpdateManager::sanitizeAssetFileName(asset.name).isEmpty()) {
        const QUrl url(info_.htmlUrl);
        if (UpdateManager::isAllowedHttpsUrl(url, true))
            QDesktopServices::openUrl(url);
        close();
        return;
    }

    applyProxy();
    updateBtn_->setEnabled(false);
    skipBtn_->setEnabled(false);
    laterBtn_->setText(tr("取消下载"));
    progressBar_->setRange(0, 0);
    progressBar_->show();
    statusLabel_->setText(tr("正在准备下载 %1…").arg(asset.name));

    if (!info_.checksumAsset.downloadUrl.isEmpty()) {
        fetchChecksumThenDownload(asset);
    } else {
        downloadAsset(asset, {});
    }
}

void UpdateDialog::cancelDownload() {
    abortActiveReply();
    resetUiAfterFailure(tr("已取消下载。"));
}

void UpdateDialog::fetchChecksumThenDownload(const ReleaseAssetInfo &asset) {
    QNetworkRequest req(QUrl(info_.checksumAsset.downloadUrl));
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("NotPowerfulTranslator/%1").arg(QStringLiteral(NPT_VERSION_STR)));

    QNetworkReply *reply = network_.get(req);
    activeReply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, asset] {
        const bool isCurrent = (activeReply_ == reply);
        if (isCurrent)
            activeReply_.clear();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (!isCurrent || err == QNetworkReply::OperationCanceledError)
            return;
        if (err != QNetworkReply::NoError) {
            resetUiAfterFailure(tr("获取校验文件 SHA256SUMS.txt 失败，已中止自动更新。"));
            return;
        }
        const QString expected = UpdateManager::parseSha256ForFile(bytes, asset.name);
        if (expected.isEmpty()) {
            resetUiAfterFailure(tr("SHA256SUMS.txt 中未找到 %1 的校验值，已中止自动更新。").arg(asset.name));
            return;
        }
        downloadAsset(asset, expected);
    });
}

void UpdateDialog::downloadAsset(const ReleaseAssetInfo &asset, const QString &expectedSha256) {
    const QString safeName = UpdateManager::sanitizeAssetFileName(asset.name);
    if (safeName.isEmpty()) {
        resetUiAfterFailure(tr("更新包文件名不合法，已中止更新。"));
        return;
    }

    const QString runId = QUuid::createUuid().toString(QUuid::Id128);
    const QString tempDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
        + QStringLiteral("/not-powerful-translator-update/") + runId;
    if (!QDir().mkpath(tempDir)) {
        resetUiAfterFailure(tr("无法创建更新临时目录，请检查磁盘权限。"));
        return;
    }
    const QString targetPath = QDir(tempDir).filePath(safeName);

    QNetworkRequest req(QUrl(asset.downloadUrl));
    req.setTransferTimeout(120000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("NotPowerfulTranslator/%1").arg(QStringLiteral(NPT_VERSION_STR)));

    QNetworkReply *reply = network_.get(req);
    activeReply_ = reply;

    connect(reply, &QNetworkReply::downloadProgress, this, [this, safeName](qint64 received, qint64 total) {
        if (total > 0) {
            progressBar_->setRange(0, 100);
            progressBar_->setValue(static_cast<int>((received * 100) / total));
            statusLabel_->setText(tr("正在下载 %1：%2 / %3")
                .arg(safeName, formatSizeMb(received), formatSizeMb(total)));
        } else {
            progressBar_->setRange(0, 0);
            statusLabel_->setText(tr("正在下载 %1：%2").arg(safeName, formatSizeMb(received)));
        }
    });

    connect(reply, &QNetworkReply::finished, this, [this, reply, safeName, targetPath, expectedSha256] {
        const bool isCurrent = (activeReply_ == reply);
        if (isCurrent)
            activeReply_.clear();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray payload = reply->readAll();
        reply->deleteLater();

        if (!isCurrent || err == QNetworkReply::OperationCanceledError)
            return;
        if (err != QNetworkReply::NoError || payload.isEmpty()) {
            resetUiAfterFailure(tr("下载失败：%1").arg(errStr));
            return;
        }

        if (!expectedSha256.isEmpty()) {
            const QString actual = QString::fromLatin1(
                QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex()).toLower();
            if (actual != expectedSha256.toLower()) {
                resetUiAfterFailure(tr("校验失败：安装包 SHA-256 不匹配，已中止更新。"));
                return;
            }
        }

        QSaveFile out(targetPath);
        if (!out.open(QIODevice::WriteOnly) || out.write(payload) != payload.size() || !out.commit()) {
            resetUiAfterFailure(tr("保存安装包失败，请检查临时目录权限。"));
            return;
        }

        launchInPlaceUpdate(targetPath, safeName);
    });
}

void UpdateDialog::fallbackSaveToDownloads(const QString &downloadedFilePath, const QString &safeName, bool makeExecutable) {
    QString downloadsDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (downloadsDir.isEmpty())
        downloadsDir = QDir::homePath();
    QDir().mkpath(downloadsDir);
    const QString destPath = QDir(downloadsDir).filePath(safeName);

    QFile src(downloadedFilePath);
    if (!src.open(QIODevice::ReadOnly)) {
        resetUiAfterFailure(tr("读取下载文件失败，请点击「打开发布页」手动下载。"));
        return;
    }
    const QByteArray bytes = src.readAll();
    src.close();

    QSaveFile dst(destPath);
    if (!dst.open(QIODevice::WriteOnly) || dst.write(bytes) != bytes.size() || !dst.commit()) {
        resetUiAfterFailure(tr("无法保存到 %1，请检查目录权限。").arg(destPath));
        return;
    }
    if (makeExecutable) {
        QFile::setPermissions(
            destPath,
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                | QFileDevice::ReadOther | QFileDevice::ExeOther);
    }
    QFile::remove(downloadedFilePath);
    resetUiAfterFailure(tr("当前目录无写权限或非打包安装，已将新版保存到：%1").arg(destPath));
    QDesktopServices::openUrl(QUrl::fromLocalFile(downloadsDir));
}

void UpdateDialog::launchInPlaceUpdate(const QString &downloadedFilePath, const QString &safeName) {
#ifdef Q_OS_WIN
    const bool isInstaller = safeName.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive);
    if (isInstaller) {
        statusLabel_->setText(tr("下载完成，正在启动安装程序原地升级…"));
        const QStringList args = {
            QStringLiteral("/SILENT"),
            QStringLiteral("/CLOSEAPPLICATIONS"),
            QStringLiteral("/RESTARTAPPLICATIONS")
        };
        if (!QProcess::startDetached(downloadedFilePath, args)) {
            resetUiAfterFailure(tr("无法启动安装程序，请点击「打开发布页」手动安装。"));
            return;
        }
        emit installStartedAndShouldQuit();
        close();
        return;
    }

    // 便携版 .zip：写静态 UTF-8 BOM PowerShell 脚本，全部路径经独立参数传入并用 -LiteralPath 避免通配/注入
    const QString appDir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
    const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const QString zipPath = QDir::toNativeSeparators(downloadedFilePath);
    const QString workDir = QFileInfo(downloadedFilePath).absolutePath();
    const QString scriptPath = QDir::toNativeSeparators(workDir + QStringLiteral("/apply_update.ps1"));
    const qint64 pid = QCoreApplication::applicationPid();

    static const char *kUpdaterPs1 =
        "param(\r\n"
        "    [int]$PidToWait,\r\n"
        "    [string]$ZipPath,\r\n"
        "    [string]$AppDir,\r\n"
        "    [string]$ExePath\r\n"
        ")\r\n"
        "$ErrorActionPreference = 'Stop'\r\n"
        "for ($i = 0; $i -lt 60; $i++) {\r\n"
        "    if (-not (Get-Process -Id $PidToWait -ErrorAction SilentlyContinue)) { break }\r\n"
        "    Start-Sleep -Milliseconds 250\r\n"
        "}\r\n"
        "$stage = Join-Path $env:TEMP ('npt_stage_' + [guid]::NewGuid().ToString('N'))\r\n"
        "Expand-Archive -LiteralPath $ZipPath -DestinationPath $stage -Force\r\n"
        "$inner = Get-ChildItem -LiteralPath $stage -Force\r\n"
        "$src = if ($inner.Count -eq 1 -and $inner[0].PSIsContainer) { $inner[0].FullName } else { $stage }\r\n"
        "Get-ChildItem -LiteralPath $src -Force | ForEach-Object {\r\n"
        "    Copy-Item -LiteralPath $_.FullName -Destination $AppDir -Recurse -Force\r\n"
        "}\r\n"
        "Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue\r\n"
        "Remove-Item -LiteralPath $ZipPath -Force -ErrorAction SilentlyContinue\r\n"
        "Start-Process -FilePath $ExePath\r\n"
        "Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force -ErrorAction SilentlyContinue\r\n";

    QByteArray scriptBytes("\xEF\xBB\xBF", 3);
    scriptBytes.append(kUpdaterPs1);

    QSaveFile sf(scriptPath);
    if (!sf.open(QIODevice::WriteOnly) || sf.write(scriptBytes) != scriptBytes.size() || !sf.commit()) {
        resetUiAfterFailure(tr("无法生成便携版更新脚本，请手动解压覆盖。"));
        return;
    }

    const QStringList args = {
        QStringLiteral("-NoProfile"),
        QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
        QStringLiteral("-WindowStyle"), QStringLiteral("Hidden"),
        QStringLiteral("-File"), scriptPath,
        QStringLiteral("-PidToWait"), QString::number(pid),
        QStringLiteral("-ZipPath"), zipPath,
        QStringLiteral("-AppDir"), appDir,
        QStringLiteral("-ExePath"), exePath
    };
    if (!QProcess::startDetached(QStringLiteral("powershell.exe"), args)) {
        resetUiAfterFailure(tr("无法启动更新进程，请手动解压覆盖。"));
        return;
    }
    emit installStartedAndShouldQuit();
    close();
#elif defined(Q_OS_LINUX)
    if (safeName.endsWith(QStringLiteral(".appimage"), Qt::CaseInsensitive)) {
        const QString appImagePath = qEnvironmentVariable("APPIMAGE").trimmed();
        const QFileInfo appImageInfo(appImagePath);
        if (!appImagePath.isEmpty()
            && appImageInfo.isAbsolute()
            && appImageInfo.isFile()
            && QFileInfo(appImageInfo.absolutePath()).isWritable()) {
            QFile src(downloadedFilePath);
            if (!src.open(QIODevice::ReadOnly)) {
                resetUiAfterFailure(tr("无法读取已下载的 AppImage。"));
                return;
            }
            const QByteArray bytes = src.readAll();
            src.close();

            // POSIX 上 QSaveFile 写同目录临时文件并在 commit() 时原子 rename 覆盖正在运行的 AppImage
            QSaveFile dst(appImagePath);
            if (!dst.open(QIODevice::WriteOnly) || dst.write(bytes) != bytes.size() || !dst.commit()) {
                dst.cancelWriting();
                fallbackSaveToDownloads(downloadedFilePath, safeName, true);
                return;
            }
            QFile::setPermissions(
                appImagePath,
                QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                    | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                    | QFileDevice::ReadOther | QFileDevice::ExeOther);

            const QString workDir = QFileInfo(downloadedFilePath).absolutePath();
            QFile::remove(downloadedFilePath);

            // 等旧进程退出落盘配置后，清除旧 AppImage 挂载环境变量再重启新版
            const QString relaunchScript = QDir(workDir).filePath(QStringLiteral("relaunch_appimage.sh"));
            static const char *kRelaunchSh =
                "#!/bin/sh\n"
                "set -eu\n"
                "PID=\"$1\"; TARGET=\"$2\"; WORKDIR=\"$3\"\n"
                "i=0\n"
                "while [ \"$i\" -lt 60 ]; do\n"
                "    kill -0 \"$PID\" 2>/dev/null || break\n"
                "    sleep 0.25\n"
                "    i=$((i + 1))\n"
                "done\n"
                "unset APPIMAGE APPDIR ARGV0 OWD LD_LIBRARY_PATH QT_PLUGIN_PATH\n"
                "rm -rf \"$WORKDIR\"\n"
                "exec \"$TARGET\"\n";

            QSaveFile sf(relaunchScript);
            if (!sf.open(QIODevice::WriteOnly) || sf.write(kRelaunchSh) <= 0 || !sf.commit()) {
                resetUiAfterFailure(tr("已更新 AppImage，请手动重新启动：%1").arg(appImagePath));
                return;
            }
            const QStringList args = {
                relaunchScript,
                QString::number(QCoreApplication::applicationPid()),
                appImagePath,
                workDir
            };
            if (!QProcess::startDetached(QStringLiteral("/bin/sh"), args)) {
                resetUiAfterFailure(tr("已更新 AppImage，请手动重新启动：%1").arg(appImagePath));
                return;
            }
            emit installStartedAndShouldQuit();
            close();
            return;
        }
        fallbackSaveToDownloads(downloadedFilePath, safeName, true);
        return;
    }

    if (safeName.endsWith(QStringLiteral(".tar.gz"), Qt::CaseInsensitive)) {
        // 判断是否从便携包目录启动（<root>/usr/bin/not-powerful-translator + <root>/not-powerful-translator.sh）
        QDir binDir(QCoreApplication::applicationDirPath());
        QString installRoot;
        QString launchPath;
        if (binDir.dirName() == QStringLiteral("bin")) {
            QDir usrDir = binDir;
            if (usrDir.cdUp() && usrDir.dirName() == QStringLiteral("usr")) {
                QDir rootDir = usrDir;
                if (rootDir.cdUp() && QFileInfo::exists(rootDir.filePath(QStringLiteral("not-powerful-translator.sh")))) {
                    installRoot = rootDir.absolutePath();
                    launchPath = rootDir.filePath(QStringLiteral("not-powerful-translator.sh"));
                }
            }
        }
        if (installRoot.isEmpty()
            || !QFileInfo(installRoot).isWritable()
            || !QFileInfo(binDir.absolutePath()).isWritable()) {
            fallbackSaveToDownloads(downloadedFilePath, safeName, false);
            return;
        }

        const QString workDir = QFileInfo(downloadedFilePath).absolutePath();
        const QString stageDir = QDir(workDir).filePath(QStringLiteral("stage"));
        if (!QDir().mkpath(stageDir)) {
            fallbackSaveToDownloads(downloadedFilePath, safeName, false);
            return;
        }

        const QStringList tarArgs = {
            QStringLiteral("--no-same-owner"),
            QStringLiteral("--no-same-permissions"),
            QStringLiteral("-xzf"),
            downloadedFilePath,
            QStringLiteral("-C"),
            stageDir
        };
        if (QProcess::execute(QStringLiteral("tar"), tarArgs) != 0) {
            resetUiAfterFailure(tr("解压 Linux 更新包失败，请手动解压覆盖。"));
            return;
        }

        const QFileInfoList entries = QDir(stageDir).entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
        const QString srcRoot = (entries.size() == 1 && entries.first().isDir())
            ? entries.first().absoluteFilePath()
            : stageDir;
        if (!QFileInfo::exists(QDir(srcRoot).filePath(QStringLiteral("usr/bin/not-powerful-translator")))) {
            resetUiAfterFailure(tr("更新包目录结构异常，已中止原地覆盖。"));
            return;
        }

        // 防 tar-slip / 符号链接越界：校验包内所有软链解析目标均位于 srcRoot 内
        const QString canonicalRoot = QFileInfo(srcRoot).canonicalFilePath();
        if (canonicalRoot.isEmpty()) {
            resetUiAfterFailure(tr("无法校验更新包目录，已中止更新。"));
            return;
        }
        const QString rootPrefix = canonicalRoot + '/';
        QDirIterator it(srcRoot, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (fi.isSymLink()) {
                const QString resolved = QFileInfo(fi.symLinkTarget()).canonicalFilePath();
                if (resolved.isEmpty() || (resolved != canonicalRoot && !resolved.startsWith(rootPrefix))) {
                    resetUiAfterFailure(tr("检测到异常符号链接，已中止更新。"));
                    return;
                }
            }
        }

        const QString scriptPath = QDir(workDir).filePath(QStringLiteral("apply_update.sh"));
        static const char *kUpdaterSh =
            "#!/bin/sh\n"
            "set -eu\n"
            "PID=\"$1\"; SRC=\"$2\"; DST=\"$3\"; LAUNCH=\"$4\"; WORKDIR=\"$5\"\n"
            "i=0\n"
            "while [ \"$i\" -lt 60 ]; do\n"
            "    kill -0 \"$PID\" 2>/dev/null || break\n"
            "    sleep 0.25\n"
            "    i=$((i + 1))\n"
            "done\n"
            "cp -a --remove-destination \"$SRC\"/. \"$DST\"/\n"
            "unset LD_LIBRARY_PATH QT_PLUGIN_PATH\n"
            "rm -rf \"$WORKDIR\"\n"
            "exec \"$LAUNCH\"\n";

        QSaveFile sf(scriptPath);
        if (!sf.open(QIODevice::WriteOnly) || sf.write(kUpdaterSh) <= 0 || !sf.commit()) {
            fallbackSaveToDownloads(downloadedFilePath, safeName, false);
            return;
        }

        const QStringList args = {
            scriptPath,
            QString::number(QCoreApplication::applicationPid()),
            srcRoot,
            installRoot,
            launchPath,
            workDir
        };
        if (!QProcess::startDetached(QStringLiteral("/bin/sh"), args)) {
            fallbackSaveToDownloads(downloadedFilePath, safeName, false);
            return;
        }
        emit installStartedAndShouldQuit();
        close();
        return;
    }

    fallbackSaveToDownloads(downloadedFilePath, safeName, false);
#else
    fallbackSaveToDownloads(downloadedFilePath, safeName, false);
#endif
}
