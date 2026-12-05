// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QMainWindow>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("OpenHantek6xx4");

    QMainWindow window;
    window.setWindowTitle("OpenHantek6xx4");
    window.resize(1024, 640);
    window.show();

    return app.exec();
}
