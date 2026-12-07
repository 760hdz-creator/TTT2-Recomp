// Every controller XInput does not read, through SDL3, as a second host pad source beside XInput
// (kernel_xam.cpp PollPadsOnce): DualShock 4 / DualSense / DualSense Edge (USB and Bluetooth),
// Switch Pro / Joy-Con / Switch 2 / GameCube adapter / Wii, Steam Controller and Deck, Stadia,
// Luna, Shield, 8BitDo and other HIDAPI pads, and DirectInput pads and arcade sticks (mapped by
// SDL's controller database, an optional gamecontrollerdb.txt, or a generic PS3-style layout).
// Xbox pads, and every pad in XInput (X) mode, stay on XInput so nothing is read twice. SDL3.dll is
// delay-loaded; without it every slot reads disconnected. Switches in settings.ini:
//   [Input] PlayStationNative=0   no Sony pads through SDL (players using DS4Windows or Steam
//                                 Input, whose virtual Xbox pad XInput already reads)
//   [Input] NativeControllers=0   no other controllers through SDL (only the Sony pads above)
// Extra SDL mappings: gamecontrollerdb.txt in %LOCALAPPDATA%\TTT2Recomp or next to the game.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <Xinput.h>
#include <cstdint>
#include <iterator>
#include <string>

namespace ps_pads {

constexpr int Slots = 4;   // host pads 4-7 of the poll thread (0-3 are the XInput slots)

// Which button art fits the pad (button_prompts.h): Sony pads get PlayStation art (a DualSense:
// Create, not Share), everything else the Xbox art, by button position.
enum class Kind : uint8_t { Other, PlayStation4, PlayStation5 };

struct Pad
{
    bool connected = false;
    Kind kind = Kind::Other;
    XINPUT_GAMEPAD gamepad{};
};

// Pad poll thread only (SDL's joystick calls must stay on one thread). The first call reads the
// settings and starts SDL. A pad keeps its slot while connected and gets the same slot back when
// it reconnects, so the guest user it claimed stays its own.
void Poll(Pad out[Slots]);

// Pad poll thread only, like Poll. Rumble the pad in `slot` (0..Slots-1) with SDL's low / high
// frequency motors (XINPUT_VIBRATION's left / right) for 200 ms; the caller re-sends while it
// should keep running, and sends 0, 0 to stop. No pad in the slot, or no SDL: nothing happens.
void Rumble(int slot, uint16_t low, uint16_t high);

// SDL_GamepadButton / SDL_GamepadAxis values (SDL3 ABI; ps_pads.cpp static_asserts them), so the
// mapping below needs no SDL header.
enum SdlButton : int
{
    South = 0, East = 1, West = 2, North = 3, Back = 4, Guide = 5, Start = 6, LeftStick = 7,
    RightStick = 8, LeftShoulder = 9, RightShoulder = 10, DpadUp = 11, DpadDown = 12, DpadLeft = 13,
    DpadRight = 14, Touchpad = 20,
};
enum SdlAxis : int { LeftX = 0, LeftY = 1, RightX = 2, RightY = 3, LeftTrigger = 4, RightTrigger = 5 };

// One SDL gamepad sample as the XINPUT_GAMEPAD the game expects, by button position (SDL3 maps
// every pad that way): bottom / right / left / top = A / B / X / Y (Cross / Circle / Square /
// Triangle; on a Nintendo pad B / A / Y / X), L1 / R1 = LB / RB, L2 / R2 = the triggers, L3 / R3 =
// the stick clicks, Options / + = START, Share (Create) / - or a touchpad click = BACK. `down` has bit n set for SDL button
// n. SDL's stick Y grows downward and its triggers run 0..32767; XInput's Y grows upward and its
// triggers run 0..255.
inline XINPUT_GAMEPAD ToXInput(uint32_t down, const int16_t axes[6])
{
    static constexpr struct { SdlButton from; uint16_t to; } kButtons[] = {
        { South, 0x1000 }, { East, 0x2000 }, { West, 0x4000 }, { North, 0x8000 },
        { LeftShoulder, 0x0100 }, { RightShoulder, 0x0200 }, { LeftStick, 0x0040 }, { RightStick, 0x0080 },
        { DpadUp, 0x0001 }, { DpadDown, 0x0002 }, { DpadLeft, 0x0004 }, { DpadRight, 0x0008 },
        { Start, 0x0010 }, { Back, 0x0020 }, { Touchpad, 0x0020 },
    };
    XINPUT_GAMEPAD g{};
    for (const auto& b : kButtons)
        if (down & (1u << b.from)) g.wButtons |= b.to;
    auto flip = [](int16_t v) { return int16_t(v == -32768 ? 32767 : -v); };
    auto trigger = [](int16_t v) { return uint8_t(v <= 0 ? 0 : (int(v) * 255 + 16383) / 32767); };
    g.sThumbLX = axes[LeftX];
    g.sThumbLY = flip(axes[LeftY]);
    g.sThumbRX = axes[RightX];
    g.sThumbRY = flip(axes[RightY]);
    g.bLeftTrigger = trigger(axes[LeftTrigger]);
    g.bRightTrigger = trigger(axes[RightTrigger]);
    return g;
}

// Should Scan open this SDL device? `driver` is SDL's joystick GUID byte 14 (the backend: 'x'
// XInput, 'h' HIDAPI, 'v' virtual, 0 DirectInput, ...), `sony` a Sony pad (vendor 0x054C or SDL's
// PS3 / PS4 / PS5 type). XInput devices are read by kernel_xam.cpp already; SDL's virtual pads are
// not real controllers.
inline bool Wanted(uint8_t driver, bool sony, bool playStation, bool others)
{
    if (driver == 'x' || driver == 'v') return false;
    return sony ? playStation : others;
}

// An SDL mapping for a DirectInput pad SDL has no mapping for, in the layout most generic pads and
// arcade sticks use (the PS3 HID order): button 0..3 = Square / Cross / Circle / Triangle (X / A /
// B / Y), 4 / 5 = L1 / R1, 6 / 7 = L2 / R2 as trigger buttons, 8 = Select (BACK), 9 = Start, 10 /
// 11 = the stick clicks, 12 = the home button; hat 0 = D-pad; axes 0 / 1 the left stick, 2 / 3 the
// right. Only inputs the device has are mapped, and a stick only when `leftStick` / `rightStick`
// say both its axes rest at the centre (MapGeneric): a pedal or throttle at full travel would hold
// a direction forever. No axis ever becomes a trigger. Commas in the name would end its field:
// they become spaces. Players fix odd pads in Controller Setup or with a gamecontrollerdb.txt line.
inline std::string GenericMapping(const std::string& guid, std::string name, int buttons, int hats,
                                  bool leftStick, bool rightStick)
{
    for (char& c : name) if (c == ',') c = ' ';
    if (name.empty()) name = "Generic pad";
    std::string m = guid + "," + name;
    static constexpr const char* kButtons[] = { "x", "a", "b", "y", "leftshoulder", "rightshoulder",
                                                "lefttrigger", "righttrigger", "back", "start",
                                                "leftstick", "rightstick", "guide" };
    for (int b = 0; b < buttons && b < int(std::size(kButtons)); ++b)
        m += std::string(",") + kButtons[b] + ":b" + std::to_string(b);
    if (hats > 0) m += ",dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8";
    if (leftStick) m += ",leftx:a0,lefty:a1";
    if (rightStick) m += ",rightx:a2,righty:a3";
    return m + ",platform:Windows,";
}

} // namespace ps_pads
