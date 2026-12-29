// In-game updates (Options -> UPDATES): the latest release of the port's GitLab project
// (TTT2_UPDATE_REPO, group/project; [Update] Repo= in settings.ini overrides it) and of its copy on
// the 8gram Labs forge, git.8gramlabs.com (TTT2_UPDATE_FORGE_REPO, owner/name; [Update] ForgeRepo=, empty turns it off), both
// asked at once so either may be down; the higher version of the two is compared with this
// build's version (TTT2_VERSION). Only a strictly higher version is offered - never a downgrade, and
// a release with the same number is "already up to date". The release's ttt2_setup.exe is
// downloaded to %LOCALAPPDATA%\TTT2Recomp\update (checked: "MZ", and the forge's size; when
// both sources have that version and the first download fails, the other source's), then
// the game quits and that installer's /update mode replaces the installed files (Windows asks for
// permission) and the game starts again.
#pragma once
#include <string>
#include <vector>

namespace updater {

enum class State { Idle, Checking, UpToDate, Available, Failed, Downloading, Downloaded };

struct Status
{
    State state = State::Idle;
    std::string latest;         // the release's version ("0.1.8"), once checked
    std::string title;          // the release's name
    std::string error;          // Failed: why
    bool download = false;      // Failed: in the download (else in the check)
    std::string source;         // where `latest` comes from ("GitLab" / "Forge")
    int percent = 0;            // Downloading
};

// What is new: the last releases with their notes (Markdown), newest first. For the launcher.
struct Note { std::string version, body; };
void LoadNotes();                                   // in the background; ignored while it runs
std::vector<Note> Notes(bool* loading = nullptr);   // empty: not there yet, or no source answered

const char* CurrentVersion();
const std::string& Repo();          // GitLab
const std::string& ForgeRepo();     // git.8gramlabs.com owner/name; empty: the forge not asked
Status Get();
void Check();                   // in the background; ignored while busy
void Download();                // in the background, after a check found a newer version; after a failed check, checks again
// True when this exe runs from an installed copy (an update can be applied to its folder).
bool CanInstall();
// Starts the installer's update (elevated) with a watcher that restarts the game afterwards.
// On true the caller quits the game at once.
bool Install(std::string& error);

} // namespace updater
