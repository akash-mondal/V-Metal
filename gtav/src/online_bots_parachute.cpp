// gtav - computer players in parachuting jobs (fm_bj_race_controler); see online_bots.cpp.
//
// The script is the one of the races with its data elsewhere: S4778 is what the host decides, S5705
// the array of participants. Everyone jumps out of a helicopter of their own (once: off a building
// site), falls and glides through hoops, and lands on a target. The nearer to the middle, the more
// points; who lands beside the target has none.
//
// The game's own hand steers a computer player only towards a target, and never pulls one line alone: too
// slow a turn for these courses. So they get what a person has: a stick and two lines, pulled as fast as
// hands do it, through the two functions the game runs for a person's controller. Where that brings them
// is the game's own flying. Nobody is moved: who hangs somewhere at last has jumped for nothing.

#include "online_bots_game.h"

namespace gtav::online::bots {

namespace {

constexpr uint32_t kSlots = 5706, kSlotSize = 125;
constexpr uint32_t kState = 4994, kFlags = 4992, kJoined = 4907, kGridMethod = 4933, kCheckpoints = 4945, kStartTime = 4988, kGridSlot = 5017;
constexpr uint32_t kHelicopter = 0x9D0450CA, kPilot = 0xF63DE8E1;
constexpr uint32_t kTaskParachute = 0x82D2FDF0, kSetParachuteTarget = 0x82D3CBC8, kForceOpen = 0x82D0CB78, kGetParachuteState = 0x82D0CD48,
                   kSetEntityVelocity = 0x82C9C2A0, kTaskLeaveAnyVehicle = 0x82D3D3C0, kTaskPlayAnim = 0x82D3D070, kRequestAnimDict = 0x82CF0DE0,
                   kHasAnimDictLoaded = 0x82CF0DF0, kSetEntityProofs = 0x82C9C1A8, kSetHeliTurbulence = 0x82D4EF68, kSetParachuteTint = 0x82D0CDC8,
                   kIsPedRagdoll = 0x82D0F2F8;
constexpr uint32_t kJumpsOut = 4096;  // without it a computer player waits for the helicopter to land
enum Stage { kWaiting = 1, kPreStart = 2, kJumping = 3, kLanded = 4, kLeaderboard = 7, kLeaving = 12 };
enum Chute : int { kNoChute = -1, kFreeFall = 0, kOpening = 1, kOpen = 2, kTouchDown = 3 };

struct Jump : View {
  uint32_t Slot(uint32_t player, uint32_t field) const { return Get(kSlots + kSlotSize * player + field); }
  void Slot(uint32_t player, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * player + field, v); }
  bool Flag(int bit) const { return Get(kFlags) >> bit & 1; }
  bool OnFoot() const { return g.Global(1592438) >> 17 & 1; }
  uint32_t Hoops() const { return std::clamp(Get(kCheckpoints), 1u, 70u) - 1; }
  Vec Place(uint32_t i) const { return g.GlobalVec(1614574 + 3 * std::min(i, Hoops())); }  // the last one is the target
  Vec Target() const { return Place(Hoops()); }
  int Points(float off) const {  // for a hoop or the target
    const int ring = off <= 8 ? 0 : off <= 14 ? 1 : off <= 24 ? 2 : 3;
    static constexpr int kUsual[] = {5, 3, 1};
    if (ring > 2) return 0;
    const int points = int(g.Global(266983 + uint32_t(ring)));
    return points > 0 && points < 1000 ? points : kUsual[ring];
  }
};

struct Jumper {
  enum Step { kReady, kPushing, kLeavingSeat, kFalling, kUnderCanopy, kDown } step = kReady;
  uint32_t step_at = 0, jump_at = 0, asked_at = 0;
  uint32_t helicopter = 0, pilot = 0;
  Vec start, was;
  float heading = 0, nearest = 1e9f;
  std::vector<Vec> aims;    // where they mean to pass each hoop, and to land
  uint32_t open_at = 0;     // the leg to begin under the canopy
  int points = 0;
  Vec held_at;              // where they were at held_since
  uint32_t held_since = 0;
  bool woken = false;
  uint32_t still_since = 0, short_since = 0;
  uint32_t looked_at = 0;   // when they last looked for walls ahead
  float detour = 0;         // radians they turn away from the straight way to pass one
  bool lift = false;        // a roof ahead that the flattest glide clears
  int lifts = 0;
  float above = 1000;       // the ground
  // What their hands do: the stick (right and back are positive) and the two lines, 0 .. 1.
  float x = 0, y = 0, left = 0, right = 0;
  float facing = 0, turning = 0;  // radians, and radians a second to the left
  float circle = 0;         // too high for the straight way: round and round, 1 to the right
  uint32_t steered_at = 0;
  bool own_hand = false;    // the game's, when the lines cannot be reached
  float most_turn = 0, most_sink = 0, least_sink = 99;
  std::string log;          // what became of each hoop
};
std::array<Jumper, kMaxPlayers> g_jumpers;

Vec Unit(const Vec& v) {
  const float length = Distance(v, {});
  return length > 0.001f ? v * (1.0f / length) : Vec{0, 0, -1};
}

float ToSegment(const Vec& p, const Vec& a, const Vec& b) {
  const Vec d = b - a, w = p - a;
  const float length2 = d.x * d.x + d.y * d.y + d.z * d.z;
  const float t = length2 > 0 ? std::clamp((w.x * d.x + w.y * d.y + w.z * d.z) / length2, 0.0f, 1.0f) : 0.0f;
  return Distance(p, a + d * t);
}

// ---- the stick and the lines ----

constexpr uint32_t kPedByHandle = 0x8352A738, kRunningTask = 0x82635AD0, kChuteTask = 317;
constexpr uint32_t kLeanStick = 0x82AF2478;  // task, stick: free fall
constexpr uint32_t kPullLines = 0x82B4CCD8;  // task, stick, left line, right line, three more buttons
constexpr uint32_t kTuning = 0x83B78E44;     // how far and how fast, from the game's files
enum TaskStage : uint32_t { kTaskFalls = 6, kTaskGlides = 8 };

// One of the game's own functions, not a script command.
uint32_t Guest(const Game& g, uint32_t function, uint32_t r3, uint32_t r4, float f1 = 0, float f2 = 0) {
  static std::unordered_map<uint32_t, PPCFunc*> functions;
  PPCFunc*& fn = functions[function];
  if (!fn) fn = REX_KERNEL_STATE()->function_dispatcher()->GetFunction(function);
  if (!fn) return 0;
  const PPCContext saved = g.ctx;
  g.ctx.r1.u32 = (g.ctx.r1.u32 - 768) & ~15u;
  g.ctx.r3.u64 = r3, g.ctx.r4.u64 = r4;
  g.ctx.r5.u64 = g.ctx.r6.u64 = g.ctx.r7.u64 = g.ctx.r8.u64 = g.ctx.r9.u64 = 0;
  g.ctx.f1.f64 = f1, g.ctx.f2.f64 = f2;
  fn(g.ctx, g.base);
  const uint32_t r = g.ctx.r3.u32;
  g.ctx = saved;
  return r;
}

// What the game keeps of a jump, or 0 when they are not at that stage of it.
uint32_t ChuteTask(const Game& g, uint32_t ped, uint32_t stage) {
  const uint32_t body = Guest(g, kPedByHandle, ped, 0), mind = body ? rd(g.base, body + 3020) : 0;
  const uint32_t task = mind ? Guest(g, kRunningTask, mind, kChuteTask) : 0;
  if (!task || rd(g.base, task + 8) != body || (rd(g.base, task + 28) >> 8 & 0xFF) != stage) return 0;
  const float rate = AsFloat(rd(g.base, kTuning + (stage == kTaskFalls ? 12u : 28u)));
  return rate > 0.001f && rate < 1000.0f ? task : 0;
}

float Wrap(float angle) { return std::remainder(angle, 6.2831853f); }

// How far the hands get in one go hangs on the length of the step, which is nothing while the scripts run.
constexpr uint32_t kStep = 0x83DDFD50;  // float, seconds; the game sets it while the bodies are moved
template <typename Hands>
void Pull(const Game& g, float seconds, Hands&& hands) {
  const uint32_t step = rd(g.base, kStep);
  wr(g.base, kStep, F(std::min(seconds, 0.1f)));
  hands();
  wr(g.base, kStep, step);
}

void Facing(const Game& g, uint32_t body, Jumper& me, float seconds) {
  const float now = Wrap((AsFloat(g.Call(kGetEntityHeading, {body})) + 90.0f) * 0.01745329f);
  const float rate = Wrap(now - me.facing) / std::max(seconds, 0.004f);
  me.turning += (std::clamp(rate, -4.0f, 4.0f) - me.turning) * std::min(1.0f, 6.0f * seconds);
  me.facing = now;
  me.most_turn = std::max(me.most_turn, std::fabs(me.turning));
}

// Hands take their time.
void Hold(Jumper& me, const Bot& bot, float x, float y, float left, float right, float seconds) {
  const float most = (2.5f + 3.0f * bot.skill) * seconds;
  const auto to = [&](float& now, float want) { now += std::clamp(want - now, -most, most); };
  to(me.x, x), to(me.y, y), to(me.left, left), to(me.right, right);
}

// Free fall: turned by leaning, driven ahead best with the stick half forward.
bool Lean(const Game& g, const Bot& bot, Jumper& me, const Vec& at, const Vec& v, const Vec& aim, float seconds) {
  const uint32_t task = ChuteTask(g, bot.ped, kTaskFalls);
  if (!task) return false;
  Facing(g, bot.ped, me, seconds);
  const float left = std::max(0.8f, (at.z - aim.z) / std::max(25.0f, -v.z));  // seconds
  Vec want{(aim.x - at.x) / left, (aim.y - at.y) / left, 0};
  if (const float size = std::hypot(want.x, want.y); size > 45.0f) want = want * (45.0f / size);
  const Vec push{1.35f * want.x - v.x, 1.35f * want.y - v.y, 0};  // the air brakes all the time
  const float size = std::hypot(push.x, push.y), turn = size > 2.0f ? Wrap(std::atan2(push.y, push.x) - me.facing) : 0.0f;
  const float x = size > 2.0f ? std::clamp(-(turn - 0.3f * me.turning) / 0.6f, -1.0f, 1.0f) : 0.0f;
  Hold(me, bot, x, -0.5f * std::min(1.0f, size / 14.0f) * std::max(0.0f, std::cos(turn)), 0, 0, seconds);
  wr(g.base, g.Scratch(), F(me.x)), wr(g.base, g.Scratch() + 4, F(me.y));
  Pull(g, seconds, [&] { Guest(g, kLeanStick, task, g.Scratch()); });
  return true;
}

// Under the canopy. Forward it dives, back it glides far; one line turns it hard, both brake it.
bool Steer(const Game& g, const Bot& bot, Jumper& me, const Vec& at, const Vec& v, const Vec& aim, bool last, float seconds) {
  const uint32_t task = ChuteTask(g, bot.ped, kTaskGlides);
  if (!task) return false;
  const uint32_t canopy = g.Call(kGetEntityAttachedTo, {bot.ped});
  Facing(g, canopy ? canopy : bot.ped, me, seconds);
  const Vec way = aim - at;
  const float flat = std::hypot(way.x, way.y), drop = -way.z, fast = std::hypot(v.x, v.y);
  const float to = std::atan2(way.y, way.x) + me.detour, turn = Wrap(to - me.facing);
  // How much steeper they have to come down than they do.
  const float need = std::atan2(drop, std::max(flat, 1.0f)), steeper = need - std::atan2(-v.z, std::max(fast, 1.0f));
  const float low = last ? 16.0f : 40.0f;
  if (me.circle) {
    if (need < 0.8f || drop < 0.6f * low) me.circle = 0;
  } else if (need > (last ? 0.95f : 1.08f) && drop > low && !me.detour) {
    me.circle = turn < 0 ? 1.0f : -1.0f;
  }
  float x, y, line, both = 0;
  if (me.circle) {
    x = me.circle, y = drop > 60.0f ? -1.0f : -0.4f, line = 1;
  } else {
    // Where they look and where they drift.
    const float off = std::fabs(turn) > 1.5f || fast < 3.0f ? turn : 0.65f * turn + 0.35f * Wrap(to - std::atan2(v.y, v.x));
    const float ahead = off - 0.5f * me.turning;
    x = std::clamp(-ahead / 0.5f, -1.0f, 1.0f), line = std::clamp((std::fabs(ahead) - 0.4f) / 0.5f, 0.0f, 1.0f);
    y = std::clamp(-steeper * (steeper > 0 ? 2.4f : 6.0f), -1.0f, 1.0f);
    if (flat < (last ? 80.0f : 45.0f)) both = std::clamp((steeper - 0.12f) / 0.3f, 0.0f, 1.0f);
    if (last && flat < 25.0f && std::min(drop, me.above) < 3.5f) both = 1, y = 0;  // sets down softly
    both *= 1.0f - 0.6f * line;  // not at the cost of the turn
    if (both > 0.5f) y = std::max(y, -0.5f);
    if (me.lift) y = 1, both = 0;
  }
  Hold(me, bot, x, y, std::max(both, x < 0 ? line : 0.0f), std::max(both, x > 0 ? line : 0.0f), seconds);
  me.most_sink = std::max(me.most_sink, -v.z), me.least_sink = std::min(me.least_sink, -v.z);
  wr(g.base, g.Scratch(), F(me.x)), wr(g.base, g.Scratch() + 4, F(me.y));
  Pull(g, seconds, [&] { Guest(g, kPullLines, task, g.Scratch(), me.left, me.right); });
  return true;
}

// Whether nothing stands in the straight way.
bool Free(const Game& g, const Vec& from, const Vec& to, uint32_t ignore) {
  const uint32_t test = g.Call(0x82D14B88 /* START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE */,
                               {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z), 1 | 16 /* the map, objects */, ignore, 7});
  const uint32_t answer = g.Scratch();
  g.Call(0x82D14D50 /* GET_SHAPE_TEST_RESULT */, {test, answer, answer + 16, answer + 32, answer + 48});
  return !rd(g.base, answer);
}

// What stands in the way ahead: a roof that a flatter glide clears is passed over; from a wall they turn
// away, to the side that takes the smaller turn.
void LookAhead(const Game& g, uint32_t ped, Jumper& me, const Vec& at, const Vec& aim) {
  const Vec way = aim - at;
  const float flat = std::hypot(way.x, way.y), far = std::min(flat, 80.0f), slope = std::clamp(way.z / std::max(flat, 1.0f), -0.6f, 0.0f);
  me.lift = false;
  if (far < 12.0f) {
    me.detour = 0;
    return;
  }
  const float straight = std::atan2(way.y, way.x), length = far - 6.0f;
  const auto free = [&](float turn, float down) {
    // A canopy is wide, and their feet hang below: not to the very end, where the ground may be.
    const float angle = straight + turn, c = std::cos(angle), s = std::sin(angle);
    for (const float side : {0.0f, -6.5f, 6.5f, -3.2f, 3.2f}) {
      const Vec from = at + Vec{-s * side, c * side, side ? 1.0f : -1.5f};
      const Vec to = from + Vec{c * length, s * length, down * length - (side ? 0.0f : 2.0f)};
      if (!Free(g, from, to, ped)) return false;
    }
    return true;
  };
  constexpr float kFlattest = -0.2f;
  if (free(0, slope)) {
    me.detour = 0;
    return;
  }
  if (slope < kFlattest - 0.03f && free(0, kFlattest)) {
    if (!me.lifts++) me.log += '^';
    me.detour = 0, me.lift = true;
    return;
  }
  const float first = me.detour < 0 ? -1.0f : 1.0f;  // stay on the side once chosen
  for (float turn = 0.25f; turn < 1.9f; turn += 0.25f)
    for (const float side : {first, -first})
      if (free(side * turn, slope)) {
        if (!me.detour) me.log += '~';
        me.detour = side * (turn + 0.1f);
        return;
      }
}

void BlankSlot(const Jump& j, uint32_t player) {
  for (uint32_t i = 0; i < kSlotSize; i++) j.Slot(player, i, 0);
  j.Slot(player, 3, kNone), j.Slot(player, 4, kNone);
  j.Slot(player, 6, 70);
  j.Slot(player, 79, kNone);
  j.Slot(player, 84, 1);
  j.Slot(player, 0, kWaiting);
}

bool CreateJumper(const Jump& j, uint32_t player) {
  const Game& g = j.g;
  Bot& bot = g_match.bots[player - 1];
  Jumper& me = g_jumpers[player];
  me = {};
  const uint32_t place = std::min(j.Get(kGridSlot + player), 17u);
  const uint32_t file = j.OnFoot() ? 1627187 + 268 * place : 1623809 + 104 * place;
  me.start = g.GlobalVec(file);  // every job file has as many as the job has places, all within the first eight
  me.heading = j.OnFoot() ? g.GlobalFloat(file + 3) : g.GlobalFloat(1618942);
  if (me.start.x == 0 && me.start.y == 0) me.start = g.GlobalVec(1613869) + Vec{20.0f * float(player), 0, 0};
  if (j.OnFoot()) {
    bot.ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(me.start.x), F(me.start.y), F(me.start.z), F(me.heading), 0, 0});
    if (!bot.ped) return false;
  } else {
    const Vec& at = me.start;
    me.helicopter = g.Call(kCreateVehicle, {kHelicopter, F(at.x), F(at.y), F(at.z), F(me.heading), 0, 0});
    if (!me.helicopter) return false;
    g.Call(kSetHeliTurbulence, {me.helicopter, F(0.3f)});
    g.Call(kSetVehicleEngineOn, {me.helicopter, 1, 1});
    g.Call(kSetHeliBladesFullSpeed, {me.helicopter});
    g.Call(kSetEntityProofs, {me.helicopter, 1, 1, 1, 1, 1, 0, 0, 0});
    g.Call(kSetEntityCollision, {me.helicopter, 0, 0});
    me.pilot = g.Call(kCreatePedInsideVehicle, {me.helicopter, 26, kPilot, kNone, 0, 0});
    if (me.pilot) {
      g.Call(kSetBlockingOfNonTemporaryEvents, {me.pilot, 1});
      g.Call(kTaskHeliMission, {me.pilot, me.helicopter, 0, 0, F(at.x), F(at.y), F(at.z), 4, F(1.0f), F(1.0f), F(me.heading), uint32_t(int(at.z)), 20, F(100.0f), 0});
    }
    bot.ped = g.Call(kCreatePedInsideVehicle, {me.helicopter, 26, bot.woman ? kWoman : kMan, 1, 0, 0});
    if (!bot.ped) {
      g.Delete(me.pilot), g.Delete(me.helicopter);
      return false;
    }
  }
  DressUp(g, bot);
  g.Call(kSetPedComponentVariation, {bot.ped, 5, 1, 0, 0});  // the bag
  g.Call(kGiveWeaponToPed, {bot.ped, 0xFBAB5776 /* GADGET_PARACHUTE */, 1, 0, 0});
  g.Call(kSetParachuteTint, {bot.ped, uint32_t(Random(14))});
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  g.Call(kSetEntityLoadCollisionFlag, {bot.ped, 1});
  AddBlip(g, bot, bot.ped, 0, 0.7f);
  const uint32_t colour = g.Scratch();
  g.Call(0x82CE8720 /* GET_PLAYER_RGB_COLOUR */, {0, colour, colour + 4, colour + 8});
  for (uint32_t i = 0; i < 3; i++) j.Slot(player, 92 + i, rd(g.base, colour + 4 * i));
  j.Slot(player, 113, kHelicopter);
  j.Slot(player, 95, 1), j.Slot(player, 88, 1), j.Slot(player, 0, kPreStart);
  return true;
}

// Where they mean to go: how near to the middle is a matter of skill and luck.
void Plan(const Jump& j, uint32_t player) {
  const Bot& bot = g_match.bots[player - 1];
  Jumper& me = g_jumpers[player];
  const uint32_t hoops = j.Hoops();
  me.aims.clear(), me.open_at = 0;
  Vec from = me.start;
  for (uint32_t i = 0; i < hoops; i++) {
    const Vec at = j.Place(i), leg = at - from, way = Unit(leg);
    if (me.open_at == i && -leg.z > 1.35f * std::hypot(leg.x, leg.y)) me.open_at = i + 1;  // only what comes first
    const float dice = Random(0.0f, 1.0f), s = bot.skill;
    const float inner = 0.35f + 0.5f * s, middle = inner + 0.30f - 0.15f * s, outer = middle + 0.20f - 0.18f * s;
    const float off = dice < inner ? Random(0.0f, 6.0f) : dice < middle ? Random(9.0f, 12.5f) : dice < outer ? Random(15.0f, 21.0f) : 30.0f;
    const float flat = std::hypot(way.x, way.y), angle = Random(0.0f, 6.2832f);
    const Vec side = flat > 0.05f ? Vec{way.y / flat, -way.x / flat, 0} : Vec{1, 0, 0};
    const Vec up{side.y * way.z, -side.x * way.z, side.x * way.y - side.y * way.x};
    Vec aim = at + side * (off * std::cos(angle)) + up * (off * std::sin(angle));
    const Vec next = j.Place(i + 1) - at;
    if (-next.z < 0.32f * std::hypot(next.x, next.y)) aim.z += 2.0f + 5.0f * s;  // a long flat way comes after it: high through this one
    me.aims.push_back(aim);
    from = at;
  }
  const float dice = Random(0.0f, 1.0f), angle = Random(0.0f, 6.2832f);
  const float off = dice < 0.4f + 0.5f * bot.skill ? Random(0.0f, 5.0f) : dice < 1.0f - 0.08f * (1.0f - bot.skill) ? Random(8.5f, 11.0f) : 18.0f;
  me.aims.push_back(j.Target() + Vec{off * std::cos(angle), off * std::sin(angle), 0});
}

void Finish(const Jump& j, uint32_t player, uint32_t now, const Vec& at, bool well) {
  const Game& g = j.g;
  Bot& bot = g_match.bots[player - 1];
  Jumper& me = g_jumpers[player];
  if (bot.finished) return;
  bot.finished = true, me.step = Jumper::kDown, me.step_at = now;
  const Vec target = j.Target();
  const float off = Distance2D(at, target);
  well = well && std::fabs(at.x - target.x) < 12.5f && std::fabs(at.y - target.y) < 12.5f && std::fabs(at.z - target.z) < 5.0f;
  const uint32_t count = uint32_t(g_match.bots.size());
  if (well) {
    int earlier = 0;
    for (uint32_t p = 0; p <= count; p++) earlier += p != player && j.Slot(p, 110) == 1 && int32_t(j.Slot(p, 111)) > 0;
    me.points += j.Points(off) + std::max(0, 15 - 5 * earlier);
    if (g.Call(kIsPedRagdoll, {bot.ped})) me.points = std::max(0, me.points - 5);
    bot.finish_time = std::max(1u, now - j.Get(kStartTime));
  } else {
    me.points = 0, bot.finish_time = kNone;
  }
  bot.score = me.points;
  j.Slot(player, 109, uint32_t(me.points)), j.Slot(player, 110, well ? 1 : 0);
  j.Slot(player, 111, bot.finish_time), j.Slot(player, 112, uint32_t(me.points));
  j.Slot(player, 96, j.Get(kCheckpoints)), j.Slot(player, 97, j.Slot(player, 97) + 2);
  j.Slot(player, 87, 1), j.Slot(player, 0, kLanded);
  REXLOG_INFO("[online] {} is down after {:.1f} s at {:.0f} {:.0f} {:.0f}, {:.1f} m off, {} points, hoops {}", bot.name,
              0.001f * float(now - j.Get(kStartTime)), at.x, at.y, at.z, off, me.points, me.log);
  if (me.most_sink > 0)
    REXLOG_INFO("[online] {} flew: turned by up to {:.0f} degrees a second, sank {:.1f} to {:.1f} m/s, {}", bot.name, me.most_turn * 57.3f, me.least_sink,
                me.most_sink, me.own_hand ? "with the game's own hand" : "with both hands");
}

// The last resort: the jump is over where they are, and has brought them nothing.
void CallOff(const Jump& j, uint32_t player, uint32_t now, const Vec& at, const char* why) {
  Bot& bot = g_match.bots[player - 1];
  Jumper& me = g_jumpers[player];
  me.log += '-';
  REXLOG_WARN("[online] {} HELPED: {} at {:.0f} {:.0f} {:.0f}, {:.0f} m from the target, the jump is called off", bot.name, why, at.x, at.y, at.z,
              Distance(at, j.Target()));
  Finish(j, player, now, at, false);
  if (j.g.OnScreen(at, 6.0f)) return;
  ShowTag(j.g, bot, false), RemoveBlip(j.g, bot);
  bot.out = true;
  j.g.Delete(bot.ped);
}

// Counts the hoops on the way from one place to the next.
void Hoops(const Jump& j, uint32_t player, const Vec& from, const Vec& at) {
  Jumper& me = g_jumpers[player];
  for (int guard = 0; guard < 4; guard++) {
    const uint32_t i = j.Slot(player, 96);
    if (i >= j.Hoops()) return;
    const Vec hoop = j.Place(i), way = Unit(hoop - (i ? j.Place(i - 1) : me.start)), past = at - hoop;
    me.nearest = std::min(me.nearest, ToSegment(hoop, from, at));
    const bool beyond = past.x * way.x + past.y * way.y + past.z * way.z > 0;
    const bool below = hoop.z - at.z > 17.5f, next = Distance(at, j.Place(i + 1)) < Distance(at, hoop);
    if (!beyond && !below && !next) return;
    const int points = j.Points(me.nearest);
    me.log += points ? me.nearest <= 8 ? 'I' : me.nearest <= 14 ? 'M' : 'O' : 'x';
    if (points) me.points += points, j.Slot(player, 97, j.Slot(player, 97) + 1);
    me.nearest = 1e9f, me.asked_at = 0;
    j.Slot(player, 109, uint32_t(me.points)), j.Slot(player, 112, uint32_t(me.points));
    j.Slot(player, 96, i + 1);
    const Vec to = j.Place(i + 1);
    j.Slot(player, 98, F(to.x)), j.Slot(player, 99, F(to.y)), j.Slot(player, 100, F(to.z));
  }
}

// The helicopter climbs and goes home.
void SendHome(const Jump& j, Jumper& me) {
  if (!me.pilot) return;
  const float angle = me.heading * 0.01745329f;
  const Vec to = me.start + Vec{-std::sin(angle) * 1000.0f, std::cos(angle) * 1000.0f, 50.0f};
  j.g.Call(kTaskHeliMission, {me.pilot, me.helicopter, 0, 0, F(to.x), F(to.y), F(to.z), 4, F(30.0f), F(1.0f), F(me.heading), uint32_t(int(to.z + 50)), 20, F(20.0f), 0});
}

void Fly(const Jump& j, uint32_t player, uint32_t now, float seconds) {
  const Game& g = j.g;
  Bot& bot = g_match.bots[player - 1];
  Jumper& me = g_jumpers[player];
  if (!g.Exists(bot.ped) || g.Dead(bot.ped)) return Finish(j, player, now, me.was, false);
  const auto step = [&](Jumper::Step to) { me.step = to, me.step_at = now, me.asked_at = 0, me.held_since = now; };
  const Vec at = g.Coords(bot.ped);
  switch (me.step) {
    case Jumper::kReady: {
      me.was = me.held_at = at;
      if (int32_t(now - me.jump_at) < 0) return;
      if (!j.OnFoot()) {
        g.Call(kSetEntityNoCollisionEntity, {bot.ped, me.helicopter, 0});
        g.Call(kTaskLeaveAnyVehicle, {bot.ped, 0, kJumpsOut});
        step(Jumper::kLeavingSeat);
        me.asked_at = now;
        return;
      }
      static const uint32_t dictionary = GuestText(g.base, "MP_BASEJUMP", 0), clip = GuestText(g.base, "base_jump_spot", 0);
      if (g.Call(kHasAnimDictLoaded, {dictionary}))
        g.Call(kTaskPlayAnim, {bot.ped, dictionary, clip, F(4.0f), F(-1.5f), kNone, 8, 0, 0, 0, 0});
      return step(Jumper::kPushing);
    }
    case Jumper::kPushing: {
      if (now - me.step_at < 1500) return;
      const float angle = me.heading * 0.01745329f;
      g.Call(kTaskParachute, {bot.ped, 1, 0});
      g.Call(kSetEntityVelocity, {bot.ped, F(-std::sin(angle) * 6.0f), F(std::cos(angle) * 6.0f), F(1.0f)});
      step(Jumper::kFalling);
      me.asked_at = now;
      return;
    }
    case Jumper::kLeavingSeat: {
      if (g.Call(kIsPedInVehicle, {bot.ped, me.helicopter, 1})) {
        if (now - me.step_at < 15000) {
          if (now - me.asked_at > 5000) g.Call(kTaskLeaveAnyVehicle, {bot.ped, 0, kJumpsOut}), me.asked_at = now;
          return;
        }
        const float angle = me.heading * 0.01745329f;
        const Vec out = me.start + Vec{std::cos(angle) * 3.5f, std::sin(angle) * 3.5f, -3.0f};
        g.Call(kClearPedTasksImmediately, {bot.ped});
        g.Call(kSetEntityCoordsNoOffset, {bot.ped, F(out.x), F(out.y), F(out.z), 0, 0, 0});
        REXLOG_WARN("[online] {} HELPED out of the helicopter: did not get out in 15 s", bot.name);
      }
      REXLOG_INFO("[online] {} is out of the helicopter after {:.1f} s", bot.name, 0.001f * float(now - me.step_at));
      g.Call(kTaskParachute, {bot.ped, 1, 1});
      g.Call(0x82D10FF0 /* FORCE_PED_AI_AND_ANIMATION_UPDATE */, {bot.ped, 1, 1});
      SendHome(j, me);
      step(Jumper::kFalling);
      me.asked_at = now, me.held_at = me.was = g.Coords(bot.ped);
      return;
    }
    default: break;
  }

  if (seconds <= 0) return;
  const Vec moving = (at - me.was) * (1.0f / std::max(seconds, 0.004f));  // metres a second
  Hoops(j, player, me.was, at);
  me.was = at;
  const uint32_t i = std::min(j.Slot(player, 96), j.Hoops());
  const Vec aim = me.aims[i], target = j.Target();
  const int chute = int(g.Call(kGetParachuteState, {bot.ped}));
  const uint32_t since = now - me.step_at;
  if ((g_match.frame + player) % 4 == 0) me.above = AsFloat(g.Call(kGetHeightAboveGround, {bot.ped}));
  // On the ground, or in the water?
  if (chute != kNoChute || since < 1500) {
    me.still_since = 0;
  } else if (const bool near = me.above < 6.0f && Distance(moving, {}) < 12.0f; near || Distance(moving, {}) < 1.5f) {
    if (!me.still_since) me.still_since = now;
    if (now - me.still_since > (near ? 300u : 2500u)) return Finish(j, player, now, at, true);
  } else {
    me.still_since = 0;
  }
  // Where the world is not loaded around them they stop in the air: it is asked for again, for the canopy too.
  if (Distance(at, me.held_at) > (me.step == Jumper::kFalling ? 14.0f : 4.0f)) {
    me.held_at = at, me.held_since = now, me.woken = false;
  } else if (now - me.held_since > 2500 && !me.woken) {
    me.woken = true;
    const uint32_t canopy = g.Call(kGetEntityAttachedTo, {bot.ped});
    g.Call(kSetEntityLoadCollisionFlag, {bot.ped, 1});
    if (canopy) g.Call(kSetEntityLoadCollisionFlag, {canopy, 1});
    REXLOG_INFO("[online] {} hangs at {:.0f} {:.0f} {:.0f}, chute {}, {} for the world", bot.name, at.x, at.y, at.z, chute,
                g.Call(kIsEntityWaitingForWorldCollision, {canopy ? canopy : bot.ped}) ? "waits" : "does not wait");
  } else if (now - me.held_since > 12000) {
    return CallOff(j, player, now, at, "hangs somewhere");
  }
  // The results wait for everyone.
  constexpr uint32_t kAfterPlayer = 180000, kInAll = 540000;
  if (now - j.Get(kStartTime) > kInAll || (j.Slot(0, 87) && now - g_match.stage_at > kAfterPlayer)) return CallOff(j, player, now, at, "is still on the way");
  if (chute == kNoChute && me.above > 30.0f && now - me.asked_at > 2500) {  // falls without having begun to jump
    g.Call(kTaskParachute, {bot.ped, 1, 1});
    me.asked_at = now;
  }

  if (me.step == Jumper::kFalling) {
    const float over = at.z - target.z, hoop = at.z - j.Place(i).z;
    // Too far for a fall?
    const bool too_far = Distance2D(at, aim) > 36.0f * std::max(1.0f, hoop / std::max(30.0f, -moving.z));
    if (!too_far || since < 3000) me.short_since = now;
    const bool opens = i >= me.open_at || (i + 1 == me.open_at && hoop < 40.0f) || now - me.short_since > 1000 || over < 150.0f || (me.above < 130.0f && over < 500.0f);
    if (since < 1200 || !opens) {
      Lean(g, bot, me, at, moving, aim, seconds);
      return;
    }
    REXLOG_INFO("[online] {} opens the parachute at {:.0f} m, hoop {} of {}", bot.name, over, i, j.Hoops());
    step(Jumper::kUnderCanopy);
  }
  if (chute == kFreeFall) {
    g.Call(kForceOpen, {bot.ped});
    if (now - me.step_at < 5000) return;
  }
  if (chute == kOpen) {
    if (!me.steered_at) {
      if (const uint32_t canopy = g.Call(kGetEntityAttachedTo, {bot.ped})) g.Call(kSetEntityLoadCollisionFlag, {canopy, 1});
      me.steered_at = now, me.x = me.y = me.left = me.right = 0;
      static bool told = false;
      if (!told) {  // how fast and how far, from the game's files
        std::string numbers;
        for (uint32_t k = 2; k < 35; k++) numbers += fmt::format(" {:.2f}", AsFloat(rd(g.base, kTuning + 4 * k)));
        REXLOG_INFO("[online] jump: the canopy's numbers{}", numbers);
      }
      told = true;
    }
    if (now - me.looked_at > 200) me.looked_at = now, LookAhead(g, bot.ped, me, at, aim);
    if (Steer(g, bot, me, at, moving, aim, i == j.Hoops(), seconds)) {
      me.steered_at = now;
      return;
    }
  }
  // Second best: the game's own hand, which needs a target, and opens the canopy for it.
  if (chute == kNoChute || chute == kTouchDown || (chute == kOpening && now - me.step_at < 9000)) return;
  if ((chute == kOpen && now - me.steered_at < 1500) || (me.own_hand && now - me.asked_at < 3000)) return;
  if (!me.own_hand) REXLOG_WARN("[online] {}: the lines cannot be reached, chute {}: the game's own hand", bot.name, chute);
  me.own_hand = true, me.asked_at = now;
  const Vec to = i < j.Hoops() ? aim + Unit(aim - at) * 30.0f : aim;  // beyond the hoop, or they would brake there
  g.Call(kSetParachuteTarget, {bot.ped, F(to.x), F(to.y), F(to.z)});
}

void Remove(const Game& g, uint32_t player) {
  Bot& bot = g_match.bots[player - 1];
  Jumper& me = g_jumpers[player];
  ShowTag(g, bot, false);
  RemoveBlip(g, bot);
  g.Delete(bot.ped), g.Delete(me.pilot), g.Delete(me.helicopter);
}

}  // namespace

void ParachuteTick(const Game& g) {
  const Jump j{{g}};
  const uint32_t state = j.Get(kState), now = g.Call(kGetNetworkTime, {}), count = uint32_t(g_match.bots.size());
  if (!count) return;
  for (uint32_t p = 1; p <= count; p++) {
    if (j.Slot(p, 6) != 70) BlankSlot(j, p);
    Present(g, p);
    g.SetGlobal(PlayerInfo(p), 8);
  }
  if (state == 0) return;
  j.Set(kJoined, count + 1);  // to the end: the landing's bonus and the results ask for it
  if (state == 1 && !j.Flag(10)) j.Set(kGridMethod, 0);

  const uint32_t own_stage = j.Slot(0, 0);
  if (!g_match.stage_at) g_match.stage_at = now;
  static const uint32_t dictionary = GuestText(g.base, "MP_BASEJUMP", 0);
  if (j.OnFoot() && !g.Call(kHasAnimDictLoaded, {dictionary})) g.Call(kRequestAnimDict, {dictionary});
  const bool ready = j.OnFoot() ? ModelsReady(g) : ModelsReady(g, {kHelicopter, kPilot});
  bool all = true;
  for (uint32_t p = 1; p <= count; p++) {
    Bot& bot = g_match.bots[p - 1];
    if (bot.ped || bot.out) continue;
    all = false;
    // Giving out the places clears the world.
    if (!j.Flag(10) || own_stage < kWaiting || !ready || g_match.frame < g_match.entity_wait) continue;
    g_match.entity_wait = g_match.frame + 3;
    if (CreateJumper(j, p)) continue;
    REXLOG_WARN("[online] {} cannot take part", bot.name);
    bot.out = true;
    j.Slot(p, 88, 1), j.Slot(p, 0, kPreStart);
  }
  if (state < 3 || own_stage < kJumping) {
    for (uint32_t p = 1; p <= count; p++)
      if (g_match.bots[p - 1].ped || g_match.bots[p - 1].out) j.Slot(p, 120, all && j.Flag(14) ? 6 : 1), j.Slot(p, 91, 3);
    return;
  }
  if (!g_match.started) {
    g_match.started = true;
    REXLOG_INFO("[online] jump with {} computer players, {} hoops, points {} {} {}, target {:.0f} {:.0f} {:.0f}", count, j.Hoops(), g.Global(266983),
                g.Global(266984), g.Global(266985), j.Target().x, j.Target().y, j.Target().z);
    for (uint32_t p = 1; p <= count; p++) {
      Bot& bot = g_match.bots[p - 1];
      j.Slot(p, 120, 7), j.Slot(p, 0, kJumping);
      g_jumpers[p].jump_at = std::max(now, j.Get(kStartTime)) + uint32_t(600 + Random(3500));
      Plan(j, p);
      const Vec first = j.Place(0);
      j.Slot(p, 98, F(first.x)), j.Slot(p, 99, F(first.y)), j.Slot(p, 100, F(first.z));
      if (bot.out) Finish(j, p, now, {}, false);
    }
  }
  const float seconds = std::clamp(float(now - g_match.last_time) / 1000.0f, 0.0f, 0.25f);
  g_match.last_time = now;
  if (!j.Slot(0, 87)) g_match.stage_at = now;  // when the player was last on the way
  const bool over = j.Flag(3);
  for (uint32_t p = 1; p <= count; p++) {
    Bot& bot = g_match.bots[p - 1];
    Jumper& me = g_jumpers[p];
    if (!bot.finished) Fly(j, p, now, seconds);
    else if (me.step == Jumper::kDown && now - me.step_at > 3000 && now - me.step_at < 3200 && g.Exists(bot.ped)) g.Call(kClearPedTasks, {bot.ped});
    if (me.helicopter && me.step > Jumper::kLeavingSeat && (now - me.jump_at > 28000 || Distance(g.Coords(me.helicopter), g_match.viewer) > 350.0f))
      g.Delete(me.pilot), g.Delete(me.helicopter);
    if (over) j.Slot(p, 0, kLeaderboard), j.Slot(p, 122, 4);
    if ((g_match.frame + p) % 16 == 0 && g.Exists(bot.ped))
      ShowTag(g, bot, !over && Distance(g.Coords(bot.ped), g_match.viewer) < 150.0f);
    Votes(g, p);
  }
  if (over && !g_match.over) {
    g_match.over = true;
    int ahead = 0, well = 0;
    for (const Bot& bot : g_match.bots) ahead += bot.score > int(j.Slot(0, 109)), well += bot.score > 0;
    for (uint32_t p = 1; p <= count; p++) {  // what they have earned, for the table of results
      const int points = std::max(0, int(j.Slot(p, 109)));
      if (points) j.Slot(p, 102, uint32_t(600 + 25 * points)), j.Slot(p, 103, uint32_t(100 + 5 * points));
    }
    REXLOG_INFO("[online] jump over: place {} of {}, {} points, {} computer players landed well", ahead + 1, count + 1, int(j.Slot(0, 109)), well);
  }
  if (own_stage == kLeaving)
    for (uint32_t p = 1; p <= count; p++) Remove(g, p);
}

}  // namespace gtav::online::bots
