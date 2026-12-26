// gtav - how computer players get about: on foot, in cars, on bicycles; see online_bots.cpp.

#include "online_bots_game.h"
#include "online_bots_mission.h"

namespace gtav::online::bots {

bool SafePlace(const Game& g, const Vec& near, Vec& out) {
  if (!g.Call(kGetSafeCoordForPed, {F(near.x), F(near.y), F(near.z), 0, g.Scratch(), 16})) return false;
  out = {AsFloat(rd(g.base, g.Scratch())), AsFloat(rd(g.base, g.Scratch() + 4)), AsFloat(rd(g.base, g.Scratch() + 8))};
  return true;
}

namespace {

// Driving styles. Along the roads: round other cars and things, with short cuts, disused roads, and
// over ground one can walk on where there is no road. Or straight at it.
constexpr uint32_t kRoads = 786468 | 1u << 21 | 1u << 22, kStraight = 1u << 24 | 4 | 16 | 32;

// A point some way towards `to`, turned aside by an angle.
Vec Leg(const Vec& at, const Vec& to, float length, float turn) {
  const float leg = length / std::max(1.0f, Distance2D(at, to)), c = std::cos(turn), n = std::sin(turn);
  const Vec d = (to - at) * leg;
  return at + Vec{d.x * c - d.y * n, d.x * n + d.y * c, d.z};
}

// The street nearest to a point on a long way through a town: from there it goes on, from a yard or a roof it does not.
bool StreetNear(const Game& g, const Vec& near, const Vec& at, Vec& out) {
  const uint32_t answer = g.Scratch();
  constexpr uint32_t kAnyRoad = 1;
  if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(near.x), F(near.y), F(near.z), answer, answer + 12, kAnyRoad, F(3.0f), 0})) return false;
  const Vec road{AsFloat(rd(g.base, answer)), AsFloat(rd(g.base, answer + 4)), AsFloat(rd(g.base, answer + 8))};
  if (Distance2D(road, near) > 40.0f || Distance2D(road, at) < 15.0f || std::fabs(road.z - at.z) > 25.0f) return false;
  out = road;
  return true;
}

// To one side, to the other, then farther out: for those whom the direct way led nowhere.
float Aside(const Bot& bot, float step) {
  return float((bot.detour + 1) / 2) * (bot.detour % 2 ? step : -step) + 0.25f * (2 * bot.look.likeness - 1);
}

// Are they getting nearer? Someone who walks up and down a wall moves, but does not. A new goal
// starts anew.
bool Advances(Bot& bot, const Vec& to, float away, uint32_t now, uint32_t patience) {
  if (Distance2D(to, bot.measured_to) > 25.0f || !bot.nearer_at) bot.measured_to = to, bot.least_left = away, bot.nearer_at = now, bot.detour = 0;
  if (away < bot.least_left - 3.0f) {
    bot.least_left = away, bot.nearer_at = now;
    return true;
  }
  if (now - bot.nearer_at < patience) return true;
  bot.nearer_at = now;  // one more try
  return false;
}

}  // namespace

// Whether nothing of the map and no object (or whatever else is asked for) stands in the straight way.
bool LineFree(const Game& g, const Vec& from, const Vec& to, uint32_t ignore, uint32_t passes, uint32_t what) {
  return !Probe(g, from, to, ignore, passes, what).hit;
}

// What stands first in the straight way. The load of a truck is a thing of its own and does not count for the truck.
Struck Probe(const Game& g, Vec from, const Vec& to, uint32_t ignore, uint32_t passes, uint32_t what) {
  const uint32_t answer = g.Scratch();
  for (int parts = 0;; parts++) {
    const uint32_t test = g.Call(0x82D14B88 /* START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE */,
                                 {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z), what, ignore, passes});
    wr(g.base, answer, 0), wr(g.base, answer + 48, 0);
    g.Call(0x82D14D50 /* GET_SHAPE_TEST_RESULT */, {test, answer, answer + 16, answer + 32, answer + 48});
    if (!rd(g.base, answer)) return {};
    const Struck hit{true, rd(g.base, answer + 48), {AsFloat(rd(g.base, answer + 16)), AsFloat(rd(g.base, answer + 20)), AsFloat(rd(g.base, answer + 24))}};
    if (!ignore || !(what & 16) || !hit.thing || parts == 4 || !g.Exists(hit.thing) || !g.Call(kIsEntityAttachedToEntity, {hit.thing, ignore})) return hit;
    const float left = Distance(hit.at, to);
    if (left < 0.4f) return {};
    from = hit.at + (to - hit.at) * (0.3f / left);  // on behind that side of it
  }
}

namespace {

// Stands against something it cannot drive through: a gate or a barrier of the town that only knows the player
// is opened for them, as it would be for one. True when there was one.
bool OpensAhead(const Game& g, Bot& bot, const Vec& at, bool hurries) {
  constexpr uint32_t kGetEntityType = 0x82C9B4E8, kVehicle = 2, kObject = 3, kSetStateOfClosestDoor = 0x82CE2F10;
  const float turn = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})) * 0.0174533f;
  const Vec front{-std::sin(turn), std::cos(turn), 0}, side{front.y, -front.x, 0};
  for (int i = 0; i < 9; i++) {
    const Vec from = at + side * (0.8f * float(i % 3 - 1)) + Vec{0, 0, 0.1f + 0.45f * float(i / 3)}, to = from + front * 5.5f;
    const auto [hit, thing, where] = Probe(g, from, to, bot.vehicle, 7, uint32_t(-1));
    if (!hit) continue;
    const uint32_t type = thing && g.Exists(thing) ? g.Call(kGetEntityType, {thing}) : 0, model = type ? g.Call(kGetEntityModel, {thing}) : 0;
    static uint32_t s_told = 0;
    if (type == kObject || g_match.frame - s_told > 600) {
      s_told = g_match.frame;
      REXLOG_INFO("[online] {} stands against {} {:08X} at {:.1f} {:.1f} {:.1f}, line {}", bot.name, type == kObject ? "a thing" : type ? "somebody" : "the ground or a wall", model, where.x, where.y, where.z, i);
    }
    // A car somebody has left in the way, or something that does not open for them however often they try: the crew's
    // vehicle gets past. Nobody there could push it aside, and there may be no other way.
    struct Block {
      uint32_t thing = 0, times = 0;
    };
    static std::array<Block, kMaxPlayers> blocks;
    Block& block = blocks[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
    const bool crew = g_match.mode == Mode::kMission && Mission{{g}}.Coop(), empty = type == kVehicle && !g.Call(kGetPedInVehicleSeat, {thing, kNone, 0});
    if (crew && (empty || type == kObject)) {
      static std::array<uint32_t, 8> known{};  // what has not opened for one of them does not open for the next one either
      static uint32_t knows = 0;
      const uint32_t tries = empty || std::find(known.begin(), known.end(), model) != known.end() ? (empty && !hurries ? 3u : 1u) : 4u;
      if (block.thing != thing) block = {thing};
      if (++block.times == tries && !empty && tries > 1) known[knows++ % known.size()] = model;
      if (block.times == tries) REXLOG_INFO("[online] {} HELPED past {} {:08X} that blocks the way", bot.name, empty ? "an empty car" : "a thing", model);
      if (block.times >= tries) g.Call(kSetEntityNoCollisionEntity, {bot.vehicle, thing, 0}), g.Call(kSetEntityNoCollisionEntity, {thing, bot.vehicle, 0});  // for good: until they are apart is over at once, they do not touch yet
    }
    if (type != kObject) continue;
    const Vec door = g.Coords(thing);
    g.Call(kSetStateOfClosestDoor, {model, F(door.x), F(door.y), F(door.z), 0, F(1.0f), 0});
    return true;
  }
  return false;
}

}  // namespace

void ForGates(const Game& g, Bot& bot, const Vec& to, uint32_t now) {
  static std::array<uint32_t, kMaxPlayers> s_probed{};
  uint32_t& probed = s_probed[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  const Vec at = g.Coords(bot.vehicle);
  const bool hurries = int32_t(bot.hurries_until - now) > 0;  // no time to try it three times at a road block
  if (now - probed < (hurries ? 300 : 900) || g_match.mode == Mode::kRace || Distance2D(at, to) < 12.0f || bot.doing != Doing::kElsewhere || now - bot.tasked_at < 1500) return;
  if (AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})) > (hurries ? 3.0f : 1.2f)) return;
  probed = now;
  OpensAhead(g, bot, at, hurries);
}

namespace {

// A wall or a fence before the place: the nearest side from which a car can drive straight in, or false. After
// each time it has led nowhere the next best one.
bool OtherSide(const Game& g, const Bot& bot, const Vec& at, const Vec& to, Vec& out) {
  struct Side {
    float cost;
    Vec from;
  };
  std::array<Side, 32> sides;
  size_t count = 0;
  for (uint32_t i = 0; i < sides.size(); i++) {
    const float turn = float(i % 16) * 0.3927f, reach = i < 16 ? 17.0f : 28.0f;
    const Vec way{std::cos(turn), std::sin(turn), 0}, beside{way.y, -way.x, 0};
    Vec from = to + way * reach;
    if (!g.Call(kGetGroundZ, {F(from.x), F(from.y), F(to.z + 4.0f), g.Scratch()})) continue;
    from.z = AsFloat(rd(g.base, g.Scratch()));
    if (std::fabs(from.z - to.z) > 3.0f) continue;
    const Vec up{0, 0, 0.9f};
    bool free = true;
    for (const float side : {0.0f, 1.4f, -1.4f}) free = free && LineFree(g, from + beside * side + up, to + beside * side + up, bot.vehicle);
    if (!free) continue;
    // Not one they would have to come to straight through the place itself.
    const float round = LineFree(g, at + up, from + up, bot.vehicle) ? 0.0f : 25.0f;
    sides[count++] = {Distance2D(at, from) + round, from};
  }
  if (!count) return false;
  std::sort(sides.begin(), sides.begin() + count, [](const Side& a, const Side& b) { return a.cost < b.cost; });
  out = sides[std::min<size_t>(bot.vias * 3u, count - 1)].from;
  return true;
}

// Stands in front of a gate the job opens for them. It takes a few seconds to slide away, and does not
// while they lean on it: they wait a car's length short of it, up to a quarter of a minute at a time.
// 0 no gate, 1 waits, 2 is too close to it.
int AtGate(const Game& g, Bot& bot, const Vec& at, uint32_t now) {
  constexpr uint32_t kDoors = 1592429 + 28321 + 1, kDoorWords = 19, kDoorModel = 4, kDoorsMost = 20;
  constexpr uint32_t kFindExistingDoor = 0x82CE33F0, kGetDoorOpenRatio = 0x82CE3190, kGetDoorState = 0x82CE3048;
  if (g_match.mode != Mode::kMission) return 0;
  struct Wait {
    uint32_t door = kNone, since = 0, seen_at = 0, tries = 0;
  };
  static std::array<Wait, kMaxPlayers> waits;
  Wait& w = waits[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  const Vec ahead = bot.goal - at;
  const float length = std::max(1.0f, Distance2D(bot.goal, at));
  for (uint32_t i = 0; i < kDoorsMost; i++) {
    const uint32_t door = kDoors + kDoorWords * i, model = g.Global(door + kDoorModel);
    const Vec there{g.GlobalFloat(door), g.GlobalFloat(door + 1), g.GlobalFloat(door + 2)}, way = there - at;
    if (!model || model == kNone || Distance(there, at) > 26.0f) continue;
    const float before = (way.x * ahead.x + way.y * ahead.y) / length;
    if (before < 2.0f || before > length) continue;  // behind them, or beyond where they go
    if (w.door != i || now - w.seen_at > 12000) {
      if (w.door != i || now - w.seen_at > 90000) w.tries = 0;
      w.door = i, w.since = now;
      uint32_t state = kNone, name = 0;
      float open = -1.0f;
      if (g.Call(kFindExistingDoor, {F(there.x), F(there.y), F(there.z), model, g.Scratch()}))
        name = rd(g.base, g.Scratch()), state = g.Call(kGetDoorState, {name}), open = AsFloat(g.Call(kGetDoorOpenRatio, {name}));
      REXLOG_INFO("[online] {} waits at gate {}, {:.0f} m before it, state {}, open {:.2f}", bot.name, i, before, int(state), open);
    }
    w.seen_at = now;
    if (w.tries > 5) return 0;  // it stays shut
    bot.gate_at = now;
    if (now - w.since < (before < 9.0f ? 5000u : 15000u)) return 1;
    w.since = now, w.tries++;
    return 2;
  }
  return 0;
}

// Someone at the wheel who has got nowhere since they were last looked at backs off for a moment.
// True while they do.
bool BacksOff(const Game& g, Bot& bot, uint32_t now) {
  const Vec at = g.Coords(bot.vehicle);
  if (bot.backing_until) {
    if (int32_t(now - bot.backing_until) < 0) return true;
    bot.backing_until = 0, bot.looked_at = now, bot.was_at = at, bot.doing = Doing::kNothing;
    return false;
  }
  const uint32_t since = now - bot.looked_at;
  if (since < 3500) return false;
  const bool stuck = since < 7000 && bot.doing != Doing::kNothing && Distance(at, bot.was_at) < 2.0f;
  bot.looked_at = now, bot.was_at = at;
  if (!stuck) {
    if (bot.detour && ++bot.good_legs > 3) bot.detour = 0;
    return false;
  }
  if (const int gate = AtGate(g, bot, at, now)) {
    if (gate == 1) return false;
    constexpr uint32_t kBackStraight = 28;
    g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, kBackStraight, 1500});
    bot.backing_until = now + 1500;
    return true;
  }
  bot.detour++, bot.good_legs = 0;
  // Backing off has led nowhere for half a minute and nobody sees them: they go on from a little
  // farther along, if the ground is about as high there.
  if (bot.detour > 6 && Distance(at, g_match.viewer) > 60 && !g.OnScreen(at, 4.0f)) {
    const Vec next = Leg(at, bot.goal, std::min(30.0f, 0.5f * Distance2D(at, bot.goal)), Aside(bot, 0.3f));
    if (g.Call(kGetGroundZ, {F(next.x), F(next.y), F(at.z + 4.0f), g.Scratch()})) {
      const float ground = AsFloat(rd(g.base, g.Scratch()));
      if (std::fabs(ground - at.z) < 7.0f) {
        g.Call(kSetEntityCoords, {bot.vehicle, F(next.x), F(next.y), F(ground + 0.5f), 1, 0, 0, 1});
        g.Call(kSetEntityHeading, {bot.vehicle, F(HeadingOf(bot.goal - next))});
        g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
        bot.detour = 1, bot.doing = Doing::kNothing;
        REXLOG_WARN("[online] {} HELPED: {:.0f} m on, the car was stuck", bot.name, Distance(next, at));
        return false;
      }
    }
  }
  if (g.Call(kIsEntityUpsidedown, {bot.vehicle})) {
    g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
    bot.doing = Doing::kNothing;
    return false;
  }
  constexpr uint32_t kBack = 28, kBackLeft = 13, kBackRight = 14, kForward = 23;
  static constexpr uint32_t kWays[] = {kBack, kBackLeft, kForward, kBackRight};  // the wall may be behind them
  g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, kWays[uint32_t(bot.detour - 1) % 4], 1800});
  bot.backing_until = now + 1800;
  return true;
}

}  // namespace

// In a pen, a cage or a small room, or in a corner of a roof that is fenced off: from one step to the next, round what
// stands there, nobody gets thirty metres away. Heights count: over the edge of a roof one sees far, but does not walk.
bool Penned(const Game& g, const Vec& at) {
  constexpr uint32_t kThroughGlass = 1, kThroughWhatHasNoSubstance = 4;  // not through what one can only see through
  constexpr int kReach = 10, kSide = 2 * kReach + 1;
  constexpr float kStep = 3.0f, kStair = 1.4f;
  static std::array<Vec, 8> pens{};  // the last ones, so that nobody looks at them twice
  static uint32_t next = 0;
  if (std::any_of(pens.begin(), pens.end(), [&](const Vec& p) { return (p.x || p.y) && Distance(p, at) < 5.0f; })) return true;
  struct Cell {
    int x, y;
    float z;
  };
  std::array<bool, kSide * kSide> seen{};
  std::vector<Cell> open{{0, 0, at.z}};
  seen[size_t(kReach * kSide + kReach)] = true;
  for (int probes = 0; !open.empty() && probes < 600;) {
    const auto far = std::max_element(open.begin(), open.end(), [](const Cell& a, const Cell& b) { return a.x * a.x + a.y * a.y < b.x * b.x + b.y * b.y; });
    const Cell c = *far;
    open.erase(far);
    if (c.x * c.x + c.y * c.y >= kReach * kReach) return false;
    const Vec here{at.x + kStep * float(c.x), at.y + kStep * float(c.y), c.z + 0.7f};
    for (int i = 0; i < 9; i++) {
      Cell n{c.x + i % 3 - 1, c.y + i / 3 - 1, c.z};
      if (std::abs(n.x) > kReach || std::abs(n.y) > kReach || seen[size_t((n.y + kReach) * kSide + n.x + kReach)]) continue;
      Vec there{at.x + kStep * float(n.x), at.y + kStep * float(n.y), c.z + 0.7f};
      probes++;
      if (!LineFree(g, here, there, 0, kThroughGlass | kThroughWhatHasNoSubstance)) continue;
      if (g.Call(kGetGroundZ, {F(there.x), F(there.y), F(c.z + kStair), g.Scratch()})) {
        n.z = AsFloat(rd(g.base, g.Scratch()));
        if (c.z - n.z > 2.5f) continue;  // an edge
      }
      seen[size_t((n.y + kReach) * kSide + n.x + kReach)] = true;
      open.push_back(n);
    }
  }
  pens[next++ % pens.size()] = at;
  return true;
}

// On foot to a place, however far; called every few seconds until they are there. The game finds no
// way when it is more than some 150 m long, so it is done in legs, each a little to the side of the
// last when that one led nowhere.
// Rooms the game's ways to walk do not lead into: their door is always shut outside of the job that
// opens it. From one side of it to the other on their own feet, straight through the doorway.
bool ThroughVaultDoor(const Game& g, uint32_t player, const Vec* to, uint32_t now) {
  struct Vault {
    Vec low, high, inside, outside;
  };
  static constexpr Vault kVaults[] = {
      {{-2959.6f, 482.35f, 14.0f}, {-2950.0f, 489.5f, 19.5f}, {-2957.85f, 483.7f, 15.7f}, {-2957.85f, 481.1f, 15.7f}},  // the bank on the Great Ocean Highway
  };
  static std::array<uint32_t, kMaxPlayers> passing{};
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  for (const Vault& v : kVaults) {
    const auto within = [&](const Vec& p) { return p.x > v.low.x && p.x < v.high.x && p.y > v.low.y && p.y < v.high.y && p.z > v.low.z && p.z < v.high.z; };
    const bool in = within(at), wants = to && within(*to);
    if (in == wants || Distance(at, v.inside) > 30.0f) continue;
    const Vec &from = in ? v.inside : v.outside, &into = in ? v.outside : v.inside;
    uint32_t& since = passing[player];
    if (since && now - since > 9000) since = 0;
    if (!since && Distance2D(at, from) < 0.9f) {
      since = std::max(now, 1u), bot.doing = Doing::kNothing;
      REXLOG_INFO("[online] {} goes {} through the vault door", bot.name, in ? "out" : "in");
    }
    if (bot.doing != Doing::kGoing || now - bot.tasked_at > 3500) {
      if (since) g.Call(kTaskGoStraightToCoord, {bot.ped, F(into.x), F(into.y), F(into.z), F(2.0f), 6000, F(40000.0f), F(0.3f)});
      else g.Call(kTaskFollowNavMeshToCoord, {bot.ped, F(from.x), F(from.y), F(from.z), F(2.0f), 20000, F(0.3f), 0, F(40000.0f)});
      bot.doing = Doing::kGoing, bot.tasked_at = now, bot.boarding_at = 0;
    }
    return true;
  }
  if (passing[player]) passing[player] = 0, bot.doing = Doing::kNothing;
  return false;
}

// Under fire the game has whoever walks stand and shoot back, and the way sleeps underneath. In co-op that is
// looked after elsewhere (Behave). Here it is as it should be for some seconds, and then they go on through it:
// sooner with something to fetch, and at once with something to bring home.
namespace {

struct Halt {
  uint32_t ped = 0, since = 0, seen_at = 0, runs_until = 0;
};
std::array<Halt, kMaxPlayers> g_halts;

Halt& HaltOf(const Bot& bot) {
  Halt& h = g_halts[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (h.ped != bot.ped) h = {bot.ped};
  return h;
}

}  // namespace

void EndRun(const Game& g, const Bot& bot) {
  if (Halt& h = HaltOf(bot); h.runs_until) h.runs_until = 0, g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 0});
}

void RunOn(const Game& g, const Bot& bot, uint32_t until) {
  if (g_match.mode == Mode::kMission && Mission{{g}}.Coop()) return;
  Halt& h = HaltOf(bot);
  if (!h.runs_until) g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  h.runs_until = std::max(until, 1u), h.since = 0;
}

// True while they are left to it.
bool StandsAndFights(const Game& g, const Bot& bot, uint32_t now) {
  constexpr uint32_t kGetScriptTaskStatus = 0x82D3D380, kWalks = 0x2A89B8A7, kGoesStraight = 0x7D8F4411, kSleeps = 2;
  if (g_match.mode == Mode::kMission && Mission{{g}}.Coop()) return false;
  Halt& h = HaltOf(bot);
  const auto run = [&](uint32_t until) { return RunOn(g, bot, until), false; };
  if (h.runs_until && int32_t(now - h.runs_until) >= 0) EndRun(g, bot);
  if (g_match.mode == Mode::kMission && bot.cargo >= 0) return run(now + 8000);
  if (g.Call(kGetScriptTaskStatus, {bot.ped, kWalks}) != kSleeps && g.Call(kGetScriptTaskStatus, {bot.ped, kGoesStraight}) != kSleeps) return false;
  if (!h.since || now - h.seen_at > 9000) h.since = std::max(now, 1u);
  h.seen_at = now;
  if (now - h.since < (bot.wants >= 0 ? 3000u : 9000u)) return true;
  return run(now + 7000);
}

// Far from the player the ways to walk are kept loaded, but not the buildings with their ladders: a way ends at the
// foot of one, or at its head, and they would stand there for ever. They take the time it needs, unseen, and are at
// its other end. True while they are at that.
struct FarLadder {
  Vec from, end;
  uint32_t since = 0, until = 0;
};
std::array<FarLadder, kMaxPlayers> g_far_ladders;

bool OnFarLadder(const Game& g, Bot& bot, const Vec& at, uint32_t now) {
  FarLadder& l = g_far_ladders[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (!l.until) return false;
  if (Distance(at, l.from) > (l.from.z < 2.0f ? 12.0f : 4.0f) || now - l.since > 60000) return l = {}, false;  // something else has happened to them
  if (int32_t(now - l.until) < 0) return true;
  if (g.OnScreen(at, 1.5f) || g.OnScreen(l.end, 1.5f)) return l = {}, false;
  g.Call(kSetEntityCoords, {bot.ped, F(l.end.x), F(l.end.y), F(l.end.z), 1, 0, 0, 1});
  REXLOG_INFO("[online] {} has climbed from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}", bot.name, l.from.x, l.from.y, l.from.z, l.end.x, l.end.y, l.end.z);
  l = {}, bot.detour = 0, bot.nearer_at = 0, bot.was_at = {1e6f, 1e6f, 0}, bot.doing = Doing::kNothing;
  return false;
}

bool TakesFarLadder(const Game& g, Bot& bot, const Vec& at, const Vec& to, uint32_t now) {
  constexpr float kUnseen = 130.0f, kSpeed = 1.3f;
  if (Distance(at, g_match.viewer) < kUnseen || g.OnScreen(at, 1.5f)) return false;
  const float whole = to.z - at.z, sign = whole > 0 ? 1.0f : -1.0f;
  float best = 1e9f;
  Vec end;
  for (uint32_t i = 0; i < 1 + 16 * 3; i++) {  // the ground of the floor above or below, a step or two aside
    const float turn = float((i - 1) % 16) * 0.3927f, reach = i ? 0.9f + 0.8f * float((i - 1) / 16) : 0.0f;
    const Vec by{at.x + std::cos(turn) * reach, at.y + std::sin(turn) * reach, std::max(at.z, to.z) + 2.5f};
    if (!g.Call(kGetGroundZ, {F(by.x), F(by.y), F(by.z), g.Scratch()})) continue;
    const Vec floor{by.x, by.y, AsFloat(rd(g.base, g.Scratch()))};
    if ((floor.z - at.z) * sign < 3.0f || !LineFree(g, floor + Vec{0, 0, 0.4f}, floor + Vec{0, 0, 1.9f}, bot.ped)) continue;
    // The middle of it is better than the edge.
    const float cost = std::fabs(to.z - floor.z) + 0.05f * Distance2D(floor, to) - 0.1f * reach;
    if (cost < best) best = cost, end = floor;
  }
  if (best > std::fabs(whole) - 2.0f) return false;
  const float high = std::fabs(end.z - at.z);
  g_far_ladders[size_t(&bot - g_match.bots.data()) % kMaxPlayers] = {at, end, now, std::max(1u, now + 1500 + uint32_t(high / kSpeed * 1000.0f))};
  g.Call(kTaskStandStill, {bot.ped, kNone});
  REXLOG_INFO("[online] {} takes a ladder nobody sees, {:.0f} m", bot.name, high);
  return true;
}

// Onto a ship or a roof that no way the game knows leads to: after some tries, and seen by nobody, they come up there
// at the nearest place to stand, in the time it takes to climb.
bool GetsUpThere(const Game& g, const Bot& bot, const Vec& at, const Vec& to, uint32_t now) {
  constexpr float kUnseen = 130.0f, kStep = 7.0f;
  const bool down = at.z - to.z > 6.0f;  // from a roof they came down on: over its edge as soon as nobody looks
  if (Distance(at, g_match.viewer) < (down ? 12.0f : kUnseen) || g.OnScreen(at, 1.5f)) return false;
  const float away = Distance2D(at, to);
  for (float d = 0; d <= away; d += kStep) {
    Vec near = at + (to - at) * (d / std::max(1.0f, away)), end;
    near.z = to.z;
    if (!SafePlace(g, near, end) || std::fabs(end.z - to.z) > 4.0f || Distance2D(end, near) > 12.0f) {
      // A deck without ways to walk: on its floor, with room to stand.
      if (!g.Call(kGetGroundZ, {F(near.x), F(near.y), F(to.z + 2.5f), g.Scratch()})) continue;
      end = {near.x, near.y, AsFloat(rd(g.base, g.Scratch()))};
      if (std::fabs(end.z - to.z) > 4.0f || !LineFree(g, end + Vec{0, 0, 0.4f}, end + Vec{0, 0, 1.9f}, bot.ped)) continue;
    }
    if (g.OnScreen(end, 1.5f)) continue;
    const float seconds = std::fabs(end.z - at.z) / 1.3f + Distance2D(end, at) / 2.5f;
    g_far_ladders[size_t(&bot - g_match.bots.data()) % kMaxPlayers] = {at, end, now, std::max(1u, now + 1500 + uint32_t(std::min(50.0f, seconds) * 1000.0f))};
    g.Call(kTaskStandStill, {bot.ped, kNone});
    REXLOG_WARN("[online] {} HELPED: climbs unseen {} {:.0f} {:.0f} {:.0f}, {:.0f} m off, the game knows no way there", bot.name, down ? "down to" : "to", end.x, end.y, end.z, Distance(end, at));
    return true;
  }
  return false;
}

// The same for a swimmer below a ship's side or a quay. True while they are at it.
bool GetsUpFromWater(const Game& g, Bot& bot, const Vec& to, bool begins, uint32_t now) {
  const Vec at = g.Coords(bot.ped);
  return OnFarLadder(g, bot, at, now) || (begins && GetsUpThere(g, bot, at, to, now));
}

// The army's base is shut online (CS3_07_MPGates: a wall across the gate, for cars and people). Whoever has to be in
// there leaves the car before it, goes up the slope beside it from the river, over the low wall at its top, and along the
// ramp behind that to the airfield.
constexpr Vec kBaseStop{-1583.0f, 2783.0f, 16.5f};
constexpr size_t kBaseWall = 6;  // the one of these from which they climb over it
constexpr std::array<Vec, 12> kBaseWay{{{-1583.0f, 2783.0f, 17.0f}, {-1603.0f, 2766.0f, 16.0f}, {-1646.0f, 2756.0f, 15.0f}, {-1683.0f, 2779.0f, 25.0f}, {-1710.0f, 2795.0f, 27.5f}, {-1740.0f, 2797.0f, 30.0f},
                                        {-1742.0f, 2810.0f, 32.5f}, {-1743.0f, 2818.0f, 30.5f}, {-1727.0f, 2819.0f, 30.0f}, {-1710.0f, 2832.0f, 31.0f}, {-1710.0f, 2843.0f, 33.0f}, {-1760.0f, 2847.0f, 33.0f}}};

bool InBase(const Vec& at) { return at.z > 30.8f && at.x > -2700.0f && at.y < 3500.0f && ((at.x < -1725.0f && at.y > 2825.0f) || (at.x < -1830.0f && at.y > 2740.0f)); }

const Vec* BaseGate(const Vec& at, const Vec& to) { return InBase(to) && !InBase(at) && Distance2D(at, to) < 9000.0f ? &kBaseStop : nullptr; }

bool WalksIntoBase(const Game& g, Bot& bot, uint32_t now) {
  struct Way {
    size_t next = 0;
    uint32_t used_at = 0, climbs_at = 0;
  };
  static std::array<Way, kMaxPlayers> s_ways{};
  Way& w = s_ways[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  const Vec at = g.Coords(bot.ped);
  if (!w.used_at || now - w.used_at > 8000 || Distance2D(at, kBaseWay[w.next]) > 75.0f) {
    size_t near = 0;
    for (size_t i = 1; i < kBaseWay.size(); i++)
      if (Distance(at, kBaseWay[i]) < Distance(at, kBaseWay[near])) near = i;
    if (Distance2D(at, kBaseWay[near]) > 60.0f) return false;
    if (!near) REXLOG_INFO("[online] {} goes up the slope beside the shut gate, on foot", bot.name);
    w.next = near, w.climbs_at = 0, bot.doing = Doing::kNothing;
  }
  w.used_at = std::max(now, 1u);
  if (StandsAndFights(g, bot, now)) return true;
  if (w.climbs_at && now - w.climbs_at < 5000) return true;
  if (w.next == kBaseWall + 1 && at.y < 2812.0f && at.x < -1730.0f && at.x > -1755.0f) w.next = kBaseWall, bot.doing = Doing::kNothing;  // still on this side of it
  if (w.next == kBaseWall && Distance2D(at, kBaseWay[w.next]) < 2.0f) {
    constexpr uint32_t kTaskClimb = 0x82D30118;
    g.Call(kSetEntityHeading, {bot.ped, F(0.0f)});
    g.Call(kTaskClimb, {bot.ped, 1});
    w.climbs_at = std::max(now, 1u), w.next++;
    bot.doing = Doing::kNothing;
    return true;
  }
  while (w.next != kBaseWall && w.next + 1 < kBaseWay.size() && Distance2D(at, kBaseWay[w.next]) < 4.0f) ++w.next, bot.doing = Doing::kNothing;
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 5000) return true;
  const Vec& to = kBaseWay[w.next];
  g.Call(kTaskGoStraightToCoord, {bot.ped, F(to.x), F(to.y), F(to.z), F(3.0f), kNone, F(40000.0f), F(0.5f)});
  bot.doing = Doing::kElsewhere, bot.tasked_at = bot.nearer_at = bot.walked_at = now, bot.detour = 0;
  return true;
}

// On foot, on a way that leads on, and they do not get on: a door that knows only the player is opened for them,
// and one that is not locked but stays shut lets them pass.
void OpensOnFoot(const Game& g, Bot& bot, const Vec& at, uint32_t now) {
  constexpr uint32_t kGetEntityType = 0x82C9B4E8, kObject = 3, kSetStateOfClosestDoor = 0x82CE2F10, kGetStateOfClosestDoor = 0x82CE2F48;
  static std::array<uint32_t, kMaxPlayers> s_probed{}, s_told{};
  const size_t i = size_t(&bot - g_match.bots.data()) % kMaxPlayers;
  if (now - s_probed[i] < 700) return;
  s_probed[i] = now;
  const float turn = AsFloat(g.Call(kGetEntityHeading, {bot.ped})) * 0.0174533f;
  uint32_t wall = 0;
  Vec where;
  for (int k = 0; k < 10; k++) {
    const float side = turn + 0.5f * float((k / 2 + 1) / 2) * (k / 2 % 2 ? 1.0f : -1.0f);
    const Vec from = at + Vec{0, 0, k % 2 ? 0.4f : -0.3f}, to = from + Vec{-std::sin(side), std::cos(side), 0} * 1.6f;
    const uint32_t test = g.Call(0x82D14B88 /* START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE */, {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z), 1 | 16, bot.ped, 7});
    const uint32_t answer = g.Scratch();
    wr(g.base, answer, 0), wr(g.base, answer + 48, 0);
    g.Call(0x82D14D50 /* GET_SHAPE_TEST_RESULT */, {test, answer, answer + 16, answer + 32, answer + 48});
    if (!rd(g.base, answer)) continue;
    const uint32_t thing = rd(g.base, answer + 48);
    if (!wall) wall = 1, where = {AsFloat(rd(g.base, answer + 16)), AsFloat(rd(g.base, answer + 20)), AsFloat(rd(g.base, answer + 24))};
    if (!thing || !g.Exists(thing) || g.Call(kGetEntityType, {thing}) != kObject) continue;
    const uint32_t model = g.Call(kGetEntityModel, {thing});
    const Vec door = g.Coords(thing);
    // Locked by the job: it stays shut until they have what opens it.
    wr(g.base, answer, 0);
    g.Call(kGetStateOfClosestDoor, {model, F(door.x), F(door.y), F(door.z), answer, answer + 16});
    const bool locked = rd(g.base, answer) != 0;
    if (now - s_told[i] > 10000) {
      s_told[i] = now;
      REXLOG_INFO("[online] {} stands before a thing {:08X} at {:.1f} {:.1f} {:.1f}, on foot at {:.1f} {:.1f} {:.1f}: {}", bot.name, model, door.x, door.y, door.z, at.x, at.y, at.z, locked ? "locked" : "opened");
    }
    if (locked) return;
    g.Call(kSetStateOfClosestDoor, {model, F(door.x), F(door.y), F(door.z), 0, F(0), 0});
    g.Call(kSetEntityNoCollisionEntity, {bot.ped, thing, 1}), g.Call(kSetEntityNoCollisionEntity, {thing, bot.ped, 1});
    return;
  }
  if (wall && now - s_told[i] > 10000) {
    s_told[i] = now;
    REXLOG_INFO("[online] {} stands before a wall at {:.1f} {:.1f} {:.1f}, on foot at {:.1f} {:.1f} {:.1f}", bot.name, where.x, where.y, where.z, at.x, at.y, at.z);
  }
}

// On the deck of a boat that has run aground, or on top of a car, no way the game knows begins either: over the side,
// where the ground is near and rather towards where they want to go. True while they are at it.
bool OffTheDeck(const Game& g, Bot& bot, const Vec& at, const Vec& to, uint32_t now) {
  constexpr uint32_t kIsPedOnVehicle = 0x82D0C5C0, kTaskClimb = 0x82D30118, kTaskJump = 0x82D2FDA0, kStroke = 1700;
  struct Deck {
    uint32_t since = 0, seen = 0, stroke_at = 0, strokes = 0;
    Vec down;
  };
  static std::array<Deck, kMaxPlayers> decks;
  Deck& d = decks[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (d.stroke_at && now - d.stroke_at < kStroke) return true;
  if (Distance(at, to) < 6.0f || !g.Call(kIsPedOnVehicle, {bot.ped})) return false;
  if (!d.since || now - d.seen > 6000) d = {now};
  d.seen = now;
  if (now - d.since < 1500) return false;  // they are only just crossing it
  if (d.strokes == 0) {
    float least = 1e9f;
    for (int i = 0; i < 16; i++) {
      const Vec way{std::cos(0.3927f * float(i)), std::sin(0.3927f * float(i)), 0};
      for (const float far : {2.2f, 3.2f, 4.5f, 6.0f}) {
        const Vec over = at + way * far;
        if (!LineFree(g, at + Vec{0, 0, 0.3f}, over + Vec{0, 0, 0.3f}, bot.ped, 7, 1)) break;
        if (!LineFree(g, over + Vec{0, 0, 0.3f}, over + Vec{0, 0, -0.6f}, bot.ped, 7, 2)) continue;  // still above it
        if (!g.Call(kGetGroundZ, {F(over.x), F(over.y), F(over.z + 0.5f), g.Scratch()})) continue;
        const float ground = AsFloat(rd(g.base, g.Scratch())), deep = at.z - 1.0f - ground;
        if (deep > 5.0f) continue;
        const bool wet = g.Call(kGetWaterHeight, {F(over.x), F(over.y), F(over.z + 5.0f), g.Scratch()}) && AsFloat(rd(g.base, g.Scratch())) > ground + 1.0f;
        if (const float costs = far + 0.7f * deep + (wet ? 8.0f : 0.0f) + 3.0f * (Distance2D(over, to) - Distance2D(at, to)) / far; costs < least) least = costs, d.down = {over.x, over.y, ground + 1.0f};
        break;
      }
    }
    if (least > 1e8f) return d.since = now, false;
  }
  const Vec way = d.down - at;
  g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(way))});
  if (d.strokes < 3) {
    if (d.strokes == 0) g.Call(kTaskGoStraightToCoord, {bot.ped, F(at.x + 1.6f * way.x), F(at.y + 1.6f * way.y), F(d.down.z), F(2.0f), kNone, F(40000.0f), F(0.4f)});
    else g.Call(d.strokes == 1 ? kTaskJump : kTaskClimb, {bot.ped, 1});
    if (d.strokes == 0) REXLOG_INFO("[online] {} stands on a deck at {:.0f} {:.0f} and gets off it, {:.1f} m down", bot.name, at.x, at.y, at.z - d.down.z);
  } else {
    g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoords, {bot.ped, F(d.down.x), F(d.down.y), F(d.down.z), 1, 0, 0, 1});
    REXLOG_WARN("[online] {} HELPED off the deck of a boat, {:.0f} m", bot.name, Distance(at, d.down));
    d.strokes = 0, d.since = 0;
  }
  d.strokes = d.since ? d.strokes + 1 : 0;
  d.stroke_at = std::max(now, 1u), bot.doing = Doing::kGoing, bot.tasked_at = now;
  return true;
}

// Between a crate and a wall, where no way the game knows begins: out to the side that is open. True while they are at that.
bool Squeezes(const Game& g, Bot& bot, const Vec& at, const Vec& to, uint32_t now) {
  constexpr uint32_t kStands = 6000, kTakes = 2500, kSolid = 1 | 2 | 16;
  constexpr int kTurns = 16;
  struct Wedge {
    Vec at;
    uint32_t since = 0, seen = 0, until = 0, tried = 0;  // the directions so far, a bit each
  };
  static std::array<Wedge, kMaxPlayers> wedges;
  Wedge& w = wedges[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (w.until && int32_t(w.until - now) > 0) return w.seen = now, true;
  if (now - w.seen > 8000 || Distance2D(at, w.at) > 1.6f) w = {at, now};  // some look at their way every few seconds only
  w.seen = now;
  if (now - w.since < kStands || g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return false;
  if (std::fabs(to.z - at.z) > 6.0f && Distance2D(at, to) < 60.0f && TakesFarLadder(g, bot, at, to, now)) return w = {}, true;
  // Two at the head of the same ladder keep each other from it: one makes room for long enough, the other goes.
  const Bot *me = &bot, *mate = nullptr;
  for (const Bot& other : g_match.bots)
    if (&other != me && other.ped && !g.Dead(other.ped) && Distance(g.Coords(other.ped), at) < 2.2f) mate = &other;
  if (mate && me < mate) return w.since = now, false;
  Vec best;
  int which = 0;
  float most = 1.2f;
  for (int i = 0; i < kTurns; i++) {
    if (w.tried >> i & 1) continue;
    const float turn = 6.2832f / kTurns * float(i);
    const Vec way{std::cos(turn), std::sin(turn), 0};
    float open = 0;
    for (const float far : {1.5f, 3.0f, 5.0f}) {
      const Vec to = at + way * far;
      if (!LineFree(g, at + Vec{0, 0, -0.4f}, to + Vec{0, 0, -0.4f}, bot.ped, 7, kSolid) || !LineFree(g, at + Vec{0, 0, 0.4f}, to + Vec{0, 0, 0.4f}, bot.ped, 7, kSolid)) break;
      if (!g.Call(kGetGroundZ, {F(to.x), F(to.y), F(at.z + 0.5f), g.Scratch()}) || std::fabs(AsFloat(rd(g.base, g.Scratch())) + 1.0f - at.z) > 1.0f + 0.3f * far) break;  // over an edge
      open = far;
    }
    if (open > most) most = open, best = at + way * open, which = i;
  }
  w.since = now - kStands + kTakes + 1500;
  if (most <= 1.2f) return w.tried = 0, false;
  w.tried |= 1u << which;
  g.Call(kTaskGoStraightToCoord, {bot.ped, F(best.x), F(best.y), F(best.z), F(1.5f), kNone, F(40000.0f), F(0.4f)});
  w.until = std::max(now + (mate ? 9000 : kTakes), 1u), bot.doing = Doing::kGoing, bot.tasked_at = now;
  WedgedAgain(bot, at, now);
  REXLOG_INFO("[online] {} stands wedged at {:.0f} {:.0f} and steps out {:.1f} m", bot.name, at.x, at.y, most);
  return true;
}

void WalkTo(const Game& g, Bot& bot, const Vec& to, uint32_t now) {
  constexpr uint32_t kGetIsTaskActive = 0x82D3D338, kTaskClimbLadder = 0x82D30138, kSetPedPathCanUseLadders = 0x82D3CDF0, kSetPedPathCanUseClimbovers = 0x82D3CDD0;
  constexpr uint32_t kOnLadder = 1;
  const Vec at = g.Coords(bot.ped);
  const float away_flat = Distance2D(at, to);
  // Some slip off a ladder on the way down, and from high up that would be the end of them: they slide.
  constexpr uint32_t kIsPedFalling = 0x82D0CBC8, kSetEntityVelocity = 0x82C9C2A0;
  struct Rungs {
    Vec at{1e6f, 1e6f, 0};
    uint32_t seen = 0, slid = 0;
  };
  static std::array<Rungs, kMaxPlayers> s_rungs{};
  Rungs& rungs = s_rungs[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (g.Call(kGetIsTaskActive, {bot.ped, kOnLadder})) rungs.at = at, rungs.seen = now;
  if (rungs.seen && now - rungs.seen < 5000 && Distance2D(at, rungs.at) < 3.0f && g.Call(kIsPedFalling, {bot.ped})) {
    g.Call(kSetEntityVelocity, {bot.ped, 0, 0, F(-3.0f)});
    if (now - rungs.slid > 5000) REXLOG_INFO("[online] {} slides down from {:.0f} {:.0f} {:.0f}", bot.name, at.x, at.y, at.z);
    rungs.slid = rungs.seen = now;
  }
  // On a ladder: to its end first. A new way would take them off it.
  static std::array<uint32_t, kMaxPlayers> ladders{};  // since when
  uint32_t& ladder = ladders[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (g.Call(kGetIsTaskActive, {bot.ped, kOnLadder}) && (!ladder || now - ladder < 40000)) {
    if (!ladder) {
      ladder = std::max(now, 1u);
      REXLOG_INFO("[online] {} is on a ladder at {:.0f} {:.0f} {:.0f}", bot.name, at.x, at.y, at.z);
    }
    bot.was_at = at, bot.nearer_at = bot.walked_at = now;
    return;
  }
  if (ladder) {
    ladder = 0;
    REXLOG_INFO("[online] {} is off the ladder at {:.0f} {:.0f} {:.0f}", bot.name, at.x, at.y, at.z);
  }
  if (StandsAndFights(g, bot, now)) return bot.was_at = {1e6f, 1e6f, 0}, bot.nearer_at = bot.walked_at = now, void();
  if (OnFarLadder(g, bot, at, now)) return bot.was_at = {1e6f, 1e6f, 0}, bot.nearer_at = bot.walked_at = now, void();
  const bool climbs = std::fabs(to.z - at.z) > 4.0f;
  if (climbs || away_flat > 60) g.Call(kSetPedPathCanUseLadders, {bot.ped, 1}), g.Call(kSetPedPathCanUseClimbovers, {bot.ped, 1});
  const float away = climbs ? Distance(at, to) : away_flat;
  if (now - bot.walked_at > 12000) bot.detour = 0, bot.nearer_at = 0;  // what they tried in a car does not count
  bot.walked_at = now;
  // Back from a fight: they stood still for that, not because there is no way.
  const bool fought = bot.doing == Doing::kFighting;
  if (fought) bot.was_at = {1e6f, 1e6f, 0}, bot.nearer_at = bot.nearer_at ? now : 0;
  const float least = bot.least_left;
  const bool stuck = !Advances(bot, to, away, now, 9000) || Distance(at, bot.was_at) < 1.5f;
  bot.was_at = at;
  if (stuck) bot.detour++;
  else if (bot.least_left < least) bot.detour = 0;
  // No way at all, to either side or back: someone nobody sees goes on from a place a little nearer.
  struct Helped {
    Vec to;
    uint32_t times = 0;
    float away = 0;
  };
  static std::array<Helped, kMaxPlayers> s_helped;
  Helped& helped = s_helped[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (Distance(helped.to, to) > 3.0f || away < helped.away - 6.0f) helped = {to, 0, away};
  if (bot.detour > 9 && away > 4.0f && Distance(at, g_match.viewer) > 40 && !g.OnScreen(at, 1.5f)) {
    const Vec leg = Leg(at, to, std::min(25.0f, 0.5f * away), 0);
    Vec next;
    // The next place is shut in as well, a floor behind locked doors: after three of these to the goal itself.
    if (helped.times >= 3 && away < 90.0f && !g.OnScreen(to, 1.5f) && g.Call(kGetGroundZ, {F(to.x), F(to.y), F(to.z + 1.0f), g.Scratch()})) {
      next = {to.x, to.y, AsFloat(rd(g.base, g.Scratch()))};
      if (std::fabs(next.z - to.z) < 2.5f) {
        g.Call(kSetEntityCoords, {bot.ped, F(next.x), F(next.y), F(next.z), 1, 0, 0, 1});
        REXLOG_WARN("[online] {} HELPED to where they had to be, {:.0f} m on, there is no way on foot", bot.name, away);
        helped = {}, bot.detour = 1;
        return;
      }
    }
    bool found = SafePlace(g, leg, next) && Distance2D(next, to) < away && std::fabs(next.z - at.z) < (climbs ? 15.0f : 5.0f);  // not under the pier they walk on
    if (!found && bot.detour > 11 && g.Call(kGetGroundZ, {F(leg.x), F(leg.y), F(at.z + 4.0f), g.Scratch()})) {  // where no ways to walk are loaded
      next = {leg.x, leg.y, AsFloat(rd(g.base, g.Scratch()))};
      found = std::fabs(next.z - at.z) < 7;
    }
    if (found) {
      g.Call(kSetEntityCoords, {bot.ped, F(next.x), F(next.y), F(next.z), 1, 0, 0, 1});
      REXLOG_WARN("[online] {} HELPED: {:.0f} m on, found no way on foot, {:.0f} m to go", bot.name, Distance(next, at), away);
      bot.detour = 1, helped.times++;
    }
  }
  if (OffTheDeck(g, bot, at, to, now)) return;
  if (FeelsWay(g, bot, at, to, now)) return bot.was_at = {1e6f, 1e6f, 0}, void();
  if (Squeezes(g, bot, at, to, now)) return;
  // The whole way first, over roofs and round walls, as long as the game finds one; it does not get
  // nearer all the time. Left alone while they are on it.
  struct Whole {
    Vec to, at;
    uint32_t since = 0, moved_at = 0, none_at = 0;
  };
  static std::array<Whole, kMaxPlayers> wholes;
  Whole& whole = wholes[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  constexpr uint32_t kGetNavmeshRouteResult = 0x82D3CEE8, kNoRoute = 2, kRoute = 3;
  // Indoors too, as soon as the straight line has led nowhere: down the stairs and round to a vault they first get farther away.
  const bool winds = away > 3 && (bot.detour || (whole.since && now - whole.since < 60000 && Distance(whole.to, to) < 3.0f));
  if ((away > 40 || (climbs && away > 6) || winds) && away < 350 && (!whole.none_at || now - whole.none_at > 15000)) {
    const uint32_t route = fought ? 0 : g.Call(kGetNavmeshRouteResult, {bot.ped});  // 0: something else has taken them off it
    if (route && whole.since && Distance2D(whole.to, to) < 5.0f + 0.1f * away && now - whole.since < 90000) {
      if (Distance(whole.at, at) > 2.0f) whole.at = at, whole.moved_at = now;
      if (route == kRoute && now - whole.moved_at > 1500) OpensOnFoot(g, bot, at, now);
      if (route == kRoute && now - whole.moved_at < 5000) return bot.detour = 0, bot.nearer_at = now, void();
      if (route == kNoRoute || now - whole.moved_at > 5000) {
        const auto loaded = [&](const Vec& o) { return g.Call(0x82D1EE38, {F(o.x - 5), F(o.y - 5), F(o.z - 20), F(o.x + 5), F(o.y + 5), F(o.z + 20)}); };
        REXLOG_INFO("[online] {} finds no whole way on foot over {:.0f} m from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}: {}, ways loaded {} {} {}", bot.name, away, at.x, at.y, at.z, to.x, to.y, to.z, route,
                    loaded(at), loaded((at + to) * 0.5f), loaded(to));
        whole.none_at = std::max(now, 1u), whole.since = 0;
        bot.no_way_at = whole.none_at, bot.no_way_to = to;
        if (climbs && route != kNoRoute && TakesFarLadder(g, bot, at, to, now)) return;
        if (climbs && route == kNoRoute && bot.detour > 1 && away < 120 && GetsUpThere(g, bot, at, to, now)) return;
      } else if (now - whole.since < 4000) {
        return;  // it is still looking for one
      }
    } else {
      whole = {to, at, std::max(now, 1u), now, 0};
      g.Call(kTaskFollowNavMeshToCoord, {bot.ped, F(to.x), F(to.y), F(to.z), F(3.0f), 120000, F(1.0f), 0, F(40000.0f)});
      return;
    }
  }
  Vec goal = to;
  if (bot.detour % 4 == 3 && to.z - at.z > 4.0f && away < 60) {  // the way up may be a ladder nobody has joined to the ways: the next one
    g.Call(kTaskClimbLadder, {bot.ped, 1});
    return;
  }
  if (bot.detour % 4 == 2 && away >= 40) {  // off the ways it knows, thrown from a car for one: straight on to where there are some
    const Vec leg = Leg(at, to, 18.0f, Aside(bot, 0.8f));
    if (g.Call(kGetGroundZ, {F(leg.x), F(leg.y), F(at.z + 5.0f), g.Scratch()}))
      if (const float ground = AsFloat(rd(g.base, g.Scratch())); std::fabs(ground - at.z) < 7.0f) {
        g.Call(kTaskGoStraightToCoord, {bot.ped, F(leg.x), F(leg.y), F(ground), F(2.0f), kNone, F(40000.0f), F(0.5f)});
        return;
      }
  }
  if (bot.detour % 4 == 1 && away < 40) {  // no way that the game knows of: straight on
    g.Call(kTaskGoStraightToCoord, {bot.ped, F(to.x), F(to.y), F(to.z), F(2.0f), kNone, F(40000.0f), F(0.5f)});
    return;
  }
  if (away > 90 || bot.detour) {
    const Vec next = Leg(at, to, std::min(70.0f, 0.8f * away), Aside(bot, 0.6f));
    if (!(away > 60 && StreetNear(g, next, at, goal)) && !SafePlace(g, next, goal)) goal = next;
    if (!climbs && std::fabs(goal.z - at.z) > 6.0f && std::fabs(goal.z - to.z) > 6.0f) goal = next;  // on the beach under a pier
  }
  g.Call(kTaskFollowNavMeshToCoord, {bot.ped, F(goal.x), F(goal.y), F(goal.z), F(3.0f), 60000, F(1.0f), 0, F(40000.0f)});
}

bool BySight(const Game& g, Bot& bot, const Vec& to, float speed, uint32_t now) {
  struct Moved {
    Vec at;
    uint32_t since = 0, seen_at = 0;
  };
  static std::array<Moved, kMaxPlayers> all;
  Moved& moved = all[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (bot.backing_until) return false;
  const Vec at = g.Coords(bot.vehicle);
  if (!moved.since || Distance(at, moved.at) > 3.0f || now - moved.seen_at > 3000) moved.at = at, moved.since = std::max(now, 1u);
  moved.seen_at = now;
  if (now - moved.since > 7000) return false;  // that way they do not get on either: the others' turn, until it has moved
  const float away = Distance2D(at, to);
  if (away < 25.0f) return false;
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 4000 && Distance2D(bot.asked, bot.leg_end) < 0.1f && Distance2D(at, bot.leg_end) > 9.0f) return true;
  const uint32_t out = g.Scratch();
  if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, 1, F(3.0f), 0})) return false;
  const Vec road{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
  if (std::fabs(road.z - at.z) < 7.0f || Distance2D(road, at) > 60.0f) return false;
  // The way over the ground that leads farthest towards it, free for the whole width of the car.
  const Vec up{0, 0, 1.0f};
  Vec best;
  float most = 5.0f;
  for (const float length : {45.0f, 28.0f, 15.0f}) {
    for (int i = 0; i < 13; i++) {
      const float turn = 0.2f * float((i + 1) / 2) * (i % 2 ? 1.0f : -1.0f), nearer = length * std::cos(turn);
      if (length > away || nearer <= most) break;
      Vec end = Leg(at, to, length, turn);
      if (!g.Call(kGetGroundZ, {F(end.x), F(end.y), F(at.z + 5.0f), out})) continue;
      end.z = AsFloat(rd(g.base, out));
      if (std::fabs(end.z - at.z) > 1.0f + 0.35f * length) continue;
      const Vec side = Vec{end.y - at.y, at.x - end.x, 0} * (1.4f / length);
      if (!LineFree(g, at + up, end + up, bot.vehicle) || !LineFree(g, at + up + side, end + up + side, bot.vehicle) || !LineFree(g, at + up - side, end + up - side, bot.vehicle)) continue;
      best = end, most = nearer;
      break;
    }
  }
  if (most <= 5.0f) return false;
  g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(best.x), F(best.y), F(best.z), F(std::min(speed, 16.0f)), F(1.0f), 0, kStraight, F(3.0f), F(15.0f)});
  bot.goal = to, bot.asked = bot.leg_end = best, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  return true;
}

// In a car or on a bicycle to a place, however far; called all the time until they are there. In
// legs where there are no roads to follow.
void DriveTo(const Game& g, Bot& bot, const Vec& to, float speed, bool legs, uint32_t now) {
  bot.goal = to;
  const Vec at = g.Coords(bot.vehicle);
  ForGates(g, bot, to, now);
  if ((!LooksForWayOut(bot) && BacksOff(g, bot, now)) || WayOut(g, bot, to, now)) return;
  const float away = Distance2D(at, to);
  // To where they stop they brake in time: a bus that comes in at sixty goes through the gate behind it.
  if (away < 60.0f && Distance2D(bot.leg_end, to) < 3.0f) {
    const float most = 2.5f + std::sqrt(4.0f * std::max(0.0f, away - 3.0f));
    if (AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})) > most) g.Call(kSetDriveTaskCruiseSpeed, {bot.ped, F(most)});
  }
  if (!Advances(bot, to, away, now, 12000)) bot.detour++, bot.good_legs = 0, bot.doing = Doing::kNothing;
  const bool told = bot.doing == Doing::kElsewhere && now - bot.tasked_at < 9000 && Distance2D(bot.asked, to) < 12.0f + 0.1f * away;
  const bool leg_done = Distance2D(at, bot.leg_end) < 30.0f && Distance2D(bot.leg_end, bot.asked) > 1.0f;
  if (told && !leg_done) return;
  Vec goal = to;
  if (bot.detour && away > 15) goal = Leg(at, to, std::min(45.0f, 0.8f * away), Aside(bot, 0.45f));
  else if (legs && away > 140) goal = Leg(at, to, 110.0f, 0);
  // The last few metres, where the roads lead round and round it: slowly straight there. When that has led
  // nowhere, round to a side that is open.
  if (away > 80.0f) bot.via_at = bot.vias = 0;
  if (bot.via_at && Distance2D(at, bot.via) < 7.0f) {
    bot.via_at = 0, bot.detour = 1, bot.good_legs = 0, bot.nearer_at = now;
  } else if (bot.via_at && now - bot.via_at > 30000) {
    bot.via_at = 0;
  } else if (!bot.via_at && away < 45.0f && bot.detour > 1 && bot.vias < 6 && OtherSide(g, bot, at, to, bot.via)) {
    bot.via_at = now, bot.vias++, bot.detour = 0, bot.good_legs = 0;
    REXLOG_INFO("[online] {} goes round to {:.0f} {:.0f}, for an open way to {:.0f} {:.0f}", bot.name, bot.via.x, bot.via.y, to.x, to.y);
  }
  if (bot.via_at) goal = bot.via, bot.nearer_at = now;
  if (away < 60.0f) speed = std::min(speed, 5.0f + 0.3f * away);  // yards are narrow, and some things in them blow up
  const Vec up{0, 0, 0.9f};
  const bool by_sight = bot.via_at && LineFree(g, at + up, goal + up, bot.vehicle);
  if (bot.via_at) speed = std::min(speed, 8.0f);
  // Straight on only where nothing stands in between: the street round the house first, for some tries.
  const bool tries = !bot.via_at && away < 45.0f && bot.detour % 2, open = tries && (bot.detour > 4 || LineFree(g, at + up, to + up, bot.vehicle));
  if (tries && !open) goal = to;
  const bool straight = by_sight || open;
  if (straight && !bot.via_at) {  // and when something stands there, past it on either side
    const Vec way = to - at;
    const float side = bot.detour % 6 == 1 ? 0.0f : bot.detour % 6 == 3 ? bot.slack : -bot.slack;
    goal = to + Vec{way.y, -way.x, 0} * (side / std::max(1.0f, away)), speed = std::min(speed, 7.0f);
  }
  g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(goal.x), F(goal.y), F(goal.z), F(speed), F(1.0f), 0, straight ? kStraight : kRoads, F(straight ? 1.5f : 3.0f), F(15.0f)});
  bot.asked = to, bot.leg_end = goal, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
}

// For those who have no other weapon than what they drive: at someone, at full speed. The way there
// is the caller's.
void Ram(const Game& g, Bot& bot, uint32_t prey, const Vec& way, bool legs, uint32_t now) {
  const Vec there = g.Coords(prey);
  const bool sees = Distance(g.Coords(bot.vehicle), there) < 140.0f && g.Call(kHasEntityClearLosToEntity, {bot.ped, prey, 17});
  const float speed = 25.0f + 12.0f * bot.skill;
  if (!sees || bot.detour % 4 > 1) {  // or straight at them has led nowhere
    if (bot.doing == Doing::kFighting) bot.doing = Doing::kNothing;
    DriveTo(g, bot, way, speed, legs, now);
    return;
  }
  bot.goal = there;
  if (BacksOff(g, bot, now)) return;
  // Right beside them and slow, it only pushes: back for a run-up.
  if (Distance(g.Coords(bot.vehicle), there) < 15.0f && AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})) < 6.0f &&
      bot.doing == Doing::kFighting && now - bot.tasked_at > 2000) {
    g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, 28, uint32_t(2200 + 800 * bot.look.likeness)});
    bot.backing_until = now + uint32_t(2200 + 800 * bot.look.likeness);
    return;
  }
  if (bot.doing == Doing::kFighting && now - bot.tasked_at < 5000) return;
  constexpr uint32_t kRam = 2;
  g.Call(kTaskVehicleMissionPedTarget, {bot.ped, bot.vehicle, prey, kRam, F(speed), kStraight, F(1.0f), F(400.0f), 1});
  bot.doing = Doing::kFighting, bot.tasked_at = now;
}

// Fallen off, or thrown out: back into it, with the time it takes to walk there. False when there is
// nothing to get into any more.
bool BackIn(const Game& g, Bot& bot, uint32_t now) {
  if (!g.Exists(bot.vehicle) || !g.Call(kIsVehicleDriveable, {bot.vehicle, 0})) return false;
  const float away = Distance(g.Coords(bot.ped), g.Coords(bot.vehicle));
  if (!bot.boarding_at) {
    if (g.Call(kIsEntityUpsidedown, {bot.vehicle}) || g.Call(kGetEntitySpeed, {bot.vehicle}) < F(1.0f))
      g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
    g.Call(kTaskEnterVehicle, {bot.ped, bot.vehicle, kNone, kNone, F(2.0f), 1, 0});
    bot.boarding_at = now, bot.doing = Doing::kNothing;
  } else if (now - bot.boarding_at > uint32_t(8000.0f + 450.0f * std::min(away, 40.0f))) {
    g.Call(kSetPedIntoVehicle, {bot.ped, bot.vehicle, kNone});
    REXLOG_WARN("[online] {} HELPED: put back at the wheel, {:.0f} m", bot.name, away);
    bot.boarding_at = 0;
  }
  return true;
}

void KeepGround(const Game& g, const std::vector<Vec>& places) {
  if (places.empty()) return;
  Vec low = places[0], high = places[0];
  for (const Vec& at : places) {
    low = {std::min(low.x, at.x), std::min(low.y, at.y), 0};
    high = {std::max(high.x, at.x), std::max(high.y, at.y), 0};
  }
  const Vec centre = (low + high) * 0.5f;
  const float radius = std::min(320.0f, 0.5f * Distance2D(low, high) + 30.0f);
  g.Call(kRemoveNavmeshRequiredRegions, {});
  g.Call(kAddNavmeshRequiredRegion, {F(centre.x), F(centre.y), F(radius)});
  REXLOG_INFO("[online] ground kept within {:.0f} m of {:.0f}, {:.0f}", radius, centre.x, centre.y);
}

}  // namespace gtav::online::bots
