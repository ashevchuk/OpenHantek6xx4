// SPDX-License-Identifier: GPL-3.0-or-later
//
// The scope screen with the sliders around it, laid out as in
// OpenHantek6022's DsoWidget: channel zero positions on the left, the
// trigger level on the right, the trigger position on top and the markers
// below; under them the settings of the frame on screen and the zoomed
// view of the range between the markers.

#pragma once

#include "processing/cursors.h"
#include "processing/scopesettings.h"
#include "processing/traces.h"

#include <decode/decoder.h>

#include <QWidget>

class DecodeView;
class LevelSlider;
class OverviewBar;
class QGridLayout;
class QLabel;
class ScopeView;
class SettingsModel;

class ScopeWidget : public QWidget {
    Q_OBJECT

public:
    ScopeWidget(SettingsModel *model, QWidget *parent = nullptr);

    // timeScale: the markers' scale of the frame, for the zoomed timebase.
    void showTraces(const std::array<processing::Trace, h6xx4::CHANNELS> &traces,
                    const std::array<processing::Trace, processing::TRACE_COUNT> &spectra,
                    const processing::Trace &math, const processing::Trace &xy,
                    const processing::CursorScale &timeScale);
    // The record of the frame on screen, for the overview above the screen.
    void showRecord(const processing::RecordExtent &extent, double triggerX);
    // description: what the reference shows; empty with an empty trace.
    void setReference(const processing::Trace &trace, const QString &description);
    // Writes the main screen with the labels under it (also when they are
    // hidden) to path, as SVG for a .svg suffix and PNG otherwise; throws
    // std::runtime_error with a message for the user.
    void exportImage(const QString &path) const;
    // Protocol annotations of the frame on screen (see DecodeView); hidden
    // when shown is false.
    void showDecoded(bool shown, const std::vector<std::string> &rows,
                     const std::vector<decode::Annotation> &annotations, double x0, double dx, const std::string &error);
    // The settings the frame on screen was captured with, for the labels.
    void showLabels(const processing::ScopeSettings &settings, double sampleRate);

private:
    void updateFromModel();
    void updateColors();
    void updateCursors();
    void updateZoom(bool zoom);
    void updateZoomLabel();
    void updateLabels();

    SettingsModel *model_;
    ScopeView *view_;
    ScopeView *zoomView_;
    QLabel *zoomLabel_;
    QLabel *labels_;
    DecodeView *decodeView_;
    processing::ScopeSettings labelSettings_;
    double labelRate_ = 0; // 0 before the first frame: no labels
    QString reference_;
    QGridLayout *layout_;
    processing::CursorScale timeScale_;
    LevelSlider *zeroSlider_;
    LevelSlider *triggerLevelSlider_;
    LevelSlider *triggerPositionSlider_;
    LevelSlider *markerSlider_;
    OverviewBar *overview_;
};
