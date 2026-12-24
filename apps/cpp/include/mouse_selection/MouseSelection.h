//
// Created by pzy123 on 1/8/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H
#define NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H

#include <QObject>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

class MouseSelection : public QObject {
    Q_OBJECT
public:
    using SuppressCallback = std::function<bool(int, int)>;

    int a = 5;
    int b = 10;
    int num_of_selected_text = 0;
    std::atomic<bool> if_mouse_select{true};
    std::atomic<bool> end_flag{false};
    std::string last_selected_text;
    std::string current_selected_text;
    std::string first_text_in_clipboard;
    std::thread *mouse_hook_thread = nullptr;
    QString text;

signals:
    void passSelectedText(QString text);

public:
    explicit MouseSelection(QObject *parent = nullptr);
    ~MouseSelection() override;

    void setIfMouseSelect(bool enabled);
    void setSuppressCheck(SuppressCallback callback);
    bool isAvailable() const;

    void test();
    void CheckMouseClick();
    void SendCtrlIns();
    void SendCtrlC();
    std::string GetClipboardText();
    void mouseHookThreadFunc();
    bool checkIfClipboardChanged();

private:
    bool shouldSuppress(int x, int y) const;
    mutable std::mutex suppressMutex_;
    SuppressCallback suppressCheck_;
};

#endif // NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H
