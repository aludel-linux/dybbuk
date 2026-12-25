#pragma once

namespace boot {

// The first process of the small Linux: keeps the menu running. Never comes back.
[[noreturn]] void run_as_init();
// The menu itself, in a process of its own; `ended`: how many have ended before it. It jumps, restarts or
// switches off; when it comes back or throws, it has failed.
void run_menus(int ended);

}  // namespace boot
