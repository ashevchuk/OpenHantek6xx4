// SPDX-License-Identifier: GPL-3.0-or-later
//
// The whole record above the screen: the part on screen as a frame and the
// trigger as a mark. Dragging the frame, clicking beside it or the mouse
// wheel move the view within the record; a double click puts it back.

#pragma once

#include "processing/traces.h"

#include <QWidget>

class OverviewBar : public QWidget {
    Q_OBJECT

public:
    explicit OverviewBar(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    // The record of the frame on screen, unmoved, and where its trigger is.
    void setRecord(const processing::RecordExtent &extent, double triggerX);
    void setOffset(double offset);
    void setColor(const QColor &color);

signals:
    void offsetRequested(double offset);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    double left() const;
    double right() const;
    double toX(double divs) const;
    double toDivs(double x) const;
    void request(double offset);

    processing::RecordExtent extent_{-processing::DIVS_TIME / 2, processing::DIVS_TIME / 2};
    double triggerX_ = 0;
    double offset_ = 0;
    QColor color_{Qt::white};
    double grab_ = 0; // divisions between the press and the view's left edge
};
