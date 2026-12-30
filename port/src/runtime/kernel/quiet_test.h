#pragma once
#include <cstdlib>
// TTT2_QUIET=1 (tests): the game runs beside whatever the player is doing. Its window starts minimized and never takes the
// focus, and no controller is opened or shaken: only injected presses steer it.
inline bool QuietTest()
{
    static const bool on = [] { const char* e = std::getenv("TTT2_QUIET"); return e && *e == '1'; }();
    return on;
}
