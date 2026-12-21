#pragma once

#include <gio/gio.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include "../../shared/PasswordFocusState.hpp"

// Listen for AT-SPI focus changes. The only properties we query are the accessible role
// and (on X11 active-window change) the authoritative ATSPI_STATE_FOCUSED bit via GetState.
class PasswordFocus {
public:
    void start() {
        GDBusConnection* session = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
        if (!session) return;
        GVariant* address = g_dbus_connection_call_sync(session, "org.a11y.Bus", "/org/a11y/bus",
            "org.a11y.Bus", "GetAddress", nullptr, G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE,
            500, nullptr, nullptr);
        g_object_unref(session);
        if (!address) return;
        const char* busAddress = nullptr;
        g_variant_get(address, "(&s)", &busAddress);
        bus_ = g_dbus_connection_new_for_address_sync(busAddress,
            (GDBusConnectionFlags)(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                   G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
            nullptr, nullptr, nullptr);
        g_variant_unref(address);
        if (!bus_) return;

        focusSub_ = g_dbus_connection_signal_subscribe(bus_, nullptr, "org.a11y.atspi.Event.Object",
            "StateChanged", nullptr, "focused", G_DBUS_SIGNAL_FLAGS_NONE, onEvent, this, nullptr);
        windowSub_ = g_dbus_connection_signal_subscribe(bus_, nullptr, "org.a11y.atspi.Event.Window",
            "Deactivate", nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, onEvent, this, nullptr);
        ownerSub_ = g_dbus_connection_signal_subscribe(bus_, "org.freedesktop.DBus", "org.freedesktop.DBus",
            "NameOwnerChanged", "/org/freedesktop/DBus", nullptr, G_DBUS_SIGNAL_FLAGS_NONE, onOwnerChanged, this, nullptr);
        registerEvent("object:state-changed:focused");
        registerEvent("window:deactivate");
    }

    ~PasswordFocus() {
        *alive_ = false;
        g_cancellable_cancel(cancel_);
        g_object_unref(cancel_);
        if (!bus_) return;
        g_dbus_connection_signal_unsubscribe(bus_, focusSub_);
        g_dbus_connection_signal_unsubscribe(bus_, windowSub_);
        g_dbus_connection_signal_unsubscribe(bus_, ownerSub_);
        g_dbus_connection_close_sync(bus_, nullptr, nullptr);
        g_object_unref(bus_);
    }

    bool isPassword() const { return state_.isPassword() && bus_ && !g_dbus_connection_is_closed(bus_); }
    bool suppressKeyVisuals() const { return state_.suppressKeyVisuals() && bus_ && !g_dbus_connection_is_closed(bus_); }

    /// Captures the initial baseline active X11 window without clearing current focus.
    void seedActiveWindow(uint64_t winId) {
        state_.seedActiveWindow(winId);
    }

    /// Resets X11 active-window deduplication when the root PropertyNotify hook is disabled.
    void resetActiveWindowTracking() {
        state_.resetActiveWindowTracking();
    }

    /// Handles a deduplicated X11 `_NET_ACTIVE_WINDOW` change:
    /// - Ignores duplicate/late notifications for the same active window.
    /// - When a password or pending AT-SPI target is tracked, keeps protection active while
    ///   authoritatively verifying ATSPI_STATE_FOCUSED via `Accessible.GetState()` (and chaining
    ///   `GetRole()` if role was not yet confirmed), eliminating time-window races regardless
    ///   of how late `_NET_ACTIVE_WINDOW` arrives.
    /// - Clears stale focus on explicit NotFocused or TargetGone; on transient IPC timeout or
    ///   malformed reply, preserves protection and schedules bounded generation-guarded retries.
    void onActiveWindowChanged(uint64_t newWinId) {
        unsigned verifyGen = 0;
        const auto action = state_.onActiveWindowChanged(newWinId, &verifyGen);
        if (action == kuro_focus::WindowChangeAction::VerifyFocus) {
            if (bus_ && !g_dbus_connection_is_closed(bus_) &&
                !state_.sender().empty() && !state_.path().empty()) {
                issueStateQuery(bus_, state_.sender(), state_.path(), verifyGen);
            } else {
                state_.clear();
            }
        }
    }

private:
    static constexpr guint RetryBackoffMs = 120;

    struct AsyncRequest {
        PasswordFocus* monitor;
        unsigned generation;
        std::shared_ptr<bool> alive;
    };
    GCancellable* cancel_ = g_cancellable_new();
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    GDBusConnection* bus_ = nullptr;
    guint focusSub_ = 0, windowSub_ = 0, ownerSub_ = 0;
    kuro_focus::PasswordFocusState state_;

    static void destroyAsyncRequest(gpointer data) {
        delete static_cast<AsyncRequest*>(data);
    }

    static bool isTargetGoneError(const GError* err) {
        if (!err) return false;
        return g_error_matches(err, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER) ||
               g_error_matches(err, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN) ||
               g_error_matches(err, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_OBJECT) ||
               g_error_matches(err, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_INTERFACE);
    }

    void registerEvent(const char* event) {
        GVariant* reply = g_dbus_connection_call_sync(bus_, "org.a11y.atspi.Registry", "/org/a11y/atspi/registry",
            "org.a11y.atspi.Registry", "RegisterEvent", g_variant_new("(s@ass)", event, g_variant_new_strv(nullptr, 0), ""),
            G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NONE, 350, nullptr, nullptr);
        if (!reply) reply = g_dbus_connection_call_sync(bus_, "org.a11y.atspi.Registry", "/org/a11y/atspi/registry",
            "org.a11y.atspi.Registry", "RegisterEvent", g_variant_new("(s)", event),
            G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NONE, 350, nullptr, nullptr);
        if (reply) g_variant_unref(reply);
    }

    void issueRoleQuery(GDBusConnection* bus, const std::string& sender, const std::string& path, unsigned generation) {
        g_dbus_connection_call(bus, sender.c_str(), path.c_str(), "org.a11y.atspi.Accessible", "GetRole", nullptr,
            G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 300, cancel_, onRole,
            new AsyncRequest{this, generation, alive_});
    }

    void issueStateQuery(GDBusConnection* bus, const std::string& sender, const std::string& path, unsigned generation) {
        g_dbus_connection_call(bus, sender.c_str(), path.c_str(), "org.a11y.atspi.Accessible", "GetState", nullptr,
            G_VARIANT_TYPE("(au)"), G_DBUS_CALL_FLAGS_NONE, 300, cancel_, onState,
            new AsyncRequest{this, generation, alive_});
    }

    void scheduleStateRetry(unsigned retryGeneration) {
        g_timeout_add_full(G_PRIORITY_DEFAULT, RetryBackoffMs, onStateRetryTimeout,
                           new AsyncRequest{this, retryGeneration, alive_}, destroyAsyncRequest);
    }

    void scheduleRoleRetry(unsigned retryGeneration) {
        g_timeout_add_full(G_PRIORITY_DEFAULT, RetryBackoffMs, onRoleRetryTimeout,
                           new AsyncRequest{this, retryGeneration, alive_}, destroyAsyncRequest);
    }

    static gboolean onStateRetryTimeout(gpointer data) {
        auto* request = static_cast<AsyncRequest*>(data);
        if (!*request->alive) return G_SOURCE_REMOVE;
        auto& self = *request->monitor;
        if (!self.state_.shouldRunScheduledVerifyRetry(request->generation)) {
            return G_SOURCE_REMOVE;
        }
        if (self.bus_ && !g_dbus_connection_is_closed(self.bus_)) {
            self.issueStateQuery(self.bus_, self.state_.sender(), self.state_.path(), request->generation);
        } else {
            self.state_.clear();
        }
        return G_SOURCE_REMOVE;
    }

    static gboolean onRoleRetryTimeout(gpointer data) {
        auto* request = static_cast<AsyncRequest*>(data);
        if (!*request->alive) return G_SOURCE_REMOVE;
        auto& self = *request->monitor;
        if (!self.state_.shouldRunScheduledRoleRetry(request->generation)) {
            return G_SOURCE_REMOVE;
        }
        if (self.bus_ && !g_dbus_connection_is_closed(self.bus_)) {
            self.issueRoleQuery(self.bus_, self.state_.sender(), self.state_.path(), request->generation);
        } else {
            self.state_.clear();
        }
        return G_SOURCE_REMOVE;
    }

    static void onOwnerChanged(GDBusConnection*, const char*, const char*, const char*, const char*,
                               GVariant* args, gpointer data) {
        auto& self = *static_cast<PasswordFocus*>(data);
        if (self.state_.sender().empty() || !args || !g_variant_is_of_type(args, G_VARIANT_TYPE("(sss)"))) return;
        const char *name = nullptr, *oldOwner = nullptr, *newOwner = nullptr;
        g_variant_get(args, "(&s&s&s)", &name, &oldOwner, &newOwner);
        if (name && newOwner && !*newOwner) self.state_.onOwnerVanished(name);
    }

    static void onEvent(GDBusConnection* bus, const char* sender, const char* path, const char*,
                        const char* signal, GVariant* args, gpointer data) {
        auto& self = *static_cast<PasswordFocus*>(data);
        if (!sender || !path || !signal || !args) return;
        if (g_str_equal(signal, "Deactivate")) {
            self.state_.onWindowDeactivate(sender);
            return;
        }
        if (!g_variant_is_container(args) || g_variant_n_children(args) < 2) return;
        GVariant* child = g_variant_get_child_value(args, 1);
        if (!child) return;
        const bool isInt = g_variant_is_of_type(child, G_VARIANT_TYPE_INT32);
        const gint32 gained = isInt ? g_variant_get_int32(child) : 0;
        g_variant_unref(child);
        if (!isInt) return;
        if (!gained) {
            self.state_.onFocusLost(sender, path);
            return;
        }

        const unsigned generation = self.state_.onFocusGained(sender, path);
        self.issueRoleQuery(bus, self.state_.sender(), self.state_.path(), generation);
    }

    static void onState(GObject* connection, GAsyncResult* result, gpointer data) {
        std::unique_ptr<AsyncRequest> request(static_cast<AsyncRequest*>(data));
        GError* err = nullptr;
        GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(connection), result, &err);
        kuro_focus::VerifyStateOutcome outcome = kuro_focus::VerifyStateOutcome::Failed;
        if (reply) {
            if (g_variant_is_of_type(reply, G_VARIANT_TYPE("(au)"))) {
                GVariant* arr = g_variant_get_child_value(reply, 0);
                if (arr) {
                    gsize nElems = 0;
                    const guint32* words = static_cast<const guint32*>(
                        g_variant_get_fixed_array(arr, &nElems, sizeof(guint32)));
                    if (words && nElems >= 1) {
                        const bool hasFocused = kuro_focus::PasswordFocusState::stateBitSetContains(
                            words, static_cast<size_t>(nElems),
                            kuro_focus::PasswordFocusState::FocusedStateBit);
                        outcome = hasFocused ? kuro_focus::VerifyStateOutcome::Focused
                                             : kuro_focus::VerifyStateOutcome::NotFocused;
                    }
                    g_variant_unref(arr);
                }
            }
            g_variant_unref(reply);
        } else if (isTargetGoneError(err)) {
            outcome = kuro_focus::VerifyStateOutcome::TargetGone;
        }
        if (err) g_error_free(err);
        if (!*request->alive) return;

        auto& self = *request->monitor;
        unsigned nextGen = 0;
        const auto next = self.state_.onVerifyStateResult(request->generation, outcome, &nextGen);
        if (next == kuro_focus::VerifyNextAction::QueryRole) {
            if (self.bus_ && !g_dbus_connection_is_closed(self.bus_) &&
                !self.state_.sender().empty() && !self.state_.path().empty()) {
                self.issueRoleQuery(self.bus_, self.state_.sender(), self.state_.path(), nextGen);
            } else {
                self.state_.clear();
            }
        } else if (next == kuro_focus::VerifyNextAction::RetryState) {
            self.scheduleStateRetry(nextGen);
        }
    }

    static void onRole(GObject* connection, GAsyncResult* result, gpointer data) {
        std::unique_ptr<AsyncRequest> request(static_cast<AsyncRequest*>(data));
        GError* err = nullptr;
        GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(connection), result, &err);
        bool validReply = false;
        guint32 role = 0;
        if (reply) {
            if (g_variant_is_of_type(reply, G_VARIANT_TYPE("(u)"))) {
                g_variant_get(reply, "(u)", &role);
                validReply = true;
            }
            g_variant_unref(reply);
        }
        const bool targetGone = !validReply && isTargetGoneError(err);
        if (err) g_error_free(err);
        if (!*request->alive) return;

        auto& self = *request->monitor;
        if (validReply) {
            self.state_.onRoleResult(request->generation, role);
            return;
        }
        unsigned retryGen = 0;
        if (self.state_.onRoleFailed(request->generation, targetGone, &retryGen) ==
            kuro_focus::RoleFailureAction::RetryRole) {
            self.scheduleRoleRetry(retryGen);
        }
    }
};
