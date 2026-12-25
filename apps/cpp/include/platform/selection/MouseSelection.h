//
// Created by pzy123 on 1/8/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H
#define NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H

#include <QObject>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

class QTimer;

class MouseSelection : public QObject {
    Q_OBJECT
public:
    using SuppressCallback = std::function<bool(int, int)>;

    std::atomic<bool> if_mouse_select{true};
    std::string last_selected_text;
    std::string current_selected_text;

signals:
    void passSelectedText(QString text);
    void selectionCleared();

public:
    explicit MouseSelection(QObject *parent = nullptr);
    ~MouseSelection() override;

    void setIfMouseSelect(bool enabled);
    void setSuppressCheck(SuppressCallback callback);
    bool isAvailable() const;

private:
    bool shouldSuppress(int x, int y) const;
    mutable std::mutex suppressMutex_;
    SuppressCallback suppressCheck_;
#ifdef Q_OS_WIN
    struct WinBackend;
    std::unique_ptr<WinBackend> winBackend_;
#else
    QTimer *debounceTimer_ = nullptr;
    QString pendingSelection_;
    struct LinuxBackend;
    std::unique_ptr<LinuxBackend> linuxBackend_;
#endif
};

#endif // NOT_POWERFUL_TRANSLATOR_MOUSESELECTION_H
