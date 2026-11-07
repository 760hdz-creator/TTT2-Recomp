// test_updater: the in-game updater (kernel/updater.cpp) against the real release sources. Checks for
// an update and prints the result; with --download also downloads the offered installer (never installs).
// The sources and the version come from the environment:
//   TTT2_SETTINGS_INI=<absolute path>   [Update] Repo= / GitHubRepo= override the built-in sources
//   TTT2_VERSION_OVERRIDE=<version>     pretend to be that build
//
//   test_updater [--download]           exit code 0 = the check (and download) ended without Failed
//
// Built by hand from a VS x64 developer prompt (not part of the game's CMake build), e.g.:
//   cl /nologo /std:c++17 /EHsc /O2 /W3 /I port\src\runtime\kernel
//      /DTTT2_VERSION_STR=\"0.2.9\" /DTTT2_UPDATE_REPO=\"octagram-labs-group/TTT2-Recomp\"
//      /DTTT2_UPDATE_GITHUB_REPO=\"8gramlabs/TTT2-Recomp\"
//      port\tools\test_updater.cpp port\src\runtime\kernel\updater.cpp /Fe<out>\test_updater.exe /Fo<out>\ (a folder)
#include "updater.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace {

const char* Name(updater::State s)
{
    using S = updater::State;
    switch (s)
    {
    case S::Idle: return "Idle";
    case S::Checking: return "Checking";
    case S::UpToDate: return "UpToDate";
    case S::Available: return "Available";
    case S::Failed: return "Failed";
    case S::Downloading: return "Downloading";
    case S::Downloaded: return "Downloaded";
    }
    return "?";
}

updater::Status WaitWhile(updater::State busy)
{
    for (;;)
    {
        const updater::Status st = updater::Get();
        if (st.state != busy) return st;
        Sleep(100);
    }
}

void Print(const char* what, const updater::Status& st)
{
    std::printf("%s: state=%s latest=\"%s\" title=\"%s\" source=\"%s\" error=\"%s\"%s percent=%d\n", what, Name(st.state),
                st.latest.c_str(), st.title.c_str(), st.source.c_str(), st.error.c_str(),
                st.state == updater::State::Failed ? (st.download ? " (in the download)" : " (in the check)") : "", st.percent);
    std::fflush(stdout);
}

} // namespace

int main(int argc, char** argv)
{
    const bool download = argc > 1 && std::strcmp(argv[1], "--download") == 0;
    std::printf("this build %s, GitLab \"%s\", GitHub \"%s\"\n", updater::CurrentVersion(), updater::Repo().c_str(),
                updater::GitHubRepo().c_str());
    std::fflush(stdout);
    updater::Check();
    updater::Status st = WaitWhile(updater::State::Checking);
    Print("check", st);
    if (download && st.state == updater::State::Available)
    {
        updater::Download();
        st = WaitWhile(updater::State::Downloading);
        Print("download", st);
    }
    return st.state == updater::State::Failed ? 1 : 0;
}
