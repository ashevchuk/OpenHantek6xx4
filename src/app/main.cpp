// SPDX-License-Identifier: GPL-3.0-or-later

#include "acquisition.h"
#include "generator.h"
#include "mainwindow.h"
#include "scopeview.h"
#include "settingsmodel.h"
#include "theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QSettings>

int main(int argc, char *argv[])
{
    QApplication::setApplicationName("OpenHantek6xx4");
    QApplication::setOrganizationName("OpenHantek6xx4");
    ScopeView::setDefaultSurfaceFormat();
    QApplication app(argc, argv);
    applyTheme(app);
    QApplication::setApplicationVersion(OH6XX4_VERSION);
    QApplication::setWindowIcon(QIcon(":/openhantek6xx4.png"));
    QCommandLineParser options;
    options.setApplicationDescription("Oscilloscope application for the Hantek 6254BD");
    options.addHelpOption();
    options.addVersionOption();
    options.process(app);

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
