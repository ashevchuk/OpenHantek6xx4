// SPDX-License-Identifier: GPL-3.0-or-later

#include "settingsmodel.h"

#include "settingsstore.h"

#include <QSettings>

#include <algorithm>

namespace {

// Yellow, light blue, red, green, as in OpenHantek6022; orange for math.
const int DEFAULT_HUES[h6xx4::CHANNELS + 1] = {60, 210, 0, 120, 30};

QString colorKey(int channel)
{
    return channel == processing::MATH_TRACE ? QStringLiteral("view/colorMath")
                                             : QStringLiteral("view/color%1").arg(channel + 1);
}

} // namespace

SettingsModel::SettingsModel(QObject *parent) : QObject(parent)
{
    for (int ch = 0; ch <= processing::MATH_TRACE; ch++)
        colors_[ch] = QColor::fromHsv(DEFAULT_HUES[ch], 0xff, 0xff);
}

void SettingsModel::edit(const std::function<void(processing::ScopeSettings &)> &change)
{
    change(scope_);
    uint32_t limit = h6xx4::max_depth(scope_.mask());
    if (limit && scope_.record_length > limit)
        scope_.record_length = limit;
    emit changed();
}

void SettingsModel::setColor(int channel, const QColor &color)
{
    if (!color.isValid() || color == colors_[channel])
        return;
    colors_[channel] = color;
    emit colorsChanged();
}

void SettingsModel::setCursor(int index, const processing::Cursor &cursor)
{
    cursors_[index] = cursor;
    emit cursorsChanged();
    emit zoomChanged(zoom_);
}

void SettingsModel::selectCursor(int index)
{
    if (index == selectedCursor_)
        return;
    selectedCursor_ = index;
    emit cursorsChanged();
}

void SettingsModel::setZoom(bool zoom)
{
    if (zoom == zoom_)
        return;
    zoom_ = zoom;
    emit zoomChanged(zoom_);
}

void SettingsModel::setLabels(bool labels)
{
    if (labels == labels_)
        return;
    labels_ = labels;
    emit labelsChanged(labels_);
}

void SettingsModel::load(QSettings &store)
{
    scope_ = loadScopeSettings(store);
    cursors_ = loadCursors(store);
    selectedCursor_ = std::clamp(store.value("view/selectedCursor", selectedCursor_).toInt(), 0,
                                 processing::CURSOR_COUNT - 1);
    zoom_ = store.value("view/zoom", zoom_).toBool();
    labels_ = store.value("view/labels", labels_).toBool();
    shownMeasurements_ = store.value("view/measurements").toStringList();
    for (int ch = 0; ch <= processing::MATH_TRACE; ch++) {
        QColor c(store.value(colorKey(ch)).toString());
        if (c.isValid())
            colors_[ch] = c;
    }
    emit changed();
    emit colorsChanged();
    emit cursorsChanged();
}

void SettingsModel::save(QSettings &store) const
{
    saveScopeSettings(store, scope_);
    saveCursors(store, cursors_);
    store.setValue("view/selectedCursor", selectedCursor_);
    store.setValue("view/zoom", zoom_);
    store.setValue("view/labels", labels_);
    if (!shownMeasurements_.isEmpty())
        store.setValue("view/measurements", shownMeasurements_);
    for (int ch = 0; ch <= processing::MATH_TRACE; ch++)
        store.setValue(colorKey(ch), colors_[ch].name(QColor::HexRgb));
}
