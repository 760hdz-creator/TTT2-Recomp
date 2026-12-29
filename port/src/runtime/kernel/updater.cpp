// In-game updates (see updater.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include "updater.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

#ifndef TTT2_VERSION_STR
#define TTT2_VERSION_STR "0.0.0"
#endif
#ifndef TTT2_UPDATE_REPO
#define TTT2_UPDATE_REPO ""
#endif
#ifndef TTT2_UPDATE_FORGE_REPO
#define TTT2_UPDATE_FORGE_REPO ""
#endif

namespace updater {
namespace {

// One source's installer for the offered version.
struct Source
{
    std::string name;                   // "GitLab" / "Forge"
    std::string url, digest;            // the setup asset's download URL and "sha256:<hex>" (when the source gives one)
    uint64_t size = 0;                  // the forge only
};

std::mutex g_mutex;
Status g_status;
Source g_source, g_fallback;            // the chosen source; the other one when it offers the same version
std::wstring g_setupPath;               // the downloaded installer

std::wstring Wide(const std::string& s)
{
    std::wstring w(s.size() + 1, L'\0');
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), int(w.size()));
    w.resize(n > 0 ? size_t(n - 1) : 0);
    return w;
}

std::wstring Folder(const wchar_t* sub)
{
    wchar_t dir[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    std::wstring path = (n && n < MAX_PATH) ? dir : L".";
    path += L"\\TTT2Recomp";
    CreateDirectoryW(path.c_str(), nullptr);
    path += sub;
    CreateDirectoryW(path.c_str(), nullptr);
    return path;
}

// ---- a minimal JSON reader (the release object: strings, numbers, objects, arrays, literals)
struct Json
{
    enum Kind { Null, Bool, Number, String, Array, Object } kind = Null;
    std::string text;                                   // String; Number as written
    std::vector<Json> items;                            // Array
    std::map<std::string, Json> fields;                 // Object
    const Json& operator[](const char* key) const
    {
        static const Json none;
        const auto it = fields.find(key);
        return it == fields.end() ? none : it->second;
    }
};

struct Parser
{
    const std::string& s;
    size_t p = 0;
    bool ok = true;
    void Space() { while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p; }
    std::string Str()
    {
        std::string out;
        ++p;                                              // opening quote
        while (p < s.size() && s[p] != '"')
        {
            char c = s[p++];
            if (c == '\\' && p < s.size())
            {
                c = s[p++];
                switch (c)
                {
                case 'n': out += '\n'; continue;
                case 't': out += '\t'; continue;
                case 'r': continue;
                case 'b': case 'f': continue;
                case 'u':
                {
                    const unsigned cp = p + 4 <= s.size() ? unsigned(std::strtoul(s.substr(p, 4).c_str(), nullptr, 16)) : 0;
                    p += 4;
                    if (cp < 0x80) out += char(cp);
                    else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
                    else { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
                    continue;
                }
                default: break;                           // \" \\ \/
                }
            }
            out += c;
        }
        ++p;                                              // closing quote
        return out;
    }
    Json Value(int depth = 0)
    {
        Json v;
        Space();
        if (p >= s.size() || depth > 32) { ok = false; return v; }
        const char c = s[p];
        if (c == '{')
        {
            v.kind = Json::Object;
            ++p;
            Space();
            if (p < s.size() && s[p] == '}') { ++p; return v; }
            while (ok && p < s.size())
            {
                Space();
                if (s[p] != '"') { ok = false; break; }
                const std::string key = Str();
                Space();
                if (p >= s.size() || s[p] != ':') { ok = false; break; }
                ++p;
                v.fields[key] = Value(depth + 1);
                Space();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == '}') { ++p; break; }
                ok = false;
            }
        }
        else if (c == '[')
        {
            v.kind = Json::Array;
            ++p;
            Space();
            if (p < s.size() && s[p] == ']') { ++p; return v; }
            while (ok && p < s.size())
            {
                v.items.push_back(Value(depth + 1));
                Space();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == ']') { ++p; break; }
                ok = false;
            }
        }
        else if (c == '"') { v.kind = Json::String; v.text = Str(); }
        else
        {
            const size_t start = p;
            while (p < s.size() && s[p] != ',' && s[p] != '}' && s[p] != ']' && !std::isspace(static_cast<unsigned char>(s[p]))) ++p;
            v.text = s.substr(start, p - start);
            v.kind = v.text == "null" ? Json::Null : (v.text == "true" || v.text == "false") ? Json::Bool : Json::Number;
        }
        return v;
    }
};

// ---- versions: up to four numbers ("0.1.7", "v0.1.8", "TTT2 Installer 0.1.7.1")
std::vector<int> VersionIn(const std::string& text)
{
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (!std::isdigit(static_cast<unsigned char>(text[i])) || (i && std::isdigit(static_cast<unsigned char>(text[i - 1])))) continue;
        std::vector<int> parts;
        size_t p = i;
        while (parts.size() < 4 && p < text.size() && std::isdigit(static_cast<unsigned char>(text[p])))
        {
            int n = 0;
            while (p < text.size() && std::isdigit(static_cast<unsigned char>(text[p]))) n = n * 10 + (text[p++] - '0');
            parts.push_back(n);
            if (p + 1 < text.size() && text[p] == '.' && std::isdigit(static_cast<unsigned char>(text[p + 1]))) ++p;
            else break;
        }
        if (parts.size() >= 2) { parts.resize(4, 0); return parts; }
    }
    return {};
}
std::string VersionText(std::vector<int> v)
{
    while (v.size() > 3 && v.back() == 0) v.pop_back();
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? "." : "") + std::to_string(v[i]);
    return s;
}

// ---- HTTPS GET through WinHTTP (redirects followed); `sink` gets the body in chunks. `name` (the
// source, "GitLab") is for the error texts.
template <typename Sink>
bool Get(const std::wstring& url, const wchar_t* accept, const std::string& name, std::string& error, uint64_t& length, Sink sink)
{
    URL_COMPONENTS u{ sizeof u };
    wchar_t host[256] = {}, path[2048] = {};
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.lpszUrlPath = path; u.dwUrlPathLength = 2048;
    wchar_t extra[2048] = {};
    u.lpszExtraInfo = extra; u.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) { error = "bad address"; return false; }
    struct Handle { HINTERNET h; ~Handle() { if (h) WinHttpCloseHandle(h); } };
    Handle session{ WinHttpOpen(L"TTT2Recomp-Updater/" TTT2_VERSION_STR, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0) };
    if (!session.h) { error = "no internet access"; return false; }
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
    Handle connect{ WinHttpConnect(session.h, host, u.nPort, 0) };
    const std::wstring object = std::wstring(path) + extra;
    Handle request{ connect.h ? WinHttpOpenRequest(connect.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                   WINHTTP_DEFAULT_ACCEPT_TYPES, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                              : nullptr };
    if (!request.h) { error = "could not connect to " + std::string(host, host + wcslen(host)); return false; }
    std::wstring headers = L"Accept: ";
    headers += accept;
    headers += L"\r\n";
    if (!WinHttpSendRequest(request.h, headers.c_str(), DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
    {
        error = name + " did not answer (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
    if (status == 404) { error = "no release found"; return false; }
    if (status == 403 || status == 429) { error = name + " is limiting requests; try again later"; return false; }
    if (status != 200) { error = name + " answered " + std::to_string(status); return false; }
    wchar_t len[32] = {};
    size = sizeof len;
    length = WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, len, &size, nullptr) ? _wcstoui64(len, nullptr, 10) : 0;
    std::vector<char> buffer(1 << 16);
    for (;;)
    {
        DWORD got = 0;
        if (!WinHttpReadData(request.h, buffer.data(), DWORD(buffer.size()), &got)) { error = "the download broke off"; return false; }
        if (!got) return true;
        if (!sink(buffer.data(), size_t(got))) { error = "could not save the download"; return false; }
    }
}

void Set(State state, const std::string& error = {})
{
    std::lock_guard l(g_mutex);
    g_status.state = state;
    g_status.error = error;
}

// One source's latest release: its version and installer, or why there is none.
struct Candidate
{
    Source source;                      // url empty: the release has no installer
    std::vector<int> version;
    std::string title, error;
    bool Strong() const { return source.size && source.digest.compare(0, 7, "sha256:") == 0; }
};

std::string Lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool IsExe(const std::string& t) { return t.size() > 4 && t.compare(t.size() - 4, 4, ".exe") == 0; }

// A few words for an error, for a message naming both sources (one menu line; the log keeps the full text).
std::string Short(const std::string& error)
{
    static const char* const forms[][2] = {
        { "did not answer", "no answer" },          { "could not connect", "no connection" },
        { "limiting requests", "rate limited" },    { "no release found", "no release" },
        { "no version number", "no version number" }, { "no installer", "no installer" },
        { "unexpected answer", "bad answer" },      { "checksum", "bad checksum" },
        { "not an installer", "not an installer" }, { "incomplete", "incomplete" },
        { "broke off", "broke off" },               { "could not save", "could not save" },
        { "could not write", "could not save" },    { "no internet", "no internet" },
    };
    for (const auto& f : forms)
        if (error.find(f[0]) != std::string::npos) return f[1];
    if (const size_t at = error.find(" answered "); at != std::string::npos) return "HTTP " + error.substr(at + 10);
    return error;
}

// Failures of one or both sources as one message: one source in full ("GitLab: no release found",
// "GitLab is limiting requests; ..."), two in short ("GitLab: no answer; Forge: no release").
std::string Joined(const std::vector<std::pair<std::string, std::string>>& failures)
{
    if (failures.size() == 1)
    {
        const auto& [name, error] = failures[0];
        return error.compare(0, name.size(), name) == 0 ? error : name + ": " + error;
    }
    std::string out;
    for (const auto& [name, error] : failures) out += (out.empty() ? "" : "; ") + name + ": " + Short(error);
    return out;
}

// Fetches and reads one source's latest release (GitLab when `gitlab`, else the 8gram Labs forge,
// git.8gramlabs.com, a Forgejo whose API answers like GitHub's). Touches no shared state.
Candidate Fetch(bool gitlab)
{
    Candidate c;
    c.source.name = gitlab ? "GitLab" : "Forge";
    std::wstring url;
    if (gitlab)
    {
        // GitLab wants the project path URL-encoded ("group/sub/name" -> "group%2Fsub%2Fname").
        std::string project;
        for (const char ch : Repo()) project += ch == '/' ? std::string("%2F") : std::string(1, ch);
        url = L"https://gitlab.com/api/v4/projects/" + Wide(project) + L"/releases/permalink/latest";
    }
    else
        url = L"https://git.8gramlabs.com/api/v1/repos/" + Wide(ForgeRepo()) + L"/releases/latest"; // skips drafts and pre-releases
    std::string body;
    uint64_t length = 0;
    if (!Get(url, L"application/json", c.source.name, c.error, length,
             [&](const char* d, size_t n) { body.append(d, n); return body.size() < (8u << 20); }))
        return c;
    Parser parser{ body };
    const Json release = parser.Value();
    if (!parser.ok || release.kind != Json::Object) { c.error = c.source.name + " sent an unexpected answer"; return c; }
    c.title = release["name"].text;
    // The version: the tag when it holds one ("v0.1.8"), else the release name ("TTT2 Installer 0.1.8").
    c.version = VersionIn(release["tag_name"].text);
    if (c.version.empty()) c.version = VersionIn(c.title);
    if (c.version.empty()) { c.error = "the latest release has no version number"; return c; }
    const Json* asset = nullptr;
    if (gitlab)
    {
        // The installer: a release link (assets.links; assets.sources are the source archives) named
        // ttt2_setup.exe, else the first .exe - by name, or by address when the name has no extension.
        for (const Json& a : release["assets"]["links"].items)
        {
            const std::string name = Lower(a["name"].text);
            const bool exe = IsExe(name) || IsExe(Lower(a["url"].text)) || IsExe(Lower(a["direct_asset_url"].text));
            if (name == "ttt2_setup.exe" || (!asset && exe)) asset = &a;
        }
        if (asset)
        {
            c.source.url = (*asset)["direct_asset_url"].text;
            if (c.source.url.empty()) c.source.url = (*asset)["url"].text;
        }                               // GitLab release links carry no checksum or size
    }
    else
    {
        for (const Json& a : release["assets"].items)
        {
            const std::string name = Lower(a["name"].text);
            if (name == "ttt2_setup.exe" || (!asset && IsExe(name))) asset = &a;
        }
        if (asset)
        {
            c.source.url = (*asset)["browser_download_url"].text;
            c.source.digest = (*asset)["digest"].text;          // "sha256:<hex>" if ever sent; absent or null: no checksum
            c.source.size = std::strtoull((*asset)["size"].text.c_str(), nullptr, 10);
        }
    }
    return c;
}

void CheckNow()
{
    const bool gitlab = !Repo().empty(), forge = !ForgeRepo().empty();
    if (!gitlab && !forge) { Set(State::Failed, "no update source in this build"); return; }
    // Both sources at once; either may be down (each bounded by Get's timeouts).
    Candidate lab, hub;
    std::thread labThread, hubThread;
    if (gitlab) labThread = std::thread([&] { lab = Fetch(true); });
    if (forge) hubThread = std::thread([&] { hub = Fetch(false); });
    if (labThread.joinable()) labThread.join();
    if (hubThread.joinable()) hubThread.join();
    std::vector<Candidate*> answered;
    std::vector<std::pair<std::string, std::string>> failures;     // source, error
    for (Candidate* c : { gitlab ? &lab : nullptr, forge ? &hub : nullptr })
    {
        if (!c) continue;
        if (c->error.empty())
        {
            std::fprintf(stderr, "[update] %s: release %s%s\n", c->source.name.c_str(), VersionText(c->version).c_str(),
                         c->source.url.empty() ? ", no installer" : c->Strong() ? ", installer with size and checksum" : ", installer");
            answered.push_back(c);
        }
        else
        {
            std::fprintf(stderr, "[update] %s: %s\n", c->source.name.c_str(), c->error.c_str());
            failures.emplace_back(c->source.name, c->error);
        }
    }
    const std::vector<int> current = VersionIn(CurrentVersion());
    std::lock_guard l(g_mutex);
    g_source = g_fallback = Source{};
    if (answered.empty())
    {
        g_status.state = State::Failed;
        g_status.error = Joined(failures);
        g_status.latest.clear();
        g_status.title.clear();
        g_status.source.clear();
        std::fprintf(stderr, "[update] check failed: %s\n", g_status.error.c_str());
        return;
    }
    // The higher version wins. For the same version: the forge (its size is checked, and its downloads
    // are counted on the site), else GitLab; the other one stays as the download's fallback.
    std::vector<int> latest;
    for (const Candidate* c : answered) latest = (std::max)(latest, c->version);
    std::vector<const Candidate*> offers;
    for (const Candidate* c : answered)
        if (c->version == latest) offers.push_back(c);
    const auto rank = [](const Candidate* c) { return c->source.name == "Forge" ? 0 : 1; };
    std::sort(offers.begin(), offers.end(), [&](const Candidate* a, const Candidate* b) { return rank(a) < rank(b); });
    std::stable_partition(offers.begin(), offers.end(), [](const Candidate* c) { return !c->source.url.empty(); });
    g_status.title = offers[0]->title;
    g_status.latest = VersionText(latest);
    g_status.source = offers[0]->source.name;
    // Strictly newer only: an equal or older release never replaces this build.
    if (!(latest > current))
    {
        g_status.state = State::UpToDate;
        std::fprintf(stderr, "[update] latest release %s, this build %s: up to date\n", g_status.latest.c_str(), CurrentVersion());
        return;
    }
    if (offers[0]->source.url.empty())
    {
        g_status.state = State::Failed;
        g_status.error = offers[0]->source.name + "'s release has no installer";
        std::fprintf(stderr, "[update] %s: %s\n", g_status.latest.c_str(), g_status.error.c_str());
        return;
    }
    g_source = offers[0]->source;
    if (offers.size() > 1 && !offers[1]->source.url.empty()) g_fallback = offers[1]->source;
    g_status.state = State::Available;
    std::fprintf(stderr, "[update] %s available from %s (this build %s): %s\n", g_status.latest.c_str(), g_source.name.c_str(),
                 CurrentVersion(), g_source.url.c_str());
    if (!g_fallback.url.empty()) std::fprintf(stderr, "[update] fallback %s: %s\n", g_fallback.name.c_str(), g_fallback.url.c_str());
}

std::vector<Note> g_notes;
bool g_notesLoading = false;

void LoadNotesNow()
{
    std::vector<Note> notes;
    for (const bool gitlab : { false, true })
    {
        if ((gitlab ? Repo() : ForgeRepo()).empty() || !notes.empty()) continue;
        std::string project;
        for (const char ch : Repo()) project += ch == '/' ? std::string("%2F") : std::string(1, ch);
        const std::wstring url = gitlab ? L"https://gitlab.com/api/v4/projects/" + Wide(project) + L"/releases?per_page=8"
                                        : L"https://git.8gramlabs.com/api/v1/repos/" + Wide(ForgeRepo()) + L"/releases?draft=false&pre-release=false&limit=8";
        std::string body, error;
        uint64_t length = 0;
        if (!Get(url, L"application/json", gitlab ? "GitLab" : "Forge", error, length,
                 [&](const char* d, size_t n) { body.append(d, n); return body.size() < (8u << 20); }))
        {
            std::fprintf(stderr, "[update] notes: %s\n", error.c_str());
            continue;
        }
        Parser parser{ body };
        const Json list = parser.Value();
        if (!parser.ok) continue;
        for (const Json& r : list.items)
            if (const std::vector<int> v = VersionIn(r["tag_name"].text); !v.empty())
                notes.push_back({ VersionText(v), r[gitlab ? "description" : "body"].text });
        std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return VersionIn(a.version) > VersionIn(b.version); });
    }
    std::lock_guard l(g_mutex);
    if (!notes.empty()) g_notes = std::move(notes);
    g_notesLoading = false;
}

std::string Sha256Hex(const std::wstring& path)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::string hex;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0)
    {
        std::vector<UCHAR> buffer(1 << 20);
        DWORD got = 0;
        while (ReadFile(f, buffer.data(), DWORD(buffer.size()), &got, nullptr) && got) BCryptHashData(hash, buffer.data(), got, 0);
        UCHAR digest[32];
        if (BCryptFinishHash(hash, digest, 32, 0) == 0)
            for (UCHAR b : digest) { char t[3]; std::snprintf(t, 3, "%02x", b); hex += t; }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return hex;
}

// Downloads one source's installer to `part`; false with `error` when it fails or does not check out.
bool DownloadFrom(const Source& source, const std::wstring& part, uint64_t& done, std::string& error)
{
    HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { error = "could not write the download"; return false; }
    uint64_t length = 0;
    done = 0;
    bool exe = true;                    // GitLab gives no size or checksum: at least require a Windows program ("MZ")
    const bool ok = Get(Wide(source.url), L"application/octet-stream", source.name, error, length, [&](const char* d, size_t n) {
        if (done == 0 && (n < 2 || d[0] != 'M' || d[1] != 'Z')) { exe = false; return false; }
        DWORD put = 0;
        if (!WriteFile(f, d, DWORD(n), &put, nullptr) || put != n) return false;
        done += n;
        const uint64_t total = length ? length : source.size;
        std::lock_guard l(g_mutex);
        g_status.percent = total ? int((std::min)(done * 100 / total, uint64_t(99))) : 0;
        return true;
    });
    CloseHandle(f);
    if (!exe) error = "the download is not an installer; release private?";
    if (ok && ((source.size && done != source.size) || (length && done != length))) { error = "the download is incomplete"; }
    if (ok && error.empty() && source.digest.compare(0, 7, "sha256:") == 0 && Sha256Hex(part) != Lower(source.digest.substr(7)))
        error = "the download is damaged (checksum mismatch)";
    if (ok && error.empty()) return true;
    DeleteFileW(part.c_str());
    return false;
}

void DownloadNow()
{
    Source sources[2];
    std::string version;
    {
        std::lock_guard l(g_mutex);
        sources[0] = g_source; sources[1] = g_fallback; version = g_status.latest;
    }
    const std::wstring path = Folder(L"\\update") + L"\\ttt2_setup_" + Wide(version) + L".exe";
    const std::wstring part = path + L".part";
    // The chosen source first; when that fails, the other source's copy of the same version.
    // The state stays Downloading in between (each state change shows a message box).
    std::vector<std::pair<std::string, std::string>> failures;     // source, error
    const Source* used = nullptr;
    uint64_t done = 0;
    for (const Source& source : sources)
    {
        if (source.url.empty()) continue;
        {
            std::lock_guard l(g_mutex);
            g_status.percent = 0;
        }
        std::string error;
        if (DownloadFrom(source, part, done, error)) { used = &source; break; }
        std::fprintf(stderr, "[update] download from %s failed: %s\n", source.name.c_str(), error.c_str());
        failures.emplace_back(source.name, error);
    }
    const auto fail = [](const std::string& error) {
        std::lock_guard l(g_mutex);
        g_status.state = State::Failed;
        g_status.error = error;
        g_status.download = true;
    };
    if (!used) { fail(failures.empty() ? "nothing to download" : Joined(failures)); return; }
    DeleteFileW(path.c_str());
    if (!MoveFileW(part.c_str(), path.c_str())) { fail("could not save the download"); return; }
    std::lock_guard l(g_mutex);
    g_setupPath = path;
    g_status.percent = 100;
    g_status.state = State::Downloaded;
    std::fprintf(stderr, "[update] %s downloaded from %s (%llu bytes%s)\n", version.c_str(), used->name.c_str(), (unsigned long long)done,
                 used->digest.compare(0, 7, "sha256:") == 0 ? ", checksum verified" : "");
}

std::wstring ExeDir(std::wstring* exe = nullptr)
{
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir = self;
    if (exe) *exe = dir;
    dir.resize(dir.find_last_of(L'\\'));
    return dir;
}

std::string Base64(const std::string& bytes)
{
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3)
    {
        const uint32_t n = (uint8_t(bytes[i]) << 16) | (i + 1 < bytes.size() ? uint8_t(bytes[i + 1]) << 8 : 0) |
                           (i + 2 < bytes.size() ? uint8_t(bytes[i + 2]) : 0);
        out += t[(n >> 18) & 63];
        out += t[(n >> 12) & 63];
        out += i + 1 < bytes.size() ? t[(n >> 6) & 63] : '=';
        out += i + 2 < bytes.size() ? t[n & 63] : '=';
    }
    return out;
}

std::wstring PsQuote(const std::wstring& s)
{
    std::wstring q = L"'";
    for (wchar_t c : s) { if (c == L'\'') q += L'\''; q += c; }
    return q + L"'";
}

} // namespace

// TTT2_VERSION_OVERRIDE=<version> (tests): pretend to be another build, e.g. an older one to try
// the download and install path against the current release.
const char* CurrentVersion()
{
    static const char* v = [] { const char* e = std::getenv("TTT2_VERSION_OVERRIDE"); return e && *e ? e : TTT2_VERSION_STR; }();
    return v;
}

namespace {
// [Update] <key>= in settings.ini overrides the build's value (TTT2_SETTINGS_INI for tests); an
// empty value turns that source off.
std::string Setting(const char* key, const char* fallback)
{
    std::string ini;
    if (const char* e = std::getenv("TTT2_SETTINGS_INI"); e && *e) ini = e;
    else
    {
        char dir[MAX_PATH] = {};
        const DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", dir, MAX_PATH);
        ini = std::string(n && n < MAX_PATH ? dir : ".") + "\\TTT2Recomp\\settings.ini";
    }
    char value[256] = {};
    GetPrivateProfileStringA("Update", key, fallback, value, sizeof value, ini.c_str());
    return std::string(value);
}
} // namespace

const std::string& Repo()
{
    // [Update] Repo=group/project
    static const std::string repo = Setting("Repo", TTT2_UPDATE_REPO);
    return repo;
}

const std::string& ForgeRepo()
{
    // [Update] ForgeRepo=owner/name on git.8gramlabs.com (empty turns the forge off)
    static const std::string repo = Setting("ForgeRepo", TTT2_UPDATE_FORGE_REPO);
    return repo;
}

Status Get() { std::lock_guard l(g_mutex); return g_status; }

void LoadNotes()
{
    {
        std::lock_guard l(g_mutex);
        if (g_notesLoading) return;
        g_notesLoading = true;
    }
    std::thread(LoadNotesNow).detach();
}
std::vector<Note> Notes(bool* loading)
{
    std::lock_guard l(g_mutex);
    if (loading) *loading = g_notesLoading;
    return g_notes;
}

void Check()
{
    {
        std::lock_guard l(g_mutex);
        if (g_status.state == State::Checking || g_status.state == State::Downloading) return;
        g_status.state = State::Checking;
        g_status.error.clear();
        g_status.download = false;
    }
    std::thread(CheckNow).detach();
}

void Download()
{
    {
        std::lock_guard l(g_mutex);
        if (g_status.state != State::Available && g_status.state != State::Failed) return;
        if (!g_source.url.empty())      // a newer version found (Available, or Failed in its download)
        {
            g_status.state = State::Downloading;
            g_status.percent = 0;
            g_status.error.clear();
            g_status.download = false;
            std::thread(DownloadNow).detach();
            return;
        }
    }
    Check();                            // a failed check: nothing to download yet, so check again
}

bool CanInstall()
{
    const std::wstring dir = ExeDir();
    return GetFileAttributesW((dir + L"\\game\\tekken.img").c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool Install(std::string& error)
{
    std::wstring setup;
    {
        std::lock_guard l(g_mutex);
        if (g_status.state != State::Downloaded) { error = "nothing downloaded"; return false; }
        setup = g_setupPath;
    }
    if (!CanInstall()) { error = "this copy is not an installed game"; return false; }
    std::wstring exe;
    const std::wstring dir = ExeDir(&exe);
    // A hidden PowerShell waits for the game to close, runs the installer's /update elevated
    // (Windows asks), then starts the game again - also when the update was declined or failed.
    const std::wstring script =
        L"$ErrorActionPreference = 'Stop'\n"
        L"Wait-Process -Id " + std::to_wstring(GetCurrentProcessId()) + L" -ErrorAction SilentlyContinue\n"
        L"$shell = New-Object -ComObject WScript.Shell\n"
        L"try {\n"
        L"  $p = Start-Process -FilePath " + PsQuote(setup) + L" -ArgumentList @('/update', " + PsQuote(L"\"" + dir + L"\"") +
        L") -Verb RunAs -Wait -PassThru\n"
        L"  if ($p.ExitCode -ne 0) { [void]$shell.Popup('The update could not be installed. Details: ' + " + PsQuote(setup + L".log") +
        L", 0, 'Tekken Tag Tournament 2', 48) }\n"
        L"} catch { [void]$shell.Popup('The update was cancelled.', 0, 'Tekken Tag Tournament 2', 64) }\n"
        L"Start-Process -FilePath " + PsQuote(exe) + L" -WorkingDirectory " + PsQuote(dir) + L"\n";
    std::string utf16(reinterpret_cast<const char*>(script.data()), script.size() * sizeof(wchar_t));
    std::wstring command = L"powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -EncodedCommand " +
                           Wide(Base64(utf16));
    STARTUPINFOW si{ sizeof si };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB, nullptr,
                        nullptr, &si, &pi) &&
        !CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        error = "could not start the installer (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::fprintf(stderr, "[update] installing %s: the game closes and restarts\n", g_status.latest.c_str());
    return true;
}

} // namespace updater
