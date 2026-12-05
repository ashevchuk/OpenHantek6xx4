// SPDX-License-Identifier: GPL-3.0-or-later

#include "acquisition.h"
#include "mainwindow.h"
#include "scopeview.h"
#include "settingsstore.h"

#include <QApplication>
#include <QSettings>

int main(int argc, char *argv[])
{
    QApplication::setApplicationName("OpenHantek6xx4");
    QApplication::setOrganizationName("OpenHantek6xx4");
    ScopeView::setDefaultSurfaceFormat();
    QApplication app(argc, argv);

    QSettings store;
    Acquisition acquisition;
    MainWindow window(&acquisition, loadScopeSettings(store));
    window.show();
    acquisition.start();

    int result = app.exec();
    saveScopeSettings(store, window.settings());
    return result;
}
