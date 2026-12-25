// Process 1. When it ends, the whole computer stops, and Linux never takes its memory away. So it does
// nothing but to start the menu in a process of its own, and to start it again when it has ended, for
// whatever reason.
#pragma once

namespace boot {

// `ended`: how many have ended before this one, or more.
using MenuProcess = void (*)(int ended);

[[noreturn]] void keep_running(MenuProcess menu);

}  // namespace boot
