// SPDX-License-Identifier: GPL-3.0-or-later
//
// Scope settings in QSettings, keyed by name and versioned, so later
// versions can add keys without breaking stored settings. Missing or
// unknown values fall back to the defaults.

#pragma once

#include "processing/cursors.h"
#include "processing/scopesettings.h"

class QSettings;

processing::ScopeSettings loadScopeSettings(QSettings &store);
void saveScopeSettings(QSettings &store, const processing::ScopeSettings &s);

processing::Cursors loadCursors(QSettings &store);
void saveCursors(QSettings &store, const processing::Cursors &cursors);
