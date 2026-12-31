// The window of the installer and the launcher: a 1280 x 720 canvas drawn with Direct2D, in the port's own red-and-blue
// arena style. No controls from Windows: Frame() draws everything and asks for its buttons each time ("was it pressed?"),
// and mouse, keyboard and Xbox controller all work the same buttons. All art and sound is original, none from the game.
//   <program> --shot <file.png> <page> [seconds]   draws a page without any window (tests; see Shot)
//   TTT2_PAD_SCRIPT="2.0:RB 3.5:A"               presses controller buttons at these seconds, focus or not (tests)
//   TTT2_SHOT_REAL=1                             --shot takes as long as it says, for work that needs its time (tests)
//   TTT2_WINDOW_AT=x,y                             where the window opens (tests, as in the game)
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "ui/other_pads.h"

namespace stage {

using Color = D2D1_COLOR_F;
inline Color Rgb(uint32_t hex, float a = 1) { return { float(hex >> 16 & 255) / 255, float(hex >> 8 & 255) / 255, float(hex & 255) / 255, a }; }
constexpr uint32_t kBack = 0x08090D, kPanel = 0x11141B, kRaised = 0x202530, kLine = 0x414652, kRed = 0xF04851, kRedDeep = 0xB3141F, kBlue = 0x58A6FF,
                   kBlueDeep = 0x1D4F94, kText = 0xF1F3F6, kDim = 0xA9B1BE, kGood = 0x53D69A, kWarn = 0xFFB85B, kBad = 0xFF7777, kOff = 0x777E8C;

struct Box {
    float x, y, w, h;
    bool Has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    Box In(float d) const { return { x + d, y + d, w - 2 * d, h - 2 * d }; }
    D2D1_RECT_F R() const { return { x, y, x + w, y + h }; }
    float Mx() const { return x + w / 2; }
    float My() const { return y + h / 2; }
};
constexpr int IdBag = 990;
enum class Face { Huge, Title, Head, Panel, Play, Label, Button, Body, Small, Mono, Count };
enum class Look { Red, Blue, Plain, Quiet };
enum class Sound { Move, Press, Good, Bad, Light, Heavy, Tag, Ko };
enum Align { Left = 0, Center = 1, Right = 2, Middle = 4, OneLine = 8 };

// A punching bag on its chain; hitting it, or passing it with the mouse, swings it.
// Impact Training: something to do while the files are copied. A ring closes on a mark; strike when it touches.
// It never slows or stops the work beside it.
struct Swing {
    float angle = 0, speed = 0, last = -1, quiet = 9;     // degrees; the mouse's place last frame; seconds since a hit
    int hits = 0;
};
struct Training {
    bool on = false;
    int score = 0, combo = 0, best = 0;
    void Stop() { on = false; combo = 0; }
    Swing bag;
    float next = 0, said = 0, pop = 0;
    int kind = 1;
    bool used = false;
    std::wstring word;
    uint32_t wordColor = kText;
};

class App {
public:
    virtual ~App();
    // Opens the window and runs until Quit. False: Direct2D is not there.
    bool Run(HINSTANCE inst, const wchar_t* title, int icon);
    // Draws `seconds` of frames off the screen and saves the last one as a PNG.
    bool Shot(const wchar_t* png, float seconds);
    void Quit() { quit_ = true; }
    HWND Window() const { return wnd_; }

protected:
    virtual void Frame() = 0;
    virtual void Dropped(const std::vector<std::wstring>&) {}
    virtual bool MayClose() { return true; }                  // the X, Alt+F4
    virtual void Started() {}
    virtual void Always() {}                                  // each turn, also while the window is minimized
    virtual void ToastClicked() {}

    // --- input of this frame
    bool Back() const { return back_ && !blocked_; }          // Esc, B
    int Tag() const { return blocked_ ? 0 : tag_; }           // Q / LB: -1, E / RB: +1
    int Strike() const { return strike_; }                    // 1 light (J, X), 2 heavy (K, Y)
    bool Pad() const { return pad_; }                         // the last input came from a controller
    const wchar_t* Key(const wchar_t* xbox) const;            // that button's name on the controller in use ("A": "Cross")
    // The sign of a button as it looks on the controller in use, or the key that does the same. Returns its width.
    float Glyph(const wchar_t* xbox, float x, float y, float size = 28);
    void Hints(float x, float y, const std::vector<std::pair<const wchar_t*, const wchar_t*>>& all);      // a row of signs and what they do
    void PadsFrom(const std::wstring& sdl) { others_.Start(sdl); }          // PlayStation and other pads too
    float Scroll() const { return blocked_ ? 0 : scroll_; }   // pixels: wheel, right stick, Page Up/Down; Up/Down while Reads
    void Reads(bool on) { reads_ = on; }                      // this page is text: Up and Down scroll it
    void Toast(const std::wstring& title, const std::wstring& text);        // a notification from Windows
    void Raise();                                             // the window to the front
    float Dt() const { return dt_; }
    float Time() const { return time_; }
    bool Calm() const { return calm_; }                       // Windows' "animation effects" are off
    float MouseX() const { return mx_; }
    float MouseY() const { return my_; }

    // --- things that can be pressed
    bool Button(int id, Box b, const std::wstring& text, Look look = Look::Plain, bool on = true, Face face = Face::Button);
    bool Row(int id, Box b, uint32_t accent, bool on = true, bool chosen = false);      // a pressable panel; the caller writes in it
    bool Check(int id, Box b, const std::wstring& text, bool& value, bool on = true);
    void Focus(int id) { focus_ = id; }
    int Focused() const { return focus_; }
    bool Hot(int id) const { return hot_ == id; }
    void Block(bool on) { blocked_ = on; }                    // what is drawn next cannot be pressed (it is under a dialog)

    // --- drawing
    void Fill(Box b, Color c);
    void Shade(Box b, Color from, Color to, bool down = false);
    void Glow(float x, float y, float rx, float ry, Color c);
    void Panel(Box b, uint32_t accent, float alpha = .86f, float cut = 14);
    void Cut(Box b, float cut, const Color* fill, const Color* line, float width = 1);
    void Slant(Box b, float lean, Color c);                   // a parallelogram: the top edge is `lean` further right
    void Poly(const std::vector<D2D1_POINT_2F>& p, const Color* fill, const Color* line = nullptr, float width = 1);
    void Line(float x0, float y0, float x1, float y1, Color c, float width = 1);
    void Ring(float x, float y, float r, Color c, float width);
    void Disc(float x, float y, float r, Color c);
    void Text(Face f, Box b, const std::wstring& t, Color c, int align = Left, float skew = 0, float scale = 1);
    float Wide(Face f, const std::wstring& t);
    float Tall(Face f, const std::wstring& t, float w);       // height of the wrapped text
    void Clip(Box b);                                         // what is drawn next stays inside, until Unclip
    void Unclip();
    void Picture(int resource, Box b, float alpha = 1, float turn = 0, float px = 0, float py = 0, bool mirror = false);
    float Shape(int resource);                                // width / height, 0 when it is not in this program
    void Meter(Box b, float value, uint32_t a, uint32_t z);   // the slanted bar; value < 0: no known total
    void Backdrop(int resource, float tag);                   // the arena: tag -1 red .. +1 blue
    void Header(int logo, const std::wstring& right);         // logo, window buttons
    void Sparks(float x, float y, int count, uint32_t color, float speed = 420);
    void Play(Sound s);
    void Train(Training& t, Box b, int bag, int id);
    void Bag(Swing& s, Box b, int bag, int id);               // the big one: `b` from the top of its chain to its foot
    void Mute(bool on) { mute_ = on; }
    bool Muted() const { return mute_; }
    float Ease(int id, float to, float rate = 14);            // a value that moves to `to`, kept by id
    void Shift(float x, float y, float alpha);                // offset and opacity of what is drawn next
    float Rand(float a, float b);

private:
    struct Item { int id; Box b; };
    struct Spark { float x, y, vx, vy, life, full; uint32_t color; };
    struct Bolt { std::vector<D2D1_POINT_2F> p; float age; uint32_t color; };
    struct Pic { IWICFormatConverter* src = nullptr; ID2D1Bitmap* bmp = nullptr; float w = 0, h = 0; };

    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l);
    LRESULT Handle(UINT m, WPARAM w, LPARAM l);
    bool Setup();
    void Place(bool first);
    void Tick(float dt);
    void Draw();
    void Loop();
    void DropTarget();
    enum class Wash { Right, Down, Round };
    ID2D1BitmapBrush* Paint(Color from, Color to, Wash kind, float alpha, const D2D1_MATRIX_3X2_F& m);
    void ReadPad();
    int Script();
    void Step(int dx, int dy);
    bool Press(int id, Box b, bool on);
    Pic* Find(int resource);
    void Move(Swing& s);
    ID2D1SolidColorBrush* Ink(Color c);
    IDWriteTextLayout* Lay(Face f, const std::wstring& t, float w, float h, int align);
    void NewBolt();
    void Base();
    HRESULT Matrix(const D2D1_MATRIX_3X2_F& m);

    HWND wnd_ = nullptr;
    ID2D1Factory* d2d_ = nullptr;
    IDWriteFactory* write_ = nullptr;
    IWICImagingFactory* wic_ = nullptr;
    ID2D1RenderTarget* rt_ = nullptr;
    ID2D1HwndRenderTarget* screen_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    IDWriteTextFormat* faces_[int(Face::Count)] = {};
    std::map<int, Pic> pics_;
    std::map<std::pair<uint64_t, Wash>, ID2D1Bitmap*> washes_;         // gradient pictures by their colours
    std::map<int, float> ease_;
    std::vector<Item> items_, last_;
    std::vector<Spark> sparks_;
    std::vector<Bolt> bolts_;
    float scale_ = 1, mx_ = -1, my_ = -1, dt_ = 0, time_ = 0, nextBolt_ = 1.2f, sx_ = 0, sy_ = 0, alpha_ = 1;
    OtherPads others_;
    float scroll_ = 0, script_ = 0;
    bool reads_ = false, tray_ = false;
    Maker maker_ = Maker::Xbox;
    int focus_ = 0, hot_ = 0, down_ = 0, fire_ = 0, tag_ = 0, strike_ = 0, padWas_ = 0;
    float padWait_ = 0;
    bool padHeld_ = false;
    uint32_t seed_ = 0x2C1B3C6D;
    bool quit_ = false, blocked_ = false, back_ = false, keys_ = false, pad_ = false, calm_ = false, mute_ = false, up_ = false, shot_ = false;
};

} // namespace stage
