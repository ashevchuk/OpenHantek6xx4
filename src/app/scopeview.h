// SPDX-License-Identifier: GPL-2.0-or-later
//
// OpenGL scope screen. Derived from OpenHantek6022 (openhantek/src/glscope.cpp,
// glscopegraph.cpp): shader setup, grid and trace drawing, for four channels
// and the math channel and traces given in screen divisions; cursor drawing
// and dragging.

#pragma once

#include "processing/cursors.h"
#include "processing/mathchannel.h"
#include "processing/scopesettings.h"
#include "processing/traces.h"

#include <QColor>
#include <QMatrix4x4>
#include <QOpenGLBuffer>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <QVector2D>

#include <array>
#include <memory>

class QPainter;

class ScopeView : public QOpenGLWidget {
    Q_OBJECT

public:
    // The zoomed view shows the range between the markers over its width.
    explicit ScopeView(bool zoomed = false, QWidget *parent = nullptr);
    ~ScopeView() override;

    // Sets the default surface format; call before the application window
    // is created.
    static void setDefaultSurfaceFormat();

    // Voltage traces, spectrum traces (empty when a spectrum is not shown),
    // the math trace (empty when off) and the X-Y trace (empty in Y-T).
    void showTraces(const std::array<processing::Trace, h6xx4::CHANNELS> &traces,
                    const std::array<processing::Trace, processing::TRACE_COUNT> &spectra,
                    const processing::Trace &math, const processing::Trace &xy);
    // In X-Y only the X-Y trace is drawn, in the colour of colorChannel,
    // without cursors.
    void setFormat(processing::DisplayFormat format, int colorChannel);
    // channel: 0..3, or processing::MATH_TRACE for the math channel (also
    // in setChannelVisible()).
    void setChannelColor(int channel, const QColor &color);
    // Hides a channel's trace until it is enabled again, without waiting for
    // the next frame.
    void setChannelVisible(int channel, bool visible);
    // A reference trace drawn behind the channels; empty hides it.
    void setReference(const processing::Trace &trace);
    // Paints what the screen shows (traces, cursors, grid) into screen with
    // QPainter, for image files.
    void paintTo(QPainter &painter, const QRectF &screen) const;
    // The selected cursor follows the mouse.
    void setCursors(const processing::Cursors &cursors, int selected);

signals:
    void cursorMoved(int index, const processing::Cursor &cursor);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int width, int height) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void generateGrid();
    void drawGrid();
    void drawCursors();
    // Line pairs in divisions of each visible cursor.
    struct CursorLines {
        QColor color;
        std::vector<QVector2D> va;
    };
    std::vector<CursorLines> cursorLines() const;
    QMatrix4x4 zoomMatrix() const;
    bool cursorVisible(int index) const;
    QColor cursorColor(int index) const;
    bool mouseMovesSelected() const;
    // Widget position to screen divisions.
    QPointF toDivs(QPointF position) const;
    // Moves a marker of the selected cursor, in the directions its shape measures.
    void moveMarker(int marker, QPointF divs);

    struct ChannelBuffer {
        QOpenGLBuffer buffer{QOpenGLBuffer::VertexBuffer};
        QOpenGLVertexArrayObject vao;
        int allocated = 0;
        int points = 0;
    };
    void upload(ChannelBuffer &c, const processing::Trace &t);

    bool initialized_ = false;
    QString errorMessage_;
    std::unique_ptr<QOpenGLShaderProgram> program_;
    QMatrix4x4 matrix_;
    int colorLocation_ = -1;
    int vertexLocation_ = -1;
    int matrixLocation_ = -1;

    static constexpr int GRID_ITEMS = 3; // dots, axes and crosses, border
    QOpenGLBuffer grid_;
    QOpenGLVertexArrayObject gridVao_[GRID_ITEMS];
    int gridCounts_[GRID_ITEMS] = {};

    std::array<processing::Trace, processing::TRACE_COUNT> pendingTraces_; // the math trace last
    std::array<processing::Trace, processing::TRACE_COUNT> pendingSpectra_;
    processing::Trace pendingXY_;
    bool tracesPending_ = false;
    std::array<ChannelBuffer, processing::TRACE_COUNT> channels_;
    std::array<ChannelBuffer, processing::TRACE_COUNT> spectra_;
    ChannelBuffer xy_;
    processing::DisplayFormat format_ = processing::DisplayFormat::YT;
    int xyColorChannel_ = 0;
    ChannelBuffer reference_;
    processing::Trace pendingReference_;
    bool referencePending_ = false;
    std::array<QColor, processing::TRACE_COUNT> colors_;
    std::array<bool, processing::TRACE_COUNT> visible_{true, true, true, true, false};

    static constexpr int NO_MARKER = -1;
    static constexpr double MIN_ZOOM_WIDTH = 1e-3; // divisions; coinciding markers do not divide by zero
    const bool zoomed_;
    processing::Cursors cursors_ = processing::defaultCursors();
    int selectedCursor_ = processing::MARKERS;
    int selectedMarker_ = NO_MARKER;
    QPointF pressDivs_; // where the left button went down
    QOpenGLBuffer cursorBuffer_{QOpenGLBuffer::VertexBuffer};
    QOpenGLVertexArrayObject cursorVao_;
};
