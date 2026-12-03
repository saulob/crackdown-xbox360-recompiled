#pragma once

namespace crackdown {

// Counts a main-loop frame of the title (called from the frame hook).
void NoteGuestFrame();

// Starts a thread that watches the window (native handle) and the title's frames. When the window stops answering
// messages, or the title stops producing frames, for several seconds, it appends a delimited hang report with the call
// stack of every thread to the active session log. Windows only; a no-op elsewhere.
void StartHangWatchdog(void* native_window);

}  // namespace crackdown
