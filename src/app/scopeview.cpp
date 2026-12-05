// SPDX-License-Identifier: GPL-2.0-or-later

#include "scopeview.h"

#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QPaintEvent>
#include <QSurfaceFormat>
#include <QVector2D>

#include <vector>

namespace {

constexpr float DIVS_TIME = float(processing::DIVS_TIME);
constexpr float DIVS_VOLTAGE = float(processing::DIVS_VOLTAGE);
constexpr int DIVS_SUB = 5; // sub-divisions per division

const QColor BACKGROUND(0x00, 0x00, 0x00);
const QColor AXES(0x7f, 0x7f, 0x7f);
const QColor BORDER(0xff, 0xff, 0xff);
const QColor GRID(0xc0, 0xc0, 0xc0);
constexpr int SPECTRUM_DARKER = 150; // spectra in a darker shade of the channel colour

const char *VERTEX_SHADER = R"(
    #version 120
    attribute highp vec2 vertex;
    uniform mat4 matrix;
    void main()
    {
        gl_Position = matrix * vec4(vertex, 0.0, 1.0);
        gl_PointSize = 1.0;
    }
)";

const char *FRAGMENT_SHADER = R"(
    #version 120
    uniform highp vec4 color;
    void main() { gl_FragColor = color; }
)";

} // namespace

ScopeView::ScopeView(QWidget *parent) : QOpenGLWidget(parent) {}

ScopeView::~ScopeView()
{
    makeCurrent();
    for (auto *set : {&channels_, &spectra_})
        for (auto &c : *set) {
            c.vao.destroy();
            c.buffer.destroy();
        }
    for (auto &v : gridVao_)
        v.destroy();
    grid_.destroy();
    doneCurrent();
}

void ScopeView::setDefaultSurfaceFormat()
{
    QSurfaceFormat format;
    format.setSamples(4);
    format.setRenderableType(QSurfaceFormat::OpenGL);
    QSurfaceFormat::setDefaultFormat(format);
}

void ScopeView::setChannelColor(int channel, const QColor &color)
{
    colors_[channel] = color;
    update();
}

void ScopeView::setChannelVisible(int channel, bool visible)
{
    if (visible_[channel] == visible)
        return;
    visible_[channel] = visible;
    update();
}

void ScopeView::paintEvent(QPaintEvent *event)
{
    if (initialized_ || errorMessage_.isEmpty()) {
        QOpenGLWidget::paintEvent(event);
        return;
    }
    QPainter painter(this);
    QFont font = painter.font();
    font.setPointSize(14);
    painter.setFont(font);
    painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, errorMessage_);
}

void ScopeView::initializeGL()
{
    if (!QOpenGLShaderProgram::hasOpenGLShaderPrograms(context())) {
        errorMessage_ = tr("The system does not support the OpenGL Shading Language (GLSL).");
        return;
    }
    auto program = std::make_unique<QOpenGLShaderProgram>(context());
    if (!program->addShaderFromSourceCode(QOpenGLShader::Vertex, VERTEX_SHADER)
        || !program->addShaderFromSourceCode(QOpenGLShader::Fragment, FRAGMENT_SHADER) || !program->link()
        || !program->bind()) {
        errorMessage_ = tr("Failed to build the OpenGL shader program.\n") + program->log();
        return;
    }
    vertexLocation_ = program->attributeLocation("vertex");
    matrixLocation_ = program->uniformLocation("matrix");
    colorLocation_ = program->uniformLocation("color");
    if (vertexLocation_ < 0 || matrixLocation_ < 0 || colorLocation_ < 0) {
        errorMessage_ = tr("Failed to locate the shader variables.");
        return;
    }

    auto *gl = context()->functions();
    gl->glEnable(GL_BLEND);
    gl->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl->glClearColor(BACKGROUND.redF(), BACKGROUND.greenF(), BACKGROUND.blueF(), 1.0f);

    for (auto *set : {&channels_, &spectra_})
        for (auto &c : *set) {
            c.buffer.create();
            c.buffer.setUsagePattern(QOpenGLBuffer::DynamicDraw);
            c.vao.create();
        }
    program_ = std::move(program);
    generateGrid();
    initialized_ = true;
}

void ScopeView::resizeGL(int width, int height)
{
    if (!initialized_)
        return;
    context()->functions()->glViewport(0, 0, width, height);
    // Axes in divisions, corrected so that the border lands on whole pixels.
    float wx = float(width) / float(std::max(width - 1, 1));
    float wy = float(height) / float(std::max(height - 1, 1));
    matrix_.setToIdentity();
    matrix_.ortho(-DIVS_TIME / 2 * wx, DIVS_TIME / 2 * wx, -DIVS_VOLTAGE / 2 * wy, DIVS_VOLTAGE / 2 * wy, -1, 1);
    program_->bind();
    program_->setUniformValue(matrixLocation_, matrix_);
    program_->release();
}

void ScopeView::upload(ChannelBuffer &c, const processing::Trace &t)
{
    int bytes = int(t.size() * sizeof(float));
    c.vao.bind();
    c.buffer.bind();
    if (bytes > c.allocated) {
        c.buffer.allocate(bytes);
        c.allocated = bytes;
    }
    if (bytes)
        c.buffer.write(0, t.data(), bytes);
    program_->enableAttributeArray(vertexLocation_);
    program_->setAttributeBuffer(vertexLocation_, GL_FLOAT, 0, 2, 0);
    c.vao.release();
    c.buffer.release();
    c.points = int(t.size() / 2);
}

void ScopeView::showTraces(const std::array<processing::Trace, h6xx4::CHANNELS> &traces,
                           const std::array<processing::Trace, h6xx4::CHANNELS> &spectra)
{
    if (!initialized_)
        return;
    makeCurrent();
    program_->bind();
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        upload(channels_[ch], traces[ch]);
        upload(spectra_[ch], spectra[ch]);
    }
    program_->release();
    doneCurrent();
    update();
}

void ScopeView::paintGL()
{
    if (!initialized_)
        return;
    auto *gl = context()->functions();
    gl->glClear(GL_COLOR_BUFFER_BIT);
    gl->glLineWidth(1);
    program_->bind();
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        if (!visible_[ch])
            continue;
        for (auto [c, color] : {std::pair{&spectra_[ch], colors_[ch].darker(SPECTRUM_DARKER)},
                                std::pair{&channels_[ch], colors_[ch]}}) {
            if (!c->points)
                continue;
            program_->setUniformValue(colorLocation_, color);
            QOpenGLVertexArrayObject::Binder bind(&c->vao);
            gl->glDrawArrays(GL_LINE_STRIP, 0, c->points);
        }
    }
    drawGrid();
    program_->release();
}

// The static grid: dotted division lines, axes with sub-division ticks and
// crosses at the division points, and the border.
void ScopeView::generateGrid()
{
    std::vector<QVector2D> va;
    int item = 0;
    int start[GRID_ITEMS] = {};

    // Dotted vertical and horizontal division lines.
    start[item] = 0;
    for (int vDiv = 1; vDiv < DIVS_TIME / 2; ++vDiv)
        for (int dot = 1; dot < DIVS_VOLTAGE / 2 * DIVS_SUB; ++dot) {
            float p = float(dot) / DIVS_SUB;
            va.insert(va.end(), {{-float(vDiv), -p}, {-float(vDiv), p}, {float(vDiv), -p}, {float(vDiv), p}});
        }
    for (int hDiv = 1; hDiv < DIVS_VOLTAGE / 2; ++hDiv)
        for (int dot = 1; dot < DIVS_TIME / 2 * DIVS_SUB; ++dot) {
            if (dot % DIVS_SUB == 0)
                continue; // already drawn by the vertical lines
            float p = float(dot) / DIVS_SUB;
            va.insert(va.end(), {{-p, -float(hDiv)}, {p, -float(hDiv)}, {-p, float(hDiv)}, {p, float(hDiv)}});
        }
    gridCounts_[item] = int(va.size()) - start[item];

    // Axes, their sub-division ticks and small crosses at division points.
    start[++item] = int(va.size());
    va.insert(va.end(), {{-DIVS_TIME / 2, 0}, {DIVS_TIME / 2, 0}, {0, -DIVS_VOLTAGE / 2}, {0, DIVS_VOLTAGE / 2}});
    for (int line = 1; line < DIVS_TIME / 2 * DIVS_SUB; ++line) {
        float p = float(line) / DIVS_SUB;
        va.insert(va.end(), {{p, -0.05f}, {p, 0.05f}, {-p, -0.05f}, {-p, 0.05f}});
    }
    for (int line = 1; line < DIVS_VOLTAGE / 2 * DIVS_SUB; ++line) {
        float p = float(line) / DIVS_SUB;
        va.insert(va.end(), {{-0.05f, p}, {0.05f, p}, {-0.05f, -p}, {0.05f, -p}});
    }
    const float d = 0.05f;
    for (int vDiv = 1; vDiv < DIVS_TIME / 2; ++vDiv)
        for (int hDiv = 1; hDiv < DIVS_VOLTAGE / 2; ++hDiv)
            for (float sx : {-1.0f, 1.0f})
                for (float sy : {-1.0f, 1.0f}) {
                    float x = sx * float(vDiv), y = sy * float(hDiv);
                    va.insert(va.end(), {{x - d, y}, {x + d, y}, {x, y - d}, {x, y + d}});
                }
    gridCounts_[item] = int(va.size()) - start[item];

    // Border.
    start[++item] = int(va.size());
    va.insert(va.end(), {{-DIVS_TIME / 2, -DIVS_VOLTAGE / 2},
                         {DIVS_TIME / 2, -DIVS_VOLTAGE / 2},
                         {DIVS_TIME / 2, DIVS_VOLTAGE / 2},
                         {-DIVS_TIME / 2, DIVS_VOLTAGE / 2}});
    gridCounts_[item] = int(va.size()) - start[item];

    grid_.create();
    grid_.bind();
    grid_.setUsagePattern(QOpenGLBuffer::StaticDraw);
    grid_.allocate(va.data(), int(va.size() * sizeof(QVector2D)));
    for (int i = 0; i < GRID_ITEMS; i++) {
        gridVao_[i].create();
        QOpenGLVertexArrayObject::Binder bind(&gridVao_[i]);
        grid_.bind();
        program_->enableAttributeArray(vertexLocation_);
        program_->setAttributeBuffer(vertexLocation_, GL_FLOAT, int(start[i] * sizeof(QVector2D)), 2, 0);
    }
    grid_.release();
}

void ScopeView::drawGrid()
{
    auto *gl = context()->functions();
    const GLenum modes[GRID_ITEMS] = {GL_POINTS, GL_LINES, GL_LINE_LOOP};
    const QColor colors[GRID_ITEMS] = {GRID, AXES, BORDER};
    for (int i = 0; i < GRID_ITEMS; i++) {
        QOpenGLVertexArrayObject::Binder bind(&gridVao_[i]);
        program_->setUniformValue(colorLocation_, colors[i]);
        gl->glDrawArrays(modes[i], 0, gridCounts_[i]);
    }
}
