#ifndef NOT_POWERFUL_TRANSLATOR_UITHEME_H
#define NOT_POWERFUL_TRANSLATOR_UITHEME_H

#include <QFont>
#include <QString>
#include <QStringList>

class QApplication;
class QWidget;

namespace UiTheme {

void configureHighDpi();
QStringList loadBundledFonts();
QString resolveUiFontFamily();
QString buildCssFontStack(const QString &primary = {});
QFont makeUiFont(double pointSize = 10.5, QFont::Weight weight = QFont::Normal);
QString buildAppStylesheet();
QString applyAppTheme(QApplication &app);

void applyWindowsTitlebarStyle(
    QWidget *widget,
    const QString &captionHex = QStringLiteral("#ffffff"),
    const QString &borderHex = QStringLiteral("#e4e4e7"));
void applyWindowsRoundedCorners(QWidget *widget);

} // namespace UiTheme

#endif // NOT_POWERFUL_TRANSLATOR_UITHEME_H
