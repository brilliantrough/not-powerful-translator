#include <QApplication>
#include <QNetworkProxyFactory>

#include "UiTheme.h"
#include "Version.h"
#include "mainwindow.h"

int main(int argc, char *argv[]) {
    UiTheme::configureHighDpi();
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Not Powerful Translator"));
    app.setApplicationVersion(QStringLiteral(NPT_VERSION_STR));
    UiTheme::applyAppTheme(app);
    QNetworkProxyFactory::setUseSystemConfiguration(true);

    MainWindow window;
    window.show();
    return app.exec();
}
