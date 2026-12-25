// gtav - what the game is asking the player to press, for the touch controls.
//
// A pad always has all of its buttons; a screen should show the ones that do something now. The
// game says which in four ways, all listened to here:
//  - the button list at the bottom of the screen (menus, lobbies, planning boards, pastimes): the
//    movies "..._instructional_buttons", told SET_DATA_SLOT(slot, icon, [icon], words);
//  - a help message naming inputs: "Press ~INPUT_CONTEXT~ to begin drilling.";
//  - the one prompt of the context script ("D-pad right to sit"), in the script globals;
//  - scripts reading an input.
// Nothing here changes what the game does: every call goes on to the game's own function.

#include "touch_prompts.h"

#include "native/touch_controls.h"

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <initializer_list>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

REXCVAR_DECLARE(bool, gtav_touch_controls);

namespace gtav::touch_prompts {
namespace {

uint32_t rd(const uint8_t* base, uint32_t at) {
  const uint8_t* p = base + at;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
void wr(uint8_t* base, uint32_t at, uint32_t v) {
  uint8_t* p = base + at;
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}
// The arguments of the script command being called.
uint32_t Arg(const PPCContext& ctx, const uint8_t* base, uint32_t i) { return rd(base, rd(base, ctx.r3.u32 + 8) + 4 * i); }
std::string_view Text(const uint8_t* base, uint32_t at) {
  return at ? std::string_view(reinterpret_cast<const char*>(base + at)) : std::string_view();
}

// A script command, called as a script would.
uint32_t Command(PPCContext& ctx, uint8_t* base, PPCFunc* handler, std::initializer_list<uint32_t> args) {
  const PPCContext saved = ctx;
  const uint32_t sp = (ctx.r1.u32 - 512) & ~15u, call = sp + 256, values = sp + 288, result = sp + 352;
  wr(base, call, result), wr(base, call + 4, uint32_t(args.size())), wr(base, call + 8, values), wr(base, result, 0);
  uint32_t i = 0;
  for (uint32_t a : args) wr(base, values + 4 * i++, a);
  ctx.r1.u64 = sp, ctx.r3.u64 = call;
  handler(ctx, base);
  const uint32_t answer = rd(base, result);
  ctx = saved;
  return answer;
}

uint32_t NowMs() {
  return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void Copy(char* to, size_t size, const std::string& text) {
  size_t n = std::min(text.size(), size - 1);
  while (n && n < text.size() && (uint8_t(text[n]) & 0xC0) == 0x80) n--;  // no half letters
  std::memcpy(to, text.data(), n);
  to[n] = 0;
}
PGPrompt Prompt(int32_t icon, int32_t icon2, const std::string& text) {
  PGPrompt p{};
  p.icon = icon, p.icon2 = icon2;
  Copy(p.text, sizeof(p.text), text);
  return p;
}

// --- The button lists -----------------------------------------------------------------------------

// A call into a movie is put together in one of a few records before it goes off: the movie's
// number, the method's name, and up to 20 values of 16 bytes, the kind of each 8 bytes in.
constexpr uint32_t kCalls = 0x839F4988, kCallSize = 392, kCallValues = 56, kCallCount = 376;
constexpr uint32_t kCallKeepsOwn = 0x839F66F8, kThreadKind = 316;
enum ValueKind : uint32_t { kNumber = 1, kText = 3 };

constexpr uint32_t kMovies = 0x839F7F10, kMovieSize = 432, kMovieName = 136;  // {array, u16 count}
constexpr uint32_t kScriptMovies = 0x83B53200, kScriptMovieSize = 64;         // a script's number -> the movie's

struct ButtonList {
  uint32_t movie = 0;
  bool script = false;  // drawn by a script, else by the game's own menus
  std::map<int32_t, PGPrompt> slots;
  uint32_t seen = 0;     // when a script last drew it, or the menu last changed it
  // A list with a clock is emptied and filled again every second. The screen reads at any time, and
  // half a list would take a button from under a finger: the new one counts once it is complete.
  std::map<int32_t, PGPrompt> next;
  uint32_t cleared = 0;  // since when it is being filled again, 0 = it is complete
  void Complete() {
    slots = std::move(next);
    next.clear();
    cleared = 0;
  }
};
std::mutex g_mutex;
std::vector<ButtonList> g_lists;     // under g_mutex, as the two below
std::vector<PGPrompt> g_help_prompts;
PGWork g_work{};

// The record the calling thread is filling in, as the game's own functions pick it.
uint32_t CurrentCall(const PPCContext& ctx, const uint8_t* base) {
  const uint32_t kind = rd(base, rd(base, ctx.r13.u32) + kThreadKind);
  const uint32_t i = kind & 1 ? (base[kCallKeepsOwn] ? 2 : 0) : (base[kCallKeepsOwn + (kind & 2 ? 1 : 2)] ? 3 : 1);
  return kCalls + kCallSize * i;
}

std::string WithoutTags(std::string_view text) {
  std::string out;
  bool tag = false;
  for (const char c : text) {
    if (c == '<') tag = true;
    if (!tag) out += c;
    if (c == '>') tag = false;
  }
  return out;
}

// Is this movie, now, a list of buttons? Numbers go from one movie to the next.
enum class Kind { kOther, kScript, kMenu };
Kind KindOf(const uint8_t* base, uint32_t movie) {
  if (movie >= rd(base, kMovies + 4) >> 16) return Kind::kOther;
  const std::string_view name = Text(base, rd(base, kMovies) + kMovieSize * movie + kMovieName);
  constexpr std::string_view kSuffix = "instructional_buttons";
  if (name.size() < kSuffix.size() || !std::equal(kSuffix.begin(), kSuffix.end(), name.end() - kSuffix.size(),
                                                  [](char a, char b) { return a == (b >= 'A' && b <= 'Z' ? b + 32 : b); }))
    return Kind::kOther;
  return name.size() == kSuffix.size() ? Kind::kScript : Kind::kMenu;
}

void OnMovieCall(const PPCContext& ctx, const uint8_t* base) {
  const uint32_t call = CurrentCall(ctx, base);
  const std::string_view method = Text(base, call + 2);
  const bool clear = method == "CLEAR_ALL", done = method == "DRAW_INSTRUCTIONAL_BUTTONS";
  if (!clear && !done && method != "SET_DATA_SLOT") return;
  const uint32_t movie = base[call];
  const Kind kind_now = KindOf(base, movie);
  if (kind_now == Kind::kOther) return;

  std::lock_guard lock(g_mutex);
  auto list = std::find_if(g_lists.begin(), g_lists.end(), [&](const ButtonList& l) { return l.movie == movie; });
  if (list == g_lists.end()) list = g_lists.insert(g_lists.end(), ButtonList{movie, false, {}, 0, {}, 0});
  list->script = kind_now == Kind::kScript;
  if (!list->script) list->seen = NowMs();
  if (clear) {
    list->next.clear();
    list->cleared = std::max(NowMs(), 1u);
    return;
  }
  if (done) {
    if (list->cleared) list->Complete();
    return;
  }
  int32_t slot = -1, icons[2] = {-1, -1}, given = 0;
  std::string text;
  for (uint32_t i = 0; i < std::min<uint32_t>(base[call + kCallCount], 20); i++) {
    const uint32_t value = call + kCallValues + 16 * i, kind = rd(base, value + 8);
    if (kind == kNumber) {
      const int32_t n = int32_t(std::bit_cast<double>(uint64_t(rd(base, value)) << 32 | rd(base, value + 4)));
      if (slot < 0) slot = n;
      else if (given < 2 && text.empty()) icons[given++] = n;
    } else if (kind == kText && text.empty()) {
      const uint32_t object = rd(base, value);
      if (object) text = WithoutTags(Text(base, rd(base, object)));
    }
  }
  if (slot >= 0 && slot < 32) (list->cleared ? list->next : list->slots)[slot] = Prompt(icons[0], icons[1], text);
}

// --- The script commands listened to ---------------------------------------------------------------

enum Listen : int {
  kDrawMovie, kDrawFullscreen, kDrawMasked,
  kTextInt, kTextLabel, kTextLiteral, kTextTime,
  kBeginHelp, kEndHelp, kHelpThisFrame,
  kPressed, kNormal, kValue, kUnbound, kDisabledPressed, kDisabledNormal, kDisabledUnbound, kReleased,
  kJustPressed, kJustReleased, kDisabledJustPressed, kDisabledJustReleased,
  kListenCount
};
constexpr uint32_t kAddresses[kListenCount] = {
    0x82CA0F60, 0x82CA0FB0, 0x82CA0FD0,
    0x82C808A8, 0x82C808C8, 0x82C808F8, 0x82C80908,
    0x82C80798, 0x82C807A8, 0x82C82860,
    0x82CE3F60, 0x82CE40C0, 0x82CE4080, 0x82CE4138, 0x82CE41B0, 0x82CE4288, 0x82CE42C8, 0x82CE3FA8,
    0x82CE3FF0, 0x82CE4038, 0x82CE41F8, 0x82CE4240,
};
PPCFunc* g_original[kListenCount] = {};
std::atomic<bool> g_listening{false};

constexpr uint32_t kGetLabelText = 0x82C80A38, kGetButtonIcon = 0x82CF9BA0, kGetButtonGroupIcon = 0x82D1C290;
PPCFunc *g_get_label_text = nullptr, *g_get_icon = nullptr, *g_get_group_icon = nullptr;

// When each input was last read; the clock is only as fine as Update's calls.
constexpr int kInputs = 264;
std::atomic<uint32_t> g_clock{1};
std::array<std::atomic<uint32_t>, kInputs> g_held_read{}, g_read{};

// A help message: its label's text, and what the script puts into the gaps.
struct {
  std::string text;
  std::vector<std::string> parts;
  bool open = false, mask = false;
} g_writing;
std::string g_help;         // the last one shown, input names kept
bool g_help_mask = false;  // it is about putting on or taking off a mask

std::string LabelText(PPCContext& ctx, uint8_t* base, uint32_t label) {
  if (!label || !g_get_label_text) return {};
  const std::string text(Text(base, Command(ctx, base, g_get_label_text, {label})));
  return text == "NULL" ? std::string() : text;
}

// "~1~" and "~a~" take the parts in turn; the rest of the ~ marks are colours and the like, except
// input names, which stay.
std::string Compose(const std::string& text, const std::vector<std::string>& parts) {
  std::string out;
  size_t part = 0;
  for (size_t i = 0; i < text.size(); i++) {
    if (text[i] != '~') {
      out += text[i];
      continue;
    }
    const size_t end = text.find('~', i + 1);
    if (end == std::string::npos) break;
    const std::string mark = text.substr(i + 1, end - i - 1);
    if (mark == "1" || mark == "a") {
      if (part < parts.size()) out += parts[part++];
    } else if (mark == "n") {
      out += ' ';
    } else if (mark.starts_with("INPUT")) {
      out += '~' + mark + '~';
    }
    i = end;
  }
  return out;
}

void On(int what, PPCContext& ctx, uint8_t* base) {
  if (what >= kPressed) {  // reading an input: (pad, input)
    const uint32_t id = Arg(ctx, base, 1), now = g_clock.load(std::memory_order_relaxed);
    if (id < kInputs) {
      g_read[id].store(now, std::memory_order_relaxed);
      if (what < kReleased) g_held_read[id].store(now, std::memory_order_relaxed);
    }
    g_original[what](ctx, base);
    return;
  }
  switch (what) {
    case kDrawMovie:
    case kDrawFullscreen:
    case kDrawMasked:
      for (const uint32_t i : {0u, 1u}) {
        const uint32_t number = i == 0 || what == kDrawMasked ? Arg(ctx, base, i) : 0;
        if (number - 1 >= 10) continue;
        const uint32_t movie = rd(base, kScriptMovies + kScriptMovieSize * (number - 1));
        std::lock_guard lock(g_mutex);
        for (ButtonList& list : g_lists)
          if (list.movie == movie && list.script) list.seen = KindOf(base, movie) == Kind::kScript ? NowMs() : 0;
      }
      break;
    case kTextInt:
      if (g_writing.open) g_writing.parts.push_back(std::to_string(int32_t(Arg(ctx, base, 0))));
      break;
    case kTextLabel:
      if (g_writing.open) g_writing.parts.push_back(LabelText(ctx, base, Arg(ctx, base, 0)));
      break;
    case kTextLiteral:
      if (g_writing.open) g_writing.parts.emplace_back(Text(base, Arg(ctx, base, 0)));
      break;
    case kTextTime:
      if (g_writing.open) {
        const uint32_t seconds = Arg(ctx, base, 0) / 1000;
        g_writing.parts.push_back(fmt::format("{}:{:02}", seconds / 60, seconds % 60));
      }
      break;
    case kBeginHelp:
      g_writing = {LabelText(ctx, base, Arg(ctx, base, 0)), {}, true};
      g_writing.mask = Text(base, Arg(ctx, base, 0)).starts_with("HQE_MASK");
      break;
    case kEndHelp:
      g_help = Compose(g_writing.text, g_writing.parts);
      g_help_mask = g_writing.mask;
      g_writing.open = false;
      break;
    case kHelpThisFrame:
      g_help = Compose(LabelText(ctx, base, Arg(ctx, base, 0)), {});
      g_help_mask = false;
      break;
    default: break;
  }
  g_original[what](ctx, base);
}
template <int I>
void Listener(PPCContext& ctx, uint8_t* base) {
  On(I, ctx, base);
}
template <size_t... I>
void InstallAll(std::index_sequence<I...>) {
  auto* functions = REX_KERNEL_STATE()->function_dispatcher();
  const auto one = [&](int i, PPCFunc* by) {
    g_original[i] = functions->GetFunction(kAddresses[i]);
    if (g_original[i]) functions->SetFunction(kAddresses[i], by);
    else REXLOG_WARN("[touch] script command {:08X} not found in the function table", kAddresses[i]);
  };
  (one(int(I), Listener<int(I)>), ...);
  g_get_label_text = functions->GetFunction(kGetLabelText);
  g_get_icon = functions->GetFunction(kGetButtonIcon);
  g_get_group_icon = functions->GetFunction(kGetButtonGroupIcon);
}

// --- Inputs by name -------------------------------------------------------------------------------

constexpr uint32_t kInputNames = 0x8391C2C0, kGroupNames = 0x8391D018;  // tables of texts
constexpr int kGroups = 24;

// "Press ~INPUT_CONTEXT~ to begin drilling." says "Begin drilling" on the button itself.
std::string ShortFor(const std::string& help, size_t after) {
  if (help.compare(after, 4, " to ") != 0) return {};
  after += 4;
  std::string text = help.substr(after, help.find_first_of(".,~(", after) - after);
  while (!text.empty() && text.back() == ' ') text.pop_back();
  if (text.empty() || text.size() > 28) return {};
  if (text[0] >= 'a' && text[0] <= 'z') text[0] = char(text[0] - 32);
  return text;
}

// The inputs a help message names, with the pictures the game draws for them.
std::vector<PGPrompt> PromptsIn(PPCContext& ctx, uint8_t* base, const std::string& help, std::vector<int>* inputs) {
  static std::unordered_map<std::string, int> ids;
  if (ids.empty()) {
    for (int i = 0; i < kInputs; i++) ids.emplace(std::string(Text(base, rd(base, kInputNames + 4 * i))), i);
    for (int i = 0; i < kGroups; i++) ids.emplace(std::string(Text(base, rd(base, kGroupNames + 4 * i))), 1000 + i);
  }
  std::vector<PGPrompt> named;
  for (size_t at = 0; (at = help.find('~', at)) != std::string::npos;) {
    const size_t end = help.find('~', at + 1);
    if (end == std::string::npos) break;
    const auto it = ids.find(help.substr(at + 1, end - at - 1));
    if (it != ids.end()) {
      const bool group = it->second >= 1000;
      if (!group && inputs) inputs->push_back(it->second);
      PPCFunc* ask = group ? g_get_group_icon : g_get_icon;
      const int32_t icon = ask ? int32_t(Command(ctx, base, ask, {2, uint32_t(it->second % 1000), 1})) : -1;
      if (icon >= 0 && std::none_of(named.begin(), named.end(), [&](const PGPrompt& p) { return p.icon == icon; }))
        named.push_back(Prompt(icon, -1, ShortFor(help, end + 1)));
    }
    at = end + 1;
  }
  return named;
}

// The context script's prompt: G31137 is the one on screen, its label at G(31027 + 18 * it).
uint32_t GlobalAt(const uint8_t* base, uint32_t index) {
  const uint32_t block = rd(base, 0x83DDD930 + 4 * (index >> 18));
  return block ? block + 4 * (index & 0x3FFFF) : 0;
}
std::string ContextPrompt(PPCContext& ctx, uint8_t* base, bool* shown) {
  const uint32_t at = GlobalAt(base, 31137);
  const uint32_t i = at ? rd(base, at) : uint32_t(-1);
  *shown = i < 6;
  return *shown ? Compose(LabelText(ctx, base, GlobalAt(base, 31027 + 18 * i)), {}) : std::string();
}

}  // namespace

void Install() {
  if (g_original[0] || !(REXCVAR_GET(gtav_touch_controls) || native::touch::GameStateWanted())) return;
  InstallAll(std::make_index_sequence<kListenCount>{});
  g_listening = true;
}

uint32_t SinceRead(int id, bool any) {
  if (id < 0 || id >= kInputs) return uint32_t(-1);
  const uint32_t at = (any ? g_read : g_held_read)[id].load(std::memory_order_relaxed);
  return at ? NowMs() - at : uint32_t(-1);
}

std::vector<PGPrompt> Buttons(bool pause_menu) {
  std::lock_guard lock(g_mutex);
  const uint32_t now = NowMs();  // only now: nothing in the lists may be younger
  const ButtonList* shown = nullptr;
  for (ButtonList& list : g_lists)
    if (list.cleared && now - list.cleared > 100) list.Complete();  // emptied for good, or never said to be done
  for (const ButtonList& list : g_lists)
    if (!list.slots.empty() && (list.script ? now - list.seen < 250 : pause_menu) && (!shown || list.seen > shown->seen)) shown = &list;
  std::vector<PGPrompt> out;
  if (shown)
    for (const auto& [slot, prompt] : shown->slots) out.push_back(prompt);
  return out;
}

std::string Lists() {
  std::lock_guard lock(g_mutex);
  std::string text = fmt::format("listening {}", g_listening.load());
  for (const ButtonList& list : g_lists)
    text += fmt::format(" | movie {} {} slots {} seen {} ms ago", list.movie, list.script ? "script" : "menu", list.slots.size(), int32_t(NowMs() - list.seen));
  return text;
}

std::vector<PGPrompt> HelpButtons() {
  std::lock_guard lock(g_mutex);
  return g_help_prompts;
}

PGWork Work() {
  std::lock_guard lock(g_mutex);
  return g_work;
}

// Whether the player can climb to or from the gun of the vehicle now, and the picture of the button
// for it (the game's own answer, so it is right for every vehicle). Asked four times a second.
static int32_t SeatIcon(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  static PPCFunc* can = REX_KERNEL_STATE()->function_dispatcher()->GetFunction(0x82D1CDB0);  // CAN_PED_SHUFFLE_TO_OR_FROM_TURRET_SEAT
  static uint32_t asked = 0;
  static int32_t icon = 0;
  constexpr uint32_t kShuffle = 97;  // INPUT_VEH_SHUFFLE
  constexpr int32_t kA = 30;         // when the game has no picture for it
  if (!can || !g_get_icon || !ped) return 0;
  if (const uint32_t now = NowMs(); now - asked >= 250) {
    asked = now;
    const uint32_t seat = ((ctx.r1.u32 - 512) & ~15u) + 368;  // room for its answer, past what Command uses
    wr(base, seat, 0);
    const int32_t before = icon;
    icon = 0;
    if (Command(ctx, base, can, {ped, seat}) & 0xFF) {
      const int32_t picture = int32_t(Command(ctx, base, g_get_icon, {2, kShuffle, 1}));
      icon = picture > 0 ? picture : kA;
    }
    if (icon != before) REXLOG_INFO("[touch] seat change {}, button picture {}", icon ? "possible" : "over", icon);
  }
  return icon;
}

void Update(PPCContext& ctx, uint8_t* base, bool help, int parachute, PGControlHints* hints, uint32_t ped) {
  g_clock.store(std::max(NowMs(), 1u), std::memory_order_relaxed);
  if (!g_listening) return;

  static std::string last_help, last_prompt;
  static std::vector<PGPrompt> named, prompted;
  static std::vector<int> inputs;
  if (g_help != last_help) {
    last_help = g_help;
    inputs.clear();
    named = PromptsIn(ctx, base, g_help, &inputs);
    if (g_help_mask)
      for (PGPrompt& p : named) p.icon2 = PGPictureMask;
  }
  bool context = false;
  const std::string prompt = ContextPrompt(ctx, base, &context);
  if (prompt != last_prompt) last_prompt = prompt, prompted = PromptsIn(ctx, base, prompt, nullptr);

  const auto asked = [&](int id) { return help && std::find(inputs.begin(), inputs.end(), id) != inputs.end(); };
  constexpr int kContext = 51, kDetonate = 47, kVehicleExit = 70, kEnter = 23, kPadRight = 205, kScriptInputs = 188;
  hints->contextPrompt = context;
  hints->helpContext = asked(kContext) || asked(kPadRight);
  hints->helpDetonate = asked(kDetonate);
  hints->helpExit = asked(kVehicleExit) || asked(kEnter);
  hints->seatIcon = hints->vehicleModel ? SeatIcon(ctx, base, ped) : 0;
  hints->helpInputs = 0;
  for (int i = 0; i < 18; i++)
    if (asked(kScriptInputs + i)) hints->helpInputs |= 1u << i;

  std::vector<PGPrompt> all = context ? prompted : std::vector<PGPrompt>();
  if (help)
    for (const PGPrompt& p : named)
      if (std::none_of(all.begin(), all.end(), [&](const PGPrompt& q) { return q.icon == p.icon; })) all.push_back(p);
  const PGWork work = ReadWork(base, parachute);
  std::lock_guard lock(g_mutex);
  g_help_prompts = std::move(all);
  g_work = work;
}

}  // namespace gtav::touch_prompts

// Sends the call that was put together to its movie.
REX_EXTERN(__imp__sub_82281358);
REX_HOOK_RAW(sub_82281358) {
  if (gtav::touch_prompts::g_listening.load(std::memory_order_relaxed)) gtav::touch_prompts::OnMovieCall(ctx, base);
  __imp__sub_82281358(ctx, base);
}
