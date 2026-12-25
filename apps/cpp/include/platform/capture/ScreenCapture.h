//
// Created by pzy123 on 2/12/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_SCREENSHOT_H
#define NOT_POWERFUL_TRANSLATOR_SCREENSHOT_H
#include <QImage>
#include <QPointer>
#include <QPointF>
#include <QTimer>
#include <QWidget>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#endif

class RegionSelector : public QWidget {
    Q_OBJECT
public:
    RegionSelector(QScreen *screen, QImage image);
signals:
    void selected(const QImage &image);
    void canceled();
protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
private:
    QRectF selection() const;
    void acceptSelection();
    QImage image;
    QPointF origin, endpoint;
    bool selecting = false;
};

#ifdef Q_OS_LINUX
class PortalScreenshot : public QObject {
    Q_OBJECT
public:
    explicit PortalScreenshot(QObject *parent);
    void start();
    void cancel();
signals:
    void captured(const QImage &image);
    void canceled();
    void failed(const QString &message);
private slots:
    void response(uint status, const QVariantMap &results);
private:
    bool subscribe();
    void unsubscribe();
    void finish(bool abort = false);
    void fail(const QString &message);
    QDBusConnection bus;
    QString path;
    QTimer timer;
    bool done = false;
};
#endif

class ScreenCapture : public QObject {
    Q_OBJECT
public:
    explicit ScreenCapture(QObject *parent = nullptr);
    ~ScreenCapture() override;
    void start(QWidget *owner = nullptr);
    void cancel(bool restore = true);
    bool isActive() const { return active; }
signals:
    void captured(const QImage &image);
    void canceled();
    void failed(const QString &message);
private:
    void capture();
    void finish(bool restore = true);
    void acceptImage(QImage image);
    void fail(const QString &message);
    bool active = false;
    QTimer timer;
    QPointer<QWidget> owner;
    QList<RegionSelector *> overlays;
#ifdef Q_OS_LINUX
    QPointer<PortalScreenshot> portal;
#endif
};

#endif
