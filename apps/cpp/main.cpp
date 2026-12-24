#include <QApplication>
#include <QPushButton>
#include <QResource>
#include <QNetworkProxyFactory>
#include "mainwindow.h"

class MainWindow;

int main(int argc, char *argv[]) {
//    system("chcp 65001");
    QApplication a(argc, argv);
    QNetworkProxyFactory::setUseSystemConfiguration(true);
	MainWindow w;
	w.show();
	return QApplication::exec();
}
