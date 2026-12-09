// SPDX-License-Identifier: GPL-3.0-or-later
//
// Control docks for the scope settings. Every dock edits the SettingsModel
// and redraws itself from it on changed(), so all controls stay in step.

#pragma once

#include "processing/analysis.h"
#include "processing/cursors.h"
#include "processing/mathchannel.h"

#include <h6xx4/protocol.h>

#include <QDockWidget>

#include <array>

class ColorBox;
class CursorDock;
class DecodedDock;
class GeneratorController;
class GeneratorDock;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QHBoxLayout;
class QLabel;
class QMainWindow;
class QRadioButton;
class QSpinBox;
class QTableWidget;
class MeasurementsDock;
class RecorderDock;
class SettingsModel;

// The docks that are fed with every acquired frame.
struct ResultDocks {
    MeasurementsDock *measurements;
    CursorDock *cursors;
    RecorderDock *recorder;
    DecodedDock *decoded;
    GeneratorDock *generator;
};

// Adds all docks to the window; new docks are registered here.
ResultDocks addDocks(QMainWindow *window, SettingsModel *model, GeneratorController *generator);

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
        QCheckBox *invert;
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
    QComboBox *average_;
    QLabel *interpolationLabel_;
    QComboBox *interpolation_;
    QComboBox *format_;
    QLabel *xyLabel_;
    QComboBox *xyX_;
    QComboBox *xyY_;
};

class TriggerDock : public QDockWidget {
    Q_OBJECT

public:
    TriggerDock(SettingsModel *model, QWidget *parent = nullptr);

private:
    void updateFromModel();

    SettingsModel *model_;
    QFormLayout *layout_;
    QComboBox *sweep_;
    QComboBox *source_;
    QComboBox *type_;
    QComboBox *slope_;
    QComboBox *polarity_;
    QComboBox *condition_;
    QDoubleSpinBox *width_;
    QComboBox *widthUnit_;
    QHBoxLayout *pulseRow_;
    QHBoxLayout *widthRow_;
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
    std::array<QCheckBox *, processing::TRACE_COUNT> shown_;
    QComboBox *window_;
    QComboBox *dbPerDiv_;
    QComboBox *hzPerDiv_;
};

class MathDock : public QDockWidget {
    Q_OBJECT

public:
    MathDock(SettingsModel *model, QWidget *parent = nullptr);

private:
    void updateFromModel();

    SettingsModel *model_;
    QCheckBox *enabled_;
    ColorBox *color_;
    QComboBox *sourceA_;
    QComboBox *operation_;
    QComboBox *sourceB_;
    QComboBox *scale_;
};

class MeasurementsDock : public QDockWidget {
    Q_OBJECT

public:
    MeasurementsDock(SettingsModel *model, QWidget *parent = nullptr);

    // math: of the math channel, shown when valid, in the unit of operation.
    void showMeasurements(const std::array<processing::Measurements, h6xx4::CHANNELS> &m,
                          const processing::Measurements &math, processing::MathOperation operation);

private:
    void updateColumns();
    SettingsModel *model_;
    QTableWidget *table_;
};

class CursorDock : public QDockWidget {
    Q_OBJECT

public:
    CursorDock(SettingsModel *model, QWidget *parent = nullptr);

    // Scales of the frame on screen; the readouts follow them.
    void showScales(const processing::CursorScales &scales);

private:
    void updateFromModel();
    void updateColors();
    void updateReadouts();
    // Whether the cursor's trace is on screen.
    bool cursorAvailable(int index) const;

    enum Readout { Dx, Inverse, Dy, X1, X2, Y1, Y2, Readouts };
    struct Row {
        QRadioButton *selected;
        QComboBox *shape; // none for the markers
        std::array<QLabel *, Readouts> readouts;
    };
    SettingsModel *model_;
    std::array<Row, processing::CURSOR_COUNT> rows_;
    processing::CursorScales scales_;
};
