#include "platform/selection/LinuxPointerState.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <mutex>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace LinuxPointerState {

namespace {

bool testBit(const unsigned char *bits, int bit) {
    return (bits[bit / 8] & (1u << (bit % 8))) != 0;
}

class PointerFdCache {
public:
    ~PointerFdCache() {
        std::lock_guard<std::mutex> lock(mutex_);
        closeAllLocked();
    }

    void warmUp() {
        std::lock_guard<std::mutex> lock(mutex_);
        refreshIfNeededLocked(true);
    }

    ButtonState query(bool anyButton) {
        std::lock_guard<std::mutex> lock(mutex_);
        refreshIfNeededLocked(false);
        if (!hasReadablePointers_)
            return ButtonState::Unknown;

        constexpr size_t kKeyBitBytes = (KEY_MAX / 8) + 1;
        unsigned char keyState[kKeyBitBytes];
        bool sawLive = false;
        bool needRescan = false;

        for (int fd : fds_) {
            std::memset(keyState, 0, sizeof(keyState));
            if (::ioctl(fd, EVIOCGKEY(sizeof(keyState)), keyState) < 0) {
                if (errno == ENODEV || errno == EBADF)
                    needRescan = true;
                continue;
            }
            sawLive = true;
            if (testBit(keyState, BTN_LEFT)
                || (anyButton && (testBit(keyState, BTN_RIGHT) || testBit(keyState, BTN_MIDDLE)))) {
                return ButtonState::Pressed;
            }
        }

        if (needRescan) {
            initialized_ = false;
            refreshIfNeededLocked(true);
            // 刷新后补查一次，避免刚拔插鼠标的瞬间漏判
            for (int fd : fds_) {
                std::memset(keyState, 0, sizeof(keyState));
                if (::ioctl(fd, EVIOCGKEY(sizeof(keyState)), keyState) >= 0) {
                    sawLive = true;
                    if (testBit(keyState, BTN_LEFT)
                        || (anyButton && (testBit(keyState, BTN_RIGHT) || testBit(keyState, BTN_MIDDLE)))) {
                        return ButtonState::Pressed;
                    }
                }
            }
        }

        return sawLive ? ButtonState::Released : ButtonState::Unknown;
    }

private:
    void closeAllLocked() {
        for (int fd : fds_)
            ::close(fd);
        fds_.clear();
        hasReadablePointers_ = false;
    }

    void refreshIfNeededLocked(bool force) {
        struct stat st{};
        if (::stat("/dev/input", &st) != 0) {
            closeAllLocked();
            initialized_ = true;
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!force && initialized_) {
            if (st.st_mtim.tv_sec == lastDirMtime_.tv_sec && st.st_mtim.tv_nsec == lastDirMtime_.tv_nsec)
                return;
            // 限流设备热插拔重扫，避免极端情况下高频重开 /dev/input
            if (now - lastScanTime_ < std::chrono::seconds(2))
                return;
        }

        closeAllLocked();
        lastDirMtime_ = st.st_mtim;
        lastScanTime_ = now;
        initialized_ = true;

        DIR *dir = ::opendir("/dev/input");
        if (!dir)
            return;

        constexpr size_t kKeyBitBytes = (KEY_MAX / 8) + 1;
        unsigned char capBits[kKeyBitBytes];

        while (const dirent *ent = ::readdir(dir)) {
            if (std::strncmp(ent->d_name, "event", 5) != 0)
                continue;
            char path[128];
            const int len = std::snprintf(path, sizeof(path), "/dev/input/%s", ent->d_name);
            if (len <= 0 || static_cast<size_t>(len) >= sizeof(path))
                continue;

            const int fd = ::open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0)
                continue;

            std::memset(capBits, 0, sizeof(capBits));
            if (::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(capBits)), capBits) >= 0 && testBit(capBits, BTN_LEFT)) {
                fds_.push_back(fd);
            } else {
                ::close(fd);
            }
        }
        ::closedir(dir);
        hasReadablePointers_ = !fds_.empty();
    }

    std::mutex mutex_;
    std::vector<int> fds_;
    bool initialized_ = false;
    bool hasReadablePointers_ = false;
    timespec lastDirMtime_{};
    std::chrono::steady_clock::time_point lastScanTime_{};
};

PointerFdCache &cache() {
    static PointerFdCache instance;
    return instance;
}

} // namespace

void warmUp() {
    cache().warmUp();
}

ButtonState queryLeftButton() {
    return cache().query(false);
}

ButtonState queryAnyMouseButton() {
    return cache().query(true);
}

} // namespace LinuxPointerState
