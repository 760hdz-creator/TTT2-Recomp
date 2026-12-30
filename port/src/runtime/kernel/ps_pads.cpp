// Every controller XInput does not read, through SDL3 (see ps_pads.h).
#include "ps_pads.h"
#include "quiet_test.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#if TTT2_HAVE_SDL
#include <SDL3/SDL.h>
#endif

namespace ps_pads {
namespace {

std::string SettingsDir()
{
    if (const char* e = std::getenv("TTT2_SETTINGS_INI"); e && *e)   // test runs
    {
        const std::string path = e;
        const size_t slash = path.find_last_of("\\/");
        return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
    }
    char dir[MAX_PATH];
    const DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", dir, sizeof(dir));
    std::string path = (n && n < sizeof(dir)) ? std::string(dir) : std::string(".");
    path += "\\TTT2Recomp";
    CreateDirectoryA(path.c_str(), nullptr);
    return path;
}

std::string IniPath()
{
    if (const char* e = std::getenv("TTT2_SETTINGS_INI"); e && *e) return e;   // test runs
    return SettingsDir() + "\\settings.ini";
}

// An [Input] switch, on by default. Written out when absent so the switch is easy to find.
bool Enabled(const char* key)
{
    const std::string ini = IniPath();
    char value[8] = {};
    GetPrivateProfileStringA("Input", key, "", value, sizeof(value), ini.c_str());
    if (!*value)
    {
        WritePrivateProfileStringA("Input", key, "1", ini.c_str());
        return true;
    }
    return std::strtol(value, nullptr, 10) != 0;
}

#if TTT2_HAVE_SDL
static_assert(SDL_GAMEPAD_BUTTON_SOUTH == South && SDL_GAMEPAD_BUTTON_EAST == East &&
              SDL_GAMEPAD_BUTTON_WEST == West && SDL_GAMEPAD_BUTTON_NORTH == North &&
              SDL_GAMEPAD_BUTTON_BACK == Back && SDL_GAMEPAD_BUTTON_GUIDE == Guide &&
              SDL_GAMEPAD_BUTTON_START == Start && SDL_GAMEPAD_BUTTON_LEFT_STICK == LeftStick &&
              SDL_GAMEPAD_BUTTON_RIGHT_STICK == RightStick &&
              SDL_GAMEPAD_BUTTON_LEFT_SHOULDER == LeftShoulder &&
              SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER == RightShoulder &&
              SDL_GAMEPAD_BUTTON_DPAD_UP == DpadUp && SDL_GAMEPAD_BUTTON_DPAD_DOWN == DpadDown &&
              SDL_GAMEPAD_BUTTON_DPAD_LEFT == DpadLeft && SDL_GAMEPAD_BUTTON_DPAD_RIGHT == DpadRight &&
              SDL_GAMEPAD_BUTTON_TOUCHPAD == Touchpad, "SDL gamepad button numbering");
static_assert(SDL_GAMEPAD_AXIS_LEFTX == LeftX && SDL_GAMEPAD_AXIS_LEFTY == LeftY &&
              SDL_GAMEPAD_AXIS_RIGHTX == RightX && SDL_GAMEPAD_AXIS_RIGHTY == RightY &&
              SDL_GAMEPAD_AXIS_LEFT_TRIGGER == LeftTrigger &&
              SDL_GAMEPAD_AXIS_RIGHT_TRIGGER == RightTrigger, "SDL gamepad axis numbering");

constexpr uint16_t kSonyVendor = 0x054C;

struct Slot
{
    SDL_Gamepad* pad = nullptr;
    SDL_JoystickID id = 0;
    Kind kind = Kind::Other;
    std::string serial;          // the last pad in this slot, kept after it disconnects
};
Slot g_slots[Slots];
enum class State { Unstarted, Running, Off } g_state = State::Unstarted;
bool g_playStation = false, g_others = false;
uint64_t g_nextScanMs = 0;
std::set<SDL_JoystickID> g_passed;   // devices Scan decided not to open (instance ids are never reused)

// SDL mappings from gamecontrollerdb.txt next to settings.ini and next to the game, if there.
void LoadMappingFiles()
{
    std::string exeDir(MAX_PATH, '\0');
    exeDir.resize(GetModuleFileNameA(nullptr, exeDir.data(), DWORD(exeDir.size())));
    if (const size_t slash = exeDir.find_last_of("\\/"); slash != std::string::npos) exeDir.resize(slash);
    for (const std::string& dir : { SettingsDir(), exeDir })
    {
        const std::string file = dir + "\\gamecontrollerdb.txt";
        if (GetFileAttributesA(file.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        const int added = SDL_AddGamepadMappingsFromFile(file.c_str());
        if (added < 0) std::fprintf(stderr, "[input] %s: %s\n", file.c_str(), SDL_GetError());
        else std::fprintf(stderr, "[input] %s: %d controller mappings\n", file.c_str(), added);
    }
}

bool StartSdl()
{
    if (QuietTest()) return false;
    g_playStation = Enabled("PlayStationNative");
    g_others = Enabled("NativeControllers");
#ifdef __linux__
    g_others = false;   // Linux: runtime/linux/win32_window.cpp reads every other pad as an XInput slot
#endif
    if (!g_playStation && !g_others)
    {
        std::fprintf(stderr, "[input] native controller input off ([Input] PlayStationNative=0, NativeControllers=0)\n");
        return false;
    }
    // Delay-loaded: never call into SDL unless the DLL is really there.
    if (!LoadLibraryW(L"SDL3.dll"))
    {
        std::fprintf(stderr, "[input] SDL3.dll not found - native controller input unavailable\n");
        return false;
    }
    const char* sony = g_playStation ? "1" : "0";
    const char* others = g_others ? "1" : "0";
    // HIDAPI drivers for every pad but the Xbox ones (XInput reads those). PS3 keeps SDL's default.
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, others);
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, sony);
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, sony);
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX_360, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX_360_WIRELESS, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX_ONE, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_GIP, "0");
    // DirectInput for the rest (generic pads, arcade sticks). SDL's DirectInput backend leaves out
    // XInput devices only while its XInput backend is on, so that stays on; Scan never opens what
    // it lists ('x' GUIDs). RawInput, Windows.Gaming.Input and GameInput would list Xbox pads again
    // under other GUIDs. SDL's XInput detection runs on SDL's own joystick thread, not this one.
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, others);
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_GAMEINPUT, "0");
    // XInput pads work with the window in the background; so do these.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD))
    {
        std::fprintf(stderr, "[input] SDL_Init failed (%s) - native controller input unavailable\n", SDL_GetError());
        return false;
    }
    // Nobody drains SDL's event queue: Poll updates the pads itself.
    SDL_SetJoystickEventsEnabled(false);
    SDL_SetGamepadEventsEnabled(false);
    LoadMappingFiles();
    std::fprintf(stderr, "[input] native controller input on (SDL %d.%d.%d): PlayStation %s, other controllers %s\n",
                 SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), SDL_VERSIONNUM_MINOR(SDL_GetVersion()),
                 SDL_VERSIONNUM_MICRO(SDL_GetVersion()), g_playStation ? "on" : "off", g_others ? "on" : "off");
    return true;
}

bool IsSony(SDL_JoystickID id)
{
    const SDL_GamepadType type = SDL_GetGamepadTypeForID(id);
#ifdef __linux__
    // Linux: win32_window.cpp reads every pad but these two (a DualShock 3 included).
    return type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
#endif
    return SDL_GetJoystickVendorForID(id) == kSonyVendor || type == SDL_GAMEPAD_TYPE_PS3 ||
           type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
}

const char* Backend(uint8_t driver)
{
    switch (driver)
    {
    case 0: return "DirectInput";
    case 'h': return "HIDAPI";
    case 'x': return "XInput";
    case 'v': return "virtual";
    default: return "other";
    }
}

// A DirectInput device SDL has no mapping for, shaped like a pad or an arcade stick: give it the
// generic mapping (ps_pads.h GenericMapping) so it opens as a gamepad. Wheels, flight sticks and
// throttles are left alone. False when the device stays unmapped.
bool MapGeneric(SDL_JoystickID id)
{
    const SDL_JoystickType type = SDL_GetJoystickTypeForID(id);
    if (type != SDL_JOYSTICK_TYPE_UNKNOWN && type != SDL_JOYSTICK_TYPE_GAMEPAD &&
        type != SDL_JOYSTICK_TYPE_ARCADE_STICK && type != SDL_JOYSTICK_TYPE_ARCADE_PAD)
        return false;
    SDL_Joystick* joystick = SDL_OpenJoystick(id);
    if (!joystick) return false;
    const int buttons = SDL_GetNumJoystickButtons(joystick), axes = SDL_GetNumJoystickAxes(joystick),
              hats = SDL_GetNumJoystickHats(joystick);
    // A stick only when both its axes rest near the centre: the resting value SDL saw first, else the
    // value now. A pedal, throttle or slider at full travel would hold a direction forever.
    SDL_UpdateJoysticks();
    auto centred = [&](int axis) {
        Sint16 v = 0;
        if (axis >= axes) return false;
        if (!SDL_GetJoystickAxisInitialState(joystick, axis, &v)) v = SDL_GetJoystickAxis(joystick, axis);
        return v > -8000 && v < 8000;
    };
    const bool leftStick = centred(0) && centred(1), rightStick = centred(2) && centred(3);
    SDL_CloseJoystick(joystick);
    if (buttons < 4 || (hats < 1 && !leftStick)) return false;
    char guid[64] = {};
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof(guid));
    const char* name = SDL_GetJoystickNameForID(id);
    const std::string mapping = GenericMapping(guid, name ? name : "", buttons, hats, leftStick, rightStick);
    if (SDL_AddGamepadMapping(mapping.c_str()) < 0) return false;
    // Logged so a wrong layout can be fixed with a gamecontrollerdb.txt line.
    std::fprintf(stderr, "[input] no SDL mapping for this pad, using the generic layout: %s\n", mapping.c_str());
    return SDL_IsGamepad(id);
}

// Open new controllers: the slot this pad had before, else a slot nobody has used, else any
// free slot.
void Scan()
{
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    if (!ids) return;
    for (int i = 0; i < count; ++i)
    {
        const SDL_JoystickID id = ids[i];
        bool open = false;
        for (const Slot& s : g_slots) open |= s.pad && s.id == id;
        if (open || g_passed.count(id)) continue;
        // Nothing to open while every slot is taken (a HIDAPI open repeats the pad's handshake).
        bool freeSlot = false;
        for (const Slot& s : g_slots) freeSlot |= !s.pad;
        if (!freeSlot) break;
        const uint8_t driver = SDL_GetJoystickGUIDForID(id).data[14];
        // An XInput interface ("IG_" in the device path, Microsoft's marker, as in SDL's own
        // DirectInput filter) is kernel_xam.cpp's, whichever SDL backend lists it.
        const char* path = SDL_GetJoystickPathForID(id);
        if (path && std::strstr(path, "IG_"))
        {
            g_passed.insert(id);
            std::fprintf(stderr, "[input] %s is read through XInput\n", SDL_GetJoystickNameForID(id) ? SDL_GetJoystickNameForID(id) : "?");
            continue;
        }
        const uint16_t vendor = SDL_GetJoystickVendorForID(id), product = SDL_GetJoystickProductForID(id);
        const char* joyName = SDL_GetJoystickNameForID(id);
        const bool sony = IsSony(id);
        bool wanted = Wanted(driver, sony, g_playStation, g_others);
        if (wanted && !SDL_IsGamepad(id)) wanted = driver == 0 && MapGeneric(id);
        if (!wanted)
        {
            g_passed.insert(id);
            if (driver != 'x')
                std::fprintf(stderr, "[input] controller not used: %s (%s, %04x:%04x)\n", joyName ? joyName : "?",
                             Backend(driver), vendor, product);
            continue;
        }
        SDL_Gamepad* pad = SDL_OpenGamepad(id);
        if (!pad) continue;
        const char* serialText = SDL_GetGamepadSerial(pad);
        const std::string serial = serialText ? serialText : "";
        int slot = -1;
        for (int k = 0; k < Slots && slot < 0; ++k)
            if (!g_slots[k].pad && !serial.empty() && g_slots[k].serial == serial) slot = k;
        for (int k = 0; k < Slots && slot < 0; ++k)
            if (!g_slots[k].pad && g_slots[k].serial.empty()) slot = k;
        for (int k = 0; k < Slots && slot < 0; ++k)
            if (!g_slots[k].pad) slot = k;
        if (slot < 0) { SDL_CloseGamepad(pad); break; }   // cannot happen: a slot was free above
        const SDL_GamepadType type = SDL_GetGamepadType(pad);
        const Kind kind = type == SDL_GAMEPAD_TYPE_PS5 ? Kind::PlayStation5
                          : sony ? Kind::PlayStation4 : Kind::Other;
        g_slots[slot] = { pad, id, kind, serial };
        const SDL_JoystickConnectionState link = SDL_GetGamepadConnectionState(pad);
        const char* name = SDL_GetGamepadName(pad);
        const char* typeName = SDL_GetGamepadStringForType(type);
        std::fprintf(stderr, "[input] controller connected: %s (%s, %s, %s, %04x:%04x), host pad %d\n",
                     name ? name : "?", typeName ? typeName : "unknown type", Backend(driver),
                     link == SDL_JOYSTICK_CONNECTION_WIRELESS ? "wireless" :
                     link == SDL_JOYSTICK_CONNECTION_WIRED ? "wired" : "unknown link", vendor, product, Slots + slot);
    }
    SDL_free(ids);
}
#endif

} // namespace

void Poll(Pad out[Slots])
{
    for (int k = 0; k < Slots; ++k) out[k] = {};
#if TTT2_HAVE_SDL
    if (g_state == State::Unstarted) g_state = StartSdl() ? State::Running : State::Off;
    if (g_state != State::Running) return;
    SDL_UpdateGamepads();
    const uint64_t now = GetTickCount64();
    if (now >= g_nextScanMs)
    {
        Scan();
        g_nextScanMs = now + 250;   // a plugged-in pad is picked up within a quarter second
    }
    for (int k = 0; k < Slots; ++k)
    {
        Slot& s = g_slots[k];
        if (!s.pad) continue;
        if (!SDL_GamepadConnected(s.pad))
        {
            std::fprintf(stderr, "[input] controller disconnected, host pad %d\n", Slots + k);
            SDL_CloseGamepad(s.pad);
            s.pad = nullptr;
            continue;
        }
        uint32_t down = 0;
        for (int b = 0; b <= Touchpad; ++b)
            if (SDL_GetGamepadButton(s.pad, SDL_GamepadButton(b))) down |= 1u << b;
        int16_t axes[6];
        for (int a = 0; a < 6; ++a) axes[a] = SDL_GetGamepadAxis(s.pad, SDL_GamepadAxis(a));
        out[k].connected = true;
        out[k].kind = s.kind;
        out[k].gamepad = ToXInput(down, axes);
    }
#endif
}

void Rumble(int slot, uint16_t low, uint16_t high)
{
#if TTT2_HAVE_SDL
    if (g_state != State::Running || slot < 0 || slot >= Slots || !g_slots[slot].pad) return;
    // Issue #12 (no vibration): the first failure, with SDL's reason. Logged only.
    if (!SDL_RumbleGamepad(g_slots[slot].pad, low, high, 200))
    {
        static std::atomic<bool> logged{ false };
        if (!logged.exchange(true))
            std::fprintf(stderr, "[input] SDL_RumbleGamepad(slot %d) failed: %s\n", slot, SDL_GetError());
    }
#else
    (void)slot; (void)low; (void)high;
#endif
}

} // namespace ps_pads
