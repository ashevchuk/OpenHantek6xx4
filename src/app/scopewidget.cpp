// SPDX-License-Identifier: GPL-3.0-or-later

#include "scopewidget.h"

#include "format.h"
#include "scopeview.h"
#include "settingsmodel.h"
#include "widgets/decodeview.h"
#include "widgets/levelslider.h"
#include "widgets/overviewbar.h"

#include <h6xx4/names.h>

#include <QFileInfo>
#include <QGridLayout>
#include <QImage>
#include <QPainter>
#include <QSvgGenerator>
#include <QTextDocument>
#include <QLabel>
#include <QSignalBlocker>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {

constexpr double HALF_HEIGHT = processing::DIVS_VOLTAGE / 2;
constexpr double CODE_STEP = 1.0 / h6xx4::CODES_PER_DIV; // one screen code, in divisions
constexpr double POSITION_STEP = 0.01;                   // 1 % of the record
constexpr double HALF_WIDTH = processing::DIVS_TIME / 2;
constexpr double MARKER_STEP = processing::DIVS_TIME / 100;
const QColor MARKERS_COLOR(0xe0, 0xe0, 0xe0);

// The view offset as a fraction of the screen width; the trigger position
// arrow sits at the trigger position minus this.
double viewShift(const processing::ScopeSettings &s)
{
    return s.roll() ? 0 : s.view_offset / processing::DIVS_TIME;
}

const QColor REFERENCE_LABEL_COLOR(0xa0, 0xa0, 0xa0); // as ScopeView draws the reference
constexpr int SPECTRUM_DARKER = 150; // as ScopeView draws the spectra

// Zero slider handles: the traces' 0 V (indices 0..MATH_TRACE), then
// their spectra's 0 dBV.
constexpr int spectrumHandle(int trace)
{
    return processing::TRACE_COUNT + trace;
}

// Grid rows: the record overview, the trigger position slider, the main
// screen with the sliders around it, the marker slider, the protocol
// annotations, the labels, the zoom label and the zoomed view.
enum Row {
    OverviewRow,
    TriggerPositionRow,
    TopMarginRow,
    ScreenRow,
    MarkerRow,
    MarkerRowEnd,
    DecodeRow,
    LabelsRow,
    ZoomLabelRow,
    ZoomRow
};

// A label part that wraps to the next line only as a whole.
QString unbroken(const QString &text)
{
    return text.toHtmlEscaped().replace(QLatin1Char(' '), QStringLiteral("&nbsp;"));
}

QString colored(const QString &text, const QColor &color)
{
    return QStringLiteral("<span style=\"color:%1\">%2</span>").arg(color.name(), unbroken(text));
}

QString triggerText(const processing::ScopeSettings &s)
{
    static const char *const sweeps[] = {QT_TRANSLATE_NOOP("ScopeWidget", "Auto"),
                                         QT_TRANSLATE_NOOP("ScopeWidget", "Normal"),
                                         QT_TRANSLATE_NOOP("ScopeWidget", "Single")};
    static const char *const conditions[] = {"=", "≠", ">", "<"};
    const QString sweep = ScopeWidget::tr(sweeps[static_cast<int>(s.sweep)]);
    const QString level = siFormat(s.trigger_volts, "V", 3);
    if (s.trigger_type == processing::TriggerType::PulseWidth)
        return ScopeWidget::tr("%1, CH%2 %3, %4pulse %5 %6")
            .arg(sweep)
            .arg(s.trigger_source + 1)
            .arg(level, s.pulse_positive ? "+" : "−", QString::fromUtf8(conditions[s.pulse_condition]),
                 siFormat(s.pulse_width, "s", 3));
    return ScopeWidget::tr("%1, CH%2 %3 %4")
        .arg(sweep)
        .arg(s.trigger_source + 1)
        .arg(s.trigger_falling ? "↓" : "↑", level);
}

} // namespace

ScopeWidget::ScopeWidget(SettingsModel *model, QWidget *parent) : QWidget(parent), model_(model)
{
    view_ = new ScopeView(false, this);
    overview_ = new OverviewBar(this);
    zoomView_ = new ScopeView(true, this);
    zoomLabel_ = new QLabel(this);
    decodeView_ = new DecodeView(this);
    decodeView_->hide();
    labels_ = new QLabel(this);
    labels_->setTextFormat(Qt::RichText);
    // Long labels wrap instead of widening the window.
    labels_->setWordWrap(true);
    labels_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    zeroSlider_ = new LevelSlider(Qt::RightArrow);
    zeroSlider_->setToolTip(tr("Channel 0 V position, drag the channel name up or down"));
    triggerLevelSlider_ = new LevelSlider(Qt::LeftArrow);
    triggerLevelSlider_->setToolTip(tr("Trigger level, drag the arrow up or down"));
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        zeroSlider_->addSlider(tr("CH%1").arg(ch + 1), ch);
        zeroSlider_->setLimits(ch, -HALF_HEIGHT, HALF_HEIGHT);
        zeroSlider_->setStep(ch, CODE_STEP);
        triggerLevelSlider_->addSlider(ch);
        triggerLevelSlider_->setLimits(ch, -HALF_HEIGHT, HALF_HEIGHT);
        triggerLevelSlider_->setStep(ch, CODE_STEP);
    }
    zeroSlider_->addSlider(tr("M"), processing::MATH_TRACE);
    zeroSlider_->setLimits(processing::MATH_TRACE, -HALF_HEIGHT, HALF_HEIGHT);
    zeroSlider_->setStep(processing::MATH_TRACE, CODE_STEP);
    for (int t = 0; t < processing::TRACE_COUNT; t++) {
        int handle = spectrumHandle(t);
        zeroSlider_->addSlider(t == processing::MATH_TRACE ? tr("SPM") : tr("SP%1").arg(t + 1), handle);
        zeroSlider_->setLimits(handle, -HALF_HEIGHT, HALF_HEIGHT);
        zeroSlider_->setStep(handle, CODE_STEP);
    }
    triggerPositionSlider_ = new LevelSlider(Qt::DownArrow);
    triggerPositionSlider_->setToolTip(tr("Trigger position, drag the arrow left or right"));
    triggerPositionSlider_->addSlider();
    triggerPositionSlider_->setLimits(0, 0.0, 1.0);
    triggerPositionSlider_->setStep(0, POSITION_STEP);
    triggerPositionSlider_->setIndexVisible(0, true);
    markerSlider_ = new LevelSlider(Qt::UpArrow);
    markerSlider_->setToolTip(tr("Markers 1 and 2 measure time and set the zoomed range, drag left or right"));
    for (int m = 0; m < 2; m++) {
        markerSlider_->addSlider(QString::number(m + 1), m);
        markerSlider_->setLimits(m, -HALF_WIDTH, HALF_WIDTH);
        markerSlider_->setStep(m, MARKER_STEP);
        markerSlider_->setColor(unsigned(m), MARKERS_COLOR);
        markerSlider_->setIndexVisible(unsigned(m), true);
    }

    // The sliders draw beyond their minimum and maximum; the margins keep the
    // slider ends aligned with the screen edges.
    auto *layout = layout_ = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->setColumnMinimumWidth(1, triggerPositionSlider_->preMargin());
    layout->setColumnMinimumWidth(3, triggerPositionSlider_->postMargin());
    layout->addWidget(overview_, OverviewRow, 2);
    layout->addWidget(triggerPositionSlider_, TriggerPositionRow, 1, 2, 3, Qt::AlignBottom);
    layout->setRowMinimumHeight(TopMarginRow, zeroSlider_->preMargin());
    layout->addWidget(zeroSlider_, TopMarginRow, 0, 3, 2, Qt::AlignRight);
    layout->addWidget(triggerLevelSlider_, TopMarginRow, 3, 3, 2, Qt::AlignLeft);
    layout->addWidget(view_, ScreenRow, 2);
    layout->setRowStretch(ScreenRow, 1);
    layout->setColumnStretch(2, 1);
    layout->setRowMinimumHeight(MarkerRow, zeroSlider_->postMargin());
    layout->addWidget(markerSlider_, MarkerRow, 1, 2, 3, Qt::AlignTop);
    layout->addWidget(decodeView_, DecodeRow, 2);
    layout->addWidget(labels_, LabelsRow, 2);
    layout->addWidget(zoomLabel_, ZoomLabelRow, 2);
    layout->addWidget(zoomView_, ZoomRow, 2);

    connect(zeroSlider_, &LevelSlider::valueChanged, this, [this](int ch, double value) {
        model_->edit([&](processing::ScopeSettings &s) {
            if (ch >= spectrumHandle(0))
                s.spectrum_zero_divs[ch - spectrumHandle(0)] = value;
            else if (ch == processing::MATH_TRACE)
                s.math.zero_divs = value;
            else
                s.set_zero_divs(ch, value);
        });
    });
    connect(triggerLevelSlider_, &LevelSlider::valueChanged, this, [this](int, double value) {
        model_->edit([&](processing::ScopeSettings &s) { s.set_trigger_divs(value); });
    });
    connect(triggerPositionSlider_, &LevelSlider::valueChanged, this, [this](int, double value) {
        model_->edit([&](processing::ScopeSettings &s) {
            s.trigger_position = std::clamp(int(std::lround((value + viewShift(s)) * 100)), 0, 100);
        });
    });
    connect(markerSlider_, &LevelSlider::valueChanged, this, [this](int marker, double value) {
        auto c = model_->cursor(processing::MARKERS);
        c.x[marker] = value;
        model_->setCursor(processing::MARKERS, c);
    });
    for (auto *v : {view_, zoomView_})
        connect(v, &ScopeView::cursorMoved, model_, &SettingsModel::setCursor);
    connect(model_, &SettingsModel::zoomChanged, this, &ScopeWidget::updateZoom);
    connect(model_, &SettingsModel::labelsChanged, labels_, &QLabel::setVisible);
    labels_->setVisible(model_->labels());
    connect(overview_, &OverviewBar::offsetRequested, this, [this](double offset) {
        model_->edit([&](processing::ScopeSettings &s) { s.view_offset = offset; });
    });
    connect(model_, &SettingsModel::cursorsChanged, this, &ScopeWidget::updateCursors);
    connect(model_, &SettingsModel::changed, this, &ScopeWidget::updateFromModel);
    connect(model_, &SettingsModel::colorsChanged, this, &ScopeWidget::updateColors);
    updateColors();
    updateFromModel();
    updateCursors();
    updateZoom(model_->zoom());
}

void ScopeWidget::updateZoom(bool zoom)
{
    // X-Y has no time axis to zoom into.
    zoom = zoom && model_->scope().format == processing::DisplayFormat::YT;
    zoomView_->setVisible(zoom);
    zoomLabel_->setVisible(zoom);
    layout_->setRowStretch(ZoomRow, zoom ? 1 : 0);
}

void ScopeWidget::updateZoomLabel()
{
    const auto &m = model_->cursor(processing::MARKERS).x;
    double width = std::fabs(m[1] - m[0]);
    QString text = width > 0 ? tr("Zoom ×%1").arg(processing::DIVS_TIME / width, 0, 'g', 3) : tr("Zoom –");
    if (timeScale_.valid && width > 0)
        text += tr(", %1/div").arg(siFormat(timeScale_.x_per_div * width / processing::DIVS_TIME, "s", 3));
    zoomLabel_->setText(text);
}

void ScopeWidget::updateCursors()
{
    for (auto *v : {view_, zoomView_})
        v->setCursors(model_->cursors(), model_->selectedCursor());
    QSignalBlocker block(markerSlider_);
    for (int m = 0; m < 2; m++)
        markerSlider_->setValue(m, model_->cursor(processing::MARKERS).x[m]);
    updateZoomLabel();
}

void ScopeWidget::showTraces(const std::array<processing::Trace, h6xx4::CHANNELS> &traces,
                             const std::array<processing::Trace, processing::TRACE_COUNT> &spectra,
                             const processing::Trace &math, const processing::Trace &xy,
                             const processing::CursorScale &timeScale)
{
    view_->showTraces(traces, spectra, math, xy);
    zoomView_->showTraces(traces, spectra, math, xy);
    timeScale_ = timeScale;
    updateZoomLabel();
}

void ScopeWidget::setReference(const processing::Trace &trace, const QString &description)
{
    view_->setReference(trace);
    zoomView_->setReference(trace);
    reference_ = description;
    updateLabels();
}

void ScopeWidget::showDecoded(bool shown, const std::vector<std::string> &rows,
                              const std::vector<decode::Annotation> &annotations, double x0, double dx,
                              const std::string &error)
{
    decodeView_->setVisible(shown);
    if (shown)
        decodeView_->setAnnotations(rows, annotations, x0, dx, error);
}

void ScopeWidget::showLabels(const processing::ScopeSettings &settings, double sampleRate)
{
    labelSettings_ = settings;
    labelRate_ = sampleRate;
    updateLabels();
}

void ScopeWidget::updateLabels()
{
    if (labelRate_ <= 0) {
        labels_->clear();
        return;
    }
    const auto &s = labelSettings_;
    QStringList parts;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &c = s.channels[ch];
        if (!c.enabled)
            continue;
        QString text = tr("CH%1 %2/div %3")
                           .arg(ch + 1)
                           .arg(siFormat(s.volts_per_div(ch), "V", 3),
                                QString::fromUtf8(h6xx4::COUPLING_NAMES[c.coupling].data()));
        if (c.bandwidth_limit)
            text += tr(" BW");
        if (c.invert)
            text += tr(" inv");
        parts << colored(text, model_->color(ch));
    }
    if (!s.decode.protocol.empty())
        if (const auto *protocol = decode::findProtocol(s.decode.protocol))
            parts << unbroken(tr("Decode %1").arg(QString::fromStdString(protocol->name)));
    if (s.math.enabled)
        parts << colored(tr("M = CH%1 %2 CH%3 %4/div")
                             .arg(s.math.source_a + 1)
                             .arg(QString::fromUtf8(processing::mathOperationSymbol(s.math.operation)))
                             .arg(s.math.source_b + 1)
                             .arg(siFormat(s.math.scale, QString::fromUtf8(processing::mathUnit(s.math.operation)), 3)),
                         model_->color(processing::MATH_TRACE));
    if (s.format != processing::DisplayFormat::YT) {
        parts << unbroken(s.xy_channels().first < 0
                              ? tr("X-Y: turn on CH%1 and CH%2").arg(s.xy_x + 1).arg(s.xy_y + 1)
                              : tr("X-Y: X CH%1, Y CH%2").arg(s.xy_x + 1).arg(s.xy_y + 1));
    }
    const double secondsPerDiv = s.window(labelRate_).samples_per_div / labelRate_;
    parts << unbroken(tr("%1/div, %2/s").arg(siFormat(secondsPerDiv, "s", 3), siFormat(labelRate_, "Sa", 3)));
    parts << (s.roll() ? unbroken(tr("Roll"))
                       : unbroken(tr("Trigger")) + "&nbsp;" + colored(triggerText(s), model_->color(s.trigger_source)));
    if (!reference_.isEmpty())
        parts << colored(tr("REF %1").arg(reference_), REFERENCE_LABEL_COLOR);
    labels_->setText(parts.join(QStringLiteral("&nbsp;&nbsp; ")));
}

void ScopeWidget::showRecord(const processing::RecordExtent &extent, double triggerX)
{
    overview_->setRecord(extent, triggerX);
}

void ScopeWidget::updateColors()
{
    overview_->setColor(model_->color(model_->scope().trigger_source));
    for (int ch = 0; ch <= processing::MATH_TRACE; ch++) {
        QColor c = model_->color(ch);
        view_->setChannelColor(ch, c);
        zoomView_->setChannelColor(ch, c);
        zeroSlider_->setColor(unsigned(ch), c);
        zeroSlider_->setColor(unsigned(spectrumHandle(ch)), c.darker(SPECTRUM_DARKER));
        if (ch < h6xx4::CHANNELS)
            triggerLevelSlider_->setColor(unsigned(ch), c);
    }
    triggerPositionSlider_->setColor(0, model_->color(model_->scope().trigger_source));
    updateLabels();
}

void ScopeWidget::updateFromModel()
{
    const auto &s = model_->scope();
    QSignalBlocker b1(zeroSlider_), b2(triggerLevelSlider_), b3(triggerPositionSlider_);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        bool enabled = s.channels[ch].enabled;
        zeroSlider_->setIndexVisible(unsigned(ch), enabled);
        view_->setChannelVisible(ch, enabled);
        zoomView_->setChannelVisible(ch, enabled);
        zeroSlider_->setValue(ch, s.zero_divs(ch));
        triggerLevelSlider_->setIndexVisible(unsigned(ch), enabled && ch == s.trigger_source);
    }
    zeroSlider_->setIndexVisible(processing::MATH_TRACE, s.math.enabled);
    zeroSlider_->setValue(processing::MATH_TRACE, s.math.zero_divs);
    for (int t = 0; t < processing::TRACE_COUNT; t++) {
        bool enabled = t == processing::MATH_TRACE ? s.math.enabled : s.channels[t].enabled;
        zeroSlider_->setIndexVisible(unsigned(spectrumHandle(t)), enabled && s.spectrum[t]);
        zeroSlider_->setValue(spectrumHandle(t), s.spectrum_zero_divs[t]);
    }
    view_->setChannelVisible(processing::MATH_TRACE, s.math.enabled);
    zoomView_->setChannelVisible(processing::MATH_TRACE, s.math.enabled);
    triggerLevelSlider_->setValue(s.trigger_source, s.trigger_divs());
    // With the view moved off the trigger, the overview bar marks it.
    const double triggerOnScreen = s.trigger_position / 100.0 - viewShift(s);
    const bool triggerVisible = triggerOnScreen > -1e-9 && triggerOnScreen < 1 + 1e-9;
    triggerPositionSlider_->setIndexVisible(0, triggerVisible);
    if (triggerVisible)
        triggerPositionSlider_->setValue(0, triggerOnScreen);
    overview_->setOffset(s.view_offset);
    // X-Y has no time axis: no record overview, trigger position or markers.
    const bool yt = s.format == processing::DisplayFormat::YT;
    overview_->setVisible(!s.roll() && yt);
    triggerPositionSlider_->setVisible(yt);
    markerSlider_->setVisible(yt);
    view_->setFormat(s.format, s.xy_y);
    updateZoom(model_->zoom());
    triggerPositionSlider_->setColor(0, model_->color(s.trigger_source));
}

namespace {

constexpr int EXPORT_PIXELS_PER_DIV = 80;
constexpr int EXPORT_MARGIN = 16;
constexpr int EXPORT_FONT_PIXELS = 14;
const QColor EXPORT_TEXT(0xe0, 0xe0, 0xe0);

} // namespace

void ScopeWidget::exportImage(const QString &path) const
{
    const QRectF screen(EXPORT_MARGIN, EXPORT_MARGIN, processing::DIVS_TIME * EXPORT_PIXELS_PER_DIV,
                        processing::DIVS_VOLTAGE * EXPORT_PIXELS_PER_DIV);
    QTextDocument labels;
    QFont font = labels.defaultFont();
    font.setPixelSize(EXPORT_FONT_PIXELS);
    labels.setDefaultFont(font);
    labels.setDefaultStyleSheet(QStringLiteral("body { color: %1; }").arg(EXPORT_TEXT.name()));
    labels.setHtml(QStringLiteral("<body>%1</body>").arg(labels_->text()));
    labels.setTextWidth(screen.width());
    // The annotation lanes at the screen's width, between the screen and the labels.
    const int lanesHeight = decodeView_->isVisible() ? decodeView_->height() : 0;
    const double lanesTop = screen.bottom() + (lanesHeight ? EXPORT_MARGIN / 2 : 0);
    const double labelsTop = lanesTop + lanesHeight + EXPORT_MARGIN / 2;
    const QSize size(int(screen.width()) + 2 * EXPORT_MARGIN, int(labelsTop + labels.size().height()) + EXPORT_MARGIN);
    auto paint = [&](QPainter &p) {
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(QRect(QPoint(0, 0), size), Qt::black);
        view_->paintTo(p, screen);
        if (lanesHeight) {
            p.save();
            p.translate(screen.left(), lanesTop);
            p.scale(screen.width() / std::max(1, decodeView_->width()), 1);
            decodeView_->render(&p, QPoint(), QRegion(), QWidget::DrawChildren);
            p.restore();
        }
        p.translate(screen.left(), labelsTop);
        labels.drawContents(&p);
    };
    if (QFileInfo(path).suffix().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0) {
        QSvgGenerator svg;
        svg.setFileName(path);
        svg.setSize(size);
        svg.setViewBox(QRect(QPoint(0, 0), size));
        svg.setTitle(QStringLiteral("OpenHantek6xx4"));
        QPainter p;
        if (!p.begin(&svg))
            throw std::runtime_error(tr("Cannot write %1").arg(path).toStdString());
        paint(p);
        p.end();
        // QSvgGenerator does not report write errors; an empty file is one.
        if (QFileInfo(path).size() == 0)
            throw std::runtime_error(tr("Cannot write %1").arg(path).toStdString());
        return;
    }
    QImage image(size, QImage::Format_RGB32);
    QPainter p(&image);
    paint(p);
    p.end();
    if (!image.save(path, "PNG"))
        throw std::runtime_error(tr("Cannot write %1").arg(path).toStdString());
}
