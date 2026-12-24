//
// Created by pzy123 on 1/6/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_MAINWINDOW_H
#define NOT_POWERFUL_TRANSLATOR_MAINWINDOW_H

#include <QMainWindow>
#include <QClipboard>
#include <QPointer>
#include <memory>
#include <QTextCursor>
#include <QMessageBox>
#include <QLabel>
#include <QDesktopServices>
#include "TransEngine/GoogleEngine.h"
#include "TransEngine/OpenAIEngine.h"
#include "TransEngine/BaiduEngine.h"
#include "mouse_selection/MouseSelection.h"
#include "Settings.h"
#include "ScreenShot/ScreenShot.h"

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE
class OpenAIEngine;
class GoogleEngine;
class BasicEngine;
class BaiduEngine;
class MouseSelection;

class  MainWindow : public QMainWindow {
Q_OBJECT
public:
	std::shared_ptr<BasicEngine> engine;

	std::shared_ptr<GoogleEngine> google_engine;

    std::shared_ptr<OpenAIEngine> openai_engine;

    std::shared_ptr<BaiduEngine> baidu_engine;

    MouseSelection *mouse_listener;

	void en2zhTranslate();

	void zh2enTranslate();

    QClipboard *clipboard;

    QPointer<TranslationReply> en2zh_request;
    QPointer<TranslationReply> zh2en_request;

    QTextCursor *cursorZH;

    QTextCursor *cursorEN;

public:
	explicit MainWindow(QWidget *parent = nullptr);

	~MainWindow() override;

	bool eventFilter(QObject *obj, QEvent *event) override;

public slots:
    void display_status_result(const QString& output, const QString& status, bool flag);

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
	void on_exitBtn_clicked();

    void selectionCheckBox_changed();

    void onTopCheckBox_changed();

    void recv_from_mouse_listener(const QString& text);

    void on_copyZHBtn_clicked();

    void engineBox_changed(int index);

    void check_proxy();

    void set_proxy();

    void updateWindow();

    void minimalListMode();

    void enterOpenAIAPI();

    void enterBaiduAPI();

    void configureOcr();

    void screenshotTranslate();

    void about();

    void openManual();

private:
	Ui::MainWindow *ui;
    ScreenCapture *screenshot;
    bool closing = false;
    void startTranslation(const QString &text, bool en2zh);
    void cancelTranslations();

private:
    void initTest();

    void initVariable();

    void initSignalSlot();

    void initEvent();

    void initWindows();

    void initSettings();

    void setCursorFormat(QTextCursor* cursor);

};

#endif //NOT_POWERFUL_TRANSLATOR_MAINWINDOW_H
