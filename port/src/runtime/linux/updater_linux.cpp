// Linux: no in-game updates. The Windows updater downloads and runs ttt2_setup.exe, which does not
// apply here; Options -> UPDATES says so instead of offering anything.
#include "updater.h"

namespace updater {
namespace {
Status Unavailable()
{
    Status s;
    s.state = State::Failed;
    s.error = "in-game updates are Windows-only; get new Linux builds from the releases page";
    return s;
}
const std::string kNone;
}
const char* CurrentVersion() { return TTT2_VERSION_STR; }
const std::string& Repo() { static const std::string repo = TTT2_UPDATE_REPO; return repo; }
const std::string& ForgeRepo() { return kNone; }
Status Get() { return Unavailable(); }
void Check() {}
void Download() {}
bool CanInstall() { return false; }
bool Install(std::string& error) { error = Unavailable().error; return false; }
} // namespace updater
