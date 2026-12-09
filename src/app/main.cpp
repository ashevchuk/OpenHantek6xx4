// SPDX-License-Identifier: GPL-3.0-or-later

#include "acquisition.h"
#include "generator.h"
#include "mainwindow.h"
#include "scopeview.h"
#include "settingsmodel.h"

#include <QApplication>
#include <QSettings>

int main(int argc, char *argv[])
{
    QApplication::setApplicationName("OpenHantek6xx4");
    QApplication::setOrganizationName("OpenHantek6xx4");
    ScopeView::setDefaultSurfaceFormat();
    QApplication app(argc, argv);

    QSettings store;
    SettingsModel model;
    model.load(store);
    Acquisition acquisition;
    GeneratorController generator(&acquisition);
    generator.load(store);
    MainWindow window(&acquisition, &model, &generator);
    window.show();
    acquisition.start();

    int result = app.exec();
    model.save(store);
    generator.save(store);
    return result;
}
