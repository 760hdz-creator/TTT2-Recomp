// The small pictures the port draws over the game (practice_training.cpp, fight_overlay.cpp).
#pragma once
#include "../../ui/wine.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace overlay
{
// Where a picture goes, of 1280 x 720: x from the left edge, from the right one when `right`, or the picture's middle when `middle`.
struct Place { float x, y; bool right = false, middle = false; };

// A picture GDI writes text coverage into, coloured piece by piece.
class Canvas
{
public:
    Canvas(int w, int h) : w_(w), h_(h), dc_(CreateCompatibleDC(nullptr)), out_(size_t(w) * h)
    {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        bmp_ = dc_ ? CreateDIBSection(dc_, &bi, DIB_RGB_COLORS, &bits_, nullptr, 0) : nullptr;
        if (!bmp_) return;
        old_ = SelectObject(dc_, bmp_);
        SetBkMode(dc_, TRANSPARENT);
        SetTextColor(dc_, RGB(255, 255, 255));
    }
    ~Canvas()
    {
        if (font_) { SelectObject(dc_, oldFont_); DeleteObject(font_); }
        if (bmp_) { SelectObject(dc_, old_); DeleteObject(bmp_); }
        if (dc_) DeleteDC(dc_);
    }
    bool Ok() const { return bmp_ != nullptr; }
    void Box(int x0, int y0, int x1, int y1, uint32_t rgb, float a)
    {
        for (int y = (std::max)(y0, 0); y < (std::min)(y1, h_); ++y)
            for (int x = (std::max)(x0, 0); x < (std::min)(x1, w_); ++x) Blend(x, y, rgb, a);
    }
    // A box with round corners.
    void Round(float x0, float y0, float x1, float y1, float r, uint32_t rgb, float a)
    {
        const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hw = (x1 - x0) / 2, hh = (y1 - y0) / 2;
        for (int y = (std::max)(int(y0), 0); y < (std::min)(int(y1 + 1), h_); ++y)
            for (int x = (std::max)(int(x0), 0); x < (std::min)(int(x1 + 1), w_); ++x)
            {
                const float dx = std::fabs(x + .5f - cx) - hw + r, dy = std::fabs(y + .5f - cy) - hh + r;
                const float out = std::hypot((std::max)(dx, 0.f), (std::max)(dy, 0.f)) + (std::min)((std::max)(dx, dy), 0.f) - r;
                if (const float v = std::clamp(.5f - out, 0.f, 1.f); v > 0) Blend(x, y, rgb, a * v);
            }
    }
    int Width(int size, bool heavy, const std::string& text)
    {
        Font(size, heavy);
        SIZE s{};
        GetTextExtentPoint32A(dc_, text.c_str(), int(text.size()), &s);
        return s.cx;
    }
    // Text on a line `y`, from x to the right (align 0), centred on x (1) or ending at x (2); its width.
    int Text(int x, int y, int size, bool heavy, uint32_t rgb, const std::string& text, int align = 0)
    {
        Font(size, heavy);
        SIZE s{};
        GetTextExtentPoint32A(dc_, text.c_str(), int(text.size()), &s);
        x -= align == 1 ? s.cx / 2 : align == 2 ? s.cx : 0;
        const int top = std::clamp(y, 0, h_), bottom = std::clamp(y + int(s.cy), top, h_);
        std::memset(static_cast<uint8_t*>(bits_) + size_t(top) * w_ * 4, 0, size_t(bottom - top) * w_ * 4);
        TextOutA(dc_, x, y, text.c_str(), int(text.size()));
        GdiFlush();
        const auto* c = static_cast<const uint8_t*>(bits_);
        for (int yy = top; yy < bottom; ++yy)
            for (int xx = (std::max)(x - 4, 0); xx < (std::min)(x + int(s.cx) + 8, w_); ++xx)
                if (const uint8_t v = c[(size_t(yy) * w_ + xx) * 4 + 1]) Blend(xx, yy, rgb, v / 255.f);
        return s.cx;
    }
    void Dot(float cx, float cy, float r, uint32_t rgb, float a)
    {
        Fill(cx, cy, r + 1, rgb, a, [&](float x, float y) { return r - std::hypot(x, y); });
    }
    // An arrow `r` long each way from its centre, pointing to (dx, dy).
    void Arrow(float cx, float cy, float r, float dx, float dy, uint32_t rgb)
    {
        const float n = std::hypot(dx, dy);
        dx /= n; dy /= n;
        Fill(cx, cy, r + 1, rgb, 1, [&](float x, float y) {
            const float along = x * dx + y * dy, across = std::fabs(y * dx - x * dy);
            const float head = (std::min)(along, (r - along - across) * .7071f), shaft = (std::min)({ along + r, .5f - along, r * .3f - across });
            return (std::max)(head, shaft);
        });
    }
    std::vector<uint32_t>& Pixels() { return out_; }

private:
    void Font(int size, bool heavy)
    {
        if (font_ && size == size_ && heavy == heavy_) return;
        HFONT font = CreateFontW(-size, 0, 0, 0, heavy ? FW_BOLD : FW_SEMIBOLD, heavy, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, ui::TextFont());
        HGDIOBJ was = SelectObject(dc_, font);
        if (font_) DeleteObject(font_); else oldFont_ = was;
        font_ = font; size_ = size; heavy_ = heavy;
    }
    // `inside`: how far a point (from the centre) lies inside the shape, in pixels.
    template <class F> void Fill(float cx, float cy, float reach, uint32_t rgb, float a, F inside)
    {
        for (int y = (std::max)(int(cy - reach), 0); y < (std::min)(int(cy + reach) + 1, h_); ++y)
            for (int x = (std::max)(int(cx - reach), 0); x < (std::min)(int(cx + reach) + 1, w_); ++x)
                if (const float v = std::clamp(inside(x + .5f - cx, y + .5f - cy) + .5f, 0.f, 1.f); v > 0) Blend(x, y, rgb, a * v);
    }
    void Blend(int x, int y, uint32_t rgb, float a)                    // over, premultiplied BGRA
    {
        uint32_t& p = out_[size_t(y) * w_ + x];
        uint32_t r = 0;
        for (int i = 0; i < 4; ++i)
        {
            const float src = i == 3 ? 255.f : float(rgb >> (i * 8) & 0xFF), dst = float(p >> (i * 8) & 0xFF);
            r |= uint32_t(std::clamp(src * a + dst * (1 - a), 0.f, 255.f) + .5f) << (i * 8);
        }
        p = r;
    }
    int w_, h_;
    HDC dc_;
    HBITMAP bmp_ = nullptr;
    HGDIOBJ old_ = nullptr;
    void* bits_ = nullptr;
    HFONT font_ = nullptr;
    HGDIOBJ oldFont_ = nullptr;
    int size_ = 0;
    bool heavy_ = false;
    std::vector<uint32_t> out_;
};
}
