#ifndef NOT_POWERFUL_TRANSLATOR_LINUXPOINTERSTATE_H
#define NOT_POWERFUL_TRANSLATOR_LINUXPOINTERSTATE_H

namespace LinuxPointerState {

enum class ButtonState {
    Unknown,
    Released,
    Pressed,
};

// 预先扫描并缓存支持 BTN_LEFT 的指针设备 fd（可在后台线程调用，避免阻塞 UI 线程）
void warmUp();

// 基于缓存 fd 的微秒级只读查询（~0.003ms）；无 /dev/input 权限时返回 Unknown
ButtonState queryLeftButton();
ButtonState queryAnyMouseButton();

} // namespace LinuxPointerState

#endif // NOT_POWERFUL_TRANSLATOR_LINUXPOINTERSTATE_H
