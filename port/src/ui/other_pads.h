// PlayStation and other controllers for the launcher, through the SDL3.dll that lies beside the game. Xbox pads are read
// through XInput (stage_ui.cpp) and left out here. Without that file there are only Xbox pads.
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace stage {

enum class Maker { Xbox, Sony, Nintendo };           // whose names and signs the buttons carry

class OtherPads {
public:
    ~OtherPads();
    void Start(const std::wstring& dll);        // the full path: never searched for
    int Buttons() const { return buttons_; }    // XINPUT_GAMEPAD_* bits; the left stick counts as the D-pad
    float Look() const { return look_; }        // right stick, up -1 .. +1 down
    Maker Kind() const { return kind_; }        // of the pad used last
private:
    void Work(std::wstring dll);
    std::thread thread_;
    std::atomic<bool> stop_ = false;
    std::atomic<Maker> kind_ = Maker::Xbox;
    std::atomic<int> buttons_ = 0;
    std::atomic<float> look_ = 0;
};

} // namespace stage
