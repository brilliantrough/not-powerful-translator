#include <QApplication>
#include <QNetworkProxyFactory>
#include <QStringList>
#include <QTimer>

#include "app/AppInstance.h"
#include "ui/UiTheme.h"
#include "app/Version.h"
#include "ui/MainWindow.h"

namespace {

struct StartupAction {
    QString cmd;
    QString text;
    bool hasExplicitAction = false;
};

StartupAction parseStartupAction(const QStringList &args) {
    StartupAction action;
    for (int i = 1; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == QStringLiteral("--translate-selection")) {
            action.cmd = QStringLiteral("translate");
            action.text = AppInstance::readSystemSelection(true);
            action.hasExplicitAction = true;
            return action;
        }
        if (arg == QStringLiteral("--dict-selection")) {
            action.cmd = QStringLiteral("dict");
            action.text = AppInstance::readSystemSelection(false);
            action.hasExplicitAction = true;
            return action;
        }
        if (arg == QStringLiteral("--dict")) {
            action.cmd = QStringLiteral("dict");
            if (i + 1 < args.size() && !args.at(i + 1).startsWith(QStringLiteral("--")))
                action.text = args.at(i + 1).trimmed();
            action.hasExplicitAction = true;
            return action;
        }
        if (arg == QStringLiteral("--show")) {
            action.cmd = QStringLiteral("show");
            action.hasExplicitAction = true;
            return action;
        }
    }
    return action;
}

} // namespace

int main(int argc, char *argv[]) {
    UiTheme::configureHighDpi();
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Not Powerful Translator"));
    app.setApplicationVersion(QStringLiteral(NPT_VERSION_STR));

    const StartupAction startup = parseStartupAction(app.arguments());
    const QString ipcCmd = startup.hasExplicitAction ? startup.cmd : QStringLiteral("show");
    if (AppInstance::trySendCommand(ipcCmd, startup.text))
        return 0;

    UiTheme::applyAppTheme(app);
    QNetworkProxyFactory::setUseSystemConfiguration(true);

    AppInstance instance;
    instance.startListening();

    MainWindow window;
    QObject::connect(&instance, &AppInstance::commandReceived, &window, &MainWindow::handleExternalCommand);
    window.show();

    if (startup.hasExplicitAction && startup.cmd != QStringLiteral("show")) {
        QTimer::singleShot(120, &window, [&window, startup]() {
            window.handleExternalCommand(startup.cmd, startup.text);
        });
    }

    return app.exec();
}
