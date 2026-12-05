// SPDX-License-Identifier: GPL-3.0-or-later

#include "format.h"

#include <cmath>

QString siFormat(double value, const QString &unit, int precision)
{
    static const struct {
        double scale;
        const char *prefix;
    } prefixes[] = {{1e9, "G"}, {1e6, "M"}, {1e3, "k"}, {1, ""}, {1e-3, "m"}, {1e-6, "µ"}, {1e-9, "n"}};
    double magnitude = std::fabs(value);
    if (magnitude == 0)
        return QStringLiteral("0 %1").arg(unit);
    for (const auto &p : prefixes)
        if (magnitude >= p.scale * (1 - 1e-9) || p.scale == 1e-9) // the last prefix takes the rest
            return QStringLiteral("%1 %2%3").arg(value / p.scale, 0, 'g', precision).arg(QString::fromUtf8(p.prefix)).arg(unit);
    return {};
}
