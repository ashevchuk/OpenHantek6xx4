// SPDX-License-Identifier: GPL-2.0-or-later

#include "scopeview.h"

#include <QOpenGLContext>
#include <QMouseEvent>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QPaintEvent>
#include <QSurfaceFormat>
#include <QVector2D>

#include <algorithm>
#include <cmath>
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
const QColor MARKERS_COLOR(0xe0, 0xe0, 0xe0);
const QColor REFERENCE_COLOR(0xa0, 0xa0, 0xa0);
constexpr int UNSELECTED_CURSOR_DARKER = 200;
constexpr int CURSOR_VERTICES = 8;           // the most one cursor needs: a rectangle of lines
constexpr double MARKER_SNAP = 1.0 / DIVS_SUB; // a press this close to a marker grabs it
constexpr double WHEEL_CLICK = 120;          // angleDelta() of one wheel click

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

ScopeView::ScopeView(bool zoomed, QWidget *parent) : QOpenGLWidget(parent), zoomed_(zoomed) {}

ScopeView::~ScopeView()
{
    makeCurrent();
    for (auto *set : {&channels_, &spectra_})
        for (auto &c : *set) {
            c.vao.destroy();
            c.buffer.destroy();
        }
    for (auto *c : {&reference_, &xy_}) {
        c->vao.destroy();
        c->buffer.destroy();
    }
    for (auto &v : gridVao_)
        v.destroy();
    grid_.destroy();
    cursorVao_.destroy();
    cursorBuffer_.destroy();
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

void ScopeView::setFormat(processing::DisplayFormat format, int colorChannel)
{
    format_ = format;
    xyColorChannel_ = colorChannel;
    update();
}

void ScopeView::setReference(const processing::Trace &trace)
{
    pendingReference_ = trace;
    referencePending_ = true;
    update();
}

void ScopeView::setChannelVisible(int channel, bool visible)
{
    if (visible_[channel] == visible)
        return;
    visible_[channel] = visible;
    update();
}

void ScopeView::setCursors(const processing::Cursors &cursors, int selected)
{
    cursors_ = cursors;
    selectedCursor_ = selected;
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
    xy_.buffer.create();
    xy_.buffer.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    xy_.vao.create();
    reference_.buffer.create();
    reference_.buffer.setUsagePattern(QOpenGLBuffer::StaticDraw);
    reference_.vao.create();
    cursorBuffer_.create();
    cursorBuffer_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
    cursorVao_.create();
    {
        QOpenGLVertexArrayObject::Binder bind(&cursorVao_);
        cursorBuffer_.bind();
        cursorBuffer_.allocate(int(processing::CURSOR_COUNT * CURSOR_VERTICES * sizeof(QVector2D)));
        program->enableAttributeArray(vertexLocation_);
        program->setAttributeBuffer(vertexLocation_, GL_FLOAT, 0, 2, 0);
    }
    cursorBuffer_.release();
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
                           const std::array<processing::Trace, processing::TRACE_COUNT> &spectra,
                           const processing::Trace &math, const processing::Trace &xy)
{
    // Kept until the next paint, so that a view shown later (the zoomed
    // view on a stopped frame) still gets the frame.
    std::copy(traces.begin(), traces.end(), pendingTraces_.begin());
    pendingTraces_[processing::MATH_TRACE] = math;
    pendingSpectra_ = spectra;
    pendingXY_ = xy;
    tracesPending_ = true;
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
    if (tracesPending_) {
        for (int t = 0; t < processing::TRACE_COUNT; t++) {
            upload(channels_[t], pendingTraces_[t]);
            upload(spectra_[t], pendingSpectra_[t]);
        }
        upload(xy_, pendingXY_);
        tracesPending_ = false;
    }
    if (referencePending_) {
        upload(reference_, pendingReference_);
        referencePending_ = false;
    }
    if (format_ != processing::DisplayFormat::YT) {
        if (xy_.points) {
            program_->setUniformValue(colorLocation_, colors_[xyColorChannel_]);
            QOpenGLVertexArrayObject::Binder bind(&xy_.vao);
            gl->glDrawArrays(format_ == processing::DisplayFormat::XYDots ? GL_POINTS : GL_LINE_STRIP, 0, xy_.points);
        }
        drawGrid();
        program_->release();
        return;
    }
    if (zoomed_)
        program_->setUniformValue(matrixLocation_, matrix_ * zoomMatrix());
    if (reference_.points) {
        program_->setUniformValue(colorLocation_, REFERENCE_COLOR);
        QOpenGLVertexArrayObject::Binder bind(&reference_.vao);
        gl->glDrawArrays(GL_LINE_STRIP, 0, reference_.points);
    }
    for (int ch = 0; ch < processing::TRACE_COUNT; ch++) {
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
    drawCursors();
    if (zoomed_)
        program_->setUniformValue(matrixLocation_, matrix_);
    drawGrid();
    program_->release();
}

// The range between the markers stretched over the screen width.
QMatrix4x4 ScopeView::zoomMatrix() const
{
    const auto &m = cursors_[processing::MARKERS].x;
    double width = std::max(std::fabs(m[1] - m[0]), MIN_ZOOM_WIDTH);
    QMatrix4x4 z;
    z.scale(float(DIVS_TIME / width), 1.0f);
    z.translate(-float(m[0] + m[1]) / 2, 0.0f);
    return z;
}

bool ScopeView::cursorVisible(int index) const
{
    const auto &c = cursors_[index];
    if (index == processing::MARKERS)
        return !zoomed_; // the zoomed view spans the markers
    int ch = processing::cursorChannel(index);
    if (c.shape == processing::CursorShape::Off || !visible_[ch])
        return false;
    return !processing::isSpectrumCursor(index) || spectra_[ch].points > 0;
}

QColor ScopeView::cursorColor(int index) const
{
    QColor color = index == processing::MARKERS ? MARKERS_COLOR
                   : processing::isSpectrumCursor(index)
                       ? colors_[processing::cursorChannel(index)].darker(SPECTRUM_DARKER)
                       : colors_[processing::cursorChannel(index)];
    return index == selectedCursor_ ? color : color.darker(UNSELECTED_CURSOR_DARKER);
}

// Time markers are vertical lines, voltage markers horizontal lines, and a
// cursor measuring both is the rectangle between its markers. Horizontal
// lines reach beyond the screen so that they span the zoomed view too.
std::vector<ScopeView::CursorLines> ScopeView::cursorLines() const
{
    const float w = DIVS_TIME * 2, h = DIVS_VOLTAGE / 2;
    std::vector<CursorLines> out;
    for (int index = 0; index < processing::CURSOR_COUNT; index++) {
        if (!cursorVisible(index))
            continue;
        const auto &c = cursors_[index];
        CursorLines lines{cursorColor(index), {}};
        auto &va = lines.va;
        float x0 = float(c.x[0]), x1 = float(c.x[1]), y0 = float(c.y[0]), y1 = float(c.y[1]);
        switch (c.shape) {
        case processing::CursorShape::Time:
            va = {{x0, -h}, {x0, h}, {x1, -h}, {x1, h}};
            break;
        case processing::CursorShape::Voltage:
            va = {{-w, y0}, {w, y0}, {-w, y1}, {w, y1}};
            break;
        case processing::CursorShape::Both:
            va = {{x0, y0}, {x1, y0}, {x1, y0}, {x1, y1}, {x1, y1}, {x0, y1}, {x0, y1}, {x0, y0}};
            break;
        case processing::CursorShape::Off:
            break;
        }
        out.push_back(std::move(lines));
    }
    return out;
}

void ScopeView::drawCursors()
{
    std::vector<QVector2D> va;
    std::vector<std::pair<int, QColor>> ranges; // first vertex, colour
    for (const auto &lines : cursorLines()) {
        ranges.emplace_back(int(va.size()), lines.color);
        va.insert(va.end(), lines.va.begin(), lines.va.end());
    }
    if (va.empty())
        return;
    cursorBuffer_.bind();
    cursorBuffer_.write(0, va.data(), int(va.size() * sizeof(QVector2D)));
    cursorBuffer_.release();
    auto *gl = context()->functions();
    QOpenGLVertexArrayObject::Binder bind(&cursorVao_);
    for (size_t i = 0; i < ranges.size(); i++) {
        int end = i + 1 < ranges.size() ? ranges[i + 1].first : int(va.size());
        program_->setUniformValue(colorLocation_, ranges[i].second);
        gl->glDrawArrays(GL_LINES, ranges[i].first, end - ranges[i].first);
    }
}

QPointF ScopeView::toDivs(QPointF position) const
{
    // The inverse of the projection set in resizeGL() and of the zoom.
    float wx = float(width()) / float(std::max(width() - 1, 1));
    float wy = float(height()) / float(std::max(height() - 1, 1));
    double x = (2 * position.x() / std::max(width(), 1) - 1) * DIVS_TIME / 2 * wx;
    double y = (1 - 2 * position.y() / std::max(height(), 1)) * DIVS_VOLTAGE / 2 * wy;
    if (zoomed_) {
        auto m = cursors_[processing::MARKERS].x;
        if (m[0] > m[1])
            std::swap(m[0], m[1]);
        x = m[0] + (0.5 + x / DIVS_TIME) * (m[1] - m[0]);
    }
    return {std::clamp(x, -DIVS_TIME / 2.0, DIVS_TIME / 2.0), std::clamp(y, -DIVS_VOLTAGE / 2.0, DIVS_VOLTAGE / 2.0)};
}

bool ScopeView::mouseMovesSelected() const
{
    // In the zoomed view the markers set the zoom; they move only on the main
    // screen. X-Y shows no cursors.
    if ((zoomed_ && selectedCursor_ == processing::MARKERS) || format_ != processing::DisplayFormat::YT)
        return false;
    return selectedCursor_ == processing::MARKERS || cursorVisible(selectedCursor_);
}

void ScopeView::moveMarker(int marker, QPointF divs)
{
    auto &c = cursors_[selectedCursor_];
    if (processing::measuresX(c.shape))
        c.x[marker] = divs.x();
    if (processing::measuresY(c.shape))
        c.y[marker] = divs.y();
    update();
    emit cursorMoved(selectedCursor_, c);
}

// Marker grabbing and dragging as in OpenHantek6022's GlScope: a press near
// a marker grabs it; dragging from elsewhere places the first marker at the
// press and drags the second one.
void ScopeView::mousePressEvent(QMouseEvent *event)
{
    auto &c = cursors_[selectedCursor_];
    selectedMarker_ = NO_MARKER;
    if (event->button() != Qt::LeftButton || !mouseMovesSelected())
        return;
    QPointF p = toDivs(event->position());
    pressDivs_ = p;
    double dX0 = std::fabs(c.x[0] - p.x()), dX1 = std::fabs(c.x[1] - p.x());
    double dY0 = std::fabs(c.y[0] - p.y()), dY1 = std::fabs(c.y[1] - p.y());
    switch (c.shape) {
    case processing::CursorShape::Both:
        if (std::min(dX0, dX1) < MARKER_SNAP && std::min(dY0, dY1) < MARKER_SNAP) {
            // The grabbed corner may pair the x of one marker with the y of the other.
            if ((dX0 < dX1) != (dY0 < dY1))
                std::swap(c.y[0], c.y[1]);
            selectedMarker_ = dX0 < dX1 ? 0 : 1;
        }
        break;
    case processing::CursorShape::Time:
        if (std::min(dX0, dX1) < MARKER_SNAP)
            selectedMarker_ = dX0 < dX1 ? 0 : 1;
        break;
    case processing::CursorShape::Voltage:
        if (std::min(dY0, dY1) < MARKER_SNAP)
            selectedMarker_ = dY0 < dY1 ? 0 : 1;
        break;
    case processing::CursorShape::Off:
        break;
    }
    if (selectedMarker_ != NO_MARKER)
        moveMarker(selectedMarker_, p);
}

void ScopeView::mouseMoveEvent(QMouseEvent *event)
{
    if (!(event->buttons() & Qt::LeftButton) || !mouseMovesSelected())
        return;
    QPointF p = toDivs(event->position());
    if (selectedMarker_ == NO_MARKER) {
        moveMarker(0, pressDivs_);
        selectedMarker_ = 1;
    }
    moveMarker(selectedMarker_, p);
}

void ScopeView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        selectedMarker_ = NO_MARKER;
}

// The wheel shifts the time (or frequency) markers of the selected cursor;
// with Ctrl it narrows or widens them, with Shift it shifts in finer steps.
void ScopeView::wheelEvent(QWheelEvent *event)
{
    auto &c = cursors_[selectedCursor_];
    event->accept();
    if (selectedMarker_ != NO_MARKER || !processing::measuresX(c.shape) || !mouseMovesSelected())
        return;
    processing::wheelMarkers(c.x, event->angleDelta().y() / WHEEL_CLICK, event->modifiers() & Qt::ControlModifier,
                             event->modifiers() & Qt::ShiftModifier);
    update();
    emit cursorMoved(selectedCursor_, c);
}

// The static grid: dotted division lines, axes with sub-division ticks and
// crosses at the division points, and the border.
namespace {

// The static grid in divisions: dotted division lines (points), axes with
// sub-division ticks and crosses at the division points (line pairs), and
// the border (a loop).
struct GridGeometry {
    std::vector<QVector2D> va;
    int start[3] = {};
    int count[3] = {};
};

GridGeometry gridGeometry()
{
    GridGeometry g;
    auto &va = g.va;
    int item = 0;

    // Dotted vertical and horizontal division lines.
    g.start[item] = 0;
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
    g.count[item] = int(va.size()) - g.start[item];

    // Axes, their sub-division ticks and small crosses at division points.
    g.start[++item] = int(va.size());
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
    g.count[item] = int(va.size()) - g.start[item];

    // Border.
    g.start[++item] = int(va.size());
    va.insert(va.end(), {{-DIVS_TIME / 2, -DIVS_VOLTAGE / 2},
                         {DIVS_TIME / 2, -DIVS_VOLTAGE / 2},
                         {DIVS_TIME / 2, DIVS_VOLTAGE / 2},
                         {-DIVS_TIME / 2, DIVS_VOLTAGE / 2}});
    g.count[item] = int(va.size()) - g.start[item];
    return g;
}

} // namespace

void ScopeView::generateGrid()
{
    const GridGeometry g = gridGeometry();
    const auto &va = g.va;
    const int *start = g.start;
    for (int i = 0; i < GRID_ITEMS; i++)
        gridCounts_[i] = g.count[i];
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

namespace {

// Clips the segment a-b to r (Liang-Barsky); false when nothing of it is
// inside. Image files clip themselves: SVG Tiny, which QSvgGenerator
// writes, has no clip paths.
bool clipSegment(QPointF &a, QPointF &b, const QRectF &r)
{
    double t0 = 0, t1 = 1;
    const double dx = b.x() - a.x(), dy = b.y() - a.y();
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {a.x() - r.left(), r.right() - a.x(), a.y() - r.top(), r.bottom() - a.y()};
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) {
            if (q[i] < 0)
                return false;
            continue;
        }
        double t = q[i] / p[i];
        if (p[i] < 0)
            t0 = std::max(t0, t);
        else
            t1 = std::min(t1, t);
    }
    if (t0 > t1)
        return false;
    const QPointF start = a;
    a = start + t0 * QPointF(dx, dy);
    b = start + t1 * QPointF(dx, dy);
    return true;
}

// The parts of a polyline inside r.
std::vector<QPolygonF> clipPolyline(const QPolygonF &line, const QRectF &r)
{
    std::vector<QPolygonF> parts;
    for (int k = 0; k + 1 < line.size(); k++) {
        QPointF a = line[k], b = line[k + 1];
        if (!clipSegment(a, b, r))
            continue;
        if (parts.empty() || parts.back().last() != a)
            parts.push_back(QPolygonF{a});
        parts.back() << b;
    }
    return parts;
}

} // namespace

void ScopeView::paintTo(QPainter &p, const QRectF &screen) const
{
    auto toPixels = [&](double x, double y) {
        return QPointF(screen.left() + (x / DIVS_TIME + 0.5) * screen.width(),
                       screen.top() + (0.5 - y / DIVS_VOLTAGE) * screen.height());
    };
    auto polyline = [&](const processing::Trace &t, const QColor &color) {
        if (t.size() < 2)
            return;
        QPolygonF line;
        line.reserve(int(t.size() / 2));
        for (size_t k = 0; k + 1 < t.size(); k += 2)
            line << toPixels(t[k], t[k + 1]);
        p.setPen(QPen(color, 1));
        for (const auto &part : clipPolyline(line, screen))
            p.drawPolyline(part);
    };
    p.save();
    p.fillRect(screen, BACKGROUND);
    if (format_ != processing::DisplayFormat::YT) {
        if (format_ == processing::DisplayFormat::XYDots) {
            p.setPen(QPen(colors_[xyColorChannel_], 1.5));
            for (size_t k = 0; k + 1 < pendingXY_.size(); k += 2) {
                QPointF point = toPixels(pendingXY_[k], pendingXY_[k + 1]);
                if (screen.contains(point))
                    p.drawPoint(point);
            }
        } else {
            polyline(pendingXY_, colors_[xyColorChannel_]);
        }
    } else {
        polyline(pendingReference_, REFERENCE_COLOR);
        for (int t = 0; t < processing::TRACE_COUNT; t++) {
            if (!visible_[t])
                continue;
            polyline(pendingSpectra_[t], colors_[t].darker(SPECTRUM_DARKER));
            polyline(pendingTraces_[t], colors_[t]);
        }
        for (const auto &lines : cursorLines()) {
            p.setPen(QPen(lines.color, 1));
            for (size_t k = 0; k + 1 < lines.va.size(); k += 2) {
                QPointF a = toPixels(lines.va[k].x(), lines.va[k].y());
                QPointF b = toPixels(lines.va[k + 1].x(), lines.va[k + 1].y());
                if (clipSegment(a, b, screen))
                    p.drawLine(a, b);
            }
        }
    }
    const GridGeometry g = gridGeometry();
    p.setPen(QPen(GRID, 1));
    for (int k = g.start[0]; k < g.start[0] + g.count[0]; k++)
        p.drawPoint(toPixels(g.va[size_t(k)].x(), g.va[size_t(k)].y()));
    p.setPen(QPen(AXES, 1));
    for (int k = g.start[1]; k + 1 < g.start[1] + g.count[1]; k += 2)
        p.drawLine(toPixels(g.va[size_t(k)].x(), g.va[size_t(k)].y()),
                   toPixels(g.va[size_t(k + 1)].x(), g.va[size_t(k + 1)].y()));
    p.setPen(QPen(BORDER, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(screen);
    p.restore();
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
