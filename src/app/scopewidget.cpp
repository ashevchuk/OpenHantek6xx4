// SPDX-License-Identifier: GPL-3.0-or-later

#include "scopewidget.h"

#include "scopeview.h"
#include "settingsmodel.h"
#include "widgets/levelslider.h"

#include <QGridLayout>
#include <QSignalBlocker>

namespace {

constexpr double HALF_HEIGHT = processing::DIVS_VOLTAGE / 2;
constexpr double CODE_STEP = 1.0 / h6xx4::CODES_PER_DIV; // one screen code, in divisions
constexpr double POSITION_STEP = 0.01;                   // 1 % of the record

} // namespace

ScopeWidget::ScopeWidget(SettingsModel *model, QWidget *parent) : QWidget(parent), model_(model)
{
    view_ = new ScopeView(this);

    zeroSlider_ = new LevelSlider(Qt::RightArrow);
    zeroSlider_->setToolTip(tr("Channel 0 V position, drag the channel name up or down"));
    triggerLevelSlider_ = new LevelSlider(Qt::LeftArrow);
    triggerLevelSlider_->setToolTip(tr("Trigger level, drag the arrow up or down"));
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        zeroSlider_->addSlider(tr("CH%1").arg(ch + 1), ch);
        zeroSlider_->setLimits(ch, -HALF_HEIGHT, HALF_HEIGHT);
        zeroSlider_->setStep(ch, CODE_STEP);
        triggerLevelSlider_->addSlider(ch);
        triggerLevelSlider_->setLimits(ch, -HALF_HEIGHT, HALF_HEIGHT);
        triggerLevelSlider_->setStep(ch, CODE_STEP);
    }
    triggerPositionSlider_ = new LevelSlider(Qt::DownArrow);
    triggerPositionSlider_->setToolTip(tr("Trigger position, drag the arrow left or right"));
    triggerPositionSlider_->addSlider();
    triggerPositionSlider_->setLimits(0, 0.0, 1.0);
    triggerPositionSlider_->setStep(0, POSITION_STEP);
    triggerPositionSlider_->setIndexVisible(0, true);

    // The sliders draw beyond their minimum and maximum; the margins keep the
    // slider ends aligned with the screen edges.
    auto *layout = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->setColumnMinimumWidth(1, triggerPositionSlider_->preMargin());
    layout->setColumnMinimumWidth(3, triggerPositionSlider_->postMargin());
    layout->addWidget(triggerPositionSlider_, 0, 1, 2, 3, Qt::AlignBottom);
    layout->setRowMinimumHeight(1, zeroSlider_->preMargin());
    layout->addWidget(zeroSlider_, 1, 0, 3, 2, Qt::AlignRight);
    layout->addWidget(triggerLevelSlider_, 1, 3, 3, 2, Qt::AlignLeft);
    layout->addWidget(view_, 2, 2);
    layout->setRowStretch(2, 1);
    layout->setColumnStretch(2, 1);
    layout->setRowMinimumHeight(3, zeroSlider_->postMargin());

    connect(zeroSlider_, &LevelSlider::valueChanged, this, [this](int ch, double value) {
        model_->edit([&](processing::ScopeSettings &s) { s.set_zero_divs(ch, value); });
    });
    connect(triggerLevelSlider_, &LevelSlider::valueChanged, this, [this](int, double value) {
        model_->edit([&](processing::ScopeSettings &s) { s.set_trigger_divs(value); });
    });
    connect(triggerPositionSlider_, &LevelSlider::valueChanged, this, [this](int, double value) {
        model_->edit([&](processing::ScopeSettings &s) { s.trigger_position = int(std::lround(value * 100)); });
    });
    connect(view_, &ScopeView::cursorMoved, model_, &SettingsModel::setCursor);
    connect(model_, &SettingsModel::cursorsChanged, this, &ScopeWidget::updateCursors);
    connect(model_, &SettingsModel::changed, this, &ScopeWidget::updateFromModel);
    connect(model_, &SettingsModel::colorsChanged, this, &ScopeWidget::updateColors);
    updateColors();
    updateFromModel();
    updateCursors();
}

void ScopeWidget::updateCursors()
{
    std::array<processing::Cursor, h6xx4::CHANNELS> cursors;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        cursors[ch] = model_->cursor(ch);
    view_->setCursors(cursors, model_->selectedCursor());
}

void ScopeWidget::showTraces(const std::array<processing::Trace, h6xx4::CHANNELS> &traces,
                             const std::array<processing::Trace, h6xx4::CHANNELS> &spectra)
{
    view_->showTraces(traces, spectra);
}

void ScopeWidget::updateColors()
{
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        QColor c = model_->color(ch);
        view_->setChannelColor(ch, c);
        zeroSlider_->setColor(unsigned(ch), c);
        triggerLevelSlider_->setColor(unsigned(ch), c);
    }
    triggerPositionSlider_->setColor(0, model_->color(model_->scope().trigger_source));
}

void ScopeWidget::updateFromModel()
{
    const auto &s = model_->scope();
    QSignalBlocker b1(zeroSlider_), b2(triggerLevelSlider_), b3(triggerPositionSlider_);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        bool enabled = s.channels[ch].enabled;
        zeroSlider_->setIndexVisible(unsigned(ch), enabled);
        view_->setChannelVisible(ch, enabled);
        zeroSlider_->setValue(ch, s.zero_divs(ch));
        triggerLevelSlider_->setIndexVisible(unsigned(ch), enabled && ch == s.trigger_source);
    }
    triggerLevelSlider_->setValue(s.trigger_source, s.trigger_divs());
    triggerPositionSlider_->setValue(0, s.trigger_position / 100.0);
    triggerPositionSlider_->setColor(0, model_->color(s.trigger_source));
}
