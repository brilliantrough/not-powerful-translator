//
// Created by pzy123 on 1/8/2024.
//

#include "mouse_selection/MouseSelection.h"
#include <Windows.h>
#include <iostream>

MouseSelection::MouseSelection(QObject *parent) : QObject(parent) {
    num_of_selected_text = 0;
    if_mouse_select = true;
    last_selected_text.clear();
    first_text_in_clipboard = GetClipboardText();
    end_flag = false;
    mouse_hook_thread = new std::thread(&MouseSelection::mouseHookThreadFunc, this);
}

MouseSelection::~MouseSelection() {
    end_flag = true;
    if (mouse_hook_thread) {
        if (mouse_hook_thread->joinable())
            mouse_hook_thread->join();
        delete mouse_hook_thread;
        mouse_hook_thread = nullptr;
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

void MouseSelection::test() {}

void MouseSelection::CheckMouseClick() {}

void MouseSelection::SendCtrlIns() {
    if (!if_mouse_select)
        return;
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CONTROL;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_INSERT;
    SendInput(ARRAYSIZE(inputs), inputs, sizeof(INPUT));
    Sleep(100);
    inputs[0].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(ARRAYSIZE(inputs), inputs, sizeof(INPUT));
}

void MouseSelection::SendCtrlC() {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CONTROL;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = 'C';
    SendInput(ARRAYSIZE(inputs), inputs, sizeof(INPUT));
    Sleep(100);
    inputs[0].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(ARRAYSIZE(inputs), inputs, sizeof(INPUT));
}

std::string MouseSelection::GetClipboardText() {
    if (!OpenClipboard(nullptr))
        return "";
    std::string utf8Text;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData != nullptr) {
        const auto *textPtr = static_cast<const wchar_t *>(GlobalLock(hData));
        if (textPtr != nullptr) {
            utf8Text = QString::fromWCharArray(textPtr).toStdString();
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return utf8Text;
}

void MouseSelection::mouseHookThreadFunc() {
    bool lFlagMouseDown = false;
    bool suppressedPress = false;
    while (!end_flag) {
        if ((GetKeyState(VK_LBUTTON) & 0x8000) != 0) {
            if (!lFlagMouseDown) {
                lFlagMouseDown = true;
                POINT pt{};
                GetCursorPos(&pt);
                suppressedPress = shouldSuppress(pt.x, pt.y);
            }
        } else if (lFlagMouseDown) {
            lFlagMouseDown = false;
            POINT pt{};
            GetCursorPos(&pt);
            if (!if_mouse_select || suppressedPress || shouldSuppress(pt.x, pt.y)) {
                suppressedPress = false;
                Sleep(100);
                continue;
            }
            SendCtrlIns();
            Sleep(100);
            if (!if_mouse_select)
                continue;
            current_selected_text = GetClipboardText();
            if (checkIfClipboardChanged()) {
                emit passSelectedText(QString::fromStdString(current_selected_text));
            } else {
                SendCtrlC();
                Sleep(100);
                if (!if_mouse_select)
                    continue;
                current_selected_text = GetClipboardText();
                if (checkIfClipboardChanged()) {
                    emit passSelectedText(QString::fromStdString(current_selected_text));
                }
            }
        }
        Sleep(250);
    }
}

bool MouseSelection::checkIfClipboardChanged() {
    if (num_of_selected_text == 0 && current_selected_text == first_text_in_clipboard)
        return false;
    if (current_selected_text.empty())
        return false;
    if (current_selected_text != last_selected_text) {
        last_selected_text = current_selected_text;
        num_of_selected_text++;
        return true;
    }
    return false;
}

void MouseSelection::setIfMouseSelect(bool enabled) {
    if_mouse_select = enabled;
}

bool MouseSelection::isAvailable() const {
    return true;
}
