// gtav - GTA Online on this device alone (--xlive_local, a runtime setting).
//
// The runtime (xam_net.cpp, xam_user.cpp, xam_enum.cpp) tells the game it is signed in to Xbox Live
// and connected, and resolves the online service hosts to 127.0.0.1, where the app's own server
// answers. This file makes the game's side match: the service address and the checks a modded
// console's plugin patched for community servers of TU27 (title 545408A7, image 0x56374B99). The
// game code here is recompiled, so its patched instructions are reproduced by hooking the functions
// that hold them. Without --xlive_local nothing here changes the game.

#include "online_local.h"
#include "online_bots.h"
#include "online_missing.h"
#include "online_server.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

REXCVAR_DECLARE(bool, xlive_local);
REXCVAR_DECLARE(uint32_t, xlive_local_http_port);
REXCVAR_DEFINE_STRING(gtav_online_host, "ros.vmetal.local", "GTAV",
                      "With --xlive_local: the domain of the game's online services (its 'prod.' "
                      "hosts must resolve locally, see --xlive_local_hosts)");
REXCVAR_DEFINE_STRING(gtav_online_data, "", "GTAV",
                      "With --xlive_local: the folder of the app's own online services (empty = 'online' in the "
                      "user data folder)");

namespace {

uint32_t be32(const uint8_t* base, uint32_t addr) {
  const uint8_t* p = base + addr;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
void store_be32(uint8_t* base, uint32_t addr, uint32_t v) {
  uint8_t* p = base + addr;
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}

bool On() { return REXCVAR_GET(xlive_local); }

// A string in the image replaced by a shorter one, after checking the original is there.
bool PatchString(uint32_t addr, std::string_view expected, std::string_view text) {
  auto* memory = REX_KERNEL_MEMORY();
  char* p = memory->TranslateVirtual<char*>(addr);
  if (std::string_view(p, expected.size()) != expected || p[expected.size()] != 0) {
    REXLOG_WARN("[online] {:08X} does not hold \"{}\": another image, not patched", addr, expected);
    return false;
  }
  if (text.size() > expected.size()) {
    REXLOG_WARN("[online] \"{}\" is longer than \"{}\": not patched", text, expected);
    return false;
  }
  auto* heap = memory->LookupHeap(addr);
  const uint32_t page = addr & ~0xFFFu, end = (addr + uint32_t(expected.size()) + 0x1000) & ~0xFFFu;
  uint32_t old_protect = 0;
  if (!heap || !heap->Protect(page, end - page,
                              rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, &old_protect)) {
    REXLOG_WARN("[online] the image page at {:08X} could not be made writable", addr);
    return false;
  }
  std::memset(p, 0, expected.size());
  std::memcpy(p, text.data(), text.size());
  heap->Protect(page, end - page, old_protect);
  return true;
}

// Nobody waits for a place in a session of one, so nobody is sent out of it for standing still: the
// tunables that hold those limits (milliseconds) answer a time that never comes.
constexpr uint32_t kTunableInt = 0x82CF5020, kTunableIntHash = 0x82CF5200;  // (context, name, &value)
PPCFunc* g_tunable_int = nullptr;
PPCFunc* g_tunable_int_hash = nullptr;

constexpr uint32_t Joaat(std::string_view text) {
  uint32_t h = 0;
  for (char c : text) {
    h += uint8_t(c >= 'A' && c <= 'Z' ? c + 32 : c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  return h + (h << 15);
}

bool IdleKickLimit(uint8_t* base, uint32_t call, uint32_t name) {
  if (name != Joaat("IDLEKICK_WARNING1") && name != Joaat("IDLEKICK_WARNING2") &&
      name != Joaat("IDLEKICK_WARNING3") && name != Joaat("IDLEKICK_KICK"))
    return false;
  const uint32_t value = be32(base, be32(base, call + 8) + 8);
  if (!value) return false;
  store_be32(base, value, 1000000000);  // scripts double it for spectators
  store_be32(base, be32(base, call), 1);
  return true;
}

void TunableInt(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32, name = be32(base, be32(base, call + 8) + 4);
  if (name && IdleKickLimit(base, call, Joaat(reinterpret_cast<const char*>(base + name)))) return;
  g_tunable_int(ctx, base);
}

void TunableIntHash(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  if (IdleKickLimit(base, call, be32(base, be32(base, call + 8) + 4))) return;
  g_tunable_int_hash(ctx, base);
}

// Script commands are called through the function table, so an entry there replaces one.
bool Replace(uint32_t address, PPCFunc* by, PPCFunc*& original) {
  auto* functions = REX_KERNEL_STATE()->function_dispatcher();
  original = functions->GetFunction(address);
  if (!original) {
    REXLOG_WARN("[online] script command {:08X} not found in the function table", address);
    return false;
  }
  functions->SetFunction(address, by);
  return true;
}

// GET_EVER_HAD_BAD_PACK_ORDER. The title counts the add-on packs through, and with one of them not
// installed every later one is "out of order": it then sends the player back to story mode to start
// again, each time. The packs that are there have been put in their order at the start, which is all
// this is about.
PPCFunc* g_bad_pack_order = nullptr;
void BadPackOrder(PPCContext& ctx, uint8_t* base) { store_be32(base, be32(base, ctx.r3.u32), 0); }

// Scripts that start and end, and where.
PPCFunc *g_start_script = nullptr, *g_start_script_args = nullptr, *g_end_script = nullptr;
std::string ThisScript(PPCContext& ctx, uint8_t* base) {
  const uint32_t tls = be32(base, ctx.r13.u32), thread = tls ? be32(base, tls + 308) : 0;
  if (!thread) return "?";
  return fmt::format("{}:{} at {:X}", be32(base, thread + 4), reinterpret_cast<const char*>(base + thread + 0x68),
                     be32(base, thread + 16));
}
void LogStart(PPCContext& ctx, uint8_t* base, PPCFunc* original, uint32_t stack_argument) {
  const uint32_t call = ctx.r3.u32, name = be32(base, be32(base, call + 8)), at = be32(base, call);
  const uint32_t stack = be32(base, be32(base, call + 8) + 4 * stack_argument);
  const std::string text = name ? reinterpret_cast<const char*>(base + name) : "";
  original(ctx, base);
  REXLOG_INFO("[online] script start {} stack {} -> {} (by {})", text, stack, be32(base, at), ThisScript(ctx, base));
}
void StartScript(PPCContext& ctx, uint8_t* base) { LogStart(ctx, base, g_start_script, 1); }
void StartScriptArgs(PPCContext& ctx, uint8_t* base) { LogStart(ctx, base, g_start_script_args, 3); }
uint32_t g_ended_itself = 0;  // the thread that has just said it is done
void EndScript(PPCContext& ctx, uint8_t* base) {
  REXLOG_INFO("[online] script ends itself: {}", ThisScript(ctx, base));
  const uint32_t tls = be32(base, ctx.r13.u32);
  g_ended_itself = tls ? be32(base, tls + 308) : 0;
  gtav::online::bots::ScriptEnds(ctx, base, g_ended_itself);
  g_end_script(ctx, base);
}

}  // namespace

namespace gtav::online {

static void ReplaceCommands() {
  if (g_tunable_int) return;
  Replace(kTunableInt, TunableInt, g_tunable_int);
  Replace(kTunableIntHash, TunableIntHash, g_tunable_int_hash);
  Replace(0x82C8B5F0, BadPackOrder, g_bad_pack_order);
  Replace(0x83527850, StartScript, g_start_script), Replace(0x835278B8, StartScriptArgs, g_start_script_args);
  Replace(0x82CD51D8, EndScript, g_end_script);
}

void ApplyImagePatches() {
  if (!On()) return;
  ReplaceCommands();
  missing::Install();
  bots::Install();
  // The service URLs: "https://" + "prod." + domain + "/gta5/11/gameservices/...". Plain HTTP to
  // the local server (no TLS to answer), its own domain, and a user agent starting "gta ".
  bool ok = PatchString(0x820B93FC, "https://", "http://");
  std::string host = REXCVAR_GET(gtav_online_host);
  ok &= PatchString(0x820BB7FC, "ros.rockstargames.com", host);
  ok &= PatchString(0x820BB778, "ros ", "gta ");
  REXLOG_INFO("[online] local Xbox Live: services at prod.{} ({})", host, ok ? "patched" : "NOT all patched");
}

// The game keeps each job file it has loaded and never doubts it again: one that was being written when
// the app was closed makes that job "unavailable" for good. They come from this device anyway.
void ForgetDownloads(const std::filesystem::path& cache) {
  if (!On()) return;
  std::error_code e;
  for (const auto& file : std::filesystem::directory_iterator(cache, e))
    if (file.path().filename().string().starts_with("cloud_")) std::filesystem::remove(file.path(), e);
}

// The same port every time: the settings window saves it with the other settings, and the next start must
// not take it for a server outside the app.
constexpr uint16_t kOwnPort = 27380;
static bool g_own_server = false;

void SwitchOnIfInstalled(const std::filesystem::path& user) {
  std::error_code e;
  if (!On() && std::filesystem::exists(user / "online" / "Missions1.xml", e)) REXCVAR_SET(xlive_local, true);
}

void StartServer(const std::filesystem::path& user) {
  if (!On()) return;
  if (const uint32_t given = REXCVAR_GET(xlive_local_http_port); given && given != kOwnPort) return;
  server::Options options;
  options.port = kOwnPort;
  options.secret = std::string(REX_KERNEL_MEMORY()->TranslateVirtual<const char*>(0x82095310), 88);
  const std::string folder = REXCVAR_GET(gtav_online_data);
  options.data = folder.empty() ? user / "online" : std::filesystem::path(folder);
  // The pack with the most in it stands for all of them.
  std::error_code e;
  options.packs = std::filesystem::exists(
      user / "0000000000000000" / "545408A7" / "00000002" / "846E66C127140476D7794CDC7041842B5A0CF64454", e);
  uint16_t port = server::Start(options);
  if (!port) options.port = 0, port = server::Start(options);  // taken, by a second game for example
  g_own_server = port != 0;
  REXCVAR_SET(xlive_local_http_port, port);
  REXLOG_INFO("[online] own services: port {}, data in {}, add-on packs {}", port, options.data.string(),
              options.packs ? "installed" : "not installed");
}

void StopServer() {
  server::Stop();
  if (std::exchange(g_own_server, false)) REXCVAR_SET(xlive_local_http_port, 0);
}

}  // namespace gtav::online

// sub_82FDB4F8 fills a record the game sends with its online requests: +0x18 the size of a file of
// its own and +0x1C a hash. The servers of TU27's last days expected the values of the unmodified
// game; the plugin wrote them (0x022CC800, 0xF6D6AA59) in place of the computed ones.
// The engine's script machine. It drops a script that reaches past the end of an array, without a
// word, and a job that ends like that looks as if nothing had happened: so it is written down, with where.
REX_EXTERN(__imp__sub_83525E00);
REX_HOOK_RAW(sub_83525E00) {
  constexpr uint32_t kDead = 2;
  __imp__sub_83525E00(ctx, base);
  if (ctx.r3.u32 != kDead) return;
  const uint32_t tls = be32(base, ctx.r13.u32), thread = tls ? be32(base, tls + 308) : 0;
  if (thread && thread != std::exchange(g_ended_itself, 0u)) REXLOG_WARN("[online] script DROPPED by the engine: {}", ThisScript(ctx, base));
}

REX_EXTERN(__imp__sub_82FDB4F8);
REX_HOOK_RAW(sub_82FDB4F8) {
  const uint32_t record = ctx.r3.u32;
  __imp__sub_82FDB4F8(ctx, base);
  if (On() && record >= 0x10000) {
    store_be32(base, record + 0x18, 0x022CC800);
    store_be32(base, record + 0x1C, 0xF6D6AA59);
  }
}

// sub_83288788's sixth argument (r8, a bool) asks it to run a check on the script program it
// handles (the call through vtable +0x54 at 83288A48); the plugin skipped that check always.
REX_EXTERN(__imp__sub_83288788);
REX_HOOK_RAW(sub_83288788) {
  if (On()) ctx.r8.u64 = 0;
  __imp__sub_83288788(ctx, base);
}

// After loading the shared stats (sub_82CC8268) or a character's (sub_82CC83C0) the game compares the
// save's time with the one it keeps in the local profile. When the save is the older one, by less than
// four hours, it calls the load a "dirty read" and does not let the player in: the servers had not
// caught up yet. Here there is one copy of the save, and an older one only means that the app was
// closed between the two writes, so what was loaded is always right. Bits 0x80 and 0x40 of +384 hold
// the answers, +400 the character it is about.
REX_EXTERN(__imp__sub_82CC8268);
REX_HOOK_RAW(sub_82CC8268) {
  if (!On()) return __imp__sub_82CC8268(ctx, base);
  base[ctx.r3.u32 + 384] &= 0x7F;
  ctx.r3.u64 = 0;
}

REX_EXTERN(__imp__sub_82CC83C0);
REX_HOOK_RAW(sub_82CC83C0) {
  if (!On()) return __imp__sub_82CC83C0(ctx, base);
  base[ctx.r3.u32 + 384] &= 0xBF;
  store_be32(base, ctx.r3.u32 + 400, 0xFFFFFFFF);
  ctx.r3.u64 = 0;
}

// The tunables file (0x1a098062.json, 0x82094DA4) is requested by sub_83004948 with flags 0x8A3,
// which include "signed by Rockstar"; the local file is not, so it is requested with 3.
REX_EXTERN(__imp__sub_83004948);
REX_HOOK_RAW(sub_83004948) {
  if (On() && ctx.r4.u32 == 0x82094DA4 && ctx.r6.u32 == 0x8A3) ctx.r6.u64 = 3;
  const uint32_t name = ctx.r4.u32, flags = ctx.r6.u32;
  __imp__sub_83004948(ctx, base);
  if (On() && name >= 0x10000)  // which title files are asked for, and the request id
    REXLOG_WARN("[online] cloud request {} flags {:X} -> {}", reinterpret_cast<const char*>(base + name), flags,
                int32_t(ctx.r3.u32));
}

// sub_83336D88 formats the request descriptor "e=%d,t=%s,p=%s,v=%d": environment 1 (production)
// and version 27, as the plugin set them.
REX_EXTERN(__imp__sub_83336D88);
REX_HOOK_RAW(sub_83336D88) {
  if (On()) {
    ctx.r3.u64 = 1;
    ctx.r6.u64 = 27;
  }
  __imp__sub_83336D88(ctx, base);
}
