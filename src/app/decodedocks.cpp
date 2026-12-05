// SPDX-License-Identifier: GPL-3.0-or-later

#include "decodedocks.h"

#include "format.h"
#include "settingsmodel.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr double THRESHOLD_LIMIT = 100; // volts at the probe tip
constexpr int MAX_TABLE_ROWS = 10000;

QString text(const std::string &s)
{
    return QString::fromStdString(s);
}

} // namespace

DecodeDock::DecodeDock(SettingsModel *model, QWidget *parent) : QDockWidget(tr("Decode"), parent), model_(model)
{
    setObjectName("decodeDock");
    layout_ = new QFormLayout;
    protocol_ = new QComboBox;
    protocol_->addItem(tr("Off"), QString());
    for (const auto &p : decode::protocols())
        protocol_->addItem(text(p.name), text(p.id));
    protocol_->setToolTip(tr("Protocol decoders of sigrok (libsigrokdecode), on the whole record"));
    layout_->addRow(tr("Protocol"), protocol_);
    if (decode::protocols().empty()) {
        protocol_->setEnabled(false);
        layout_->addRow(new QLabel(tr("Decoding is not available: %1").arg(text(decode::initError()))));
    }

    auto *body = new QWidget;
    body->setLayout(layout_);
    // Decoders have many options: scrolled, so that the column keeps its height.
    auto *scroll = new QScrollArea(this);
    scroll->setWidget(body);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    setWidget(scroll);

    connect(protocol_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i < 0)
            return;
        std::string id = protocol_->itemData(i).toString().toStdString();
        model_->edit([&](processing::ScopeSettings &s) {
            if (s.decode.protocol != id) {
                s.decode.protocol = id;
                s.decode.channels.clear();
                s.decode.options.clear();
            }
        });
    });
    connect(model_, &SettingsModel::changed, this, &DecodeDock::updateFromModel);
    updateFromModel();
}

void DecodeDock::buildProtocolRows(const decode::Protocol *protocol)
{
    for (const auto &r : channelRows_)
        layout_->removeRow(r.row);
    for (QWidget *w : optionFields_)
        layout_->removeRow(w);
    channelRows_.clear();
    optionFields_.clear();
    if (!protocol)
        return;
    for (const auto &c : protocol->channels) {
        ChannelRow r{c.id, new QWidget, new QComboBox, new QDoubleSpinBox};
        r.channel->addItem(c.optional ? tr("–") : tr("– (needed)"), -1);
        for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
            r.channel->addItem(tr("CH%1").arg(ch + 1), ch);
        r.channel->setToolTip(text(c.description));
        r.threshold->setRange(-THRESHOLD_LIMIT, THRESHOLD_LIMIT);
        r.threshold->setDecimals(2);
        r.threshold->setSingleStep(0.1);
        r.threshold->setSuffix(tr(" V"));
        r.threshold->setKeyboardTracking(false);
        r.threshold->setToolTip(tr("Logic threshold of the channel at the probe tip"));
        auto *row = new QHBoxLayout(r.row);
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(r.channel, 1);
        row->addWidget(r.threshold, 1);
        layout_->addRow(text(c.name), r.row);
        connect(r.channel, &QComboBox::currentIndexChanged, this, [this, box = r.channel, id = c.id](int i) {
            int ch = box->itemData(i).toInt();
            model_->edit([&](processing::ScopeSettings &s) {
                if (ch < 0)
                    s.decode.channels.erase(id);
                else
                    s.decode.channels[id] = ch;
            });
        });
        connect(r.threshold, &QDoubleSpinBox::valueChanged, this, [this, id = c.id](double v) {
            model_->edit([&](processing::ScopeSettings &s) {
                if (auto it = s.decode.channels.find(id); it != s.decode.channels.end())
                    s.decode.threshold[it->second] = v;
            });
        });
        channelRows_.push_back(r);
    }
    for (const auto &o : protocol->options) {
        QWidget *field;
        if (!o.values.empty()) {
            auto *box = new QComboBox;
            for (const auto &v : o.values)
                box->addItem(text(v));
            connect(box, &QComboBox::currentTextChanged, this, [this, id = o.id](const QString &v) {
                model_->edit([&](processing::ScopeSettings &s) { s.decode.options[id] = v.toStdString(); });
            });
            field = box;
        } else {
            auto *edit = new QLineEdit;
            connect(edit, &QLineEdit::editingFinished, this, [this, edit, id = o.id] {
                model_->edit([&](processing::ScopeSettings &s) { s.decode.options[id] = edit->text().toStdString(); });
            });
            field = edit;
        }
        field->setToolTip(text(o.description));
        field->setProperty("optionId", text(o.id));
        field->setProperty("default", text(o.defaultValue));
        layout_->addRow(text(o.description), field);
        optionFields_.push_back(field);
    }
}

void DecodeDock::updateFromModel()
{
    const auto &d = model_->scope().decode;
    {
        QSignalBlocker block(protocol_);
        protocol_->setCurrentIndex(std::max(0, protocol_->findData(text(d.protocol))));
    }
    if (builtFor_ != d.protocol) {
        builtFor_ = d.protocol;
        buildProtocolRows(decode::findProtocol(d.protocol));
    }
    for (const auto &r : channelRows_) {
        QSignalBlocker b1(r.channel), b2(r.threshold);
        auto it = d.channels.find(r.id);
        int ch = it == d.channels.end() ? -1 : it->second;
        r.channel->setCurrentIndex(r.channel->findData(ch));
        r.threshold->setEnabled(ch >= 0);
        if (ch >= 0)
            r.threshold->setValue(d.threshold[ch]);
    }
    for (QWidget *w : optionFields_) {
        QSignalBlocker block(w);
        auto it = d.options.find(w->property("optionId").toString().toStdString());
        QString value = it == d.options.end() ? w->property("default").toString() : text(it->second);
        if (auto *box = qobject_cast<QComboBox *>(w))
            box->setCurrentText(value);
        else
            static_cast<QLineEdit *>(w)->setText(value);
    }
}

DecodedDock::DecodedDock(QWidget *parent) : QDockWidget(tr("Decoded"), parent)
{
    setObjectName("decodedDock");
    row_ = new QComboBox;
    row_->setToolTip(tr("Annotations of this row only"));
    count_ = new QLabel;
    table_ = new QTableWidget(0, 3);
    table_->setHorizontalHeaderLabels({tr("Time"), tr("Row"), tr("Annotation")});
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setStretchLastSection(true);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Row")));
    top->addWidget(row_);
    top->addWidget(count_, 1);
    auto *layout = new QVBoxLayout;
    layout->addLayout(top);
    layout->addWidget(table_, 1);
    auto *body = new QWidget(this);
    body->setLayout(layout);
    setWidget(body);
    connect(row_, &QComboBox::currentIndexChanged, this, &DecodedDock::fill);
}

void DecodedDock::showAnnotations(const std::vector<std::string> &rows,
                                  const std::vector<decode::Annotation> &annotations, double sampleRate,
                                  double triggerIndex)
{
    if (rows != rows_) {
        rows_ = rows;
        QSignalBlocker block(row_);
        row_->clear();
        row_->addItem(tr("All"), -1);
        for (size_t r = 0; r < rows_.size(); r++)
            row_->addItem(text(rows_[r]), int(r));
    }
    // In time order: decoders emit some annotations late (I2C: the bits after their byte).
    annotations_ = annotations;
    std::stable_sort(annotations_.begin(), annotations_.end(),
                     [](const decode::Annotation &a, const decode::Annotation &b) { return a.start < b.start; });
    sampleRate_ = sampleRate;
    triggerIndex_ = triggerIndex;
    fill();
}

void DecodedDock::fill()
{
    const int only = row_->currentData().toInt();
    std::vector<const decode::Annotation *> shown;
    for (const auto &a : annotations_)
        if ((only < 0 || a.row == only) && int(shown.size()) < MAX_TABLE_ROWS)
            shown.push_back(&a);
    table_->setUpdatesEnabled(false);
    table_->setRowCount(int(shown.size()));
    for (int i = 0; i < int(shown.size()); i++) {
        const auto &a = *shown[size_t(i)];
        const QString values[3] = {
            sampleRate_ > 0 ? siFormat((double(a.start) - triggerIndex_) / sampleRate_, "s", 6) : QString(),
            a.row >= 0 && a.row < int(rows_.size()) ? text(rows_[size_t(a.row)]) : QString(), text(a.text)};
        for (int c = 0; c < 3; c++) {
            auto *item = table_->item(i, c);
            if (!item)
                table_->setItem(i, c, item = new QTableWidgetItem);
            item->setText(values[c]);
        }
    }
    table_->setUpdatesEnabled(true);
    count_->setText(annotations_.size() > shown.size() && only < 0 && int(shown.size()) == MAX_TABLE_ROWS
                        ? tr("the first %1 of %2 annotations").arg(shown.size()).arg(annotations_.size())
                        : tr("%1 annotations").arg(shown.size()));
}
