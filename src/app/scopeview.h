// SPDX-License-Identifier: GPL-2.0-or-later
//
// OpenGL scope screen. Derived from OpenHantek6022 (openhantek/src/glscope.cpp,
// glscopegraph.cpp): shader setup, grid and trace drawing, for four channels
// and traces given in screen divisions.

#pragma once

#include "processing/traces.h"

#include <QColor>
#include <QMatrix4x4>
#include <QOpenGLBuffer>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>

#include <array>
#include <memory>

class ScopeView : public QOpenGLWidget {
    Q_OBJECT

public:
    explicit ScopeView(QWidget *parent = nullptr);
    ~ScopeView() override;

    // Sets the default surface format; call before the application window
    // is created.
    static void setDefaultSurfaceFormat();

    // Voltage traces and spectrum traces (empty when a spectrum is not shown).
    void showTraces(const std::array<processing::Trace, h6xx4::CHANNELS> &traces,
                    const std::array<processing::Trace, h6xx4::CHANNELS> &spectra);
    void setChannelColor(int channel, const QColor &color);
    // Hides a channel's trace until it is enabled again, without waiting for
    // the next frame.
    void setChannelVisible(int channel, bool visible);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int width, int height) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void generateGrid();
    void drawGrid();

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

    std::array<ChannelBuffer, h6xx4::CHANNELS> channels_;
    std::array<ChannelBuffer, h6xx4::CHANNELS> spectra_;
    std::array<QColor, h6xx4::CHANNELS> colors_;
    std::array<bool, h6xx4::CHANNELS> visible_{true, true, true, true};
};
