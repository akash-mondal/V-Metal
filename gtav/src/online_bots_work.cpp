// gtav - the player's own hands-on work in a job (drilling, hacking, burning a gate open, taking the
// money, keycards) when its animations are not on this device; see online_missing.cpp.
//
// The script begins the work, takes the controls and then waits for the animation, which would tell
// it how far the work is. Here the player gets something of the game's own to do with their hands,
// holds a button until it is done, and the script goes on where the animation would have left it. The
// hacking screen is there in every version of the game: hacks are the real thing, only the way to
// the screen is left out.

#include "online_bots_mission.h"

#include "online_missing.h"

namespace gtav::online::bots {

namespace {

enum class Work : uint8_t { kNone, kDrill, kThermite, kHack, kCash, kCards };

// The script's own places for it.
constexpr uint32_t kStage = 6159, kStageSince = 6343, kTimer = 7722;  // where the work is, since when
constexpr uint32_t kDrillBits = 5925, kCash = 5965, kCardBits = 19159, kCardStage = 114;
constexpr uint32_t kMinigame = 24, kNear = 8, kDone = 23;  // of the player's slot
constexpr uint32_t kFire = 208;                            // the right trigger, as a menu key
constexpr uint32_t kGetGameTimer = 0x82C87678, kIsControlPressed = 0x82CE3F60, kIsDisabledControlPressed = 0x82CE41B0;

struct {
  Work what = Work::kNone;
  uint32_t object = 0, since = 0, last = 0, next = 0;
  float done = 0;
} g_work;

uint32_t WorkBits(const Game& g, uint32_t object) { return g.Global(1618985 + 84 * object + 41); }

Work KindOf(const Mission& m, uint32_t object) {
  const uint32_t bits = WorkBits(m.g, object);
  if (bits >> 19 & 1) return Work::kDrill;
  if (bits >> 9 & 1) return Work::kThermite;
  if (bits >> 11 & 1) return Work::kCash;
  if (bits >> 1 & 1 || bits >> 10 & 1) return Work::kHack;
  return Work::kNone;
}

void Help(const Game& g, std::string_view text) {
  g.Call(0x82C80798 /* BEGIN_TEXT_COMMAND_DISPLAY_HELP */, {TextAt(g, "STRING")});
  g.Call(0x82C808F8 /* ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME */, {TextAt(g, text)});
  g.Call(0x82C807A8 /* END_TEXT_COMMAND_DISPLAY_HELP */, {0, 0, 0, uint32_t(-1)});
}

// How far it is, low in the middle of the screen.
void Bar(const Game& g, float done) {
  constexpr float kWide = 0.2f, kHigh = 0.014f, kX = 0.5f, kY = 0.86f;
  const auto rect = [&](float x, float width, float height, uint32_t r, uint32_t green, uint32_t b, uint32_t a) {
    g.Call(0x82CA0778 /* DRAW_RECT */, {F(x), F(kY), F(width), F(height), r, green, b, a});
  };
  rect(kX, kWide + 0.004f, kHigh + 0.007f, 0, 0, 0, 160);
  rect(kX, kWide, kHigh, 80, 80, 80, 140);
  done = std::clamp(done, 0.0f, 1.0f);
  if (done > 0) rect(kX - 0.5f * kWide * (1 - done), kWide * done, kHigh, 240, 240, 240, 230);
}

void Begin(const Mission& m, Work what, uint32_t object, uint32_t now) {
  const Game& g = m.g;
  g_work = {what, object, now, now, now, 0};
  const uint32_t own = g.Call(kPlayerPedId, {}), thing = m.Thing(m.Get(14014 + object));
  g.Call(kSetCurrentPedWeapon, {own, 0xA2719263 /* unarmed */, 1});
  g.Call(kClearPedTasks, {own});
  if (thing) g.Call(kSetEntityHeading, {own, F(HeadingOf(g.Coords(thing) - g.Coords(own)))});
  const char* pose = what == Work::kDrill || what == Work::kThermite ? "WORLD_HUMAN_WELDING"
                     : what == Work::kCash                           ? "PROP_HUMAN_BUM_BIN"
                                                                     : "PROP_HUMAN_PARKING_METER";
  g.Call(kTaskStartScenarioInPlace, {own, TextAt(g, pose), 0, 1});
  REXLOG_INFO("[online] own work {} with object {}, bits {:X}", int(what), object, WorkBits(g, object));
}

void Leave(const Game& g) {
  g.Call(kClearPedTasks, {g.Call(kPlayerPedId, {})});
  g_work = {};
}

bool Held(const Game& g) {
  return g.Call(kIsControlPressed, {2, kFire}) || g.Call(kIsDisabledControlPressed, {2, kFire});
}

// One bundle after the other goes into the bag; the host adds them up.
void TakeCash(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  constexpr uint32_t kTaken = 13256;  // of the host, by object
  const uint32_t all = std::clamp(m.Get(kCash + 4), 5u, 60u), taken = m.Get(kTaken + g_work.object), each = m.Get(kCash + 10);
  g_work.done = float(taken) / float(all);
  if (taken >= all) {
    m.Set(kCash + 11, m.Get(kCash + 11) | 1u << 3);  // all of it
    m.Set(kStage, 3);
    return Leave(g);
  }
  if (!Held(g) || now < g_work.next) return;
  g_work.next = now + 380;
  const uint32_t event[] = {104, 0, g_work.object, each, taken + 1, 1, 0};
  for (uint32_t i = 0; i < std::size(event); i++) wr(g.base, g.Scratch() + 4 * i, event[i]);
  g.Call(kTriggerScriptEvent, {1, g.Scratch(), uint32_t(std::size(event)), 1});
}

}  // namespace

void WorkTick(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  constexpr uint32_t kNobody = kNone;
  const bool cards = m.Get(kCardBits) & 1 && m.Slot(0, kCardStage) == 0;
  const uint32_t object = m.Slot(0, cards ? kNear : kMinigame);
  if (g_work.what == Work::kNone) {
    if (!missing::WorkAskedFor(now) || object >= 30) return;
    const Work what = cards ? Work::kCards : KindOf(m, object);
    if (what == Work::kNone) return;
    if (what == Work::kHack && m.Get(kStage) != 2 && m.Get(kStage) != 5) return;
    if (what != Work::kHack && what != Work::kCards && m.Get(kStage) > 2) return;
    Begin(m, what, object, now);
    return;
  }
  if (object != g_work.object || g.Dead(g.Call(kPlayerPedId, {}))) return Leave(g);  // given up
  const float step = float(std::min(now - g_work.last, 200u));
  g_work.last = now;
  switch (g_work.what) {
    case Work::kDrill:
      Help(g, "Hold ~INPUT_FRONTEND_RT~ to drill.");
      if (Held(g)) g_work.done += step / 25000;
      if (g_work.done < 1) break;
      m.Set(kDrillBits, m.Get(kDrillBits) | 1u << 1), m.Set(kStage, 8);
      return Leave(g);
    case Work::kThermite:  // the script burns it down by itself once the charge is there
      Help(g, "Hold ~INPUT_FRONTEND_RT~ to place the charge.");
      if (Held(g)) g_work.done += step / 6000;
      if (g_work.done < 1) break;
      m.Set(kStageSince, g.Call(kGetGameTimer, {})), m.Set(kStage, 6);
      return Leave(g);
    case Work::kHack:
      if (now - g_work.since < 2500) return;
      m.Set(kStageSince, g.Call(kGetGameTimer, {})), m.Set(kStage, 9);
      g_work = {};  // the pose stays, for as long as they look at the screen
      return;
    case Work::kCash:
      Help(g, "Hold ~INPUT_FRONTEND_RT~ to take the money.");
      TakeCash(m, now);
      if (g_work.what == Work::kNone) return;
      break;
    case Work::kCards:
      Help(g, "Hold ~INPUT_FRONTEND_RT~ to swipe the card.");
      if (Held(g)) g_work.done += step / 2500;
      if (g_work.done < 1) break;
      m.Slot(0, kDone, object), m.Slot(0, kCardStage, kNobody);
      m.Slot(0, Mission::kBits, m.Slot(0, Mission::kBits) & ~(1u << 24));
      m.Set(kCardBits, m.Get(kCardBits) & ~1u);
      g.Call(0x82CE8BE8 /* SET_PLAYER_CONTROL */, {0, 1, 0});
      return Leave(g);
    default: break;
  }
  Bar(g, g_work.done);
}

void ForgetWork() { g_work = {}; }

}  // namespace gtav::online::bots
