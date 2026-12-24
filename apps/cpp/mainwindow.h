//
// Created by pzy123 on 1/6/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_MAINWINDOW_H
#define NOT_POWERFUL_TRANSLATOR_MAINWINDOW_H

#include <QClipboard>
#include <QFrame>
#include <QMainWindow>
#include <QPointer>
#include <QTextCursor>
#include <QTimer>
#include <functional>
#include <memory>

#include "DictPanel.h"
#include "GlobalHotkey.h"
#include "ScreenShot/ScreenShot.h"
#include "Settings.h"
#include "SettingsWindow.h"
#include "TransEngine/BaiduEngine.h"
#include "TransEngine/GoogleEngine.h"
#include "TransEngine/OpenAIEngine.h"
#include "UpdateManager.h"
#include "mouse_selection/MouseSelection.h"
#include "widget/customtextbrowser.h"

class QAction;
class QButtonGroup;
class QComboBox;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QPushButton;

class TranslatePairCard : public QFrame {
    Q_OBJECT
public:
    TranslatePairCard(
        const QString &sourceTitle,
        const QString &targetTitle,
        const QString &inputPlaceholder,
        const QString &outputPlaceholder,
        std::function<void()> onTranslate,
        std::function<void()> onCopy,
        std::function<void()> onExitMinimal,
        QWidget *parent = nullptr);

    static QString classifyStatusState(const QString &status);

    void setStatus(const QString &text);
    void setInputHidden(bool hidden);
    void setMinimalist(bool enabled);

    QWidget *sourcePane = nullptr;
    QFrame *paneDivider = nullptr;
    QWidget *targetPane = nullptr;
    QWidget *sourceFooter = nullptr;
    QWidget *targetFooter = nullptr;
    QPlainTextEdit *inputEdit = nullptr;
    CustomTextBrowser *outputView = nullptr;
    QLabel *charCountLabel = nullptr;
    QLabel *engineBadge = nullptr;
    QLabel *statusLabel = nullptr;
    QLabel *hotkeyHint = nullptr;
    QPushButton *clearBtn = nullptr;
    QPushButton *translateBtn = nullptr;
    QPushButton *copyBtn = nullptr;
    QPushButton *exitMinimalBtn = nullptr;

private:
    QTimer copyResetTimer_;
};

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    bool eventFilter(QObject *obj, QEvent *event) override;

    void en2zhTranslate();
    void zh2enTranslate();

public slots:
    void display_status_result(const QString &output, const QString &status, bool en2zh);

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void onModeSelected(int modeIndex);
    void selectionToggled(bool checked);
    void onTopToggled(bool checked);
    void hideInputToggled(bool checked);
    void minimalistToggled(bool checked);
    void engineBoxChanged(int index);
    void recvFromMouseListener(const QString &text);
    void summonDictPanel();
    void openSettingsWindow();
    void onSettingsApplied();
    void showMoreMenu();
    void checkProxy();
    void setProxy();
    void enterOpenAIAPI();
    void enterBaiduAPI();
    void setFontZH();
    void setFontEN();
    void screenshotTranslate();
    void checkUpdatesManual();
    void about();
    void openManual();

private:
    void buildModernUi();
    QPushButton *makeIconButton(const QString &iconPath, const QString &tooltip, bool checkable = false);
    void initVariables();
    void initMenu();
    void initSignalSlot();
    void initWindows();
    void updateWindow();
    void refreshEngineBadges();
    void ensureEn2ZhVisible();
    void applyEditorFont();
    void applyGlobalHotkey();
    void startTranslation(const QString &text, bool en2zh);
    void cancelTranslations();
    void setCursorFormat(QTextCursor *cursor);

    std::shared_ptr<BasicEngine> engine_;
    std::shared_ptr<GoogleEngine> googleEngine_;
    std::shared_ptr<OpenAIEngine> openaiEngine_;
    std::shared_ptr<BaiduEngine> baiduEngine_;

    MouseSelection *mouseListener_ = nullptr;
    ScreenCapture *screenshot_ = nullptr;
    DictPanel *dictPanel_ = nullptr;
    GlobalHotkey *dictHotkey_ = nullptr;
    UpdateManager *updateManager_ = nullptr;
    QPointer<SettingsWindow> settingsWindow_;

    QClipboard *clipboard_ = nullptr;
    QPointer<TranslationReply> en2zhRequest_;
    QPointer<TranslationReply> zh2enRequest_;
    QTextCursor *cursorZH_ = nullptr;
    QTextCursor *cursorEN_ = nullptr;

    // 顶栏与双栏卡片控件
    QFrame *appHeader_ = nullptr;
    QButtonGroup *modeGroup_ = nullptr;
    QPushButton *modeButtons_[3] = {nullptr, nullptr, nullptr};
    QComboBox *engineBox_ = nullptr;
    QPushButton *selectionBtn_ = nullptr;
    QPushButton *dictBtn_ = nullptr;
    QPushButton *onTopBtn_ = nullptr;
    QPushButton *screenshotBtn_ = nullptr;
    QPushButton *settingsBtn_ = nullptr;
    QPushButton *moreBtn_ = nullptr;
    QMenu *moreMenu_ = nullptr;

    TranslatePairCard *cardEn2Zh_ = nullptr;
    TranslatePairCard *cardZh2En_ = nullptr;

    QAction *actionOpenDict_ = nullptr;
    QAction *actionHideInput_ = nullptr;
    QAction *actionMinimalist_ = nullptr;
    QAction *actionAutoCopyEn_ = nullptr;
    QAction *actionStream_ = nullptr;
    QAction *actionFontZH_ = nullptr;
    QAction *actionFontEN_ = nullptr;
    QAction *actionSetProxy_ = nullptr;
    QAction *actionCheckProxy_ = nullptr;
    QAction *actionOpenAIAPI_ = nullptr;
    QAction *actionBaiduAPI_ = nullptr;
    QAction *actionCheckUpdate_ = nullptr;
    QAction *actionManual_ = nullptr;
    QAction *actionAbout_ = nullptr;

    int currentMode_ = 0;
    bool closing_ = false;
    bool initializing_ = true;
};

#endif // NOT_POWERFUL_TRANSLATOR_MAINWINDOW_H
