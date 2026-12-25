#include "platform/selection/MouseSelection.h"
#include "platform/selection/LinuxPointerState.h"

#include <QClipboard>
#include <QCursor>
#include <QGuiApplication>
#include <QMetaObject>
#include <QPointer>
#include <QTimer>

#ifdef NPT_HAVE_WAYLAND_DATA_CONTROL
#include "ext-data-control-v1-client-protocol.h"
#include <wayland-client.h>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#endif

namespace {

constexpr int kEvdevInitialDebounceMs = 45;
constexpr int kFallbackDebounceMs = 450;
constexpr int kReleasePollMs = 25;
constexpr int kPostReleaseSettleMs = 35;
constexpr int kMaxReleaseWaitTicks = 2400; // 最多等待 60s，防止异常虚拟设备卡住

#ifdef NPT_HAVE_WAYLAND_DATA_CONTROL
constexpr int kMaxWaylandSelectionBytes = 64 * 1024;
constexpr int kReadOfferTimeoutMs = 220;

QByteArray truncateUtf8Safe(QByteArray data, int maxBytes) {
    if (data.size() <= maxBytes)
        return data;
    int end = maxBytes;
    while (end > 0 && (static_cast<unsigned char>(data.at(end)) & 0xC0) == 0x80)
        --end;
    data.truncate(end);
    return data;
}
#endif

} // namespace

struct MouseSelection::LinuxBackend {
    bool usingWaylandDataControl = false;
    bool evdevAvailable = false;
    bool waitingForRelease = false;
    int releaseWaitTicks = 0;

    void queueOnGuiThread(MouseSelection *target, const QString &raw) {
        if (!target || !target->if_mouse_select)
            return;
        const QString cleaned = raw.trimmed();
        if (cleaned.isEmpty()) {
            if (target->debounceTimer_)
                target->debounceTimer_->stop();
            target->pendingSelection_.clear();
            waitingForRelease = false;
            releaseWaitTicks = 0;
            emit target->selectionCleared();
            return;
        }
        if (cleaned == QString::fromStdString(target->last_selected_text))
            return;
        target->pendingSelection_ = cleaned;
        waitingForRelease = false;
        releaseWaitTicks = 0;
        if (target->debounceTimer_)
            target->debounceTimer_->start(evdevAvailable ? kEvdevInitialDebounceMs : kFallbackDebounceMs);
    }

#ifdef NPT_HAVE_WAYLAND_DATA_CONTROL
    struct OfferInfo {
        bool hasUtf8 = false;
        bool hasPlain = false;
    };

    QPointer<MouseSelection> owner;
    std::atomic<bool> enabled{true};
    std::atomic<bool> stopFlag{false};
    std::atomic<bool> startupDone{false};
    int wakeFds[2] = {-1, -1};
    std::thread worker;

    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_seat *seat = nullptr;
    ext_data_control_manager_v1 *manager = nullptr;
    ext_data_control_device_v1 *device = nullptr;
    std::unordered_map<ext_data_control_offer_v1 *, OfferInfo> offers;
    // 左键按住拖选期间暂存最新 offer 而不阻塞读管道，松手瞬间只读最终一次，消除 1~2s 排队卡顿
    ext_data_control_offer_v1 *deferredOffer = nullptr;
    const char *deferredMime = nullptr;

    void clearDeferredOffer() {
        if (deferredOffer) {
            ext_data_control_offer_v1_destroy(deferredOffer);
            deferredOffer = nullptr;
            deferredMime = nullptr;
        }
    }

    static void onOfferMime(void *data, ext_data_control_offer_v1 *offer, const char *mimeType) {
        auto *self = static_cast<LinuxBackend *>(data);
        if (!self || !mimeType)
            return;
        auto it = self->offers.find(offer);
        if (it == self->offers.end())
            return;
        if (std::strcmp(mimeType, "text/plain;charset=utf-8") == 0)
            it->second.hasUtf8 = true;
        else if (std::strcmp(mimeType, "text/plain") == 0)
            it->second.hasPlain = true;
    }

    static const ext_data_control_offer_v1_listener kOfferListener;

    static void onDataOffer(void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *offer) {
        auto *self = static_cast<LinuxBackend *>(data);
        if (!self || !offer)
            return;
        self->offers[offer] = OfferInfo{};
        ext_data_control_offer_v1_add_listener(offer, &kOfferListener, self);
    }

    static void onSelection(void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *offer) {
        auto *self = static_cast<LinuxBackend *>(data);
        if (!self || !offer)
            return;
        self->offers.erase(offer);
        ext_data_control_offer_v1_destroy(offer);
    }

    static void onFinished(void *data, ext_data_control_device_v1 *) {
        auto *self = static_cast<LinuxBackend *>(data);
        if (self)
            self->stopFlag.store(true, std::memory_order_relaxed);
    }

    QString readOfferText(ext_data_control_offer_v1 *offer, const char *mime) {
        int pipeFds[2] = {-1, -1};
        if (::pipe2(pipeFds, O_NONBLOCK | O_CLOEXEC) != 0)
            return {};
        ext_data_control_offer_v1_receive(offer, mime, pipeFds[1]);
        ::close(pipeFds[1]);
        wl_display_flush(display);

        QByteArray out;
        out.reserve(4096);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kReadOfferTimeoutMs);
        char chunk[4096];

        while (!stopFlag.load(std::memory_order_relaxed) && out.size() < kMaxWaylandSelectionBytes) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
                break;
            const int remainingMs = static_cast<int>(
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
            pollfd pfds[2] = {
                {pipeFds[0], POLLIN, 0},
                {wakeFds[0], POLLIN, 0}
            };
            const int pr = ::poll(pfds, 2, std::max(1, remainingMs));
            if (pr < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            if (pr == 0)
                break;
            if (pfds[1].revents & POLLIN)
                break;
            if (pfds[0].revents & (POLLIN | POLLHUP)) {
                const ssize_t n = ::read(
                    pipeFds[0],
                    chunk,
                    std::min<size_t>(sizeof(chunk), static_cast<size_t>(kMaxWaylandSelectionBytes - out.size())));
                if (n > 0) {
                    out.append(chunk, static_cast<qsizetype>(n));
                } else if (n == 0) {
                    break;
                } else if (errno != EAGAIN && errno != EINTR) {
                    break;
                }
            } else if (pfds[0].revents & (POLLERR | POLLNVAL)) {
                break;
            }
        }
        ::close(pipeFds[0]);
        return QString::fromUtf8(truncateUtf8Safe(out, kMaxWaylandSelectionBytes));
    }

    void postTextToGui(const QString &text) {
        QPointer<MouseSelection> target = owner;
        if (!target)
            return;
        QMetaObject::invokeMethod(target.data(), [target, text]() {
            if (!target || !target->if_mouse_select || !target->linuxBackend_)
                return;
            auto *clipboard = QGuiApplication::clipboard();
            if (clipboard && clipboard->ownsSelection())
                return;
            target->linuxBackend_->queueOnGuiThread(target.data(), text);
        }, Qt::QueuedConnection);
    }

    void flushDeferredOfferIfReleased() {
        if (!deferredOffer)
            return;
        if (!enabled.load(std::memory_order_relaxed)) {
            clearDeferredOffer();
            return;
        }
        if (LinuxPointerState::queryLeftButton() == LinuxPointerState::ButtonState::Pressed)
            return;
        ext_data_control_offer_v1 *offer = deferredOffer;
        const char *mime = deferredMime;
        deferredOffer = nullptr;
        deferredMime = nullptr;
        const QString text = readOfferText(offer, mime);
        ext_data_control_offer_v1_destroy(offer);
        postTextToGui(text);
    }

    static void onPrimarySelection(void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *offer) {
        auto *self = static_cast<LinuxBackend *>(data);
        if (!self)
            return;

        OfferInfo info;
        if (offer) {
            auto it = self->offers.find(offer);
            if (it != self->offers.end()) {
                info = it->second;
                self->offers.erase(it);
            }
        }

        // 启动初次同步或用户暂停划词时跳过读取，既防启动误弹也不拉取外部剪贴板数据
        if (!self->startupDone.load(std::memory_order_acquire)
            || !self->enabled.load(std::memory_order_relaxed)) {
            self->clearDeferredOffer();
            if (offer)
                ext_data_control_offer_v1_destroy(offer);
            return;
        }

        self->clearDeferredOffer();

        if (!offer) {
            self->postTextToGui({});
            return;
        }
        if (!info.hasUtf8 && !info.hasPlain) {
            ext_data_control_offer_v1_destroy(offer);
            return;
        }

        const char *mime = info.hasUtf8 ? "text/plain;charset=utf-8" : "text/plain";
        // 若左键仍处于按下拖选状态，只保留最新 offer 不立即读管道，松手即刻读取
        if (LinuxPointerState::queryLeftButton() == LinuxPointerState::ButtonState::Pressed) {
            self->deferredOffer = offer;
            self->deferredMime = mime;
            return;
        }

        const QString text = self->readOfferText(offer, mime);
        ext_data_control_offer_v1_destroy(offer);
        self->postTextToGui(text);
    }

    static const ext_data_control_device_v1_listener kDeviceListener;

    static void onRegistryGlobal(void *data, wl_registry *reg, uint32_t name, const char *iface, uint32_t) {
        auto *self = static_cast<LinuxBackend *>(data);
        if (!self || !iface)
            return;
        if (std::strcmp(iface, wl_seat_interface.name) == 0 && !self->seat) {
            self->seat = static_cast<wl_seat *>(wl_registry_bind(reg, name, &wl_seat_interface, 1));
        } else if (std::strcmp(iface, ext_data_control_manager_v1_interface.name) == 0 && !self->manager) {
            self->manager = static_cast<ext_data_control_manager_v1 *>(
                wl_registry_bind(reg, name, &ext_data_control_manager_v1_interface, 1));
        }
    }

    static void onRegistryRemove(void *, wl_registry *, uint32_t) {}

    static const wl_registry_listener kRegistryListener;

    bool start(MouseSelection *mouseSel) {
        owner = mouseSel;
        if (::pipe2(wakeFds, O_NONBLOCK | O_CLOEXEC) != 0)
            return false;

        display = wl_display_connect(nullptr);
        if (!display) {
            cleanupWayland();
            return false;
        }
        registry = wl_display_get_registry(display);
        if (!registry) {
            cleanupWayland();
            return false;
        }
        wl_registry_add_listener(registry, &kRegistryListener, this);
        if (wl_display_roundtrip(display) < 0 || !seat || !manager) {
            cleanupWayland();
            return false;
        }

        device = ext_data_control_manager_v1_get_data_device(manager, seat);
        if (!device) {
            cleanupWayland();
            return false;
        }
        ext_data_control_device_v1_add_listener(device, &kDeviceListener, this);
        // 消费初始选区事件并丢弃，之后开启实时监听
        if (wl_display_roundtrip(display) < 0) {
            cleanupWayland();
            return false;
        }
        startupDone.store(true, std::memory_order_release);

        usingWaylandDataControl = true;
        worker = std::thread([this]() { runLoop(); });
        return true;
    }

    void runLoop() {
        // 在后台线程完成一次性 /dev/input 指针设备预热，完全不阻塞 UI 线程
        LinuxPointerState::warmUp();
        const bool hasEvdev = (LinuxPointerState::queryLeftButton() != LinuxPointerState::ButtonState::Unknown);
        if (QPointer<MouseSelection> target = owner) {
            QMetaObject::invokeMethod(target.data(), [target, hasEvdev]() {
                if (target && target->linuxBackend_)
                    target->linuxBackend_->evdevAvailable = hasEvdev;
            }, Qt::QueuedConnection);
        }

        const int wlFd = wl_display_get_fd(display);
        while (!stopFlag.load(std::memory_order_relaxed)) {
            flushDeferredOfferIfReleased();

            bool prepared = true;
            while (wl_display_prepare_read(display) != 0) {
                if (wl_display_dispatch_pending(display) < 0) {
                    prepared = false;
                    stopFlag.store(true, std::memory_order_relaxed);
                    break;
                }
            }
            if (!prepared)
                break;
            if (stopFlag.load(std::memory_order_relaxed)) {
                wl_display_cancel_read(display);
                break;
            }
            if (wl_display_flush(display) < 0 && errno != EAGAIN) {
                wl_display_cancel_read(display);
                break;
            }

            pollfd pfds[2] = {
                {wlFd, POLLIN, 0},
                {wakeFds[0], POLLIN, 0}
            };
            const int timeoutMs = deferredOffer ? 20 : -1;
            const int pr = ::poll(pfds, 2, timeoutMs);
            if (pr < 0) {
                wl_display_cancel_read(display);
                if (errno == EINTR)
                    continue;
                break;
            }
            if (pr == 0) {
                wl_display_cancel_read(display);
                continue;
            }
            if (pfds[1].revents & POLLIN) {
                wl_display_cancel_read(display);
                break;
            }
            if (pfds[0].revents & POLLIN) {
                if (wl_display_read_events(display) < 0)
                    break;
                if (wl_display_dispatch_pending(display) < 0)
                    break;
            } else {
                wl_display_cancel_read(display);
                if (pfds[0].revents & (POLLERR | POLLHUP | POLLNVAL))
                    break;
            }
        }
    }

    void cleanupWayland() {
        clearDeferredOffer();
        for (auto &kv : offers)
            ext_data_control_offer_v1_destroy(kv.first);
        offers.clear();
        if (device) {
            ext_data_control_device_v1_destroy(device);
            device = nullptr;
        }
        if (manager) {
            ext_data_control_manager_v1_destroy(manager);
            manager = nullptr;
        }
        if (seat) {
            wl_seat_destroy(seat);
            seat = nullptr;
        }
        if (registry) {
            wl_registry_destroy(registry);
            registry = nullptr;
        }
        if (display) {
            wl_display_disconnect(display);
            display = nullptr;
        }
        if (wakeFds[0] >= 0) {
            ::close(wakeFds[0]);
            wakeFds[0] = -1;
        }
        if (wakeFds[1] >= 0) {
            ::close(wakeFds[1]);
            wakeFds[1] = -1;
        }
    }

    void stop() {
        stopFlag.store(true, std::memory_order_relaxed);
        if (wakeFds[1] >= 0) {
            const char b = 1;
            const ssize_t ignored = ::write(wakeFds[1], &b, 1);
            (void)ignored;
        }
        if (worker.joinable())
            worker.join();
        cleanupWayland();
    }

    ~LinuxBackend() {
        stop();
    }
#endif
};

#ifdef NPT_HAVE_WAYLAND_DATA_CONTROL
const ext_data_control_offer_v1_listener MouseSelection::LinuxBackend::kOfferListener = {
    &MouseSelection::LinuxBackend::onOfferMime,
};
const ext_data_control_device_v1_listener MouseSelection::LinuxBackend::kDeviceListener = {
    &MouseSelection::LinuxBackend::onDataOffer,
    &MouseSelection::LinuxBackend::onSelection,
    &MouseSelection::LinuxBackend::onFinished,
    &MouseSelection::LinuxBackend::onPrimarySelection,
};
const wl_registry_listener MouseSelection::LinuxBackend::kRegistryListener = {
    &MouseSelection::LinuxBackend::onRegistryGlobal,
    &MouseSelection::LinuxBackend::onRegistryRemove,
};
#endif

MouseSelection::MouseSelection(QObject *parent) : QObject(parent) {
    linuxBackend_ = std::make_unique<LinuxBackend>();

    debounceTimer_ = new QTimer(this);
    debounceTimer_->setSingleShot(true);
    debounceTimer_->setInterval(kEvdevInitialDebounceMs);
    connect(debounceTimer_, &QTimer::timeout, this, [this]() {
        if (!if_mouse_select)
            return;

        const auto btnState = LinuxPointerState::queryLeftButton();
        if (linuxBackend_)
            linuxBackend_->evdevAvailable = (btnState != LinuxPointerState::ButtonState::Unknown);

        if (btnState == LinuxPointerState::ButtonState::Pressed) {
            if (linuxBackend_) {
                linuxBackend_->waitingForRelease = true;
                if (++linuxBackend_->releaseWaitTicks >= kMaxReleaseWaitTicks) {
                    linuxBackend_->waitingForRelease = false;
                    linuxBackend_->releaseWaitTicks = 0;
                    pendingSelection_.clear();
                    return;
                }
            }
            debounceTimer_->start(kReleasePollMs);
            return;
        }

        if (btnState == LinuxPointerState::ButtonState::Released && linuxBackend_ && linuxBackend_->waitingForRelease) {
            linuxBackend_->waitingForRelease = false;
            linuxBackend_->releaseWaitTicks = 0;
            debounceTimer_->start(kPostReleaseSettleMs);
            return;
        }

        if (linuxBackend_) {
            linuxBackend_->waitingForRelease = false;
            linuxBackend_->releaseWaitTicks = 0;
        }
        const QString selected = pendingSelection_.trimmed();
        pendingSelection_.clear();
        if (selected.isEmpty() || selected == QString::fromStdString(last_selected_text))
            return;
        current_selected_text = selected.toStdString();
        last_selected_text = current_selected_text;
        emit passSelectedText(selected);
    });

#ifdef NPT_HAVE_WAYLAND_DATA_CONTROL
    if (QGuiApplication::platformName().contains(QStringLiteral("wayland"), Qt::CaseInsensitive))
        linuxBackend_->start(this);
#endif

    // X11 或未提供 ext_data_control_manager_v1 的 Wayland 合成器回退 Qt 主选区监听
    if (!linuxBackend_->usingWaylandDataControl) {
        linuxBackend_->evdevAvailable = (LinuxPointerState::queryLeftButton() != LinuxPointerState::ButtonState::Unknown);
        auto *clipboard = QGuiApplication::clipboard();
        connect(clipboard, &QClipboard::selectionChanged, this, [this, clipboard]() {
            if (!if_mouse_select || clipboard->ownsSelection())
                return;
            const QPoint pos = QCursor::pos();
            if (shouldSuppress(pos.x(), pos.y()))
                return;
            if (linuxBackend_)
                linuxBackend_->queueOnGuiThread(this, clipboard->text(QClipboard::Selection));
        });
    }
}

MouseSelection::~MouseSelection() {
    if (linuxBackend_)
        linuxBackend_.reset();
}

void MouseSelection::setSuppressCheck(SuppressCallback callback) {
    std::lock_guard<std::mutex> lock(suppressMutex_);
    suppressCheck_ = std::move(callback);
}

bool MouseSelection::shouldSuppress(int x, int y) const {
    SuppressCallback cb;
    {
        std::lock_guard<std::mutex> lock(suppressMutex_);
        cb = suppressCheck_;
    }
    return cb ? cb(x, y) : false;
}

void MouseSelection::setIfMouseSelect(bool enabled) {
    if_mouse_select = enabled;
#ifdef NPT_HAVE_WAYLAND_DATA_CONTROL
    if (linuxBackend_)
        linuxBackend_->enabled.store(enabled, std::memory_order_relaxed);
#endif
    if (!enabled && debounceTimer_) {
        debounceTimer_->stop();
        pendingSelection_.clear();
        if (linuxBackend_) {
            linuxBackend_->waitingForRelease = false;
            linuxBackend_->releaseWaitTicks = 0;
        }
    }
}

bool MouseSelection::isAvailable() const {
    return (linuxBackend_ && linuxBackend_->usingWaylandDataControl)
        || QGuiApplication::clipboard()->supportsSelection();
}
