// SPDX-License-Identifier: GPL-3.0-or-later
//
// Zero-offset calibration from the UI: backup of the stored table, the
// calibration with progress and cancel, a review of new against stored
// values that refuses implausible results, and the EEPROM write with
// read-back only after an explicit confirmation. A stored backup can be
// written back as well. The device work runs in the acquisition thread.

#pragma once

#include <h6xx4/calibration.h>

#include <QDialog>

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <vector>

class Acquisition;
class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTableWidget;

class CalibrationWizard : public QDialog {
    Q_OBJECT

public:
    CalibrationWizard(Acquisition *acquisition, QWidget *parent = nullptr);
    ~CalibrationWizard() override;

private:
    enum Page { IntroPage, RunPage, ReviewPage, ResultPage };

    void start();
    void cancel();
    void showProgress(const h6xx4::calibration::Progress &p);
    void showBackup(const std::vector<uint8_t> &image, const QString &serial);
    void showResults(const std::map<h6xx4::calibration::Point, h6xx4::calibration::DacPair> &results);
    void showError(const QString &message);
    void saveTable();
    void writeTable();
    void restoreBackup();
    // Writes image to the EEPROM in the acquisition thread, saving the
    // current table first, and shows the outcome.
    void write(const std::vector<uint8_t> &image, const QString &what);
    void showResult(const QString &text);
    QString backupPath(const QString &kind) const;

    Acquisition *acquisition_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    QStackedWidget *pages_;

    std::array<QCheckBox *, h6xx4::CHANNELS> channels_;
    QCheckBox *shorted_;
    QPushButton *startButton_;

    QProgressBar *progress_;
    QLabel *runStatus_;
    QPlainTextEdit *log_;
    QPushButton *cancelButton_;

    QTableWidget *table_;
    QLabel *problems_;
    QPushButton *writeButton_;

    QLabel *result_;

    QString serial_;
    QString backupFile_; // the table as it was before calibrating
    h6xx4::OffsetTable stored_{};
    bool storedCalibrated_ = false;
    std::vector<uint8_t> newImage_;
};
