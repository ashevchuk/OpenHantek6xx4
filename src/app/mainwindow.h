// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "processing/analysis.h"
#include "processing/autoset.h"

#include <QElapsedTimer>
#include <QMainWindow>

#include <memory>

class Acquisition;
struct Acquired;
class CursorDock;
class DecodedDock;
class DecodeWorker;
class MeasurementsDock;
class RecorderDock;
class QAction;
class QLabel;
class ScopeWidget;
class SettingsModel;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(Acquisition *acquisition, SettingsModel *model, QWidget *parent = nullptr);

private:
    void showAcquired();
    // Shows a frame; measurements are updated at most every
    // MEASUREMENT_INTERVAL_MS unless now.
    void showFrame(const std::shared_ptr<const Acquired> &a, bool measurementsNow);
    void showStoppedFrame();
    // A result of the decode worker, for the frame on screen.
    void showDecoded();
    void openFrame();
    // Frame number of count of an open recording, shown with the display
    // settings of now; the device settings follow the frame's.
    void showRecordedFrame(const QString &path, int number, int count);
    void reanalyseStoppedFrame();
    void setReferenceFromScreen(int channel);
    void setReferenceFromFile();
    void setReference(const processing::Trace &trace, const QString &description);
    void showRecord(const Acquired &a);
    void saveFrame();
    void exportFrameCsv();
    void exportImage();
    // The file to write, from a dialog; empty when cancelled.
    QString chooseSavePath(const QString &title, const QString &filter, const QString &suffix);
    void applyAutoset(const processing::ScopeSettings &result, processing::AutosetOutcome outcome);
    void setRunning(bool running);
    void single();
    void updateRunAction();

    Acquisition *acquisition_;
    SettingsModel *model_;
    ScopeWidget *scope_;
    MeasurementsDock *measurements_;
    CursorDock *cursors_;
    RecorderDock *recorder_;
    DecodedDock *decoded_;
    DecodeWorker *decodeWorker_;
    QElapsedTimer decodedTableTimer_;
    QElapsedTimer measurementTimer_;
    QAction *runAction_;
    QLabel *deviceLabel_;
    QLabel *stateLabel_;
    QLabel *rateLabel_;
    QElapsedTimer rateTimer_;
    int framesInSecond_ = 0;
    double framesPerSecond_ = 0;
    std::shared_ptr<const Acquired> shown_; // the frame on screen
    bool showingFile_ = false;              // a frame from a file, until acquisition runs again
    processing::Analyzer stoppedAnalyzer_; // for opened and stopped frames, in the GUI thread
    QString fileDirectory_;
};
