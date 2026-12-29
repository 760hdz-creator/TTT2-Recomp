// The view matrix of a picture is the one in its draws' own vertex constants (c0-c3), so it is of the same frame as the
// picture; the projection that goes with it is the game camera's (+160 the projection, +224 the view).
#include "kernel_shared.h"
#include "scene_view.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

extern std::atomic<uint32_t> g_markerSwaps;     // kernel_video.cpp: swaps the game has issued
uint32_t GpuCpMarkers();                        // kernel_video.cpp: swaps the command processor has done

namespace
{
std::mutex g_lock;
struct View { float view[16], proj[16]; uint32_t frame; } g_views[8] = {};
unsigned g_viewAt = 0;
float GetF(uint8_t* base, uint32_t a) { const uint32_t v = PPC_LOAD_U32(a); float f; std::memcpy(&f, &v, 4); return f; }
}

namespace scene_view
{
uint32_t GameFrame() { return g_markerSwaps.load() + 1; }
uint32_t DrawnFrame() { return GpuCpMarkers(); }       // measured: a picture is of the frame before the swap it is drawn for

void Note(uint8_t* base, uint32_t camera)
{
    std::lock_guard l(g_lock);
    View& v = g_views[g_viewAt++ % 8];
    v.frame = GameFrame();
    for (uint32_t i = 0; i < 16; ++i) { v.proj[i] = GetF(base, camera + 160 + i * 4); v.view[i] = GetF(base, camera + 224 + i * 4); }
}

bool Match(const uint32_t* constants, float out[16])
{
    std::lock_guard l(g_lock);
    float seen[16];
    std::memcpy(seen, constants, sizeof(seen));
    const View* found = nullptr;
    int matches = 0;
    for (unsigned k = 1; k <= 8; ++k)
    {
        const View& v = g_views[(g_viewAt - k) % 8];
        bool same = true;               // the game makes its own copy of the matrix: equal but for rounding
        for (int i = 0; i < 16 && same; ++i) same = std::fabs(v.view[i] - seen[i]) <= (i < 12 ? 1e-3f : 5.f);
        if (!same) continue;
        ++matches;
        if (!found) found = &v;
    }
    if (!found) return false;
    // TTT2_SCENE_VIEW_LOG=1: how the frame numbers of the two threads go together (a moving camera: one match).
    static const bool log = std::getenv("TTT2_SCENE_VIEW_LOG") != nullptr;
    if (log && matches == 1)
        std::fprintf(stderr, "[scene] view of frame %u in the picture of frame %u: %d\n", found->frame, DrawnFrame(), int(found->frame - DrawnFrame()));
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
        {
            out[r * 4 + c] = 0;
            for (int i = 0; i < 4; ++i) out[r * 4 + c] += seen[r * 4 + i] * found->proj[i * 4 + c];
        }
    return true;
}
}
