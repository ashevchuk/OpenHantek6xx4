// SPDX-License-Identifier: GPL-3.0-or-later

#include "calibrationwizard.h"

#include "acquisition.h"

#include <h6xx4/names.h>

#include <QCheckBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>


namespace cal = h6xx4::calibration;

namespace {

enum Column { Channel, Vdiv, Timebase, Stored0, New0, Shift0, Stored255, New255, Shift255, Columns };

QString name(std::string_view s)
{
    return QString::fromUtf8(s.data(), int(s.size()));
}

// Calls f in the GUI thread if the wizard still exists then.
template <class F>
void post(const QPointer<CalibrationWizard> &wizard, F f)
{
    QMetaObject::invokeMethod(
        qApp,
        [wizard, f] {
            if (wizard)
                f(wizard.data());
        },
        Qt::QueuedConnection);
}

QString backupDirectory()
{
    // AppDataLocation would repeat the name (organisation and application are the same).
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + '/'
           + QCoreApplication::applicationName() + "/calibration";
}

QWidget *page(QLayout *layout)
{
    auto *w = new QWidget;
    w->setLayout(layout);
    return w;
}

} // namespace

CalibrationWizard::CalibrationWizard(Acquisition *acquisition, QWidget *parent)
    : QDialog(parent), acquisition_(acquisition)
{
    setWindowTitle(tr("Zero-offset calibration"));
    resize(900, 600);
    pages_ = new QStackedWidget;
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(pages_);

    // Introduction.
    auto *intro = new QVBoxLayout;
    auto *text = new QLabel(
        tr("<p>The calibration finds the offset DAC values that put each channel's trace at the bottom and the "
           "top of the screen, on 100 mV, 1 V and 10 V/div and three timebase groups. It takes about a minute "
           "per channel.</p>"
           "<p><b>Every calibrated input must be at 0 V:</b> disconnect the signals and short each probe tip to "
           "its ground clip, or fit a shorting cap.</p>"
           "<p>The table in the device is saved to a file first. The EEPROM is written only after you review "
           "the new values and confirm the write; the write is read back and checked.</p>"));
    text->setWordWrap(true);
    intro->addWidget(text);
    auto *channelRow = new QHBoxLayout;
    channelRow->addWidget(new QLabel(tr("Channels:")));
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        channels_[ch] = new QCheckBox(tr("CH%1").arg(ch + 1));
        channels_[ch]->setChecked(true);
        channelRow->addWidget(channels_[ch]);
    }
    channelRow->addStretch();
    intro->addLayout(channelRow);
    shorted_ = new QCheckBox(tr("The inputs of these channels are shorted (0 V)"));
    intro->addWidget(shorted_);
    intro->addWidget(new QLabel(tr("Backups go to %1").arg(QDir::toNativeSeparators(backupDirectory()))));
    intro->addStretch();
    auto *introButtons = new QHBoxLayout;
    auto *restore = new QPushButton(tr("Restore from backup…"));
    restore->setToolTip(tr("Write a saved offset table back to the device EEPROM"));
    startButton_ = new QPushButton(tr("Start calibration"));
    startButton_->setEnabled(false);
    auto *close = new QPushButton(tr("Close"));
    introButtons->addWidget(restore);
    introButtons->addStretch();
    introButtons->addWidget(startButton_);
    introButtons->addWidget(close);
    intro->addLayout(introButtons);
    pages_->addWidget(page(intro));

    // Running.
    auto *run = new QVBoxLayout;
    runStatus_ = new QLabel;
    progress_ = new QProgressBar;
    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    cancelButton_ = new QPushButton(tr("Cancel"));
    run->addWidget(runStatus_);
    run->addWidget(progress_);
    run->addWidget(log_, 1);
    auto *runButtons = new QHBoxLayout;
    runButtons->addStretch();
    runButtons->addWidget(cancelButton_);
    run->addLayout(runButtons);
    pages_->addWidget(page(run));

    // Review.
    auto *review = new QVBoxLayout;
    review->addWidget(new QLabel(tr("Offset DAC values for screen codes 0 and 255, stored and new; the shifts are "
                                    "in screen codes (31 per division).")));
    table_ = new QTableWidget(0, Columns);
    table_->setHorizontalHeaderLabels({tr("Channel"), tr("V/div"), tr("Timebase"), tr("Code 0 stored"),
                                       tr("Code 0 new"), tr("Shift"), tr("Code 255 stored"), tr("Code 255 new"),
                                       tr("Shift")});
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    review->addWidget(table_, 1);
    problems_ = new QLabel;
    problems_->setWordWrap(true);
    review->addWidget(problems_);
    auto *reviewButtons = new QHBoxLayout;
    auto *save = new QPushButton(tr("Save table…"));
    save->setToolTip(tr("Save the new table to a file without writing the EEPROM"));
    writeButton_ = new QPushButton(tr("Write to EEPROM…"));
    auto *discard = new QPushButton(tr("Discard"));
    reviewButtons->addWidget(save);
    reviewButtons->addStretch();
    reviewButtons->addWidget(writeButton_);
    reviewButtons->addWidget(discard);
    review->addLayout(reviewButtons);
    pages_->addWidget(page(review));

    // Result.
    auto *done = new QVBoxLayout;
    result_ = new QLabel;
    result_->setWordWrap(true);
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    done->addWidget(result_);
    done->addStretch();
    auto *doneButtons = new QHBoxLayout;
    auto *again = new QPushButton(tr("Back"));
    auto *finish = new QPushButton(tr("Close"));
    doneButtons->addStretch();
    doneButtons->addWidget(again);
    doneButtons->addWidget(finish);
    done->addLayout(doneButtons);
    pages_->addWidget(page(done));

    auto updateStart = [this] {
        bool any = false;
        for (auto *c : channels_)
            any = any || c->isChecked();
        startButton_->setEnabled(any && shorted_->isChecked());
    };
    for (auto *c : channels_)
        connect(c, &QCheckBox::toggled, this, updateStart);
    connect(shorted_, &QCheckBox::toggled, this, updateStart);
    connect(startButton_, &QPushButton::clicked, this, &CalibrationWizard::start);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(restore, &QPushButton::clicked, this, &CalibrationWizard::restoreBackup);
    connect(cancelButton_, &QPushButton::clicked, this, &CalibrationWizard::cancel);
    connect(save, &QPushButton::clicked, this, &CalibrationWizard::saveTable);
    connect(writeButton_, &QPushButton::clicked, this, &CalibrationWizard::writeTable);
    connect(discard, &QPushButton::clicked, this, [this] { pages_->setCurrentIndex(IntroPage); });
    connect(again, &QPushButton::clicked, this, [this] { pages_->setCurrentIndex(IntroPage); });
    connect(finish, &QPushButton::clicked, this, &QDialog::accept);

    QPointer<CalibrationWizard> self(this);
    acquisition_->runOnDevice([self](h6xx4::Device &d) {
        QString serial = QString::fromStdString(d.info().serial);
        post(self, [serial](CalibrationWizard *w) { w->serial_ = serial; });
    });
}

CalibrationWizard::~CalibrationWizard()
{
    cancel();
}

QString CalibrationWizard::backupPath(const QString &kind) const
{
    QDir().mkpath(backupDirectory());
    return backupDirectory() + '/' + (serial_.isEmpty() ? QStringLiteral("device") : serial_) + '-'
           + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + '-' + kind + ".bin";
}

void CalibrationWizard::start()
{
    std::vector<int> channels;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        if (channels_[ch]->isChecked())
            channels.push_back(ch);
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    log_->clear();
    progress_->setRange(0, int(channels.size() * cal::VDIV_ROWS.size() * cal::TIMEBASE_STEPS.size()));
    progress_->setValue(0);
    runStatus_->setText(tr("Saving the stored table…"));
    cancelButton_->setEnabled(true);
    pages_->setCurrentIndex(RunPage);

    QPointer<CalibrationWizard> self(this);
    auto cancelFlag = cancel_;
    acquisition_->runOnDevice([self, channels, cancelFlag](h6xx4::Device &d) {
        try {
            auto image = d.read_offset_image();
            QString serial = QString::fromStdString(d.info().serial);
            post(self, [image, serial](CalibrationWizard *w) { w->showBackup(image, serial); });
            auto results = cal::run(
                d, channels,
                [self](const cal::Progress &p) { post(self, [p](CalibrationWizard *w) { w->showProgress(p); }); },
                *cancelFlag);
            post(self, [results](CalibrationWizard *w) { w->showResults(results); });
        } catch (const std::exception &e) {
            QString message = QString::fromUtf8(e.what());
            post(self, [message](CalibrationWizard *w) { w->showError(message); });
        }
    });
}

void CalibrationWizard::cancel()
{
    if (cancel_)
        *cancel_ = true;
}

void CalibrationWizard::showBackup(const std::vector<uint8_t> &image, const QString &serial)
{
    serial_ = serial;
    stored_ = cal::decode_image(image);
    storedCalibrated_ = stored_.back() == h6xx4::CAL_OFFSET_VALID;
    backupFile_ = backupPath("before-calibration");
    QSaveFile out(backupFile_);
    if (!out.open(QIODevice::WriteOnly) || out.write(reinterpret_cast<const char *>(image.data()), qint64(image.size()))
                                                   != qint64(image.size())
        || !out.commit()) {
        cancel();
        showError(tr("Cannot save the backup %1: %2").arg(backupFile_, out.errorString()));
        return;
    }
    log_->appendPlainText(tr("Stored table saved to %1%2")
                              .arg(QDir::toNativeSeparators(backupFile_),
                                   storedCalibrated_ ? QString() : tr(" (it is not a calibrated table)")));
    runStatus_->setText(tr("Calibrating…"));
}

void CalibrationWizard::showProgress(const cal::Progress &p)
{
    progress_->setValue(p.done);
    log_->appendPlainText(tr("CH%1 %2/div %3/div: code 0 at %4, code 255 at %5")
                              .arg(p.point.channel + 1)
                              .arg(name(h6xx4::VDIV_NAMES[p.point.vdiv]), name(h6xx4::TIMEBASE_NAMES[p.point.timebase]))
                              .arg(p.result.code0)
                              .arg(p.result.code255));
}

void CalibrationWizard::showResults(const std::map<cal::Point, cal::DacPair> &results)
{
    newImage_ = cal::encode_image(cal::store(stored_, results));
    table_->setRowCount(int(results.size()));
    int row = 0;
    for (const auto &[p, dac] : results) {
        const int i = cal::table_index(p.channel, p.vdiv, p.timebase);
        const int old0 = stored_[i] - cal::STORE_BIAS, old255 = stored_[i + 1] - cal::STORE_BIAS;
        const int span = old255 - old0;
        auto shift = [&](int now, int old) {
            return storedCalibrated_ && span > 0 ? QString::number((now - old) * 255.0 / span, 'f', 2)
                                                 : QStringLiteral("–");
        };
        const QString cells[Columns] = {tr("CH%1").arg(p.channel + 1),
                                        name(h6xx4::VDIV_NAMES[p.vdiv]),
                                        name(h6xx4::TIMEBASE_NAMES[p.timebase]),
                                        QString::number(old0),
                                        QString::number(dac.code0),
                                        shift(dac.code0, old0),
                                        QString::number(old255),
                                        QString::number(dac.code255),
                                        shift(dac.code255, old255)};
        for (int c = 0; c < Columns; c++) {
            auto *item = new QTableWidgetItem(cells[c]);
            item->setTextAlignment(c < Stored0 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter);
            table_->setItem(row, c, item);
        }
        row++;
    }
    auto problems = cal::implausible(results, stored_, storedCalibrated_);
    if (problems.empty()) {
        problems_->setText(storedCalibrated_ ? tr("The new values agree with the stored table within %1 screen codes.")
                                                   .arg(cal::MAX_SHIFT_CODES)
                                             : tr("The stored table is not a calibrated one; the new values are "
                                                  "consistent with each other."));
        writeButton_->setEnabled(true);
    } else {
        QStringList lines;
        for (const auto &p : problems)
            lines << QString::fromStdString(p);
        problems_->setText(tr("<b>The results are implausible and cannot be written</b> (are all inputs at 0 V?):<br>")
                           + lines.join("<br>"));
        writeButton_->setEnabled(false);
    }
    pages_->setCurrentIndex(ReviewPage);
}

void CalibrationWizard::showError(const QString &message)
{
    showResult(tr("<b>The calibration stopped:</b> %1<p>The EEPROM was not written.</p>").arg(message.toHtmlEscaped()));
}

void CalibrationWizard::showResult(const QString &text)
{
    result_->setText(text);
    pages_->setCurrentIndex(ResultPage);
}

void CalibrationWizard::saveTable()
{
    QString path = QFileDialog::getSaveFileName(this, tr("Save offset table"), backupPath("calibrated"),
                                                tr("Offset tables (*.bin)"));
    if (path.isEmpty())
        return;
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)
        || out.write(reinterpret_cast<const char *>(newImage_.data()), qint64(newImage_.size()))
               != qint64(newImage_.size())
        || !out.commit())
        QMessageBox::warning(this, tr("Save offset table"), tr("Cannot write %1: %2").arg(path, out.errorString()));
}

void CalibrationWizard::writeTable()
{
    auto answer = QMessageBox::question(
        this, tr("Write the EEPROM"),
        tr("Write the new offset table to the EEPROM of the device %1?\n\nThe table in the device is saved to a file "
           "first, and the write is read back and checked. The table from before the calibration is in\n%2")
            .arg(serial_, QDir::toNativeSeparators(backupFile_)),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer == QMessageBox::Yes)
        write(newImage_, tr("The new table"));
}

void CalibrationWizard::restoreBackup()
{
    QString path = QFileDialog::getOpenFileName(this, tr("Restore offset table"), backupDirectory(),
                                                tr("Offset tables (*.bin)"));
    if (path.isEmpty())
        return;
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Restore offset table"), tr("Cannot read %1: %2").arg(path, in.errorString()));
        return;
    }
    QByteArray bytes = in.readAll();
    std::vector<uint8_t> image(bytes.begin(), bytes.end());
    try {
        if (cal::decode_image(image).back() != h6xx4::CAL_OFFSET_VALID)
            throw h6xx4::CalibrationError("the table does not end with the calibration marker");
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Restore offset table"),
                             tr("%1 is not an offset table: %2").arg(path, QString::fromUtf8(e.what())));
        return;
    }
    auto answer = QMessageBox::question(this, tr("Write the EEPROM"),
                                        tr("Write the offset table from\n%1\nto the EEPROM of the device %2?\n\nThe "
                                           "table in the device is saved to a file first, and the write is read "
                                           "back and checked.")
                                            .arg(QDir::toNativeSeparators(path), serial_),
                                        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer == QMessageBox::Yes)
        write(image, tr("The table from %1").arg(QDir::toNativeSeparators(path)));
}

void CalibrationWizard::write(const std::vector<uint8_t> &image, const QString &what)
{
    const QString before = backupPath("before-write");
    runStatus_->setText(tr("Writing the EEPROM…"));
    cancelButton_->setEnabled(false);
    pages_->setCurrentIndex(RunPage);
    QPointer<CalibrationWizard> self(this);
    acquisition_->runOnDevice([self, image, before, what](h6xx4::Device &d) {
        try {
            d.write_offset_image(image, before.toStdString());
            post(self, [before, what](CalibrationWizard *w) {
                w->showResult(tr("<b>%1 is written to the EEPROM and read back unchanged.</b><p>The table it replaced "
                                 "is saved to %2.</p>")
                                  .arg(what.toHtmlEscaped(), QDir::toNativeSeparators(before).toHtmlEscaped()));
            });
        } catch (const std::exception &e) {
            QString message = QString::fromUtf8(e.what());
            post(self, [message, before](CalibrationWizard *w) {
                w->showResult(tr("<b>Writing the EEPROM failed:</b> %1<p>If %2 exists, it holds the table from "
                                 "before the write; restore it from there.</p>")
                                  .arg(message.toHtmlEscaped(), QDir::toNativeSeparators(before).toHtmlEscaped()));
            });
        }
    });
}
