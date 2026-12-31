// The effects' two shader packs stay loaded together, and the lookup picks the one the game has chosen.
//
// The game keeps one object (*0x82EE7904) with two groups of effect shaders: +40 the scene pack (id 1: intros, the end of
// a round; a file of its own per stage) and +76 the fight pack (id 2). They are two versions of the same shaders under the
// same keys, so only one is ever loaded: sub_823C6A60 releases the fight pack and loads the scene pack, sub_823C6AD0 the
// other way round, both on the main thread in the middle of a match.
// A rewind restores the groups' own words ("loaded", the id) and the shader manager's lists, but not the shader objects
// and their reference counts (those pages are not rewound). A swap simulated again after a rewind therefore worked on
// lists that no longer matched the objects and also released shaders of the packs loaded at boot.
// MEASURED 2026-12-30: keys 4F000000 (the stage particles') and 30000000 gone after such a swap, never loaded again; the
// emitters' draws then carried no shader and took the vertex layout of the draw before (48-byte vertices read with a
// 32-byte stride): purple lines out of the ground on stage 50, black ones on stage 46.
// Here the scene pack is loaded once per stage load, under keys marked with kSceneKey, next to the fight pack. A swap
// changes only the game's own words, and sub_82AD8E58 (every lookup by key) goes by them: nothing a rewind reaches loads
// or frees a shader any more.
// Those words are never rewound: at a swap every model lets go of its shaders and looks them up again, and the models'
// pages are not rewound either, so the words always name the pack the models are bound to. The swap comes at the fifth of
// ten updates of a countdown (sub_8250BDC8). MEASURED 2026-12-30: with the words rewound and the countdown not (rollback.cpp,
// kMaskWords) the models kept one pack's shaders while the game counted on the other: black fighters on stage 50 for the
// rest of the match (11 of 20 runs). A swap that is made twice does no harm.
#include "kernel_shared.h"
#include <atomic>
#include <mutex>

void RollbackNoteHeapBlock(uint32_t ptr, uint32_t size);   // rollback.cpp: never rewound (word masks)

extern "C" PPC_FUNC(__imp__sub_823C49A8);
extern "C" PPC_FUNC(__imp__sub_823C6A60);
extern "C" PPC_FUNC(__imp__sub_823C6AD0);
extern "C" PPC_FUNC(__imp__sub_82AC55B8);
extern "C" PPC_FUNC(__imp__sub_82AC56E0);
extern "C" PPC_FUNC(__imp__sub_82AD8E58);
extern "C" PPC_FUNC(__imp__sub_82AD9048);
extern "C" PPC_FUNC(__imp__sub_82AD8DE8);
extern "C" PPC_FUNC(__imp__sub_82AEFE08);
PPC_FUNC(sub_82AEE240);                         // (manager, id): how many shaders the id's list holds
PPC_FUNC(sub_822659C8);                         // the file manager
PPC_FUNC(sub_82A827F8);                         // (file manager, &handle): a pointer to the file's data pointer
PPC_FUNC(sub_82AC3E58);                         // every loaded model lets go of its shaders / looks them up again:
                                                // the game puts the pair around a swap
PPC_FUNC(sub_82AC3E10);
PPC_FUNC(sub_82AD3A80);                         // (heap): the physical memory allocations come from

namespace {
constexpr uint32_t kPacksObject = 0x82EE7904, kShaderManager = 0x8304CE00;
constexpr uint32_t kSceneGroup = 40, kSceneId = 1, kFightId = 2;
constexpr uint32_t kGroups = 72;                // both groups, 36 bytes each
constexpr uint32_t kCurrentHeap = 0x82E40BA4, kShaderHeap = 3;   // the heap the game loads both packs into
constexpr uint32_t kSceneKey = 0x80000000u;     // no pack's key has this bit: the loader refuses negative keys
constexpr uint32_t kReservedKeys = 0xFFFFFFF0u; // the manager's own shaders
std::atomic<bool> g_newScene{ false };           // its file has arrived, its shaders are not loaded yet
thread_local bool t_swap = false;               // inside one of the game's swaps
thread_local bool t_exact = false;              // the manager's own work: keys as they are
thread_local bool t_mark = false;               // the scene pack is being loaded

struct Set
{
    bool& flag; const bool was;
    explicit Set(bool& f, bool v = true) : flag(f), was(f) { f = v; }
    ~Set() { flag = was; }
};
uint32_t Call(PPCFunc* f, PPCContext c, uint8_t* base, uint32_t r3 = 0, uint32_t r4 = 0, uint32_t r5 = 0, uint32_t r6 = 0)
{
    c.r1.u64 = c.r1.u32 - 0x200;                // below the caller's frame
    c.r3.u64 = r3; c.r4.u64 = r4; c.r5.u64 = r5; c.r6.u64 = r6;
    f(c, base);
    return c.r3.u32;
}
uint32_t Marked(uint32_t key) { return t_mark && key < kReservedKeys ? key | kSceneKey : key; }
uint32_t Loaded(PPCContext& ctx, uint8_t* base, uint32_t id) { return Call(sub_82AEE240, ctx, base, kShaderManager, id); }
}   // namespace

// The scene pack's file is new: its shaders are loaded at the next swap call. Every stage load makes one before the fight
// (sub_8250B140, sub_8250C098), where the game itself loads shaders.
PPC_FUNC(sub_823C49A8)
{
    const uint32_t group = ctx.r3.u32, object = GRead32(base, kPacksObject);
    const bool arrives = object && group == object + kSceneGroup && base[group + 30] && !GRead32(base, group + 32) && !base[group + 29];
    __imp__sub_823C49A8(ctx, base);
    if (arrives && base[group + 13]) g_newScene = true;
    static std::once_flag never;
    if (object) std::call_once(never, [object] { RollbackNoteHeapBlock(object + kSceneGroup, kGroups); });
}
static void LoadScene(PPCContext& ctx, uint8_t* base, uint32_t object, bool noModels)
{
    const uint32_t group = object + kSceneGroup;
    if (!base[group + 13] || !g_newScene.exchange(false)) return;
    const uint32_t data = GRead32(base, Call(sub_82A827F8, ctx, base, Call(sub_822659C8, ctx, base), group + 4));
    if (!data) return;
    const uint32_t heap = GRead32(base, kCurrentHeap);
    Call(sub_82AD3A80, ctx, base, kShaderHeap);
    // Only models that use the scene pack now have to let go of it.
    const bool rebind = base[group + 14] && !noModels;
    if (rebind) Call(sub_82AC3E58, ctx, base);
    const int32_t n = int32_t(Call(sub_82AC55B8, ctx, base, data, 0, 0, kSceneId));
    if (rebind) Call(sub_82AC3E10, ctx, base);
    Call(sub_82AD3A80, ctx, base, heap);
    std::fprintf(stderr, "[shaders] the stage's scene pack: %d shaders\n", n);
}
PPC_FUNC(sub_823C6A60)
{
    LoadScene(ctx, base, ctx.r3.u32, uint8_t(ctx.r4.u32) != 0);
    Set s(t_swap);
    __imp__sub_823C6A60(ctx, base);
}
PPC_FUNC(sub_823C6AD0)
{
    LoadScene(ctx, base, ctx.r3.u32, false);
    Set s(t_swap);
    __imp__sub_823C6AD0(ctx, base);
}

// Loads a pack's shaders under an id: (data, 0, 0, id); returns the count.
PPC_FUNC(sub_82AC55B8)
{
    const uint32_t id = ctx.r6.u32;
    if (id == kSceneId || id == kFightId)
        if (const uint32_t n = Loaded(ctx, base, id))
        {
            if (t_swap) { ctx.r3.u64 = n; return; }
            Call(sub_82AC56E0, ctx, base, id);  // a new file: its shaders replace the old ones
        }
    Set exact(t_exact), mark(t_mark, id == kSceneId);
    __imp__sub_82AC55B8(ctx, base);
}
// Releases an id's shaders.
PPC_FUNC(sub_82AC56E0)
{
    if (!t_swap) __imp__sub_82AC56E0(ctx, base);
}
// Releases one shader of an id's list, by the key it was loaded under.
PPC_FUNC(sub_82AD9048)
{
    Set exact(t_exact);
    __imp__sub_82AD9048(ctx, base);
}
// Loading a shader: looked up first (below), made if it is new (map, key, data, &object), then noted in the id's list
// (list, id, key, data).
PPC_FUNC(sub_82AD8DE8)
{
    ctx.r4.u64 = Marked(ctx.r4.u32);
    __imp__sub_82AD8DE8(ctx, base);
}
PPC_FUNC(sub_82AEFE08)
{
    ctx.r5.u64 = Marked(ctx.r5.u32);
    __imp__sub_82AEFE08(ctx, base);
}
// Finds a shader: (map, key, &object); 0 if found.
PPC_FUNC(sub_82AD8E58)
{
    if (t_mark) ctx.r4.u64 = Marked(ctx.r4.u32);
    const uint32_t object = GRead32(base, kPacksObject);
    if (!t_exact && object && base[object + kSceneGroup + 14] && ctx.r4.u32 < kReservedKeys)   // +14: the game's "loaded"
        if (Call(__imp__sub_82AD8E58, ctx, base, ctx.r3.u32, ctx.r4.u32 | kSceneKey, ctx.r5.u32) == 0) { ctx.r3.u64 = 0; return; }
    __imp__sub_82AD8E58(ctx, base);
}
