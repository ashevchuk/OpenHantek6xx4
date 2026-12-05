// SPDX-License-Identifier: GPL-3.0-or-later
//
// The one place that holds the scope settings and channel colours while the
// application runs. Controls change them through edit(); everything that
// shows or uses them follows changed().

#pragma once

#include "processing/scopesettings.h"

#include <QColor>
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

    QColor color(int channel) const { return colors_[channel]; }
    void setColor(int channel, const QColor &color);

    void load(QSettings &store);
    void save(QSettings &store) const;

signals:
    void changed();
    void colorsChanged();

private:
    processing::ScopeSettings scope_;
    std::array<QColor, h6xx4::CHANNELS> colors_;
};
