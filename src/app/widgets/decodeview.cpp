// SPDX-License-Identifier: GPL-3.0-or-later

#include "decodeview.h"

#include "processing/traces.h"

#include <QFontMetrics>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {

constexpr int LANE_PADDING = 4;
constexpr int TEXT_PADDING = 3;
// Lane colours, as PulseView colours annotation rows.
const QColor LANE_COLORS[] = {QColor(0x4e, 0x9a, 0x06), QColor(0x34, 0x65, 0xa4), QColor(0xc4, 0xa0, 0x00),
                              QColor(0x75, 0x50, 0x7b), QColor(0xce, 0x5c, 0x00), QColor(0x06, 0x98, 0x9a)};
const QColor ERROR_COLOR(0xef, 0x29, 0x29);
const QColor ROW_NAME_COLOR(0xa0, 0xa0, 0xa0);

} // namespace

DecodeView::DecodeView(QWidget *parent) : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void DecodeView::setAnnotations(const std::vector<std::string> &rows, const std::vector<decode::Annotation> &annotations,
                                double x0, double dx, const std::string &error)
{
    const int before = lanes();
    // A row keeps its lane while the protocol stays, so that the screen above
    // does not jump between frames with and without annotations.
    if (rows != rows_) {
        rows_ = rows;
        lanes_.assign(rows_.size(), -1);
        usedLanes_ = 0;
    }
    annotations_ = annotations;
    x0_ = x0;
    dx_ = dx;
    error_ = QString::fromStdString(error);
    for (const auto &a : annotations_)
        if (a.row >= 0 && a.row < int(lanes_.size()) && lanes_[size_t(a.row)] < 0)
            lanes_[size_t(a.row)] = usedLanes_++;
    if (lanes() != before)
        updateGeometry();
    update();
}

int DecodeView::laneHeight() const
{
    return fontMetrics().height() + LANE_PADDING;
}

int DecodeView::lanes() const
{
    return std::max(usedLanes_, error_.isEmpty() ? 0 : 1);
}

QSize DecodeView::sizeHint() const
{
    return {0, lanes() * laneHeight()};
}

QSize DecodeView::minimumSizeHint() const
{
    return sizeHint();
}

void DecodeView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const int h = laneHeight();
    if (!error_.isEmpty()) {
        p.setPen(ERROR_COLOR);
        p.drawText(rect().adjusted(TEXT_PADDING, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, tr("Decode: %1").arg(error_));
        return;
    }
    const double w = width();
    auto px = [&](double sample) { return ((x0_ + sample * dx_) / processing::DIVS_TIME + 0.5) * w; };
    const QFontMetrics fm = fontMetrics();
    for (const auto &a : annotations_) {
        if (a.row < 0 || a.row >= int(lanes_.size()) || lanes_[size_t(a.row)] < 0)
            continue;
        double left = px(double(a.start)), right = px(double(a.end));
        if (right < 0 || left > w)
            continue;
        const QColor color = LANE_COLORS[size_t(a.row) % std::size(LANE_COLORS)];
        const QRectF box(left, lanes_[size_t(a.row)] * h + 1, std::max(1.0, right - left), h - 2);
        p.setPen(color);
        p.setBrush(color.darker(250));
        p.drawRect(box);
        const QRectF inside = box.adjusted(TEXT_PADDING, 0, -TEXT_PADDING, 0) & QRectF(0, 0, w, height());
        for (const auto &text : {a.text, a.shortText}) {
            QString t = QString::fromStdString(text);
            if (fm.horizontalAdvance(t) <= inside.width()) {
                p.setPen(Qt::white);
                p.drawText(inside, Qt::AlignCenter, t);
                break;
            }
        }
    }
    // Row names at the left edge, over the annotations.
    for (size_t r = 0; r < rows_.size(); r++) {
        if (lanes_[r] < 0)
            continue;
        QString name = QString::fromStdString(rows_[r]);
        QRect box(0, lanes_[r] * h + 1, fm.horizontalAdvance(name) + 2 * TEXT_PADDING, h - 2);
        p.fillRect(box, QColor(0, 0, 0, 170));
        p.setPen(ROW_NAME_COLOR);
        p.drawText(box, Qt::AlignCenter, name);
    }
}
