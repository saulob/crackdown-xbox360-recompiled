#pragma once

namespace crackdown {

// Counts a main-loop frame of the title (called from the frame hook).
void NoteGuestFrame();

// Starts a thread that watches the window (native handle) and the title's frames. When the window stops answering
// messages, or the title stops producing frames, for several seconds, it appends a delimited hang report to the active
// session log. Windows adds the call stack of every thread; elsewhere only the frame stall is reported.
void StartHangWatchdog(void* native_window);

// Stops the watcher before the window host goes away. Windows' watcher ends with its window.
void StopHangWatchdog();

}  // namespace crackdown
