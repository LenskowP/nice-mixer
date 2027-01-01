#pragma once

#include "audio_backend.h"
#include "config.h"

#include <QThreadPool>
#include <QWidget>
#include <functional>

class QCloseEvent;
class QLabel;
class QHBoxLayout;
class QShowEvent;
class QTimer;
class QVBoxLayout;

class MixerWindow : public QWidget {
public:
    MixerWindow(const QVector<MixerGroup> &groups, AudioBackend &backend);
    ~MixerWindow() override;

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void addChannel(QHBoxLayout *channels, const MixerChannel &channel, AudioBackend &backend, bool temporary = false);
    void addRouteControls(QVBoxLayout *layout, const QString &source, AudioBackend &backend);
    QThreadPool backendPool_;
    QLabel *windowStatus_;
    QTimer *automaticRefreshTimer_;
    QVector<std::function<bool()>> automaticRefreshers_;
    qsizetype nextRefresh_ = 0;
    int pendingReads_ = 0;
    int pendingWrites_ = 0;
};
