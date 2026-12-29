#include "ui/other_pads.h"
#include <windows.h>
#include <xinput.h>
#include <map>

namespace stage {
namespace {
// The few parts of SDL 3 used here (its ABI is fixed since 3.2).
struct Guid { uint8_t data[16]; };
struct Sdl {
    bool (*SetHint)(const char*, const char*);
    bool (*Init)(uint32_t);
    void (*Quit)();
    uint32_t* (*GetGamepads)(int*);
    void (*free)(void*);
    Guid (*GetJoystickGUIDForID)(uint32_t);
    void* (*OpenGamepad)(uint32_t);
    void (*CloseGamepad)(void*);
    bool (*GamepadConnected)(void*);
    int (*GetGamepadType)(void*);
    void (*UpdateGamepads)();
    bool (*GetGamepadButton)(void*, int);
    int16_t (*GetGamepadAxis)(void*, int);
    void (*SetGamepadEventsEnabled)(bool);
    void (*SetJoystickEventsEnabled)(bool);
};
template <typename F> bool Take(HMODULE m, const char* name, F& f) { f = reinterpret_cast<F>(GetProcAddress(m, name)); return f != nullptr; }
} // namespace

OtherPads::~OtherPads() { stop_ = true; if (thread_.joinable()) thread_.join(); }
void OtherPads::Start(const std::wstring& dll) { if (!thread_.joinable()) thread_ = std::thread([this, dll] { Work(dll); }); }

// SDL lives on this thread alone: finding pads may take a moment, and the window must not wait for it.
void OtherPads::Work(std::wstring dll) {
    HMODULE m = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    Sdl s{};
    if (!m) return;
#define TAKE(n) Take(m, "SDL_" #n, s.n)
    if (!(TAKE(SetHint) && TAKE(Init) && TAKE(Quit) && TAKE(GetGamepads) && TAKE(free) && TAKE(GetJoystickGUIDForID) && TAKE(OpenGamepad) && TAKE(CloseGamepad) &&
          TAKE(GamepadConnected) && TAKE(GetGamepadType) && TAKE(UpdateGamepads) && TAKE(GetGamepadButton) && TAKE(GetGamepadAxis) &&
          TAKE(SetGamepadEventsEnabled) && TAKE(SetJoystickEventsEnabled))) return;
#undef TAKE
    // As in the game (ps_pads.cpp): PlayStation pads through HIDAPI, others through DirectInput, Xbox pads not at all.
    for (const char* off : { "SDL_JOYSTICK_HIDAPI_XBOX", "SDL_JOYSTICK_HIDAPI_XBOX_360", "SDL_JOYSTICK_HIDAPI_XBOX_360_WIRELESS", "SDL_JOYSTICK_HIDAPI_XBOX_ONE",
                             "SDL_JOYSTICK_HIDAPI_GIP", "SDL_JOYSTICK_RAWINPUT", "SDL_JOYSTICK_WGI", "SDL_JOYSTICK_GAMEINPUT" }) s.SetHint(off, "0");
    s.SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
    if (!s.Init(0x2000)) return;                                               // SDL_INIT_GAMEPAD
    s.SetJoystickEventsEnabled(false);
    s.SetGamepadEventsEnabled(false);
    static const int bits[15] = { XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_BACK, 0, XINPUT_GAMEPAD_START, 0, 0,
                                  XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT };
    std::map<uint32_t, void*> pads;
    for (int turn = 0; !stop_; ++turn, Sleep(8)) {
        s.UpdateGamepads();
        if (turn % 125 == 0) {
            for (auto i = pads.begin(); i != pads.end();) if (!s.GamepadConnected(i->second)) { s.CloseGamepad(i->second); i = pads.erase(i); } else ++i;
            int n = 0;
            if (uint32_t* ids = s.GetGamepads(&n)) {
                for (int i = 0; i < n; ++i) if (!pads.count(ids[i]) && s.GetJoystickGUIDForID(ids[i]).data[14] != 'x') if (void* p = s.OpenGamepad(ids[i])) pads[ids[i]] = p;
                s.free(ids);
            }
        }
        int now = 0;
        float look = 0;
        for (const auto& [id, p] : pads) {
            int b = 0;
            for (int i = 0; i < 15; ++i) if (bits[i] && s.GetGamepadButton(p, i)) b |= bits[i];
            const int x = s.GetGamepadAxis(p, 0), y = s.GetGamepadAxis(p, 1), r = s.GetGamepadAxis(p, 3);
            b |= (x > 18000 ? XINPUT_GAMEPAD_DPAD_RIGHT : x < -18000 ? XINPUT_GAMEPAD_DPAD_LEFT : 0) | (y > 18000 ? XINPUT_GAMEPAD_DPAD_DOWN : y < -18000 ? XINPUT_GAMEPAD_DPAD_UP : 0);
            if (r > 8000 || r < -8000) look = float(r) / 32768;
            if (b) { const int t = s.GetGamepadType(p); kind_ = t >= 4 && t <= 6 ? Maker::Sony : t >= 7 && t <= 10 ? Maker::Nintendo : Maker::Xbox; }
            now |= b;
        }
        buttons_ = now;
        look_ = look;
    }
    for (const auto& [id, p] : pads) s.CloseGamepad(p);
    s.Quit();
}

} // namespace stage
