#include "mixer_window.h"

#include <QCloseEvent>
#include <QCheckBox>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <memory>

namespace {
struct StateResult {
    std::optional<ChannelState> state;
    QString error;
};

struct SetVolumeResult {
    bool success;
    QString error;
};
}

MixerWindow::MixerWindow(const QVector<MixerGroup> &groups, AudioBackend &backend)
{
    setWindowTitle("Nice Mixer");
    resize(700, 400);
    backendPool_.setMaxThreadCount(1);
    automaticRefreshTimer_ = new QTimer(this);
    automaticRefreshTimer_->setObjectName("automaticRefreshTimer");
    automaticRefreshTimer_->setInterval(2000);
    connect(automaticRefreshTimer_, &QTimer::timeout, this, [this] {
        // Only one background read can be queued, and writes always take priority.
        if (pendingReads_ != 0 || pendingWrites_ != 0 || automaticRefreshers_.isEmpty()) {
            return;
        }
        for (qsizetype i = 0; i < automaticRefreshers_.size(); ++i) {
            const auto index = nextRefresh_;
            nextRefresh_ = (nextRefresh_ + 1) % automaticRefreshers_.size();
            if (automaticRefreshers_.at(index)()) {
                break;
            }
        }
    });
    auto *root = new QVBoxLayout(this);
    auto *groupLayout = new QHBoxLayout;
    root->addLayout(groupLayout);
    windowStatus_ = new QLabel;
    root->addWidget(windowStatus_);

    for (const auto &group : groups) {
        auto *groupBox = new QGroupBox(group.name);
        auto *channels = new QHBoxLayout(groupBox);
        groupLayout->addWidget(groupBox);
        for (const auto &channel : group.channels) {
            addChannel(channels, channel, backend);
        }
    }

    auto *virtualGroup = new QGroupBox("Temporary sinks");
    auto *virtualChannels = new QHBoxLayout(virtualGroup);
    groupLayout->addWidget(virtualGroup);
    auto *createLayout = new QHBoxLayout;
    auto *name = new QLineEdit;
    name->setObjectName("virtualSinkName");
    name->setPlaceholderText("Virtual sink name");
    auto *create = new QPushButton("Create temporary sink");
    create->setObjectName("createVirtualSink");
    createLayout->addWidget(name);
    createLayout->addWidget(create);
    root->addLayout(createLayout);
    auto *virtualNote = new QLabel(
        "Temporary sinks are not connected to an output; the system may choose one as its default.");
    virtualNote->setWordWrap(true);
    root->addWidget(virtualNote);
    connect(create, &QPushButton::clicked, this, [this, name, create, virtualChannels, &backend] {
        const QString nodeName = name->text().trimmed();
        name->setEnabled(false);
        create->setEnabled(false);
        windowStatus_->setText("Creating temporary sink...");
        ++pendingWrites_;
        auto *watcher = new QFutureWatcher<SetVolumeResult>(this);
        connect(watcher, &QFutureWatcher<SetVolumeResult>::finished, this,
                [this, watcher, name, create, virtualChannels, &backend, nodeName] {
            const auto result = watcher->result();
            watcher->deleteLater();
            --pendingWrites_;
            name->setEnabled(true);
            create->setEnabled(true);
            if (!result.success) {
                windowStatus_->setText(result.error);
                return;
            }
            windowStatus_->setText("Created temporary sink; it is not connected to an output.");
            name->clear();
            addChannel(virtualChannels, {nodeName, nodeName}, backend);
        });
        watcher->setFuture(QtConcurrent::run(&backendPool_, [&backend, nodeName] {
            SetVolumeResult result;
            result.success = backend.createVirtualSink(nodeName, result.error);
            return result;
        }));
    });
    automaticRefreshTimer_->start();
}

void MixerWindow::addChannel(QHBoxLayout *channels, const MixerChannel &channel, AudioBackend &backend)
{
            auto *layout = new QVBoxLayout;
            auto *slider = new QSlider(Qt::Vertical);
            auto *valueLabel = new QLabel;
            auto *status = new QLabel;
            auto *mute = new QCheckBox("Mute");
            auto *refresh = new QPushButton("Refresh");
            refresh->setObjectName("refreshChannel");
            slider->setRange(0, 100);
            slider->setTracking(false);
            slider->setEnabled(false);
            mute->setEnabled(false);
            slider->setToolTip(channel.name);
            valueLabel->setAlignment(Qt::AlignCenter);
            status->setWordWrap(true);
            layout->addWidget(slider, 1, Qt::AlignHCenter);
            layout->addWidget(valueLabel);
            layout->addWidget(new QLabel(channel.label), 0, Qt::AlignHCenter);
            layout->addWidget(mute);
            layout->addWidget(status);
            layout->addWidget(refresh);
            channels->addLayout(layout);

            const auto revision = std::make_shared<quint64>(0);
            auto applyState = [slider, valueLabel, status, mute](const StateResult &result) {
                if (!result.state) {
                    slider->setEnabled(false);
                    mute->setEnabled(false);
                    valueLabel->setText("--");
                    status->setText(result.error);
                    return;
                }
                const QSignalBlocker blocker(slider);
                const QSignalBlocker muteBlocker(mute);
                slider->setValue(static_cast<int>(std::lround(std::min(result.state->volume, 1.0) * 100)));
                mute->setChecked(result.state->muted);
                valueLabel->setText(QString::number(result.state->volume * 100, 'f', 0) + "%");
                status->setText(result.state->volume > 1.0 ? "Above 100%; slider limited to 100%." : QString());
                slider->setEnabled(true);
                mute->setEnabled(true);
            };
            auto refreshVolume = [this, slider, valueLabel, status, mute, refresh, revision, applyState,
                                  &backend, name = channel.name] {
                ++*revision;
                ++pendingReads_;
                slider->setEnabled(false);
                mute->setEnabled(false);
                refresh->setEnabled(false);
                valueLabel->setText("--");
                status->setText("Loading...");
                auto *watcher = new QFutureWatcher<StateResult>(this);
                connect(watcher, &QFutureWatcher<StateResult>::finished, this,
                        [this, watcher, refresh, applyState] {
                    const auto result = watcher->result();
                    watcher->deleteLater();
                    --pendingReads_;
                    refresh->setEnabled(true);
                    applyState(result);
                });
                watcher->setFuture(QtConcurrent::run(&backendPool_, [&backend, name] {
                    StateResult result;
                    result.state = backend.state(name, result.error);
                    return result;
                }));
            };
            automaticRefreshers_.append([this, slider, revision, applyState, &backend, name = channel.name] {
                if (slider->isSliderDown()) {
                    return false;
                }
                ++pendingReads_;
                const auto readRevision = *revision;
                auto *watcher = new QFutureWatcher<StateResult>(this);
                connect(watcher, &QFutureWatcher<StateResult>::finished, this,
                        [this, watcher, slider, revision, readRevision, applyState] {
                    const auto result = watcher->result();
                    watcher->deleteLater();
                    --pendingReads_;
                    // A read started before an edit or explicit refresh is no longer authoritative.
                    if (*revision == readRevision && !slider->isSliderDown()) {
                        applyState(result);
                    }
                });
                watcher->setFuture(QtConcurrent::run(&backendPool_, [&backend, name] {
                    StateResult result;
                    result.state = backend.state(name, result.error);
                    return result;
                }));
                return true;
            });
            connect(slider, &QSlider::sliderPressed, this, [revision] { ++*revision; });
            connect(refresh, &QPushButton::clicked, this, refreshVolume);
            connect(slider, &QSlider::valueChanged, this,
                    [this, slider, valueLabel, status, mute, refresh, revision, &backend, name = channel.name](int value) {
                ++*revision;
                slider->setEnabled(false);
                mute->setEnabled(false);
                refresh->setEnabled(false);
                status->setText("Setting volume...");
                ++pendingWrites_;
                auto *watcher = new QFutureWatcher<SetVolumeResult>(this);
                connect(watcher, &QFutureWatcher<SetVolumeResult>::finished, this,
                        [this, watcher, slider, valueLabel, status, mute, refresh, value] {
                    const auto result = watcher->result();
                    watcher->deleteLater();
                    --pendingWrites_;
                    if (pendingWrites_ == 0) {
                        windowStatus_->clear();
                    }
                    refresh->setEnabled(true);
                    if (!result.success) {
                        valueLabel->setText("--");
                        status->setText(result.error);
                        return;
                    }
                    valueLabel->setText(QString::number(value) + "%");
                    status->clear();
                    slider->setEnabled(true);
                    mute->setEnabled(true);
                });
                watcher->setFuture(QtConcurrent::run(&backendPool_, [&backend, name, value] {
                    SetVolumeResult result;
                    result.success = backend.setVolume(name, value / 100.0, result.error);
                    return result;
                }));
            });
            connect(mute, &QCheckBox::toggled, this,
                    [this, slider, mute, status, refresh, revision, &backend, name = channel.name](bool muted) {
                ++*revision;
                const QString previousStatus = status->text();
                slider->setEnabled(false);
                mute->setEnabled(false);
                refresh->setEnabled(false);
                status->setText("Setting mute...");
                ++pendingWrites_;
                auto *watcher = new QFutureWatcher<SetVolumeResult>(this);
                connect(watcher, &QFutureWatcher<SetVolumeResult>::finished, this,
                        [this, watcher, slider, mute, status, refresh, muted, previousStatus] {
                    const auto result = watcher->result();
                    watcher->deleteLater();
                    --pendingWrites_;
                    if (pendingWrites_ == 0) {
                        windowStatus_->clear();
                    }
                    refresh->setEnabled(true);
                    if (!result.success) {
                        const QSignalBlocker blocker(mute);
                        mute->setChecked(!muted);
                        status->setText(result.error);
                        return;
                    }
                    status->setText(previousStatus);
                    slider->setEnabled(true);
                    mute->setEnabled(true);
                });
                watcher->setFuture(QtConcurrent::run(&backendPool_, [&backend, name, muted] {
                    SetVolumeResult result;
                    result.success = backend.setMuted(name, muted, result.error);
                    return result;
                }));
            });
            refreshVolume();
}

MixerWindow::~MixerWindow()
{
    automaticRefreshTimer_->stop();
    backendPool_.clear();
    backendPool_.waitForDone();
}

void MixerWindow::closeEvent(QCloseEvent *event)
{
    if (pendingWrites_ != 0) {
        windowStatus_->setText("Please wait for audio changes to finish before closing.");
        event->ignore();
        return;
    }
    automaticRefreshTimer_->stop();
    QWidget::closeEvent(event);
}

void MixerWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    automaticRefreshTimer_->start();
}
