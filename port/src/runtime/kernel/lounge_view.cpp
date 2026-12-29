#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "lounge_view.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include "../../ui/wine.h"

namespace lounge_view {
namespace {
std::mutex mutex;
View current;
Native native;
uint64_t generation = 1;
std::atomic<bool> available{false};
constexpr COLORREF Background = RGB(12, 18, 27), Panel = RGB(23, 32, 44), Border = RGB(55, 72, 88);
constexpr COLORREF Text = RGB(237, 242, 246), Muted = RGB(163, 180, 196), Accent = RGB(70, 220, 230);
COLORREF Color(CabinetStatus s) {
    switch (s) {
    case CabinetStatus::Playing: return RGB(255, 115, 125);
    case CabinetStatus::Ready: return RGB(95, 225, 145);
    case CabinetStatus::Waiting: return RGB(115, 180, 255);
    default: return Muted;
    }
}
const char* Label(CabinetStatus s) {
    switch (s) {
    case CabinetStatus::Playing: return "PLAYING";
    case CabinetStatus::Ready: return "READY";
    case CabinetStatus::Waiting: return "WAITING";
    default: return "EMPTY";
    }
}
std::string Name(int i) { char b[32]; std::snprintf(b, sizeof(b), "CABINET %02d", i + 1); return b; }

class Canvas {
public:
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ oldBitmap = nullptr, oldFont = nullptr;
    HFONT fonts[4]{};              // 0 text, 1 heading, 2 title, 3 the letters on button glyphs
    void* bits = nullptr;
    COLORREF key = Background;      // the background: a key colour while the native overlay is painted
    Canvas() {
        dc = CreateCompatibleDC(nullptr);
        if (!dc) return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = Width; info.bmiHeader.biHeight = -Height;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap) oldBitmap = SelectObject(dc, bitmap);
        const int sizes[] = {18, 24, 36, 14};
        for (int i = 0; i < 4; ++i)
            fonts[i] = CreateFontW(-sizes[i], 0, 0, 0, i ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, ui::TextFont());
        oldFont = SelectObject(dc, fonts[0]);
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, GetStockObject(DC_BRUSH)); SelectObject(dc, GetStockObject(DC_PEN));
    }
    ~Canvas() {
        if (dc) { SelectObject(dc, oldBitmap); SelectObject(dc, oldFont); DeleteDC(dc); }
        if (bitmap) DeleteObject(bitmap);
        for (auto f : fonts) if (f) DeleteObject(f);
    }
    bool Good() const { return dc && bits && fonts[0] && fonts[1] && fonts[2] && fonts[3]; }
    int style = 0;                  // View::prompts of the view being drawn
    void Round(int x, int y, int w, int h, int r, COLORREF fill, COLORREF edge) {
        SetDCBrushColor(dc, fill); SetDCPenColor(dc, edge); RoundRect(dc, x, y, x+w, y+h, r, r);
    }
    void Line(int x0, int y0, int x1, int y1, COLORREF color, int width = 2) {
        HPEN pen = CreatePen(PS_SOLID, width, color);
        HGDIOBJ old = SelectObject(dc, pen);
        MoveToEx(dc, x0, y0, nullptr); LineTo(dc, x1, y1);
        SelectObject(dc, old); DeleteObject(pen);
    }
    void Centered(int x, int y, int w, int h, const std::string& text, COLORREF color, int size) {
        SelectObject(dc, fonts[size]); SetTextColor(dc, color);
        RECT r{x, y, x+w, y+h};
        DrawTextA(dc, text.c_str(), int(text.size()), &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    }
    int TextWidth(const std::string& text, int size) {
        SelectObject(dc, fonts[size]);
        SIZE extent{};
        GetTextExtentPoint32A(dc, text.c_str(), int(text.size()), &extent);
        return int(extent.cx);
    }
    // ---- button glyphs: drawn for the controller in use (View::prompts), or a key cap for the keyboard.
    // The buttons are named as on an Xbox pad; a PlayStation pad shows its own shapes and names for the same button.
    enum Button { PadA, PadB, PadX, PadY, PadLB, PadRB, PadBack, PadStart, PadDpad, PadRightStick, PadLeftStick, PadLT, PadRT, NoButton };
    struct Hint { Button button; const char* key; const char* label; };   // key: the keyboard's key for it ("" = none)
    static constexpr COLORREF GlyphBack = RGB(34, 44, 58), GlyphEdge = RGB(96, 116, 136);
    // Draws the glyph with its left edge at x, centred on y; returns its width.
    int Glyph(int x, int y, Button button, const char* key) {
        const bool keyboard = style == 3, ps = style == 1 || style == 2;
        if (keyboard || button == NoButton) {
            const std::string name = key ? key : "";
            if (name.empty()) return 0;
            const int w = (std::max)(26, TextWidth(name, 3) + 14);
            Round(x, y-12, w, 24, 7, GlyphBack, GlyphEdge);
            Centered(x, y-12, w, 23, name, Text, 3);
            return w;
        }
        if (button <= PadY) {
            const int cx = x + 12;
            Circle(cx, y, 12, GlyphEdge); Circle(cx, y, 11, GlyphBack);
            if (!ps) {
                static constexpr COLORREF colors[] = {RGB(120, 220, 96), RGB(244, 92, 92), RGB(96, 168, 255), RGB(250, 210, 72)};
                static const char* const letters[] = {"A", "B", "X", "Y"};
                Centered(cx-12, y-12, 24, 23, letters[button], colors[button], 3);
            } else if (button == PadA) {               // cross
                Line(cx-5, y-5, cx+6, y+6, RGB(130, 170, 255)); Line(cx+5, y-5, cx-6, y+6, RGB(130, 170, 255));
            } else if (button == PadB) {               // circle
                Circle(cx, y, 7, RGB(255, 110, 110)); Circle(cx, y, 5, GlyphBack);
            } else if (button == PadX) {               // square
                Box(cx-6, y-6, 12, 12, GlyphBack, RGB(232, 140, 222)); Box(cx-5, y-5, 10, 10, GlyphBack, RGB(232, 140, 222));
            } else {                                   // triangle
                const COLORREF c = RGB(90, 224, 180);
                Line(cx, y-7, cx+7, y+5, c); Line(cx+7, y+5, cx-7, y+5, c); Line(cx-7, y+5, cx, y-7, c);
            }
            return 24;
        }
        if (button == PadDpad) {
            Box(x+8, y-11, 8, 22, GlyphEdge, GlyphEdge); Box(x+1, y-4, 22, 8, GlyphEdge, GlyphEdge);
            Box(x+10, y-9, 4, 18, GlyphBack, GlyphBack); Box(x+3, y-2, 18, 4, GlyphBack, GlyphBack);
            return 24;
        }
        if (button == PadRightStick || button == PadLeftStick) {
            Circle(x+12, y, 12, GlyphEdge); Circle(x+12, y, 11, GlyphBack);
            Centered(x, y-12, 24, 23, button == PadRightStick ? (ps ? "R" : "RS") : (ps ? "L" : "LS"), Text, 3);
            return 24;
        }
        const char* name = button == PadLB ? (ps ? "L1" : "LB") : button == PadRB ? (ps ? "R1" : "RB")
            : button == PadLT ? (ps ? "L2" : "LT") : button == PadRT ? (ps ? "R2" : "RT")
            : button == PadStart ? (ps ? "OPTIONS" : "START")
            : style == 1 ? "SHARE" : style == 2 ? "CREATE" : "BACK";
        const int w = (std::max)(30, TextWidth(name, 3) + 14);
        Round(x, y-11, w, 22, 11, GlyphBack, GlyphEdge);
        Centered(x, y-11, w, 21, name, Text, 3);
        return w;
    }
    // One hint, glyph then label; returns the x after it. `outlined`: over the open courtyard, where there is no
    // panel behind the words.
    bool outlined = false;
    int Chip(int x, int y, const Hint& h, COLORREF color = Text) {
        const int w = Glyph(x, y, h.button, h.key);
        if (w) x += w + 7;
        if (outlined) Outlined(x, y-12, 600, h.label, color);
        else TextAt(x, y-12, 600, h.label, color);
        return x + TextWidth(h.label, 0);
    }
    template <size_t N> void Hints(int x, int y, const Hint (&hints)[N], int gap = 22) {
        for (const Hint& h : hints) {
            if (style != 3 && h.button == NoButton) continue;          // a key with no pad button
            if (style == 3 && (!h.key || !*h.key)) continue;
            x = Chip(x, y, h) + gap;
        }
    }
    void Pill(int x, int y, int w, const std::string& text, COLORREF color) {
        Round(x, y, w, 26, 13, Panel, color);
        Centered(x, y, w, 25, text, color, 3);
    }
    void Box(int x, int y, int w, int h, COLORREF fill, COLORREF edge) {
        SetDCBrushColor(dc, fill); SetDCPenColor(dc, edge); Rectangle(dc, x, y, x+w, y+h);
    }
    void Circle(int x, int y, int r, COLORREF fill) {
        SetDCBrushColor(dc, fill); SetDCPenColor(dc, fill); Ellipse(dc, x-r, y-r, x+r, y+r);
    }
    void TextAt(int x, int y, int w, const std::string& text, COLORREF color = Text, int size = 0) {
        SelectObject(dc, fonts[size]); SetTextColor(dc, color);
        RECT r{x, y, x+w, y+48};
        DrawTextA(dc, text.c_str(), int(text.size()), &r, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    // Words with a dark edge all round: readable over any part of the scene.
    void Outlined(int x, int y, int w, const std::string& text, COLORREF color = Text, int size = 0) {
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if (dx || dy) TextAt(x + dx, y + dy, w, text, RGB(6, 8, 12), size);
        TextAt(x, y, w, text, color, size);
    }
    void Portrait(int x, int y, bool occupied, COLORREF color) {
        Circle(x, y, 21, Border);
        if (occupied) { Circle(x, y-7, 7, color); Box(x-11, y+3, 22, 12, color, color); }
        else TextAt(x-5, y-12, 18, "-", Muted);
    }
    void Grid(const View& v) {
        for (int i = 0; i < Cabinets; ++i) {
            const Card& c = v.cards[i];
            const int x = 24 + (i%5)*176, y = 144 + (i/5)*116;
            const bool selected = v.selected == i, mine = c.mine >= 0 || c.queued;
            Round(x, y, 164, 104, 12, Panel, selected ? Accent : Border);
            if (selected) Round(x+1, y+1, 162, 102, 11, Panel, Accent);
            Box(x+12, y+100, 140, 3, Color(c.status), Color(c.status));          // the status, as a strip of its colour
            TextAt(x+12, y+8, 110, Name(i), selected ? Accent : Text);
            if (mine) { Circle(x+146, y+19, 5, Accent); }                        // the player's own cabinet
            Portrait(x+38, y+56, !c.players[0].empty(), Color(c.status));
            Portrait(x+126, y+56, !c.players[1].empty(), Color(c.status));
            TextAt(x+74, y+44, 24, "vs", Muted);
            TextAt(x+12, y+78, 94, Label(c.status), Color(c.status), 3);
            if (c.queue) TextAt(x+98, y+78, 58, "QUEUE " + std::to_string(c.queue), RGB(190, 140, 255), 3);
        }
        const Card& c = v.cards[v.selected];
        Round(920, 144, 336, 452, 14, Panel, Border);
        TextAt(940, 158, 200, Name(v.selected), Accent, 1);
        Pill(1150, 162, 90, Again(c) ? "NEXT MATCH" : Label(c.status), Again(c) ? RGB(255, 190, 80) : Color(c.status));
        Box(940, 198, 296, 1, Border, Border);
        for (int i = 0; i < 2; ++i) {
            Portrait(962, 236+i*50, !c.players[i].empty(), Color(c.status));
            TextAt(996, 214+i*50, 240, c.players[i].empty() ? "OPEN SEAT" : c.players[i], c.players[i].empty() ? Muted : Text);
            if (!c.players[i].empty()) TextAt(996, 238+i*50, 240, c.status == CabinetStatus::Playing ? "PLAYING" : c.ready[i] ? "READY" : "NOT READY",
                c.status == CabinetStatus::Playing ? Color(c.status) : c.ready[i] ? Color(CabinetStatus::Ready) : Muted, 3);
        }
        Box(940, 316, 296, 1, Border, Border);
        int y = 340;
        if (c.mine >= 0 && c.status == CabinetStatus::Playing) TextAt(940, y-12, 296, "MATCH IN PROGRESS", Color(c.status));
        else if (Again(c)) TextAt(940, y-12, 296, "Next match starts soon", RGB(255, 190, 80));
        else if (c.mine >= 0) Chip(940, y, {PadA, "Enter", "Ready / not ready"}, Accent);
        else if (c.queued) TextAt(940, y-12, 296, "QUEUED  #" + std::to_string(c.queued), Accent);
        else Chip(940, y, {PadA, "Enter", c.players[0].empty() || c.players[1].empty() ? "Sit down" : "Join the queue"}, Accent);
        y += 32;
        if (c.mine >= 0 || c.queued) { Chip(940, y, {PadX, "X", Again(c) ? "Leave the cabinet to stop" : "Leave the cabinet"}); y += 32; }
        if (c.mine >= 0) { Chip(940, y, {PadBack, "R", v.keepFighters ? "Next match: same fighters" : "Next match: pick fighters"}, v.keepFighters ? Text : RGB(255, 190, 80)); y += 32; }
        // the seated players' stage (lounge.cpp CabinetStage): one more row, NEXT UP a row lower and a name shorter
        const bool stageRow = c.mine >= 0 && c.status != CabinetStatus::Playing;
        const std::string stageText = "Stage: " + c.stage;
        if (stageRow) { Chip(940, y, {PadRightStick, "M", stageText.c_str()}, c.stage == "Random" ? Text : Accent); y += 32; }
        Chip(940, y, {PadY, "Tab", "Walk the courtyard"});
        const int down = stageRow ? 32 : 0;
        Box(940, 462+down, 296, 1, Border, Border);
        TextAt(940, 474+down, 296, "NEXT UP", Accent, 3);
        for (int i = 0; i < (stageRow ? 2 : 3); ++i) TextAt(940, 498+down+i*28, 296, c.next[i].empty() ? "-" : std::to_string(i+1)+".  "+c.next[i], c.next[i].empty() ? Border : Text);
    }

    struct Face { std::vector<Vec3> vertices; COLORREF color; float depth = 0; };
    std::vector<Face> faces;
    Vec3 eye;
    float sy = 0, cy = 1;
    Vec3 Camera(Vec3 p) const {
        const float x = p.x-eye.x, y = p.y-eye.y, z = p.z-eye.z;
        const float forward = x*sy + z*cy;
        return {x*cy-z*sy, y*.96f+forward*.28f, -y*.28f+forward*.96f};
    }
    void Quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, COLORREF color) {
        Face face{{Camera(a), Camera(b), Camera(c), Camera(d)}, color};
        for (Vec3 p : face.vertices) face.depth += p.z*.25f;
        faces.push_back(std::move(face));
    }
    void Block(Vec3 p, float w, float h, float depth, COLORREF color) {
        const float x=p.x-w/2, X=p.x+w/2, y=p.y, Y=p.y+h, z=p.z-depth/2, Z=p.z+depth/2;
        COLORREF side = RGB(GetRValue(color)*3/4, GetGValue(color)*3/4, GetBValue(color)*3/4);
        Quad({x,y,z},{X,y,z},{X,Y,z},{x,Y,z},color);
        Quad({X,y,Z},{x,y,Z},{x,Y,Z},{X,Y,Z},color);
        Quad({x,y,Z},{x,y,z},{x,Y,z},{x,Y,Z},side);
        Quad({X,y,z},{X,y,Z},{X,Y,Z},{X,Y,z},side);
        Quad({x,Y,z},{X,Y,z},{X,Y,Z},{x,Y,Z},color);
    }
    POINT Project(Vec3 p) const {
        return {LONG(std::clamp(640+520*p.x/p.z, -16000.0f, 16000.0f)),
                LONG(std::clamp(350-520*p.y/p.z, -16000.0f, 16000.0f))};
    }
    void WorldText(Vec3 p, const std::string& text, COLORREF color) {
        p = Camera(p);
        if (p.z < .2f) return;
        POINT at = Project(p);
        if (at.x < -100 || at.x > Width+100 || at.y < 115 || at.y > 590) return;
        TextAt(at.x-80, at.y, 200, text, color);
    }
    void Scene(const View& v) {
        const Local& local = v.local;
        sy = std::sin(local.cameraYaw); cy = std::cos(local.cameraYaw);
        eye = {local.position.x-6*sy, 4.0f, local.position.z-6*cy};
        Box(0, 112, Width, 500, RGB(40, 43, 57), RGB(40, 43, 57));
        faces.clear();
        for (int x=-28; x<28; x+=4) for (int z=-32; z<28; z+=4) {
            COLORREF color = (x+z)%8 ? RGB(61, 64, 70) : RGB(69, 71, 76);
            Quad({float(x),0,float(z)},{float(x+4),0,float(z)},{float(x+4),0,float(z+4)},{float(x),0,float(z+4)}, color);
        }
        Block({-28,0,-2}, .5f, 2, 60, RGB(92, 66, 57));
        Block({28,0,-2}, .5f, 2, 60, RGB(92, 66, 57));
        for (float x : {-25.0f, 25.0f}) for (float z : {-23.0f, 0.0f, 20.0f}) {
            Block({x,0,z}, .25f, 4, .25f, RGB(77, 53, 43));
            Block({x,3.4f,z}, .8f, .7f, .8f, RGB(238, 164, 83));
        }
        for (int i=0; i<Cabinets; ++i) {
            Vec3 p = CabinetPosition(i); const Card& card = v.cards[i];
            Block(p, 1.65f, 2.3f, 1.05f, RGB(26, 36, 45));
            float front = (i/5)%2 == 0 ? -1.0f : 1.0f;
            Block({p.x,1.1f,p.z+front*.35f}, 1.7f, .2f, .7f, Color(card.status));
            Block({p.x,1.5f,p.z+front*.54f}, 1.25f, .6f, .04f, Color(card.status));
            for (int slot=0; slot<2; ++slot) {
                Vec3 seat = SeatPosition(i, slot);
                Block({seat.x,0,seat.z}, .13f, .5f, .13f, Border);
                Block({seat.x,.5f,seat.z}, .55f, .12f, .55f, RGB(129, 58, 61));
            }
        }
        for (float x : {-18.0f, 18.0f}) {
            Block({x,0,-2}, .6f, .5f, 5.6f, RGB(115, 81, 58));
            Block({x+(x<0 ? -.35f : .35f),.5f,-2}, .15f, .65f, 5.6f, RGB(115, 81, 58));
        }
        for (int i=0; i<3; ++i) Block({0,0,18.0f+i*1.4f}, 16, .3f*(i+1), 1.3f, RGB(86, 80, 77));
        Block({0,2.5f,24}, 12.5f, 7, .5f, RGB(28, 35, 45));
        Block({0,2.8f,23.7f}, 12, 6.4f, .05f, RGB(26, 57, 65));
        // shortcut: a local block avatar until the native skeleton/motion loader is mapped.
        Vec3 p = local.position;
        for (float leg : {-.16f, .16f}) Block({p.x+leg,p.y,p.z}, .2f, .4f, .25f, Border);
        Block({p.x,p.y+.3f,p.z}, .55f, .8f, .35f, Accent);
        Block({p.x,p.y+1.1f,p.z}, .35f, .35f, .35f, RGB(237, 202, 166));
        if (local.emote > 0) Block({p.x+.45f,p.y+1,p.z}, .16f, .65f, .16f, Accent);
        std::stable_sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.depth > b.depth; });
        int saved = SaveDC(dc);
        IntersectClipRect(dc, 0, 112, Width, 612);
        for (const Face& f : faces) {
            std::vector<Vec3> clipped;
            Vec3 prev = f.vertices.back();
            for (Vec3 next : f.vertices) {
                if ((prev.z >= .2f) != (next.z >= .2f)) {
                    float t = (.2f-prev.z)/(next.z-prev.z);
                    clipped.push_back({prev.x+t*(next.x-prev.x), prev.y+t*(next.y-prev.y), .2f});
                }
                if (next.z >= .2f) clipped.push_back(next);
                prev = next;
            }
            if (clipped.size() < 3) continue;
            POINT points[8];
            for (size_t i=0; i<clipped.size(); ++i) points[i] = Project(clipped[i]);
            SetDCBrushColor(dc, f.color); SetDCPenColor(dc, f.color);
            Polygon(dc, points, int(clipped.size()));
        }
        RestoreDC(dc, saved);
        for (int bank=0; bank<4; ++bank) {
            Vec3 p = CabinetPosition(bank*5+2); p.y = 3.3f;
            WorldText(p, std::string(1, char('A'+bank))+" BANK", Accent);
        }
        int featured = Featured(v.cards);
        WorldText({0,7,23.5f}, featured >= 0 ? "FEATURED " + Name(featured) : "NO ACTIVE MATCH", Text);
        const int nearest = NearestCabinet(local.position);
        if (nearest >= 0) {
            Box(380, 528, 520, 74, Panel, Accent);
            TextAt(396, 536, 488, Name(nearest)+"  /  "+Label(v.cards[nearest].status), Accent);
            TextAt(396, 565, 488, "E / A: Sit / Ready   Q: Queue   X: Leave");
        } else if (NearestBench(local.position) >= 0) {
            TextAt(420, 570, 500, "E / A: Sit on bench    Move: Stand", Accent);
        }
        TextAt(24, 118, 680, "LOCAL BLOCKOUT / placeholder avatar / no live video", Muted);
    }
    // Native mode: no painted courtyard, only the prompt for what is near.
    void Prompts(const View& v) {
        if (v.nearCabinet >= 0) {
            const Card& c = v.cards[v.nearCabinet];
            Round(340, 520, 600, 84, 14, Panel, Accent);
            TextAt(358, 528, 300, Name(v.nearCabinet), Accent, 1);
            Pill(830, 532, 94, Again(c) ? "NEXT MATCH" : Label(c.status), Again(c) ? RGB(255, 190, 80) : Color(c.status));
            if (Again(c)) {
                const Hint hints[] = {{PadX, "X", "Leave to stop"}, {PadBack, "R", v.keepFighters ? "Same fighters" : "Pick fighters"}};
                Hints(358, 582, hints);
            } else if (c.mine >= 0) {
                const std::string stage = "Stage: " + c.stage;
                const Hint hints[] = {{PadA, "E", c.status == CabinetStatus::Playing ? "Playing" : "Ready"}, {PadX, "X", "Leave"}, {PadBack, "R", v.keepFighters ? "Same fighters" : "Pick fighters"},
                                      {PadRightStick, "M", stage.c_str()}};
                Hints(358, 582, hints);
            } else {
                const Hint hints[] = {{PadA, "E", c.players[0].empty() || c.players[1].empty() ? "Sit down" : "Join the queue"}, {NoButton, "Q", "Queue"}, {PadX, "X", "Leave"}};
                Hints(358, 582, hints);
            }
        } else if (v.nearScreen && !v.watchMenu) {
            const bool live = v.watch == lounge_spectate::Phase::Live, any = !LiveMatches(v.cards, false).empty();
            Round(390, 556, 500, 46, 14, Panel, Accent);
            if (v.watching >= 0) {
                if (live) { const Hint hints[] = {{PadA, "E", "Full screen"}, {PadX, "X", "Change match"}}; Hints(408, 579, hints); }
                else {
                    const int x = Chip(408, 579, {PadX, "X", "Change match"}) + 22;
                    TextAt(x, 567, 880 - x, WatchNote(v.watch), Muted);
                }
            } else if (any) Chip(408, 579, {PadA, "E", "Watch a live match"});
            else TextAt(408, 567, 470, "The big screen: no match is being played now", Muted);
        } else if (v.nearBench >= 0) {
            Round(440, 556, 400, 46, 14, Panel, Accent);
            const Hint hints[] = {{PadA, "E", "Sit on the bench"}, {PadDpad, "WASD", "Stand up"}};
            Hints(458, 579, hints);
        } else if (v.nearPool) {
            Round(430, 556, 420, 46, 14, Panel, Accent);
            const Hint hints[] = {{PadA, "E", "Get in the hot tub"}, {PadDpad, "WASD", "Get out"}};
            Hints(448, 579, hints);
        }
    }
    // The matches to watch, as the big screen offers them.
    void Matches(const View& v) {
        const std::vector<int> list = LiveMatches(v.cards, v.watching >= 0);
        constexpr int Rows = 9;
        int at = 0;
        for (size_t i = 0; i < list.size(); ++i) if (list[i] == v.watchSel) at = int(i);
        const int first = (std::max)(0, (std::min)(at - Rows / 2, int(list.size()) - Rows)), shown = (std::min)(int(list.size()), Rows);
        const int h = 106 + 38 * (std::max)(shown, 1), y = 330 - h / 2;
        Round(330, y, 620, h, 14, Panel, Accent);
        TextAt(352, y + 12, 570, "WATCH A LIVE MATCH", Accent, 1);
        if (list.empty()) TextAt(352, y + 56, 570, "No match is being played now.", Muted);
        for (int i = 0; i < shown; ++i) {
            const int cabinet = list[size_t(first + i)], top = y + 50 + 38 * i;
            const bool lit = first + i == at;
            if (lit) Round(344, top, 592, 34, 10, Border, Accent);
            if (cabinet < 0) { TextAt(358, top + 5, 560, "Stop watching", lit ? Accent : Text); continue; }
            const Card& c = v.cards[cabinet];
            TextAt(358, top + 5, 130, Name(cabinet), lit ? Accent : Muted);
            TextAt(496, top + 5, 350, c.players[0] + "  vs  " + c.players[1], Text);
            if (cabinet == v.watching) TextAt(850, top + 8, 80, "WATCHING", Accent, 3);
        }
        const Hint hints[] = {{PadDpad, "Up / Down", "Select"}, {PadA, "Enter", "Watch"}, {PadB, "Esc", "Close"}};
        Hints(352, y + h - 26, hints);
    }
    // A match over the whole view: the chat's lines, and the way back.
    void FullScreen(const View& v) {
        outlined = true;
        int y = 654;
        for (size_t i = v.chatLog.size(); i-- > 0;) {
            if (v.chatLog[i].empty()) continue;
            Outlined(24, y, 900, v.chatLog[i], Text);
            y -= 24;
        }
        if (v.chatting) Draft(v, 20, y - 16, 760);
        const Hint hints[] = {{PadB, "Esc", "Back to the lounge"}, {PadRB, "C", "Chat"}};
        Hints(24, 696, hints, 20);
        outlined = false;
    }
    // The emote wheel: eight emotes of a page around a hub, the one under the stick lit. Top first, clockwise.
    void Wheel(const View& v) {
        using namespace lounge_anim;
        const int cx = 640, cy = 318;
        const bool chat = v.wheelKind == 1;
        const int wide = chat ? 236 : 168;
        for (int i = 0; i < WheelSlices; ++i) {
            const int emote = 1 + v.wheelPage * WheelSlices + i;
            const float a = float(i) * 6.2831853f / WheelSlices;
            const int x = cx + int(std::sin(a) * (chat ? 290 : 250)) - wide / 2, y = cy - int(std::cos(a) * 168) - 21;
            const bool lit = i == v.wheelSel, there = chat || emote < Emotes;
            const char* name = chat ? kPhrases[i] : there ? kEmotes[emote].name : "-";
            Round(x, y, wide, 42, 14, Panel, lit ? Accent : Border);
            if (lit) Round(x+1, y+1, wide-2, 40, 13, Border, Accent);
            if (style == 3) {                          // the key that plays it
                Round(x+8, y+9, 24, 24, 7, GlyphBack, GlyphEdge);
                Centered(x+8, y+9, 24, 23, std::to_string(i + 1), there ? Text : Muted, 3);
                Centered(x+34, y, wide-38, 41, name, lit ? Accent : there ? Text : Muted, chat ? 3 : 0);
            } else Centered(x, y, wide, 41, name, lit ? Accent : there ? Text : Muted, chat ? 3 : 0);
        }
        Circle(cx, cy, 74, Accent); Circle(cx, cy, 72, Panel);
        Centered(cx-72, cy-30, 144, 26, chat ? "QUICK CHAT" : "EMOTES", Accent, 3);
        const int chosen = 1 + v.wheelPage * WheelSlices + v.wheelSel;
        if (chat) Centered(cx-72, cy-6, 144, 28, v.wheelSel >= 0 ? "Send" : "Choose", Text, 0);
        else {
            Centered(cx-72, cy-10, 144, 28, v.wheelSel >= 0 && chosen < Emotes ? kEmotes[chosen].name : "Choose", Text, 0);
            Centered(cx-72, cy+18, 144, 24, std::to_string(v.wheelPage + 1) + " / " + std::to_string(WheelPages), Muted, 3);
        }
        Round(style == 3 ? 230 : chat ? 300 : 240, 566, style == 3 ? 820 : chat ? 680 : 800, 40, 14, Panel, Border);
        if (chat) {
            const Hint hints[] = {{PadLeftStick, "Left / Right", "Choose"}, {NoButton, "1 - 8", "Send"}, {PadA, "Enter", "Send"}, {PadY, "", "Type a line"}, {PadB, "Esc", "Close"}};
            Hints(style == 3 ? 252 : 322, 586, hints, 18);
        } else {
            const Hint hints[] = {{PadLeftStick, "Left / Right", "Choose"}, {PadLT, "", "Let go: play"}, {NoButton, "1 - 8", "Play"}, {PadA, "Enter", "Play"},
                {PadLB, "Up", "Page"}, {PadRB, "Down", "Page"}, {PadY, "", "Quick chat"}, {PadB, "Esc", "Close"}};
            Hints(style == 3 ? 252 : 262, 586, hints, 18);
        }
    }
    // The line being typed, in a box of its own.
    void Draft(const View& v, int x, int y, int w) {
        Round(x, y, w, 36, 12, Panel, Accent);
        TextAt(x + 14, y + 6, 60, "Say:", Accent);
        const int at = x + 14 + TextWidth("Say: ", 0);
        TextAt(at, y + 6, w - (at - x) - 150, v.draft + "_", Text);
        TextAt(x + w - 140, y + 9, 132, "Enter: send   Esc", Muted, 3);
    }
    // The courtyard's own few words: no title and no panels, the scene stays open. The chat's last line, then the keys.
    void Courtyard(const View& v) {
        outlined = true;
        // the chat's last lines, the newest lowest; over them the line being typed
        int lines = 0;
        for (const std::string& line : v.chatLog) lines += !line.empty();
        int y = 654 - 24 * (lines - 1);
        if (v.chatting) Draft(v, 20, y - 46, 760);
        for (const std::string& line : v.chatLog) {
            if (line.empty()) continue;
            Outlined(24, y, 900, line, Text);
            y += 24;
        }
        const Hint hints[] = {{PadLeftStick, "WASD", "Move"}, {PadRT, "Shift", "Run"}, {PadRightStick, "Left / Right", "Camera"}, {PadLT, "G", "Emotes"},
            {PadLB, "F", "Avatar"}, {PadRB, "C", "Chat"}, {PadY, "Tab", "Cabinets"}, {PadStart, "Esc", "Menu"}};
        Hints(24, 696, hints, 20);
        outlined = false;
    }
    // The fighter menu: four columns of names over the left of the picture, the avatar shows on the right.
    void Fighters(const View& v) {
        using namespace lounge_fighters;
        Round(16, 104, 712, 508, 14, Panel, Accent);
        TextAt(32, 110, 680, std::string("CHOOSE YOUR FIGHTER  /  ") + NameOf(v.fighter), Accent);
        // the outfit of the fighter under the cursor: "OUTFIT  < SCHOOL >  2 / 5", counted with the first costume
        if (v.fighterOutfits > 0)
            TextAt(32, 138, 680, "OUTFIT   <  " + v.fighterOutfitName + "  >   " + std::to_string(v.fighterOutfit + 1) + " / " + std::to_string(v.fighterOutfits + 1), Text);
        else TextAt(32, 138, 680, "OUTFIT   " + v.fighterOutfitName, Muted);
        for (int entry = 0; entry < Entries; ++entry) {
            const int x = 28 + (entry % Columns) * 174, y = 168 + (entry / Columns) * 31;
            const bool have = (v.fighterHave >> entry) & 1, selected = entry == v.fighterSel;
            if (selected) Round(x, y, 170, 30, 8, Border, Accent);
            TextAt(x + 8, y + 4, 158, std::string(entry == v.fighter ? "> " : "") + NameOf(entry), selected ? (have ? Accent : Muted) : have ? Text : Border);
        }
    }
    // The pause menu, over everything else.
    void Pause(const View& v) {
        const bool settings = v.pauseMenu == 2;
        const int x = 440, y = 200, w = 400, h = settings ? 250 : 306;
        Round(x, y, w, h, 14, Panel, Accent);
        TextAt(x + 28, y + 18, w - 56, settings ? "SETTINGS" : "PAUSED", Text, 1);
        Box(x + 30, y + 58, 56, 3, Accent, Accent);
        const auto row = [&](int i, int top, const std::string& label) {
            const bool selected = v.pauseSel == i;
            if (selected) Round(x + 20, top, w - 40, 38, 8, Border, Accent);
            TextAt(x + 36, top + 8, w - 72, label, selected ? Accent : Text);
        };
        if (!settings) {
            row(0, y + 78, "RESUME"); row(1, y + 122, "RESPAWN"); row(2, y + 166, "SETTINGS"); row(3, y + 210, "QUIT THE LOUNGE");
            const Hint hints[] = {{PadDpad, "Arrows", "Select"}, {PadA, "Enter", "OK"}, {PadB, "Esc", "Resume"}};
            Hints(x + 28, y + h - 26, hints, 16);
            return;
        }
        row(0, y + 78, "MUSIC VOLUME");
        const std::string percent = std::to_string(v.musicVolume) + "%";
        TextAt(x + w - 36 - TextWidth(percent, 0), y + 86, 80, percent, v.pauseSel == 0 ? Accent : Text);
        Box(x + 36, y + 126, w - 72, 8, Border, Border);
        if (v.musicVolume > 0) Box(x + 36, y + 126, (w - 72) * v.musicVolume / 100, 8, Accent, Accent);
        TextAt(x + 36, y + 142, w - 72, v.musicFile ? "Your lounge_music.mp3, in the lounge only." : "No lounge_music.mp3 in %LOCALAPPDATA%\\TTT2Recomp.", Muted, 3);
        row(1, y + 168, "BACK");
        const Hint hints[] = {{PadDpad, "Arrows", "Select / change"}, {PadB, "Esc", "Back"}};
        Hints(x + 28, y + h - 26, hints, 16);
    }
    void Draw(const View& v) {
        style = v.prompts;
        Body(v);
        if (v.pauseMenu) Pause(v);
    }
    void Body(const View& v) {
        Box(0, 0, Width, Height, key, key);
        if (v.watchFull) { FullScreen(v); if (v.wheel) Wheel(v); return; }
        const bool courtyard = v.native && !v.grid && !v.fighterMenu && v.connected;
        if (!courtyard) {
            TextAt(24, 18, 800, "FIGHTING LOUNGE", Text, 2);
            Box(26, 66, 56, 3, Accent, Accent);
            TextAt(24, 76, 850, "TEMPLE COURTYARD  /  " + v.connection, Muted);
        }
        {
            const std::string players = std::to_string(v.members) + (v.members == 1 ? " PLAYER" : " PLAYERS") + (v.host ? "  /  HOST" : "");
            const int w = TextWidth(players, 3) + 30;
            Pill(1256 - w, 26, w, players, Accent);
        }
        if (v.fighterMenu) Fighters(v); else if (v.grid) Grid(v); else if (v.native) { if (!v.wheel && !v.chatting && !v.pauseMenu) Prompts(v); } else Scene(v);
        if (v.wheel && !v.fighterMenu) Wheel(v);
        if (v.watchMenu) Matches(v);
        if (courtyard) { Courtyard(v); return; }
        // the chat's last line, and how to write one
        Round(16, 612, 1248, 34, 12, Panel, Border);
        const int after = Chip(30, 629, {PadRB, "C", "Chat"}, Accent) + 18;
        if (v.chatting) TextAt(after, 617, 1250 - after, "Say: " + v.draft + "_   (Enter: send, Esc: cancel)", Accent);
        else TextAt(after, 617, 1250 - after, v.chat.empty() ? "Nobody has said anything yet." : v.chat, v.chat.empty() ? Muted : Text);
        if (v.fighterMenu) {
            const Hint hints[] = {{PadDpad, "Arrows", "Select"}, {PadLB, "Q", "Outfit"}, {PadRB, "E", "Outfit"}, {PadA, "Enter", "Choose"}, {PadB, "Esc", "Cancel"}};
            Hints(24, 668, hints);
            TextAt(24, 688, 1232, !v.fighterNote.empty() ? v.fighterNote
                : v.native ? "Fighter models are read from your own game files. Other players see your fighter if they have its model."
                : "Fighters show in the 3D courtyard (Options: LOUNGE RENDERER native).", Muted);
            return;
        }
        if (v.grid) {
            const Hint hints[] = {{PadDpad, "Arrows", "Select"}, {PadA, "Enter", "Sit / Ready"}, {PadX, "X", "Leave"}, {PadLB, "F", "Avatar"},
                {PadY, "Tab", "Courtyard"}, {PadStart, "Esc", "Menu"}};
            Hints(24, 668, hints);
        } else {
            const Hint hints[] = {{PadLeftStick, "WASD", "Move"}, {PadRT, "Shift", "Run"}, {PadRightStick, "Left / Right", "Camera"}, {PadA, "E", "Interact"},
                {PadLT, "G", "Emotes"}, {PadLB, "F", "Avatar"}, {PadY, "Tab", "Cabinets"}, {PadStart, "Esc", "Menu"}};
            Hints(24, 668, hints);
        }
        TextAt(24, 688, 1232, v.native ? "Two players alone at a cabinet keep playing until one leaves it. With a queue the winner stays.   F3: metrics"
            : "Two players alone at a cabinet keep playing until one leaves it. With a queue the winner stays.", Muted);
    }
};
Canvas& SharedCanvas() { static Canvas canvas; return canvas; }   // presenter thread only
} // namespace

void Publish(const View& view) {
    std::lock_guard lock(mutex);
    if (current == view) return;
    current = view;
    native = NativeOf(view);
    ++generation;
}
bool Available() { return available.load(); }
void SetAvailable(bool value) { available = value; }
bool Paint(std::vector<uint32_t>& pixels, uint64_t& serial) {
    View view;
    uint64_t next;
    {
        std::lock_guard lock(mutex);
        if (!current.visible) return false;
        next = generation;
        if (next == serial && pixels.size() == Width*Height) return true;
        view = current;
    }
    Canvas& canvas = SharedCanvas();
    if (!canvas.Good()) { SetAvailable(false); return false; }
    canvas.key = Background;
    canvas.Draw(view);
    GdiFlush();
    const auto* source = static_cast<const uint32_t*>(canvas.bits);
    pixels.assign(source, source+Width*Height);
    for (auto& p : pixels) p |= 0xFF000000u;
    serial = next;
    return true;
}
// The same drawing twice, on black and on white: where the two agree the pixel is opaque, where they differ by the
// full range it is clear, and in between (text edges) the difference is the coverage. The black pass is already
// the premultiplied colour.
bool PaintOverlay(std::vector<uint32_t>& pixels, uint64_t& serial) {
    View view;
    uint64_t next;
    {
        std::lock_guard lock(mutex);
        if (!current.visible) return false;
        next = generation;
        if (next == serial && pixels.size() == Width*Height) return true;
        view = current;
    }
    Canvas& canvas = SharedCanvas();
    if (!canvas.Good()) return false;
    static std::vector<uint32_t> black;
    canvas.key = RGB(0, 0, 0);
    canvas.Draw(view);
    GdiFlush();
    const auto* source = static_cast<const uint32_t*>(canvas.bits);
    black.assign(source, source+Width*Height);
    canvas.key = RGB(255, 255, 255);
    canvas.Draw(view);
    GdiFlush();
    canvas.key = Background;
    pixels.resize(Width*Height);
    for (size_t i = 0; i < pixels.size(); ++i) {
        const uint32_t b = black[i], w = source[i];
        const int db = int(w & 0xFF) - int(b & 0xFF), dg = int((w >> 8) & 0xFF) - int((b >> 8) & 0xFF), dr = int((w >> 16) & 0xFF) - int((b >> 16) & 0xFF);
        // GDI blends text edges with its own gamma, so the channels disagree a little: take the most opaque reading
        // and keep the colour within it (premultiplied).
        const uint32_t alpha = uint32_t(255 - std::clamp((std::min)(db, (std::min)(dg, dr)), 0, 255));
        const uint32_t blue = (std::min)(b & 0xFF, alpha), green = (std::min)((b >> 8) & 0xFF, alpha), red = (std::min)((b >> 16) & 0xFF, alpha);
        pixels[i] = blue | (green << 8) | (red << 16) | (alpha << 24);
    }
    serial = next;
    return true;
}
bool CurrentNative(Native& out) {
    std::lock_guard lock(mutex);
    if (!current.visible) return false;
    out = native;
    return true;
}
} // namespace lounge_view
