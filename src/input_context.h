#pragma once

#include <cstdint>

namespace rex::hid {
class IInputSystem;
}  // namespace rex::hid

namespace crackdown::input_context {

// Call on the UI thread once input exists, and before it goes away.
void Install(rex::hid::IInputSystem& input);
void Uninstall();

// Sets the keyboard layer for the game's next read of pad 0. Guest thread.
void BeforeTitlePadRead(uint8_t* base);

}  // namespace crackdown::input_context
