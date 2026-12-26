// gtav - computer team mates at the controls of an aircraft: up, along a way that clears the hills,
// down on a runway or a clear patch of ground, and out of it with a parachute; see
// online_bots_errands.cpp for where they go.
//
// The game's own pilots fly well enough, and they land when they are lined up. What is here lines
// them up, lets them roll to where they are wanted and turns them round for the next start. Far from
// the player, too: see online_bots_world.cpp.

#include "online_bots_errands.h"

namespace gtav::online::bots {
namespace {

enum : uint32_t {
  kTaskPlaneLand = 0x82D3D660,
  kTaskParachute = 0x82D2FDF0,
  kSetParachuteTarget = 0x82D3CBC8,
  kGetParachuteState = 0x82D0CD48,
  kTaskLeaveAnyVehicle = 0x82D3D3C0,
  kSetEntityVelocity = 0x82C9C2A0,
  kGetEntityPitch = 0x82C9B128,
  kForceAiUpdate = 0x82D10FF0,
};

// The ends of a runway, on the ground. One way: only from a to b, and nobody starts there.
struct Runway {
  Vec a, b;
  bool one_way = false;
  float over = 0, down = 430.0f;  // what stands before it, and from how far before it they come down
  float touch = 0;                // how far along they are to be on the ground; 0 = the game does as it likes
};
constexpr Runway kRunways[] = {{{1062.0f, 3070.0f, 40.9f}, {1742.0f, 3262.8f, 40.6f}},      // Sandy Shores
                               {{1909.0f, 4706.0f, 41.0f}, {2134.0f, 4812.0f, 41.0f}},      // McKenzie
                               {{-2699.0f, 3272.0f, 32.8f}, {-1948.0f, 2837.0f, 32.8f}},   // Fort Zancudo
                               {{-1792.0f, -2882.3f, 13.9f}, {-998.5f, -3341.4f, 13.9f}},  // the airport
                               // The docks: in from the sea, along the lane between the stacks of containers, thirty metres
                               // wide, and on to the quay. Beside it are cranes, behind it is water. What stands on the edge is ten metres high.
                               {{1079.5f, -3190.0f, 4.9f}, {1079.5f, -2899.0f, 4.9f}, true, 22.0f, 400.0f, 180.0f}};

struct Pilot {
  enum Step : uint8_t { kFlies, kLands, kRolls, kTurns, kStands, kTaxies } step = kFlies;
  Vec start, start_way, was;  // where on a runway they begin their run, which way, and where they were when they last got on
  uint32_t moved_at = 0, sought_at = 0;
  uint32_t back_until = 0;  // rolling back from what the nose or a wing is up against
  bool looked = false, in_place = false;
  std::vector<Vec> corners;  // on the way over the apron, the next one last
  uint32_t vehicle = 0, asked_at = 0;
  Vec goal;                // where they were last told to go
  bool stops = false, inbound = false;  // on the last stretch, in line with the runway
  Vec a, way;              // the runway: its beginning and direction
  float length = 0, stop = 0, over = 0, down = 430.0f, touch = 0;
  float speed = 0, heading = 0;
  uint32_t said_at = 0;
  bool one_way = false;  // nobody starts from there: they stay as they have come to a stop
  bool far_off = false;  // the nearest runway there is, not one at the place itself
  uint32_t over_since = 0;  // a helicopter over the place it comes down on
  uint32_t rounds = 0;      // how often it has gone round again
  bool guided = false;      // the last stretch by hand (GuidesDown)
  bool parks = false, parks_in_vain = false;  // from the runway to the very place, into a hangar: see ParksAt
  float parks_within = 0;
  int parks_tries = 0, parks_legs = 0;
  bool leg = false;  // only a part of the way: the ground round the place is not there yet
  uint32_t parks_since = 0;
  float pitch = 0, roll = 0;
};
std::array<Pilot, kMaxPlayers> g_pilots;

// The game's pilots come in level, 40 m up, as far as the point they are told is the beginning, and only from there go
// down. So they are told one well before the runway: they touch down on its first third.
Vec ComesDownFrom(const Pilot& p) { return p.a - p.way * p.down + Vec{0, 0, p.over}; }

struct Jumper {
  enum Step : uint8_t { kNone, kOut, kFalls, kDown } step = kNone;
  uint32_t at = 0, again = 0, state = kNone, state_at = 0;
  Vec to, open, last;  // and from where the ground is lowest there
};
std::array<Jumper, kMaxPlayers> g_jumpers;

float Dot2D(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y; }
float Turned(float from, float to) { return std::remainder(to - from, 360.0f); }
float Towards(float from, float want, float most) { return from + std::clamp(want - from, -most, most); }

// The runway next to a place, from the end that leaves the place in its farther half. Where there is none, the nearest one
// that a plane can wait on for those who come to it.
bool RunwayAt(const Vec& to, Pilot& p) {
  constexpr float kBeside = 420.0f, kInReach = 4500.0f;
  const Runway* best = nullptr;
  float least = kInReach;
  for (const Runway& r : kRunways) {
    const float length = Distance2D(r.a, r.b), along = std::clamp(Dot2D(to - r.a, r.b - r.a) / length, 0.0f, length);
    if (const float away = Distance2D(to, r.a + (r.b - r.a) * (along / length)); away < least && (away < kBeside || !r.one_way)) least = away, best = &r;
  }
  if (!best) return false;
  p.far_off = least > kBeside;
  const float length = Distance2D(best->a, best->b), along = Dot2D(to - best->a, best->b - best->a) / length;
  const bool turned = !best->one_way && along < 0.5f * length;
  p.a = turned ? best->b : best->a;
  const Vec end = turned ? best->a : best->b;
  p.length = length, p.way = (end - p.a) * (1.0f / length), p.over = best->over, p.down = best->down, p.touch = best->touch, p.one_way = best->one_way;
  p.stop = best->one_way ? std::min(along + 28.0f, length - 20.0f) : std::clamp(turned ? length - along : along, 0.55f * length, length - 6.0f);
  return true;
}

}  // namespace

// Down where there is a way in and none out: what stands there stays there.
bool NoWayUpFrom(const Game& g, uint32_t vehicle) {
  if (!g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {vehicle})}) || AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) > 4.0f) return false;
  const Vec at = g.Coords(vehicle);
  for (const Runway& r : kRunways) {
    if (!r.one_way) continue;
    const float length = Distance2D(r.a, r.b), along = std::clamp(Dot2D(at - r.a, r.b - r.a) / length, 0.0f, length);
    if (Distance2D(at, r.a + (r.b - r.a) * (along / length)) < 45.0f) return true;
  }
  return false;
}

namespace {

// Where a plane stands already the next one stops before it.
void StopBefore(const Mission& m, Pilot& p) {
  for (int spots = 0; spots < 4; spots++) {
    bool taken = false;
    for (uint32_t v = 0; v < 30 && !taken; v++) {
      const uint32_t other = m.Vehicle(v);
      if (!other || other == p.vehicle) continue;
      const Vec off = m.g.Coords(other) - p.a;
      const float along = Dot2D(off, p.way);
      taken = std::fabs(off.x * p.way.y - off.y * p.way.x) < 15.0f && std::fabs(off.z) < 6.0f && along > p.stop - 22.0f && along < p.stop + 16.0f;
    }
    if (!taken) return;
    p.stop -= 24.0f;
  }
}

// Parked beside a runway, or across it: where they begin their run and which way, the longer one. False when they stand
// in line already, or when there is none near: then it goes straight on.
bool StartAt(const Vec& at, float heading, Pilot& p) {
  for (const Runway& r : kRunways) {
    const float length = Distance2D(r.a, r.b);
    const Vec way = (r.b - r.a) * (1.0f / length);
    const float along = Dot2D(at - r.a, way), aside = std::fabs((at - r.a).x * way.y - (at - r.a).y * way.x);
    if (r.one_way || aside > 90 || along < -90 || along > length + 90) continue;
    const float off = std::fabs(Turned(heading, HeadingOf(way)));
    if (aside < 14 && ((off < 12 && length - along > 300) || (off > 168 && along > 300))) return false;
    p.start = r.a + way * std::clamp(along, 25.0f, length - 25.0f), p.start_way = along > 0.5f * length ? way * -1.0f : way;
    return true;
  }
  return false;
}

void SetSpeed(const Game& g, uint32_t vehicle, float speed) { g.Call(kSetVehicleForwardSpeed, {vehicle, F(speed)}); }

bool SomeoneAt(const Game& g, uint32_t vehicle, uint32_t ped) { return g.Call(kIsPedInVehicle, {ped, vehicle, 0}) != 0; }

// The run for the start, straight on from where they stand.
struct Start {
  uint32_t vehicle = 0, since = 0, held = 0, seen_at = 0, moved_at = 0;
  Vec from, was;
};
std::array<Start, kMaxPlayers> g_starts;

struct Clearing {
  uint32_t plane = 0, thing = 0, since = 0, drives_since = 0, told_at = 0, tries = 0, seen_at = 0, hindered = 0;
  bool done = false;
  Vec to, stood;
};
std::array<Clearing, kMaxPlayers> g_clearings;
std::array<uint32_t, kMaxPlayers> g_cushioned{};

// Whether a plane fits through there: nothing stands or is parked between its wing tips.
bool ApronFree(const Game& g, uint32_t plane, const Vec& a, const Vec& b, float half) {
  constexpr uint32_t kMapCarsAndThings = 1 | 2 | 16;
  const Vec way = b - a, beside = Vec{way.y, -way.x, 0} * (1.0f / std::max(1.0f, Distance2D(a, b)));
  for (const float up : {0.9f, 2.0f})
    for (const float side : {0.0f, -1.0f, 1.0f, -0.5f, 0.5f})
      if (const Vec off = beside * (side * half) + Vec{0, 0, up}; !LineFree(g, a + off, b + off, plane, 7, kMapCarsAndThings)) return false;
  return true;
}

// Another plane that is about to go, nearer to the runway, or running on it: after that one.
bool MateFirst(const Game& g, uint32_t player, const Pilot& p, const Vec& at, uint32_t now) {
  const float left = Distance2D(at, p.start);
  for (uint32_t q = 1; q <= g_match.bots.size(); q++) {
    const Pilot& o = g_pilots[q];
    const Start& run = g_starts[q];
    if (q == player || !o.vehicle || o.vehicle == p.vehicle || !g.Exists(o.vehicle) || !SomeoneAt(g, o.vehicle, g_match.bots[q - 1].ped)) continue;
    const Vec there = g.Coords(o.vehicle);
    if (o.step == Pilot::kTaxies && Distance2D(there, at) < 55.0f)
      if (const float his = Distance2D(there, o.start); his < left - 1.0f || (his < left + 1.0f && q < player)) return true;
    if (o.step == Pilot::kFlies && run.vehicle == o.vehicle && run.since && now - run.seen_at < 1500 && Distance2D(there, at) < 150.0f) return true;
  }
  return false;
}

// Burnt-out wrecks lie on the apron and on the runway after a fight. Where the player is not looking they are shoved to the side.
void ShovesWrecks(const Mission& m, const Pilot& p, const Vec& at) {
  const Game& g = m.g;
  const auto off = [](const Vec& o, const Vec& a, const Vec& b) {
    const float length = std::max(1.0f, Distance2D(a, b)), part = std::clamp(Dot2D(o - a, b - a) / (length * length), 0.0f, 1.0f);
    return Distance2D(o, a + (b - a) * part);
  };
  const Vec end = p.start + p.start_way * 750.0f, beside{p.start_way.y, -p.start_way.x, 0};
  for (uint32_t v = 0; v < 30; v++) {
    const uint32_t wreck = m.Vehicle(v);
    if (!wreck || wreck == p.vehicle || g.Call(kIsVehicleDriveable, {wreck, 0})) continue;
    const Vec there = g.Coords(wreck);
    if (std::fabs(there.z - at.z) > 6.0f || std::min(off(there, at, p.start), off(there, p.start, end)) > 15.0f || (g.OnScreen(there, 4.0f) && Distance(there, g_match.viewer) < 150.0f)) continue;
    const float side = Dot2D(there - p.start, beside) < 0 ? -1.0f : 1.0f;
    for (const float far : {32.0f, 45.0f, -32.0f, -45.0f}) {
      const Vec to = there + beside * (side * far);
      if (!g.Call(kGetGroundZ, {F(to.x), F(to.y), F(there.z + 4.0f), g.Scratch()})) continue;
      const float ground = AsFloat(rd(g.base, g.Scratch()));
      if (std::fabs(ground - there.z) > 4.0f || off(to, at, p.start) < 20.0f) continue;
      g.Call(kSetEntityCoords, {wreck, F(to.x), F(to.y), F(ground + 0.8f), 1, 0, 0, 1});
      REXLOG_INFO("[online] the wreck of vehicle {} is shoved from the planes' way, {:.0f} m", v, far);
      break;
    }
  }
}

// Slow bumps on the ground do not hurt their plane: somebody at the stick would have stopped in time. Not any more in the
// air, or for the next one who gets in.
void Cushion(const Game& g, uint32_t player, uint32_t vehicle) {
  constexpr uint32_t kSetEntityProofs = 0x82C9C1A8;
  uint32_t& c = g_cushioned[player];
  if (c == vehicle) return;
  if (c && g.Exists(c)) g.Call(kSetEntityProofs, {c, 0, 0, 0, 0, 0, 0, 0, 0});
  c = vehicle;
  if (c) g.Call(kSetEntityProofs, {c, 0, 1, 1, 1, 0, 0, 0, 0});  // nor what a wing tip knocks over: fuel stands about there
  SparesAgain();
}

// Out of a hangar and between trucks and other planes: the corners to roll by, the next one last, and none when there is no
// way that is wide enough for the wings. Close to where it is parked it may be tighter: it got in there somehow.
std::vector<Vec> ApronWay(const Game& g, uint32_t plane, const Vec& at, const Vec& to, float heading, float half) {
  constexpr float kStep = 5.0f;
  constexpr int kReach = 15, kSide = 2 * kReach + 1, kFirst = kReach * kSide + kReach;
  struct Cell {
    float cost = 1e9f;
    int from = -1;
    bool done = false;
  };
  static std::array<Cell, kSide * kSide> cells;
  cells.fill({});
  cells[kFirst].cost = 0;
  const auto place = [&](int i) { return at + Vec{kStep * float(i % kSide - kReach), kStep * float(i / kSide - kReach), 0}; };
  const auto wide = [&](const Vec& from) { return Distance2D(from, at) < 9.0f ? 0.7f * half : half; };
  for (int looked = 0; looked < 350; looked++) {
    int best = -1;
    float least = 1e8f;
    for (int i = 0; i < kSide * kSide; i++)
      if (!cells[size_t(i)].done && cells[size_t(i)].cost < 1e8f)
        if (const float whole = cells[size_t(i)].cost + Distance2D(place(i), to); whole < least) least = whole, best = i;
    if (best < 0) return {};
    cells[size_t(best)].done = true;
    const Vec here = place(best);
    if (ApronFree(g, plane, here, to, wide(here))) {
      std::vector<Vec> way{here}, corners;
      for (int i = best; (i = cells[size_t(i)].from) >= 0;) way.push_back(place(i));
      // From the end of it, which is where they stand: always as far as one gets in a straight line.
      for (size_t i = way.size() - 1; i > 0;) {
        size_t far = 0;
        while (far + 1 < i && !ApronFree(g, plane, way[i], way[far], wide(way[i]))) far++;
        corners.push_back(way[i = far]);
      }
      std::reverse(corners.begin(), corners.end());
      return corners;
    }
    for (int i = 0; i < 9; i++) {
      const int x = best % kSide + i % 3 - 1, y = best / kSide + i / 3 - 1;
      if (i == 4 || x < 0 || y < 0 || x >= kSide || y >= kSide) continue;
      Cell& c = cells[size_t(y * kSide + x)];
      const Vec there = place(y * kSide + x);
      const float turn = best == kFirst ? 0.12f * std::fabs(Turned(heading, HeadingOf(there - at))) : 0.0f, cost = cells[size_t(best)].cost + Distance2D(here, there) + turn;
      if (c.done || cost >= c.cost || !ApronFree(g, plane, here, there, wide(here))) continue;
      if (!g.Call(kGetGroundZ, {F(there.x), F(there.y), F(at.z + 3.0f), g.Scratch()}) || std::fabs(AsFloat(rd(g.base, g.Scratch())) - at.z) > 4.0f) continue;
      c.cost = cost, c.from = best;
    }
  }
  return {};
}

// Where a car or a truck can be driven to from where it stands, so that it is no longer between a and b.
bool AsideFrom(const Game& g, uint32_t thing, const Vec& a, const Vec& b, float half, Vec& to) {
  const Vec stood = g.Coords(thing);
  const float turn = AsFloat(g.Call(kGetEntityHeading, {thing})), length = std::max(1.0f, Distance2D(a, b));
  float least = 1e9f;
  for (const float far : {45.0f, 32.0f, 22.0f})
    for (int i = 0; i < 16; i++) {
      const float side = 22.5f * float(i) - 168.75f;
      const Vec there = stood + Vec{0, far, 0}.Turned((turn + side) * 0.01745329f);
      const float part = std::clamp(Dot2D(there - a, b - a) / (length * length), 0.0f, 1.0f), cost = std::fabs(side) + 2.0f * (45.0f - far);
      if (cost < least && Distance2D(there, a + (b - a) * part) > half + 7.0f && ApronFree(g, thing, stood, there, 1.4f)) least = cost, to = there;
    }
  return least < 1e8f;
}

// From between hangars, trucks and other planes to the runway. Where a car or a truck closes every way, that one is driven
// aside first.
void SeekWay(const Mission& m, uint32_t player, Pilot& p, const Vec& at, uint32_t now) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  constexpr uint32_t kGetModelDimensions = 0x82C88388;
  p.sought_at = now, p.corners.clear();
  const uint32_t low = g.Scratch(), high = low + 16;
  g.Call(kGetModelDimensions, {g.Call(kGetEntityModel, {p.vehicle}), low, high});
  const float half = std::clamp(std::max(-AsFloat(rd(g.base, low)), AsFloat(rd(g.base, high))) + 0.6f, 3.0f, 24.0f);
  const Vec start = p.start + Vec{0, 0, std::max(0.0f, at.z - p.start.z)};
  if (std::fabs(Turned(p.heading, HeadingOf(start - at))) < 100.0f && ApronFree(g, p.vehicle, at, start, half)) return;
  p.corners = ApronWay(g, p.vehicle, at, start, p.heading, half);
  if (!p.corners.empty()) {
    std::string way;
    for (size_t i = p.corners.size(); i-- > 0;) way += " " + std::to_string(int(p.corners[i].x)) + "," + std::to_string(int(p.corners[i].y));
    REXLOG_INFO("[online] {} rolls from {:.0f} {:.0f} round by{}, wings {:.0f} m to each side", bot.name, at.x, at.y, way, half);
    return;
  }
  REXLOG_INFO("[online] {} sees no free way over the apron from {:.0f} {:.0f}, wings {:.0f} m to each side", bot.name, at.x, at.y, half);
  Clearing& c = g_clearings[player];
  if (c.plane == p.vehicle && c.hindered > 3) return;
  const Vec way = (start - at) * (1.0f / std::max(1.0f, Distance2D(start, at))), beside{way.y, -way.x, 0};
  float nearest = Distance2D(start, at) + 8.0f;
  uint32_t thing = 0;
  Vec to;
  for (uint32_t v = 0; v < 30; v++) {
    const uint32_t other = m.Vehicle(v);
    if (!other || other == p.vehicle || Flies(g, other) || IsTrailer(g, other) || !g.Call(kIsVehicleDriveable, {other, 0}) || !g.Call(kIsVehicleSeatFree, {other, kNone})) continue;
    const Vec off = g.Coords(other) - at;
    if (const float along = Dot2D(off, way); along > -half && along < nearest && std::fabs(Dot2D(off, beside)) < half + 4.0f && AsideFrom(g, other, at, start, half, to)) nearest = along, thing = other;
  }
  if (!thing) return;
  const Vec stood = g.Coords(thing);
  const uint32_t before = c.plane == p.vehicle ? c.hindered : 0;
  c = {}, c.plane = p.vehicle, c.thing = thing, c.stood = stood, c.since = c.seen_at = std::max(now, 1u), c.hindered = before + 1;
  AsideFrom(g, thing, at, start, half, c.to);
  REXLOG_INFO("[online] {} drives what stands in the plane's way aside, {:.0f} m from it, to {:.0f} {:.0f}", bot.name, Distance2D(stood, at), c.to.x, c.to.y);
}

// To the runway at the pace of someone who runs, into its direction; then see RollsOff. For every frame.
// Where aircraft stand wing to wing no way between them is free, and a touch blows up both.
void PassesOthers(const Mission& m, uint32_t player, uint32_t vehicle, const Vec& at, uint32_t now) {
  static std::array<uint32_t, kMaxPlayers> next{};
  if (int32_t(now - next[player]) < 0) return;
  next[player] = now + 300;
  const Game& g = m.g;
  for (uint32_t v = 0; v < 30; v++)
    if (const uint32_t other = m.Vehicle(v); other && other != vehicle && Flies(g, other) && Distance2D(g.Coords(other), at) < 45.0f && AsFloat(g.Call(kGetEntitySpeed, {other})) < 6.0f)
      g.Call(kSetEntityNoCollisionEntity, {vehicle, other, 0}), g.Call(kSetEntityNoCollisionEntity, {other, vehicle, 0});
}

void Taxi(const Mission& m, uint32_t player, Pilot& p, const Vec& at, float seconds, uint32_t now) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  Cushion(g, player, p.vehicle);
  PassesOthers(m, player, p.vehicle, at, now);
  if (const Clearing& c = g_clearings[player]; (c.plane == p.vehicle && c.thing) || (!p.in_place && MateFirst(g, player, p, at, now))) {
    p.speed = Towards(p.speed, 0.0f, 6.0f * seconds), p.moved_at = now;
    SetSpeed(g, p.vehicle, p.speed);
    return;
  }
  if (!p.sought_at) ShovesWrecks(m, p, at);
  if (Distance2D(at, p.was) > 3.0f) p.was = at, p.moved_at = now;
  const float left = Distance2D(at, p.start);
  if (p.back_until && int32_t(p.back_until - now) > 0) {
    p.speed = Towards(p.speed, -2.0f, 4.0f * seconds);
    SetSpeed(g, p.vehicle, p.speed);
    return;
  }
  if (p.back_until) {
    p.back_until = 0, p.speed = 0, p.sought_at = 0;
    if (p.parks) {  // another way from here
      p.step = Pilot::kStands, p.parks = false, p.corners.clear();
      SetSpeed(g, p.vehicle, 0.0f);
      return;
    }
  }
  if (p.sought_at && now - p.moved_at > 5000 && now - p.sought_at > 5000 && !p.in_place) p.back_until = now + 3500;  // up against something
  if (!p.sought_at) SeekWay(m, player, p, at, std::max(now, 1u));
  while (!p.corners.empty() && Distance2D(at, p.corners.back()) < 3.5f) p.corners.pop_back();
  if (p.parks) {
    if (p.leg && p.corners.empty()) {
      p.step = Pilot::kStands, p.parks = p.leg = false, p.speed = std::min(p.speed, 3.0f);
      SetSpeed(g, p.vehicle, p.speed);
      return;
    }
    const bool home = std::min(left, Distance2D(g.Coords(bot.ped), p.start)) < p.parks_within;
    if (home || now - p.moved_at > 25000 || now - p.parks_since > 180000) {
      p.step = Pilot::kStands, p.asked_at = 0, p.parks = false, p.parks_in_vain = !home, p.speed = 0;
      SetSpeed(g, p.vehicle, 0.0f);
      if (home) REXLOG_INFO("[online] {} has parked at {:.0f} {:.0f}", bot.name, at.x, at.y);
      else REXLOG_WARN("[online] {} HELPED: does not get on over the apron at {:.0f} {:.0f}, and it counts from there, {:.0f} m from the place", bot.name, at.x, at.y, left);
      return;
    }
  }
  p.in_place |= !p.parks && left < 7.0f && p.corners.empty();
  const float off = Turned(p.heading, HeadingOf(p.in_place ? p.start_way : !p.corners.empty() ? p.corners.back() - at : p.start - at));
  const float want = std::fabs(off) > 60 ? 1.5f : std::fabs(off) > 20 || InTheWay(g, p.vehicle) ? 3.0f : std::clamp(0.3f * left, 3.0f, 8.0f);
  p.speed = Towards(p.speed, want, 4.0f * seconds);
  p.heading += std::clamp(off, -24.0f * seconds, 24.0f * seconds);
  g.Call(kSetEntityHeading, {p.vehicle, F(p.heading)});
  SetSpeed(g, p.vehicle, p.speed);
  if (p.in_place && std::fabs(off) < 1.5f) {
    p.step = Pilot::kFlies;
    REXLOG_INFO("[online] {} is on the runway at {:.0f} {:.0f}, heading {:.0f}", bot.name, at.x, at.y, p.heading);
  } else if (now - p.moved_at > 25000) {
    p.step = Pilot::kFlies;
    REXLOG_WARN("[online] SKIPPED: {} does not get to the runway, {:.0f} m from it, and starts where it is", bot.name, left);
  }
}

// The first kilometre after that: there are hills behind most of the runways.
struct Climb {
  uint32_t vehicle = 0, since = 0, told_at = 0;
};
std::array<Climb, kMaxPlayers> g_climbs;

}  // namespace

// The highest there is on the way, trees and all, from the game's own map of heights.
float HighestOn(const Game& g, const Vec& from, const Vec& to) {
  constexpr uint32_t kGetApproxHeightForPoint = 0x82CE5630;
  float most = -10;
  for (int i = 0; i <= 6; i++) {
    const Vec at = from + (to - from) * (float(i) / 6.0f);
    most = std::max(most, AsFloat(g.Call(kGetApproxHeightForPoint, {F(at.x), F(at.y)})));
  }
  return most;
}

bool InTheWay(const Game& g, uint32_t vehicle) {
  constexpr uint32_t kGetModelDimensions = 0x82C88388, kIsPositionOccupied = 0x82CA4D60;
  const uint32_t low = g.Scratch(), high = low + 16;
  g.Call(kGetModelDimensions, {g.Call(kGetEntityModel, {vehicle}), low, high});
  const float nose = AsFloat(rd(g.base, high + 4)), turn = AsFloat(g.Call(kGetEntityHeading, {vehicle})) * 0.01745329f, away = nose + 5.0f;
  const Vec at = g.Coords(vehicle) + Vec{-std::sin(turn) * away, std::cos(turn) * away, 0};
  return g.Call(kIsPositionOccupied, {F(at.x), F(at.y), F(at.z), F(4.5f), 0, 1, 0, 0, 0, vehicle, 0}) != 0;
}

namespace {

// True until they are in the air. The pilot pulls up by themselves; the push most kinds of plane need is given here, as it
// has been tried with all the planes of the heists. (TakesOff is for the jobs of team against team.)
bool RollsOff(const Game& g, Bot& bot, uint32_t player, const Vec& at, float height, uint32_t now) {
  Start& s = g_starts[player];
  const float speed = AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle}));
  const bool goes_on = s.vehicle == bot.vehicle && now - s.seen_at < 2000;
  if (height > 7.0f || (height > 3.5f && speed > 35.0f)) {
    Cushion(g, player, 0);
    if (goes_on && s.since) {
      g.Call(kControlLandingGear, {bot.vehicle, 1});
      REXLOG_INFO("[online] {} is in the air after {:.0f} m and {} s", bot.name, Distance2D(at, s.from), (now - s.since) / 1000);
      g_climbs[player] = {bot.vehicle, std::max(now, 1u)};
      bot.doing = Doing::kNothing;
    }
    s = {};
    return false;
  }
  Cushion(g, player, bot.vehicle);
  if (!goes_on || !s.since) {  // or an earlier start that came to nothing
    const float way = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle}));
    s = {bot.vehicle, std::max(now, 1u), 0, now, now, at, at};
    g.Call(kSetVehicleEngineOn, {bot.vehicle, 1, 1});
    const Vec far = at + Vec{0, 1500, 220}.Turned(way * 0.01745329f);
    g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(far.x), F(far.y), F(far.z), 4, F(65.0f), F(1.0f), F(-1.0f), 150, 80});
    REXLOG_INFO("[online] {} rolls for take-off at {:.0f} {:.0f}, heading {:.0f}", bot.name, at.x, at.y, way);
  }
  if (Distance2D(at, s.was) > 3.0f) s.was = at, s.moved_at = now;
  // Something before the nose: at walking pace, so that it is pushed aside and not run into.
  const bool held = speed < 14.0f && InTheWay(g, bot.vehicle);
  if (held) s.held += now - s.seen_at;
  s.seen_at = now;
  if (now - s.moved_at > 25000 || now - s.since > 120000) {  // it does not give way
    g.Call(kSetEntityCoords, {bot.vehicle, F(at.x), F(at.y), F(at.z + 120.0f), 1, 0, 0, 1});
    SetSpeed(g, bot.vehicle, 60.0f);
    REXLOG_WARN("[online] {} HELPED: lifted off, {} s on the ground and {:.0f} m from where the run began", bot.name, (now - s.since) / 1000, Distance2D(at, s.from));
    return true;
  }
  const float want = held ? 3.0f : std::min(62.0f, 6.0f + 0.007f * float(now - s.since - s.held));
  if (speed < want || (held && speed > want + 1.0f)) SetSpeed(g, bot.vehicle, want);
  return true;
}

// True as long as they have to gain height before they turn to where they are going: more or less straight on, to the
// side where the ground is lowest.
bool ClimbsAway(const Game& g, Bot& bot, uint32_t player, const Vec& at, uint32_t now) {
  constexpr float kAhead = 1500.0f, kClear = 90.0f;
  Climb& c = g_climbs[player];
  if (!c.since || c.vehicle != bot.vehicle) return false;
  const float heading = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle}));
  const auto ahead = [&](float turn) { return at + Vec{0, kAhead, 0}.Turned((heading + turn) * 0.01745329f); };
  const float before = HighestOn(g, at, ahead(0));
  if (at.z > before + kClear || now - c.since > 40000) {
    REXLOG_INFO("[online] {} has climbed to {:.0f} m in {} s, {:.0f} m over what lies ahead", bot.name, at.z, (now - c.since) / 1000, at.z - before);
    c = {};
    bot.doing = Doing::kNothing;
    return false;
  }
  if (c.told_at && now - c.told_at < 2500) return true;
  c.told_at = std::max(now, 1u);
  float least = 1e9f, up = 0;
  Vec to;
  for (const float turn : {0.0f, 25.0f, -25.0f, 50.0f, -50.0f, 80.0f, -80.0f}) {
    const Vec there = ahead(turn);
    const float highest = HighestOn(g, at, there), cost = highest + 0.4f * std::fabs(turn);
    if (cost < least) least = cost, up = highest, to = there;
  }
  to.z = std::max(at.z + 160.0f, up + 1.8f * kClear);
  g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), 4, F(55.0f), F(1.0f), F(-1.0f), uint32_t(int(to.z)), 90});
  return true;
}

}  // namespace

// A plane is parked with a truck or a car before its nose. Whoever is to fly it drives that aside first, with the trailer
// that stands behind it, as a person has to; whatever cannot be driven is pushed later (see RollsOff).
bool ClearsTheWay(const Mission& m, uint32_t player, uint32_t plane, uint32_t now) {
  constexpr uint32_t kAttachToTrailer = 0x82D4F2E0, kStraight = 1u << 24 | 4 | 16 | 32, kDriverSeat = kNone;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Clearing& c = g_clearings[player];
  if (c.plane != plane) c = {}, c.plane = plane;
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (c.done) return false;
  if (in == plane && (!AtTheControls(g, bot, plane) || AsFloat(g.Call(kGetEntitySpeed, {plane})) > 2.0f)) return false;
  const auto ahead = [&](uint32_t of) {
    const float turn = AsFloat(g.Call(kGetEntityHeading, {of})) * 0.01745329f;
    return Vec{-std::sin(turn), std::cos(turn), 0};
  };
  const Vec here = g.Coords(plane), way = ahead(plane);
  if (!c.thing) {
    if (Distance(g.Coords(bot.ped), here) > 60.0f) return false;  // still on the way
    c.done = !g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {plane})}) || AsFloat(g.Call(kGetHeightAboveGround, {plane})) > 4.0f || c.tries > 2;
    float least = 60.0f;
    for (uint32_t v = 0; v < 30 && !c.done; v++) {
      const uint32_t other = m.Vehicle(v);
      if (!other || other == plane || Flies(g, other) || IsTrailer(g, other) || !g.Call(kIsVehicleDriveable, {other, 0})) continue;
      const Vec off = g.Coords(other) - here;
      const float along = Dot2D(off, way);
      if (along < 4 || along > least || std::fabs(off.x * way.y - off.y * way.x) > 9 || !g.Call(kIsVehicleSeatFree, {other, kDriverSeat})) continue;
      least = along, c.thing = other;
    }
    if (!c.thing) {
      c.done = true;
      return false;
    }
    // The way its own nose points, and if that is no way out, to the side.
    const Vec there = g.Coords(c.thing);
    const auto aside = [&](const Vec& v) { return (v - here).x * way.y - (v - here).y * way.x; };
    c.to = there + ahead(c.thing) * 55.0f;
    if (std::fabs(aside(c.to)) < 26.0f) c.to = here + way * (least + 12.0f) + Vec{way.y, -way.x, 0} * (aside(there) < 0 ? -38.0f : 38.0f);
    AsideFrom(g, c.thing, here, here + way * 60.0f, 14.0f, c.to);
    c.since = c.seen_at = now, c.drives_since = 0, c.tries++;
    REXLOG_INFO("[online] {} clears the way: something stands {:.0f} m before the plane", bot.name, least);
  }
  if (now - c.seen_at > 3000) {  // a fight came between
    c.since += now - c.seen_at;
    if (c.drives_since) c.drives_since += now - c.seen_at;
  }
  c.seen_at = now;
  const bool over = now - c.since > 90000 || !g.Exists(c.thing) || !g.Call(kIsVehicleDriveable, {c.thing, 0});
  if (in == plane) {  // got in before they saw it: out again
    if (now - c.told_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, plane, 0}), c.told_at = std::max(now, 1u), bot.boarding_at = 0, bot.doing = Doing::kNothing;
    return true;
  }
  if (!over && in != c.thing && !c.drives_since) {
    Board(m, player, c.thing, kDriverSeat, now);
    return true;
  }
  if (!over && in == c.thing && !c.drives_since) {
    c.drives_since = std::max(now, 1u);
    for (uint32_t v = 0; v < 30; v++) {
      const uint32_t trailer = m.Vehicle(v);
      if (trailer && IsTrailer(g, trailer) && Distance2D(g.Coords(trailer) + ahead(trailer) * 6.0f, g.Coords(c.thing)) < 5.5f) g.Call(kAttachToTrailer, {c.thing, trailer, F(1.0f)});
    }
  }
  if (in == c.thing && in) {
    if (!over && Distance2D(g.Coords(c.thing), c.to) > 9.0f && now - c.drives_since < 25000) {
      if (!c.told_at || now - c.told_at > 6000) {
        c.told_at = now;
        g.Call(kTaskVehicleDriveToCoord, {bot.ped, c.thing, F(c.to.x), F(c.to.y), F(c.to.z), F(9.0f), F(1.0f), 0, kStraight, F(4.0f), F(8.0f)});
        bot.doing = Doing::kGoing, bot.tasked_at = now;
      }
      return true;
    }
    if (Halt(g, bot, now) && now - c.told_at > 3000) g.Call(kTaskLeaveVehicle, {bot.ped, c.thing, 0}), c.told_at = now;
    return true;
  }
  const Vec off = g.Coords(c.thing) - here;
  if (c.hindered ? Distance2D(g.Coords(c.thing), c.stood) > 10.0f : std::fabs(off.x * way.y - off.y * way.x) > 9) REXLOG_INFO("[online] {} the way is free, {} s", bot.name, (now - c.since) / 1000);
  else if (!g.Exists(c.thing) || !g.Call(kIsVehicleDriveable, {c.thing, 0})) REXLOG_INFO("[online] {} cannot drive it away any more, it is a wreck", bot.name);
  else REXLOG_WARN("[online] SKIPPED: {} has not cleared the way before the plane", bot.name);
  c.thing = 0, c.told_at = 0, bot.vehicle = 0, bot.lent = false, bot.boarding_at = 0, bot.doing = Doing::kNothing;
  return true;
}

bool Flies(const Game& g, uint32_t vehicle) {
  const uint32_t model = vehicle ? g.Call(kGetEntityModel, {vehicle}) : 0;
  return model && (g.Call(kIsThisModelAPlane, {model}) || g.Call(kIsThisModelAHeli, {model}));
}

// Flies to a place, or lands there; called all the time. True when they are there: over it, or
// standing on the ground.
// A helicopter with its rotor turning stays where it is only as long as somebody holds it there.
void StandsThere(const Game& g, uint32_t player, uint32_t now) {
  constexpr uint32_t kLandThere = 20, kLandOnArrival = 32;
  struct Stand {
    uint32_t vehicle = 0, told_at = 0;
    Vec at;
  };
  static std::array<Stand, kMaxPlayers> stands;
  const Bot& bot = g_match.bots[player - 1];
  Stand& s = stands[player];
  const uint32_t vehicle = bot.vehicle;
  const Vec at = g.Coords(vehicle);
  if (s.vehicle != vehicle || Distance2D(s.at, at) > 25.0f) s = {vehicle, 0, at};
  const float away = Distance2D(s.at, at), speed = AsFloat(g.Call(kGetEntitySpeed, {vehicle}));
  if (now - s.told_at < 2500 || (s.told_at && away < 1.5f && speed < 0.5f && AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) < 3.2f)) return;
  if (s.told_at) REXLOG_INFO("[online] {}'s helicopter moves, {:.1f} m from where it stood, {:.1f} m/s, and is put down again", bot.name, away, speed);
  s.told_at = std::max(now, 1u);
  g.Call(kTaskHeliMission, {bot.ped, vehicle, 0, 0, F(s.at.x), F(s.at.y), F(s.at.z), kLandThere, F(8.0f), F(1.0f), F(-1.0f), 0, 0, F(-1.0f), kLandOnArrival});
}

// Is there water over the ground there, and where is its surface?
bool Wet(const Game& g, const Vec& at, float& surface) {
  if (!g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(at.z + 30.0f), g.Scratch()})) return false;
  surface = AsFloat(rd(g.base, g.Scratch()));
  const float ground = g.Call(kGetGroundZ, {F(at.x), F(at.y), F(std::max(at.z, surface) + 20.0f), g.Scratch()}) ? AsFloat(rd(g.base, g.Scratch())) : at.z;
  return surface > ground + 0.5f && std::fabs(surface - at.z) < 25.0f;
}

bool FlyTo(const Mission& m, uint32_t player, const Vec& goal, float radius, bool stops, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Pilot& p = g_pilots[player];
  const uint32_t vehicle = bot.vehicle;
  const bool plane = g.Call(kIsThisModelAPlane, {bot.vehicle_model}) != 0;
  Vec to = goal;
  if (stops && !plane)  // a helicopter that comes down on water is lost: it stays over it
    if (float surface; Wet(g, to, surface)) stops = false, to.z = surface + 7.0f;
  if (p.vehicle != vehicle || p.stops != stops || Distance(p.goal, to) > (stops && p.step != Pilot::kFlies ? 60.0f : 12.0f)) {
    const float off = Distance2D(g.Coords(vehicle), to);
    // (A helicopter that has not left the ground yet and is there already does not go up only to come down again.)
    const bool stood = stops && ((p.vehicle == vehicle && p.step == Pilot::kStands && off < std::max(radius, 60.0f)) ||
                                 (!plane && off < 12.0f && AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) < 4.0f && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 2.0f));
    const Pilot::Step step = stood ? Pilot::kStands : Pilot::kFlies;
    Pilot next;
    next.vehicle = vehicle, next.goal = to, next.stops = stops, next.step = step;
    if (stops && plane) RunwayAt(to, next);
    // Whoever they are to meet has moved a little, or the job goes on while they come down: the runway is still the same,
    // and so is all they have done to get there.
    if (p.vehicle == vehicle && p.stops && stops && p.length > 0 && next.length > 0 && Distance2D(next.a, p.a) < 1.0f) {
      p.goal = to, p.far_off = next.far_off;
    } else {
      p = next;
      REXLOG_INFO("[online] {} flies {:.0f} m to {:.0f} {:.0f} {:.0f}{}", bot.name, Distance(g.Coords(vehicle), to), to.x, to.y, to.z,
                  !stops ? "" : p.far_off ? ", lands on the nearest runway" : p.length > 0 ? ", lands on a runway" : ", lands");
    }
  }
  const Vec at = g.Coords(vehicle);
  if (p.step == Pilot::kStands) {
    if (plane || AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) < 6.0f) {
      if (!plane) StandsThere(g, player, now);
      else if (now - p.asked_at > 4000) g.Call(kTaskVehicleTempAction, {bot.ped, vehicle, 1, 6000}), p.asked_at = now;
      return !p.far_off;
    }
    p.step = Pilot::kFlies;
  }
  if (p.step == Pilot::kRolls || p.step == Pilot::kTurns || p.step == Pilot::kTaxies) return false;  // PilotFrame does it
  const float height = AsFloat(g.Call(kGetHeightAboveGround, {vehicle}));
  if (plane && stops && p.step == Pilot::kFlies && height < 3.5f && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 3.0f && Distance2D(at, to) < std::max(radius, 60.0f)) {
    p.step = Pilot::kStands;  // has not left yet
    return true;
  }
  if (!stops && Distance2D(at, to) < radius && std::fabs(at.z - to.z) < std::max(40.0f, radius)) {
    if (plane) return true;
    if (now - p.asked_at > 5000)  // stays there
      g.Call(kTaskHeliMission, {bot.ped, vehicle, 0, 0, F(to.x), F(to.y), F(to.z), 4, F(12.0f), F(2.0f), F(-1.0f), uint32_t(int(to.z)), 20, F(-1.0f), 0}), p.asked_at = now;
    return true;
  }
  if (plane && p.step == Pilot::kFlies && !p.looked && height < 3.5f && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 12.0f) {
    p.looked = true, p.heading = AsFloat(g.Call(kGetEntityHeading, {vehicle}));
    if (StartAt(at, p.heading, p)) {
      p.step = Pilot::kTaxies, p.speed = 0, p.was = at, p.moved_at = now, p.in_place = false, p.corners.clear(), p.back_until = 0, p.sought_at = 0;
      g.Call(kSetVehicleEngineOn, {vehicle, 1, 1});
      g.Call(kClearPedTasks, {bot.ped});
      REXLOG_INFO("[online] {} rolls to the runway, {:.0f} m, to start towards {:.0f}", bot.name, Distance2D(at, p.start), HeadingOf(p.start_way));
      return false;
    }
  }
  if (plane && p.step == Pilot::kFlies && RollsOff(g, bot, player, at, height, now)) {
    p.asked_at = 0;
    return false;
  }
  if (plane && p.step == Pilot::kFlies && ClimbsAway(g, bot, player, at, now)) {
    p.asked_at = 0;
    return false;
  }
  if (plane && stops && p.length > 0) {
    const float along = Dot2D(at - p.a, p.way), aside = std::fabs((at - p.a).x * p.way.y - (at - p.a).y * p.way.x);
    const float off = std::fabs(Turned(AsFloat(g.Call(kGetEntityHeading, {vehicle})), HeadingOf(p.way)));
    if (p.step == Pilot::kLands) {
      if (height < 2.6f && along > -120.0f) {
        g.Call(kClearPedTasks, {bot.ped});
        StopBefore(m, p);
        p.step = Pilot::kRolls, p.speed = AsFloat(g.Call(kGetEntitySpeed, {vehicle})), p.heading = HeadingOf(p.way);
        REXLOG_INFO("[online] {} is down at {:.0f} of {:.0f} m, stops at {:.0f}", bot.name, along, p.length, p.stop);
        return false;
      }
      if (now - p.said_at > 6000) {
        p.said_at = now;
        REXLOG_INFO("[online] {} comes down: {:.0f} m along, {:.0f} aside, {:.0f} over the ground, {:.0f} m/s", bot.name, along, aside, height, AsFloat(g.Call(kGetEntitySpeed, {vehicle})));
      }
      if (along < 0.75f * p.length && off < 60.0f) {
        // Told again only as long as the beginning lies before them: later they would turn round for it.
        if (now - p.asked_at > 12000 && along < -p.down - 120.0f) {
          const Vec end = p.a + p.way * (p.touch > 0 ? p.touch : p.length), from = ComesDownFrom(p);
          g.Call(kTaskPlaneLand, {bot.ped, vehicle, F(from.x), F(from.y), F(from.z), F(end.x), F(end.y), F(end.z)});
          p.asked_at = now;
        }
        return false;
      }
      REXLOG_INFO("[online] {} goes round again: {:.0f} m along, {:.0f} aside, {:.0f} up", bot.name, along, aside, height);
      p.step = Pilot::kFlies, p.asked_at = 0, p.rounds++;
    }
    // To a point well before the runway, then along its line and down.
    const Vec before = p.a - p.way * 2100.0f;
    if (!p.inbound && along < -1300.0f && (Distance2D(at, before) < 420.0f || (aside < 160.0f && off < 50.0f))) p.inbound = true, p.asked_at = 0;
    if (p.inbound && along > -420.0f) p.inbound = false, p.asked_at = 0;  // too late: round again
    if (p.inbound && along > -1500.0f && aside < 26.0f && off < 9.0f) {
      const Vec end = p.a + p.way * (p.touch > 0 ? p.touch : p.length), from = ComesDownFrom(p);
      g.Call(kControlLandingGear, {vehicle, 0});
      g.Call(kTaskPlaneLand, {bot.ped, vehicle, F(from.x), F(from.y), F(from.z), F(end.x), F(end.y), F(end.z)});
      p.step = Pilot::kLands, p.asked_at = now;
      const bool jet = bot.vehicle_model == Joaat("besra") || bot.vehicle_model == Joaat("lazer") || bot.vehicle_model == Joaat("hydra");
      p.guided = p.touch > 0 || (!p.one_way && (jet || p.rounds > 0));
      p.speed = AsFloat(g.Call(kGetEntitySpeed, {vehicle})), p.heading = AsFloat(g.Call(kGetEntityHeading, {vehicle})), p.pitch = AsFloat(g.Call(kGetEntityPitch, {vehicle})), p.roll = 0;
      REXLOG_INFO("[online] {} is lined up: {:.0f} m to go, {:.0f} aside, {:.0f} up{}", bot.name, -along, aside, height, p.guided ? ", held on the slope" : "");
      return false;
    }
    if (now - p.asked_at < (p.inbound ? 900u : 5000u)) return false;
    p.asked_at = now;
    const float ahead = std::min(-60.0f, along + 520.0f);
    Vec next = p.inbound ? p.a + p.way * ahead + Vec{0, 0, std::max(p.over > 0 ? p.over + 40.0f : 0.0f, 14.0f - 0.1f * ahead)} : before + Vec{0, 0, Distance2D(at, before) > 1400.0f ? 380.0f : 230.0f};
    if (!p.inbound || ahead < -650.0f) {  // hills before the runway
      const float far = Distance2D(at, next);
      next.z = std::max(next.z, HighestOn(g, at, far > 900.0f ? at + (next - at) * (900.0f / far) : next) + 60.0f);
    }
    g.Call(kTaskPlaneMission, {bot.ped, vehicle, 0, 0, F(next.x), F(next.y), F(next.z), 4, F(p.inbound ? 48.0f : HasWing(m, player) ? 52.0f : 60.0f), F(1.0f), F(-1.0f), uint32_t(std::max(40, int(next.z))), p.inbound ? 20u : 70u});
    return false;
  }
  if (!plane && stops && height < 3.2f && Distance2D(at, to) <= 90.0f && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 2.0f) {
    p.step = Pilot::kStands;
    REXLOG_INFO("[online] {} has landed, {:.0f} m from there", bot.name, Distance2D(at, to));
    return true;
  }
  if (now - p.asked_at < 5000) return false;
  p.asked_at = now;
  if (plane && stops && Distance2D(at, to) < 1500.0f) {
    static uint32_t said = 0;
    if (now - said > 60000) {
      said = now;
      REXLOG_WARN("[online] SKIPPED: {} has no runway at {:.0f} {:.0f} and circles", bot.name, to.x, to.y);
    }
  }
  if (plane) {
    // Over the roofs and hills on a long way, and down only towards its end.
    const float far = Distance2D(at, to);
    const float up = std::max({to.z, far > 1400.0f ? 380.0f : 130.0f, HighestOn(g, at, far > 1200.0f ? at + (to - at) * (1200.0f / far) : to) + 60.0f});
    g.Call(kTaskPlaneMission, {bot.ped, vehicle, 0, 0, F(to.x), F(to.y), F(up), 4, F(HasWing(m, player) ? 52.0f : 62.0f), F(1.0f), F(-1.0f), uint32_t(int(up)), 100});
    return false;
  }
  constexpr uint32_t kGo = 4, kLandThere = 20, kLandOnArrival = 32;
  const float left = Distance2D(at, to);
  if (!stops || left > 90.0f || (height > 60.0f && at.z > to.z + 60.0f)) {  // coming down slowly is for the last bit
    const float up = std::max(stops ? to.z + 35.0f : to.z, left > 700.0f ? 230.0f : 0.0f);  // over the roofs
    g.Call(kTaskHeliMission, {bot.ped, vehicle, 0, 0, F(to.x), F(to.y), F(up), kGo, F(left > 250 ? 45.0f : 22.0f), F(5.0f), F(-1.0f), uint32_t(std::max(40, int(up))), left > 700.0f ? 60u : 25u, F(-1.0f), 0});
    p.asked_at -= left > 250 ? 0 : 3000;
    return false;
  }
  if (p.step != Pilot::kLands) p.step = Pilot::kLands, p.over_since = 0;
  g.Call(kTaskHeliMission, {bot.ped, vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kLandThere, F(12.0f), F(2.0f), F(-1.0f), 0, 0, F(-1.0f), kLandOnArrival});
  p.asked_at += 6000;
  return false;
}

// Landed beside the place where the plane is to go: over the apron and into the hangar, as the job has it. True when it
// stands there.
bool ParksAt(const Mission& m, uint32_t player, const Vec& place, float radius, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Pilot& p = g_pilots[player];
  const Vec at = g.Coords(bot.vehicle);
  const float left = Distance2D(at, place), within = std::max(4.0f, 0.6f * radius);
  if (p.vehicle != bot.vehicle || p.step != Pilot::kStands || p.parks_in_vain || left < std::max(within, radius) || left > 900.0f || std::fabs(at.z - place.z) > 9.0f) return true;
  constexpr uint32_t kGetModelDimensions = 0x82C88388;
  const uint32_t low = g.Scratch(), high = low + 16;
  g.Call(kGetModelDimensions, {bot.vehicle_model, low, high});
  const float half = std::clamp(std::max(-AsFloat(rd(g.base, low)), AsFloat(rd(g.base, high))) + 1.2f, 3.0f, 24.0f);
  std::vector<Vec> corners;
  // The game has the ground only round about them: nearer first, straight at it or round what stands there, and then look.
  const bool known = left < 170.0f && g.Call(kGetGroundZ, {F(place.x), F(place.y), F(place.z + 3.0f), g.Scratch()});
  int found = known ? WayOverApron(g, bot, place, half, now, corners) : -1;
  if (!found) return false;
  p.leg = false;
  if (found < 0 && left > 55.0f && p.parks_legs < 8) {
    const Vec way = (place - at) * (1.0f / left);
    for (const float far : {std::min(left - 45.0f, 100.0f), std::min(left - 45.0f, 60.0f), 35.0f}) {
      const Vec to = Vec{at.x + way.x * far, at.y + way.y * far, at.z};
      if (ApronFree(g, bot.vehicle, at, to, half)) corners = {to};
      else corners = ApronWay(g, bot.vehicle, at, to, AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})), half);
      if (!corners.empty()) break;
    }
    if (!corners.empty()) p.leg = true, p.parks_legs++, p.parks_tries--, found = 1;
    if (p.leg) REXLOG_INFO("[online] {} rolls {:.0f} m nearer first, to {:.0f} {:.0f}", bot.name, Distance2D(at, corners.front()), corners.front().x, corners.front().y);
  }
  if (found < 0 || ++p.parks_tries > 4) {
    p.parks_in_vain = true, p.parks_legs = p.parks_tries = 0;
    REXLOG_WARN("[online] {} HELPED: no way over the apron from {:.0f} {:.0f}, and it counts from there, {:.0f} m from the place", bot.name, at.x, at.y, left);
    return true;
  }
  p.step = Pilot::kTaxies, p.parks = true, p.parks_within = within, p.parks_since = now, p.start = place, p.start_way = (place - at) * (1.0f / left);
  p.speed = 0, p.heading = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})), p.was = at, p.moved_at = now, p.in_place = false, p.corners = std::move(corners), p.back_until = 0, p.sought_at = std::max(now, 1u);
  g.Call(kSetVehicleEngineOn, {bot.vehicle, 1, 1});
  g.Call(kClearPedTasks, {bot.ped});
  REXLOG_INFO("[online] {} rolls on to the place, {:.0f} m, from {:.0f} {:.0f}", bot.name, left, at.x, at.y);
  return false;
}

bool Cushioned(uint32_t vehicle) { return vehicle && std::find(g_cushioned.begin(), g_cushioned.end(), vehicle) != g_cushioned.end(); }

// Down on the nearest runway, and what they came for is somewhere else.
bool WaitsFarOff(uint32_t player) { return g_pilots[player].step == Pilot::kStands && g_pilots[player].far_off; }

// Up and away again, or just at the controls: what they stood for is over.
void LeaveGround(uint32_t player) { g_pilots[player] = {}; }

// The game's own way straight down takes minutes over a slope (46 m in six of them). When it is over the place and still
// up after a while, they let it sink by hand, slower towards the ground.
void SinksOnto(const Game& g, const Bot& bot, Pilot& p, uint32_t now) {
  if (!g.Exists(p.vehicle) || !bot.ped || !SomeoneAt(g, p.vehicle, bot.ped) || g.Call(kIsThisModelAPlane, {bot.vehicle_model})) return;
  const Vec at = g.Coords(p.vehicle), left = p.goal - at;
  if (Distance2D(at, p.goal) > 24.0f) return void(p.over_since = 0);  // it may hang a dozen metres beside the place for minutes
  if (!p.over_since) p.over_since = std::max(now, 1u);
  const float height = AsFloat(g.Call(kGetHeightAboveGround, {p.vehicle}));
  if (now - p.over_since < 7000 || height < 2.9f) return;
  const float most = height > 12.0f ? 3.0f : 1.5f;
  const auto aside = [most](float v) { return F(std::clamp(0.4f * v, -most, most)); };
  const bool beside = Distance2D(at, p.goal) > 9.0f && height < 15.0f;  // first over it, then the last bit down
  const float sinks = beside ? 0.0f : -std::clamp(0.3f * height, 0.9f, 4.5f);
  g.Call(kSetEntityVelocity, {p.vehicle, aside(left.x), aside(left.y), F(sinks)});
}

// The game's own landing loses jets: ten metres over the runway they open the throttle and are off again, for ever. Those,
// and whoever has gone round once, are held on a slope of four degrees down to the runway, slower and level at its end.
void GuidesDown(const Game& g, const Bot& bot, Pilot& p, float seconds) {
  if (!g.Exists(p.vehicle) || !bot.ped || !SomeoneAt(g, p.vehicle, bot.ped) || seconds <= 0) return;
  // Steeper where frames of cranes stand before the runway: thirty metres up over the last of them.
  const bool steep = p.touch > 0;
  const float slope = steep ? 0.12f : 0.07f, touches = steep ? p.touch : 90.0f, falls = steep ? 16.0f : 9.0f;
  const Vec off = g.Coords(p.vehicle) - p.a, right{p.way.y, -p.way.x, 0};
  const float along = Dot2D(off, p.way), aside = Dot2D(off, right), height = AsFloat(g.Call(kGetHeightAboveGround, {p.vehicle}));
  if (along > 0.75f * p.length) return;
  p.speed = Towards(p.speed, along < -350.0f ? 46.0f : along < -40.0f ? (steep ? 36.0f : 40.0f) : steep ? 30.0f : 33.0f, 6.0f * seconds);
  const float up = std::max(1.0f, (touches - along) * slope), across = std::clamp(-0.35f * aside, -5.0f, 5.0f);
  const bool last = along > touches - 150.0f && height < (steep ? 18.0f : 25.0f);
  const float climb = !last ? std::clamp(0.9f * (up - off.z) - slope * p.speed, -falls, 3.0f) : steep ? -std::clamp(0.7f * height, 1.0f, 5.0f) : -std::clamp(0.45f * height, 0.8f, 4.0f);
  const Vec speed = p.way * p.speed + right * across + Vec{0, 0, climb};
  p.pitch = Towards(p.pitch, height < 9.0f ? 4.0f : std::atan2(climb, p.speed) * 57.29578f + 3.0f, 9.0f * seconds);
  p.roll = Towards(p.roll, across * 2.0f, 14.0f * seconds);
  p.heading += std::clamp(Turned(p.heading, HeadingOf(p.way)), -12.0f * seconds, 12.0f * seconds);
  g.Call(kSetEntityRotation, {p.vehicle, F(p.pitch), F(p.roll), F(p.heading), 2, 1});
  g.Call(kSetEntityVelocity, {p.vehicle, F(speed.x), F(speed.y), F(speed.z)});
}

// Rolling and turning are for every frame.
void PilotFrame(const Mission& m) {
  const Game& g = m.g;
  static uint32_t last = 0;
  const uint32_t now = g.Call(kGetNetworkTime, {});
  const float seconds = std::min(0.1f, 0.001f * float(now - last));
  last = now;
  for (uint32_t player = 1; player <= g_match.bots.size(); player++) {
    Pilot& p = g_pilots[player];
    const Bot& bot = g_match.bots[player - 1];
    if (p.step == Pilot::kLands && p.length == 0) SinksOnto(g, bot, p, now);
    if (p.step == Pilot::kLands && p.length > 0 && p.guided) GuidesDown(g, bot, p, seconds);
    if (p.step != Pilot::kRolls && p.step != Pilot::kTurns && p.step != Pilot::kTaxies) continue;
    if (!g.Exists(p.vehicle) || !bot.ped || !SomeoneAt(g, p.vehicle, bot.ped)) {
      p = {};
      continue;
    }
    const Vec at = g.Coords(p.vehicle);
    if (p.step == Pilot::kTaxies) {
      Taxi(m, player, p, at, seconds, now);
      continue;
    }
    const float along = Dot2D(at - p.a, p.way), left = p.stop - along;
    if (p.step == Pilot::kRolls) {
      // Along the middle, as fast as lets them stop there.
      const float want = left > 0 ? std::clamp(std::sqrt(2.0f * 5.0f * left), 4.0f, 60.0f) : 0.0f;
      p.speed = want < p.speed ? Towards(p.speed, want, 11.0f * seconds) : Towards(p.speed, std::min(want, 16.0f), 5.0f * seconds);
      const float aside = (at - p.a).x * p.way.y - (at - p.a).y * p.way.x;  // to the right of the middle
      const float steer = HeadingOf(p.way) + std::clamp(aside * 1.5f, -8.0f, 8.0f);
      p.heading += std::clamp(Turned(p.heading, steer), -20.0f * seconds, 20.0f * seconds);
      g.Call(kSetEntityHeading, {p.vehicle, F(p.heading)});
      SetSpeed(g, p.vehicle, p.speed);
      if (left >= 3.0f && p.speed >= 0.6f) continue;
      p.step = Pilot::kTurns, p.speed = 3.0f;
      if (!p.one_way) continue;
      p.step = Pilot::kStands, p.asked_at = 0;
      SetSpeed(g, p.vehicle, 0.0f);
      REXLOG_INFO("[online] {} has come to a stop at {:.0f} {:.0f}", bot.name, at.x, at.y);
      continue;
    }
    const float to = HeadingOf(p.way * -1.0f), turn = Turned(p.heading, to);
    p.heading += std::clamp(turn, -28.0f * seconds, 28.0f * seconds);
    g.Call(kSetEntityHeading, {p.vehicle, F(p.heading)});
    SetSpeed(g, p.vehicle, std::fabs(turn) < 4.0f ? 0.0f : 3.0f);
    if (std::fabs(turn) < 1.0f) {
      p.step = Pilot::kStands, p.asked_at = 0;
      REXLOG_INFO("[online] {} waits on the runway at {:.0f} {:.0f}", bot.name, at.x, at.y);
    }
  }
}

bool OverWater(const Game& g, const Vec& at) {
  float surface;
  return Wet(g, at, surface);
}

// A clear patch next to someone, for a helicopter to come down on: level under its skids, and nothing its rotor could
// strike. Where there is no such place, one that is only free right under it.
bool PatchNear(const Game& g, uint32_t vehicle, const Vec& near, const Vec& from, Vec& out) {
  constexpr uint32_t kGetModelDimensions = 0x82C88388;
  const uint32_t low = g.Scratch(), high = low + 16;
  g.Call(kGetModelDimensions, {g.Call(kGetEntityModel, {vehicle}), low, high});
  const float reach = std::clamp(std::max(-AsFloat(rd(g.base, low + 4)), AsFloat(rd(g.base, high + 4))) + 1.0f, 7.0f, 12.0f);
  const auto free = [&](const Vec& a, const Vec& b) {
    const uint32_t test = g.Call(0x82D14B88 /* START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE */, {F(a.x), F(a.y), F(a.z), F(b.x), F(b.y), F(b.z), 511, vehicle, 7});
    const uint32_t answer = g.Scratch();
    wr(g.base, answer, 0);
    g.Call(0x82D14D50 /* GET_SHAPE_TEST_RESULT */, {test, answer, answer + 16, answer + 32, answer + 48});
    return !rd(g.base, answer);
  };
  float best = 1e9f, second = 1e9f;
  Vec narrow;
  for (const float away : {16.0f, 26.0f, 40.0f, 58.0f}) {
    for (int i = 0; i < 12; i++) {
      const float turn = 0.5236f * float(i);
      Vec at = near + Vec{std::cos(turn) * away, std::sin(turn) * away, 0};
      if (!g.Call(kGetGroundZ, {F(at.x), F(at.y), F(near.z + 25.0f), g.Scratch()})) continue;
      at.z = AsFloat(rd(g.base, g.Scratch()));
      if (std::fabs(at.z - near.z) > 7.0f) continue;
      if (g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(at.z + 30.0f), g.Scratch()}) && AsFloat(rd(g.base, g.Scratch())) > at.z + 0.3f) continue;
      // Level, and nothing above it.
      bool level = true;
      for (int k = 0; k < 4 && level; k++) {
        const Vec edge = at + Vec{k == 0 ? 4.5f : k == 1 ? -4.5f : 0, k == 2 ? 4.5f : k == 3 ? -4.5f : 0, 0};
        level = g.Call(kGetGroundZ, {F(edge.x), F(edge.y), F(at.z + 12.0f), g.Scratch()}) && std::fabs(AsFloat(rd(g.base, g.Scratch())) - at.z) < 1.3f &&
                free(Vec{edge.x, edge.y, at.z + 45.0f}, Vec{edge.x, edge.y, at.z + 1.6f});
      }
      const float cost = Distance2D(at, from);
      if (!level || cost >= best) continue;
      bool wide = true;
      for (int k = 0; k < 4 && wide; k++) {  // a beach slopes, and what stands there slides into the sea
        const float side = k % 2 ? -11.0f : 11.0f;
        wide = !OverWater(g, at + Vec{k < 2 ? side : 0, k < 2 ? 0 : side, 0});
      }
      for (int k = 0; k < 10 && wide; k++) {
        const Vec tip = at + Vec{std::cos(0.62832f * float(k)) * reach, std::sin(0.62832f * float(k)) * reach, 0};
        wide = free(Vec{tip.x, tip.y, at.z + 45.0f}, Vec{tip.x, tip.y, at.z + 2.4f}) && free(Vec{at.x, at.y, at.z + 2.6f}, Vec{tip.x, tip.y, at.z + 2.6f}) &&
               free(Vec{at.x, at.y, at.z + 4.2f}, Vec{tip.x, tip.y, at.z + 4.2f});
      }
      if (wide) best = cost, out = at;
      else if (cost < second) second = cost, narrow = at;
    }
    if (best < 1e8f) return true;
  }
  if (second > 1e8f) return false;
  out = narrow;
  REXLOG_INFO("[online] no wide place to come down near {:.0f} {:.0f} {:.0f}: {:.0f} {:.0f}, {:.0f} m needed", near.x, near.y, near.z, out.x, out.y, reach);
  return true;
}

namespace {

// Out of an aircraft high up and down to a place under a parachute; true once they stand.
bool ComesDown(const Game& g, uint32_t ped, const std::string& name, Jumper& j, const Vec& to, uint32_t now) {
  constexpr uint32_t kJumpsOut = 4096, kPatience = 9000;
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {ped, 0});
  const Vec at = g.Coords(ped);
  if (j.step == Jumper::kNone) {
    g.Call(kGiveWeaponToPed, {ped, 0xFBAB5776 /* GADGET_PARACHUTE */, 1, 0, 0});
    g.Call(kSetEntityLoadCollisionFlag, {ped, 1});
    g.Call(kRemovePedFromGroup, {ped});
    // Whoever jumps from a fast plane does not get its tail in the back.
    if (in) g.Call(kSetEntityNoCollisionEntity, {ped, in, 0}), g.Call(kTaskLeaveAnyVehicle, {ped, 0, kJumpsOut});
    j.step = Jumper::kOut, j.at = now, j.state = kNone;
    REXLOG_INFO("[online] {} jumps from {:.0f} m, {:.0f} m from there", name, at.z, Distance2D(at, to));
    return false;
  }
  if (g.Dead(ped)) {
    if (j.state != 99) REXLOG_WARN("[online] {} has died on the way down, {:.0f} m up, cause {:08X} from {:X}", name, AsFloat(g.Call(kGetHeightAboveGround, {ped})), g.Call(0x82D0DB08, {ped}), g.Call(0x82D0DAC8, {ped}));
    j.state = 99;
    return false;
  }
  if (j.step == Jumper::kOut) {
    if (in && now - j.at < kPatience) return false;
    if (in) {  // the door did not let them out
      const Vec out = at + Vec{0, 0, -5.0f};
      g.Call(kClearPedTasksImmediately, {ped});
      g.Call(kSetEntityCoordsNoOffset, {ped, F(out.x), F(out.y), F(out.z), 0, 0, 0});
      REXLOG_WARN("[online] {} HELPED out of the door", name);
    }
    g.Call(kSetBlockingOfNonTemporaryEvents, {ped, 1});
    g.Call(kTaskParachute, {ped, 1, 1});
    g.Call(kForceAiUpdate, {ped, 1, 1});
    float least = 1e9f;
    for (int i = 0; i < 12; i++) {
      const Vec side = Vec{0, 110.0f, 0}.Turned(float(i) * 0.5235988f);
      const float highest = std::max({HighestOn(g, to, to + side * 2.0f), HighestOn(g, to, to + side.Turned(0.4f) * 2.0f), HighestOn(g, to, to + side.Turned(-0.4f) * 2.0f)});
      if (highest < least - 1.0f) least = highest, j.open = side;
    }
    j.step = Jumper::kFalls, j.at = j.again = j.state_at = now, j.last = at;
    return false;
  }
  if (j.step == Jumper::kFalls) {
    if (Distance(at, j.last) > 60.0f) REXLOG_WARN("[online] {} is suddenly at {:.0f} {:.0f} {:.0f}, was at {:.0f} {:.0f} {:.0f}", name, at.x, at.y, at.z, j.last.x, j.last.y, j.last.z);
    j.last = at;
    // Down over the open side, not over the hill behind the place: the lower, the closer.
    const Vec towards = to + j.open * std::clamp((at.z - to.z - 15.0f) / 200.0f, 0.0f, 1.0f);
    g.Call(kSetParachuteTarget, {ped, F(towards.x), F(towards.y), F(towards.z)});
    if (const uint32_t state = g.Call(kGetParachuteState, {ped}); state != j.state) {
      j.state = state, j.state_at = now;
      REXLOG_INFO("[online] {}: parachute {}, {:.0f} m up", name, int(state), AsFloat(g.Call(kGetHeightAboveGround, {ped})));
    }
    const float up = AsFloat(g.Call(kGetHeightAboveGround, {ped}));
    // Touches the ground and does not get out of the harness.
    constexpr uint32_t kLands = 3;
    if (j.state == kLands && up < 8.0f && now - j.state_at > 5000) {
      REXLOG_INFO("[online] {} gets out of the harness, {:.1f} m up, speed {:.1f}", name, up, AsFloat(g.Call(kGetEntitySpeed, {ped})));
      g.Call(kClearPedTasksImmediately, {ped});
      j.state_at = now;
      return false;
    }
    // It opens by itself as soon as they are out. When it does not, they pull it before the ground does.
    constexpr uint32_t kForceOpen = 0x82D0CB78, kStillClosed = 0;
    if (j.state == kStillClosed && up > 25.0f && now - j.state_at > 1500 && now - j.again > 700) {
      const uint32_t closed = now - j.state_at;
      j.again = now;
      REXLOG_INFO("[online] {}'s parachute is still closed, {:.0f} m up", name, up);
      g.Call(kGiveWeaponToPed, {ped, 0xFBAB5776, 1, 0, 0});
      if (closed > 3500 && closed < 5000) g.Call(kTaskParachute, {ped, 1, 1}), g.Call(kForceAiUpdate, {ped, 1, 1});
      else g.Call(kForceOpen, {ped});
    }
    const bool without = int(g.Call(kGetParachuteState, {ped})) < 0, down = Swims(g, ped) || (without && up < 4.0f);
    // Another order, or a fright, has taken the parachute's place: again, while there is room to open it.
    if (!down && without && up > 25.0f && now - j.again > 700) {
      constexpr uint32_t kTaskStatus = 0x82D3D380;
      j.again = now;
      REXLOG_INFO("[online] {} has let go of the parachute {:.0f} m up: enters {} follows {} fights {} sequence {}", name, up, g.Call(kTaskStatus, {ped, 0x950B6492}), g.Call(kTaskStatus, {ped, 0x2A89B8A7}),
                  g.Call(kTaskStatus, {ped, 0x2E85A751}), g.Call(kTaskStatus, {ped, 0x0E763797}));
      g.Call(kSetBlockingOfNonTemporaryEvents, {ped, 1});
      g.Call(kGiveWeaponToPed, {ped, 0xFBAB5776, 1, 0, 0});
      g.Call(kTaskParachute, {ped, 1, 1});
      g.Call(kForceAiUpdate, {ped, 1, 1});
    }
    if (!down && now - j.at < 240000) return false;
    if (!down) {  // hangs somewhere
      Vec near;
      if (!SafePlace(g, to, near) || Distance(near, to) > 25) near = to;
      g.Call(kClearPedTasksImmediately, {ped});
      g.Call(kSetEntityCoords, {ped, F(near.x), F(near.y), F(near.z), 1, 0, 0, 1});
    }
    REXLOG_INFO("[online] {} is on the ground {}, {:.0f} m from there", name, down ? "with the parachute" : "HELPED", Distance2D(at, to));
    j.step = Jumper::kDown;
  }
  return true;
}

}  // namespace

bool JumpTo(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Jumper& j = g_jumpers[player];
  if (j.step == Jumper::kNone) m.g.Call(kSetPedComponentVariation, {bot.ped, 5, 1, 0, 0});  // the bag
  if (j.step == Jumper::kDown) return true;
  j.to = to;
  if (!ComesDown(m.g, bot.ped, bot.name, j, to, now)) return false;
  bot.doing = Doing::kNothing;
  return true;
}

// The same for somebody of the job the crew has with them.
bool PersonJumps(const Game& g, uint32_t ped, const Vec& to, uint32_t now) {
  static uint32_t who = 0;
  static Jumper j;
  if (who != ped || (j.step == Jumper::kDown && AsFloat(g.Call(kGetHeightAboveGround, {ped})) > 60.0f)) who = ped, j = {};
  return j.step == Jumper::kDown || ComesDown(g, ped, "the one they have with them", j, to, now);
}

// No plane can wait near there for somebody.
bool FarFromRunway(const Vec& to) {
  Pilot p;
  return !RunwayAt(to, p) || p.far_off;
}

// Whether the helicopter they sit in comes down there by itself.
bool LandsNear(const Game& g, uint32_t vehicle, const Vec& to) {
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const Pilot& pilot = g_pilots[p];
    if (pilot.vehicle == vehicle && pilot.stops && Distance2D(pilot.goal, to) < 220.0f && AtTheControls(g, g_match.bots[p - 1], vehicle)) return true;
  }
  return false;
}

const Vec& JumpGoal(uint32_t player) { return g_jumpers[player].to; }
bool Jumps(uint32_t player) { return g_jumpers[player].step == Jumper::kOut || g_jumpers[player].step == Jumper::kFalls; }
void ForgetJump(uint32_t player) { g_jumpers[player] = {}; }

void ForgetPilot(uint32_t player) { g_pilots[player] = {}, g_jumpers[player] = {}, g_clearings[player] = {}, g_starts[player] = {}; }
void ForgetPilots() { g_pilots = {}, g_jumpers = {}, g_clearings = {}, g_starts = {}; }

}  // namespace gtav::online::bots
