#pragma once

#include <cstdint>

#include "be_bytes.h"
#include "guest_hooks.h"
#include "guest_layout.h"
#include "lockstep_timing.h"

namespace crackdown {

// A failed network holds every co-op tick for good, and the title only leaves it from its error dialog, which a held
// game may never tick. This takes that dialog's own OK path, and its leave path if the game is then still held.
class SessionExit {
 public:
  enum class Step { kNone, kAccept, kLeave };

  static constexpr double kGraceSeconds = 1.5;
  // Long enough for the save the OK path may run before it leaves.
  static constexpr double kFallbackSeconds = 10.0;

  static constexpr uint32_t kNetworkFailedOffset = 13;    // network session
  static constexpr uint32_t kNetworkLeavingOffset = 757;  // network manager
  static constexpr uint32_t kNetworkErrorOffset = 762;    // network manager
  static constexpr uint32_t kDialogStateOffset = 12;
  static constexpr uint32_t kDialogShown = 4;

  // Once per main-loop frame, on the guest's main thread, before the frame runs.
  Step Run(PPCContext& ctx, uint8_t* base, const GuestLayout& layout, const hooks::GuestCalls& calls, double now) {
    const uint32_t session = lockstep::Session(base, layout);
    if (session != session_) *this = SessionExit{session};
    if (!session || done_ == Step::kLeave || !Stuck(base, layout)) return Step::kNone;
    if (!timing_) {
      timing_ = true;
      since_ = now;
    }
    const Step next = done_ == Step::kNone ? Step::kAccept : Step::kLeave;
    if (now - since_ < (next == Step::kAccept ? kGraceSeconds : kFallbackSeconds)) return Step::kNone;

    PPCContext call = ctx;
    calls.network_error_dialog(call, base);
    const uint32_t dialog = call.r3.u32;
    // A dialog on screen is the player's to answer.
    if (!dialog || LoadBE32(lockstep::At(base, dialog + kDialogStateOffset), 0) == kDialogShown) return Step::kNone;
    call = ctx;
    call.r3.u64 = dialog;
    (next == Step::kAccept ? calls.accept_network_error : calls.leave_network_game)(call, base);
    done_ = next;
    since_ = now;
    return next;
  }

  SessionExit() = default;

 private:
  explicit SessionExit(uint32_t session) : session_(session) {}

  static bool Stuck(uint8_t* base, const GuestLayout& layout) {
    const uint32_t network = LoadBE32(lockstep::At(base, layout.network_session), 0);
    const uint32_t manager = LoadBE32(lockstep::At(base, layout.network_manager), 0);
    return network && manager && *lockstep::At(base, network + kNetworkFailedOffset) &&
           !*lockstep::At(base, manager + kNetworkLeavingOffset) && lockstep::Suspended(base, layout);
  }

  uint32_t session_ = 0;
  Step done_ = Step::kNone;
  bool timing_ = false;
  double since_ = 0.0;
};

}  // namespace crackdown
