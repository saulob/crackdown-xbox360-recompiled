#pragma once

#include <cstdint>

// System Link is not offered: the host/join menu's last button is hidden and its click handler is never attached.
// A scene attaches a click handler to a control with a call whose first argument is the control's handler slot and whose
// third argument is the handler as a member function pointer (the function address in the high word).
namespace crackdown::system_link {

// The control's handler slot sits this far into the control; the control keeps its XUI element handle 4 bytes in.
inline constexpr uint32_t kSlotInControl = 52;
inline constexpr uint32_t kHandleInControl = 4;

// Whether a handler attachment names the System Link handler of the running guest. `member_pointer` is the register
// the call passes the handler in.
constexpr bool IsSystemLinkHandler(uint64_t member_pointer, uint32_t handler_address) {
  return handler_address != 0 && uint32_t(member_pointer >> 32) == handler_address;
}

// Where the control's element handle is kept, from the handler slot the call passes.
constexpr uint32_t HandleAddress(uint32_t slot) { return slot - kSlotInControl + kHandleInControl; }

}  // namespace crackdown::system_link
