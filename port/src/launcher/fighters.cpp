#include "fighters.h"
#include <algorithm>
#include <fstream>
#include <sstream>

namespace fighters {
namespace fs = std::filesystem;
namespace {
std::wstring Wide(const std::string& s)
{
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
// This environment without another Python's settings: only the importer's own Python and packages count.
std::wstring Environment(const fs::path& python)
{
    std::wstring out;
    wchar_t* all = GetEnvironmentStringsW();
    for (const wchar_t* p = all; p && *p; p += wcslen(p) + 1)
        if (_wcsnicmp(p, L"PYTHON", 6)) out.append(p).push_back(0);
    if (all) FreeEnvironmentStringsW(all);
    for (const std::wstring& s : { L"PYTHONHOME=" + python.parent_path().wstring(), std::wstring(L"PYTHONNOUSERSITE=1"), std::wstring(L"PYTHONDONTWRITEBYTECODE=1"), std::wstring(L"PYTHONIOENCODING=utf-8") })
        out.append(s).push_back(0);
    out.push_back(0);
    return out;
}
struct Handle
{
    HANDLE h = nullptr;
    ~Handle() { Close(); }
    void Close() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); h = nullptr; }
};
} // namespace

fs::path Importer(const fs::path& root) { return root / L"fighter importer"; }
fs::path Python(const fs::path& root) { return Importer(root) / L"python" / L"python.exe"; }
bool There(const fs::path& root) { std::error_code e; return fs::exists(Python(root), e) && fs::exists(Importer(root) / L"tools/fighters/import_fighters.py", e); }

std::vector<std::string> Installed(const fs::path& game)
{
    std::vector<std::string> out;
    std::ifstream f(game / "added-fighters.txt");
    for (std::string line; std::getline(f, line);)
    {
        std::istringstream words(line);                     // "code donor sex"; other lines have other forms
        std::string a, b, c, d;
        words >> a >> b >> c >> d;
        if (a.size() == 3 && d.empty() && (c == "1" || c == "2")) out.push_back(a);
        if (a == "absent" && b.empty() && !out.empty()) out.pop_back();       // (not installed: the line before only keeps its number)
    }
    return out;
}

bool OldList(const fs::path& game)
{
    std::ifstream f(game / "added-fighters.txt");
    std::string first;
    return std::getline(f, first) && first.find("numbers") == std::string::npos;
}

void Answer(HANDLE to, const char* line)
{
    DWORD n = 0;
    if (to) WriteFile(to, line, DWORD(strlen(line)), &n, nullptr);
}

bool Do(const fs::path& root, const Run& run, std::string& error)
{
    error.clear();
    Handle out, outEnd, in, inEnd, job;
    SECURITY_ATTRIBUTES a{ sizeof(a), nullptr, TRUE };
    if (!CreatePipe(&out.h, &outEnd.h, &a, 0) || !SetHandleInformation(out.h, HANDLE_FLAG_INHERIT, 0)) { error = "The importer could not be started."; return false; }
    if (run.talks) { if (!CreatePipe(&inEnd.h, &in.h, &a, 0) || !SetHandleInformation(in.h, HANDLE_FLAG_INHERIT, 0)) { error = "The importer could not be started."; return false; } }
    else inEnd.h = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &a, OPEN_EXISTING, 0, nullptr);

    const fs::path python = Python(root);
    std::wstring line = L"\"" + python.wstring() + L"\" -X utf8 \"" + (Importer(root) / L"tools" / L"fighters" / L"import_fighters.py").wstring() + L"\"", env = Environment(python);
    for (const std::wstring& x : run.args) line += L" \"" + x + L"\"";
    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inEnd.h;
    si.hStdOutput = si.hStdError = outEnd.h;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(python.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, env.data(), Importer(root).c_str(), &si, &pi))
    {
        error = "The importer could not be started.";
        return false;
    }
    if (!run.talks && (job.h = CreateJobObjectW(nullptr, nullptr)) != nullptr)              // ends with this program, with all it started
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
        AssignProcessToJobObject(job.h, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    Handle process;
    process.h = pi.hProcess;
    outEnd.Close();
    inEnd.Close();

    std::string text, last;
    bool asked = false, ended = false;
    while (!ended)
    {
        ended = WaitForSingleObject(process.h, 60) == WAIT_OBJECT_0;
        if (run.stop && *run.stop && !asked)
        {
            asked = true;
            if (run.talks) Answer(in.h, "stop\n");
            else if (job.h) TerminateJobObject(job.h, 1);
            else TerminateProcess(process.h, 1);
        }
        for (DWORD n = 0; PeekNamedPipe(out.h, nullptr, 0, nullptr, &n, nullptr) && n;)
        {
            char part[4096];
            if (!ReadFile(out.h, part, (std::min)(n, DWORD(sizeof(part))), &n, nullptr) || !n) break;
            text.append(part, n);
        }
        for (size_t z; (z = text.find('\n')) != std::string::npos; text.erase(0, z + 1))
        {
            std::string s = text.substr(0, z);
            while (!s.empty() && s.back() == '\r') s.pop_back();
            if (s.empty()) continue;
            if (s[0] != '@') { last = s; continue; }
            const size_t k = s.find_first_of(" \t");
            const std::string kind = s.substr(1, k == std::string::npos ? k : k - 1), rest = k == std::string::npos ? "" : s.substr(k + 1);
            if (kind == "error") error = rest;
            else if (run.said) run.said(kind, rest, in.h);
        }
    }
    DWORD code = 1;
    GetExitCodeProcess(process.h, &code);
    if (asked && !run.talks) error = "Stopped. Nothing was changed.";
    else if (code && error.empty()) error = last.empty() ? "The importer ended unexpectedly." : last;
    return !code && error.empty();
}
} // namespace fighters
