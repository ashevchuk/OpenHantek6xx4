// SPDX-License-Identifier: GPL-3.0-or-later

#include "overviewbar.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>

namespace {

constexpr double HALF_SCREEN = processing::DIVS_TIME / 2;
constexpr double WHEEL_CLICK = 120;   // angleDelta() of one wheel click
constexpr double DIVS_PER_CLICK = 1;  // view movement per wheel click
const QColor RECORD(0x40, 0x40, 0x40);

} // namespace

OverviewBar::OverviewBar(QWidget *parent) : QWidget(parent)
{
    setToolTip(tr("The whole record; drag the frame or turn the wheel to move the view, double-click to centre it"));
}

QSize OverviewBar::sizeHint() const
{
    return {200, fontMetrics().height()};
}

void OverviewBar::setRecord(const processing::RecordExtent &extent, double triggerX)
{
    extent_ = extent;
    triggerX_ = triggerX;
    update();
}

void OverviewBar::setOffset(double offset)
{
    offset_ = offset;
    update();
}

void OverviewBar::setColor(const QColor &color)
{
    color_ = color;
    update();
}

double OverviewBar::left() const
{
    return std::min(extent_.first, -HALF_SCREEN);
}

double OverviewBar::right() const
{
    return std::max(extent_.last, HALF_SCREEN);
}

double OverviewBar::toX(double divs) const
{
    return (divs - left()) / (right() - left()) * (width() - 1);
}

double OverviewBar::toDivs(double x) const
{
    return left() + x / std::max(width() - 1, 1) * (right() - left());
}

void OverviewBar::request(double offset)
{
    auto [lo, hi] = processing::offsetLimits(extent_);
    emit offsetRequested(std::clamp(offset, lo, hi));
}

void OverviewBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const int h = height();
    p.fillRect(QRectF(QPointF(toX(extent_.first), h / 4.0), QPointF(toX(extent_.last), 3 * h / 4.0)), RECORD);
    p.setPen(color_);
    p.drawLine(QPointF(toX(triggerX_), 0), QPointF(toX(triggerX_), h));
    p.setPen(Qt::white);
    p.drawRect(QRectF(QPointF(toX(-HALF_SCREEN + offset_), 0), QPointF(toX(HALF_SCREEN + offset_), h - 1)));
}

void OverviewBar::mousePressEvent(QMouseEvent *event)
{
    double divs = toDivs(event->position().x());
    if (divs < -HALF_SCREEN + offset_ || divs > HALF_SCREEN + offset_) {
        request(divs); // the view centred on the click
        grab_ = HALF_SCREEN;
    } else {
        grab_ = divs - (-HALF_SCREEN + offset_);
    }
}

void OverviewBar::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton)
        request(toDivs(event->position().x()) - grab_ + HALF_SCREEN);
}

void OverviewBar::mouseDoubleClickEvent(QMouseEvent *)
{
    request(0);
}

void OverviewBar::wheelEvent(QWheelEvent *event)
{
    request(offset_ - event->angleDelta().y() / WHEEL_CLICK * DIVS_PER_CLICK);
    event->accept();
}
