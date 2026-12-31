// See stage_ui.h.
#include "ui/stage_ui.h"
#include "ui/wine.h"

#include <dwmapi.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <windowsx.h>
#include <xinput.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace stage {
namespace {
constexpr float kW = 1280, kH = 720, kPi = 3.14159265f;
constexpr int IdMin = -101, IdClose = -102, IdSound = -103;
template <class T> void Drop(T*& p) { if (p) p->Release(); p = nullptr; }
float Clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

// The sounds are made here, once: short tones and noise, 22 kHz mono.
const std::vector<uint8_t>& Wave(Sound s) {
    static std::vector<uint8_t> made[8];
    std::vector<uint8_t>& out = made[int(s)];
    if (!out.empty()) return out;
    constexpr int kRate = 22050;
    struct Tone { float from, to, len, gain, noise, delay; };
    static const std::vector<Tone> all[8] = {
        { { 900, 900, .025f, .10f, 0, 0 } },                                                        // Move
        { { 420, 840, .07f, .20f, .05f, 0 }, { 1260, 1260, .06f, .10f, 0, .04f } },                 // Press
        { { 660, 660, .08f, .16f, 0, 0 }, { 990, 990, .16f, .16f, 0, .08f } },                      // Good
        { { 220, 150, .22f, .24f, .08f, 0 } },                                                      // Bad
        { { 190, 70, .10f, .45f, .30f, 0 } },                                                       // Light
        { { 130, 38, .22f, .60f, .35f, 0 } },                                                       // Heavy
        { { 240, 1300, .14f, .12f, .25f, 0 } },                                                     // Tag
        { { 110, 30, .60f, .65f, .30f, 0 }, { 520, 512, .50f, .14f, 0, .05f }, { 780, 770, .50f, .10f, 0, .05f } },    // Ko
    };
    float len = 0;
    for (const Tone& t : all[int(s)]) len = (std::max)(len, t.delay + t.len);
    const int n = int(len * kRate);
    std::vector<float> mix(size_t(n), 0.f);
    uint32_t r = 12345;
    for (const Tone& t : all[int(s)]) {
        float phase = 0, low = 0;
        const int at = int(t.delay * kRate), count = int(t.len * kRate);
        for (int i = 0; i < count && at + i < n; ++i) {
            const float k = float(i) / count, fade = (1 - k) * (1 - k) * (std::min)(1.f, i / 40.f);
            phase += 2 * kPi * (t.from * std::pow(t.to / t.from, k)) / kRate;
            r = r * 1664525 + 1013904223;
            low += (float(int32_t(r)) / 2147483648.f - low) * .35f;
            mix[size_t(at + i)] += (std::sin(phase) * t.gain + low * t.noise) * fade;
        }
    }
    const uint32_t bytes = uint32_t(n) * 2;
    out.resize(44 + bytes);
    const auto put = [&](size_t at, uint32_t v, int size) { std::memcpy(&out[at], &v, size_t(size)); };
    std::memcpy(&out[0], "RIFF", 4); put(4, 36 + bytes, 4); std::memcpy(&out[8], "WAVEfmt ", 8);
    put(16, 16, 4); put(20, 1, 2); put(22, 1, 2); put(24, kRate, 4); put(28, kRate * 2, 4); put(32, 2, 2); put(34, 16, 2);
    std::memcpy(&out[36], "data", 4); put(40, bytes, 4);
    for (int i = 0; i < n; ++i) { const int16_t v = int16_t(Clamp(mix[size_t(i)], -1, 1) * 26000); std::memcpy(&out[44 + size_t(i) * 2], &v, 2); }
    return out;
}
} // namespace

App::~App() {
    PlaySoundW(nullptr, nullptr, 0);
    DropTarget();
    for (auto& [id, p] : pics_) Drop(p.src);
    for (auto*& f : faces_) Drop(f);
    Drop(wic_); Drop(write_); Drop(d2d_);
}

bool App::Setup() {
    BOOL anim = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &anim, 0);
    calm_ = !anim;
    seed_ ^= shot_ ? 0 : GetTickCount();
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&write_))) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_)))) return false;
    // Bahnschrift: Windows 10 1709 and later. Wine and Proton have none of these: Proton answers for Segoe UI with Times
    // New Roman, so there the names are not asked for. They do have an Arial and a Lucida Console.
    const bool wine = ui::OnWine();
    IDWriteFontCollection* fonts = nullptr;
    if (FAILED(write_->GetSystemFontCollection(&fonts))) return false;
    const auto has = [&](const wchar_t* name) { UINT32 at = 0; BOOL is = FALSE; return !wine && SUCCEEDED(fonts->FindFamilyName(name, &at, &is)) && is; };
    const wchar_t* const text = has(L"Segoe UI") ? L"Segoe UI" : L"Arial";
    const wchar_t* const show = has(L"Bahnschrift") ? L"Bahnschrift" : text;
    const wchar_t* const code = has(L"Consolas") ? L"Consolas" : L"Lucida Console";
    fonts->Release();
    struct { const wchar_t* name; int weight; float size; } f[int(Face::Count)] = {
        { show, 700, 128 }, { show, 700, 40 }, { show, 600, 30 }, { show, 600, 23 }, { show, 700, 54 },
        { text, 600, 20 }, { text, 600, 17 }, { text, 400, 17 }, { text, 400, 15 }, { code, 400, 13 } };
    for (int i = 0; i < int(Face::Count); ++i)
        if (FAILED(write_->CreateTextFormat(f[i].name, nullptr, DWRITE_FONT_WEIGHT(f[i].weight), DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                            f[i].size, L"en-us", &faces_[i]))) return false;
    return true;
}

void App::DropTarget() {
    for (auto& [id, p] : pics_) Drop(p.bmp);
    for (auto& [key, bmp] : washes_) Drop(bmp);
    washes_.clear();
    Drop(brush_);
    if (screen_) { Drop(screen_); rt_ = nullptr; }
    Drop(rt_);
}

App::Pic* App::Find(int resource) {
    Pic& p = pics_[resource];
    if (!p.src) {
        const HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(resource), MAKEINTRESOURCEW(10));
        if (!res) return nullptr;
        IWICStream* s = nullptr;
        IWICBitmapDecoder* d = nullptr;
        IWICBitmapFrameDecode* f = nullptr;
        if (SUCCEEDED(wic_->CreateStream(&s)) &&
            SUCCEEDED(s->InitializeFromMemory(static_cast<BYTE*>(LockResource(LoadResource(nullptr, res))), SizeofResource(nullptr, res))) &&
            SUCCEEDED(wic_->CreateDecoderFromStream(s, nullptr, WICDecodeMetadataCacheOnLoad, &d)) && SUCCEEDED(d->GetFrame(0, &f)) &&
            SUCCEEDED(wic_->CreateFormatConverter(&p.src)) &&
            FAILED(p.src->Initialize(f, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) Drop(p.src);
        Drop(f); Drop(d); Drop(s);
        if (!p.src) return nullptr;
        UINT w = 0, h = 0;
        p.src->GetSize(&w, &h);
        p.w = float(w);
        p.h = float(h);
    }
    if (!p.bmp && rt_) rt_->CreateBitmapFromWicBitmap(p.src, nullptr, &p.bmp);
    return &p;
}
float App::Shape(int resource) { const Pic* p = Find(resource); return p && p->h ? p->w / p->h : 0; }

// ---------------------------------------------------------------- drawing

HRESULT App::Matrix(const D2D1_MATRIX_3X2_F& m) {
    const D2D1::Matrix3x2F view(scale_, 0, 0, scale_, sx_ * scale_, sy_ * scale_);
    rt_->SetTransform(*D2D1::Matrix3x2F::ReinterpretBaseType(&m) * view);
    return S_OK;
}
void App::Base() { Matrix(D2D1::Matrix3x2F::Identity()); }
void App::Shift(float x, float y, float alpha) { sx_ = x; sy_ = y; alpha_ = alpha; Base(); }
ID2D1SolidColorBrush* App::Ink(Color c) { c.a *= alpha_; brush_->SetColor(c); return brush_; }
void App::Fill(Box b, Color c) { rt_->FillRectangle(b.R(), Ink(c)); }
// Gradients are pictures made here, not Direct2D's own: Wine and Proton draw those without their transparency. The
// colours are premultiplied, as the target wants them. An ellipse's picture is square, a ramp's is one row or
// one column (not one turned: Wine gets a turned brush wrong).
ID2D1BitmapBrush* App::Paint(Color from, Color to, Wash kind, float alpha, const D2D1_MATRIX_3X2_F& m) {
    const auto byte = [](float v) { return uint64_t(std::clamp(v, 0.f, 1.f) * 255 + .5f); };
    const auto pack = [&](Color c) { return byte(c.r) << 24 | byte(c.g) << 16 | byte(c.b) << 8 | byte(c.a); };
    const std::pair key{ pack(from) << 32 | pack(to), kind };
    ID2D1Bitmap*& bmp = washes_[key];
    const bool round = kind == Wash::Round;
    const int w = round ? 128 : kind == Wash::Down ? 1 : 256, h = round ? 128 : kind == Wash::Down ? 256 : 1;
    if (!bmp) {
        std::vector<uint32_t> px(size_t(w) * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                Color c = from;
                if (round) {                                      // full in the middle, .32 at .45 of the way, nothing at the edge
                    const float r = std::hypot((x + .5f) / w * 2 - 1, (y + .5f) / h * 2 - 1);
                    c.a *= r < .45f ? 1 - .68f * r / .45f : std::max(0.f, .32f * (1 - (r - .45f) / .55f));
                } else {
                    const float t = kind == Wash::Down ? (y + .5f) / h : (x + .5f) / w;
                    c = { from.r + (to.r - from.r) * t, from.g + (to.g - from.g) * t, from.b + (to.b - from.b) * t, from.a + (to.a - from.a) * t };
                }
                px[size_t(y) * w + x] = uint32_t(byte(c.a) << 24 | byte(c.r * c.a) << 16 | byte(c.g * c.a) << 8 | byte(c.b * c.a));
            }
        if (FAILED(rt_->CreateBitmap(D2D1::SizeU(UINT32(w), UINT32(h)), px.data(), UINT32(w) * 4,
                                     D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), &bmp))) bmp = nullptr;
    }
    ID2D1BitmapBrush* b = nullptr;
    if (bmp) rt_->CreateBitmapBrush(bmp, D2D1::BitmapBrushProperties(), D2D1::BrushProperties(alpha, D2D1::Matrix3x2F::Scale(1.f / w, 1.f / h) * *D2D1::Matrix3x2F::ReinterpretBaseType(&m)), &b);
    return b;
}
void App::Shade(Box b, Color from, Color to, bool down) {
    if (ID2D1BitmapBrush* g = Paint(from, to, down ? Wash::Down : Wash::Right, alpha_, D2D1::Matrix3x2F(b.w, 0, 0, b.h, b.x, b.y))) { rt_->FillRectangle(b.R(), g); g->Release(); }
}
void App::Glow(float x, float y, float rx, float ry, Color c) {
    const float a = c.a * alpha_;
    c.a = 1;
    if (ID2D1BitmapBrush* g = Paint(c, c, Wash::Round, a, D2D1::Matrix3x2F(2 * rx, 0, 0, 2 * ry, x - rx, y - ry))) { rt_->FillEllipse({ { x, y }, rx, ry }, g); g->Release(); }
}
void App::Poly(const std::vector<D2D1_POINT_2F>& p, const Color* fill, const Color* line, float width) {
    ID2D1PathGeometry* g = nullptr;
    ID2D1GeometrySink* s = nullptr;
    if (p.size() > 1 && SUCCEEDED(d2d_->CreatePathGeometry(&g)) && SUCCEEDED(g->Open(&s))) {
        s->BeginFigure(p[0], D2D1_FIGURE_BEGIN_FILLED);
        s->AddLines(p.data() + 1, UINT32(p.size() - 1));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        s->Close();
        if (fill) rt_->FillGeometry(g, Ink(*fill));
        if (line) rt_->DrawGeometry(g, Ink(*line), width);
    }
    Drop(s); Drop(g);
}
void App::Cut(Box b, float c, const Color* fill, const Color* line, float width) {
    Poly({ { b.x, b.y }, { b.x + b.w - c, b.y }, { b.x + b.w, b.y + c }, { b.x + b.w, b.y + b.h }, { b.x + c, b.y + b.h }, { b.x, b.y + b.h - c } }, fill, line, width);
}
void App::Slant(Box b, float lean, Color c) { Poly({ { b.x + lean, b.y }, { b.x + b.w + lean, b.y }, { b.x + b.w, b.y + b.h }, { b.x, b.y + b.h } }, &c); }
void App::Panel(Box b, uint32_t accent, float alpha, float cut) {
    const Color back = Rgb(kPanel, alpha), line = Rgb(kLine, .9f);
    Cut(b, cut, &back, &line, 1);
    const float t = b.w * .34f;
    for (int i = 3; i > 0; --i) Line(b.x, b.y, b.x + t, b.y, Rgb(accent, .16f), float(i) * 3);
    Line(b.x, b.y, b.x + t, b.y, Rgb(accent), 2);
    Line(b.x + b.w - t, b.y + b.h, b.x + b.w, b.y + b.h, Rgb(accent, .8f), 2);
}
void App::Line(float x0, float y0, float x1, float y1, Color c, float width) { rt_->DrawLine({ x0, y0 }, { x1, y1 }, Ink(c), width); }
void App::Ring(float x, float y, float r, Color c, float width) { rt_->DrawEllipse({ { x, y }, r, r }, Ink(c), width); }
void App::Disc(float x, float y, float r, Color c) { rt_->FillEllipse({ { x, y }, r, r }, Ink(c)); }

IDWriteTextLayout* App::Lay(Face f, const std::wstring& t, float w, float h, int align) {
    IDWriteTextLayout* l = nullptr;
    if (FAILED(write_->CreateTextLayout(t.c_str(), UINT32(t.size()), faces_[int(f)], (std::max)(w, 1.f), (std::max)(h, 1.f), &l))) return nullptr;
    l->SetTextAlignment((align & 3) == Center ? DWRITE_TEXT_ALIGNMENT_CENTER : (align & 3) == Right ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    l->SetParagraphAlignment(align & Middle ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    if (align & OneLine) {
        l->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* dots = nullptr;
        const DWRITE_TRIMMING trim = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        if (SUCCEEDED(write_->CreateEllipsisTrimmingSign(l, &dots))) { l->SetTrimming(&trim, dots); dots->Release(); }
    }
    return l;
}
void App::Text(Face f, Box b, const std::wstring& t, Color c, int align, float skew, float scale) {
    if (t.empty()) return;
    IDWriteTextLayout* l = Lay(f, t, b.w, b.h, align);
    if (!l) return;
    const D2D1_POINT_2F mid = { b.Mx(), b.My() };
    if (skew != 0 || scale != 1) Matrix(D2D1::Matrix3x2F::Skew(-skew, 0, mid) * D2D1::Matrix3x2F::Scale(scale, scale, mid));
    rt_->DrawTextLayout({ b.x, b.y }, l, Ink(c));
    if (skew != 0 || scale != 1) Base();
    l->Release();
}
float App::Wide(Face f, const std::wstring& t) {
    IDWriteTextLayout* l = Lay(f, t, 4000, 200, Left);
    DWRITE_TEXT_METRICS m{};
    if (l) { l->GetMetrics(&m); l->Release(); }
    return m.widthIncludingTrailingWhitespace;
}
float App::Tall(Face f, const std::wstring& t, float w) {
    IDWriteTextLayout* l = Lay(f, t, w, 4000, Left);
    DWRITE_TEXT_METRICS m{};
    if (l) { l->GetMetrics(&m); l->Release(); }
    return m.height;
}
void App::Clip(Box b) { rt_->PushAxisAlignedClip(b.R(), D2D1_ANTIALIAS_MODE_ALIASED); }
void App::Unclip() { rt_->PopAxisAlignedClip(); }
void App::Picture(int resource, Box b, float alpha, float turn, float px, float py, bool mirror) {
    Pic* p = Find(resource);
    if (!p || !p->bmp) return;
    const D2D1_POINT_2F mid = { b.Mx(), b.My() };
    D2D1::Matrix3x2F m = D2D1::Matrix3x2F::Identity();
    if (mirror) m = D2D1::Matrix3x2F::Scale(-1, 1, mid);
    if (turn != 0) m = m * D2D1::Matrix3x2F::Rotation(turn, { px, py });
    Matrix(m);
    rt_->DrawBitmap(p->bmp, b.R(), alpha * alpha_, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    Base();
}
void App::Meter(Box b, float value, uint32_t a, uint32_t z) {
    const float lean = b.h * .36f;
    Slant({ b.x - 3, b.y - 3, b.w + 6, b.h + 6 }, lean, Rgb(0x000000, .7f));
    Slant(b, lean, Rgb(0x1A1E28));
    ID2D1PathGeometry* g = nullptr;
    ID2D1GeometrySink* s = nullptr;
    float x0 = b.x, x1 = b.x + b.w * Clamp(value, 0, 1);
    if (value < 0) {
        const float k = calm_ ? .35f : std::fmod(time_ / 1.2f, 1.f) * 1.3f - .3f;
        x0 = b.x + b.w * Clamp(k, 0, 1);
        x1 = b.x + b.w * Clamp(k + .3f, 0, 1);
    }
    if (x1 - x0 > 1 && SUCCEEDED(d2d_->CreatePathGeometry(&g)) && SUCCEEDED(g->Open(&s))) {
        s->BeginFigure({ x0 + lean, b.y }, D2D1_FIGURE_BEGIN_FILLED);
        const D2D1_POINT_2F p[3] = { { x1 + lean, b.y }, { x1, b.y + b.h }, { x0, b.y + b.h } };
        s->AddLines(p, 3);
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        s->Close();
        if (ID2D1BitmapBrush* br = Paint(Rgb(a), Rgb(z), Wash::Right, alpha_, D2D1::Matrix3x2F(b.w, 0, 0, b.h, b.x, b.y))) { rt_->FillGeometry(g, br); br->Release(); }
        Glow(x1, b.My(), b.h * 1.6f, b.h * 1.3f, Rgb(z, .5f));
        Line(x1 + lean, b.y, x1, b.y + b.h, Rgb(0xFFFFFF, .95f), 3);
    }
    Drop(s); Drop(g);
    for (int i = 1; i < 10; ++i) { const float x = b.x + b.w * i / 10; Line(x + lean, b.y, x, b.y + b.h, Rgb(0x000000, .35f), 2); }
}

void App::NewBolt() {
    const bool red = Rand(0, 1) < .5f;
    Bolt b{ {}, 0, red ? kRed : kBlue };
    const float x0 = red ? Rand(20, 170) : Rand(1110, 1260), x1 = red ? Rand(0, 210) : Rand(1070, 1280), y1 = Rand(300, 560);
    std::vector<D2D1_POINT_2F> p = { { x0, -10 }, { x1, y1 } };
    for (float amp = 70; amp > 6; amp *= .52f) {
        std::vector<D2D1_POINT_2F> q;
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            q.push_back(p[i]);
            q.push_back({ (p[i].x + p[i + 1].x) / 2 + Rand(-amp, amp), (p[i].y + p[i + 1].y) / 2 + Rand(-amp, amp) * .3f });
        }
        q.push_back(p.back());
        p.swap(q);
    }
    b.p.swap(p);
    bolts_.push_back(std::move(b));
}
void App::Backdrop(int resource, float tag) {
    Fill({ 0, 0, kW, kH }, Rgb(kBack));
    const float dx = calm_ || mx_ < 0 ? 0 : (mx_ / kW - .5f) * -14, dy = calm_ || my_ < 0 ? 0 : (my_ / kH - .5f) * -8;
    Picture(resource, { -16 + Ease(-201, dx, 4), -9 + Ease(-202, dy, 4), kW + 32, kH + 18 });
    Glow(0, 400, 620, 520, Rgb(kRedDeep, .30f * Clamp(.5f - tag * .5f, 0, 1)));
    Glow(kW, 400, 620, 520, Rgb(kBlueDeep, .42f * Clamp(.5f + tag * .5f, 0, 1)));
    for (const Bolt& b : bolts_) {
        const float a = (1 - b.age / .42f) * (std::fmod(b.age, .09f) < .05f ? 1.f : .6f);
        for (const auto& [w, k] : { std::pair{ 11.f, .10f }, { 5.f, .28f }, { 1.8f, 1.f } })
            for (size_t i = 0; i + 1 < b.p.size(); ++i)
                rt_->DrawLine(b.p[i], b.p[i + 1], Ink(w < 2 ? Rgb(0xFFFFFF, a * .9f) : Rgb(b.color, a * k)), w);
    }
    if (!calm_)                                                    // embers rising along the two sides
        for (int i = 0; i < 34; ++i) {
            const float speed = 16 + float(i * 37 % 23), life = std::fmod(time_ * speed + float(i * 211 % 760), 760.f);
            const bool red = i & 1;
            const float x = (red ? 0 : kW - 330) + float(i * 97 % 330) + std::sin(time_ * .7f + float(i)) * 14, y = kH + 20 - life;
            Disc(x, y, 1 + float(i % 3) * .6f, Rgb(red ? 0xFF7A5C : 0x8CC8FF, .75f * std::sin(life / 760 * kPi)));
        }
}

// ---------------------------------------------------------------- what can be pressed

bool App::Press(int id, Box b, bool on) {
    if (blocked_ || !on) return false;
    items_.push_back({ id, b });
    return fire_ == id;
}
bool App::Button(int id, Box b, const std::wstring& text, Look look, bool on, Face face) {
    const bool hit = Press(id, b, on), focus = !blocked_ && on && focus_ == id && (keys_ || pad_);
    const float hot = Ease(id * 8 + 1, on && !blocked_ && (hot_ == id || focus) ? 1.f : 0.f, 18), down = on && down_ == id && hot_ == id ? 1.f : 0.f;
    const float cut = (std::min)(14.f, b.h * .28f);
    const bool strong = look == Look::Red || look == Look::Blue;
    const uint32_t accent = look == Look::Red ? kRed : kBlue;
    Color fill = !on ? Rgb(0x1A1D25, .85f) : strong ? Rgb(look == Look::Red ? kRedDeep : kBlueDeep) : Rgb(look == Look::Quiet ? 0x0E1016 : kRaised, look == Look::Quiet ? .82f : .95f);
    if (on) {
        const Color to = strong ? Rgb(look == Look::Red ? 0xE02A35 : 0x2F78D6) : Rgb(0x343C4E);
        const float k = hot * (1 - down * .6f);
        fill = { fill.r + (to.r - fill.r) * k, fill.g + (to.g - fill.g) * k, fill.b + (to.b - fill.b) * k, fill.a + (1 - fill.a) * k };
    }
    if (strong && on) for (int i = 1; i <= 3; ++i) { const Color c = Rgb(accent, .05f + .07f * hot); Cut(b.In(-2.f * i), cut + i, nullptr, &c, 3); }
    const Color line = !on ? Rgb(kLine, .5f) : strong ? Rgb(accent) : Rgb(kLine, 1);
    Cut(b, cut, &fill, &line, strong ? 1.5f : 1);
    if (on && hot > .01f && !strong) Fill({ b.x, b.y + 8, 4, b.h - 16 }, Rgb(0xFFFFFF, hot));
    if (focus && pad_ && b.h >= 40) { const float g = b.h > 80 ? 40.f : 26.f; Glyph(L"A", b.x + b.w - g - (b.h > 80 ? 26 : 8), b.My() - g / 2, g); }
    if (focus) { const Color w = Rgb(0xFFFFFF); Cut(b.In(-4), cut + 2, nullptr, &w, 2); }
    Text(face, { b.x + 6, b.y + down, b.w - 12, b.h }, text, on ? Rgb(strong || look != Look::Quiet ? 0xFFFFFF : kDim) : Rgb(kOff), Center | Middle | OneLine, face == Face::Play ? 10.f : 0.f);
    return hit;
}
bool App::Row(int id, Box b, uint32_t accent, bool on, bool chosen) {
    const bool hit = Press(id, b, on), focus = !blocked_ && on && focus_ == id && (keys_ || pad_);
    const float hot = Ease(id * 8 + 1, on && !blocked_ && (hot_ == id || focus) ? 1.f : 0.f, 18);
    const Color fill = Rgb(kPanel, .86f + .06f * hot), line = Rgb(chosen || hot > .5f ? accent : kLine, chosen ? 1.f : .5f + .5f * hot);
    Cut(b, 14, &fill, &line, chosen ? 2.f : 1.f);
    Shade({ b.x + 1, b.y + 1, b.w * .6f, b.h - 16 }, Rgb(accent, .06f + .16f * hot + (chosen ? .1f : 0)), Rgb(accent, 0));
    Fill({ b.x, b.y, 4 + 3 * hot, b.h - 14 }, Rgb(accent));
    if (focus) { const Color w = Rgb(0xFFFFFF); Cut(b.In(-4), 16, nullptr, &w, 2); }
    if (focus && pad_) Glyph(L"A", b.x + b.w - 40, b.My() - 14);
    return hit;
}
bool App::Check(int id, Box b, const std::wstring& text, bool& value, bool on) {
    const bool hit = Press(id, b, on), focus = !blocked_ && on && focus_ == id && (keys_ || pad_);
    if (hit) value = !value;
    const Box sq = { b.x + 4, b.My() - 12, 24, 24 };
    const Color fill = value ? Rgb(kBlueDeep) : Rgb(0x0E1016), line = Rgb(hot_ == id || value ? kBlue : kLine);
    Cut(sq, 6, &fill, &line, 1.5f);
    if (value) { Line(sq.x + 6, sq.y + 12, sq.x + 10, sq.y + 17, Rgb(0xFFFFFF), 2.5f); Line(sq.x + 10, sq.y + 17, sq.x + 18, sq.y + 7, Rgb(0xFFFFFF), 2.5f); }
    if (focus) { const Color w = Rgb(0xFFFFFF); Cut(b, 8, nullptr, &w, 2); }
    Text(Face::Body, { b.x + 40, b.y, b.w - 44, b.h }, text, Rgb(on ? kText : kOff), Middle);
    return hit;
}
void App::Header(int logo, const std::wstring& right) {
    Shade({ 0, 0, kW, 180 }, Rgb(0x000000, .86f), Rgb(0x000000, 0), true);
    Shade({ 0, 590, kW, 130 }, Rgb(0x000000, 0), Rgb(0x000000, .74f), true);
    const float shape = Shape(logo);
    if (shape > 0) Picture(logo, { 34, 10, 72 * shape, 72 });
    else Text(Face::Title, { 44, 20, 600, 50 }, L"TTT2 RECOMP", Rgb(kText), OneLine, 10);
    Text(Face::Small, { 312, 34, 200, 24 }, right, Rgb(kDim), Middle | OneLine);
    const bool was = blocked_;
    const auto mark = [&](int id, float x) {
        const Box b = { x, 18, 36, 36 };
        const bool hit = Press(id, b, true);
        if (hot_ == id || (focus_ == id && (keys_ || pad_))) { const Color c = id == IdClose ? Rgb(kRedDeep) : Rgb(0x343C4E); Cut(b, 6, &c, nullptr); }
        return hit;
    };
    if (mark(IdSound, 1120)) mute_ = !mute_;
    const Color c = Rgb(kText);
    Poly({ { 1131, 32 }, { 1136, 32 }, { 1142, 26 }, { 1142, 46 }, { 1136, 40 }, { 1131, 40 } }, &c);
    if (mute_) { Line(1146, 31, 1154, 41, c, 2); Line(1154, 31, 1146, 41, c, 2); }
    else { Line(1147, 32, 1147, 40, c, 2); Line(1152, 29, 1152, 43, c, 2); }
    if (mark(IdMin, 1160) && wnd_) ShowWindow(wnd_, SW_MINIMIZE);
    Line(1171, 42, 1185, 42, c, 2);
    if (mark(IdClose, 1200) && MayClose()) quit_ = true;
    Line(1211, 29, 1225, 43, c, 2);
    Line(1225, 29, 1211, 43, c, 2);
    blocked_ = was;
}
void App::Sparks(float x, float y, int count, uint32_t color, float speed) {
    if (calm_) return;
    for (int i = 0; i < count && sparks_.size() < 160; ++i) {
        const float a = Rand(0, 2 * kPi), v = Rand(.25f, 1) * speed, life = Rand(.25f, .6f);
        sparks_.push_back({ x, y, std::cos(a) * v, std::sin(a) * v - 60, life, life, Rand(0, 1) < .35f ? 0xFFFFFF : color });
    }
}
void App::Play(Sound s) {
    if (mute_ || shot_) return;
    PlaySoundW(reinterpret_cast<LPCWSTR>(Wave(s).data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}
float App::Ease(int id, float to, float rate) {
    const auto [it, fresh] = ease_.try_emplace(id, to);
    if (!fresh) it->second = calm_ ? to : it->second + (to - it->second) * (1 - std::exp(-rate * dt_));
    return it->second;
}
float App::Rand(float a, float b) { seed_ = seed_ * 1664525 + 1013904223; return a + (b - a) * float(seed_ >> 8) / 16777216.f; }

// The next thing in a direction: nearest along it, things in line first.
void App::Step(int dx, int dy) {
    const Item* from = nullptr;
    for (const Item& i : last_) if (i.id == focus_) from = &i;
    if (!from) {
        for (const Item& i : last_) if (i.id > 0) { focus_ = i.id; break; }
        Play(Sound::Move);
        return;
    }
    const Item* best = nullptr;
    float least = 1e9f;
    for (const Item& i : last_) {
        if (i.id == focus_) continue;
        const float gx = (std::max)({ 0.f, i.b.x - (from->b.x + from->b.w), from->b.x - (i.b.x + i.b.w) }), gy = (std::max)({ 0.f, i.b.y - (from->b.y + from->b.h), from->b.y - (i.b.y + i.b.h) });
        const float cx = i.b.Mx() - from->b.Mx(), cy = i.b.My() - from->b.My();
        if (dx ? cx * float(dx) <= 1 || gx <= 0 : cy * float(dy) <= 1 || gy <= 0) continue;
        const float d = dx ? gx + 3 * gy + std::fabs(cy) * .2f : gy + 3 * gx + std::fabs(cx) * .2f;
        if (d < least) { least = d; best = &i; }
    }
    if (best) { focus_ = best->id; Play(Sound::Move); }
}

void App::Move(Swing& s) {                                          // a damped pendulum, in small steps so that a slow frame cannot blow it up
    for (int i = 0; i < 4; ++i) {
        s.speed += (-s.angle * 14 - s.speed * .9f) * dt_ / 4;
        s.angle = Clamp(s.angle + s.speed * dt_ / 4, -15, 15);
    }
}
void App::Bag(Swing& s, Box b, int bag, int id) {
    Move(s);
    const float sway = s.angle + (calm_ ? 0 : std::sin(time_ * .9f) * .5f), rad = sway * kPi / 180, x = b.Mx(), foot = b.y + b.h;
    Glow(x - 120, b.y + b.h * .58f, 230, 330, Rgb(kRed, .20f));
    Glow(x + 120, b.y + b.h * .58f, 230, 330, Rgb(kBlue, .20f));
    Glow(x - std::sin(rad) * b.h * .9f, foot + 10, b.w * .8f, 20, Rgb(0x000000, .85f));
    // the middle of the leather, where a hit lands
    const float mx = x - std::sin(rad) * b.h * .62f, my = b.y + std::cos(rad) * b.h * .62f;
    const Box body = { mx - b.w / 2, my - b.h * .36f, b.w, b.h * .72f };
    const bool hit = Press(id, body, true), over = !blocked_ && body.Has(mx_, my_);
    if (over && s.last >= 0 && mx_ >= 0) s.speed += Clamp((s.last - mx_) * .10f, -5, 5);
    s.last = over ? mx_ : -1;
    s.quiet += dt_;
    if (s.quiet > 1.6f) s.hits = 0;
    if (hit) {
        const bool heavy = ++s.hits % 5 == 0, by = mx_ >= 0 && !keys_ && !pad_;
        const float hx = by ? mx_ : mx, hy = by ? my_ : my, way = by ? hx < mx ? -1.f : 1.f : s.hits & 1 ? 1.f : -1.f;
        s.speed += way * (heavy ? 52.f : 30.f);
        s.quiet = 0;
        Sparks(hx, hy, heavy ? 34 : 14, heavy ? kWarn : hx < mx ? kRed : kBlue, heavy ? 760.f : 460.f);
        Play(heavy ? Sound::Heavy : Sound::Light);
    }
    const float jolt = !calm_ && s.quiet < .12f ? (1 - s.quiet / .12f) * .02f : 0;
    Picture(bag, { b.x - b.w * jolt / 2, b.y, b.w * (1 + jolt), b.h }, 1, sway, x, b.y);
    if (!blocked_ && focus_ == id && (keys_ || pad_)) Ring(mx, my, b.w * .62f, Rgb(0xFFFFFF, .8f), 2);
    if (s.hits > 1) {
        const float pop = calm_ ? 1 : 1 + .25f * (std::max)(0.f, 1 - s.quiet / .14f), a = Clamp((1.6f - s.quiet) * 2.5f, 0, 1);
        Text(Face::Huge, { mx + b.w * .5f, my - 170, 190, 140 }, std::to_wstring(s.hits), Rgb(kWarn, a), Center | Middle | OneLine, 10, pop * (s.hits > 99 ? .5f : .8f));
        Text(Face::Panel, { mx + b.w * .5f, my - 52, 180, 30 }, L"HITS", Rgb(kWarn, a), Center | OneLine, 10);
    }
}
// Impact Training (see the header). `id` .. `id + 4` are its buttons.
void App::Train(Training& t, Box b, int dummy, int id) {
    Panel(b, kRed);
    Text(Face::Panel, { b.x + 22, b.y + 14, b.w - 44, 30 }, L"IMPACT TRAINING", Rgb(kText), OneLine);
    const float floor = b.y + b.h - 92, shape = Shape(dummy), h = b.h - 150, w = shape > 0 ? h * shape : 120, cx = b.Mx();
    Move(t.bag);
    Glow(cx, floor - 8, 150, 26, Rgb(kRed, .22f));
    if (shape > 0) Picture(dummy, { cx - w / 2, floor - h, w, h }, t.on ? 1.f : .62f, calm_ ? 0 : t.bag.angle, cx, floor - h);
    if (!t.on) {
        Text(Face::Small, { b.x + 22, b.y + 46, b.w - 44, 24 }, L"Something to do while you wait.", Rgb(kDim), OneLine);
        if (Button(id, { b.x + 24, b.y + b.h - 68, b.w - 48, 46 }, t.best ? L"TRAIN AGAIN" : L"START TRAINING", Look::Plain)) { t = { true }; t.next = 1.6f; }
        if (t.best) Text(Face::Small, { b.x + 22, b.y + 66, b.w - 44, 24 }, L"Best combo " + std::to_wstring(t.best) + L"   Score " + std::to_wstring(t.score), Rgb(kText), OneLine);
        return;
    }
    t.next -= dt_;
    t.said = (std::max)(0.f, t.said - dt_);
    t.pop = (std::max)(0.f, t.pop - dt_ * 6);
    const float a = calm_ ? 0 : t.bag.angle * kPi / 180, reach = h * (t.kind == 1 ? .47f : .72f), mx = cx - std::sin(a) * reach, my = floor - h + std::cos(a) * reach;
    int hit = strike_;
    if (Press(id + 1, { mx - 44, my - 44, 88, 88 }, !t.used)) hit = t.kind;
    if (Button(id + 2, { b.x + 24, b.y + b.h - 68, 116, 46 }, pad_ ? Key(L"X") + std::wstring(L"  LIGHT") : std::wstring(L"J  LIGHT"), Look::Blue)) hit = 1;
    if (Button(id + 3, { b.x + 148, b.y + b.h - 68, 116, 46 }, pad_ ? Key(L"Y") + std::wstring(L"  HEAVY") : std::wstring(L"K  HEAVY"), Look::Red)) hit = 2;
    if (Button(id + 4, { b.x + b.w - 128, b.y + b.h - 68, 104, 46 }, L"STOP", Look::Quiet)) { t.Stop(); return; }
    const auto say = [&](const wchar_t* word, uint32_t c) { t.word = word; t.wordColor = c; t.said = .7f; };
    const auto miss = [&] { t.combo = 0; t.used = true; say(L"MISS", kDim); };
    if (hit && !t.used && t.next < .6f) {
        const float off = std::fabs(t.next);
        if (hit == t.kind && off <= .15f) {
            const bool perfect = off <= .06f;
            t.used = true;
            t.best = (std::max)(t.best, ++t.combo);
            t.score += (perfect ? 150 : 100) + (std::min)(100, t.combo * 10);
            t.pop = 1;
            t.bag.speed += (t.combo & 1 ? 1.f : -1.f) * (t.kind == 2 ? 46.f : 28.f);
            say(perfect ? L"PERFECT" : L"GOOD", perfect ? kWarn : kGood);
            Sparks(mx, my, t.kind == 2 ? 18 : 10, t.kind == 2 ? kRed : kBlue);
            Play(t.kind == 2 ? Sound::Heavy : Sound::Light);
        } else miss();
    }
    if (t.next < -.15f && !t.used) miss();
    if (t.next < -.35f) { t.next += 1.4f; t.used = false; t.kind = Rand(0, 1) < .6f ? 1 : 2; }
    if (!t.used) {
        const uint32_t c = t.kind == 1 ? kBlue : kRed;
        const float near_ = Clamp(1 - t.next / .75f, 0, 1);
        if (t.kind == 1) { Disc(mx, my, 24, Rgb(c, .25f + .3f * near_)); Ring(mx, my, 24, Rgb(c), 3); }
        else { const Color f = Rgb(c, .25f + .3f * near_), l = Rgb(c); Poly({ { mx, my - 29 }, { mx + 29, my }, { mx, my + 29 }, { mx - 29, my } }, &f, &l, 3); }
        Text(Face::Label, { mx - 30, my - 20, 60, 38 }, t.kind == 1 ? (pad_ ? L"X" : L"J") : (pad_ ? L"Y" : L"K"), Rgb(0xFFFFFF), Center | Middle | OneLine);
        if (t.next < .75f) Ring(mx, my, 26 + 70 * (std::max)(0.f, t.next / .75f), Rgb(0xFFFFFF, .35f + .6f * near_), 3);
    }
    Text(Face::Small, { b.x + 22, b.y + 46, b.w - 44, 24 }, L"Strike when the ring touches the mark.", Rgb(kDim), OneLine);
    Text(Face::Small, { b.x + b.w - 160, b.y + 18, 138, 24 }, std::to_wstring(t.score), Rgb(kText), Right | OneLine);
    if (t.combo > 1) {
        Text(Face::Play, { b.x + 18, b.y + 92, 110, 60 }, std::to_wstring(t.combo), Rgb(kWarn), Center | OneLine, 10, calm_ ? 1 : 1 + .18f * t.pop);
        Text(Face::Small, { b.x + 18, b.y + 150, 110, 24 }, L"HITS", Rgb(kWarn), Center | OneLine, 10);
    }
    if (t.said > 0) Text(Face::Panel, { b.x + b.w - 136, b.y + 104 - (.7f - t.said) * 18, 124, 32 }, t.word, Rgb(t.wordColor, Clamp(t.said * 3, 0, 1)), Center | OneLine, 10);
}

// ---------------------------------------------------------------- the frame

void App::Tick(float dt) {
    dt_ = dt;
    time_ += dt;
    for (Spark& s : sparks_) { s.life -= dt; s.vy += 700 * dt; s.x += s.vx * dt; s.y += s.vy * dt; }
    std::erase_if(sparks_, [](const Spark& s) { return s.life <= 0; });
    for (Bolt& b : bolts_) b.age += dt;
    std::erase_if(bolts_, [](const Bolt& b) { return b.age >= .42f; });
    if (!calm_ && time_ > nextBolt_) { NewBolt(); nextBolt_ = time_ + Rand(2.5f, 7); }
}
void App::Draw() {
    if (!rt_) {
        RECT r;
        GetClientRect(wnd_, &r);
        const D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96, 96);
        if (FAILED(d2d_->CreateHwndRenderTarget(p, D2D1::HwndRenderTargetProperties(wnd_, D2D1::SizeU(UINT32(r.right), UINT32(r.bottom))), &screen_))) return;
        rt_ = screen_;
    }
    if (!brush_ && FAILED(rt_->CreateSolidColorBrush(Rgb(0xFFFFFF), &brush_))) return;
    rt_->BeginDraw();
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    sx_ = sy_ = 0;
    alpha_ = 1;
    Base();
    items_.clear();
    blocked_ = false;
    Frame();
    Shift(0, 0, 1);
    for (const Spark& s : sparks_) Line(s.x, s.y, s.x - s.vx * .03f, s.y - s.vy * .03f, Rgb(s.color, s.life / s.full), 2);
    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DropTarget();
    last_ = items_;
    fire_ = tag_ = strike_ = 0;
    scroll_ = 0;
    back_ = false;
    int over = 0;
    for (const Item& i : last_) if (i.b.Has(mx_, my_)) over = i.id;
    if (over != hot_) { hot_ = over; if (over > 0 && !keys_ && !pad_) Play(Sound::Move); }
    if (std::none_of(last_.begin(), last_.end(), [&](const Item& i) { return i.id == focus_; })) focus_ = 0;
}
// The buttons TTT2_PAD_SCRIPT presses now, each for a tenth of a second.
int App::Script() {
    static const std::vector<std::pair<float, int>> all = [] {
        std::vector<std::pair<float, int>> v;
        static const std::pair<std::wstring, int> names[] = { { L"A", XINPUT_GAMEPAD_A }, { L"B", XINPUT_GAMEPAD_B }, { L"X", XINPUT_GAMEPAD_X }, { L"Y", XINPUT_GAMEPAD_Y }, { L"LB", XINPUT_GAMEPAD_LEFT_SHOULDER },
            { L"RB", XINPUT_GAMEPAD_RIGHT_SHOULDER }, { L"UP", XINPUT_GAMEPAD_DPAD_UP }, { L"DOWN", XINPUT_GAMEPAD_DPAD_DOWN }, { L"LEFT", XINPUT_GAMEPAD_DPAD_LEFT }, { L"RIGHT", XINPUT_GAMEPAD_DPAD_RIGHT } };
        const wchar_t* e = _wgetenv(L"TTT2_PAD_SCRIPT");
        wchar_t name[16];
        float at;
        for (int n = 0; e && swscanf_s(e, L" %f:%15ls%n", &at, name, unsigned(std::size(name)), &n) == 2; e += n)
            for (const auto& [k, b] : names) if (k == name) v.push_back({ at, b });
        return v;
    }();
    int b = 0;
    for (const auto& [at, button] : all) if (time_ >= at && time_ < at + .1f) b |= button;
    return b;
}
const wchar_t* App::Key(const wchar_t* x) const {
    static const wchar_t* const names[][3] = { { L"A", L"Cross", L"B" }, { L"B", L"Circle", L"A" }, { L"X", L"Square", L"Y" }, { L"Y", L"Triangle", L"X" }, { L"LB", L"L1", L"L" }, { L"RB", L"R1", L"R" }, { L"RS", L"R", L"R" } };
    if (maker_ != Maker::Xbox) for (const auto& n : names) if (!wcscmp(n[0], x)) return n[maker_ == Maker::Sony ? 1 : 2];
    return x;
}
float App::Glyph(const wchar_t* k, float x, float y, float size) {
    const float r = size / 2, cx = x + r, cy = y + r;
    const Color ink = Rgb(0xF4F6FA), dark = Rgb(0x0C0E14, .96f);
    if (!pad_) {                                                   // a key cap
        static const wchar_t* const keys[][2] = { { L"A", L"Enter" }, { L"B", L"Esc" }, { L"X", L"J" }, { L"Y", L"K" }, { L"LB", L"Q" }, { L"RB", L"E" }, { L"RS", L"\x2191\x2193" } };
        const wchar_t* t = k;
        for (const auto& n : keys) if (!wcscmp(n[0], k)) t = n[1];
        const float w = (std::max)(size, Wide(Face::Small, t) + 18);
        const Color line = Rgb(0x7C8698);
        Cut({ x, y + 2, w, size }, 4, &line, nullptr);
        const Color cap = Rgb(0x1B202B);
        Cut({ x, y, w, size - 1 }, 4, &cap, &line);
        Text(Face::Small, { x, y - 1, w, size }, t, ink, Center | Middle | OneLine);
        return w;
    }
    const std::wstring key = k;
    if (key == L"LB" || key == L"RB") {
        const float w = size * 1.5f;
        const Color line = Rgb(0xC9D0DC);
        Cut({ x, y + size * .12f, w, size * .76f }, size * .22f, &dark, &line, 1.5f);
        Text(Face::Small, { x, y - 1, w, size }, Key(k), ink, Center | Middle | OneLine);
        return w;
    }
    if (key == L"RS") {                                            // the right stick, up and down
        Disc(cx, cy, r, dark);
        Ring(cx, cy, r - 1, Rgb(0xC9D0DC), 1.5f);
        Text(Face::Small, { x, y - 1, size, size }, L"R", ink, Center | Middle | OneLine);
        const float a = size * .16f;
        Poly({ { cx - a, y - 3 }, { cx + a, y - 3 }, { cx, y - 3 - a } }, &ink);
        Poly({ { cx - a, y + size + 3 }, { cx + a, y + size + 3 }, { cx, y + size + 3 + a } }, &ink);
        return size;
    }
    const int at = key == L"A" ? 0 : key == L"B" ? 1 : key == L"X" ? 2 : 3;
    Disc(cx, cy, r, dark);
    if (maker_ == Maker::Sony) {
        static const uint32_t tint[4] = { 0x8FB4FF, 0xFF7C86, 0xF0A0DC, 0x5FE0B8 };
        const Color c = Rgb(tint[at]);
        const float q = r * .42f;
        Ring(cx, cy, r - 1, Rgb(0x8A93A3), 1.2f);
        if (at == 0) { Line(cx - q, cy - q, cx + q, cy + q, c, 2.4f); Line(cx + q, cy - q, cx - q, cy + q, c, 2.4f); }
        else if (at == 1) Ring(cx, cy, r * .5f, c, 2.4f);
        else if (at == 2) Poly({ { cx - q, cy - q }, { cx + q, cy - q }, { cx + q, cy + q }, { cx - q, cy + q } }, nullptr, &c, 2.4f);
        else Poly({ { cx, cy - r * .56f }, { cx + r * .54f, cy + r * .36f }, { cx - r * .54f, cy + r * .36f } }, nullptr, &c, 2.4f);
    } else {
        static const uint32_t tint[4] = { 0x6CCB3F, 0xF25050, 0x4C9BFF, 0xF6C433 };
        const Color c = maker_ == Maker::Nintendo ? ink : Rgb(tint[at]);
        Ring(cx, cy, r - 1, c, 1.8f);
        Text(Face::Label, { x, y - 1, size, size }, Key(k), c, Center | Middle | OneLine, 0, size / 30);
    }
    return size;
}
void App::Hints(float x, float y, const std::vector<std::pair<const wchar_t*, const wchar_t*>>& all) {
    for (const auto& [key, text] : all) {
        x += Glyph(key, x, y, 28) + (text[0] ? 9.f : 6.f);
        if (!text[0]) continue;
        Text(Face::Small, { x, y, 300, 28 }, text, Rgb(0xC6CCD6), Middle | OneLine);
        x += Wide(Face::Small, text) + 26;
    }
}
void App::Raise() {
    if (IsIconic(wnd_)) ShowWindow(wnd_, SW_RESTORE);
    SetForegroundWindow(wnd_);
}
// An icon beside the clock for as long as the program runs: Windows shows its message as a notification.
void App::Toast(const std::wstring& title, const std::wstring& text) {
    if (!wnd_) return;
    NOTIFYICONDATAW n{ sizeof n };
    n.hWnd = wnd_;
    n.uID = 1;
    n.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    n.uCallbackMessage = WM_APP + 1;
    n.hIcon = reinterpret_cast<HICON>(GetClassLongPtrW(wnd_, GCLP_HICON));
    GetWindowTextW(wnd_, n.szTip, int(std::size(n.szTip)));
    if (!tray_) tray_ = Shell_NotifyIconW(NIM_ADD, &n);
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
    n.hBalloonIcon = n.hIcon;
    wcsncpy_s(n.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(n.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
void App::ReadPad() {
    using Get = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    static const Get get = [] {
        HMODULE m = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? reinterpret_cast<Get>(GetProcAddress(m, "XInputGetState")) : nullptr;
    }();
    static float ask = 0;
    static bool there[4] = { true, true, true, true };
    if ((ask -= dt_) <= 0) { ask = 2; for (bool& t : there) t = true; }                       // asking for a missing pad is slow
    int now = 0;
    float look = others_.Look();
    for (DWORD i = 0; get && i < 4; ++i) {
        XINPUT_STATE s{};
        if (!there[i] || !(there[i] = get(i, &s) == ERROR_SUCCESS)) continue;
        const XINPUT_GAMEPAD& g = s.Gamepad;
        now |= g.wButtons;
        now |= (g.sThumbLX > 18000 ? XINPUT_GAMEPAD_DPAD_RIGHT : g.sThumbLX < -18000 ? XINPUT_GAMEPAD_DPAD_LEFT : 0) |
               (g.sThumbLY < -18000 ? XINPUT_GAMEPAD_DPAD_DOWN : g.sThumbLY > 18000 ? XINPUT_GAMEPAD_DPAD_UP : 0);
        if (g.sThumbRY > 8000 || g.sThumbRY < -8000) look = -float(g.sThumbRY) / 32768;
    }
    const int other = others_.Buttons(), pressed = Script();
    static const wchar_t* const as = _wgetenv(L"TTT2_PAD_KIND");      // tests: sony, nintendo
    if (now) maker_ = Maker::Xbox;
    else if (other) maker_ = others_.Kind();
    if (as) maker_ = !wcscmp(as, L"sony") ? Maker::Sony : !wcscmp(as, L"nintendo") ? Maker::Nintendo : Maker::Xbox;
    now |= other | pressed;
    const int fresh = now & ~padWas_;
    padWas_ = now;
    if (GetForegroundWindow() != wnd_ && !pressed) { padWait_ = 0; return; }
    const int dx = now & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : now & XINPUT_GAMEPAD_DPAD_LEFT ? 2 : 0, dy = now & XINPUT_GAMEPAD_DPAD_DOWN ? 1 : now & XINPUT_GAMEPAD_DPAD_UP ? 2 : 0;
    if (fresh || dx || dy || look != 0) { pad_ = true; keys_ = false; }
    scroll_ += look * 900 * dt_;
    if (fresh & XINPUT_GAMEPAD_A && !focus_) Step(0, 1);
    else if (fresh & XINPUT_GAMEPAD_A) { fire_ = focus_; if (focus_ != IdBag) Play(Sound::Press); }
    if (fresh & XINPUT_GAMEPAD_B) back_ = true;
    if (fresh & XINPUT_GAMEPAD_LEFT_SHOULDER) tag_ = -1;
    if (fresh & XINPUT_GAMEPAD_RIGHT_SHOULDER) tag_ = 1;
    if (fresh & XINPUT_GAMEPAD_X) strike_ = 1;
    if (fresh & XINPUT_GAMEPAD_Y) strike_ = 2;
    if (reads_ && dy) { scroll_ += (dy == 1 ? 620 : -620) * dt_; return; }
    if (!dx && !dy) { padWait_ = 0; padHeld_ = false; }
    else if ((padWait_ -= dt_) <= 0) { padWait_ = padHeld_ ? .13f : .34f; padHeld_ = true; Step(dx == 1 ? 1 : dx == 2 ? -1 : 0, dx ? 0 : dy == 1 ? 1 : -1); }
}

LRESULT CALLBACK App::Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    App* a = reinterpret_cast<App*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (a && !a->wnd_) a->wnd_ = h;
    return a ? a->Handle(m, w, l) : DefWindowProcW(h, m, w, l);
}
LRESULT App::Handle(UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: ValidateRect(wnd_, nullptr); return 0;
    case WM_NCHITTEST: {                                           // no title bar: the empty top of the picture moves the window
        POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(wnd_, &p);
        const float x = float(p.x) / scale_, y = float(p.y) / scale_;
        for (const Item& i : last_) if (i.b.Has(x, y)) return HTCLIENT;
        return y < 84 ? HTCAPTION : HTCLIENT;
    }
    case WM_MOUSEMOVE: {
        const float x = float(GET_X_LPARAM(l)) / scale_, y = float(GET_Y_LPARAM(l)) / scale_;
        if (x != mx_ || y != my_) { mx_ = x; my_ = y; keys_ = pad_ = false; }
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, wnd_, 0 };
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: mx_ = my_ = -1; return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) != HTCLIENT) break;
        SetCursor(LoadCursorW(nullptr, hot_ ? IDC_HAND : IDC_ARROW));
        return TRUE;
    case WM_LBUTTONDOWN: {
        mx_ = float(GET_X_LPARAM(l)) / scale_; my_ = float(GET_Y_LPARAM(l)) / scale_;
        down_ = 0;
        for (const Item& i : last_) if (i.b.Has(mx_, my_)) down_ = i.id;
        SetCapture(wnd_);
        return 0;
    }
    case WM_LBUTTONUP:
        mx_ = float(GET_X_LPARAM(l)) / scale_; my_ = float(GET_Y_LPARAM(l)) / scale_;
        ReleaseCapture();
        for (const Item& i : last_) if (down_ && i.id == down_ && i.b.Has(mx_, my_)) { fire_ = focus_ = down_; if (down_ != IdBag) Play(Sound::Press); }
        down_ = 0;
        return 0;
    case WM_KEYDOWN: {
        const bool again = l & 1 << 30;
        if (w == VK_RETURN || w == VK_SPACE) { if (again) return 0; keys_ = true; if (focus_) { fire_ = focus_; if (focus_ != IdBag) Play(Sound::Press); } else Step(0, 1); return 0; }
        if (w == VK_ESCAPE && !again) { back_ = true; return 0; }
        if (w == 'Q' && !again) tag_ = -1;
        if (w == 'E' && !again) tag_ = 1;
        if (w == 'J' && !again) strike_ = 1;
        if (w == 'K' && !again) strike_ = 2;
        if (w == VK_TAB && !last_.empty()) {
            keys_ = true;
            size_t at = 0;
            const bool prev = GetKeyState(VK_SHIFT) < 0;
            while (at < last_.size() && last_[at].id != focus_) ++at;
            at = at == last_.size() ? 0 : (at + (prev ? last_.size() - 1 : 1)) % last_.size();
            focus_ = last_[at].id;
            Play(Sound::Move);
        }
        if (w == VK_NEXT || w == VK_PRIOR) scroll_ += w == VK_NEXT ? 380 : -380;
        if (reads_ && (w == VK_DOWN || w == VK_UP)) { keys_ = true; pad_ = false; scroll_ += w == VK_DOWN ? 60 : -60; return 0; }
        const int dx = w == VK_RIGHT ? 1 : w == VK_LEFT ? -1 : 0, dy = w == VK_DOWN ? 1 : w == VK_UP ? -1 : 0;
        if (dx || dy) { keys_ = true; pad_ = false; Step(dx, dy); }
        return 0;
    }
    case WM_MOUSEWHEEL: scroll_ -= float(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA * 90; return 0;
    case WM_APP + 1:                                               // the notification, or its icon
        if (l == NIN_BALLOONUSERCLICK || l == WM_LBUTTONUP) { Raise(); if (l == NIN_BALLOONUSERCLICK) ToastClicked(); }
        return 0;
    case WM_DROPFILES: {
        HDROP d = reinterpret_cast<HDROP>(w);
        std::vector<std::wstring> files;
        for (UINT i = 0, n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0); i < n; ++i) {
            std::wstring p(DragQueryFileW(d, i, nullptr, 0), 0);
            DragQueryFileW(d, i, p.data(), UINT(p.size() + 1));
            files.push_back(std::move(p));
        }
        DragFinish(d);
        Dropped(files);
        return 0;
    }
    case WM_DPICHANGED: case WM_DISPLAYCHANGE: Place(false); return 0;
    case WM_SIZE: if (screen_ && w != SIZE_MINIMIZED) screen_->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l))); return 0;
    case WM_CLOSE: if (MayClose()) quit_ = true; return 0;
    }
    return DefWindowProcW(wnd_, m, w, l);
}

// As large as the screen's scaling asks for, and never larger than the screen.
void App::Place(bool first) {
    MONITORINFO mi{ sizeof mi };
    POINT at = {};
    bool set = false;
    if (const wchar_t* e = _wgetenv(L"TTT2_WINDOW_AT")) { int x = 0, y = 0; if (swscanf_s(e, L"%d,%d", &x, &y) == 2) { at = { x, y }; set = true; } }
    GetMonitorInfoW(first && set ? MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST) : first ? MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY) : MonitorFromWindow(wnd_, MONITOR_DEFAULTTONEAREST), &mi);
    if (first) SetWindowPos(wnd_, nullptr, mi.rcWork.left, mi.rcWork.top, 100, 100, SWP_NOZORDER | SWP_NOACTIVATE);        // now its DPI is that screen's
    const float ww = float(mi.rcWork.right - mi.rcWork.left), wh = float(mi.rcWork.bottom - mi.rcWork.top);
    scale_ = (std::min)({ float(GetDpiForWindow(wnd_)) / 96, ww * .96f / kW, wh * .96f / kH });
    const int w = int(kW * scale_), h = int(kH * scale_);
    SetWindowPos(wnd_, nullptr, mi.rcWork.left + (int(ww) - w) / 2, mi.rcWork.top + (int(wh) - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}
bool App::Run(HINSTANCE inst, const wchar_t* title, int icon) {
    if (!Setup()) return false;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSEXW c{ sizeof c };
    c.lpfnWndProc = Proc;
    c.hInstance = inst;
    c.hIcon = c.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(icon));
    c.lpszClassName = L"TTT2Stage";
    RegisterClassExW(&c);
    if (!CreateWindowExW(WS_EX_APPWINDOW, c.lpszClassName, title, WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU, 0, 0, 100, 100, nullptr, nullptr, inst, this)) return false;
    Place(true);
    const DWORD round = 2;                                         // Windows 11's round corners and shadow
    DwmSetWindowAttribute(wnd_, 33, &round, sizeof round);
    // Explorer may drop files on the installer although that runs as administrator.
    for (UINT m : { UINT(WM_DROPFILES), UINT(WM_COPYDATA), 0x0049u }) ChangeWindowMessageFilterEx(wnd_, m, MSGFLT_ALLOW, nullptr);
    DragAcceptFiles(wnd_, TRUE);
    Started();
    Draw();
    ShowWindow(wnd_, SW_SHOWNORMAL);
    SetForegroundWindow(wnd_);
    Loop();
    ShowWindow(wnd_, SW_HIDE);
    if (tray_) { NOTIFYICONDATAW n{ sizeof n }; n.hWnd = wnd_; n.uID = 1; Shell_NotifyIconW(NIM_DELETE, &n); }
    DropTarget();
    DestroyWindow(wnd_);
    wnd_ = nullptr;
    return true;
}
void App::Loop() {
    LARGE_INTEGER f, was, now;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&was);
    while (!quit_) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) quit_ = true;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        const bool back = GetForegroundWindow() != wnd_;
        if (IsIconic(wnd_)) Sleep(50);
        else if (back) Sleep(30);                                  // seen, not used: a third of the frames
        QueryPerformanceCounter(&now);
        const float dt = (std::min)(float(now.QuadPart - was.QuadPart) / float(f.QuadPart), .1f);
        if (dt < .004f) { Sleep(4); continue; }                     // a driver with V-sync off
        was = now;
        Tick(dt);
        ReadPad();
        Always();
        if (!IsIconic(wnd_)) Draw(); else fire_ = 0;
    }
}
bool App::Shot(const wchar_t* png, float seconds) {
    shot_ = true;
    if (!Setup()) return false;
    IWICBitmap* b = nullptr;
    if (FAILED(wic_->CreateBitmap(UINT(kW), UINT(kH), GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &b)) ||
        FAILED(d2d_->CreateWicBitmapRenderTarget(b, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96, 96), &rt_))) { Drop(b); return false; }
    Started();
    for (int i = 0, n = (std::max)(2, int(seconds * 60)); i < n && !quit_; ++i) { Tick(1 / 60.f); if (_wgetenv(L"TTT2_PAD_SCRIPT")) ReadPad(); Always(); Draw(); if (_wgetenv(L"TTT2_SHOT_REAL")) Sleep(16); }
    IWICStream* s = nullptr;
    IWICBitmapEncoder* e = nullptr;
    IWICBitmapFrameEncode* f = nullptr;
    WICPixelFormatGUID kind = GUID_WICPixelFormat24bppBGR;
    const bool ok = SUCCEEDED(wic_->CreateStream(&s)) && SUCCEEDED(s->InitializeFromFilename(png, GENERIC_WRITE)) &&
                    SUCCEEDED(wic_->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) && SUCCEEDED(e->Initialize(s, WICBitmapEncoderNoCache)) &&
                    SUCCEEDED(e->CreateNewFrame(&f, nullptr)) && SUCCEEDED(f->Initialize(nullptr)) && SUCCEEDED(f->SetSize(UINT(kW), UINT(kH))) &&
                    SUCCEEDED(f->SetPixelFormat(&kind)) && SUCCEEDED(f->WriteSource(b, nullptr)) && SUCCEEDED(f->Commit()) && SUCCEEDED(e->Commit());
    Drop(f); Drop(e); Drop(s);
    DropTarget();
    Drop(b);
    return ok;
}
} // namespace stage
