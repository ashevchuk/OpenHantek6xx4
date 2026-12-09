// SPDX-License-Identifier: GPL-3.0-or-later
//
// The application's own dark look: the Fusion style with a fixed palette and
// dock title buttons drawn in the text colour, the same on every desktop
// (the AppImage has no desktop style to borrow).

#pragma once

class QApplication;

void applyTheme(QApplication &app);
