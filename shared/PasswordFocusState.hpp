// Platform-independent AT-SPI / X11 active-window focus state machine for Linux PasswordFocus.
// Header-only, C++17, zero external deps (so macOS/Windows/Linux C++ unit tests can verify
// window-ID deduplication, authoritative GetState verification, bounded retries, and generation isolation).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace kuro_focus {

enum class WindowChangeAction {
    Ignored = 0,     // Duplicate/late notification for the same active window, or idle baseline capture
    Cleared = 1,     // Genuine switch with no active password/pending target -> cleared safely
    VerifyFocus = 2  // Active/pending target exists across window change -> verify ATSPI_STATE_FOCUSED via GetState
};

enum class VerifyStateOutcome {
    Focused = 0,     // Authoritative GetState() returned ATSPI_STATE_FOCUSED == 1
    NotFocused = 1,  // Authoritative GetState() returned ATSPI_STATE_FOCUSED == 0
    Failed = 2,      // Transient IPC timeout / malformed reply (unknown focus state)
    TargetGone = 3   // Target object or D-Bus owner vanished (NameHasNoOwner / ServiceUnknown / UnknownObject / UnknownInterface)
};

enum class VerifyNextAction {
    None = 0,        // Stale reply ignored, or settled (confirmed / cleared / bounded retry limit reached)
    QueryRole = 1,   // Focused confirmed while role not yet confirmed -> chain GetRole under nextGen
    RetryState = 2   // Transient Failed within MaxRetries -> schedule bounded GetState retry under nextGen
};

enum class RoleFailureAction {
    None = 0,        // Stale reply ignored, or settled (cleared / retry limit reached preserving confirmed password)
    RetryRole = 1    // Transient failure within MaxRetries -> schedule bounded GetRole retry under retryGen
};

class PasswordFocusState {
public:
    // From upstream GNOME/at-spi2-core atspi/atspi-constants.h:
    // - AtspiRole: ATSPI_ROLE_PASSWORD_TEXT = 40
    // - AtspiStateType (0-based from ATSPI_STATE_INVALID = 0):
    //   0 INVALID, 1 ACTIVE, 2 ARMED, 3 BUSY, 4 CHECKED, 5 COLLAPSED, 6 DEFUNCT,
    //   7 EDITABLE, 8 ENABLED, 9 EXPANDABLE, 10 EXPANDED, 11 FOCUSABLE, 12 FOCUSED.
    // D-Bus Accessible.GetState() returns "(au)" packed little-endian 32-bit words
    // (word = bit / 32, mask = 1u << (bit % 32); see atspi/atspi-misc.c _atspi_dbus_set_state).
    static constexpr uint32_t PasswordTextRole = 40;
    static constexpr uint32_t FocusedStateBit = 12;
    static constexpr unsigned MaxRetries = 3;

    static bool stateBitSetContains(const uint32_t* words, size_t wordCount, uint32_t stateBit) {
        if (!words) return false;
        const size_t word = static_cast<size_t>(stateBit / 32u);
        const uint32_t mask = 1u << (stateBit % 32u);
        return word < wordCount && (words[word] & mask) != 0u;
    }

    bool isPassword() const { return password_; }
    bool suppressKeyVisuals() const { return pending_ || verifying_ || password_; }
    bool isPending() const { return pending_; }
    bool isVerifying() const { return verifying_; }
    bool isRoleConfirmed() const { return roleConfirmed_; }
    unsigned generation() const { return generation_; }
    unsigned verifyRetries() const { return verifyRetries_; }
    unsigned roleRetries() const { return roleRetries_; }
    const std::string& sender() const { return sender_; }
    const std::string& path() const { return path_; }
    uint64_t lastActiveWindow() const { return lastActiveWindow_; }
    bool hasActiveWindow() const { return hasActiveWindow_; }

    void clear() {
        ++generation_;
        sender_.clear();
        path_.clear();
        pending_ = false;
        verifying_ = false;
        roleConfirmed_ = false;
        password_ = false;
        verifyRetries_ = 0;
        roleRetries_ = 0;
    }

    /// Captures the initial baseline active X11 window without disturbing existing AT-SPI state.
    void seedActiveWindow(uint64_t winId) {
        lastActiveWindow_ = winId;
        hasActiveWindow_ = true;
    }

    /// Resets X11 active-window tracking when the root PropertyNotify filter is uninstalled.
    void resetActiveWindowTracking() {
        lastActiveWindow_ = 0;
        hasActiveWindow_ = false;
    }

    /// Records a newly focused AT-SPI accessible object and returns the generation token
    /// for its asynchronous GetRole call.
    unsigned onFocusGained(const std::string& sender, const std::string& path) {
        const bool sameTarget = (sender_ == sender && path_ == path);
        if (!sameTarget) {
            password_ = false;
            roleConfirmed_ = false;
        }
        sender_ = sender;
        path_ = path;
        pending_ = true;
        verifying_ = false;
        verifyRetries_ = 0;
        roleRetries_ = 0;
        return ++generation_;
    }

    void onFocusLost(const std::string& sender, const std::string& path) {
        if (sender_ == sender && path_ == path) clear();
    }

    void onWindowDeactivate(const std::string& sender) {
        if (sender_ == sender) clear();
    }

    void onOwnerVanished(const std::string& sender) {
        if (!sender_.empty() && sender_ == sender) clear();
    }

    /// Applies an authoritative GetRole reply (valid `(u)` response) if generation matches and awaiting role.
    bool onRoleResult(unsigned replyGeneration, uint32_t role) {
        if (replyGeneration != generation_ || verifying_ || !pending_) return false;
        roleConfirmed_ = true;
        password_ = (role == PasswordTextRole);
        pending_ = false;
        roleRetries_ = 0;
        return true;
    }

    /// Handles a failed/timed-out GetRole IPC without fabricating role=0.
    /// - Stale failures (generation mismatch or not awaiting role) are ignored.
    /// - TargetGone clears immediately.
    /// - Transient failures schedule bounded retries up to MaxRetries under a fresh generation.
    /// - When retries are exhausted: preserves confirmed password protection if `roleConfirmed_ && password_`
    ///   was already confirmed for this target; otherwise clears so an unconfirmed normal input does not
    ///   permanently suppress key visuals.
    RoleFailureAction onRoleFailed(unsigned replyGeneration,
                                   bool targetGone,
                                   unsigned* retryGenOut = nullptr) {
        if (retryGenOut) *retryGenOut = 0;
        if (replyGeneration != generation_ || verifying_ || !pending_) {
            return RoleFailureAction::None;
        }
        if (targetGone) {
            clear();
            return RoleFailureAction::None;
        }
        if (roleRetries_ < MaxRetries) {
            ++roleRetries_;
            const unsigned retryGen = ++generation_;
            if (retryGenOut) *retryGenOut = retryGen;
            return RoleFailureAction::RetryRole;
        }
        if (roleConfirmed_ && password_) {
            pending_ = false;
            return RoleFailureAction::None;
        }
        clear();
        return RoleFailureAction::None;
    }

    /// Applies an asynchronous Accessible.GetState() verification reply after an active-window change.
    /// - Stale replies (generation mismatch or no longer verifying) are discarded.
    /// - NotFocused / TargetGone clear all password protection immediately.
    /// - Focused confirms focus, clears verifying_, and requests chained GetRole if role is not yet confirmed.
    /// - Failed (timeout / malformed reply) preserves password_, (sender_, path_), and verifying_ and schedules
    ///   bounded retries up to MaxRetries under a fresh generation; if retries are exhausted and the target was
    ///   already a confirmed password field, stops retrying while preserving protection and target until a
    ///   subsequent focus-loss/deactivate/owner-vanished or next window change.
    VerifyNextAction onVerifyStateResult(unsigned replyGeneration,
                                         VerifyStateOutcome outcome,
                                         unsigned* nextGenOut = nullptr) {
        if (nextGenOut) *nextGenOut = 0;
        if (replyGeneration != generation_ || !verifying_) {
            return VerifyNextAction::None;
        }
        switch (outcome) {
            case VerifyStateOutcome::Focused:
                verifying_ = false;
                verifyRetries_ = 0;
                if (roleConfirmed_) {
                    pending_ = false;
                    return VerifyNextAction::None;
                }
                pending_ = true;
                roleRetries_ = 0;
                if (nextGenOut) *nextGenOut = generation_;
                return VerifyNextAction::QueryRole;

            case VerifyStateOutcome::NotFocused:
            case VerifyStateOutcome::TargetGone:
                clear();
                return VerifyNextAction::None;

            case VerifyStateOutcome::Failed:
                if (verifyRetries_ < MaxRetries) {
                    ++verifyRetries_;
                    const unsigned retryGen = ++generation_;
                    if (nextGenOut) *nextGenOut = retryGen;
                    return VerifyNextAction::RetryState;
                }
                if (roleConfirmed_ && password_) {
                    verifying_ = false;
                    pending_ = false;
                    return VerifyNextAction::None;
                }
                clear();
                return VerifyNextAction::None;
        }
        return VerifyNextAction::None;
    }

    /// Validates whether a scheduled GetState retry timer is still current and allowed to dispatch IPC.
    bool shouldRunScheduledVerifyRetry(unsigned retryGeneration) const {
        return retryGeneration == generation_ && verifying_ && !sender_.empty() && !path_.empty();
    }

    /// Validates whether a scheduled GetRole retry timer is still current and allowed to dispatch IPC.
    bool shouldRunScheduledRoleRetry(unsigned retryGeneration) const {
        return retryGeneration == generation_ && pending_ && !verifying_ && !sender_.empty() && !path_.empty();
    }

    /// Handles an X11 `_NET_ACTIVE_WINDOW` change notification, deduplicated by actual Window ID.
    /// - Duplicate or late notifications for the same active window are ignored so in-flight
    ///   or confirmed AT-SPI state is never disturbed.
    /// - When the active window changes while a password/pending target is tracked, keeps
    ///   existing protection (`password_`, `suppressKeyVisuals()`) intact during authoritative
    ///   verification, resets `verifyRetries_`, bumps `generation_`, sets `verifying_ = true`,
    ///   and returns `VerifyFocus`.
    /// - Otherwise clears any non-password target and returns `Cleared` (or `Ignored` on idle
    ///   baseline capture).
    WindowChangeAction onActiveWindowChanged(uint64_t newWinId, unsigned* verifyGenOut = nullptr) {
        if (hasActiveWindow_ && newWinId == lastActiveWindow_) {
            return WindowChangeAction::Ignored;
        }
        const bool hadBaseline = hasActiveWindow_;
        lastActiveWindow_ = newWinId;
        hasActiveWindow_ = true;

        const bool hasTarget = !sender_.empty() && !path_.empty();
        if (hasTarget && (password_ || pending_ || verifying_)) {
            verifying_ = true;
            verifyRetries_ = 0;
            const unsigned gen = ++generation_;
            if (verifyGenOut) *verifyGenOut = gen;
            return WindowChangeAction::VerifyFocus;
        }
        if (!hadBaseline) {
            return WindowChangeAction::Ignored;
        }
        if (password_ || pending_ || verifying_ || hasTarget) {
            clear();
        }
        return WindowChangeAction::Cleared;
    }

private:
    std::string sender_;
    std::string path_;
    unsigned generation_ = 0;
    bool password_ = false;
    bool roleConfirmed_ = false;
    bool pending_ = false;
    bool verifying_ = false;
    unsigned verifyRetries_ = 0;
    unsigned roleRetries_ = 0;
    uint64_t lastActiveWindow_ = 0;
    bool hasActiveWindow_ = false;
};

} // namespace kuro_focus
