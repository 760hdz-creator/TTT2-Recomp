// Puts the game into the player's Steam library as a "non-Steam game", with pictures for the library.
// Steam keeps these in userdata\<account>\config\shortcuts.vdf, reads that file when it starts and writes it when it
// closes, so Steam must not run while the game is added.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace steam {

struct Picture { std::wstring ending; const void* data; size_t size; };     // "p.jpg", "_hero.jpg"...: after the id of the entry

bool Found();                                                               // Steam is installed here
bool Runs();
bool Added(const std::filesystem::path& exe);                               // the last used account has this exe already
// Adds `exe` for the account that used Steam last. The old file is kept beside it (.before-ttt2). False with `error`.
bool Add(const std::filesystem::path& exe, const std::string& name, const std::vector<Picture>& pictures, std::wstring& error);
bool Close();                                                               // asks Steam to close and waits (up to 40 s)
void Start();

} // namespace steam
