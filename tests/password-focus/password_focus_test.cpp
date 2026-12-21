// State machine of the password-field protection (shared/PasswordFocusState.hpp).
// Build: c++ -std=c++17 -O2 -I shared tests/password-focus/password_focus_test.cpp -o password_focus_test
#include <cstdint>
#include <iostream>

#include "PasswordFocusState.hpp"

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::cerr << "FAILED line " << __LINE__ << ": " #cond "\n"; } } while (0)

using kuro_focus::PasswordFocusState;
using kuro_focus::RoleFailureAction;
using kuro_focus::VerifyNextAction;
using kuro_focus::VerifyStateOutcome;
using kuro_focus::WindowChangeAction;

static constexpr uint32_t kPasswordRole = PasswordFocusState::PasswordTextRole;

// A focused object whose role reply says "password".
static unsigned focusPassword(PasswordFocusState& s, const char* sender = ":1.5", const char* path = "/org/a11y/atspi/accessible/7") {
    const unsigned gen = s.onFocusGained(sender, path);
    CHECK(s.onRoleResult(gen, kPasswordRole));
    return gen;
}

int main() {
    // 1. A field counts as a password only after its role was confirmed.
    {
        PasswordFocusState s;
        CHECK(!s.isPassword());
        CHECK(!s.suppressKeyVisuals());
        const unsigned gen = s.onFocusGained(":1.5", "/a/b");
        CHECK(s.isPending());
        CHECK(!s.isPassword());
        CHECK(s.suppressKeyVisuals());   // until the role is known, the keys stay hidden
        CHECK(s.onRoleResult(gen, 75));   // a text field
        CHECK(!s.isPassword());
        CHECK(!s.suppressKeyVisuals());
        CHECK(s.isRoleConfirmed());
    }
    {
        PasswordFocusState s;
        focusPassword(s);
        CHECK(s.isPassword());
        CHECK(s.suppressKeyVisuals());
    }

    // 2. A late reply to an earlier request never counts.
    {
        PasswordFocusState s;
        const unsigned first = s.onFocusGained(":1.5", "/a");
        const unsigned second = s.onFocusGained(":1.9", "/b");   // the user moved on
        CHECK(!s.onRoleResult(first, kPasswordRole));
        CHECK(!s.isPassword());
        CHECK(s.isPending());
        CHECK(s.onRoleResult(second, kPasswordRole));
        CHECK(s.isPassword());
        CHECK(s.sender() == ":1.9" && s.path() == "/b");
    }

    // 3. A failed request is retried a limited number of times; then the field is treated as ordinary.
    {
        PasswordFocusState s;
        unsigned gen = s.onFocusGained(":1.5", "/a");
        unsigned retryGen = 0;
        for (unsigned attempt = 1; attempt <= PasswordFocusState::MaxRetries; ++attempt) {
            CHECK(s.onRoleFailed(gen, false, &retryGen) == RoleFailureAction::RetryRole);
            CHECK(retryGen == s.generation());
            CHECK(s.roleRetries() == attempt);
            CHECK(s.suppressKeyVisuals());
            CHECK(!s.isPassword());
            gen = retryGen;
        }
        CHECK(s.onRoleFailed(gen, false, &retryGen) == RoleFailureAction::None);
        CHECK(retryGen == 0);
        CHECK(!s.suppressKeyVisuals());   // an ordinary field must not hide the keys forever
        CHECK(s.sender().empty());
    }

    // 4. A confirmed password field stays protected when its repeated request fails.
    {
        PasswordFocusState s;
        focusPassword(s);
        unsigned gen = s.onFocusGained(":1.5", "/org/a11y/atspi/accessible/7");   // the same field again
        CHECK(s.isPassword());
        unsigned retryGen = 0;
        for (unsigned attempt = 0; attempt < PasswordFocusState::MaxRetries; ++attempt) {
            CHECK(s.onRoleFailed(gen, false, &retryGen) == RoleFailureAction::RetryRole);
            gen = retryGen;
        }
        CHECK(s.onRoleFailed(gen, false, &retryGen) == RoleFailureAction::None);
        CHECK(s.isPassword());
        CHECK(!s.isPending());
        CHECK(s.suppressKeyVisuals());
    }

    // 5. A field that disappeared stops protecting the keys at once.
    {
        PasswordFocusState s;
        unsigned gen = s.onFocusGained(":1.5", "/a");
        CHECK(s.onRoleFailed(gen, true) == RoleFailureAction::None);
        CHECK(!s.suppressKeyVisuals());
        gen = s.onFocusGained(":1.5", "/a");
        CHECK(s.onRoleFailed(gen + 7, true) == RoleFailureAction::None);   // a stale failure
        CHECK(s.isPending());
    }

    // 6. Focus lost, window closed, application gone.
    {
        PasswordFocusState s;
        focusPassword(s);
        s.onFocusLost(":1.5", "/other");
        CHECK(s.isPassword());
        s.onWindowDeactivate(":1.6");
        CHECK(s.isPassword());
        s.onOwnerVanished(":1.6");
        CHECK(s.isPassword());
        s.onFocusLost(":1.5", "/org/a11y/atspi/accessible/7");
        CHECK(!s.isPassword());
    }
    {
        PasswordFocusState s;
        focusPassword(s);
        s.onWindowDeactivate(":1.5");
        CHECK(!s.isPassword());
    }
    {
        PasswordFocusState s;
        focusPassword(s);
        s.onOwnerVanished(":1.5");
        CHECK(!s.suppressKeyVisuals());
    }

    // 7. Active-window changes are told apart by the window id.
    {
        PasswordFocusState s;
        unsigned verifyGen = 0;
        s.seedActiveWindow(10);
        CHECK(s.onActiveWindowChanged(10, &verifyGen) == WindowChangeAction::Ignored);
        CHECK(s.onActiveWindowChanged(20, &verifyGen) == WindowChangeAction::Cleared);

        // No window was known yet: the first one is only remembered.
        PasswordFocusState fresh;
        CHECK(fresh.onActiveWindowChanged(30, &verifyGen) == WindowChangeAction::Ignored);
        CHECK(fresh.lastActiveWindow() == 30 && fresh.hasActiveWindow());
    }
    {
        // The same notification again must not disturb a password field that is being asked about.
        PasswordFocusState s;
        s.seedActiveWindow(10);
        s.onFocusGained(":1.5", "/a");
        unsigned verifyGen = 0;
        CHECK(s.onActiveWindowChanged(10, &verifyGen) == WindowChangeAction::Ignored);
        CHECK(verifyGen == 0);
        CHECK(s.isPending() && !s.isVerifying());

        // A real switch: the field keeps its protection while its focus is verified.
        CHECK(s.onActiveWindowChanged(20, &verifyGen) == WindowChangeAction::VerifyFocus);
        CHECK(verifyGen == s.generation());
        CHECK(s.isVerifying());
        CHECK(s.suppressKeyVisuals());
        CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::NotFocused) == VerifyNextAction::None);
        CHECK(!s.suppressKeyVisuals());
    }
    {
        // Still focused after the switch and the role is still unknown: the role is asked for again.
        PasswordFocusState s;
        s.seedActiveWindow(10);
        s.onFocusGained(":1.5", "/a");
        unsigned verifyGen = 0;
        CHECK(s.onActiveWindowChanged(20, &verifyGen) == WindowChangeAction::VerifyFocus);
        unsigned nextGen = 0;
        CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::Focused, &nextGen) == VerifyNextAction::QueryRole);
        CHECK(nextGen == s.generation());
        CHECK(!s.isVerifying() && s.isPending() && s.suppressKeyVisuals());
        CHECK(s.onRoleResult(nextGen, kPasswordRole));
        CHECK(s.isPassword());
    }
    {
        // A confirmed password field that is still focused stays a password field.
        PasswordFocusState s;
        s.seedActiveWindow(10);
        focusPassword(s);
        unsigned verifyGen = 0;
        CHECK(s.onActiveWindowChanged(20, &verifyGen) == WindowChangeAction::VerifyFocus);
        CHECK(s.isPassword() && s.isVerifying());
        CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::Focused) == VerifyNextAction::None);
        CHECK(s.isPassword() && !s.isVerifying() && !s.isPending());
    }
    {
        // No answer: asked again a few times, then the confirmed protection stays.
        PasswordFocusState s;
        s.seedActiveWindow(10);
        focusPassword(s);
        unsigned verifyGen = 0;
        CHECK(s.onActiveWindowChanged(20, &verifyGen) == WindowChangeAction::VerifyFocus);
        unsigned nextGen = 0;
        for (unsigned attempt = 1; attempt <= PasswordFocusState::MaxRetries; ++attempt) {
            CHECK(s.shouldRunScheduledVerifyRetry(verifyGen));
            CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::Failed, &nextGen) == VerifyNextAction::RetryState);
            CHECK(nextGen == s.generation());
            CHECK(s.verifyRetries() == attempt);
            verifyGen = nextGen;
        }
        CHECK(!s.shouldRunScheduledVerifyRetry(verifyGen + 1));
        CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::Failed, &nextGen) == VerifyNextAction::None);
        CHECK(s.isPassword() && !s.isVerifying() && s.suppressKeyVisuals());
    }
    {
        // No answer for an ordinary field: after the retries the keys are shown again.
        PasswordFocusState s;
        s.seedActiveWindow(10);
        s.onFocusGained(":1.5", "/a");
        unsigned verifyGen = 0;
        CHECK(s.onActiveWindowChanged(20, &verifyGen) == WindowChangeAction::VerifyFocus);
        unsigned nextGen = 0;
        for (unsigned attempt = 0; attempt < PasswordFocusState::MaxRetries; ++attempt) {
            CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::Failed, &nextGen) == VerifyNextAction::RetryState);
            verifyGen = nextGen;
        }
        CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::Failed, &nextGen) == VerifyNextAction::None);
        CHECK(!s.suppressKeyVisuals());
    }
    {
        // The field is gone or a stale answer arrived.
        PasswordFocusState s;
        s.seedActiveWindow(10);
        focusPassword(s);
        unsigned verifyGen = 0;
        CHECK(s.onActiveWindowChanged(20, &verifyGen) == WindowChangeAction::VerifyFocus);
        CHECK(s.onVerifyStateResult(verifyGen + 3, VerifyStateOutcome::NotFocused) == VerifyNextAction::None);
        CHECK(s.isPassword());
        CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::TargetGone) == VerifyNextAction::None);
        CHECK(!s.isPassword());
    }
    {
        // A field that is not a password one is dropped on a window switch.
        PasswordFocusState s;
        s.seedActiveWindow(10);
        s.onFocusGained(":1.5", "/a");
        unsigned verifyGen = 0;
        CHECK(s.onActiveWindowChanged(20, &verifyGen) == WindowChangeAction::VerifyFocus);
        unsigned nextGen = 0;
        CHECK(s.onVerifyStateResult(verifyGen, VerifyStateOutcome::Focused, &nextGen) == VerifyNextAction::QueryRole);
        CHECK(s.onRoleResult(nextGen, 75));
        CHECK(!s.suppressKeyVisuals());
        CHECK(s.onActiveWindowChanged(30, &verifyGen) == WindowChangeAction::Cleared);
    }
    {
        PasswordFocusState s;
        s.seedActiveWindow(10);
        CHECK(s.hasActiveWindow());
        s.resetActiveWindowTracking();
        CHECK(!s.hasActiveWindow());
    }

    // 8. The "focused" bit of the answer (bit 12 of the first 32-bit word).
    {
        const uint32_t focused[] = { (1u << 12) | (1u << 8), 0u };
        const uint32_t notFocused[] = { (1u << 8), 0u };
        CHECK(PasswordFocusState::stateBitSetContains(focused, 2, PasswordFocusState::FocusedStateBit));
        CHECK(!PasswordFocusState::stateBitSetContains(notFocused, 2, PasswordFocusState::FocusedStateBit));
        CHECK(!PasswordFocusState::stateBitSetContains(notFocused, 1, 40));   // bit 40 lies in the second word
        const uint32_t second[] = { 0u, 1u << 8 };
        CHECK(PasswordFocusState::stateBitSetContains(second, 2, 40));
        CHECK(!PasswordFocusState::stateBitSetContains(nullptr, 2, 12));
    }

    // 9. A scheduled retry is run only while its request is the current one.
    {
        PasswordFocusState s;
        unsigned retryGen = 0;
        unsigned gen = s.onFocusGained(":1.5", "/a");
        CHECK(!s.shouldRunScheduledRoleRetry(gen + 1));
        CHECK(s.onRoleFailed(gen, false, &retryGen) == RoleFailureAction::RetryRole);
        CHECK(s.shouldRunScheduledRoleRetry(retryGen));
        s.clear();
        CHECK(!s.shouldRunScheduledRoleRetry(retryGen));
        CHECK(!s.onRoleResult(retryGen, kPasswordRole));
    }

    std::cout << "password_focus_test: " << (g_checks - g_failed) << "/" << g_checks << " checks passed\n";
    return g_failed == 0 ? 0 : 1;
}
