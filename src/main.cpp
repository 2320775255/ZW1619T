#include <QApplication>
#include <QSettings>
#include <QStandardPaths>

#include "mainwindow.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    // 配置以 INI 文件形式保存在用户目录：
    //   Windows: %APPDATA%/ZW1619T/CurrentMonitor.ini
    // 包含串口参数、超限阈值以及历史事件记录。
    QCoreApplication::setOrganizationName(QStringLiteral("ZW1619T"));
    QCoreApplication::setApplicationName(QStringLiteral("CurrentMonitor"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));

    MainWindow window;
    window.show();
    return app.exec();
}
