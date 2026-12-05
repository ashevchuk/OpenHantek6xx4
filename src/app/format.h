// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

// value with an SI prefix (n, µ, m, k, M, G) and unit, e.g. "200 mV", "1.25 MSa".
QString siFormat(double value, const QString &unit, int precision = 4);
