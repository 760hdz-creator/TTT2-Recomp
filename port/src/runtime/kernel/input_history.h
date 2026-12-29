// Practice's input history: what one side pressed, newest first, each with the frames it was held. No game access here
// (practice_training.cpp gives it the fighter's buttons once a battle tick).
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace input_history
{
constexpr size_t kRows = 24;
constexpr int kMostFrames = 999;

struct Input
{
    uint8_t direction = 0;      // as on the screen: 1 up, 2 down, 4 left, 8 right
    uint8_t buttons = 0;        // 1, 2, 4, 8 for 1 to 4, 16 for tag
    int frames = 0;
    bool Same(const Input& o) const { return direction == o.direction && buttons == o.buttons; }
};

class History
{
public:
    // True when a new input began: every line moves down one.
    bool Tick(uint8_t direction, uint8_t buttons)
    {
        const Input now{ direction, buttons, 1 };
        if (count_ && rows_[0].Same(now))
        {
            rows_[0].frames = (std::min)(rows_[0].frames + 1, kMostFrames);
            return false;
        }
        std::copy_backward(rows_.begin(), rows_.end() - 1, rows_.end());
        rows_[0] = now;
        count_ = (std::min)(count_ + 1, kRows);
        if (direction || buttons) used_ = true;
        return true;
    }
    size_t Count() const { return count_; }
    const Input& Row(size_t i) const { return rows_[i]; }
    bool Used() const { return used_; }         // a side nobody plays stays empty

private:
    std::array<Input, kRows> rows_{};
    size_t count_ = 0;
    bool used_ = false;
};
}
