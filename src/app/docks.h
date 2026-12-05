// SPDX-License-Identifier: GPL-3.0-or-later
//
// Control docks for the scope settings. Every dock edits the SettingsModel
// and redraws itself from it on changed(), so all controls stay in step.

#pragma once

#include "processing/analysis.h"

#include <h6xx4/protocol.h>

#include <QDockWidget>

#include <array>

class ColorBox;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QMainWindow;
class QSpinBox;
class QTableWidget;
class MeasurementsDock;
class SettingsModel;

// Adds all docks to the window; new docks are registered here. Returns the
// measurements dock, which is fed with every result.
MeasurementsDock *addDocks(QMainWindow *window, SettingsModel *model);

class ChannelDock : public QDockWidget {
    Q_OBJECT

public:
    ChannelDock(SettingsModel *model, QWidget *parent = nullptr);

private:
    void updateFromModel();
    void updateColors();

    struct Row {
        QCheckBox *enabled;
        ColorBox *color;
        QComboBox *vdiv;
        QComboBox *coupling;
        QComboBox *probe;
        QCheckBox *bandwidthLimit;
    };
    SettingsModel *model_;
    std::array<Row, h6xx4::CHANNELS> rows_;
};

class HorizontalDock : public QDockWidget {
    Q_OBJECT

public:
    HorizontalDock(SettingsModel *model, QWidget *parent = nullptr);

private:
    void updateFromModel();

    SettingsModel *model_;
    QComboBox *timebase_;
    QCheckBox *fixedRate_;
    QDoubleSpinBox *sampleRate_;
    QLabel *effectiveRate_;
    QComboBox *recordLength_;
    QCheckBox *peakDetect_;
};

class TriggerDock : public QDockWidget {
    Q_OBJECT

public:
    TriggerDock(SettingsModel *model, QWidget *parent = nullptr);

private:
    void updateFromModel();

    SettingsModel *model_;
    QComboBox *sweep_;
    QComboBox *source_;
    QComboBox *slope_;
    QDoubleSpinBox *level_;
    QSpinBox *position_;
};

class SpectrumDock : public QDockWidget {
    Q_OBJECT

public:
    SpectrumDock(SettingsModel *model, QWidget *parent = nullptr);

private:
    void updateFromModel();

    SettingsModel *model_;
    std::array<QCheckBox *, h6xx4::CHANNELS> shown_;
    QComboBox *window_;
    QComboBox *dbPerDiv_;
    QComboBox *hzPerDiv_;
};

class MeasurementsDock : public QDockWidget {
    Q_OBJECT

public:
    MeasurementsDock(SettingsModel *model, QWidget *parent = nullptr);

    void showMeasurements(const std::array<processing::Measurements, h6xx4::CHANNELS> &m);

private:
    SettingsModel *model_;
    QTableWidget *table_;
};
