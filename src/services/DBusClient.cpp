#include "services/WipeJobVariant.hpp"
#include "services/WipePlanVariant.hpp"
/**
 * @file DBusClient.cpp
 * @brief Implementation of D-Bus client for storage-wiper-helper
 */

#include "services/DBusClient.hpp"
#include "services/DBusSignatures.hpp"
#include "util/Logger.hpp"

#include <format>
#include <future>

namespace {
constexpr auto DBUS_NAME = dbus_protocol::INTERFACE;
constexpr auto DBUS_PATH = dbus_protocol::PATH;
constexpr auto DBUS_INTERFACE = dbus_protocol::INTERFACE;
constexpr auto DBUS_TIMEOUT_MS = 30'000;  // 30 second timeout for polkit dialogs

auto fallback_algorithm_name(WipeAlgorithm algo) -> std::string {
    switch (algo) {
        case WipeAlgorithm::ZERO_FILL:
            return "Zero Fill";
        case WipeAlgorithm::RANDOM_FILL:
            return "Random Data";
        case WipeAlgorithm::DOD_5220_22_M:
            return "DoD 5220.22-M";
        case WipeAlgorithm::GUTMANN:
            return "Gutmann";
        case WipeAlgorithm::SCHNEIER:
            return "Schneier Method";
        case WipeAlgorithm::VSITR:
            return "VSITR";
        case WipeAlgorithm::GOST_R_50739_95:
            return "GOST R 50739-95";
        case WipeAlgorithm::ATA_SECURE_ERASE:
            return "Hardware Secure Erase";
    }
    return "Unknown";
}

auto fallback_algorithm_description(WipeAlgorithm algo) -> std::string {
    switch (algo) {
        case WipeAlgorithm::ZERO_FILL:
            return "Single pass overwrite with zeros";
        case WipeAlgorithm::RANDOM_FILL:
            return "Single pass overwrite with random data";
        case WipeAlgorithm::DOD_5220_22_M:
            return "US Department of Defense 3-pass standard";
        case WipeAlgorithm::GUTMANN:
            return "Peter Gutmann's 35-pass secure deletion";
        case WipeAlgorithm::SCHNEIER:
            return "Bruce Schneier's 7-pass secure deletion";
        case WipeAlgorithm::VSITR:
            return "German BSI VSITR 7-pass standard";
        case WipeAlgorithm::GOST_R_50739_95:
            return "Russian GOST R 50739-95 2-pass standard";
        case WipeAlgorithm::ATA_SECURE_ERASE:
            return "Firmware-based secure erase: ATA Security Erase for SATA drives, "
                   "NVMe Sanitize (crypto/block erase) for NVMe drives";
    }
    return "Unknown algorithm";
}

auto fallback_algorithm_pass_count(WipeAlgorithm algo) -> int {
    switch (algo) {
        case WipeAlgorithm::DOD_5220_22_M:
            return 3;
        case WipeAlgorithm::GUTMANN:
            return 35;
        case WipeAlgorithm::SCHNEIER:
        case WipeAlgorithm::VSITR:
            return 7;
        case WipeAlgorithm::GOST_R_50739_95:
            return 2;
        case WipeAlgorithm::ZERO_FILL:
        case WipeAlgorithm::RANDOM_FILL:
        case WipeAlgorithm::ATA_SECURE_ERASE:
            return 1;
    }
    return 1;
}

// Owns a ref taken under proxy_mutex_; releases it on scope exit so the
// helper's GDBusProxy cannot be unref'd from on_name_vanished while a
// synchronous call is in flight.
struct ProxyRefGuard {
    GDBusProxy* proxy;
    explicit ProxyRefGuard(GDBusProxy* p) noexcept : proxy(p) {}
    ~ProxyRefGuard() {
        if (proxy)
            g_object_unref(proxy);
    }
    ProxyRefGuard(const ProxyRefGuard&) = delete;
    ProxyRefGuard& operator=(const ProxyRefGuard&) = delete;
    ProxyRefGuard(ProxyRefGuard&&) = delete;
    ProxyRefGuard& operator=(ProxyRefGuard&&) = delete;
};
}  // namespace

DBusClient::DBusClient(GBusType bus_type) : bus_type_(bus_type) {}

DBusClient::~DBusClient() {
    cleanup();
}

auto DBusClient::get_connection_state() const -> ConnectionState {
    std::lock_guard lock(state_mutex_);
    return connection_state_;
}

void DBusClient::set_connection_state_callback(ConnectionStateCallback callback) {
    std::lock_guard lock(state_callback_mutex_);
    state_callback_ = std::move(callback);
}

auto DBusClient::request_reconnect() -> bool {
    {
        std::lock_guard lock(state_mutex_);

        // Only allow reconnect if disconnected or failed
        if (connection_state_ == ConnectionState::CONNECTED ||
            connection_state_ == ConnectionState::CONNECTING ||
            connection_state_ == ConnectionState::RECONNECTING) {
            return false;
        }

        reconnect_attempts_ = 0;
    }

    // schedule_reconnect() calls set_state(), which takes state_mutex_ itself,
    // so it must run outside the guard above (the mutex is non-recursive).
    schedule_reconnect();
    return true;
}

auto DBusClient::is_service_available() const -> bool {
    if (!connection_)
        return false;

    GError* error = nullptr;
    GVariant* result = g_dbus_connection_call_sync(
        connection_, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "NameHasOwner", g_variant_new("(s)", DBUS_NAME), G_VARIANT_TYPE("(b)"),
        G_DBUS_CALL_FLAGS_NONE, -1, nullptr, &error);

    if (!result) {
        g_clear_error(&error);
        return false;
    }

    gboolean has_owner = FALSE;
    g_variant_get(result, "(b)", &has_owner);
    g_variant_unref(result);

    return has_owner != FALSE;
}

void DBusClient::set_state(ConnectionState new_state, const std::string& error_message) {
    ConnectionState old_state;
    {
        std::lock_guard lock(state_mutex_);
        old_state = connection_state_;
        connection_state_ = new_state;
    }

    if (old_state != new_state) {
        notify_state_change(new_state, error_message);
    }
}

void DBusClient::notify_state_change(ConnectionState state, const std::string& message) {
    ConnectionStateCallback callback;
    {
        std::lock_guard lock(state_callback_mutex_);
        callback = state_callback_;
    }

    if (callback) {
        callback(state, message);
    }
}

void DBusClient::schedule_reconnect() {
    // Cancel any existing timer
    if (reconnect_timer_id_ != 0) {
        g_source_remove(reconnect_timer_id_);
        reconnect_timer_id_ = 0;
    }

    if (reconnect_attempts_ >= MAX_RECONNECT_ATTEMPTS) {
        set_state(ConnectionState::FAILED, "Maximum reconnection attempts exceeded");
        return;
    }

    set_state(ConnectionState::RECONNECTING, "");

    int delay = get_retry_delay_ms();
    reconnect_timer_id_ = g_timeout_add(delay, on_reconnect_timer, this);
}

auto DBusClient::attempt_reconnect() -> bool {
    reconnect_attempts_++;

    // Clean up existing resources but keep name watcher
    if (signal_subscription_id_ != 0 && connection_) {
        g_dbus_connection_signal_unsubscribe(connection_, signal_subscription_id_);
        signal_subscription_id_ = 0;
    }

    // Safely clean up old proxy with mutex protection
    {
        std::lock_guard lock(proxy_mutex_);
        if (proxy_) {
            g_object_unref(proxy_);
            proxy_ = nullptr;
        }
    }

    // Don't close the connection - we need it for name watching
    // Just try to create a new proxy
    GError* error = nullptr;

    if (!connection_) {
        connection_ = g_bus_get_sync(bus_type_, nullptr, &error);
        if (!connection_) {
            LOG_ERROR("DBusClient", std::format("Failed to reconnect to system bus: {}",
                                                error ? error->message : "unknown error"));
            g_clear_error(&error);
            schedule_reconnect();
            return false;
        }
        // Restart name watching with new connection
        start_name_watching();
    }

    GDBusProxy* new_proxy =
        g_dbus_proxy_new_sync(connection_, G_DBUS_PROXY_FLAGS_NONE, nullptr, DBUS_NAME, DBUS_PATH,
                              DBUS_INTERFACE, nullptr, &error);

    if (!new_proxy) {
        LOG_ERROR("DBusClient", std::format("Failed to recreate helper proxy: {}",
                                            error ? error->message : "unknown error"));
        g_clear_error(&error);
        schedule_reconnect();
        return false;
    }

    // Safely assign new proxy with mutex protection
    {
        std::lock_guard lock(proxy_mutex_);
        proxy_ = new_proxy;
    }

    // Successfully reconnected
    setup_signal_handler();
    reset_reconnect_state();
    set_state(ConnectionState::CONNECTED, "");

    // Reload algorithms since we have a fresh connection
    algorithms_loaded_ = false;

    return true;
}

void DBusClient::reset_reconnect_state() {
    reconnect_attempts_ = 0;
    if (reconnect_timer_id_ != 0) {
        g_source_remove(reconnect_timer_id_);
        reconnect_timer_id_ = 0;
    }
}

auto DBusClient::get_retry_delay_ms() -> int {
    // Exponential backoff: 500ms, 1s, 2s, 4s, 8s... up to 30s
    int base_delay = INITIAL_RETRY_DELAY_MS *
                     static_cast<int>(1U << static_cast<unsigned int>(reconnect_attempts_));
    base_delay = std::min(base_delay, MAX_RETRY_DELAY_MS);

    // Add jitter (±25% of delay)
    std::uniform_int_distribution<int> dist(-base_delay / 4, base_delay / 4);
    return base_delay + dist(rng_);
}

void DBusClient::start_name_watching() {
    if (name_watcher_id_ != 0)
        return;

    name_watcher_id_ = g_bus_watch_name(bus_type_, DBUS_NAME, G_BUS_NAME_WATCHER_FLAGS_NONE,
                                        on_name_appeared, on_name_vanished, this,
                                        nullptr  // user_data_free_func
    );
}

void DBusClient::stop_name_watching() {
    if (name_watcher_id_ != 0) {
        g_bus_unwatch_name(name_watcher_id_);
        name_watcher_id_ = 0;
    }
}

gboolean DBusClient::on_reconnect_timer(gpointer user_data) {
    auto* self = static_cast<DBusClient*>(user_data);
    self->reconnect_timer_id_ = 0;  // Timer is one-shot
    self->attempt_reconnect();
    return G_SOURCE_REMOVE;
}

void DBusClient::on_name_appeared(GDBusConnection* /*connection*/, const gchar* /*name*/,
                                  const gchar* /*name_owner*/, gpointer user_data) {
    auto* self = static_cast<DBusClient*>(user_data);

    ConnectionState current_state;
    {
        std::lock_guard lock(self->state_mutex_);
        current_state = self->connection_state_;
    }

    // If we're not connected, try to connect now
    if (current_state != ConnectionState::CONNECTED) {
        // Cancel any pending reconnect timer - service is available now
        if (self->reconnect_timer_id_ != 0) {
            g_source_remove(self->reconnect_timer_id_);
            self->reconnect_timer_id_ = 0;
        }
        self->reconnect_attempts_ = 0;
        self->attempt_reconnect();
    }
}

void DBusClient::on_name_vanished(GDBusConnection* /*connection*/, const gchar* /*name*/,
                                  gpointer user_data) {
    auto* self = static_cast<DBusClient*>(user_data);

    ConnectionState current_state;
    {
        std::lock_guard lock(self->state_mutex_);
        current_state = self->connection_state_;
    }

    // Only trigger reconnection if we were connected
    if (current_state == ConnectionState::CONNECTED) {
        // Safely clear the proxy with mutex protection
        {
            std::lock_guard lock(self->proxy_mutex_);
            if (self->proxy_) {
                g_object_unref(self->proxy_);
                self->proxy_ = nullptr;
            }
        }

        // Finish each caller explicitly. Hardware erases may still be running
        // in firmware; losing the helper means their outcome is unknown.
        decltype(self->progress_callbacks_) callbacks;
        {
            std::lock_guard lock(self->callback_mutex_);
            callbacks.swap(self->progress_callbacks_);
            self->progress_plan_ids_.clear();
            self->pending_progress_.clear();
        }
        WipeProgress failure{};
        failure.is_complete = true;
        failure.has_error = true;
        failure.reported_outcome = WipeOutcome::UNKNOWN;
        failure.status = "Helper connection lost";
        failure.error_message = "Helper service stopped; wipe outcome is unknown.";
        for (const auto& [path, callback] : callbacks) {
            if (*callback) {
                (*callback)(failure);
            }
        }

        self->set_state(ConnectionState::DISCONNECTED, "Helper service stopped");
        self->schedule_reconnect();
    }
}

void DBusClient::cleanup() {
    // Stop reconnection attempts
    reset_reconnect_state();

    // Stop name watching
    stop_name_watching();

    if (signal_subscription_id_ != 0 && connection_) {
        g_dbus_connection_signal_unsubscribe(connection_, signal_subscription_id_);
        signal_subscription_id_ = 0;
    }

    {
        std::lock_guard lock(proxy_mutex_);
        if (proxy_) {
            g_object_unref(proxy_);
            proxy_ = nullptr;
        }
    }

    if (connection_) {
        g_object_unref(connection_);
        connection_ = nullptr;
    }

    set_state(ConnectionState::DISCONNECTED, "");
}

auto DBusClient::connect() -> bool {
    set_state(ConnectionState::CONNECTING, "");

    GError* error = nullptr;

    // Connect to system bus
    connection_ = g_bus_get_sync(bus_type_, nullptr, &error);
    if (!connection_) {
        std::string msg = error ? error->message : "unknown";
        LOG_ERROR("DBusClient", std::format("Failed to connect to system bus: {}", msg));
        g_clear_error(&error);
        set_state(ConnectionState::DISCONNECTED, msg);
        return false;
    }

    // Start watching for the helper service name
    start_name_watching();

    // Create proxy for the helper service
    proxy_ = g_dbus_proxy_new_sync(connection_, G_DBUS_PROXY_FLAGS_NONE,
                                   nullptr,  // interface info
                                   DBUS_NAME, DBUS_PATH, DBUS_INTERFACE,
                                   nullptr,  // cancellable
                                   &error);

    if (!proxy_) {
        std::string msg = error ? error->message : "unknown";
        LOG_ERROR("DBusClient", std::format("Failed to create D-Bus proxy: {}", msg));
        g_clear_error(&error);
        // Don't fully cleanup - keep connection and name watcher for reconnection
        set_state(ConnectionState::DISCONNECTED, msg);
        // Schedule automatic reconnection attempt
        schedule_reconnect();
        return false;
    }

    // Set up signal handler for WipeProgress
    setup_signal_handler();

    set_state(ConnectionState::CONNECTED, "");
    return true;
}

auto DBusClient::is_connected() const -> bool {
    std::lock_guard lock(proxy_mutex_);
    return proxy_ != nullptr;
}

void DBusClient::setup_signal_handler() {
    if (!connection_)
        return;

    signal_subscription_id_ = g_dbus_connection_signal_subscribe(
        connection_, DBUS_NAME, DBUS_INTERFACE, nullptr, DBUS_PATH,
        nullptr,  // arg0
        G_DBUS_SIGNAL_FLAGS_NONE, on_signal_received, this,
        nullptr   // user_data_free_func
    );
}

void DBusClient::on_signal_received(GDBusConnection* /*connection*/, const gchar* /*sender_name*/,
                                    const gchar* /*object_path*/, const gchar* /*interface_name*/,
                                    const gchar* signal_name, GVariant* parameters,
                                    gpointer user_data) {
    auto* self = static_cast<DBusClient*>(user_data);

    const bool typed = g_strcmp0(signal_name, dbus_protocol::PreparedWipeCompleted::name) == 0;
    if (!typed && g_strcmp0(signal_name, dbus_protocol::PreparedWipeProgress::name) != 0)
        return;

    // Reject malformed payloads before calling the variadic parser.
    if (!parameters ||
        !g_variant_is_of_type(parameters,
                              G_VARIANT_TYPE(typed ? dbus_signatures::PREPARED_WIPE_COMPLETED
                                                   : dbus_signatures::PREPARED_WIPE_PROGRESS))) {
        LOG_WARNING("DBusClient", "Ignoring malformed WipeProgress signal");
        return;
    }

    const char* plan_id = nullptr;
    g_variant_get_child(parameters, 0, "&s", &plan_id);
    auto* progress_value = g_variant_get_child_value(parameters, 1);
    // Parse progress signal
    const gchar* device_path = nullptr;
    gdouble percentage = 0.0;
    gint current_pass = 0;
    gint total_passes = 0;
    const gchar* status = nullptr;
    gboolean is_complete = FALSE;
    gboolean has_error = FALSE;
    const gchar* error_message = nullptr;
    guint64 bytes_written = 0;
    guint64 total_bytes = 0;
    guint64 speed_bytes_per_sec = 0;
    gint64 estimated_seconds_remaining = -1;
    gboolean verification_enabled = FALSE;
    gboolean verification_in_progress = FALSE;
    gboolean verification_passed = FALSE;
    gdouble verification_percentage = 0.0;
    guint64 bad_block_count = 0;

    g_variant_get(progress_value, dbus_signatures::WIPE_PROGRESS_PARSE, &device_path, &percentage,
                  &current_pass, &total_passes, &status, &is_complete, &has_error, &error_message,
                  &bytes_written, &total_bytes, &speed_bytes_per_sec, &estimated_seconds_remaining,
                  &verification_enabled, &verification_in_progress, &verification_passed,
                  &verification_percentage, &bad_block_count);

    if (!device_path || !*device_path) {
        g_variant_unref(progress_value);
        return;
    }

    WipeProgress progress{.bytes_written = bytes_written,
                          .total_bytes = total_bytes,
                          .current_pass = current_pass,
                          .total_passes = total_passes,
                          .percentage = percentage,
                          .status = status ? status : "",
                          .is_complete = is_complete != FALSE,
                          .has_error = has_error != FALSE,
                          .error_message = error_message ? error_message : "",
                          .speed_bytes_per_sec = speed_bytes_per_sec,
                          .estimated_seconds_remaining = estimated_seconds_remaining,
                          .verification_enabled = verification_enabled != FALSE,
                          .verification_in_progress = verification_in_progress != FALSE,
                          .verification_passed = verification_passed != FALSE,
                          .verification_percentage = verification_percentage,
                          .verification_mismatches = 0,
                          .bad_block_count = bad_block_count};

    if (typed) {
        if (!progress.is_complete) {
            g_variant_unref(progress_value);
            return;
        }
        guint32 code = 0;
        g_variant_get_child(parameters, 2, "u", &code);
        progress.reported_outcome = static_cast<WipeOutcome>(code);
    }

    // Route the progress to the wipe it belongs to; concurrent wipes each
    // have their own callback keyed by device path.
    ProgressCallback callback;
    {
        std::lock_guard lock(self->callback_mutex_);
        if (const auto it = self->progress_callbacks_.find(std::string{device_path});
            it != self->progress_callbacks_.end() &&
            self->progress_plan_ids_.at(device_path) == plan_id) {
            callback = *it->second;
            if (progress.is_complete) {
                self->progress_callbacks_.erase(it);
                self->progress_plan_ids_.erase(device_path);
            }
        } else {
            // Signals may arrive between reconnect enumeration and callback
            // registration. Preserve the terminal outcome across that gap.
            constexpr size_t MAX_PENDING_PROGRESS = 256;
            if (self->pending_progress_.size() >= MAX_PENDING_PROGRESS &&
                !self->pending_progress_.contains(plan_id)) {
                self->pending_progress_.erase(self->pending_progress_.begin());
            }
            const auto pending = self->pending_progress_.find(plan_id);
            if (pending == self->pending_progress_.end() || !pending->second.second.is_complete) {
                self->pending_progress_.insert_or_assign(
                    plan_id, std::make_pair(std::string{device_path}, progress));
            }
        }
    }
    g_variant_unref(progress_value);
    if (callback) {
        callback(progress);
    }
}

void DBusClient::get_available_disks(
    std::function<void(std::expected<std::vector<DiskInfo>, util::Error>)> callback) {
    GDBusProxy* proxy_copy = nullptr;
    {
        std::lock_guard lock(proxy_mutex_);
        if (!proxy_) {
            callback(std::unexpected(util::Error{"Not connected"}));
            return;
        }
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);  // Increment ref count for the async operation
    }

    // Move callback to heap to pass to C callback
    auto* cb_ptr = new std::function<void(std::expected<std::vector<DiskInfo>, util::Error>)>(
        std::move(callback));

    g_dbus_proxy_call(
        proxy_copy, dbus_protocol::GetDisks2::name, dbus_protocol::GetDisks2::request(),
        G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr,
        [](GObject* source_object, GAsyncResult* res, gpointer user_data) {
            auto* proxy = G_DBUS_PROXY(source_object);
            auto* cb = static_cast<
                std::function<void(std::expected<std::vector<DiskInfo>, util::Error>)>*>(user_data);

            GError* error = nullptr;
            GVariant* result = g_dbus_proxy_call_finish(proxy, res, &error);

            if (!result) {
                std::string message = error ? error->message : "Unknown error";
                if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD) ||
                    g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_INTERFACE)) {
                    // A helper activated by an earlier package answers GetDisks2 with
                    // UnknownMethod rather than a different record layout.
                    message = std::format(
                        "storage-wiper-helper does not provide GetDisks2 ({}): the running helper "
                        "is an older version. Finish active jobs, then restart "
                        "storage-wiper-helper.service; the next client call starts the installed "
                        "build.",
                        message);
                }
                (*cb)(std::unexpected(util::Error{std::move(message)}));
                g_clear_error(&error);
            } else {
                std::vector<DiskInfo> disks;
                guint32 version = 0;
                const bool correct_reply = g_variant_is_of_type(
                    result, G_VARIANT_TYPE(dbus_signatures::DISK_LIST_REPLY_V2));
                if (correct_reply) {
                    g_variant_get_child(result, 0, "u", &version);
                }
                GVariant* array = g_variant_n_children(result) > 1
                                      ? g_variant_get_child_value(result, 1)
                                      : nullptr;
                std::string parse_error;

                // A helper left running by an earlier package version answers with the record
                // layout of its own build. Handing that variant to the current format string
                // would only raise a GLib-CRITICAL and report an empty list, so name the version
                // skew instead.
                if (correct_reply && version == dbus_signatures::DISK_CONTRACT_VERSION &&
                    array != nullptr &&
                    g_variant_is_of_type(array, G_VARIANT_TYPE(dbus_signatures::DISK_ARRAY_V2))) {
                    GVariantIter iter;
                    g_variant_iter_init(&iter, array);

                    const gchar* path = nullptr;
                    const gchar* model = nullptr;
                    const gchar* serial = nullptr;
                    gint64 size_bytes = 0;
                    gboolean is_removable = FALSE;
                    gboolean is_ssd = FALSE;
                    const gchar* filesystem = nullptr;
                    gboolean is_mounted = FALSE;
                    const gchar* mount_point = nullptr;
                    guint32 smart_status = 0;
                    gboolean smart_available = FALSE;
                    gboolean smart_healthy = TRUE;
                    gint64 power_on_hours = -1;
                    gint32 reallocated_sectors = -1;
                    gint32 pending_sectors = -1;
                    gint32 temperature_celsius = -1;
                    gint32 uncorrectable_errors = -1;
                    gint32 percentage_used = -1;
                    gint32 available_spare = -1;
                    gint32 available_spare_threshold = -1;
                    gboolean is_partition = FALSE;
                    const gchar* parent_disk = nullptr;
                    gboolean is_lvm_pv = FALSE, has_dm_holders = FALSE;

                    while (g_variant_iter_next(
                        &iter, dbus_signatures::DISK_RECORD_PARSE_V2, &path, &model, &serial,
                        &size_bytes, &is_removable, &is_ssd, &filesystem, &is_mounted, &mount_point,
                        &smart_status, &smart_available, &smart_healthy, &power_on_hours,
                        &reallocated_sectors, &pending_sectors, &temperature_celsius,
                        &uncorrectable_errors, &percentage_used, &available_spare,
                        &available_spare_threshold, &is_partition, &parent_disk, &is_lvm_pv,
                        &has_dm_holders)) {
                        if (path) {
                            SmartData smart;
                            smart.status = static_cast<SmartData::HealthStatus>(smart_status);
                            smart.available = smart_available != FALSE;
                            smart.healthy = smart_healthy != FALSE;
                            smart.power_on_hours = power_on_hours;
                            smart.reallocated_sectors = reallocated_sectors;
                            smart.pending_sectors = pending_sectors;
                            smart.temperature_celsius = temperature_celsius;
                            smart.uncorrectable_errors = uncorrectable_errors;
                            smart.percentage_used = percentage_used;
                            smart.available_spare_percent = available_spare;
                            smart.available_spare_threshold_percent = available_spare_threshold;

                            disks.push_back(
                                DiskInfo{.path = path,
                                         .model = model ? model : "",
                                         .serial = serial ? serial : "",
                                         .size_bytes = static_cast<uint64_t>(size_bytes),
                                         .is_removable = is_removable != FALSE,
                                         .is_ssd = is_ssd != FALSE,
                                         .filesystem = filesystem ? filesystem : "",
                                         .is_mounted = is_mounted != FALSE,
                                         .mount_point = mount_point ? mount_point : "",
                                         .is_lvm_pv = is_lvm_pv != FALSE,
                                         .has_dm_holders = has_dm_holders != FALSE,
                                         .is_partition = is_partition != FALSE,
                                         .parent_disk = parent_disk ? parent_disk : "",
                                         .smart = smart});
                        }
                    }
                } else {
                    parse_error = std::format(
                        "storage-wiper-helper did not reply with {} (got {}): the running helper "
                        "is an older version. Stop it and retry; it is D-Bus activated and starts "
                        "again automatically. Finish active jobs before restarting the helper.",
                        dbus_signatures::DISK_ARRAY_V2,
                        array != nullptr ? g_variant_get_type_string(array)
                                         : "an unexpected reply");
                }

                if (array != nullptr) {
                    g_variant_unref(array);
                }
                g_variant_unref(result);

                if (!parse_error.empty()) {
                    (*cb)(std::unexpected(util::Error{std::move(parse_error)}));
                } else {
                    (*cb)(disks);
                }
            }

            delete cb;
            g_object_unref(proxy);  // Release the reference taken before call
        },
        cb_ptr);
}

auto DBusClient::get_available_disks_blocking()
    -> std::expected<std::vector<DiskInfo>, util::Error> {
    std::promise<std::expected<std::vector<DiskInfo>, util::Error>> promise;
    auto future = promise.get_future();

    get_available_disks([&promise](auto result) { promise.set_value(result); });

    auto* context = g_main_context_get_thread_default();
    if (!context)
        context = g_main_context_default();

    while (future.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) {
        g_main_context_iteration(context, TRUE);
    }

    return future.get();
}

auto DBusClient::validate_device_path(const std::string& path) -> std::expected<void, util::Error> {
    GDBusProxy* proxy_copy = nullptr;
    {
        std::lock_guard lock(proxy_mutex_);
        if (!proxy_) {
            return std::unexpected(util::Error{"Not connected to helper service"});
        }
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);
    }
    ProxyRefGuard proxy_guard{proxy_copy};

    GError* error = nullptr;
    GVariant* result =
        g_dbus_proxy_call_sync(proxy_copy, dbus_protocol::ValidateDevicePath::name,
                               dbus_protocol::ValidateDevicePath::request(path.c_str()),
                               G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, &error);

    if (!result) {
        auto msg = std::string(error ? error->message : "unknown error");
        g_clear_error(&error);
        return std::unexpected(util::Error{msg});
    }

    gboolean valid = FALSE;
    const gchar* error_message = nullptr;
    if (!g_variant_is_of_type(result,
                              G_VARIANT_TYPE(dbus_protocol::ValidateDevicePath::reply_type))) {
        g_variant_unref(result);
        return std::unexpected(util::Error{"Invalid ValidateDevicePath reply"});
    }
    g_variant_get(result, dbus_protocol::ValidateDevicePath::reply_parse, &valid, &error_message);
    if (!valid) {
        util::Error failure{error_message};
        g_variant_unref(result);
        return std::unexpected(std::move(failure));
    }
    g_variant_unref(result);
    return {};
}

auto DBusClient::is_disk_writable(const std::string& path) -> bool {
    GDBusProxy* proxy_copy = nullptr;
    {
        std::lock_guard lock(proxy_mutex_);
        if (!proxy_)
            return false;
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);
    }
    ProxyRefGuard proxy_guard{proxy_copy};

    GError* error = nullptr;
    GVariant* result =
        g_dbus_proxy_call_sync(proxy_copy, dbus_protocol::IsDeviceWritable::name,
                               dbus_protocol::IsDeviceWritable::request(path.c_str()),
                               G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, &error);

    if (!result) {
        g_clear_error(&error);
        return false;
    }

    gboolean writable = FALSE;
    if (g_variant_is_of_type(result, G_VARIANT_TYPE(dbus_protocol::IsDeviceWritable::reply_type))) {
        g_variant_get(result, dbus_protocol::IsDeviceWritable::reply_parse, &writable);
    }
    g_variant_unref(result);

    return writable != FALSE;
}

auto DBusClient::get_disk_size(const std::string& path) -> std::expected<uint64_t, util::Error> {
    // Get disk info and extract size
    auto disks_res = get_available_disks_blocking();
    if (!disks_res) {
        return std::unexpected(disks_res.error());
    }

    for (const auto& disk : *disks_res) {
        if (disk.path == path) {
            return disk.size_bytes;
        }
    }
    return std::unexpected(util::Error{"Disk not found"});
}

auto DBusClient::unmount_disk(const std::string& path) -> std::expected<void, util::Error> {
    GDBusProxy* proxy_copy = nullptr;
    {
        std::lock_guard lock(proxy_mutex_);
        if (!proxy_) {
            return std::unexpected(util::Error{"Not connected to helper service"});
        }
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);
    }
    ProxyRefGuard proxy_guard{proxy_copy};

    GError* error = nullptr;
    GVariant* result =
        g_dbus_proxy_call_sync(proxy_copy, dbus_protocol::UnmountDevice::name,
                               dbus_protocol::UnmountDevice::request(path.c_str()),
                               G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, &error);

    if (!result) {
        auto msg = std::string(error ? error->message : "unknown error");
        g_clear_error(&error);
        return std::unexpected(util::Error{msg});
    }

    gboolean success = FALSE;
    const gchar* error_message = nullptr;
    if (!g_variant_is_of_type(result, G_VARIANT_TYPE(dbus_protocol::UnmountDevice::reply_type))) {
        g_variant_unref(result);
        return std::unexpected(util::Error{"Invalid UnmountDevice reply"});
    }
    g_variant_get(result, dbus_protocol::UnmountDevice::reply_parse, &success, &error_message);
    if (!success) {
        util::Error failure{error_message};
        g_variant_unref(result);
        return std::unexpected(std::move(failure));
    }
    g_variant_unref(result);
    return {};
}

void DBusClient::load_algorithms() {
    GDBusProxy* proxy_copy = nullptr;
    {
        std::lock_guard lock(proxy_mutex_);
        if (algorithms_loaded_ || !proxy_)
            return;
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);
    }
    ProxyRefGuard proxy_guard{proxy_copy};

    GError* error = nullptr;
    GVariant* result = g_dbus_proxy_call_sync(
        proxy_copy, dbus_protocol::GetAlgorithms::name, dbus_protocol::GetAlgorithms::request(),
        G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, &error);

    if (!result) {
        g_clear_error(&error);
        return;
    }

    if (!g_variant_is_of_type(result, G_VARIANT_TYPE(dbus_protocol::GetAlgorithms::reply_type))) {
        g_variant_unref(result);
        return;
    }
    GVariant* array = g_variant_get_child_value(result, 0);
    GVariantIter iter;
    g_variant_iter_init(&iter, array);

    guint32 id = 0;
    const gchar* name = nullptr;
    const gchar* description = nullptr;
    gint pass_count = 0;

    while (g_variant_iter_next(&iter, dbus_protocol::GetAlgorithms::record_parse, &id, &name,
                               &description, &pass_count)) {
        algorithms_.emplace(id, AlgorithmInfo{.name = name ? name : "",
                                              .description = description ? description : "",
                                              .pass_count = pass_count});
    }

    g_variant_unref(array);
    g_variant_unref(result);
    algorithms_loaded_ = true;
}

auto DBusClient::wipe_disk(const std::string& disk_path, WipeAlgorithm algorithm,
                           ProgressCallback callback) -> bool {
    return wipe_disk(disk_path, algorithm, std::move(callback), false);
}

auto DBusClient::wipe_disk(const std::string&, WipeAlgorithm, ProgressCallback callback, bool)
    -> bool {
    if (callback) {
        WipeProgress progress{};
        progress.has_error = true;
        progress.is_complete = true;
        progress.reported_outcome = WipeOutcome::WIPE_FAILED;
        progress.error_message = "Prepare and confirm a wipe plan before starting a wipe";
        callback(progress);
    }
    return false;
}

auto DBusClient::prepare_wipe(const std::string& path, WipeAlgorithm algorithm, bool verify)
    -> std::expected<WipePlan, util::Error> {
    GDBusProxy* proxy_copy = nullptr;
    {
        std::lock_guard lock(proxy_mutex_);
        if (!proxy_) {
            return std::unexpected(util::Error{"Not connected to helper"});
        }
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);
    }
    ProxyRefGuard proxy_guard{proxy_copy};
    GError* error = nullptr;
    auto* reply = g_dbus_proxy_call_sync(
        proxy_copy, dbus_protocol::PrepareWipe::name,
        dbus_protocol::PrepareWipe::request(path.c_str(), static_cast<guint32>(algorithm), verify),
        G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, &error);
    if (!reply) {
        const std::string message = error ? error->message : "PrepareWipe failed";
        g_clear_error(&error);
        return std::unexpected(util::Error{message});
    }
    if (!g_variant_is_of_type(reply, G_VARIANT_TYPE(dbus_protocol::PrepareWipe::reply_type))) {
        g_variant_unref(reply);
        return std::unexpected(util::Error{"Unsupported helper plan contract; update the helper"});
    }
    auto* dictionary = g_variant_get_child_value(reply, 0);
    auto plan = wipe_plan_variant::decode(dictionary);
    g_variant_unref(dictionary);
    g_variant_unref(reply);
    if (plan && (plan->device.disk.path != path || plan->algorithm != algorithm)) {
        discard_wipe_plan(plan->id);
        return std::unexpected(util::Error{"Helper returned a plan for a different request"});
    }
    return plan;
}

void DBusClient::discard_wipe_plan(const std::string& id) {
    std::lock_guard lock(proxy_mutex_);
    if (proxy_) {
        // Releasing a confirmation must not block the GTK main loop.
        g_dbus_proxy_call(proxy_, dbus_protocol::DiscardWipePlan::name,
                          dbus_protocol::DiscardWipePlan::request(id.c_str()),
                          G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, nullptr, nullptr);
    }
}

auto DBusClient::get_wipe_jobs() -> std::expected<std::vector<WipeJobSnapshot>, util::Error> {
    GDBusProxy* proxy_copy = nullptr;
    {
        std::lock_guard lock(proxy_mutex_);
        if (!proxy_) {
            return std::unexpected(util::Error{"Not connected"});
        }
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);
    }
    ProxyRefGuard proxy_guard{proxy_copy};
    {
        std::lock_guard lock(callback_mutex_);
        pending_progress_.clear();
    }
    GError* error = nullptr;
    auto* reply = g_dbus_proxy_call_sync(proxy_copy, dbus_protocol::GetWipeJobs::name,
                                         dbus_protocol::GetWipeJobs::request(),
                                         G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, &error);
    if (!reply) {
        const std::string message = error ? error->message : "Could not list wipe jobs";
        g_clear_error(&error);
        return std::unexpected(util::Error{message});
    }
    if (!g_variant_is_of_type(reply, G_VARIANT_TYPE(dbus_protocol::GetWipeJobs::reply_type))) {
        g_variant_unref(reply);
        return std::unexpected(util::Error{"Invalid wipe-job list reply"});
    }
    auto* array = g_variant_get_child_value(reply, 0);
    std::vector<WipeJobSnapshot> jobs;
    const auto count = g_variant_n_children(array);
    if (count > 64) {
        g_variant_unref(array);
        g_variant_unref(reply);
        return std::unexpected(util::Error{"Wipe-job reply exceeds supported limit"});
    }
    std::string parse_error;
    for (gsize index = 0; index < count; ++index) {
        auto* value = g_variant_get_child_value(array, index);
        auto job = wipe_job_variant::decode(value);
        g_variant_unref(value);
        if (!job) {
            parse_error = job.error().message;
            break;
        }
        jobs.push_back(std::move(*job));
    }
    g_variant_unref(array);
    g_variant_unref(reply);
    if (!parse_error.empty()) {
        return std::unexpected(util::Error{parse_error});
    }
    {
        std::lock_guard lock(callback_mutex_);
        for (auto& job : jobs) {
            auto it = pending_progress_.find(job.plan.id);
            // Keep the authoritative snapshot's progress and timestamps. Retain
            // a concurrent terminal signal solely for observe(), without merging
            // it into a snapshot whose completion timestamp is still unknown.
            if (it == pending_progress_.end() || !it->second.second.is_complete ||
                job.progress.is_complete) {
                pending_progress_.insert_or_assign(
                    job.plan.id, std::make_pair(job.plan.device.disk.path, job.progress));
            }
        }
    }
    return jobs;
}

auto DBusClient::observe_wipe_job(const WipePlan& plan, ProgressCallback callback) -> bool {
    std::optional<WipeProgress> buffered;
    {
        std::scoped_lock lock(proxy_mutex_, callback_mutex_);
        const auto& path = plan.device.disk.path;
        if (!proxy_ || progress_callbacks_.contains(path)) {
            return false;
        }
        if (auto it = pending_progress_.find(plan.id); it != pending_progress_.end()) {
            if (it->second.first != path) {
                return false;
            }
            buffered = it->second.second;
            pending_progress_.erase(it);
        }
        if (!buffered || !buffered->is_complete) {
            progress_callbacks_.emplace(path, std::make_shared<ProgressCallback>(callback));
            progress_plan_ids_.emplace(path, plan.id);
        }
    }
    if (buffered && buffered->is_complete && callback) {
        callback(*buffered);
    }
    return true;
}

auto DBusClient::cancel_prepared_wipe(const std::string& plan_id) -> bool {
    GDBusProxy* proxy_copy = nullptr;
    {
        std::lock_guard lock(proxy_mutex_);
        if (!proxy_ || !g_uuid_string_is_valid(plan_id.c_str())) {
            return false;
        }
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);
    }
    ProxyRefGuard proxy_guard{proxy_copy};
    GError* error = nullptr;
    auto* reply =
        g_dbus_proxy_call_sync(proxy_copy, dbus_protocol::CancelPreparedWipe::name,
                               dbus_protocol::CancelPreparedWipe::request(plan_id.c_str()),
                               G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, &error);
    if (!reply) {
        g_clear_error(&error);
        return false;
    }
    gboolean cancelled = FALSE;
    if (g_variant_is_of_type(reply,
                             G_VARIANT_TYPE(dbus_protocol::CancelPreparedWipe::reply_type))) {
        g_variant_get(reply, dbus_protocol::CancelPreparedWipe::reply_parse, &cancelled);
    }
    g_variant_unref(reply);
    return cancelled != FALSE;
}

auto DBusClient::start_prepared_wipe(const WipePlan& plan, ProgressCallback callback) -> bool {
    const auto& disk_path = plan.device.disk.path;
    GDBusProxy* proxy_copy = nullptr;
    auto registered_callback = std::make_shared<ProgressCallback>(std::move(callback));
    {
        std::scoped_lock lock(proxy_mutex_, callback_mutex_);
        if (!proxy_ || progress_callbacks_.contains(disk_path)) {
            return false;
        }
        proxy_copy = proxy_;
        g_object_ref(proxy_copy);
        progress_callbacks_.emplace(disk_path, registered_callback);
        progress_plan_ids_.emplace(disk_path, plan.id);
    }
    ProxyRefGuard proxy_guard{proxy_copy};
    const auto remove_callback = [&]() -> bool {
        std::lock_guard lock(callback_mutex_);
        auto it = progress_callbacks_.find(disk_path);
        if (it == progress_callbacks_.end() || it->second != registered_callback) {
            return false;
        }
        progress_callbacks_.erase(it);
        progress_plan_ids_.erase(disk_path);
        return true;
    };
    const auto report_unknown = [&]() {
        if (remove_callback() && registered_callback && *registered_callback) {
            WipeProgress progress{};
            progress.is_complete = true;
            progress.has_error = true;
            progress.reported_outcome = WipeOutcome::UNKNOWN;
            progress.error_message =
                "The wipe start reply was lost and the helper job could not be restored.";
            (*registered_callback)(progress);
        }
    };
    const auto reconcile_start = [&]() -> bool {
        auto jobs = get_wipe_jobs();
        if (!jobs) {
            report_unknown();
            return true;
        }
        for (const auto& job : *jobs) {
            if (job.plan.id != plan.id) {
                continue;
            }
            if (job.progress.is_complete && remove_callback() && registered_callback &&
                *registered_callback) {
                (*registered_callback)(job.progress);
            }
            return true;
        }
        remove_callback();
        return false;
    };

    GError* error = nullptr;
    GVariant* result =
        g_dbus_proxy_call_sync(proxy_copy, dbus_protocol::StartPreparedWipe::name,
                               dbus_protocol::StartPreparedWipe::request(plan.id.c_str()),
                               G_DBUS_CALL_FLAGS_NONE, DBUS_TIMEOUT_MS, nullptr, &error);

    if (!result) {
        LOG_ERROR("DBusClient",
                  std::format("StartPreparedWipe failed: {}", error ? error->message : "unknown"));
        g_clear_error(&error);
        return reconcile_start();
    }

    if (!g_variant_is_of_type(result,
                              G_VARIANT_TYPE(dbus_protocol::StartPreparedWipe::reply_type))) {
        g_variant_unref(result);
        return reconcile_start();
    }
    gboolean started = FALSE;
    const gchar* error_message = nullptr;
    g_variant_get(result, dbus_protocol::StartPreparedWipe::reply_parse, &started, &error_message);

    if (!started) {
        LOG_ERROR("DBusClient",
                  std::format("Wipe not started: {}", error_message ? error_message : "unknown"));
        remove_callback();
    }
    g_variant_unref(result);

    return started != FALSE;
}

auto DBusClient::get_algorithm_name(WipeAlgorithm algo) -> std::string {
    load_algorithms();
    if (auto it = algorithms_.find(static_cast<uint32_t>(algo)); it != algorithms_.end()) {
        return it->second.name;
    }
    return fallback_algorithm_name(algo);
}

auto DBusClient::get_algorithm_description(WipeAlgorithm algo) -> std::string {
    load_algorithms();
    if (auto it = algorithms_.find(static_cast<uint32_t>(algo)); it != algorithms_.end()) {
        return it->second.description;
    }
    return fallback_algorithm_description(algo);
}

auto DBusClient::get_pass_count(WipeAlgorithm algo) -> int {
    load_algorithms();
    if (auto it = algorithms_.find(static_cast<uint32_t>(algo)); it != algorithms_.end()) {
        return it->second.pass_count;
    }
    return fallback_algorithm_pass_count(algo);
}

auto DBusClient::is_ssd_compatible(WipeAlgorithm algo) -> bool {
    // Multi-pass algorithms are less effective on SSDs
    switch (algo) {
        case WipeAlgorithm::ZERO_FILL:
        case WipeAlgorithm::RANDOM_FILL:
        case WipeAlgorithm::ATA_SECURE_ERASE:
            return true;
        default:
            return false;
    }
}

auto DBusClient::supports_verification(WipeAlgorithm algo) -> bool {
    switch (algo) {
        case WipeAlgorithm::ZERO_FILL:
        case WipeAlgorithm::RANDOM_FILL:
        case WipeAlgorithm::DOD_5220_22_M:
            return true;
        default:
            return false;
    }
}

auto DBusClient::cancel_operation(const std::string& device_path) -> bool {
    std::string plan_id;
    {
        std::lock_guard lock(callback_mutex_);
        const auto it = progress_plan_ids_.find(device_path);
        if (it == progress_plan_ids_.end()) {
            return false;
        }
        plan_id = it->second;
    }
    return cancel_prepared_wipe(plan_id);
}

void DBusClient::invalidate_cache() {
    // DBusClient is stateless regarding disks, it fetches fresh data from helper
    // No local cache to invalidate
}
