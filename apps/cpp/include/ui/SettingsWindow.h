#ifndef NOT_POWERFUL_TRANSLATOR_SETTINGSWINDOW_H
#define NOT_POWERFUL_TRANSLATOR_SETTINGSWINDOW_H

#include <QMainWindow>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;

class SettingsWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit SettingsWindow(QWidget *parent = nullptr);
    ~SettingsWindow() override = default;

signals:
    void settingsApplied();
    void checkUpdateRequested();

protected:
    void showEvent(QShowEvent *event) override;

private slots:
    void applySettings();

private:
    void buildUi();

    QListWidget *navList_ = nullptr;
    QStackedWidget *pages_ = nullptr;

    // 服务与引擎
    QComboBox *engineCombo_ = nullptr;
    QLineEdit *proxyEdit_ = nullptr;
    QLineEdit *openaiBaseEdit_ = nullptr;
    QLineEdit *openaiKeyEdit_ = nullptr;
    QLineEdit *openaiModelEdit_ = nullptr;
    QComboBox *openaiPresetCombo_ = nullptr;
    QPlainTextEdit *openaiCustomPromptEdit_ = nullptr;
    QLineEdit *baiduIdEdit_ = nullptr;
    QLineEdit *baiduKeyEdit_ = nullptr;

    // 快捷键与更新
    QLineEdit *dictHotkeyEdit_ = nullptr;
    QLineEdit *translateHotkeyEdit_ = nullptr;
    QCheckBox *autoUpdateCheck_ = nullptr;

    // 运行与外观
    QCheckBox *selectTextCheck_ = nullptr;
    QCheckBox *selectionBubbleCheck_ = nullptr;
    QCheckBox *autoCopyEnCheck_ = nullptr;
    QCheckBox *streamCheck_ = nullptr;
    QCheckBox *markdownRenderCheck_ = nullptr;
    QCheckBox *alwaysOnTopCheck_ = nullptr;
    QCheckBox *hideInputCheck_ = nullptr;
    QCheckBox *minimalModeCheck_ = nullptr;
    QSpinBox *fontSizeSpin_ = nullptr;
    QSpinBox *widthSpin_ = nullptr;
    QSpinBox *heightSpin_ = nullptr;

    // OCR（预留）
    QComboBox *ocrLocalCombo_ = nullptr;
    QComboBox *ocrEnhancementCombo_ = nullptr;
};

#endif // NOT_POWERFUL_TRANSLATOR_SETTINGSWINDOW_H
