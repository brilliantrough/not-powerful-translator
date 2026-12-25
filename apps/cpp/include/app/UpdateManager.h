#ifndef NOT_POWERFUL_TRANSLATOR_UPDATEMANAGER_H
#define NOT_POWERFUL_TRANSLATOR_UPDATEMANAGER_H

#include <QDialog>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

class QCloseEvent;
class QLabel;
class QNetworkReply;
class QProgressBar;
class QPushButton;
class UpdateDialog;

struct ReleaseAssetInfo {
    QString name;
    QString downloadUrl;
    qint64 sizeBytes = 0;
};

struct ReleaseInfo {
    QString tagName;
    QString version;
    QString title;
    QString notes;
    QString htmlUrl;
    ReleaseAssetInfo installerAsset;
    ReleaseAssetInfo portableAsset;
    ReleaseAssetInfo linuxAppImageAsset;
    ReleaseAssetInfo linuxPortableAsset;
    ReleaseAssetInfo checksumAsset;

    ReleaseAssetInfo preferredAssetForPlatform(bool isWindows, bool runningAsAppImage) const;
    ReleaseAssetInfo preferredAsset() const;
    bool hasDirectDownload() const {
        return !preferredAsset().downloadUrl.isEmpty();
    }
};

class UpdateManager : public QObject {
    Q_OBJECT
public:
    explicit UpdateManager(QObject *parent = nullptr);
    ~UpdateManager() override;

    static QString normalizeVersion(const QString &raw);
    static int compareVersions(const QString &a, const QString &b);
    static bool isNewerVersion(const QString &remoteVersion, const QString &currentVersion);
    static QString sanitizeAssetFileName(const QString &rawName);
    static bool isAllowedHttpsUrl(const QUrl &url, bool githubHostOnly = false);
    static ReleaseInfo parseGitHubRelease(const QByteArray &jsonBytes);
    static QString parseSha256ForFile(const QByteArray &sumsBytes, const QString &fileName);

    void applyProxy();
    void checkForUpdates(bool silent = false);
    void cancelAll();

signals:
    void updateAvailable(const ReleaseInfo &info, bool silent);
    void upToDate(const QString &currentVersion, bool silent);
    void checkFailed(const QString &error, bool silent);
    void restartRequiredForUpdate();

public slots:
    void showUpdateDialog(const ReleaseInfo &info, QWidget *parentWidget);

private:
    QNetworkAccessManager network_;
    QPointer<QNetworkReply> checkReply_;
    QPointer<UpdateDialog> activeDialog_;
};

class UpdateDialog : public QDialog {
    Q_OBJECT
public:
    explicit UpdateDialog(const ReleaseInfo &info, QWidget *parent = nullptr);
    ~UpdateDialog() override;

signals:
    void installStartedAndShouldQuit();

protected:
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void reject() override;

private slots:
    void startDownload();
    void cancelDownload();

private:
    void applyProxy();
    void abortActiveReply();
    void resetUiAfterFailure(const QString &message);
    void fetchChecksumThenDownload(const ReleaseAssetInfo &asset);
    void downloadAsset(const ReleaseAssetInfo &asset, const QString &expectedSha256);
    void launchInPlaceUpdate(const QString &downloadedFilePath, const QString &safeName);
    void fallbackSaveToDownloads(const QString &downloadedFilePath, const QString &safeName, bool makeExecutable);

    ReleaseInfo info_;
    QNetworkAccessManager network_;
    QPointer<QNetworkReply> activeReply_;
    QLabel *statusLabel_ = nullptr;
    QProgressBar *progressBar_ = nullptr;
    QPushButton *updateBtn_ = nullptr;
    QPushButton *openWebBtn_ = nullptr;
    QPushButton *skipBtn_ = nullptr;
    QPushButton *laterBtn_ = nullptr;
};

#endif // NOT_POWERFUL_TRANSLATOR_UPDATEMANAGER_H
