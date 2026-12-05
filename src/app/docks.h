// SPDX-License-Identifier: GPL-3.0-or-later
//
// Control docks for the scope settings. Every dock edits the SettingsModel
// and redraws itself from it on changed(), so all controls stay in step.

#pragma once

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
class SettingsModel;

// Adds all control docks to the window; new docks are registered here.
void addControlDocks(QMainWindow *window, SettingsModel *model);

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
