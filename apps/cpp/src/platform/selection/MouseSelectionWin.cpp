//
// Windows 11 无侵入划词引擎（遵循用户纪律 D-001）：
// 1. WH_MOUSE_LL 低级钩子严格识别真实拖拽（>=8px）或双/三击选词，普通单击绝不取词。
// 2. 首选 Windows 原生 UI Automation (TextPattern2 / TextPattern) 直接读选区——零按键、零剪贴板触碰。
// 3. 仅当非控件区拖拽/双击且 UIA 无结果时，执行多格式剪贴板完整备份 + 单次原子 SendInput(4) + 立即恢复 + Win+V 屏蔽标记。
//

#include "platform/selection/MouseSelection.h"

#include <QMetaObject>
#include <QPointer>
#include <QString>

#include <Windows.h>
#include <UIAutomation.h>
#include <objbase.h>
#include <oleauto.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

namespace {

constexpr int kDragThresholdPx = 8;
constexpr int kSettleDelayMs = 25;
constexpr int kFallbackPollStepMs = 15;
constexpr int kFallbackMaxWaitMs = 120;
constexpr int kMaxSelectionChars = 32768;
constexpr size_t kMaxClipboardSnapshotBytes = 32u * 1024u * 1024u;

bool isModifierKeyDown(int vk) {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

bool hasBlockingModifierHeld() {
    return isModifierKeyDown(VK_LCONTROL) || isModifierKeyDown(VK_RCONTROL)
        || isModifierKeyDown(VK_LMENU) || isModifierKeyDown(VK_RMENU)
        || isModifierKeyDown(VK_LWIN) || isModifierKeyDown(VK_RWIN);
}

bool hasAnyModifierForSyntheticCopy() {
    return hasBlockingModifierHeld()
        || isModifierKeyDown(VK_LSHIFT) || isModifierKeyDown(VK_RSHIFT);
}

bool isNonTextControlType(CONTROLTYPEID ct) {
    switch (ct) {
    case UIA_ScrollBarControlTypeId:
    case UIA_ThumbControlTypeId:
    case UIA_TitleBarControlTypeId:
    case UIA_TabControlTypeId:
    case UIA_TabItemControlTypeId:
    case UIA_ButtonControlTypeId:
    case UIA_SliderControlTypeId:
    case UIA_MenuItemControlTypeId:
    case UIA_MenuBarControlTypeId:
    case UIA_HeaderControlTypeId:
    case UIA_HeaderItemControlTypeId:
    case UIA_ToolBarControlTypeId:
    case UIA_SplitButtonControlTypeId:
        return true;
    default:
        return false;
    }
}

bool isShellDesktopForeground(HWND hwnd) {
    if (!hwnd)
        return false;
    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) <= 0)
        return false;
    return wcscmp(cls, L"Progman") == 0
        || wcscmp(cls, L"WorkerW") == 0
        || wcscmp(cls, L"Shell_TrayWnd") == 0
        || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0;
}

bool isNonHGlobalFormat(UINT fmt) {
    if ((fmt >= CF_PRIVATEFIRST && fmt <= CF_PRIVATELAST)
        || (fmt >= CF_GDIOBJFIRST && fmt <= CF_GDIOBJLAST))
        return true;
    switch (fmt) {
    case CF_BITMAP:
    case CF_DSPBITMAP:
    case CF_ENHMETAFILE:
    case CF_DSPENHMETAFILE:
    case CF_METAFILEPICT:
    case CF_DSPMETAFILEPICT:
    case CF_PALETTE:
    case CF_OWNERDISPLAY:
        return true;
    default:
        return false;
    }
}

class ClipboardLock {
public:
    ClipboardLock() {
        for (int i = 0; i < 6; ++i) {
            if (OpenClipboard(nullptr)) {
                locked_ = true;
                return;
            }
            Sleep(10);
        }
    }

    ~ClipboardLock() {
        if (locked_)
            CloseClipboard();
    }

    ClipboardLock(const ClipboardLock &) = delete;
    ClipboardLock &operator=(const ClipboardLock &) = delete;

    bool isLocked() const { return locked_; }

private:
    bool locked_ = false;
};

struct ClipboardFormatBlob {
    UINT format = 0;
    std::vector<std::uint8_t> bytes;
};

struct ClipboardSnapshot {
    bool valid = false;
    bool wasEmpty = true;
    std::vector<ClipboardFormatBlob> items;

    static UINT excludeMonitorFormat() {
        static const UINT fmt = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
        return fmt;
    }

    static UINT canIncludeHistoryFormat() {
        static const UINT fmt = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
        return fmt;
    }

    static UINT canUploadCloudFormat() {
        static const UINT fmt = RegisterClipboardFormatW(L"CanUploadToCloudClipboard");
        return fmt;
    }

    static bool isTransientMarkerFormat(UINT fmt) {
        return fmt != 0 && (fmt == excludeMonitorFormat()
            || fmt == canIncludeHistoryFormat()
            || fmt == canUploadCloudFormat());
    }

    static ClipboardSnapshot capture() {
        ClipboardSnapshot snap;
        ClipboardLock lock;
        if (!lock.isLocked())
            return snap;

        const UINT totalCount = CountClipboardFormats();
        if (totalCount == 0) {
            snap.valid = true;
            snap.wasEmpty = true;
            return snap;
        }
        snap.wasEmpty = false;

        bool sawNonMarkerFormat = false;
        size_t totalBytes = 0;
        UINT fmt = 0;
        while ((fmt = EnumClipboardFormats(fmt)) != 0) {
            if (isTransientMarkerFormat(fmt))
                continue;
            sawNonMarkerFormat = true;
            if (isNonHGlobalFormat(fmt))
                continue;
            HANDLE hData = GetClipboardData(fmt);
            if (!hData)
                continue;
            const SIZE_T sz = GlobalSize(hData);
            if (sz == 0)
                continue;
            if (totalBytes + static_cast<size_t>(sz) > kMaxClipboardSnapshotBytes) {
                // 剪贴板存在超大内容（如大位图）时，宁可跳过回退也绝不破坏用户剪贴板
                return ClipboardSnapshot{};
            }
            const void *ptr = GlobalLock(hData);
            if (!ptr)
                continue;
            ClipboardFormatBlob blob;
            blob.format = fmt;
            blob.bytes.resize(static_cast<size_t>(sz));
            std::memcpy(blob.bytes.data(), ptr, blob.bytes.size());
            GlobalUnlock(hData);
            totalBytes += blob.bytes.size();
            snap.items.push_back(std::move(blob));
        }

        // 若剪贴板里仅有上次恢复留下的屏蔽历史标记格式，视为空剪贴板
        if (!sawNonMarkerFormat) {
            snap.wasEmpty = true;
            snap.valid = true;
            return snap;
        }

        // 若原剪贴板非空但没有任何可安全克隆的 HGLOBAL 格式，不冒险覆盖
        if (snap.items.empty())
            return ClipboardSnapshot{};

        snap.valid = true;
        return snap;
    }

    static void putDwordFormat(UINT fmt, DWORD val) {
        if (fmt == 0)
            return;
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
        if (!hMem)
            return;
        void *dst = GlobalLock(hMem);
        if (dst) {
            std::memcpy(dst, &val, sizeof(DWORD));
            GlobalUnlock(hMem);
            if (!SetClipboardData(fmt, hMem))
                GlobalFree(hMem);
        } else {
            GlobalFree(hMem);
        }
    }

    void restoreLocked() const {
        if (!valid)
            return;
        if (!EmptyClipboard())
            return;
        // 标记为不写入 Windows Win+V 剪贴板历史与云剪贴板同步
        putDwordFormat(excludeMonitorFormat(), 1);
        putDwordFormat(canIncludeHistoryFormat(), 0);
        putDwordFormat(canUploadCloudFormat(), 0);

        if (wasEmpty)
            return;
        for (const auto &blob : items) {
            if (blob.bytes.empty())
                continue;
            HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, blob.bytes.size());
            if (!hMem)
                continue;
            void *dst = GlobalLock(hMem);
            if (!dst) {
                GlobalFree(hMem);
                continue;
            }
            std::memcpy(dst, blob.bytes.data(), blob.bytes.size());
            GlobalUnlock(hMem);
            if (!SetClipboardData(blob.format, hMem))
                GlobalFree(hMem);
        }
    }
};

QString readUnicodeTextLocked() {
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (!hData)
        return {};
    const auto *ptr = static_cast<const wchar_t *>(GlobalLock(hData));
    if (!ptr)
        return {};
    const SIZE_T maxWchars = GlobalSize(hData) / sizeof(wchar_t);
    size_t len = 0;
    while (len < static_cast<size_t>(maxWchars) && len < static_cast<size_t>(kMaxSelectionChars) && ptr[len] != L'\0')
        ++len;
    const QString text = QString::fromWCharArray(ptr, static_cast<qsizetype>(len));
    GlobalUnlock(hData);
    return text;
}

bool sendAtomicCtrlC() {
    // 严格遵守 D-001：单次原子 SendInput(4) 提交，显式 VK_LCONTROL + 扫描码，先松 'C' 再松左 Ctrl，零 Sleep 占键
    const WORD ctrlScan = static_cast<WORD>(MapVirtualKeyW(VK_LCONTROL, MAPVK_VK_TO_VSC));
    const WORD cScan = static_cast<WORD>(MapVirtualKeyW('C', MAPVK_VK_TO_VSC));
    INPUT inputs[4] = {};

    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_LCONTROL;
    inputs[0].ki.wScan = ctrlScan;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = 'C';
    inputs[1].ki.wScan = cScan;

    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = 'C';
    inputs[2].ki.wScan = cScan;
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;

    inputs[3].type = INPUT_KEYBOARD;
    inputs[3].ki.wVk = VK_LCONTROL;
    inputs[3].ki.wScan = ctrlScan;
    inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;

    return SendInput(ARRAYSIZE(inputs), inputs, sizeof(INPUT)) == ARRAYSIZE(inputs);
}

QString extractRangesText(IUIAutomationTextRangeArray *ranges) {
    if (!ranges)
        return {};
    int count = 0;
    if (FAILED(ranges->get_Length(&count)) || count <= 0)
        return {};

    QString combined;
    int remaining = kMaxSelectionChars;
    for (int i = 0; i < count && remaining > 0; ++i) {
        IUIAutomationTextRange *range = nullptr;
        if (FAILED(ranges->GetElement(i, &range)) || !range)
            continue;
        BSTR bstr = nullptr;
        if (SUCCEEDED(range->GetText(remaining, &bstr)) && bstr) {
            const UINT len = SysStringLen(bstr);
            if (len > 0) {
                if (!combined.isEmpty())
                    combined.append(QLatin1Char('\n'));
                combined.append(QString::fromWCharArray(bstr, static_cast<qsizetype>(len)));
                remaining = std::max(0, remaining - static_cast<int>(len));
            }
            SysFreeString(bstr);
        }
        range->Release();
    }
    return combined.trimmed();
}

bool tryReadSelectionViaUia(IUIAutomation *uia, POINT upPt, QString &outText, bool &skipFallback) {
    skipFallback = false;
    outText.clear();
    if (!uia)
        return false;

    // 检查抬起点下的 UI 控件类型，拖拽滚动条/标签页/标题栏/按钮时直接跳过回退复制
    IUIAutomationElement *hitElem = nullptr;
    if (SUCCEEDED(uia->ElementFromPoint(upPt, &hitElem)) && hitElem) {
        CONTROLTYPEID ct = 0;
        if (SUCCEEDED(hitElem->get_CurrentControlType(&ct)) && isNonTextControlType(ct)) {
            skipFallback = true;
        }
        hitElem->Release();
        if (skipFallback)
            return false;
    }

    IUIAutomationElement *focused = nullptr;
    if (FAILED(uia->GetFocusedElement(&focused)) || !focused)
        return false;

    auto tryElement = [&outText](IUIAutomationElement *elem) -> bool {
        if (!elem)
            return false;
        IUIAutomationTextPattern2 *tp2 = nullptr;
        if (SUCCEEDED(elem->GetCurrentPatternAs(UIA_TextPattern2Id, IID_PPV_ARGS(&tp2))) && tp2) {
            IUIAutomationTextRangeArray *ranges = nullptr;
            if (SUCCEEDED(tp2->GetSelection(&ranges)) && ranges) {
                outText = extractRangesText(ranges);
                ranges->Release();
            }
            tp2->Release();
            if (!outText.isEmpty())
                return true;
        }
        IUIAutomationTextPattern *tp = nullptr;
        if (SUCCEEDED(elem->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&tp))) && tp) {
            IUIAutomationTextRangeArray *ranges = nullptr;
            if (SUCCEEDED(tp->GetSelection(&ranges)) && ranges) {
                outText = extractRangesText(ranges);
                ranges->Release();
            }
            tp->Release();
            if (!outText.isEmpty())
                return true;
        }
        return false;
    };

    bool found = tryElement(focused);
    focused->Release();
    return found;
}

} // namespace

struct MouseSelection::WinBackend {
    struct CaptureJob {
        std::uint64_t generation = 0;
        POINT upPt{0, 0};
    };

    QPointer<MouseSelection> owner;
    std::atomic<bool> stopFlag{false};
    std::atomic<std::uint64_t> generation{0};
    std::atomic<DWORD> hookThreadId{0};
    HHOOK mouseHook = nullptr;

    // 仅由低级鼠标钩子线程访问的状态
    bool downValid = false;
    bool downSuppressed = false;
    bool downModHeld = false;
    POINT downPt{0, 0};
    ULONGLONG lastUpTick = 0;
    POINT lastUpPt{0, 0};

    std::mutex jobMutex;
    std::condition_variable jobCv;
    bool hookQueueReady = false;
    bool hasPendingJob = false;
    CaptureJob pendingJob{};

    std::thread hookThread;
    std::thread workerThread;

    static std::atomic<WinBackend *> activeHookTarget;

    void emitSelectionOnGui(const QString &text) {
        QPointer<MouseSelection> target = owner;
        if (!target)
            return;
        QMetaObject::invokeMethod(target.data(), [target, text]() {
            if (!target || !target->if_mouse_select)
                return;
            const QString cleaned = text.trimmed();
            if (cleaned.isEmpty())
                return;
            const std::string utf8 = cleaned.toStdString();
            if (utf8 == target->last_selected_text)
                return;
            target->current_selected_text = utf8;
            target->last_selected_text = utf8;
            emit target->passSelectedText(cleaned);
        }, Qt::QueuedConnection);
    }

    void emitClearedOnGui() {
        QPointer<MouseSelection> target = owner;
        if (!target)
            return;
        QMetaObject::invokeMethod(target.data(), [target]() {
            if (!target)
                return;
            target->last_selected_text.clear();
            emit target->selectionCleared();
        }, Qt::QueuedConnection);
    }

    void scheduleCapture(POINT upPt) {
        const std::uint64_t gen = generation.fetch_add(1, std::memory_order_acq_rel) + 1;
        {
            std::lock_guard<std::mutex> lock(jobMutex);
            pendingJob = CaptureJob{gen, upPt};
            hasPendingJob = true;
        }
        jobCv.notify_one();
    }

    void cancelPendingAndClear() {
        generation.fetch_add(1, std::memory_order_acq_rel);
        {
            std::lock_guard<std::mutex> lock(jobMutex);
            hasPendingJob = false;
        }
        jobCv.notify_one();
        emitClearedOnGui();
    }

    static LRESULT CALLBACK lowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && lParam != 0) {
            WinBackend *self = activeHookTarget.load(std::memory_order_acquire);
            if (self && !self->stopFlag.load(std::memory_order_relaxed)) {
                const auto *info = reinterpret_cast<const MSLLHOOKSTRUCT *>(lParam);
                // 忽略注入的合成鼠标事件
                if ((info->flags & LLMHF_INJECTED) == 0) {
                    if (wParam == WM_LBUTTONDOWN) {
                        self->downValid = true;
                        self->downPt = info->pt;
                        self->downModHeld = hasBlockingModifierHeld();
                        self->downSuppressed = self->owner ? self->owner->shouldSuppress(info->pt.x, info->pt.y) : false;
                    } else if (wParam == WM_LBUTTONUP && self->downValid) {
                        self->downValid = false;
                        const POINT upPt = info->pt;
                        const bool enabled = self->owner && self->owner->if_mouse_select.load(std::memory_order_relaxed);
                        const bool upSuppressed = self->owner ? self->owner->shouldSuppress(upPt.x, upPt.y) : false;
                        if (!enabled || self->downSuppressed || upSuppressed || self->downModHeld || hasBlockingModifierHeld()) {
                            self->lastUpTick = 0;
                        } else {
                            const int dx = std::abs(upPt.x - self->downPt.x);
                            const int dy = std::abs(upPt.y - self->downPt.y);
                            const bool isDrag = (dx >= kDragThresholdPx || dy >= kDragThresholdPx);

                            const ULONGLONG now = GetTickCount64();
                            const DWORD dblMs = std::clamp<DWORD>(GetDoubleClickTime(), 200, 800);
                            const int dblX = std::max(6, GetSystemMetrics(SM_CXDOUBLECLK));
                            const int dblY = std::max(6, GetSystemMetrics(SM_CYDOUBLECLK));
                            const bool isMultiClick = (self->lastUpTick != 0
                                && (now - self->lastUpTick) <= dblMs
                                && std::abs(upPt.x - self->lastUpPt.x) <= dblX
                                && std::abs(upPt.y - self->lastUpPt.y) <= dblY);

                            self->lastUpTick = now;
                            self->lastUpPt = upPt;

                            if (isDrag || isMultiClick) {
                                self->scheduleCapture(upPt);
                            } else {
                                // 普通单击：绝不取词、不碰 Ctrl、不碰剪贴板，仅通知收起旧气泡
                                self->cancelPendingAndClear();
                            }
                        }
                    }
                }
            }
        }
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    void runHookLoop() {
        // 先强制创建线程消息队列，再发布 hookThreadId，确保析构时的 PostThreadMessageW(WM_QUIT) 必达
        MSG msg{};
        PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
        hookThreadId.store(GetCurrentThreadId(), std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(jobMutex);
            hookQueueReady = true;
        }
        jobCv.notify_all();

        if (stopFlag.load(std::memory_order_acquire))
            return;

        activeHookTarget.store(this, std::memory_order_release);
        mouseHook = SetWindowsHookExW(WH_MOUSE_LL, &WinBackend::lowLevelMouseProc, GetModuleHandleW(nullptr), 0);

        if (mouseHook) {
            while (!stopFlag.load(std::memory_order_relaxed)) {
                const BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
                if (ret <= 0)
                    break;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            UnhookWindowsHookEx(mouseHook);
            mouseHook = nullptr;
        }
        WinBackend *expected = this;
        activeHookTarget.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
    }

    void runWorkerLoop() {
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IUIAutomation *uia = nullptr;
        if (SUCCEEDED(comHr) || comHr == RPC_E_CHANGED_MODE) {
            CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia));
        }

        while (!stopFlag.load(std::memory_order_relaxed)) {
            CaptureJob job{};
            {
                std::unique_lock<std::mutex> lock(jobMutex);
                jobCv.wait(lock, [this]() {
                    return stopFlag.load(std::memory_order_relaxed) || hasPendingJob;
                });
                if (stopFlag.load(std::memory_order_relaxed))
                    break;
                job = pendingJob;
                hasPendingJob = false;
            }

            // 等待目标应用完成选区提交，若期间出现新点击或退出则立即中断
            {
                std::unique_lock<std::mutex> lock(jobMutex);
                jobCv.wait_for(lock, std::chrono::milliseconds(kSettleDelayMs), [this, &job]() {
                    return stopFlag.load(std::memory_order_relaxed)
                        || generation.load(std::memory_order_acquire) != job.generation;
                });
            }
            if (stopFlag.load(std::memory_order_relaxed)
                || generation.load(std::memory_order_acquire) != job.generation)
                continue;
            if (!owner || !owner->if_mouse_select.load(std::memory_order_relaxed))
                continue;
            if (isModifierKeyDown(VK_LBUTTON) || hasBlockingModifierHeld())
                continue;

            const HWND fg = GetForegroundWindow();
            if (!fg || isShellDesktopForeground(fg))
                continue;
            DWORD fgPid = 0;
            GetWindowThreadProcessId(fg, &fgPid);
            if (fgPid == GetCurrentProcessId())
                continue;

            // 路径 1（首选）：Windows 原生 UI Automation，零按键、零剪贴板触碰
            QString selected;
            bool skipFallback = false;
            if (tryReadSelectionViaUia(uia, job.upPt, selected, skipFallback) && !selected.isEmpty()) {
                emitSelectionOnGui(selected);
                continue;
            }
            if (skipFallback)
                continue;

            // 路径 2（受控回退）：仅当非控件区真实拖拽/双击、无任何物理修饰键按下、且原剪贴板可安全多格式快照时执行
            if (stopFlag.load(std::memory_order_relaxed)
                || generation.load(std::memory_order_acquire) != job.generation
                || !owner || !owner->if_mouse_select.load(std::memory_order_relaxed)
                || hasAnyModifierForSyntheticCopy()
                || isModifierKeyDown(VK_LBUTTON))
                continue;

            const ClipboardSnapshot snapshot = ClipboardSnapshot::capture();
            if (!snapshot.valid)
                continue;

            const DWORD seqBefore = GetClipboardSequenceNumber();
            if (!sendAtomicCtrlC())
                continue;

            // 一旦发出原子 Ctrl+C，即使期间出现新点击或退出也必须等满窗口并恢复原剪贴板（遵守 D-001）
            bool changed = false;
            int waitedMs = 0;
            while (waitedMs < kFallbackMaxWaitMs) {
                if (GetClipboardSequenceNumber() != seqBefore) {
                    changed = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(kFallbackPollStepMs));
                waitedMs += kFallbackPollStepMs;
            }
            if (!changed && GetClipboardSequenceNumber() != seqBefore)
                changed = true;

            if (!changed)
                continue;

            QString copiedText;
            {
                ClipboardLock lock;
                if (lock.isLocked()) {
                    copiedText = readUnicodeTextLocked();
                    snapshot.restoreLocked();
                }
            }
            if (!copiedText.trimmed().isEmpty()
                && !stopFlag.load(std::memory_order_relaxed)
                && generation.load(std::memory_order_acquire) == job.generation) {
                emitSelectionOnGui(copiedText);
            }
        }

        if (uia)
            uia->Release();
        if (SUCCEEDED(comHr))
            CoUninitialize();
    }

    void start(MouseSelection *self) {
        owner = self;
        workerThread = std::thread([this]() { runWorkerLoop(); });
        hookThread = std::thread([this]() { runHookLoop(); });
    }

    void stop() {
        stopFlag.store(true, std::memory_order_release);
        generation.fetch_add(1, std::memory_order_acq_rel);
        jobCv.notify_all();
        if (hookThread.joinable()) {
            std::unique_lock<std::mutex> lock(jobMutex);
            jobCv.wait_for(lock, std::chrono::milliseconds(500), [this]() { return hookQueueReady; });
            lock.unlock();
            const DWORD tid = hookThreadId.load(std::memory_order_acquire);
            if (tid != 0)
                PostThreadMessageW(tid, WM_QUIT, 0, 0);
            hookThread.join();
        }
        if (workerThread.joinable())
            workerThread.join();
    }
};

std::atomic<MouseSelection::WinBackend *> MouseSelection::WinBackend::activeHookTarget{nullptr};

MouseSelection::MouseSelection(QObject *parent) : QObject(parent) {
    if_mouse_select = true;
    winBackend_ = std::make_unique<WinBackend>();
    winBackend_->start(this);
}

MouseSelection::~MouseSelection() {
    if (winBackend_) {
        winBackend_->stop();
        winBackend_.reset();
    }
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
    if (!enabled && winBackend_) {
        winBackend_->cancelPendingAndClear();
    }
}

bool MouseSelection::isAvailable() const {
    return true;
}
