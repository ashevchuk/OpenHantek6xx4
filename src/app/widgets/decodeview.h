// SPDX-License-Identifier: GPL-3.0-or-later
//
// Lanes of protocol annotations under the screen, one per annotation row
// that has annotations, on the time scale of the screen above.

#pragma once

#include <decode/decoder.h>

#include <QWidget>

#include <string>
#include <vector>

class DecodeView : public QWidget {
    Q_OBJECT

public:
    explicit DecodeView(QWidget *parent = nullptr);

    // x0, dx: screen x in divisions of sample 0 and per sample; error is
    // shown instead of annotations when not empty.
    void setAnnotations(const std::vector<std::string> &rows, const std::vector<decode::Annotation> &annotations,
                        double x0, double dx, const std::string &error);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int laneHeight() const;
    int lanes() const;

    std::vector<std::string> rows_;
    std::vector<decode::Annotation> annotations_;
    std::vector<int> lanes_; // lane per row, -1 for rows without annotations so far
    int usedLanes_ = 0;
    double x0_ = 0;
    double dx_ = 0;
    QString error_;
};
