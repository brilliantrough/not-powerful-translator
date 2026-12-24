//
// Created by pzy123 on 1/8/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H
#define NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H
#include <atomic>
#include <thread>
#include <chrono>
#include <iostream>
#include <QObject>

class MouseSelection : public QObject {
Q_OBJECT
public:
    int a;
    int b;

    int num_of_selected_text;

    std::atomic<bool> if_mouse_select{true};

    std::atomic<bool> end_flag{false};

    std::string last_selected_text;

    std::string current_selected_text;

    std::string first_text_in_clipboard;

    std::thread* mouse_hook_thread = nullptr;

    QString text;

signals:
    void passSelectedText(QString text);


public:
    explicit MouseSelection(QObject *parent = nullptr);

    ~MouseSelection();

    void test();

    void CheckMouseClick();

    void SendCtrlIns();

    void SendCtrlC();

    std::string GetClipboardText();

    void mouseHookThreadFunc();

    bool checkIfClipboardChanged();

    void setIfMouseSelect(bool if_mouse_select);

    bool isAvailable() const;

};


#endif //NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H
