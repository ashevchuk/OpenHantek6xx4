// SPDX-License-Identifier: GPL-3.0-or-later
//
// The scope screen with the sliders around it, laid out as in
// OpenHantek6022's DsoWidget: channel zero positions on the left, the
// trigger level on the right, the trigger position on top and the markers
// below; under them the zoomed view of the range between the markers.

#pragma once

#include "processing/cursors.h"
#include "processing/traces.h"

#include <QWidget>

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
                    const std::array<processing::Trace, h6xx4::CHANNELS> &spectra,
                    const processing::CursorScale &timeScale);
    // The record of the frame on screen, for the overview above the screen.
    void showRecord(const processing::RecordExtent &extent, double triggerX);
    void setReference(const processing::Trace &trace);

private:
    void updateFromModel();
    void updateColors();
    void updateCursors();
    void updateZoom(bool zoom);
    void updateZoomLabel();

    SettingsModel *model_;
    ScopeView *view_;
    ScopeView *zoomView_;
    QLabel *zoomLabel_;
    QGridLayout *layout_;
    processing::CursorScale timeScale_;
    LevelSlider *zeroSlider_;
    LevelSlider *triggerLevelSlider_;
    LevelSlider *triggerPositionSlider_;
    LevelSlider *markerSlider_;
    OverviewBar *overview_;
};
