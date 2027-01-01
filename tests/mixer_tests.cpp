#include "config.h"
#include "mixer_window.h"
#ifdef Q_OS_LINUX
#include "pipewire_backend.h"
#endif

#include <QFile>
#include <QCheckBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QProcess>
#include <QSemaphore>
#include <QSlider>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>
#include <atomic>
#include <cmath>
#include <limits>
#include <algorithm>

class MixerTests : public QObject {
    Q_OBJECT

private slots:
    void configValidation();
    void routingGraphCycleEvaluation();
    void sliderUsesBackend();
    void muteUsesBackend();
    void refreshRetriesFailedRead();
    void automaticRefreshTracksChanges();
    void automaticRefreshDoesNotOverrideEdits();
    void automaticRefreshRotatesChannels();
    void automaticRefreshStopsWhenClosed();
    void slowBackendDoesNotBlockUi();
    void pendingWritePreventsClose();
    void pendingMutePreventsClose();
    void createVirtualSinkUi();
#ifdef Q_OS_LINUX
    void invalidVolumes();
    void livePipeWireRead();
    void livePipeWireWindow();
    void isolatedPipeWireWrite();
    void isolatedMissingServer();
    void isolatedRoutingGraphSnapshot();
    void isolatedDuplicateNodes();
    void isolatedVirtualSinkLifecycle();
#endif
};

void MixerTests::configValidation()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath("mixer.json");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(R"({"groups":[{"name":"Mix","channels":[{"name":"mix","label":"Master"}]}]})");
    file.close();
    QString error;
    const auto config = loadConfig(path, error);
    QVERIFY2(config.has_value(), qPrintable(error));
    QCOMPARE(config->at(0).channels.at(0).name, "mix");

    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(R"({"groups":[{"name":"Mix","channels":[{"name":"mix","label":"A"},{"name":"mix","label":"B"}]}]})");
    file.close();
    QVERIFY(!loadConfig(path, error));
    QVERIFY(error.contains("Duplicate"));
    QVERIFY(!loadConfig(directory.filePath("missing"), error));
    QVERIFY(error.contains("Cannot open"));
}

void MixerTests::routingGraphCycleEvaluation()
{
    RoutingGraph graph;
    graph.nodes = {{1, "virtual", "Audio/Sink"}, {2, "output", "Audio/Sink"},
                   {3, "monitor", "Stream/Output/Audio"}};
    graph.links = {{10, 2, 3}, {11, 3, 1}};
    graph.complete = true;

    QCOMPARE(evaluatePotentialEdge(graph, 1, 2), RoutingCycleResult::Cycle);
    QCOMPARE(evaluatePotentialEdge(graph, 2, 1), RoutingCycleResult::NoVisibleCycle);
    QCOMPARE(evaluatePotentialEdge(graph, 1, 1), RoutingCycleResult::Cycle);
    QCOMPARE(evaluatePotentialEdge(graph, 99, 2), RoutingCycleResult::Indeterminate);

    graph.complete = false;
    QCOMPARE(evaluatePotentialEdge(graph, 2, 1), RoutingCycleResult::Indeterminate);
    graph.complete = true;
    graph.links.push_back({12, std::nullopt, 1});
    QCOMPARE(evaluatePotentialEdge(graph, 2, 1), RoutingCycleResult::Indeterminate);
    graph.links.pop_back();
    graph.nodes.push_back({1, "duplicate", "Audio/Sink"});
    QCOMPARE(evaluatePotentialEdge(graph, 2, 1), RoutingCycleResult::Indeterminate);
}

void MixerTests::sliderUsesBackend()
{
    struct FakeBackend : AudioBackend {
        std::atomic_int writes{0};
        std::optional<ChannelState> state(const QString &, QString &) override { return ChannelState{0.75, false}; }
        bool setVolume(const QString &, double value, QString &error) override {
            ++writes;
            if (value == 0.5) {
                error = "set failed";
                return false;
            }
            return true;
        }
        bool setMuted(const QString &, bool, QString &) override { return true; }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    auto *slider = window.findChild<QSlider *>();
    QVERIFY(slider);
    auto *refresh = window.findChild<QPushButton *>("refreshChannel");
    QVERIFY(refresh);
    QTRY_VERIFY(slider->isEnabled());
    QCOMPARE(slider->value(), 75);
    QCOMPARE(backend.writes.load(), 0);
    slider->setValue(60);
    QTRY_VERIFY(slider->isEnabled());
    QCOMPARE(backend.writes.load(), 1);
    slider->setValue(50);
    QTRY_VERIFY(refresh->isEnabled());
    QCOMPARE(backend.writes.load(), 2);
    QVERIFY(!slider->isEnabled());
    bool foundError = false;
    for (auto *label : window.findChildren<QLabel *>()) {
        foundError = foundError || label->text() == "set failed";
    }
    QVERIFY(foundError);
}

void MixerTests::muteUsesBackend()
{
    struct FakeBackend : AudioBackend {
        std::atomic_int writes{0};
        std::optional<ChannelState> state(const QString &, QString &) override {
            return ChannelState{0.75, true};
        }
        bool setVolume(const QString &, double, QString &) override { return true; }
        bool setMuted(const QString &, bool muted, QString &error) override {
            ++writes;
            if (muted) {
                error = "mute failed";
                return false;
            }
            return true;
        }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    auto *mute = window.findChild<QCheckBox *>();
    auto *slider = window.findChild<QSlider *>();
    auto *refresh = window.findChild<QPushButton *>("refreshChannel");
    QVERIFY(mute && slider && refresh);
    QTRY_VERIFY(mute->isEnabled());
    QVERIFY(mute->isChecked());
    QCOMPARE(backend.writes.load(), 0);
    mute->click();
    QTRY_VERIFY(mute->isEnabled());
    QVERIFY(!mute->isChecked());
    QCOMPARE(backend.writes.load(), 1);
    mute->click();
    QTRY_VERIFY(refresh->isEnabled());
    QVERIFY(!mute->isEnabled());
    QVERIFY(!slider->isEnabled());
    QVERIFY(!mute->isChecked());
    QCOMPARE(backend.writes.load(), 2);
    bool foundError = false;
    for (auto *label : window.findChildren<QLabel *>()) {
        foundError = foundError || label->text() == "mute failed";
    }
    QVERIFY(foundError);
    refresh->click();
    QTRY_VERIFY(mute->isEnabled());
    QVERIFY(mute->isChecked());
    QCOMPARE(backend.writes.load(), 2);
}

void MixerTests::slowBackendDoesNotBlockUi()
{
    struct SlowBackend : AudioBackend {
        std::atomic_bool entered{false};
        QSemaphore gate;
        std::optional<ChannelState> state(const QString &, QString &error) override {
            entered = true;
            if (!gate.tryAcquire(1, 3000)) {
                error = "test timed out";
                return std::nullopt;
            }
            return ChannelState{0.3, false};
        }
        bool setVolume(const QString &, double, QString &) override { return true; }
        bool setMuted(const QString &, bool, QString &) override { return true; }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    auto *slider = window.findChild<QSlider *>();
    QVERIFY(slider);
    QTRY_VERIFY_WITH_TIMEOUT(backend.entered.load(), 1000);
    QVERIFY(!slider->isEnabled());
    bool timerFired = false;
    QTimer::singleShot(0, &window, [&] {
        timerFired = true;
        backend.gate.release();
    });
    QTRY_VERIFY_WITH_TIMEOUT(timerFired, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(slider->isEnabled(), 1000);
    QCOMPARE(slider->value(), 30);
}

void MixerTests::refreshRetriesFailedRead()
{
    struct RetryBackend : AudioBackend {
        int reads = 0;
        std::optional<ChannelState> state(const QString &, QString &error) override {
            if (++reads == 1) {
                error = "node unavailable";
                return std::nullopt;
            }
            return ChannelState{0.4, false};
        }
        bool setVolume(const QString &, double, QString &) override { return true; }
        bool setMuted(const QString &, bool, QString &) override { return true; }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    auto *slider = window.findChild<QSlider *>();
    auto *refresh = window.findChild<QPushButton *>("refreshChannel");
    QVERIFY(slider);
    QVERIFY(refresh);
    QTRY_VERIFY(refresh->isEnabled());
    QVERIFY(!slider->isEnabled());
    refresh->click();
    QTRY_VERIFY(slider->isEnabled());
    QCOMPARE(slider->value(), 40);
}

void MixerTests::automaticRefreshTracksChanges()
{
    struct FakeBackend : AudioBackend {
        std::atomic_int volume{40};
        std::atomic_bool muted{false};
        std::atomic_bool available{true};
        std::atomic_int writes{0};
        std::optional<ChannelState> state(const QString &, QString &error) override {
            if (!available.load()) {
                error = "node unavailable";
                return std::nullopt;
            }
            return ChannelState{volume.load() / 100.0, muted.load()};
        }
        bool setVolume(const QString &, double, QString &) override { ++writes; return true; }
        bool setMuted(const QString &, bool, QString &) override { ++writes; return true; }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    auto *slider = window.findChild<QSlider *>();
    auto *mute = window.findChild<QCheckBox *>();
    auto *refresh = window.findChild<QPushButton *>("refreshChannel");
    auto *timer = window.findChild<QTimer *>("automaticRefreshTimer");
    QVERIFY(slider && mute && refresh && timer);
    QVERIFY(timer->isActive());
    QTRY_VERIFY(slider->isEnabled());
    QCOMPARE(slider->value(), 40);
    backend.volume = 85;
    backend.muted = true;
    timer->start(10);
    QTRY_COMPARE(slider->value(), 85);
    timer->stop();
    refresh->click();
    QTRY_VERIFY(refresh->isEnabled());
    QVERIFY(mute->isChecked());
    QCOMPARE(backend.writes.load(), 0);

    backend.available = false;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QTRY_VERIFY(!slider->isEnabled());
    QVERIFY(!mute->isEnabled());
    backend.available = true;
    backend.volume = 55;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QTRY_VERIFY(slider->isEnabled());
    QCOMPARE(slider->value(), 55);
    QCOMPARE(backend.writes.load(), 0);
}

void MixerTests::automaticRefreshDoesNotOverrideEdits()
{
    struct SlowBackend : AudioBackend {
        std::atomic_int reads{0};
        std::atomic_int writes{0};
        QSemaphore gate;
        std::optional<ChannelState> state(const QString &, QString &error) override {
            if (++reads == 2 && !gate.tryAcquire(1, 3000)) {
                error = "test timed out";
                return std::nullopt;
            }
            return ChannelState{0.4, false};
        }
        bool setVolume(const QString &, double, QString &) override { ++writes; return true; }
        bool setMuted(const QString &, bool, QString &) override { ++writes; return true; }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    auto *slider = window.findChild<QSlider *>();
    auto *timer = window.findChild<QTimer *>("automaticRefreshTimer");
    QVERIFY(slider && timer);
    QTRY_VERIFY(slider->isEnabled());
    slider->setSliderDown(true);
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(backend.reads.load(), 1);
    slider->setSliderDown(false);
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QTRY_COMPARE(backend.reads.load(), 2);
    QVERIFY(slider->isEnabled());
    for (int i = 0; i < 5; ++i) {
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    }
    slider->setValue(70);
    backend.gate.release();
    QTRY_VERIFY(slider->isEnabled());
    QCOMPARE(slider->value(), 70);
    QCOMPARE(backend.writes.load(), 1);
    QCOMPARE(backend.reads.load(), 2);
}

void MixerTests::automaticRefreshRotatesChannels()
{
    struct FakeBackend : AudioBackend {
        std::atomic_int firstReads{0};
        std::atomic_int secondReads{0};
        std::optional<ChannelState> state(const QString &name, QString &) override {
            if (name == "first") {
                ++firstReads;
            } else {
                ++secondReads;
            }
            return ChannelState{0.5, false};
        }
        bool setVolume(const QString &, double, QString &) override { return true; }
        bool setMuted(const QString &, bool, QString &) override { return true; }
    } backend;

    MixerWindow window({{"Mix", {{"first", "First"}, {"second", "Second"}}}}, backend);
    auto *timer = window.findChild<QTimer *>("automaticRefreshTimer");
    auto sliders = window.findChildren<QSlider *>();
    QVERIFY(timer);
    QCOMPARE(sliders.size(), 2);
    QTRY_VERIFY(sliders.at(0)->isEnabled() && sliders.at(1)->isEnabled());
    timer->stop();
    // A manual refresh completion serves as a barrier for the background read.
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QTRY_COMPARE(backend.firstReads.load(), 2);
    auto *refresh = window.findChildren<QPushButton *>("refreshChannel").at(0);
    refresh->click();
    QTRY_VERIFY(refresh->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QTRY_COMPARE(backend.secondReads.load(), 2);
    QCOMPARE(backend.firstReads.load(), 3);
}

void MixerTests::automaticRefreshStopsWhenClosed()
{
    struct SlowBackend : AudioBackend {
        std::atomic_int reads{0};
        QSemaphore gate;
        std::optional<ChannelState> state(const QString &, QString &error) override {
            if (++reads == 2 && !gate.tryAcquire(1, 3000)) {
                error = "test timed out";
                return std::nullopt;
            }
            return ChannelState{0.5, false};
        }
        bool setVolume(const QString &, double, QString &) override { return true; }
        bool setMuted(const QString &, bool, QString &) override { return true; }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    window.show();
    auto *slider = window.findChild<QSlider *>();
    auto *timer = window.findChild<QTimer *>("automaticRefreshTimer");
    QVERIFY(slider && timer);
    QTRY_VERIFY(slider->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QTRY_COMPARE(backend.reads.load(), 2);
    QVERIFY(window.close());
    QVERIFY(!timer->isActive());
    backend.gate.release();
    window.show();
    QVERIFY(timer->isActive());
    auto *refresh = window.findChild<QPushButton *>("refreshChannel");
    QVERIFY(refresh);
    refresh->click();
    QTRY_VERIFY(refresh->isEnabled());
    QCOMPARE(backend.reads.load(), 3);
    QVERIFY(window.close());
}

void MixerTests::pendingWritePreventsClose()
{
    struct SlowWriteBackend : AudioBackend {
        std::atomic_bool entered{false};
        std::atomic_int reads{0};
        QSemaphore gate;
        std::optional<ChannelState> state(const QString &, QString &) override {
            ++reads;
            return ChannelState{0.75, false};
        }
        bool setVolume(const QString &, double, QString &error) override {
            entered = true;
            if (!gate.tryAcquire(1, 3000)) {
                error = "test timed out";
                return false;
            }
            return true;
        }
        bool setMuted(const QString &, bool, QString &) override { return true; }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    window.show();
    auto *slider = window.findChild<QSlider *>();
    QVERIFY(slider);
    QTRY_VERIFY(slider->isEnabled());
    slider->setValue(50);
    QTRY_VERIFY_WITH_TIMEOUT(backend.entered.load(), 1000);
    QVERIFY(!window.close());
    QVERIFY(window.isVisible());
    auto *timer = window.findChild<QTimer *>("automaticRefreshTimer");
    QVERIFY(timer);
    for (int i = 0; i < 5; ++i) {
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    }
    backend.gate.release();
    QTRY_VERIFY(slider->isEnabled());
    QCOMPARE(backend.reads.load(), 1);
    QVERIFY(window.close());
}

void MixerTests::pendingMutePreventsClose()
{
    struct SlowMuteBackend : AudioBackend {
        std::atomic_bool entered{false};
        QSemaphore gate;
        std::optional<ChannelState> state(const QString &, QString &) override {
            return ChannelState{0.75, false};
        }
        bool setVolume(const QString &, double, QString &) override { return true; }
        bool setMuted(const QString &, bool, QString &error) override {
            entered = true;
            if (!gate.tryAcquire(1, 3000)) {
                error = "test timed out";
                return false;
            }
            return true;
        }
    } backend;

    MixerWindow window({{"Mix", {{"mix", "Master"}}}}, backend);
    window.show();
    auto *mute = window.findChild<QCheckBox *>();
    QVERIFY(mute);
    QTRY_VERIFY(mute->isEnabled());
    mute->click();
    QTRY_VERIFY_WITH_TIMEOUT(backend.entered.load(), 1000);
    QVERIFY(!window.close());
    QVERIFY(window.isVisible());
    backend.gate.release();
    QTRY_VERIFY(mute->isEnabled());
    QVERIFY(window.close());
}

void MixerTests::createVirtualSinkUi()
{
    struct FakeBackend : AudioBackend {
        std::optional<ChannelState> state(const QString &, QString &) override {
            return ChannelState{0.6, false};
        }
        bool setVolume(const QString &, double, QString &) override { return true; }
        bool setMuted(const QString &, bool, QString &) override { return true; }
        bool createVirtualSink(const QString &name, QString &error) override {
            if (name != "bus") {
                error = "invalid sink";
                return false;
            }
            return true;
        }
    } backend;

    MixerWindow window({{"Mix", {{"existing", "Existing"}}}}, backend);
    auto *name = window.findChild<QLineEdit *>("virtualSinkName");
    auto *create = window.findChild<QPushButton *>("createVirtualSink");
    QVERIFY(name && create);
    name->setText("bad name");
    create->click();
    QTRY_VERIFY(create->isEnabled());
    bool foundError = false;
    for (auto *label : window.findChildren<QLabel *>()) {
        foundError = foundError || label->text() == "invalid sink";
    }
    QVERIFY(foundError);
    QCOMPARE(window.findChildren<QSlider *>().size(), 1);
    name->setText("bus");
    create->click();
    QTRY_COMPARE(window.findChildren<QSlider *>().size(), 2);
    QTRY_VERIFY(window.findChildren<QSlider *>().at(1)->isEnabled());
    QVERIFY(name->text().isEmpty());
}

#ifdef Q_OS_LINUX
void MixerTests::invalidVolumes()
{
    PipeWireBackend backend;
    QString error;
    QVERIFY(!backend.setVolume("mix", std::numeric_limits<double>::quiet_NaN(), error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!backend.setVolume("mix", 1.01, error));
    QVERIFY(!error.isEmpty());
}

void MixerTests::livePipeWireRead()
{
    const auto name = qEnvironmentVariable("NICE_MIXER_TEST_NODE");
    if (name.isEmpty()) {
        QSKIP("Set NICE_MIXER_TEST_NODE to run the read-only PipeWire integration test.");
    }
    PipeWireBackend backend;
    QString error;
    const auto result = backend.state(name, error);
    QVERIFY2(result.has_value(), qPrintable(error));
    QVERIFY(result->volume >= 0);
}

void MixerTests::livePipeWireWindow()
{
    const auto name = qEnvironmentVariable("NICE_MIXER_TEST_NODE");
    if (name.isEmpty()) {
        QSKIP("Set NICE_MIXER_TEST_NODE to run the read-only PipeWire integration test.");
    }
    PipeWireBackend backend;
    MixerWindow window({{"Live", {{name, "Test"}}}}, backend);
    auto *slider = window.findChild<QSlider *>();
    QVERIFY(slider);
    QTRY_VERIFY_WITH_TIMEOUT(slider->isEnabled(), 10000);
}

void MixerTests::isolatedPipeWireWrite()
{
    if (qEnvironmentVariable("NICE_MIXER_ISOLATED_TEST") != "1") {
        QSKIP("Run via the isolated PipeWire test harness.");
    }
    const QString name = "nice_mixer_integration_test_sink";
    PipeWireBackend backend;
    QString error;
    auto state = backend.state(name, error);
    QVERIFY2(state.has_value(), qPrintable(error));
    QVERIFY(!backend.state(name + "_missing", error));
    QVERIFY(error.contains("not found"));
    QVERIFY2(backend.setVolume(name, 0.35, error), qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT((state = backend.state(name, error)).has_value()
                             && std::abs(state->volume - 0.35) < 0.01, 5000);
    QVERIFY2(backend.setVolume(name, 0.8, error), qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT((state = backend.state(name, error)).has_value()
                             && std::abs(state->volume - 0.8) < 0.01, 5000);
    QVERIFY2(backend.setMuted(name, true, error), qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT((state = backend.state(name, error)).has_value()
                             && state->muted && std::abs(state->volume - 0.8) < 0.01, 5000);
    QProcess dump;
    dump.start("pw-dump", {});
    QVERIFY(dump.waitForFinished(5000));
    QCOMPARE(dump.exitCode(), 0);
    int id = -1;
    for (const auto &value : QJsonDocument::fromJson(dump.readAllStandardOutput()).array()) {
        const auto object = value.toObject();
        if (object.value("info").toObject().value("props").toObject()
                .value("node.name").toString() == name) {
            id = object.value("id").toInt(-1);
        }
    }
    QVERIFY(id >= 0);
    QProcess wpctl;
    wpctl.start("wpctl", {"get-volume", QString::number(id)});
    QVERIFY(wpctl.waitForFinished(5000));
    QCOMPARE(wpctl.exitCode(), 0);
    const auto output = wpctl.readAllStandardOutput();
    QVERIFY2(output.contains("Volume: 0.80") && output.contains("[MUTED]"), output.constData());
    QVERIFY2(backend.setVolume(name, 0.45, error), qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT((state = backend.state(name, error)).has_value()
                             && state->muted && std::abs(state->volume - 0.45) < 0.01, 5000);
    QVERIFY2(backend.setMuted(name, false, error), qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT((state = backend.state(name, error)).has_value()
                             && !state->muted && std::abs(state->volume - 0.45) < 0.01, 5000);
}

void MixerTests::isolatedMissingServer()
{
    if (qEnvironmentVariable("NICE_MIXER_ISOLATED_TEST") != "1") {
        QSKIP("Run via the isolated PipeWire test harness.");
    }
    PipeWireBackend backend;
    QString error;
    QVERIFY(!backend.state("nice_mixer_integration_test_sink", error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!backend.createVirtualSink("test", error));
    QVERIFY(!error.isEmpty());
}

void MixerTests::isolatedRoutingGraphSnapshot()
{
    if (qEnvironmentVariable("NICE_MIXER_ISOLATED_TEST") != "1") {
        QSKIP("Run via the isolated PipeWire test harness.");
    }
    PipeWireBackend backend;
    QString error;
    const auto graph = backend.routingGraph(error);
    QVERIFY2(graph.has_value(), qPrintable(error));
    QVERIFY2(graph->complete, qPrintable(graph->issues.join(" ")));
    auto sink = std::find_if(graph->nodes.begin(), graph->nodes.end(), [](const RoutingNode &node) {
        return node.name == "nice_mixer_integration_test_sink";
    });
    QVERIFY(sink != graph->nodes.end());
    QCOMPARE(sink->mediaClass, "Audio/Sink");
    QCOMPARE(evaluatePotentialEdge(*graph, sink->id, sink->id), RoutingCycleResult::Cycle);
    QCOMPARE(evaluatePotentialEdge(*graph, 0xFFFFFFFEu, sink->id), RoutingCycleResult::Indeterminate);
}

void MixerTests::isolatedDuplicateNodes()
{
    if (qEnvironmentVariable("NICE_MIXER_ISOLATED_TEST") != "1") {
        QSKIP("Run via the isolated PipeWire test harness.");
    }
    PipeWireBackend backend;
    QString error;
    QVERIFY(!backend.state("nice_mixer_integration_test_sink", error));
    QVERIFY2(error.contains("More than one"), qPrintable(error));
    QVERIFY(!backend.setVolume("nice_mixer_integration_test_sink", 0.5, error));
    QVERIFY2(error.contains("More than one"), qPrintable(error));
    QVERIFY(!backend.setMuted("nice_mixer_integration_test_sink", true, error));
    QVERIFY2(error.contains("More than one"), qPrintable(error));
}

void MixerTests::isolatedVirtualSinkLifecycle()
{
    if (qEnvironmentVariable("NICE_MIXER_ISOLATED_TEST") != "1") {
        QSKIP("Run via the isolated PipeWire test harness.");
    }
    const QString name = "nice_mixer_temporary_test";
    auto graph = []() -> std::optional<QJsonArray> {
        QProcess dump;
        dump.start("pw-dump", {});
        if (!dump.waitForFinished(5000) || dump.exitCode() != 0) {
            return std::nullopt;
        }
        const auto document = QJsonDocument::fromJson(dump.readAllStandardOutput());
        return document.isArray() ? std::optional<QJsonArray>(document.array()) : std::nullopt;
    };
    auto findNode = [&]() -> std::optional<QJsonObject> {
        const auto snapshot = graph();
        if (!snapshot) {
            return std::nullopt;
        }
        for (const auto &entry : *snapshot) {
            const auto object = entry.toObject();
            if (object.value("info").toObject().value("props").toObject()
                    .value("node.name").toString() == name) {
                return object;
            }
        }
        return QJsonObject{};
    };
    {
        PipeWireBackend backend;
        QString error;
        QVERIFY(!backend.createVirtualSink("invalid name", error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!backend.createVirtualSink("invalid\n", error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!backend.createVirtualSink("nice_mixer_integration_test_sink", error));
        QVERIFY(error.contains("already exists"));
        QVERIFY2(backend.createVirtualSink(name, error), qPrintable(error));
        std::optional<QJsonObject> node;
        QTRY_VERIFY_WITH_TIMEOUT((node = findNode()).has_value() && !node->isEmpty(), 5000);
        const auto props = node->value("info").toObject().value("props").toObject();
        QCOMPARE(props.value("media.class").toString(), "Audio/Sink");
        QVERIFY(props.value("node.virtual").toBool());
        const int id = node->value("id").toInt(-1);
        QVERIFY(id >= 0);
        const auto snapshot = graph();
        QVERIFY(snapshot.has_value());
        for (const auto &entry : *snapshot) {
            const auto object = entry.toObject();
            if (object.value("type").toString() == "PipeWire:Interface:Link") {
                const auto linkProps = object.value("info").toObject().value("props").toObject();
                QVERIFY(linkProps.value("link.output.node").toInt(-1) != id);
            }
        }
        QVERIFY(!backend.createVirtualSink(name, error));
        QVERIFY(error.contains("already"));
        std::optional<ChannelState> state;
        QTRY_VERIFY_WITH_TIMEOUT((state = backend.state(name, error)).has_value(), 5000);
        QProcess playback;
        playback.setStandardInputFile("/dev/zero");
        playback.start("pw-cat", {"--playback", "--raw", "--rate", "48000", "--channels", "2",
                                  "--format", "s16", "--target", name, "-"});
        QVERIFY(playback.waitForStarted(5000));
        QTRY_VERIFY_WITH_TIMEOUT((node = findNode()).has_value()
                                 && node->value("info").toObject().value("state").toString() == "running",
                                 5000);
        QVERIFY2(backend.setVolume(name, 0.4, error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT((state = backend.state(name, error)).has_value()
                                 && std::abs(state->volume - 0.4) < 0.01, 5000);
        playback.terminate();
        QVERIFY(playback.waitForFinished(5000));
    }
    std::optional<QJsonObject> node;
    QTRY_VERIFY_WITH_TIMEOUT((node = findNode()).has_value() && node->isEmpty(), 5000);
}
#endif

QTEST_MAIN(MixerTests)
#include "mixer_tests.moc"
