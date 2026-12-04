#include "sys/thread_priority.hpp"

#include <linux/ioprio.h>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>

namespace canlog {

std::string make_current_thread_idle() {
    std::string failed;
    const sched_param param{};
    // 0: the calling thread.
    if (::sched_setscheduler(0, SCHED_IDLE, &param) != 0) {
        failed += "SCHED_IDLE: " + std::system_category().message(errno);
    }
    if (::syscall(SYS_ioprio_set, IOPRIO_WHO_PROCESS, 0, IOPRIO_PRIO_VALUE(IOPRIO_CLASS_IDLE, 0)) !=
        0) {
        failed += std::string(failed.empty() ? "" : "; ") +
                  "IOPRIO_CLASS_IDLE: " + std::system_category().message(errno);
    }
    return failed;
}

}  // namespace canlog
