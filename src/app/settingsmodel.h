// SPDX-License-Identifier: GPL-3.0-or-later
//
// The one place that holds the scope settings and channel colours while the
// application runs. Controls change them through edit(); everything that
// shows or uses them follows changed().

#pragma once

#include "processing/cursors.h"
#include "processing/scopesettings.h"

#include <QColor>
#include <QStringList>
#include <QObject>

#include <array>
#include <functional>

class QSettings;

class SettingsModel : public QObject {
    Q_OBJECT

public:
    explicit SettingsModel(QObject *parent = nullptr);

    const processing::ScopeSettings &scope() const { return scope_; }
    // Applies change, keeps the settings consistent (record length within
    // what the enabled channels allow) and emits changed().
    void edit(const std::function<void(processing::ScopeSettings &)> &change);

    // channel: 0..3, or processing::MATH_TRACE for the math channel.
    QColor color(int channel) const { return colors_[channel]; }
    void setColor(int channel, const QColor &color);

    // Cursors and zoom are view state: they do not change the acquisition.
    // Cursor indices are those of processing/cursors.h.
    const processing::Cursors &cursors() const { return cursors_; }
    const processing::Cursor &cursor(int index) const { return cursors_[index]; }
    void setCursor(int index, const processing::Cursor &cursor);
    // The cursor the mouse moves.
    int selectedCursor() const { return selectedCursor_; }
    void selectCursor(int index);
    // Whether the magnified view of the range between the markers is shown.
    bool zoom() const { return zoom_; }
    void setZoom(bool zoom);
    // Whether the settings of the frame are written under the screen.
    bool labels() const { return labels_; }
    void setLabels(bool labels);
    // Keys of the measurement columns shown; empty for the default set.
    QStringList shownMeasurements() const { return shownMeasurements_; }
    void setShownMeasurements(const QStringList &keys) { shownMeasurements_ = keys; }

    void load(QSettings &store);
    void save(QSettings &store) const;

signals:
    void changed();
    void colorsChanged();
    void cursorsChanged();
    void zoomChanged(bool zoom);
    void labelsChanged(bool labels);

private:
    processing::ScopeSettings scope_;
    std::array<QColor, h6xx4::CHANNELS + 1> colors_;
    processing::Cursors cursors_ = processing::defaultCursors();
    int selectedCursor_ = processing::MARKERS;
    bool zoom_ = false;
    bool labels_ = true;
    QStringList shownMeasurements_;
};
