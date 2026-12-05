// Controller overruns told once per growth of the kernel's counter.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "overrun_watch.hpp"

using canlog::OverrunWatch;

TEST_CASE("overruns: only the growth after the reset is reported, once") {
    OverrunWatch watch;
    watch.reset(2246);  // history of the interface before the port started
    CHECK(watch.grew(2246) == 0);
    CHECK(watch.grew(2250) == 4);
    CHECK(watch.grew(2250) == 0);
    CHECK(watch.grew(2251) == 1);
}

TEST_CASE("overruns: a counter that went down starts a new count") {
    OverrunWatch watch;
    watch.reset(100);
    CHECK(watch.grew(3) == 0);  // the interface was made anew
    CHECK(watch.grew(5) == 2);
}
