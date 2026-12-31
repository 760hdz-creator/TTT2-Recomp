#include "net_block.h"
#include <windows.h>
#include <netfw.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cwctype>
#include <functional>
#include <set>

namespace netblock {
namespace fs = std::filesystem;
namespace {
constexpr wchar_t kGroup[] = L"TTT2 Recomp fighter import";

template <class T> struct Com
{
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T* operator->() const { return p; }
};
struct Text
{
    BSTR s;
    explicit Text(const std::wstring& t) : s(SysAllocString(t.c_str())) {}
    ~Text() { SysFreeString(s); }
    operator BSTR() const { return s; }
};
struct Room { bool on = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)); ~Room() { if (on) CoUninitialize(); } };

bool Open(Com<INetFwPolicy2>& policy) { return SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy.p))); }

// Calls f for each rule of ours; false: the rules could not be read
bool Ours(INetFwRules* rules, const std::function<void(INetFwRule*)>& f)
{
    Com<IUnknown> u;
    Com<IEnumVARIANT> e;
    if (FAILED(rules->get__NewEnum(&u.p)) || !u.p || FAILED(u->QueryInterface(IID_PPV_ARGS(&e.p)))) return false;
    for (;;)
    {
        VARIANT v;
        VariantInit(&v);
        ULONG n = 0;
        if (e->Next(1, &v, &n) != S_OK || !n) return true;
        Com<INetFwRule> r;
        BSTR g = nullptr;
        if (v.vt == VT_DISPATCH && v.pdispVal && SUCCEEDED(v.pdispVal->QueryInterface(IID_PPV_ARGS(&r.p))) && SUCCEEDED(r->get_Grouping(&g)) && g && !wcscmp(g, kGroup)) f(r.p);
        SysFreeString(g);
        VariantClear(&v);
    }
}
std::wstring Low(std::wstring s) { for (wchar_t& c : s) c = wchar_t(towlower(c)); return s; }

// Steam's own programs without its games', which lie in its steamapps; a game's folder lies in a steamapps itself
bool In(const fs::path& exe, const fs::path& folder)
{
    const std::wstring e = Low(exe.wstring()), f = Low(folder.wstring()) + L"\\";
    return e.starts_with(f) && !std::wstring_view(e).substr(f.size()).starts_with(L"steamapps\\");
}
std::vector<fs::path> Programs(const fs::path& folder)
{
    std::vector<fs::path> out;
    std::error_code e;
    for (fs::recursive_directory_iterator i(folder, fs::directory_options::skip_permission_denied, e), end; !e && i != end; i.increment(e))
    {
        if (i.depth() == 0 && Low(i->path().filename().wstring()) == L"steamapps") { i.disable_recursion_pending(); continue; }
        std::error_code none;
        if (i->is_regular_file(none) && Low(i->path().extension().wstring()) == L".exe") out.push_back(i->path());
    }
    return out;
}
void Each(const std::vector<fs::path>& folders, const std::function<void(DWORD, const fs::path&)>& f)
{
    const HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W p{ sizeof(p) };
    for (BOOL ok = Process32FirstW(s, &p); ok; ok = Process32NextW(s, &p))
        if (const HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.th32ProcessID))
        {
            wchar_t name[MAX_PATH * 4];
            DWORD n = DWORD(std::size(name));
            if (QueryFullProcessImageNameW(h, 0, name, &n))
                for (const fs::path& folder : folders)
                    if (In(name, folder)) { f(p.th32ProcessID, name); break; }
            CloseHandle(h);
        }
    CloseHandle(s);
}
} // namespace

std::string Make(const std::vector<fs::path>& folders, const std::vector<fs::path>& also)
{
    Room room;
    Com<INetFwPolicy2> policy;
    Com<INetFwRules> rules;
    if (!Open(policy) || FAILED(policy->get_Rules(&rules.p))) return "The Windows firewall could not be reached.";
    long profiles = 0;
    policy->get_CurrentProfileTypes(&profiles);
    for (const NET_FW_PROFILE_TYPE2 t : { NET_FW_PROFILE2_DOMAIN, NET_FW_PROFILE2_PRIVATE, NET_FW_PROFILE2_PUBLIC })
    {
        VARIANT_BOOL on = VARIANT_FALSE;
        if ((profiles & t) && (FAILED(policy->get_FirewallEnabled(t, &on)) || on != VARIANT_TRUE)) return "The Windows firewall is off. Turn it on, then try again.";
    }
    NET_FW_MODIFY_STATE state{};
    if (FAILED(policy->get_LocalPolicyModifyState(&state)) || state != NET_FW_MODIFY_STATE_OK) return "Windows does not let this PC's own firewall rules count.";

    std::vector<fs::path> programs = also;
    for (const fs::path& folder : folders)
    {
        const std::vector<fs::path> more = Programs(folder);
        if (more.empty()) return "No program was found in " + folder.string() + ".";
        programs.insert(programs.end(), more.begin(), more.end());
    }
    PWSTR common = nullptr;                                     // Steam's service lies apart
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFilesCommonX86, 0, nullptr, &common)))
        for (const fs::path& p : Programs(fs::path(common) / L"Steam")) programs.push_back(p);
    CoTaskMemFree(common);

    if (!Clear()) return "Old firewall rules could not be removed.";
    int made = 0;
    for (const fs::path& p : programs)
        for (const NET_FW_RULE_DIRECTION d : { NET_FW_RULE_DIR_OUT, NET_FW_RULE_DIR_IN })
        {
            Com<INetFwRule> r;
            if (FAILED(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&r.p)))) break;
            const Text name(std::wstring(kGroup) + L": " + p.filename().wstring()), group(kGroup), exe(p.wstring());
            if (SUCCEEDED(r->put_Name(name)) && SUCCEEDED(r->put_Grouping(group)) && SUCCEEDED(r->put_ApplicationName(exe)) && SUCCEEDED(r->put_Direction(d)) &&
                SUCCEEDED(r->put_Action(NET_FW_ACTION_BLOCK)) && SUCCEEDED(r->put_Profiles(NET_FW_PROFILE2_ALL)) && SUCCEEDED(r->put_Enabled(VARIANT_TRUE)) &&
                SUCCEEDED(rules->Add(r.p))) ++made;
        }
    if (made == int(programs.size()) * 2 && Left() == made) return {};
    Clear();
    return "The firewall rules could not be made.";
}

int Left()
{
    Room room;
    Com<INetFwPolicy2> policy;
    Com<INetFwRules> rules;
    int n = 0;
    return Open(policy) && SUCCEEDED(policy->get_Rules(&rules.p)) && Ours(rules.p, [&](INetFwRule*) { ++n; }) ? n : -1;
}

bool Clear()
{
    Room room;
    Com<INetFwPolicy2> policy;
    Com<INetFwRules> rules;
    if (!Open(policy) || FAILED(policy->get_Rules(&rules.p))) return false;
    // Rules are removed by name, and a name can be there more than once: again until none is left. Names are ours alone.
    for (int round = 0; round < 8; ++round)
    {
        std::vector<std::wstring> names;
        if (!Ours(rules.p, [&](INetFwRule* r) { BSTR n = nullptr; if (SUCCEEDED(r->get_Name(&n)) && n) names.emplace_back(n); SysFreeString(n); })) return false;
        if (names.empty()) return true;
        for (const std::wstring& n : names)
            if (n.starts_with(kGroup)) rules->Remove(Text(n));
    }
    return Left() == 0;
}

bool Runs(const std::vector<fs::path>& folders)
{
    bool any = false;
    Each(folders, [&](DWORD, const fs::path&) { any = true; });
    return any;
}

void End(const std::vector<fs::path>& folders)
{
    Each(folders, [](DWORD id, const fs::path&) {
        if (const HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id)) { TerminateProcess(h, 0); WaitForSingleObject(h, 5000); CloseHandle(h); }
    });
}
} // namespace netblock
