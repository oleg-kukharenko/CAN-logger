// Background work must not take the processor or the card from the receiver.
#pragma once

#include <string>

namespace canlog {

// Puts the calling thread into the idle classes of the scheduler (SCHED_IDLE)
// and of the disk (IOPRIO_CLASS_IDLE): it runs only when nothing else wants
// to. Allowed without privileges. Returns what failed, empty on success.
std::string make_current_thread_idle();

}  // namespace canlog
