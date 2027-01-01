#include <wp/wp.h>
#include "pipewire_backend.h"
#include "virtual_sinks.h"
#include <cmath>
#include <memory>
#include <mutex>
#include <utility>

namespace {

class Operation : public std::enable_shared_from_this<Operation> {
public:
    Operation(QString name, std::optional<double> volume, std::optional<bool> muted)
        : name_(std::move(name)), volume_(volume), muted_(muted)
    {
        static std::once_flag initialized;
        std::call_once(initialized, [] { wp_init(WP_INIT_ALL); });
    }

    ~Operation()
    {
        if (core_) {
            g_signal_handlers_disconnect_by_data(core_, this);
        }
        if (manager_) {
            g_signal_handlers_disconnect_by_data(manager_, this);
        }
        if (core_ && wp_core_is_connected(core_)) {
            wp_core_disconnect(core_);
        }
        g_clear_object(&manager_);
        g_clear_object(&mixer_);
        g_clear_object(&core_);
        g_clear_object(&cancel_);
        if (loop_) {
            g_main_loop_unref(loop_);
        }
        if (context_) {
            g_main_context_unref(context_);
        }
    }

    bool run(QString &error)
    {
        context_ = g_main_context_new();
        g_main_context_push_thread_default(context_);
        loop_ = g_main_loop_new(context_, false);
        cancel_ = g_cancellable_new();
        core_ = wp_core_new(context_, nullptr, nullptr);
        manager_ = wp_object_manager_new();
        wp_object_manager_add_interest(manager_, WP_TYPE_NODE, nullptr);
        wp_object_manager_request_object_features(manager_, WP_TYPE_NODE,
                                                  WP_PIPEWIRE_OBJECT_FEATURES_MINIMAL);
        g_signal_connect(manager_, "installed", G_CALLBACK(installed), this);
        g_signal_connect(core_, "disconnected", G_CALLBACK(disconnected), this);

        GSource *timeout = g_timeout_source_new_seconds(8);
        g_source_set_callback(timeout, timedOut, this, nullptr);
        g_source_attach(timeout, context_);
        wp_core_load_component(core_, "libwireplumber-module-mixer-api", "module",
                               nullptr, nullptr, cancel_, componentLoaded,
                               new std::weak_ptr<Operation>(shared_from_this()));
        if (!wp_core_connect(core_)) {
            fail("Could not connect to PipeWire.");
        } else {
            g_main_loop_run(loop_);
        }
        g_source_destroy(timeout);
        g_source_unref(timeout);
        g_cancellable_cancel(cancel_);
        while (g_main_context_pending(context_)) {
            g_main_context_iteration(context_, false);
        }
        g_main_context_pop_thread_default(context_);
        error = error_;
        return completed_;
    }

    std::optional<ChannelState> state() const { return state_; }

private:
    void fail(const QString &message)
    {
        if (error_.isEmpty()) {
            error_ = message;
        }
        g_main_loop_quit(loop_);
    }

    static gboolean timedOut(gpointer data)
    {
        auto *self = static_cast<Operation *>(data);
        self->fail(self->volume_ || self->muted_ ? "WirePlumber timed out; the change may still be applied."
                                   : "WirePlumber operation timed out.");
        return G_SOURCE_REMOVE;
    }

    static void disconnected(WpCore *, gpointer data)
    {
        static_cast<Operation *>(data)->fail("Disconnected from PipeWire.");
    }

    static void componentLoaded(GObject *source, GAsyncResult *result, gpointer data)
    {
        std::unique_ptr<std::weak_ptr<Operation>> holder(
            static_cast<std::weak_ptr<Operation> *>(data));
        const auto self = holder->lock();
        GError *error = nullptr;
        const bool ok = wp_core_load_component_finish(WP_CORE(source), result, &error);
        if (!self || !self->error_.isEmpty()) {
            g_clear_error(&error);
            return;
        }
        if (!ok) {
            self->fail(QString("Could not load WirePlumber mixer: %1")
                           .arg(error ? QString::fromUtf8(error->message) : "unknown error"));
            g_clear_error(&error);
            return;
        }
        self->mixer_ = wp_plugin_find(self->core_, "mixer-api");
        if (!self->mixer_) {
            self->fail("WirePlumber mixer API is unavailable.");
            return;
        }
        // wpctl exposes cubic volume, not the underlying linear gain.
        g_object_set(self->mixer_, "scale", 1, nullptr);
        wp_core_install_object_manager(self->core_, self->manager_);
    }

    static void installed(WpObjectManager *, gpointer data)
    {
        auto *self = static_cast<Operation *>(data);
        guint32 id = 0;
        bool found = false;
        WpIterator *iterator = wp_object_manager_new_iterator(self->manager_);
        GValue item = G_VALUE_INIT;
        while (wp_iterator_next(iterator, &item)) {
            auto *node = WP_PIPEWIRE_OBJECT(g_value_get_object(&item));
            const char *name = wp_pipewire_object_get_property(node, "node.name");
            const char *mediaClass = wp_pipewire_object_get_property(node, "media.class");
            if (name && self->name_ == QString::fromUtf8(name) && mediaClass
                && (g_str_equal(mediaClass, "Audio/Sink") || g_str_equal(mediaClass, "Audio/Source"))) {
                if (found) {
                    g_value_unset(&item);
                    wp_iterator_unref(iterator);
                    self->fail(QString("More than one audio node is named %1.").arg(self->name_));
                    return;
                }
                found = true;
                id = wp_proxy_get_bound_id(WP_PROXY(node));
            }
            g_value_unset(&item);
        }
        wp_iterator_unref(iterator);
        if (!found) {
            self->fail(QString("Audio node not found: %1").arg(self->name_));
            return;
        }

        if (self->volume_ || self->muted_) {
            GVariant *current = nullptr;
            g_signal_emit_by_name(self->mixer_, "get-volume", id, &current);
            GVariant *channels = self->volume_ && current
                ? g_variant_lookup_value(current, "channelVolumes", G_VARIANT_TYPE_VARDICT)
                : nullptr;
            gboolean currentMute = false;
            const bool canSet = self->volume_
                ? channels && g_variant_n_children(channels) > 0
                : current && g_variant_lookup(current, "mute", "b", &currentMute);
            if (channels) {
                g_variant_unref(channels);
            }
            if (current) {
                g_variant_unref(current);
            }
            if (!canSet) {
                self->fail(QString("Node %1 does not expose %2 controls.")
                               .arg(self->name_, self->volume_ ? "channel volume" : "mute"));
                return;
            }
            GVariantBuilder builder;
            g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
            if (self->volume_) {
                g_variant_builder_add(&builder, "{sv}", "volume",
                                      g_variant_new_double(*self->volume_));
            } else {
                g_variant_builder_add(&builder, "{sv}", "mute",
                                      g_variant_new_boolean(*self->muted_));
            }
            GVariant *parameters = g_variant_ref_sink(g_variant_builder_end(&builder));
            gboolean success = false;
            g_signal_emit_by_name(self->mixer_, "set-volume", id, parameters, &success);
            g_variant_unref(parameters);
            if (!success) {
                self->fail(QString("Node %1 does not support the requested control.").arg(self->name_));
                return;
            }
            auto *callback = new std::weak_ptr<Operation>(self->shared_from_this());
            if (!wp_core_sync(self->core_, self->cancel_, syncFinished, callback)) {
                delete callback;
                self->fail("Could not synchronize change with PipeWire.");
            }
            return;
        }

        self->state_ = self->readState(id);
        if (!self->state_) {
            self->fail(QString("Node %1 does not report valid volume and mute state.").arg(self->name_));
            return;
        }
        self->completed_ = true;
        g_main_loop_quit(self->loop_);
    }

    std::optional<ChannelState> readState(guint32 id)
    {
        GVariant *properties = nullptr;
        g_signal_emit_by_name(mixer_, "get-volume", id, &properties);
        double volume = 0;
        gboolean muted = false;
        const bool valid = properties && g_variant_lookup(properties, "volume", "d", &volume)
            && g_variant_lookup(properties, "mute", "b", &muted)
            && std::isfinite(volume) && volume >= 0;
        if (properties) {
            g_variant_unref(properties);
        }
        if (!valid) {
            return std::nullopt;
        }
        return ChannelState{volume, static_cast<bool>(muted)};
    }

    static void syncFinished(GObject *source, GAsyncResult *result, gpointer data)
    {
        std::unique_ptr<std::weak_ptr<Operation>> holder(
            static_cast<std::weak_ptr<Operation> *>(data));
        const auto self = holder->lock();
        GError *error = nullptr;
        const bool ok = wp_core_sync_finish(WP_CORE(source), result, &error);
        if (self && self->error_.isEmpty()) {
            if (ok) {
                self->completed_ = true;
                g_main_loop_quit(self->loop_);
            } else {
                self->fail(QString("Could not synchronize change: %1")
                               .arg(error ? QString::fromUtf8(error->message) : "unknown error"));
            }
        }
        g_clear_error(&error);
    }

    QString name_;
    std::optional<double> volume_;
    std::optional<bool> muted_;
    std::optional<ChannelState> state_;
    bool completed_ = false;
    QString error_;
    GMainContext *context_ = nullptr;
    GMainLoop *loop_ = nullptr;
    GCancellable *cancel_ = nullptr;
    WpCore *core_ = nullptr;
    WpObjectManager *manager_ = nullptr;
    WpPlugin *mixer_ = nullptr;
};
}

PipeWireBackend::PipeWireBackend() : virtualSinks_(std::make_unique<VirtualSinks>()) {}
PipeWireBackend::~PipeWireBackend() = default;

std::optional<ChannelState> PipeWireBackend::state(const QString &name, QString &error)
{
    error.clear();
    auto operation = std::make_shared<Operation>(name, std::nullopt, std::nullopt);
    return operation->run(error) ? operation->state() : std::nullopt;
}

bool PipeWireBackend::setVolume(const QString &name, double volume, QString &error)
{
    error.clear();
    if (!std::isfinite(volume) || volume < 0 || volume > 1) {
        error = "Volume must be between 0 and 1.";
        return false;
    }
    return std::make_shared<Operation>(name, volume, std::nullopt)->run(error);
}

bool PipeWireBackend::setMuted(const QString &name, bool muted, QString &error)
{
    error.clear();
    return std::make_shared<Operation>(name, std::nullopt, muted)->run(error);
}

bool PipeWireBackend::createVirtualSink(const QString &name, QString &error)
{
    return virtualSinks_->create(name, error);
}

std::optional<QVector<PlaybackSink>> PipeWireBackend::playbackSinks(QString &error)
{
    return virtualSinks_->playbackSinks(error);
}

bool PipeWireBackend::connectOutput(const QString &source, const PlaybackSink &destination, QString &error)
{
    return virtualSinks_->connectOutput(source, destination, error);
}

bool PipeWireBackend::disconnectOutput(const QString &source, QString &error)
{
    return virtualSinks_->disconnectOutput(source, error);
}

std::optional<QString> PipeWireBackend::outputRoute(const QString &source, QString &error)
{
    return virtualSinks_->outputRoute(source, error);
}
