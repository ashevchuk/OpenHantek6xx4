// SPDX-License-Identifier: GPL-3.0-or-later
//
// The scope screen with the sliders around it, laid out as in
// OpenHantek6022's DsoWidget: channel zero positions on the left, the
// trigger level on the right and the trigger position on top.

#pragma once

#include "processing/traces.h"

#include <QWidget>

class LevelSlider;
class ScopeView;
class SettingsModel;

class ScopeWidget : public QWidget {
    Q_OBJECT

public:
    ScopeWidget(SettingsModel *model, QWidget *parent = nullptr);

    void showTraces(const std::array<processing::Trace, h6xx4::CHANNELS> &traces,
                    const std::array<processing::Trace, h6xx4::CHANNELS> &spectra);

private:
    void updateFromModel();
    void updateColors();
    void updateCursors();

    SettingsModel *model_;
    ScopeView *view_;
    LevelSlider *zeroSlider_;
    LevelSlider *triggerLevelSlider_;
    LevelSlider *triggerPositionSlider_;
};
