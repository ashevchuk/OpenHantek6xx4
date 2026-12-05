// SPDX-License-Identifier: GPL-3.0-or-later
//
// Protocol decoding: the settings (protocol, its channels, options and the
// logic thresholds) and the table of the annotations of the frame on screen.

#pragma once

#include <decode/decoder.h>

#include <QDockWidget>

#include <string>
#include <vector>

#include <h6xx4/protocol.h>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QTableWidget;
class SettingsModel;

class DecodeDock : public QDockWidget {
    Q_OBJECT

public:
    DecodeDock(SettingsModel *model, QWidget *parent = nullptr);

private:
    void updateFromModel();
    // The rows of the protocol's channels and options.
    void buildProtocolRows(const decode::Protocol *protocol);

    // A decoder channel: the scope channel it reads and that channel's threshold.
    struct ChannelRow {
        std::string id;
        QWidget *row;
        QComboBox *channel;
        QDoubleSpinBox *threshold;
    };

    SettingsModel *model_;
    QFormLayout *layout_;
    QComboBox *protocol_;
    std::vector<ChannelRow> channelRows_; // built for builtFor_
    std::vector<QWidget *> optionFields_;
    std::string builtFor_ = "-"; // none yet
};

class DecodedDock : public QDockWidget {
    Q_OBJECT

public:
    DecodedDock(QWidget *parent = nullptr);

    // triggerIndex: the sample at t = 0.
    void showAnnotations(const std::vector<std::string> &rows, const std::vector<decode::Annotation> &annotations,
                         double sampleRate, double triggerIndex);

private:
    void fill();

    QComboBox *row_;
    QLabel *count_;
    QTableWidget *table_;
    std::vector<std::string> rows_;
    std::vector<decode::Annotation> annotations_;
    double sampleRate_ = 0;
    double triggerIndex_ = 0;
};
