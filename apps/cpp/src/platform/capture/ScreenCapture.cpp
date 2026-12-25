#include "platform/capture/ScreenCapture.h"
#include <QApplication>
#include <QCloseEvent>
#include <QCursor>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QUrl>
#include <QUuid>
#ifdef Q_OS_LINUX
#include <QDBusMessage>
#include <QDBusObjectPath>
#endif

RegionSelector::RegionSelector(QScreen *screen, QImage image)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      image(std::move(image)) {
    setScreen(screen);
    setGeometry(screen->geometry());
    setCursor(Qt::CrossCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("截图选区，拖动或方向键选择，Enter 确认，Esc 或右键取消"));
}

QRectF RegionSelector::selection() const {
    return QRectF(origin, endpoint).normalized().intersected(QRectF(rect()));
}

void RegionSelector::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::RightButton)
        emit canceled();
    else if (event->button() == Qt::LeftButton) {
        origin = endpoint = event->position();
        selecting = true;
        setFocus();
        update();
    }
}

void RegionSelector::mouseMoveEvent(QMouseEvent *event) {
    if (selecting) {
        endpoint = event->position();
        update();
    }
}

void RegionSelector::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !selecting)
        return;
    endpoint = event->position();
    acceptSelection();
}

void RegionSelector::acceptSelection() {
    const auto area = selection();
    if (area.width() < 1 || area.height() < 1) {
        selecting = false;
        update();
        return;
    }
    const qreal scale = image.devicePixelRatio();
    const auto pixels = QRectF(area.topLeft() * scale, area.bottomRight() * scale)
                            .toRect().intersected(image.rect());
    emit selected(image.copy(pixels));
}

void RegionSelector::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape)
        emit canceled();
    else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (selecting)
            acceptSelection();
    } else if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right
               || event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
        if (!selecting) {
            const auto point = mapFromGlobal(QCursor::pos());
            origin = endpoint = rect().contains(point) ? point : rect().center();
            selecting = true;
        }
        const int step = event->modifiers().testFlag(Qt::ShiftModifier) ? 10 : 1;
        const int dx = step * ((event->key() == Qt::Key_Right) - (event->key() == Qt::Key_Left));
        const int dy = step * ((event->key() == Qt::Key_Down) - (event->key() == Qt::Key_Up));
        endpoint = QPointF(qBound(qreal(0), endpoint.x() + dx, qreal(width())),
                          qBound(qreal(0), endpoint.y() + dy, qreal(height())));
        update();
    } else
        QWidget::keyPressEvent(event);
}

void RegionSelector::closeEvent(QCloseEvent *event) {
    emit canceled();
    event->accept();
}

void RegionSelector::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.drawImage(QPointF(), image);
    painter.fillRect(rect(), QColor(0, 0, 0, 125));
    const auto area = selection();
    if (selecting && !area.isEmpty()) {
        painter.save();
        painter.setClipRect(area);
        painter.drawImage(QPointF(), image);
        painter.restore();
        painter.setPen(QPen(QColor("#66b5ff"), 2));
        painter.drawRect(area);
    }
    const auto hint = tr("拖动 / 方向键选区 · Enter 确认 · Esc / 右键取消");
    auto box = painter.fontMetrics().boundingRect(hint).adjusted(-12, -8, 12, 8);
    box.moveTopLeft(QPoint(16, 16));
    painter.fillRect(box, QColor(24, 28, 34));
    painter.setPen(Qt::white);
    painter.drawText(box, Qt::AlignCenter, hint);
}

ScreenCapture::ScreenCapture(QObject *parent) : QObject(parent) {
    timer.setSingleShot(true);
    timer.setInterval(150);
    connect(&timer, &QTimer::timeout, this, &ScreenCapture::capture);
    connect(qApp, &QGuiApplication::screenAdded, this, [this] { cancel(); });
    connect(qApp, &QGuiApplication::screenRemoved, this, [this] { cancel(); });
}

ScreenCapture::~ScreenCapture() {
    finish(false);
}

void ScreenCapture::start(QWidget *window) {
    if (active)
        return;
    active = true;
    owner = window && window->isVisible() ? window : nullptr;
    if (owner)
        owner->hide();
    timer.start();
}

void ScreenCapture::capture() {
#ifdef Q_OS_LINUX
    const bool wayland = QGuiApplication::platformName().startsWith("wayland")
        || qEnvironmentVariable("XDG_SESSION_TYPE").compare("wayland", Qt::CaseInsensitive) == 0
        || !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
    if (wayland) {
        portal = new PortalScreenshot(this);
        connect(portal, &PortalScreenshot::captured, this, &ScreenCapture::acceptImage);
        connect(portal, &PortalScreenshot::canceled, this, [this] { cancel(); });
        connect(portal, &PortalScreenshot::failed, this, &ScreenCapture::fail);
        portal->start();
        return;
    }
#endif
    const auto screens = QGuiApplication::screens();
    QList<QImage> images;
    for (auto *screen : screens) {
        auto image = screen->grabWindow(0).toImage();
        if (image.isNull()) {
            fail(tr("无法读取屏幕，请检查当前桌面的截图权限"));
            return;
        }
        images.append(image);
    }
    if (images.isEmpty()) {
        fail(tr("没有可用的显示器"));
        return;
    }
    for (qsizetype i = 0; i < screens.size(); ++i) {
        auto *overlay = new RegionSelector(screens[i], images[i]);
        connect(overlay, &RegionSelector::selected, this, &ScreenCapture::acceptImage);
        connect(overlay, &RegionSelector::canceled, this, [this] { cancel(); });
        overlays.append(overlay);
    }
    for (auto *overlay : overlays)
        overlay->show();
    auto *target = QGuiApplication::screenAt(QCursor::pos());
    for (auto *overlay : overlays) {
        if (overlay->screen() == target) {
            overlay->raise();
            overlay->activateWindow();
            overlay->setFocus();
        }
    }
}

void ScreenCapture::finish(bool restore) {
    active = false;
    timer.stop();
    if (restore && owner) {
        owner->show();
        owner->raise();
        owner->activateWindow();
    }
    owner.clear();
    const auto windows = overlays;
    overlays.clear();
    for (auto *overlay : windows) {
        overlay->close();
        overlay->deleteLater();
    }
#ifdef Q_OS_LINUX
    if (portal) {
        auto request = portal;
        portal.clear();
        request->cancel();
    }
#endif
}

void ScreenCapture::acceptImage(QImage image) {
    if (!active)
        return;
    finish();
    if (image.isNull())
        emit failed(tr("截图为空"));
    else {
        image.setDevicePixelRatio(1);
        emit captured(image);
    }
}

void ScreenCapture::fail(const QString &message) {
    if (active) {
        finish();
        emit failed(message);
    }
}

void ScreenCapture::cancel(bool restore) {
    if (active) {
        finish(restore);
        emit canceled();
    }
}

#ifdef Q_OS_LINUX
namespace {
const QString service = "org.freedesktop.portal.Desktop";
const QString requestInterface = "org.freedesktop.portal.Request";
}

PortalScreenshot::PortalScreenshot(QObject *parent)
    : QObject(parent), bus(QDBusConnection::sessionBus()) {
    timer.setSingleShot(true);
    timer.setInterval(120000);
    connect(&timer, &QTimer::timeout, this, [this] { fail(tr("等待系统截图超时")); });
}

bool PortalScreenshot::subscribe() {
    return bus.connect(service, path, requestInterface, "Response",
                       this, SLOT(response(uint,QVariantMap)));
}

void PortalScreenshot::unsubscribe() {
    if (!path.isEmpty())
        bus.disconnect(service, path, requestInterface, "Response",
                       this, SLOT(response(uint,QVariantMap)));
}

void PortalScreenshot::start() {
    if (!bus.isConnected()) {
        fail(tr("无法连接桌面 D-Bus，系统截图不可用"));
        return;
    }
    const auto token = "npt_" + QUuid::createUuid().toString(QUuid::Id128);
    auto sender = bus.baseService().mid(1).replace('.', '_');
    path = "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
    if (!subscribe()) {
        fail(tr("无法订阅系统截图结果"));
        return;
    }
    auto message = QDBusMessage::createMethodCall(service, "/org/freedesktop/portal/desktop",
                                                  "org.freedesktop.portal.Screenshot", "Screenshot");
    message << QString() << QVariantMap{{"interactive", true}, {"handle_token", token}};
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        const auto reply = watcher->reply();
        watcher->deleteLater();
        if (done)
            return;
        if (reply.type() == QDBusMessage::ErrorMessage) {
            fail(tr("系统截图不可用：") + reply.errorMessage());
            return;
        }
        const auto actualPath = qvariant_cast<QDBusObjectPath>(reply.arguments().value(0)).path();
        if (reply.arguments().size() != 1 || actualPath.isEmpty()) {
            fail(tr("系统返回了无效的截图请求"));
            return;
        }
        if (actualPath != path) {
            unsubscribe();
            path = actualPath;
            if (!subscribe())
                fail(tr("无法订阅系统截图结果"));
        }
    });
    timer.start();
}

void PortalScreenshot::response(uint status, const QVariantMap &results) {
    if (done)
        return;
    if (status == 1)
        cancel();
    else if (status != 0)
        fail(tr("系统拒绝截图或截图失败"));
    else {
        const QUrl url(results.value("uri").toString());
        if (!url.isLocalFile()) {
            fail(tr("系统未返回本地截图文件"));
            return;
        }
        const QImage image(url.toLocalFile());
        if (image.isNull()) {
            fail(tr("无法读取系统截图"));
            return;
        }
        finish();
        emit captured(image);
    }
}

void PortalScreenshot::finish(bool abort) {
    done = true;
    timer.stop();
    unsubscribe();
    if (abort && !path.isEmpty()) {
        const auto message = QDBusMessage::createMethodCall(service, path, requestInterface, "Close");
        bus.asyncCall(message);
    }
    deleteLater();
}

void PortalScreenshot::fail(const QString &message) {
    if (!done) {
        finish(true);
        emit failed(message);
    }
}

void PortalScreenshot::cancel() {
    if (!done) {
        finish(true);
        emit canceled();
    }
}
#endif
