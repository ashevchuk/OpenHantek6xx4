// SPDX-License-Identifier: GPL-3.0-or-later

#include "settingsmodel.h"

#include "settingsstore.h"

#include <QSettings>

namespace {

// Yellow, light blue, red, green, as in OpenHantek6022.
const int DEFAULT_HUES[h6xx4::CHANNELS] = {60, 210, 0, 120};

} // namespace

SettingsModel::SettingsModel(QObject *parent) : QObject(parent)
{
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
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

void SettingsModel::setCursor(int channel, const processing::Cursor &cursor)
{
    cursors_[channel] = cursor;
    emit cursorsChanged();
}

void SettingsModel::selectCursor(int channel)
{
    if (channel == selectedCursor_)
        return;
    selectedCursor_ = channel;
    emit cursorsChanged();
}

void SettingsModel::load(QSettings &store)
{
    scope_ = loadScopeSettings(store);
    cursors_ = loadCursors(store);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        QColor c(store.value(QStringLiteral("view/color%1").arg(ch + 1)).toString());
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
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        store.setValue(QStringLiteral("view/color%1").arg(ch + 1), colors_[ch].name(QColor::HexRgb));
}
