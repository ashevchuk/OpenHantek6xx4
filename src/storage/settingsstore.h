// SPDX-License-Identifier: GPL-3.0-or-later
//
// Scope settings in QSettings or a map, keyed by name and versioned, so later
// versions can add keys without breaking stored settings. Missing or
// unknown values fall back to the defaults.

#pragma once

#include "processing/cursors.h"
#include "processing/scopesettings.h"

#include <QVariantMap>

class QSettings;

processing::ScopeSettings loadScopeSettings(QSettings &store);
void saveScopeSettings(QSettings &store, const processing::ScopeSettings &s);
// The same keys ("group/key") in a map, for frame files.
processing::ScopeSettings scopeSettingsFromMap(const QVariantMap &map);
QVariantMap scopeSettingsToMap(const processing::ScopeSettings &s);

processing::Cursors loadCursors(QSettings &store);
void saveCursors(QSettings &store, const processing::Cursors &cursors);
