// Linux: window queries, keyboard / mouse state and XInput for the Win32 subset (win32_compat.h),
// on SDL3. The game window is an SDL_Window* used as the HWND (DXVK Native's SDL3 WSI takes it
// as the swap chain's output window). Keyboard and mouse state come from the window thread's
// events (kernel_video.cpp calls Win32NoteEvent for each), so any thread can read them.
#include <windows.h>
#include <xinput.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <string>
#include <cstdio>
#include <mutex>

namespace {
std::atomic<SDL_Window*> g_window{ nullptr };
std::atomic<bool> g_focused{ false };
std::atomic<uint8_t> g_keys[SDL_SCANCODE_COUNT];
std::atomic<uint8_t> g_mouse{ 0 };          // bit n = SDL mouse button n+1

// Windows virtual-key -> SDL scancode (US layout positions, as the game's key settings store VKs).
SDL_Scancode ScancodeOf(int vk)
{
    if (vk >= 'A' && vk <= 'Z') return SDL_Scancode(SDL_SCANCODE_A + (vk - 'A'));
    if (vk >= '1' && vk <= '9') return SDL_Scancode(SDL_SCANCODE_1 + (vk - '1'));
    if (vk == '0') return SDL_SCANCODE_0;
    if (vk >= VK_F1 && vk <= VK_F12) return SDL_Scancode(SDL_SCANCODE_F1 + (vk - VK_F1));
    if (vk >= VK_NUMPAD1 && vk <= VK_NUMPAD9) return SDL_Scancode(SDL_SCANCODE_KP_1 + (vk - VK_NUMPAD1));
    switch (vk)
    {
    case VK_NUMPAD0: return SDL_SCANCODE_KP_0;
    case VK_BACK: return SDL_SCANCODE_BACKSPACE;
    case VK_TAB: return SDL_SCANCODE_TAB;
    case VK_RETURN: return SDL_SCANCODE_RETURN;
    case VK_PAUSE: return SDL_SCANCODE_PAUSE;
    case VK_CAPITAL: return SDL_SCANCODE_CAPSLOCK;
    case VK_ESCAPE: return SDL_SCANCODE_ESCAPE;
    case VK_SPACE: return SDL_SCANCODE_SPACE;
    case VK_PRIOR: return SDL_SCANCODE_PAGEUP;
    case VK_NEXT: return SDL_SCANCODE_PAGEDOWN;
    case VK_END: return SDL_SCANCODE_END;
    case VK_HOME: return SDL_SCANCODE_HOME;
    case VK_LEFT: return SDL_SCANCODE_LEFT;
    case VK_UP: return SDL_SCANCODE_UP;
    case VK_RIGHT: return SDL_SCANCODE_RIGHT;
    case VK_DOWN: return SDL_SCANCODE_DOWN;
    case VK_SNAPSHOT: return SDL_SCANCODE_PRINTSCREEN;
    case VK_INSERT: return SDL_SCANCODE_INSERT;
    case VK_DELETE: return SDL_SCANCODE_DELETE;
    case VK_LWIN: return SDL_SCANCODE_LGUI;
    case VK_RWIN: return SDL_SCANCODE_RGUI;
    case VK_APPS: return SDL_SCANCODE_APPLICATION;
    case VK_MULTIPLY: return SDL_SCANCODE_KP_MULTIPLY;
    case VK_ADD: return SDL_SCANCODE_KP_PLUS;
    case VK_SUBTRACT: return SDL_SCANCODE_KP_MINUS;
    case VK_DECIMAL: return SDL_SCANCODE_KP_PERIOD;
    case VK_DIVIDE: return SDL_SCANCODE_KP_DIVIDE;
    case VK_NUMLOCK: return SDL_SCANCODE_NUMLOCKCLEAR;
    case VK_SCROLL: return SDL_SCANCODE_SCROLLLOCK;
    case VK_LSHIFT: return SDL_SCANCODE_LSHIFT;
    case VK_RSHIFT: return SDL_SCANCODE_RSHIFT;
    case VK_LCONTROL: return SDL_SCANCODE_LCTRL;
    case VK_RCONTROL: return SDL_SCANCODE_RCTRL;
    case VK_LMENU: return SDL_SCANCODE_LALT;
    case VK_RMENU: return SDL_SCANCODE_RALT;
    case VK_OEM_1: return SDL_SCANCODE_SEMICOLON;
    case VK_OEM_PLUS: return SDL_SCANCODE_EQUALS;
    case VK_OEM_COMMA: return SDL_SCANCODE_COMMA;
    case VK_OEM_MINUS: return SDL_SCANCODE_MINUS;
    case VK_OEM_PERIOD: return SDL_SCANCODE_PERIOD;
    case VK_OEM_2: return SDL_SCANCODE_SLASH;
    case VK_OEM_3: return SDL_SCANCODE_GRAVE;
    case VK_OEM_4: return SDL_SCANCODE_LEFTBRACKET;
    case VK_OEM_5: return SDL_SCANCODE_BACKSLASH;
    case VK_OEM_6: return SDL_SCANCODE_RIGHTBRACKET;
    case VK_OEM_7: return SDL_SCANCODE_APOSTROPHE;
    case VK_OEM_102: return SDL_SCANCODE_NONUSBACKSLASH;
    default: return SDL_SCANCODE_UNKNOWN;
    }
}
bool Down(SDL_Scancode s) { return s != SDL_SCANCODE_UNKNOWN && g_keys[s].load(std::memory_order_relaxed); }
bool VkDown(int vk)
{
    switch (vk)
    {
    case VK_LBUTTON: return g_mouse.load() & 1;
    case VK_MBUTTON: return g_mouse.load() & 2;
    case VK_RBUTTON: return g_mouse.load() & 4;
    case VK_XBUTTON1: return g_mouse.load() & 8;
    case VK_XBUTTON2: return g_mouse.load() & 16;
    case VK_SHIFT: return Down(SDL_SCANCODE_LSHIFT) || Down(SDL_SCANCODE_RSHIFT);
    case VK_CONTROL: return Down(SDL_SCANCODE_LCTRL) || Down(SDL_SCANCODE_RCTRL);
    case VK_MENU: return Down(SDL_SCANCODE_LALT) || Down(SDL_SCANCODE_RALT);
    default: return Down(ScancodeOf(vk));
    }
}

// ---- XInput on SDL gamepads ----
std::mutex g_padMutex;
bool g_padStarted = false, g_padOk = false;
SDL_Gamepad* g_pads[XUSER_MAX_COUNT] = {};
SDL_JoystickID g_padIds[XUSER_MAX_COUNT] = {};
DWORD g_packet[XUSER_MAX_COUNT] = {};
uint64_t g_nextScan = 0;

// PlayStation pads are ps_pads.cpp's (host pads 4-7), as on Windows where they are not XInput.
bool IsPlayStation(SDL_GamepadType t) { return t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5; }

void ScanPads()
{
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (!ids) return;
    for (int i = 0; i < count; ++i)
    {
        bool open = false;
        for (int k = 0; k < XUSER_MAX_COUNT; ++k) open |= g_pads[k] && g_padIds[k] == ids[i];
        if (open || IsPlayStation(SDL_GetGamepadTypeForID(ids[i]))) continue;
        for (int k = 0; k < XUSER_MAX_COUNT; ++k)
            if (!g_pads[k])
            {
                if ((g_pads[k] = SDL_OpenGamepad(ids[i])))
                {
                    g_padIds[k] = ids[i];
                    const char* name = SDL_GetGamepadName(g_pads[k]);
                    std::fprintf(stderr, "[input] pad connected: %s, XInput slot %d\n", name ? name : "?", k);
                }
                break;
            }
    }
    SDL_free(ids);
}
// Caller holds g_padMutex.
bool PadsReady()
{
    if (!g_padStarted)
    {
        g_padStarted = true;
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        g_padOk = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        if (!g_padOk) std::fprintf(stderr, "[input] SDL gamepads unavailable: %s\n", SDL_GetError());
    }
    return g_padOk;
}
SDL_Gamepad* Pad(DWORD user, bool update)
{
    if (user >= XUSER_MAX_COUNT || !PadsReady()) return nullptr;
    if (update)
    {
        SDL_UpdateGamepads();
        const uint64_t now = SDL_GetTicks();
        if (now >= g_nextScan) { ScanPads(); g_nextScan = now + 250; }
    }
    SDL_Gamepad*& pad = g_pads[user];
    if (pad && !SDL_GamepadConnected(pad))
    {
        std::fprintf(stderr, "[input] pad disconnected, XInput slot %u\n", unsigned(user));
        SDL_CloseGamepad(pad);
        pad = nullptr;
    }
    return pad;
}
} // namespace

// The virtual-key code of a key (the system UI's key capture stores VKs, as on Windows).
int Win32VirtualKey(SDL_Scancode scancode)
{
    for (int vk = 1; vk < 256; ++vk)
        if (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU && ScancodeOf(vk) == scancode) return vk;
    return 0;
}

void Win32SetGameWindow(HWND window)
{
    g_window.store(static_cast<SDL_Window*>(window));
    if (!window) g_focused = false;
}
HWND Win32GameWindow() { return g_window.load(); }

// Called by the window thread for each SDL event.
void Win32NoteEvent(const SDL_Event& e)
{
    switch (e.type)
    {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (e.key.scancode < SDL_SCANCODE_COUNT) g_keys[e.key.scancode].store(e.type == SDL_EVENT_KEY_DOWN);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.button >= 1 && e.button.button <= 5)
        {
            const uint8_t bit = uint8_t(1u << (e.button.button - 1));
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) g_mouse.fetch_or(bit); else g_mouse.fetch_and(uint8_t(~bit));
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED: g_focused = true; break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        g_focused = false;
        for (auto& k : g_keys) k.store(0);   // keys released while away never send their key-up
        g_mouse = 0;
        break;
    default: break;
    }
}

HWND GetForegroundWindow() { return g_focused.load() ? g_window.load() : nullptr; }
BOOL SetForegroundWindow(HWND w) { if (w) SDL_RaiseWindow(static_cast<SDL_Window*>(w)); return w != nullptr; }
DWORD GetWindowThreadProcessId(HWND w, DWORD* pid)
{
    if (pid) *pid = w ? GetCurrentProcessId() : 0;
    return w ? 1 : 0;
}
BOOL IsWindow(HWND w) { return w && w == g_window.load(); }
BOOL IsWindowVisible(HWND w) { return w && !(SDL_GetWindowFlags(static_cast<SDL_Window*>(w)) & SDL_WINDOW_HIDDEN); }
BOOL IsIconic(HWND w) { return w && (SDL_GetWindowFlags(static_cast<SDL_Window*>(w)) & SDL_WINDOW_MINIMIZED); }
BOOL GetClientRect(HWND w, RECT* r)
{
    int width = 0, height = 0;
    if (!w || !SDL_GetWindowSizeInPixels(static_cast<SDL_Window*>(w), &width, &height)) return FALSE;
    *r = { 0, 0, width, height };
    return TRUE;
}
BOOL GetWindowRect(HWND w, RECT* r)
{
    int x = 0, y = 0, width = 0, height = 0;
    if (!w) return FALSE;
    SDL_GetWindowPosition(static_cast<SDL_Window*>(w), &x, &y);
    SDL_GetWindowSize(static_cast<SDL_Window*>(w), &width, &height);
    *r = { x, y, x + width, y + height };
    return TRUE;
}
BOOL ClientToScreen(HWND w, POINT* p)
{
    int x = 0, y = 0;
    if (w) SDL_GetWindowPosition(static_cast<SDL_Window*>(w), &x, &y);
    p->x += x;
    p->y += y;
    return w != nullptr;
}
BOOL ScreenToClient(HWND w, POINT* p)
{
    int x = 0, y = 0;
    if (w) SDL_GetWindowPosition(static_cast<SDL_Window*>(w), &x, &y);
    p->x -= x;
    p->y -= y;
    return w != nullptr;
}
BOOL GetCursorPos(POINT* p)
{
    float x = 0, y = 0;
    SDL_GetGlobalMouseState(&x, &y);
    p->x = LONG(x);
    p->y = LONG(y);
    return TRUE;
}
HWND WindowFromPoint(POINT p)
{
    SDL_Window* w = g_window.load();
    if (!w) return nullptr;
    RECT r;
    GetWindowRect(w, &r);
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom ? w : nullptr;
}
// An HMONITOR is the SDL display id.
HMONITOR MonitorFromWindow(HWND w, DWORD)
{
    SDL_DisplayID d = w ? SDL_GetDisplayForWindow(static_cast<SDL_Window*>(w)) : 0;
    if (!d) d = SDL_GetPrimaryDisplay();
    return reinterpret_cast<HMONITOR>(uintptr_t(d));
}
HMONITOR MonitorFromPoint(POINT p, DWORD)
{
    SDL_Point point{ int(p.x), int(p.y) };
    SDL_DisplayID d = SDL_GetDisplayForPoint(&point);
    if (!d) d = SDL_GetPrimaryDisplay();
    return reinterpret_cast<HMONITOR>(uintptr_t(d));
}
BOOL GetMonitorInfoW(HMONITOR m, MONITORINFO* info)
{
    const SDL_DisplayID d = SDL_DisplayID(uintptr_t(m));
    SDL_Rect bounds{}, usable{};
    if (!SDL_GetDisplayBounds(d, &bounds)) return FALSE;
    if (!SDL_GetDisplayUsableBounds(d, &usable)) usable = bounds;
    info->rcMonitor = { bounds.x, bounds.y, bounds.x + bounds.w, bounds.y + bounds.h };
    info->rcWork = { usable.x, usable.y, usable.x + usable.w, usable.y + usable.h };
    info->dwFlags = d == SDL_GetPrimaryDisplay() ? MONITORINFOF_PRIMARY : 0;
    if (info->cbSize >= sizeof(MONITORINFOEXW))
    {
        const char* name = SDL_GetDisplayName(d);
        const std::wstring w = Win32Wide(name ? name : "");
        std::wcsncpy(static_cast<MONITORINFOEXW*>(info)->szDevice, w.c_str(), 31);
    }
    return TRUE;
}
BOOL GetMonitorInfoA(HMONITOR m, MONITORINFO* info) { return GetMonitorInfoW(m, info); }
int GetSystemMetrics(int index)
{
    SDL_Rect r{};
    SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r);
    switch (index)
    {
    case SM_CXSCREEN: return r.w;
    case SM_CYSCREEN: return r.h;
    case SM_CMONITORS: { int n = 0; SDL_free(SDL_GetDisplays(&n)); return n; }
    default: return 0;
    }
}
SHORT GetAsyncKeyState(int vk) { return VkDown(vk) ? SHORT(0x8000) : 0; }
SHORT GetKeyState(int vk) { return VkDown(vk) ? SHORT(0x8000) : 0; }
int MessageBoxA(HWND, const char* text, const char* caption, UINT type)
{
    std::fprintf(stderr, "[message] %s: %s\n", caption ? caption : "", text ? text : "");
    const SDL_MessageBoxFlags flags = (type & 0xF0) == MB_ICONERROR ? SDL_MESSAGEBOX_ERROR
                                    : (type & 0xF0) == MB_ICONWARNING ? SDL_MESSAGEBOX_WARNING : SDL_MESSAGEBOX_INFORMATION;
    if ((type & 0xF) == MB_OK)
    {
        SDL_ShowSimpleMessageBox(flags, caption ? caption : "", text ? text : "", nullptr);
        return IDOK;
    }
    const bool yesNo = (type & 0xF) == MB_YESNO;
    SDL_MessageBoxButtonData buttons[2] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, yesNo ? IDYES : IDOK, yesNo ? "Yes" : "OK" },
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, yesNo ? IDNO : IDCANCEL, yesNo ? "No" : "Cancel" },
    };
    SDL_MessageBoxData data{ flags, nullptr, caption ? caption : "", text ? text : "", 2, buttons, nullptr };
    int chosen = yesNo ? IDNO : IDCANCEL;
    SDL_ShowMessageBox(&data, &chosen);
    return chosen;
}
int MessageBoxW(HWND owner, const wchar_t* text, const wchar_t* caption, UINT type)
{
    return MessageBoxA(owner, Win32Utf8(text).c_str(), Win32Utf8(caption).c_str(), type);
}

DWORD XInputGetState(DWORD user, XINPUT_STATE* state)
{
    std::lock_guard l(g_padMutex);
    SDL_Gamepad* pad = Pad(user, user == 0);
    if (!pad) return ERROR_DEVICE_NOT_CONNECTED;
    XINPUT_GAMEPAD g{};
    static constexpr struct { SDL_GamepadButton from; WORD to; } kButtons[] = {
        { SDL_GAMEPAD_BUTTON_SOUTH, XINPUT_GAMEPAD_A }, { SDL_GAMEPAD_BUTTON_EAST, XINPUT_GAMEPAD_B },
        { SDL_GAMEPAD_BUTTON_WEST, XINPUT_GAMEPAD_X }, { SDL_GAMEPAD_BUTTON_NORTH, XINPUT_GAMEPAD_Y },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER },
        { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER },
        { SDL_GAMEPAD_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB }, { SDL_GAMEPAD_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB },
        { SDL_GAMEPAD_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP }, { SDL_GAMEPAD_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN },
        { SDL_GAMEPAD_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT }, { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT },
        { SDL_GAMEPAD_BUTTON_START, XINPUT_GAMEPAD_START }, { SDL_GAMEPAD_BUTTON_BACK, XINPUT_GAMEPAD_BACK },
    };
    for (const auto& b : kButtons) if (SDL_GetGamepadButton(pad, b.from)) g.wButtons |= b.to;
    auto stick = [](Sint16 v, bool invert) { return SHORT(invert ? (v == -32768 ? 32767 : -v) : v); };
    g.sThumbLX = stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), false);
    g.sThumbLY = stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY), true);     // XInput: up is positive
    g.sThumbRX = stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX), false);
    g.sThumbRY = stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY), true);
    g.bLeftTrigger = BYTE(std::max(0, int(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER))) * 255 / 32767);
    g.bRightTrigger = BYTE(std::max(0, int(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))) * 255 / 32767);
    if (std::memcmp(&g, &state->Gamepad, sizeof(g)) != 0) ++g_packet[user];
    state->dwPacketNumber = g_packet[user];
    state->Gamepad = g;
    return ERROR_SUCCESS;
}
DWORD XInputSetState(DWORD user, XINPUT_VIBRATION* v)
{
    std::lock_guard l(g_padMutex);
    SDL_Gamepad* pad = Pad(user, false);
    if (!pad) return ERROR_DEVICE_NOT_CONNECTED;
    SDL_RumbleGamepad(pad, v ? v->wLeftMotorSpeed : 0, v ? v->wRightMotorSpeed : 0, 1000);
    return ERROR_SUCCESS;
}
DWORD XInputGetCapabilities(DWORD user, DWORD, XINPUT_CAPABILITIES* caps)
{
    std::lock_guard l(g_padMutex);
    SDL_Gamepad* pad = Pad(user, false);
    if (!pad) return ERROR_DEVICE_NOT_CONNECTED;
    std::memset(caps, 0, sizeof(*caps));
    caps->Type = XINPUT_DEVTYPE_GAMEPAD;
    caps->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
    caps->Flags = SDL_GetGamepadConnectionState(pad) == SDL_JOYSTICK_CONNECTION_WIRELESS ? XINPUT_CAPS_WIRELESS : 0;
    caps->Gamepad.wButtons = 0xF3FF;
    caps->Gamepad.bLeftTrigger = caps->Gamepad.bRightTrigger = 0xFF;
    caps->Gamepad.sThumbLX = caps->Gamepad.sThumbLY = caps->Gamepad.sThumbRX = caps->Gamepad.sThumbRY = SHORT(0xFFC0);
    caps->Vibration.wLeftMotorSpeed = caps->Vibration.wRightMotorSpeed = 0xFF;
    return ERROR_SUCCESS;
}
