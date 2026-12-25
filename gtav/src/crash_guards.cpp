// gtav - guards for guest code that dereferences objects the recompiled game can reach in a state
// the console never shows it (timing differs from the 360), where the 360 itself would crash.

#include <rex/hook.h>
#include <rex/logging.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace {

uint32_t be32(const uint8_t* base, uint32_t addr) {
  const uint8_t* p = base + addr;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

#if defined(__APPLE__) && defined(__aarch64__)  // Mac and iPhone (the iPhone crashed opening the pause menu, 12-02)
// The UI heap can be used by both the main and movie threads. Some of its
// callers skip the guest critical section. Protect the entire bin operation,
// including the unlink/split/insert sequence, rather than individual stores
// to the circular list. These routines operate on heap metadata without
// waiting on a guest critical section or calling the movie interpreter.
std::mutex g_ui_heap_mutex;
#endif

}  // namespace

// #3 (Windows, Mission Failed in the prologue): crash.txt read guest 0x000000E4 with
// LR 0x8282C59C. sub_8282C548 walks a list of objects and calls sub_8281E5F0(object, r29) on
// each; sub_8281E5F0 calls the object's virtual function at vtable +228 (slot 57). The object had
// vtable 0: its memory was already cleared (destroyed while still listed). A cleared object is no
// object any more, so it is skipped instead of calling through address 0.
REX_EXTERN(__imp__sub_8281E5F0);
REX_HOOK_RAW(sub_8281E5F0) {
  const uint32_t object = ctx.r3.u32;
  if (object >= 0x10000 && be32(base, object) == 0) {
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1, std::memory_order_relaxed) < 8)
      REXLOG_WARN("[guard] sub_8281E5F0: object {:08X} has no vtable (cleared while listed), skipped; lr {:08X}",
                  object, uint32_t(ctx.lr));
    return;
  }
  __imp__sub_8281E5F0(ctx, base);
}

#if defined(__APPLE__) && defined(__aarch64__)  // Mac and iPhone (the iPhone crashed opening the pause menu, 12-02)
// TU27 heap entry points that allocate, release, or resize a block in the
// same free lists. Keep the lock at this level, below the optional guest lock.
#define GTAV_LOCK_UI_HEAP(name)            \
  REX_EXTERN(__imp__##name);               \
  REX_HOOK_RAW(name) {                     \
    std::lock_guard lock(g_ui_heap_mutex); \
    __imp__##name(ctx, base);              \
  }

GTAV_LOCK_UI_HEAP(sub_8360C2A8)
GTAV_LOCK_UI_HEAP(sub_8360C330)
GTAV_LOCK_UI_HEAP(sub_8360C480)
GTAV_LOCK_UI_HEAP(sub_8360C5D8)
GTAV_LOCK_UI_HEAP(sub_8360C668)
GTAV_LOCK_UI_HEAP(sub_8360C790)
GTAV_LOCK_UI_HEAP(sub_8360CA00)
GTAV_LOCK_UI_HEAP(sub_8360CB68)

#undef GTAV_LOCK_UI_HEAP
#endif

// Boot crash (2 of about 50 boots on the Mac, 12-21 and 12-22; read of guest 0x000000C4): the render
// thread draws the intro movie (sub_82251458, the movie at 0x839F64A4) while the main thread, done
// with it, deletes it (sub_83123B48) and then clears that pointer. The drawing code checks the
// pointer once and reads it four more times. So the pointer is cleared together with the deletion,
// neither runs during the other, and a frame that comes at that moment draws no movie: the render
// thread never waits here, as the main thread may be waiting for it.
namespace {
constexpr uint32_t kIntroMovie = 0x839F64A4;
std::mutex g_intro_movie_mutex;
}  // namespace

REX_EXTERN(__imp__sub_83123B48);
REX_HOOK_RAW(sub_83123B48) {
  if (!ctx.r3.u32 || ctx.r3.u32 != be32(base, kIntroMovie)) return __imp__sub_83123B48(ctx, base);
  std::lock_guard lock(g_intro_movie_mutex);
  std::memset(base + kIntroMovie, 0, 4);
  __imp__sub_83123B48(ctx, base);
}

REX_EXTERN(__imp__sub_82251458);
REX_HOOK_RAW(sub_82251458) {
  std::unique_lock lock(g_intro_movie_mutex, std::try_to_lock);
  if (lock.owns_lock()) __imp__sub_82251458(ctx, base);
}

// Crash in an apartment at night (12-23, read of guest 0x00000048 in sub_8259EE60): the table of
// lamps was full. Its size is what the console needs at its own draw distance, and the function that
// makes a lamp does not look whether it got a place. The table is made twice as large, 76 bytes a
// lamp, and a lamp that still finds no place stays dark: the caller also knows things without one.
namespace {
constexpr uint32_t kLampTableHash = 0x5411E15C;
constexpr uint32_t kLampTable = 0x83B4F6C8;

bool LampTableFull(const uint8_t* base) {
  const uint32_t pool = be32(base, kLampTable);
  // +16 is the first free place; without one, +28 is set only for tables that can grow.
  return pool && be32(base, pool + 16) == 0xFFFFFFFF && be32(base, pool + 28) == 0;
}
}  // namespace

REX_EXTERN(__imp__sub_8352D180);
REX_HOOK_RAW(sub_8352D180) {
  const bool lamps = ctx.r4.u32 == kLampTableHash;
  __imp__sub_8352D180(ctx, base);
  if (!lamps) return;
  REXLOG_INFO("[guard] room for {} lamps, not {}", ctx.r3.u32 * 2, ctx.r3.u32);
  ctx.r3.u64 = ctx.r3.u32 * 2;
}

REX_EXTERN(__imp__sub_8259EE60);
REX_HOOK_RAW(sub_8259EE60) {
  if (!LampTableFull(base)) return __imp__sub_8259EE60(ctx, base);
  static std::atomic<int> logged{0};
  if (logged.fetch_add(1, std::memory_order_relaxed) < 4) REXLOG_WARN("[guard] no place for another lamp");
  base[ctx.r6.u32] = ctx.r7.u32 != 2;  // as it would have said
  ctx.r3.u64 = 0;
}

// Crash when a heist's next scene began (12-23, "read of guest 0x0000000C" in PLAYER_PED_ID): the
// game's general memory was used up. It is 87.5 MB, cut from one block of 368 MB with everything
// else, and with all add-on packs installed 2.6 MB of it are left in free roam. Where there is more
// memory than on the console the block is made larger at its front, and the general memory and the
// small one for file headers (1 MB, also full) begin there. The rest stays where it was.
namespace {
constexpr uint32_t kGameBlock = 0x17000000, kMoreMemory = 0x02000000, kHeaderMemory = 0x00400000;
constexpr uint32_t kGeneralHeap = 0x839E6BC8, kHeaderHeap = 0x839E4988;
uint32_t g_more_memory = 0;  // where the added part begins
}  // namespace

REX_EXTERN(__imp__sub_83216708);
REX_HOOK_RAW(sub_83216708) {  // physical memory, by size
  if (ctx.r3.u32 != kGameBlock || g_more_memory) return __imp__sub_83216708(ctx, base);
  const PPCContext asked = ctx;
  ctx.r3.u64 = kGameBlock + kMoreMemory;
  __imp__sub_83216708(ctx, base);
  if (const uint32_t at = ctx.r3.u32) {
    g_more_memory = at;
    ctx.r3.u64 = at + kMoreMemory;
    REXLOG_INFO("[guard] {} MB more for the game, at {:08X}", kMoreMemory >> 20, at);
    return;
  }
  ctx = asked;
  __imp__sub_83216708(ctx, base);
}

REX_EXTERN(__imp__sub_8321E1D8);
REX_HOOK_RAW(sub_8321E1D8) {  // makes a heap: r3 it, r4 its memory, r5 the size
  if (g_more_memory && ctx.r3.u32 == kGeneralHeap && ctx.r4.u32 == g_more_memory + kMoreMemory) {
    ctx.r4.u64 = g_more_memory + kHeaderMemory;
    ctx.r5.u64 = ctx.r5.u32 + kMoreMemory - kHeaderMemory;
  } else if (g_more_memory && ctx.r3.u32 == kHeaderHeap) {
    ctx.r4.u64 = g_more_memory;
    ctx.r5.u64 = kHeaderMemory;
  }
  __imp__sub_8321E1D8(ctx, base);
}

// The trees of boxes that things with many parts (cars above all) are looked up by come from one pool
// of 32000 blocks of 16 bytes. A job with a full crew far apart, each with the vehicles round them,
// uses it up: the game stops with a trap and writes to nowhere.
REX_EXTERN(__imp__sub_827D7348);
REX_HOOK_RAW(sub_827D7348) {  // r3: how many blocks
  if (g_more_memory && ctx.r3.u32 == 32000) ctx.r3.u64 = 96000;
  __imp__sub_827D7348(ctx, base);
}
