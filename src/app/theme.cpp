// SPDX-License-Identifier: GPL-3.0-or-later

#include "theme.h"

#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QProxyStyle>
#include <QStyleFactory>

namespace {

constexpr int ICON_SIZE = 32; // drawn large, scaled down by QIcon
constexpr qreal ICON_PEN = 3.0;

const QColor WINDOW(0x23, 0x26, 0x29);
const QColor BASE(0x1a, 0x1c, 0x1e);
const QColor ALTERNATE_BASE(0x2a, 0x2e, 0x32);
const QColor BUTTON(0x31, 0x36, 0x3b);
const QColor TEXT(0xe0, 0xe0, 0xe0);
const QColor DISABLED_TEXT(0x7f, 0x84, 0x88);
const QColor HIGHLIGHT(0x2e, 0x7d, 0x32);
const QColor LINK(0x6f, 0xb3, 0xe0);
const QColor BRIGHT_TEXT(0xff, 0x6b, 0x6b);

QPalette darkPalette()
{
    QPalette p;
    p.setColor(QPalette::Window, WINDOW);
    p.setColor(QPalette::WindowText, TEXT);
    p.setColor(QPalette::Base, BASE);
    p.setColor(QPalette::AlternateBase, ALTERNATE_BASE);
    p.setColor(QPalette::ToolTipBase, BUTTON);
    p.setColor(QPalette::ToolTipText, TEXT);
    p.setColor(QPalette::PlaceholderText, DISABLED_TEXT);
    p.setColor(QPalette::Text, TEXT);
    p.setColor(QPalette::Button, BUTTON);
    p.setColor(QPalette::ButtonText, TEXT);
    p.setColor(QPalette::BrightText, BRIGHT_TEXT);
    p.setColor(QPalette::Highlight, HIGHLIGHT);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, LINK);
    p.setColor(QPalette::Light, BUTTON.lighter(150));
    p.setColor(QPalette::Midlight, BUTTON.lighter(120));
    p.setColor(QPalette::Mid, BUTTON.darker(130));
    p.setColor(QPalette::Dark, BASE.darker(130));
    p.setColor(QPalette::Shadow, Qt::black);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, DISABLED_TEXT);
    p.setColor(QPalette::Disabled, QPalette::Base, WINDOW);
    p.setColor(QPalette::Disabled, QPalette::Button, WINDOW);
    p.setColor(QPalette::Disabled, QPalette::Highlight, BUTTON);
    return p;
}

enum class Glyph { Float, Close };

// Breeze-like dock title buttons: a diamond to float, a cross to close.
QIcon glyphIcon(Glyph glyph)
{
    QPixmap pixmap(ICON_SIZE, ICON_SIZE);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(TEXT, ICON_PEN, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const qreal lo = ICON_SIZE * 0.22, hi = ICON_SIZE * 0.78, mid = ICON_SIZE / 2.0;
    if (glyph == Glyph::Float)
        painter.drawPolygon(QPolygonF({QPointF(mid, lo), QPointF(hi, mid), QPointF(mid, hi), QPointF(lo, mid)}));
    else {
        painter.drawLine(QPointF(lo, lo), QPointF(hi, hi));
        painter.drawLine(QPointF(hi, lo), QPointF(lo, hi));
    }
    return QIcon(pixmap);
}

class ThemeStyle : public QProxyStyle {
public:
    ThemeStyle() : QProxyStyle(QStyleFactory::create("Fusion")) {}

    QIcon standardIcon(StandardPixmap icon, const QStyleOption *option, const QWidget *widget) const override
    {
        switch (icon) {
        case SP_TitleBarNormalButton:
            return glyphIcon(Glyph::Float);
        case SP_TitleBarCloseButton:
        case SP_DockWidgetCloseButton:
            return glyphIcon(Glyph::Close);
        default:
            return QProxyStyle::standardIcon(icon, option, widget);
        }
    }
};

} // namespace

void applyTheme(QApplication &app)
{
    app.setStyle(new ThemeStyle);
    app.setPalette(darkPalette());
}
