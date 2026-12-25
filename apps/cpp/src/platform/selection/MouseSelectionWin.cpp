//
// Windows 11 无侵入划词引擎（遵循用户纪律 D-001）：
// 1. WH_MOUSE_LL 低级钩子严格识别真实拖拽（>=8px）或双/三击选词，过滤窗口拖动/缩放与普通单击。
// 2. 借鉴 0xfullex/selection-hook (MIT) 经实机验证的三级取词流水线：
//    (a) Windows 原生 UI Automation（ElementFromHandle 探活 + 抬起点/焦点祖先链 TextPattern2/TextPattern/TextChildPattern + LegacyIAccessible + U+FFFC 清洗 + Chromium 首次唤醒重试）——零按键、零剪贴板触碰；
//    (b) MSAA IAccessible（AccessibleObjectFromWindow，并识别文件/图标等非文本对象选区以阻断回退）+ Win32 EM_GETSEL；
//    (c) 受控剪贴板回退（光标形态启发式 + 多格式含 CF_ENHMETAFILE 完整快照 + 先 Ctrl+Insert 后 Ctrl+C 单次原子 SendInput(4) 零 Sleep + 10ms 落盘等待 + 无条件恢复与 Win+V 屏蔽）。
//

#include "platform/selection/MouseSelection.h"

#include <QMetaObject>
#include <QPointer>
#include <QString>

#include <Windows.h>
#include <UIAutomation.h>
#include <objbase.h>
#include <oleacc.h>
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
constexpr int kWindowMoveTolerancePx = 2;
constexpr int kSettleDelayMs = 25;
constexpr int kChromiumUiaWakeRetryMs = 50;
constexpr int kFallbackPollStepMs = 5;
constexpr int kCtrlInsertWaitMs = 100;
constexpr int kCtrlCWaitMs = 180;
constexpr int kClipboardPostChangeSettleMs = 10;
constexpr int kMaxSelectionChars = 32768;
constexpr int kMaxPointAncestorHops = 14;
constexpr int kMaxFocusAncestorHops = 10;
constexpr size_t kMaxClipboardSnapshotBytes = 32u * 1024u * 1024u;

enum class RetrievalResult {
    Unavailable,
    TextFound,
    NonTextSelection,
};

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

HCURSOR queryCurrentCursor() {
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || (ci.flags & CURSOR_SHOWING) == 0)
        return nullptr;
    return ci.hCursor;
}

bool hasWindowMoved(const RECT &a, const RECT &b) {
    return std::abs(a.left - b.left) > kWindowMoveTolerancePx
        || std::abs(a.top - b.top) > kWindowMoveTolerancePx
        || std::abs(a.right - b.right) > kWindowMoveTolerancePx
        || std::abs(a.bottom - b.bottom) > kWindowMoveTolerancePx;
}

bool isNonTextControlType(CONTROLTYPEID ct) {
    switch (ct) {
    case UIA_ScrollBarControlTypeId:
    case UIA_ThumbControlTypeId:
    case UIA_TitleBarControlTypeId:
    case UIA_TabControlTypeId:
    case UIA_TabItemControlTypeId:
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

bool isTextLikelyControlType(CONTROLTYPEID ct) {
    switch (ct) {
    case UIA_DocumentControlTypeId:
    case UIA_TextControlTypeId:
    case UIA_EditControlTypeId:
    case UIA_GroupControlTypeId:
    case UIA_HyperlinkControlTypeId:
        return true;
    default:
        return false;
    }
}

bool getWindowClassName(HWND hwnd, wchar_t *buf, int bufCount) {
    if (!hwnd || !buf || bufCount <= 0)
        return false;
    buf[0] = L'\0';
    return GetClassNameW(hwnd, buf, bufCount) > 0;
}

bool isChromiumForeground(HWND hwnd) {
    wchar_t cls[64] = {};
    if (!getWindowClassName(hwnd, cls, ARRAYSIZE(cls)))
        return false;
    return wcsncmp(cls, L"Chrome_WidgetWin_", 17) == 0
        || wcscmp(cls, L"MozillaWindowClass") == 0;
}

bool isTerminalWindow(HWND hwnd) {
    wchar_t cls[64] = {};
    if (!getWindowClassName(hwnd, cls, ARRAYSIZE(cls)))
        return false;
    return wcscmp(cls, L"ConsoleWindowClass") == 0
        || wcscmp(cls, L"CASCADIA_HOSTING_WINDOW_CLASS") == 0
        || wcscmp(cls, L"mintty") == 0;
}

bool isShellDesktopForeground(HWND hwnd) {
    wchar_t cls[64] = {};
    if (!getWindowClassName(hwnd, cls, ARRAYSIZE(cls)))
        return false;
    return wcscmp(cls, L"Progman") == 0
        || wcscmp(cls, L"WorkerW") == 0
        || wcscmp(cls, L"Shell_TrayWnd") == 0
        || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0;
}

// 清除 Chromium/UIA 为内联图标/嵌入对象插入的 U+FFFC 及紧邻的合成换行，保留正文原有换行
QString stripObjectReplacementChars(const QString &input) {
    constexpr QChar kObjReplacement(0xFFFC);
    if (!input.contains(kObjReplacement))
        return input;

    QString out;
    out.reserve(input.size());
    const qsizetype n = input.size();
    for (qsizetype i = 0; i < n; ++i) {
        if (input[i] != kObjReplacement) {
            out.append(input[i]);
            continue;
        }
        // 去掉紧邻前置的至多一个 CRLF / LF / CR
        if (!out.isEmpty() && out.back() == QLatin1Char('\n')) {
            out.chop(1);
            if (!out.isEmpty() && out.back() == QLatin1Char('\r'))
                out.chop(1);
        } else if (!out.isEmpty() && out.back() == QLatin1Char('\r')) {
            out.chop(1);
        }
        // 跳过紧邻后置的至多一个 CRLF / LF / CR
        if (i + 1 < n && input[i + 1] == QLatin1Char('\r')) {
            ++i;
            if (i + 1 < n && input[i + 1] == QLatin1Char('\n'))
                ++i;
        } else if (i + 1 < n && input[i + 1] == QLatin1Char('\n')) {
            ++i;
        }
    }
    return out;
}

bool isSkippedBackupFormat(UINT fmt) {
    if ((fmt >= CF_PRIVATEFIRST && fmt <= CF_PRIVATELAST)
        || (fmt >= CF_GDIOBJFIRST && fmt <= CF_GDIOBJLAST))
        return true;
    switch (fmt) {
    // Windows 自动从 CF_UNICODETEXT / CF_DIB / CF_ENHMETAFILE 合成的派生格式
    case CF_TEXT:
    case CF_OEMTEXT:
    case CF_LOCALE:
    case CF_BITMAP:
    case CF_PALETTE:
    case CF_METAFILEPICT:
    // 显示器/所有者自绘句柄，不可按 HGLOBAL 克隆
    case CF_OWNERDISPLAY:
    case CF_DSPTEXT:
    case CF_DSPBITMAP:
    case CF_DSPMETAFILEPICT:
    case CF_DSPENHMETAFILE:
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
            Sleep(5);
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

        if (CountClipboardFormats() == 0) {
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
            if (isSkippedBackupFormat(fmt))
                continue;

            // CF_ENHMETAFILE 使用 HENHMETAFILE 而非 HGLOBAL，需用 GetEnhMetaFileBits 备份
            if (fmt == CF_ENHMETAFILE) {
                auto hEmf = static_cast<HENHMETAFILE>(GetClipboardData(CF_ENHMETAFILE));
                if (!hEmf)
                    continue;
                const UINT emfSize = GetEnhMetaFileBits(hEmf, 0, nullptr);
                if (emfSize == 0)
                    continue;
                if (totalBytes + static_cast<size_t>(emfSize) > kMaxClipboardSnapshotBytes)
                    return ClipboardSnapshot{};
                ClipboardFormatBlob blob;
                blob.format = CF_ENHMETAFILE;
                blob.bytes.resize(emfSize);
                if (GetEnhMetaFileBits(hEmf, emfSize, blob.bytes.data()) == emfSize) {
                    totalBytes += blob.bytes.size();
                    snap.items.push_back(std::move(blob));
                }
                continue;
            }

            HANDLE hData = GetClipboardData(fmt);
            if (!hData)
                continue;
            const SIZE_T sz = GlobalSize(hData);
            if (sz == 0)
                continue;
            if (totalBytes + static_cast<size_t>(sz) > kMaxClipboardSnapshotBytes) {
                // 剪贴板存在超大内容时宁可跳过回退也绝不破坏用户剪贴板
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

        // 若原剪贴板非空但没有任何可安全克隆的格式，不冒险覆盖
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
            if (blob.format == CF_ENHMETAFILE) {
                HENHMETAFILE hEmf = SetEnhMetaFileBits(static_cast<UINT>(blob.bytes.size()), blob.bytes.data());
                if (hEmf && !SetClipboardData(CF_ENHMETAFILE, hEmf))
                    DeleteEnhMetaFile(hEmf);
                continue;
            }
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

QString readClipboardTextLocked() {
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

bool sendAtomicCopyShortcut(WORD keyVk, bool extendedKey) {
    // 严格遵守 D-001：单次原子 SendInput(4) 提交，显式 VK_LCONTROL + 扫描码，先松功能键再松左 Ctrl，零 Sleep 占键
    const WORD ctrlScan = static_cast<WORD>(MapVirtualKeyW(VK_LCONTROL, MAPVK_VK_TO_VSC));
    const WORD keyScan = static_cast<WORD>(MapVirtualKeyW(keyVk, MAPVK_VK_TO_VSC));
    const DWORD extFlag = extendedKey ? KEYEVENTF_EXTENDEDKEY : 0;
    INPUT inputs[4] = {};

    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_LCONTROL;
    inputs[0].ki.wScan = ctrlScan;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = keyVk;
    inputs[1].ki.wScan = keyScan;
    inputs[1].ki.dwFlags = extFlag;

    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = keyVk;
    inputs[2].ki.wScan = keyScan;
    inputs[2].ki.dwFlags = extFlag | KEYEVENTF_KEYUP;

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
                QString piece = stripObjectReplacementChars(QString::fromWCharArray(bstr, static_cast<qsizetype>(len)));
                if (!piece.isEmpty()) {
                    if (!combined.isEmpty())
                        combined.append(QLatin1Char('\n'));
                    combined.append(piece);
                    remaining = std::max(0, remaining - static_cast<int>(piece.size()));
                }
            }
            SysFreeString(bstr);
        }
        range->Release();
    }
    return combined.trimmed();
}

bool tryElementTextPattern(IUIAutomationElement *elem, QString &outText) {
    if (!elem)
        return false;
    // 仅调用 GetSelection()，禁止对 DocumentRange 调用 GetAttributeValue 以免冻结 Chromium 主线程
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
    // Edge / Chrome / Word / OneNote 行内文本或链接常通过 TextChildPattern 指向所属 Document 容器
    IUIAutomationTextChildPattern *tcp = nullptr;
    if (SUCCEEDED(elem->GetCurrentPatternAs(UIA_TextChildPatternId, IID_PPV_ARGS(&tcp))) && tcp) {
        IUIAutomationElement *container = nullptr;
        bool ok = false;
        if (SUCCEEDED(tcp->get_TextContainer(&container)) && container) {
            IUIAutomationTextPattern *ctp = nullptr;
            if (SUCCEEDED(container->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&ctp))) && ctp) {
                IUIAutomationTextRangeArray *ranges = nullptr;
                if (SUCCEEDED(ctp->GetSelection(&ranges)) && ranges) {
                    outText = extractRangesText(ranges);
                    ranges->Release();
                    ok = !outText.isEmpty();
                }
                ctp->Release();
            }
            container->Release();
        }
        tcp->Release();
        if (ok)
            return true;
    }
    return false;
}

RetrievalResult classifyAccessibleRole(IAccessible *acc, const VARIANT &child) {
    if (!acc)
        return RetrievalResult::Unavailable;
    VARIANT role;
    VariantInit(&role);
    RetrievalResult result = RetrievalResult::Unavailable;
    if (acc->get_accRole(child, &role) == S_OK && role.vt == VT_I4) {
        switch (role.lVal) {
        case ROLE_SYSTEM_TITLEBAR:
        case ROLE_SYSTEM_MENUBAR:
        case ROLE_SYSTEM_SCROLLBAR:
        case ROLE_SYSTEM_GRIP:
        case ROLE_SYSTEM_MENUPOPUP:
        case ROLE_SYSTEM_MENUITEM:
        case ROLE_SYSTEM_TOOLBAR:
        case ROLE_SYSTEM_STATUSBAR:
        case ROLE_SYSTEM_COLUMNHEADER:
        case ROLE_SYSTEM_ROWHEADER:
        case ROLE_SYSTEM_LISTITEM:
        case ROLE_SYSTEM_OUTLINEITEM:
        case ROLE_SYSTEM_PAGETAB:
        case ROLE_SYSTEM_PAGETABLIST:
        case ROLE_SYSTEM_PUSHBUTTON:
        case ROLE_SYSTEM_CHECKBUTTON:
        case ROLE_SYSTEM_RADIOBUTTON:
        case ROLE_SYSTEM_SPLITBUTTON:
        case ROLE_SYSTEM_BUTTONDROPDOWN:
        case ROLE_SYSTEM_BUTTONMENU:
        case ROLE_SYSTEM_SLIDER:
        case ROLE_SYSTEM_SPINBUTTON:
        case ROLE_SYSTEM_INDICATOR:
        case ROLE_SYSTEM_GRAPHIC:
        case ROLE_SYSTEM_OUTLINEBUTTON:
            result = RetrievalResult::NonTextSelection;
            break;
        default:
            break;
        }
    }
    VariantClear(&role);
    return result;
}

RetrievalResult processAccessibleSelection(IAccessible *acc, QString &outText) {
    if (!acc)
        return RetrievalResult::Unavailable;
    VARIANT sel;
    VariantInit(&sel);
    RetrievalResult result = RetrievalResult::Unavailable;
    if (SUCCEEDED(acc->get_accSelection(&sel))) {
        if (sel.vt == VT_BSTR && sel.bstrVal) {
            const UINT len = SysStringLen(sel.bstrVal);
            if (len > 0) {
                const QString text = stripObjectReplacementChars(
                    QString::fromWCharArray(sel.bstrVal, static_cast<qsizetype>(std::min<UINT>(len, static_cast<UINT>(kMaxSelectionChars))))).trimmed();
                if (!text.isEmpty()) {
                    outText = text;
                    result = RetrievalResult::TextFound;
                }
            }
        } else if (sel.vt == VT_UNKNOWN || (sel.vt & VT_ARRAY) != 0) {
            // 文件列表/树节点/图标多选等非文本对象，必须阻断剪贴板模拟复制
            result = RetrievalResult::NonTextSelection;
        } else if (sel.vt == VT_I4) {
            result = classifyAccessibleRole(acc, sel);
        } else if (sel.vt == VT_DISPATCH && sel.pdispVal) {
            IAccessible *selectedAcc = nullptr;
            if (sel.pdispVal->QueryInterface(IID_IAccessible, reinterpret_cast<void **>(&selectedAcc)) == S_OK && selectedAcc) {
                VARIANT childSelf;
                VariantInit(&childSelf);
                childSelf.vt = VT_I4;
                childSelf.lVal = CHILDID_SELF;
                result = classifyAccessibleRole(selectedAcc, childSelf);
                selectedAcc->Release();
            }
        }
    }
    VariantClear(&sel);
    return result;
}

bool tryElementAndAncestors(
    IUIAutomationTreeWalker *walker,
    IUIAutomationElement *start,
    int maxHops,
    QString &outText) {
    if (!start || maxHops <= 0)
        return false;
    start->AddRef();
    IUIAutomationElement *cur = start;
    for (int hop = 0; hop < maxHops && cur; ++hop) {
        if (tryElementTextPattern(cur, outText)) {
            cur->Release();
            return true;
        }
        IUIAutomationElement *parent = nullptr;
        HRESULT hr = E_FAIL;
        if (hop + 1 < maxHops && walker) {
            CONTROLTYPEID ct = 0;
            const bool hitWindowRoot = SUCCEEDED(cur->get_CurrentControlType(&ct)) && ct == UIA_WindowControlTypeId;
            if (!hitWindowRoot)
                hr = walker->GetParentElement(cur, &parent);
        }
        cur->Release();
        if (FAILED(hr) || !parent)
            break;
        cur = parent;
    }
    return false;
}

RetrievalResult tryReadSelectionViaUia(
    IUIAutomation *uia,
    HWND fg,
    POINT upPt,
    QString &outText,
    CONTROLTYPEID &observedControlType) {
    observedControlType = UIA_WindowControlTypeId;
    outText.clear();
    if (!uia || !fg)
        return RetrievalResult::Unavailable;

    // 先对目标 HWND 做一次 ElementFromHandle 探活（部分 UIA Provider 依赖此调用激活）
    IUIAutomationElement *winElem = nullptr;
    if (SUCCEEDED(uia->ElementFromHandle(fg, &winElem)) && winElem) {
        winElem->Release();
    }

    IUIAutomationTreeWalker *walker = nullptr;
    uia->get_ControlViewWalker(&walker);

    // 1. 从鼠标抬起点元素及祖先链取 TextPattern（Edge/Chrome 网页正文常挂在祖先 Document 上）
    IUIAutomationElement *hitElem = nullptr;
    if (SUCCEEDED(uia->ElementFromPoint(upPt, &hitElem)) && hitElem) {
        CONTROLTYPEID ct = 0;
        if (SUCCEEDED(hitElem->get_CurrentControlType(&ct))) {
            observedControlType = ct;
            if (isNonTextControlType(ct)) {
                hitElem->Release();
                if (walker)
                    walker->Release();
                return RetrievalResult::NonTextSelection;
            }
        }
        const bool found = tryElementAndAncestors(walker, hitElem, kMaxPointAncestorHops, outText);
        hitElem->Release();
        if (found) {
            if (walker)
                walker->Release();
            return RetrievalResult::TextFound;
        }
    }

    // 2. 从焦点元素依次尝试 TextPattern -> LegacyIAccessible -> 祖先链 TextPattern（覆盖 Chromium tabindex 容器）
    RetrievalResult legacyResult = RetrievalResult::Unavailable;
    IUIAutomationElement *focused = nullptr;
    if (SUCCEEDED(uia->GetFocusedElement(&focused)) && focused) {
        CONTROLTYPEID ct = 0;
        const bool hasCt = SUCCEEDED(focused->get_CurrentControlType(&ct));
        if (hasCt && !isTextLikelyControlType(observedControlType))
            observedControlType = ct;

        if (tryElementTextPattern(focused, outText)) {
            focused->Release();
            if (walker)
                walker->Release();
            return RetrievalResult::TextFound;
        }

        IUIAutomationLegacyIAccessiblePattern *legacyPat = nullptr;
        if (SUCCEEDED(focused->GetCurrentPatternAs(UIA_LegacyIAccessiblePatternId, IID_PPV_ARGS(&legacyPat))) && legacyPat) {
            IAccessible *acc = nullptr;
            if (SUCCEEDED(legacyPat->GetIAccessible(&acc)) && acc) {
                legacyResult = processAccessibleSelection(acc, outText);
                acc->Release();
            }
            legacyPat->Release();
            if (legacyResult == RetrievalResult::TextFound) {
                focused->Release();
                if (walker)
                    walker->Release();
                return RetrievalResult::TextFound;
            }
        }

        if (walker && (!hasCt || ct != UIA_WindowControlTypeId)) {
            IUIAutomationElement *parent = nullptr;
            if (SUCCEEDED(walker->GetParentElement(focused, &parent)) && parent) {
                const bool found = tryElementAndAncestors(walker, parent, kMaxFocusAncestorHops - 1, outText);
                parent->Release();
                if (found) {
                    focused->Release();
                    walker->Release();
                    return RetrievalResult::TextFound;
                }
            }
        }
        focused->Release();
    }

    if (walker)
        walker->Release();
    return legacyResult == RetrievalResult::NonTextSelection
        ? RetrievalResult::NonTextSelection
        : RetrievalResult::Unavailable;
}

RetrievalResult tryReadSelectionViaAccessible(HWND hwnd, QString &outText) {
    outText.clear();
    if (!hwnd)
        return RetrievalResult::Unavailable;
    IAccessible *acc = nullptr;
    if (FAILED(AccessibleObjectFromWindow(hwnd, OBJID_CLIENT, IID_IAccessible, reinterpret_cast<void **>(&acc))) || !acc)
        return RetrievalResult::Unavailable;
    const RetrievalResult res = processAccessibleSelection(acc, outText);
    acc->Release();
    return res;
}

bool tryReadWin32EditSelection(HWND fg, QString &outText) {
    outText.clear();
    if (!fg)
        return false;
    const DWORD fgTid = GetWindowThreadProcessId(fg, nullptr);
    if (fgTid == 0)
        return false;
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    if (!GetGUIThreadInfo(fgTid, &gti) || !gti.hwndFocus)
        return false;

    DWORD selStart = 0;
    DWORD selEnd = 0;
    DWORD_PTR res = 0;
    if (!SendMessageTimeoutW(
            gti.hwndFocus,
            EM_GETSEL,
            reinterpret_cast<WPARAM>(&selStart),
            reinterpret_cast<LPARAM>(&selEnd),
            SMTO_ABORTIFHUNG,
            60,
            &res))
        return false;
    if (selEnd <= selStart)
        return false;

    DWORD_PTR textLen = 0;
    if (!SendMessageTimeoutW(gti.hwndFocus, WM_GETTEXTLENGTH, 0, 0, SMTO_ABORTIFHUNG, 60, &textLen)
        || textLen == 0 || textLen > 262144)
        return false;

    std::vector<wchar_t> buf(static_cast<size_t>(textLen) + 1, L'\0');
    DWORD_PTR copied = 0;
    if (!SendMessageTimeoutW(
            gti.hwndFocus,
            WM_GETTEXT,
            static_cast<WPARAM>(buf.size()),
            reinterpret_cast<LPARAM>(buf.data()),
            SMTO_ABORTIFHUNG,
            60,
            &copied))
        return false;
    if (selStart >= copied)
        return false;
    const size_t clampedEnd = std::min<size_t>(selEnd, static_cast<size_t>(copied));
    const size_t sliceLen = std::min<size_t>(clampedEnd - selStart, static_cast<size_t>(kMaxSelectionChars));
    if (sliceLen == 0)
        return false;
    outText = QString::fromWCharArray(buf.data() + selStart, static_cast<qsizetype>(sliceLen)).trimmed();
    return !outText.isEmpty();
}

bool allowClipboardFallbackByCursor(HCURSOR downCursor, HCURSOR upCursor, CONTROLTYPEID controlType) {
    const HCURSOR beamCursor = LoadCursorW(nullptr, IDC_IBEAM);
    if (downCursor == beamCursor || upCursor == beamCursor)
        return true;
    // 无法取得光标句柄时不误杀
    if (!downCursor && !upCursor)
        return true;
    const HCURSOR arrowCursor = LoadCursorW(nullptr, IDC_ARROW);
    const HCURSOR handCursor = LoadCursorW(nullptr, IDC_HAND);
    if (upCursor != arrowCursor && upCursor != handCursor)
        return false;
    // 箭头/手型光标仅在网页文档、文本、编辑区、链接或 Chromium DevTools Group 内允许回退
    return isTextLikelyControlType(controlType);
}

bool pollClipboardChanged(DWORD seqBefore, int maxWaitMs) {
    int waitedMs = 0;
    while (waitedMs < maxWaitMs) {
        if (GetClipboardSequenceNumber() != seqBefore)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(kFallbackPollStepMs));
        waitedMs += kFallbackPollStepMs;
    }
    return GetClipboardSequenceNumber() != seqBefore;
}

} // namespace

struct MouseSelection::WinBackend {
    struct CaptureJob {
        std::uint64_t generation = 0;
        POINT upPt{0, 0};
        HCURSOR downCursor = nullptr;
        HCURSOR upCursor = nullptr;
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
    HWND downRootHwnd = nullptr;
    RECT downWindowRect{};
    bool hasDownWindowRect = false;
    HCURSOR downCursor = nullptr;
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
            // Windows 侧由真实拖拽/双击手势显式触发，不再跨手势吞掉相同文本（避免气泡自动隐藏后重选同词无响应）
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

    void scheduleCapture(POINT upPt, HCURSOR downCur, HCURSOR upCur) {
        const std::uint64_t gen = generation.fetch_add(1, std::memory_order_acq_rel) + 1;
        {
            std::lock_guard<std::mutex> lock(jobMutex);
            pendingJob = CaptureJob{gen, upPt, downCur, upCur};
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
                // 不可按 LLMHF_INJECTED 过滤：RustDesk/RDP/Mouse Without Borders/虚拟触控板均以注入标志投递正常用户拖拽，且本程序自身不注入鼠标事件
                if (wParam == WM_LBUTTONDOWN) {
                    self->downValid = true;
                    self->downPt = info->pt;
                    self->downModHeld = hasBlockingModifierHeld();
                    self->downSuppressed = self->owner ? self->owner->shouldSuppress(info->pt.x, info->pt.y) : false;
                    self->downCursor = queryCurrentCursor();
                    HWND hitHwnd = WindowFromPoint(info->pt);
                    self->downRootHwnd = hitHwnd ? GetAncestor(hitHwnd, GA_ROOT) : GetForegroundWindow();
                    self->hasDownWindowRect = self->downRootHwnd && GetWindowRect(self->downRootHwnd, &self->downWindowRect);
                } else if (wParam == WM_LBUTTONUP && self->downValid) {
                    self->downValid = false;
                    const POINT upPt = info->pt;
                    const bool enabled = self->owner && self->owner->if_mouse_select.load(std::memory_order_relaxed);
                    const bool upSuppressed = self->owner ? self->owner->shouldSuppress(upPt.x, upPt.y) : false;

                    bool windowMoved = false;
                    if (self->hasDownWindowRect && self->downRootHwnd) {
                        RECT curRect{};
                        if (GetWindowRect(self->downRootHwnd, &curRect))
                            windowMoved = hasWindowMoved(curRect, self->downWindowRect);
                    }

                    if (!enabled || self->downSuppressed || upSuppressed || self->downModHeld || hasBlockingModifierHeld() || windowMoved) {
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
                            self->scheduleCapture(upPt, self->downCursor, queryCurrentCursor());
                        } else {
                            // 普通单击：绝不取词、不碰 Ctrl、不碰剪贴板，仅通知收起旧气泡
                            self->cancelPendingAndClear();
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
            // 沿用 CUIAutomation（非 CUIAutomation8），保持与主流 Win32/Chromium UIA Provider 最佳兼容性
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
            CONTROLTYPEID observedCt = UIA_WindowControlTypeId;
            RetrievalResult uiaRes = tryReadSelectionViaUia(uia, fg, job.upPt, selected, observedCt);
            if (uiaRes == RetrievalResult::TextFound && !selected.isEmpty()) {
                emitSelectionOnGui(selected);
                continue;
            }
            if (uiaRes == RetrievalResult::NonTextSelection)
                continue;

            // Edge/Chrome 首次被 UIA 查询时会异步唤醒无障碍树，短暂等待后无按键重读一次
            if (isChromiumForeground(fg)) {
                {
                    std::unique_lock<std::mutex> lock(jobMutex);
                    jobCv.wait_for(lock, std::chrono::milliseconds(kChromiumUiaWakeRetryMs), [this, &job]() {
                        return stopFlag.load(std::memory_order_relaxed)
                            || generation.load(std::memory_order_acquire) != job.generation;
                    });
                }
                if (stopFlag.load(std::memory_order_relaxed)
                    || generation.load(std::memory_order_acquire) != job.generation)
                    continue;
                uiaRes = tryReadSelectionViaUia(uia, fg, job.upPt, selected, observedCt);
                if (uiaRes == RetrievalResult::TextFound && !selected.isEmpty()) {
                    emitSelectionOnGui(selected);
                    continue;
                }
                if (uiaRes == RetrievalResult::NonTextSelection)
                    continue;
            }

            // 路径 2：MSAA IAccessible（覆盖传统 Win32 应用并识别非文本对象选区）+ Win32 Edit EM_GETSEL
            const HWND pointHwnd = WindowFromPoint(job.upPt);
            const HWND accTarget = pointHwnd ? pointHwnd : fg;
            const RetrievalResult accRes = tryReadSelectionViaAccessible(accTarget, selected);
            if (accRes == RetrievalResult::TextFound && !selected.isEmpty()) {
                emitSelectionOnGui(selected);
                continue;
            }
            if (accRes == RetrievalResult::NonTextSelection)
                continue;

            if (tryReadWin32EditSelection(fg, selected) && !selected.isEmpty()) {
                emitSelectionOnGui(selected);
                continue;
            }

            // 路径 3（受控回退）：仅当光标/控件启发式通过、无物理修饰键、且原剪贴板可完整多格式快照时执行
            if (!allowClipboardFallbackByCursor(job.downCursor, job.upCursor, observedCt))
                continue;
            if (stopFlag.load(std::memory_order_relaxed)
                || generation.load(std::memory_order_acquire) != job.generation
                || !owner || !owner->if_mouse_select.load(std::memory_order_relaxed)
                || hasAnyModifierForSyntheticCopy()
                || isModifierKeyDown(VK_LBUTTON))
                continue;

            const ClipboardSnapshot snapshot = ClipboardSnapshot::capture();
            if (!snapshot.valid)
                continue;

            // 仅在首次合成按键前采样一次基线序列号，避免慢应用延迟落盘时漏恢复原剪贴板（遵守 D-001）
            const DWORD seqBefore = GetClipboardSequenceNumber();
            bool changed = false;
            if (sendAtomicCopyShortcut(VK_INSERT, true)) {
                changed = pollClipboardChanged(seqBefore, kCtrlInsertWaitMs);
            }

            if (!changed && GetClipboardSequenceNumber() != seqBefore)
                changed = true;

            if (!changed && !isTerminalWindow(fg)
                && !stopFlag.load(std::memory_order_relaxed)
                && generation.load(std::memory_order_acquire) == job.generation
                && !hasAnyModifierForSyntheticCopy()
                && !isModifierKeyDown(VK_LBUTTON)) {
                if (sendAtomicCopyShortcut('C', false)) {
                    changed = pollClipboardChanged(seqBefore, kCtrlCWaitMs);
                }
            }

            if (!changed && GetClipboardSequenceNumber() != seqBefore)
                changed = true;

            if (!changed)
                continue;

            // 序列号跳变常先由目标应用的 EmptyClipboard() 触发，短暂等待 10ms 让其写完 CF_UNICODETEXT
            std::this_thread::sleep_for(std::chrono::milliseconds(kClipboardPostChangeSettleMs));

            // 一旦剪贴板已被目标应用改写，即使期间出现新点击或退出也必须立即恢复原剪贴板（遵守 D-001）
            QString copiedText;
            {
                ClipboardLock lock;
                if (lock.isLocked()) {
                    copiedText = readClipboardTextLocked();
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
