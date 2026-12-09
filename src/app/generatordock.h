// SPDX-License-Identifier: GPL-3.0-or-later
//
// Controls of the signal generator. Every control edits the
// GeneratorController, which sends the change at once, and the dock redraws
// itself from it on changed().

#pragma once

#include <QDockWidget>

class GeneratorController;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QSpinBox;
class QTimer;

class GeneratorDock : public QDockWidget {
    Q_OBJECT

public:
    GeneratorDock(GeneratorController *generator, QWidget *parent = nullptr);

signals:
    // One period for the arbitrary mode from the frame on screen (between the
    // markers) or from the reference trace; MainWindow has those.
    void arbitraryFromFrame(int channel);
    void arbitraryFromReference();

private:
    void updateFromController();
    void loadWaveformFile();
    void showSweepFrequency();

    GeneratorController *generator_;
    QFormLayout *form_;
    QCheckBox *output_;
    QLabel *status_;
    QComboBox *mode_;
    QDoubleSpinBox *frequency_;
    QComboBox *shape_;
    QDoubleSpinBox *amplitude_;
    QDoubleSpinBox *offset_;
    QDoubleSpinBox *phase_;
    QDoubleSpinBox *duty_;
    QWidget *trapezoid_;
    QDoubleSpinBox *rise_;
    QDoubleSpinBox *high_;
    QDoubleSpinBox *fall_;
    QCheckBox *exponentFalling_;
    QWidget *burstRow_;
    QCheckBox *burst_;
    QSpinBox *cycles_;
    QPushButton *trigger_;
    QComboBox *modulation_;
    QDoubleSpinBox *depth_;
    QDoubleSpinBox *deviation_;
    QDoubleSpinBox *modFrequency_;
    QComboBox *modSource_;
    QLabel *modulationWarning_;
    QWidget *sweepRow_;
    QCheckBox *sweep_;
    QCheckBox *sweepLog_;
    QDoubleSpinBox *sweepStart_;
    QDoubleSpinBox *sweepStop_;
    QSpinBox *sweepSteps_;
    QDoubleSpinBox *sweepStepMs_;
    QLabel *sweepAt_;
    QTimer *sweepDisplay_;
    QLabel *arbitrary_;
    QWidget *arbitrarySources_;
    QComboBox *arbitraryChannel_;
};
