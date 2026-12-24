//
// Created by pzy123 on 4/14/2024.
//

#ifndef NOT_POWERFUL_TRANSLATOR_CUSTOMTEXTBROWSER_H
#define NOT_POWERFUL_TRANSLATOR_CUSTOMTEXTBROWSER_H

#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>

class CustomTextBrowser : public QTextBrowser {
    Q_OBJECT
public:
    explicit CustomTextBrowser(QWidget *parent = nullptr, bool showFloatingCopy = true);

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void adjustCopyButtonPosition();

private slots:
    void copyText();

private:
    bool showFloatingCopy_ = true;
    QPushButton *copyButton = nullptr;
};

#endif // NOT_POWERFUL_TRANSLATOR_CUSTOMTEXTBROWSER_H
