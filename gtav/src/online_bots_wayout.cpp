// gtav - the way out on wheels from where no road leads: the upper floors of a car park, a walled yard; see online_bots.cpp.
//
// The game's own drivers know roads and what lies beside them, but not which ramp leads down from a roof. From where the car
// stands the ground round it is felt out, step by step and only where it fits through, until a step ends on a public road;
// then the car drives those steps.

#include <functional>
#include <queue>
#include <unordered_map>

#include "online_bots_errands.h"
#include "online_bots_game.h"
#include "online_bots_mission.h"

namespace gtav::online::bots {

namespace {

constexpr float kStep = 5.0f, kFarthest = 230.0f, kHalfWidth = 1.05f;
constexpr size_t kMostCells = 3000;
constexpr int kAtOnce = 30;  // the driver is asked four times a second

struct Cell {
  Vec at;
  int from = -1;
  float cost = 0;
  bool done = false;
  bool ledge = false;  // up onto it with the hands
};

struct Search {
  enum State { kIdle, kLooks, kDrives, kRests, kJumps } state = kIdle;
  uint32_t vehicle = 0, until = 0, begun = 0, told_at = 0, seen_at = 0, got_on_at = 0;
  int tries = 0;
  bool things = true;  // what stands about counts as a wall
  bool there = false;  // straight to where they want to get: it is near and may lie in the very yard they stand in
  // Into a barn, a hall, a walled yard: the lines along which a car gets to the place are felt out from there, and the way
  // leads to the beginning of one of them.
  struct Mouth {
    Vec at;
    float cost = 0;
  };
  bool in = false, arrived = false;
  std::vector<Mouth> mouths;
  int turn = 0;  // how many directions have been looked at
  std::array<float, 120> lines{};
  int best = -1, mouth = -1;
  float least = 1e9f;
  Vec origin, goal;
  float half = kHalfWidth, length = 5.0f;  // of the vehicle
  float wings = 0;                         // a plane's, to each side: over the apron with those
  std::vector<Cell> cells;
  std::unordered_map<uint64_t, int> index;
  std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> open;
  std::vector<Vec> way;
  size_t next = 0;
  // Over an edge and down, where nothing else leads away: which way, how fast at the edge, and how high they started.
  Vec jump;
  float jump_speed = 0, jump_from = 0;

  static uint64_t Key(const Vec& off) {
    const auto part = [](float v, float size) { return uint64_t(int64_t(std::lround(v / size)) + 4096) & 0xFFFF; };
    return part(off.x, kStep) << 32 | part(off.y, kStep) << 16 | part(off.z, 2.5f);
  }
  float Left(const Vec& at) const {
    if (!in) return there ? Distance2D(at, goal) : 0.0f;
    float left = 1e9f;
    for (const Mouth& m : mouths) left = std::min(left, Distance2D(at, m.at) + m.cost);
    return left;
  }
  void Begin(const Vec& at, bool with_things, bool all_the_way) {
    origin = at, things = with_things, there = all_the_way, in = arrived = false;
    best = mouth = -1, least = 1e9f, turn = 0, mouths.clear();
    cells.clear(), index.clear(), way.clear(), next = 0, open = {};
    cells.push_back({at, -1, 0, false}), index[Key({})] = 0, open.push({0.0f, 0});
  }
};
std::array<Search, kMaxPlayers> g_search;

bool RoadAt(const Game& g, const Vec& at) {
  constexpr uint32_t kPublic = 0;
  const uint32_t out = g.Scratch();
  if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, kPublic, F(3.0f), 0})) return false;
  const Vec road{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
  return Distance2D(road, at) < 7.0f && std::fabs(road.z - at.z) < 2.0f;
}

// The same for a plane: nothing between its wing tips, and level ground.
bool WingsPass(const Game& g, const Search& s, const Vec& from, const Vec& to, float half) {
  const float length = Distance2D(from, to);
  if (length < 0.5f || std::fabs(to.z - from.z) > 0.12f * length + 0.3f) return false;
  const Vec side = Vec{to.y - from.y, from.x - to.x, 0} * (half / length);
  for (const float up : {0.9f, 2.0f})
    for (const float edge : {0.0f, 1.0f, -1.0f, 0.5f, -0.5f})
      if (const Vec off = side * edge + Vec{0, 0, up}; !LineFree(g, from + off, to + off, s.vehicle, 7, 1 | 2 | 16)) return false;
  return true;
}

// Room for a car from one step to the next, over ground it can climb.
bool Fits(const Game& g, const Search& s, const Vec& from, float dx, float dy, Vec& to, float& harder) {
  constexpr float kHeadroom = 2.0f, kSteepest = 0.42f;
  to = {from.x + dx, from.y + dy, from.z};
  if (!g.Call(kGetGroundZ, {F(to.x), F(to.y), F(from.z + kHeadroom), g.Scratch()})) return false;
  to.z = AsFloat(rd(g.base, g.Scratch()));
  const float length = Distance2D(from, to);
  // Nor through a river: a car stands still in a metre of water, for good.
  if (g.Call(kGetWaterHeight, {F(to.x), F(to.y), F(to.z + 20.0f), g.Scratch()}) && AsFloat(rd(g.base, g.Scratch())) - to.z > 0.7f) return false;
  if (s.wings > 0) return harder = 0, WingsPass(g, s, from, to, Distance2D(from, s.origin) < 9.0f ? 0.75f * s.wings : s.wings);
  if (std::fabs(to.z - from.z) > kSteepest * length) return false;
  const uint32_t what = s.things ? 1 | 16 : 1;
  const Vec up{0, 0, 0.75f}, side = Vec{dy, -dx, 0} * (s.half / length);
  for (const float edge : {0.0f, 1.0f, -1.0f, 0.5f, -0.5f})  // a post is thin
    if (!LineFree(g, from + side * edge + up, to + side * edge + up, s.vehicle, 7, what)) return false;
  // A kerb or a low rail: the wheels may hang on it, so only where nothing else leads on.
  const Vec low{0, 0, 0.35f};
  harder = LineFree(g, from + low, to + low, s.vehicle, 7, what) ? 0.0f : 30.0f;
  // No drop between the two.
  const Vec middle = (from + to) * 0.5f;
  if (!g.Call(kGetGroundZ, {F(middle.x), F(middle.y), F(middle.z + kHeadroom), g.Scratch()})) return false;
  return std::fabs(AsFloat(rd(g.base, g.Scratch())) - middle.z) < 1.2f;
}

// Straight from here to a later step, with room to either side.
bool Straight(const Game& g, const Search& s, const Vec& at, const Vec& to) {
  const float length = Distance2D(at, to);
  if (s.wings > 0) return WingsPass(g, s, at, to, s.wings);
  if (length < 1.0f || std::fabs(to.z - at.z) > 0.25f * length + 0.8f) return false;
  const Vec up{0, 0, 0.75f}, side = Vec{to.y - at.y, at.x - to.x, 0} * ((s.half + 0.25f) / length);
  for (const float edge : {0.0f, 1.0f, -1.0f, 0.5f, -0.5f})
    if (!LineFree(g, at + side * edge + up, to + side * edge + up, s.vehicle, 7, s.things ? 1 | 16 : 1)) return false;
  const Vec low{0, 0, 0.35f};
  return LineFree(g, at + low, to + low, s.vehicle, 7, s.things ? 1 | 16 : 1);
}

// From the place outwards, every three degrees: how far a car could come from there, straight and on the ground. The middle
// of each opening is where they drive in. True when all round has been looked at.
bool Mouths(const Game& g, Search& s) {
  const int all = int(s.lines.size());
  const auto end = [&](int k, float far, Vec& to) {
    const float turn = 6.2831853f * float(k) / float(all);
    to = s.goal + Vec{std::cos(turn), std::sin(turn), 0} * far;
    if (!g.Call(kGetGroundZ, {F(to.x), F(to.y), F(s.goal.z + 1.5f + 0.15f * far), g.Scratch()})) return false;
    to.z = AsFloat(rd(g.base, g.Scratch()));
    const Vec middle = (s.goal + to) * 0.5f;
    if (!g.Call(kGetGroundZ, {F(middle.x), F(middle.y), F(middle.z + 2.0f), g.Scratch()})) return false;
    return std::fabs(AsFloat(rd(g.base, g.Scratch())) - middle.z) < 1.5f && Straight(g, s, s.goal, to);
  };
  constexpr float kLengths[] = {30.0f, 25.0f, 20.0f, 15.0f, 10.0f};
  const float wider = s.wings > 0 ? 2.0f : 1.0f;
  Vec to;
  for (int n = 0; n < 15 && s.turn < all; n++, s.turn++) {
    s.lines[s.turn] = 0;
    for (const float length : kLengths)
      if (const float far = length * wider; end(s.turn, far, to)) {
        s.lines[s.turn] = far;
        break;
      }
  }
  if (s.turn < all) return false;
  const auto open = [&](int k) { return s.lines[(k % all + all) % all] > 0; };
  int first = 0;
  while (first < all && open(first)) first++;
  const auto add = [&](int k) {
    k = (k % all + all) % all;
    if (s.lines[k] > 0 && end(k, s.lines[k], to)) s.mouths.push_back({to, s.lines[k] < 14.0f * wider ? 40.0f * wider : 30.0f * wider - s.lines[k]});
  };
  if (first == all) {  // it lies in the open
    for (int k = 0; k < all; k += 10) add(k);
    return true;
  }
  for (int k = first; k < first + all;) {
    if (!open(k)) {
      k++;
      continue;
    }
    int past = k;
    while (open(past)) past++;
    if (past - k <= 14) add((k + past - 1) / 2);
    else
      for (int at = k + 4; at < past - 3; at += 5) add(at);
    k = past;
  }
  return true;
}

// Some steps farther. True when it is over, with or without a way.
bool Spread(const Game& g, Search& s) {
  if (s.in && s.turn < int(s.lines.size())) {
    if (!Mouths(g, s)) return false;
    if (s.mouths.empty()) return true;
  }
  const auto ends = [&] {
    if (s.best < 0) return true;
    if (s.in) s.way.push_back(s.mouths[size_t(s.mouth)].at);
    for (int c = s.best; c >= 0; c = s.cells[c].from) s.way.push_back(s.cells[c].at);
    std::reverse(s.way.begin(), s.way.end());
    return true;
  };
  for (int n = 0; n < (s.wings > 0 ? 14 : kAtOnce); n++) {
    if (s.open.empty() || s.cells.size() > kMostCells || ((s.in || s.there) && s.open.top().first > s.least)) return ends();
    const int which = s.open.top().second;
    s.open.pop();
    if (s.cells[which].done) continue;
    s.cells[which].done = true;
    const Vec at = s.cells[which].at;
    const float cost = s.cells[which].cost;
    if (s.in) {
      for (size_t k = 0; k < s.mouths.size(); k++) {
        const Vec& m = s.mouths[k].at;
        const float far = Distance2D(at, m);
        if (far > 7.6f || std::fabs(at.z - m.z) > 3.0f || (far > 1.0f && !Straight(g, s, at, m))) continue;
        // Better to come along the line than across it.
        const Vec came = m - (s.cells[which].from >= 0 ? s.cells[s.cells[which].from].at : at), on = s.goal - m;
        const float turn = (came.x * on.x + came.y * on.y) / std::max(1.0f, Distance2D(came, {}) * Distance2D(on, {}));
        if (const float all = cost + far + s.mouths[k].cost + 12.0f * (1.0f - turn); all < s.least) s.least = all, s.best = which, s.mouth = int(k);
      }
    } else if (const Vec up{0, 0, 0.9f}; s.there && s.best < 0 && Distance2D(at, s.goal) < 7.0f && std::fabs(at.z - s.goal.z) < 4.0f && !LineFree(g, at + up, Vec{s.goal.x, s.goal.y, std::max(at.z, s.goal.z - 1.0f)} + up, s.vehicle, 7, 1)) {
      s.best = which, s.least = cost + 80.0f;  // a wall is in between: only when the way round it is a long one
    } else if (s.there ? Distance2D(at, s.goal) < 7.0f && std::fabs(at.z - s.goal.z) < 4.0f && LineFree(g, at + up, Vec{s.goal.x, s.goal.y, std::max(at.z, s.goal.z - 1.0f)} + up, s.vehicle, 7, 1) : RoadAt(g, at)) {
      for (int c = which; c >= 0; c = s.cells[c].from) s.way.push_back(s.cells[c].at);
      std::reverse(s.way.begin(), s.way.end());
      return true;
    }
    for (int dx = -1; dx <= 1; dx++)
      for (int dy = -1; dy <= 1; dy++) {
        if (!dx && !dy) continue;
        Vec to;
        float length = kStep * (dx && dy ? 1.4142f : 1.0f), harder = 0;
        if (!Fits(g, s, at, kStep * dx, kStep * dy, to, harder) || Distance2D(to, s.origin) > (s.wings > 0 ? 2.0f * kFarthest : kFarthest)) continue;
        length += harder;
        const auto [known, fresh] = s.index.try_emplace(Search::Key(to - s.origin), int(s.cells.size()));
        if (fresh) s.cells.push_back({to, which, cost + length, false});
        else if (Cell& c = s.cells[known->second]; c.done || c.cost <= cost + length) continue;
        else c.from = which, c.cost = cost + length, c.at = to;
        s.open.push({cost + length + s.Left(to), known->second});
      }
  }
  return false;
}

// The hold of a ship, a flat roof: no ramp leads down, and whoever has to get the car away from there takes a run and jumps.
// A side with room for the run, nothing in the way of the flight, and level dry ground below for what is left of the speed.
bool FindsJump(const Game& g, const Bot& bot, Search& s) {
  constexpr uint32_t kMapCarsAndThings = 1 | 2 | 16;
  constexpr float kPulls = 4.5f, kFastest = 15.0f, kDeepest = 22.0f;
  const Vec at = g.Coords(bot.vehicle);
  const auto ground = [&](const Vec& p, float from, float& z) { return g.Call(kGetGroundZ, {F(p.x), F(p.y), F(from), g.Scratch()}) && (z = AsFloat(rd(g.base, g.Scratch())), true); };
  float top;
  if (!ground(at, at.z + 1.0f, top)) return false;
  const float heading = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle}));
  float least = 1e9f;
  for (int k = 0; k < 24; k++) {
    const float turn = 0.2618f * float(k), off = std::fabs(std::remainder(float(k) * 15.0f - heading, 360.0f));
    if (off > 50.0f) continue;  // they stand between things: no room to turn round
    const Vec dir{-std::sin(turn), std::cos(turn), 0}, side{dir.y, -dir.x, 0};
    const auto clear = [&](const Vec& from, const Vec& to, float up) {
      for (const float edge : {0.0f, 1.0f, -1.0f})
        if (!LineFree(g, from + side * (edge * s.half) + Vec{0, 0, up}, to + side * (edge * s.half) + Vec{0, 0, up}, bot.vehicle, 7, kMapCarsAndThings)) return false;
      return true;
    };
    Vec last{at.x, at.y, top};
    float run = 0;
    bool edge = false;
    for (float d = 1.5f; d <= 60.0f && !edge; d += 1.5f) {
      Vec on = at + dir * d;
      if (!ground(on, last.z + 1.5f, on.z) || last.z - on.z > 1.5f) { edge = true; break; }
      if (!clear(last, on, 0.7f)) break;
      last = on, run = d;
    }
    if (!edge || run < 7.0f) continue;
    const float speed = std::min(kFastest, std::sqrt(2.0f * kPulls * run));
    Vec was = last + Vec{0, 0, 0.6f};
    float down = 0;
    bool lands = false;
    for (float t = 0.1f; t < 2.6f; t += 0.1f) {
      const Vec is{last.x + dir.x * speed * t, last.y + dir.y * speed * t, last.z + 0.6f - 4.9f * t * t};
      if (!clear(was, is, 0.0f)) {
        float z;  // the ground itself, or something that stands there
        lands = ground(is, was.z + 0.5f, z) && std::fabs(z - is.z) < 1.5f && (down = last.z - z) > 1.5f;
        was = {is.x, is.y, z};
        break;
      }
      was = is;
    }
    if (!lands || down > kDeepest) continue;
    bool level = !(g.Call(kGetWaterHeight, {F(was.x), F(was.y), F(was.z + 20.0f), g.Scratch()}) && AsFloat(rd(g.base, g.Scratch())) > was.z + 0.3f);
    for (const float on : {5.0f, 10.0f, 15.0f}) {
      float z;
      level = level && ground(was + dir * on, was.z + 2.0f, z) && std::fabs(z - was.z) < 1.0f;
    }
    if (!level || !clear(was, was + dir * 15.0f, 0.9f)) continue;
    const float cost = down + 0.3f * off - 0.2f * std::min(run, 20.0f);
    if (cost < least) least = cost, s.jump = dir, s.jump_speed = speed, s.jump_from = top;
  }
  return least < 1e8f;
}

// True while they are at it.
bool Jumps(const Game& g, Bot& bot, Search& s, uint32_t now) {
  constexpr uint32_t kStraight = 1u << 24, kIsVehicleOnAllWheels = 0x82D50260;
  const Vec at = g.Coords(bot.vehicle);
  const bool over = at.z < s.jump_from - 1.0f;
  if (over ? now - s.told_at > 1500 && g.Call(kIsVehicleOnAllWheels, {bot.vehicle}) : now - s.begun > 20000) {
    REXLOG_INFO("[online] {} {} at {:.0f} {:.0f} {:.0f}", bot.name, over ? "is down" : "does not come to jump", at.x, at.y, at.z);
    return bot.doing = Doing::kNothing, bot.detour = 0, false;
  }
  if (over) return now - s.told_at < 12000;
  s.told_at = now;  // since when they are in the air
  const float want = std::atan2(-s.jump.x, s.jump.y) * 57.29578f, heading = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})), off = std::remainder(want - heading, 360.0f);
  const float going = AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle}));
  if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 3000) {
    const Vec far = at + s.jump * 80.0f;
    g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(far.x), F(far.y), F(at.z), F(s.jump_speed + 5.0f), F(1.0f), 0, kStraight, F(2.0f), F(60.0f)});
    bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  }
  if (std::fabs(off) > 1.0f) g.Call(kSetEntityHeading, {bot.vehicle, F(heading + std::clamp(off, -8.0f, 8.0f))});
  if (std::fabs(off) < 12.0f && going < s.jump_speed) g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(std::min(s.jump_speed, going + 2.2f))});
  return true;
}

}  // namespace

bool LooksForWayOut(const Bot& bot) {
  const Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  return s.state == Search::kLooks && s.vehicle == bot.vehicle;
}

bool OnWayOut(const Bot& bot) {
  const Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  return (s.state == Search::kDrives || s.state == Search::kJumps) && s.vehicle == bot.vehicle;
}

namespace {

void Measure(const Game& g, const Bot& bot, Search& s) {
  constexpr uint32_t kGetModelDimensions = 0x82C88388;
  const uint32_t out = g.Scratch();
  g.Call(kGetModelDimensions, {bot.vehicle_model, out, out + 16});
  const auto size = [&](uint32_t i) { return AsFloat(rd(g.base, out + 16 + 4 * i)) - AsFloat(rd(g.base, out + 4 * i)); };
  s.half = std::clamp(0.5f * size(0), 0.8f, 1.45f), s.length = std::clamp(size(1), 3.0f, 14.0f);
}

}  // namespace

// To a place with walls round it, by the side that is open. WayOut does it from here on; when that is over, CameIn tells
// whether they stand before the opening, and from where the line leads in.
void LookForWayIn(const Game& g, Bot& bot, const Vec& to, uint32_t now) {
  Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  s = {}, s.vehicle = bot.vehicle, s.seen_at = s.begun = now;
  const Vec at = g.Coords(bot.vehicle);
  const auto ground = [&](const Vec& p) { return Vec{p.x, p.y, g.Call(kGetGroundZ, {F(p.x), F(p.y), F(p.z + 1.0f), g.Scratch()}) ? AsFloat(rd(g.base, g.Scratch())) : p.z - 0.6f}; };
  Measure(g, bot, s);
  s.goal = ground(to), s.state = Search::kLooks;
  s.Begin(ground(at), true, true);
  s.in = true;
  Halt(g, bot, now);
}

// For a plane that has landed: over the apron and into the hangar. 0 as long as it is looked for, then 1 with the corners,
// the next one last, or -1.
int WayOverApron(const Game& g, Bot& bot, const Vec& to, float half, uint32_t now, std::vector<Vec>& corners) {
  Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (s.state != Search::kLooks || !s.in || s.wings <= 0 || s.vehicle != bot.vehicle || Distance2D(s.goal, to) > 3.0f || now - s.seen_at > 3000) {
    LookForWayIn(g, bot, to, now);
    s.wings = half;
    return 0;
  }
  s.seen_at = now;
  if (!Spread(g, s)) return 0;
  REXLOG_INFO("[online] {} {} over the apron from {:.0f} {:.0f}, after {} places and {} ms: {} ways into it, {} steps, wings {:.0f} m to each side", bot.name, s.way.empty() ? "finds no way" : "finds the way", s.origin.x, s.origin.y, s.cells.size(), now - s.begun,
              s.mouths.size(), s.way.size(), half);
  s.state = Search::kIdle;
  if (s.way.empty()) return -1;
  corners.clear();
  for (size_t i = 0; i + 1 < s.way.size();) {
    size_t far = s.way.size() - 1;
    while (far > i + 1 && !Straight(g, s, s.way[i], s.way[far])) far--;
    corners.push_back(s.way[i = far]);
  }
  corners.push_back(s.goal);
  std::reverse(corners.begin(), corners.end());
  return 1;
}

bool LostWayIn(const Bot& bot) {
  const Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  return s.in && !s.arrived && s.state == Search::kIdle;
}

// The opening they are after, whether they get there or not.
void SawWayIn(const Bot& bot, Vec& at) {
  const Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (s.in && s.mouth >= 0 && size_t(s.mouth) < s.mouths.size()) at = s.mouths[size_t(s.mouth)].at;
}

bool CameIn(const Bot& bot, Vec& from) {
  const Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (!s.in || !s.arrived || s.mouth < 0) return false;
  return from = s.mouths[size_t(s.mouth)].at, true;
}

// True while they are at it. Asked every time a car wants to get on somewhere; it begins only for one that does not.
bool WayOut(const Game& g, Bot& bot, const Vec& to, uint32_t now) {
  constexpr uint32_t kRest = 60000;
  constexpr float kNear = 170.0f;
  const size_t player = size_t(&bot - g_match.bots.data()) % kMaxPlayers;
  Search& s = g_search[player];
  if (s.vehicle != bot.vehicle || now - s.seen_at > 20000 || now < s.begun) s = {}, s.vehicle = bot.vehicle;
  s.seen_at = now;
  const Vec at = g.Coords(bot.vehicle);
  const auto rest = [&](uint32_t how_long) { s.state = Search::kRests, s.until = now + how_long, s.cells.clear(), s.index.clear(), s.way.clear(), s.open = {}; };
  switch (s.state) {
    case Search::kRests:
      if (int32_t(now - s.until) < 0) return false;
      s.state = Search::kIdle;
      [[fallthrough]];
    case Search::kIdle: {
      if (!bot.detour || s.tries >= 5 || Distance2D(at, to) < 25.0f || g.Call(kIsThisModelABoat, {bot.vehicle_model}) || Flies(g, bot.vehicle)) return false;
      const uint32_t out = g.Scratch();
      constexpr uint32_t kPublic = 0;
      float off = 0;
      if (g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, kPublic, F(3.0f), 0})) off = std::fabs(AsFloat(rd(g.base, out + 8)) - at.z);
      if (bot.detour < (off > 4.0f ? 1 : 3)) return false;
      if (Distance2D(at, to) >= kNear && RoadAt(g, at)) return rest(kRest / 4), false;  // held up in the street
      float ground = at.z - 0.6f;
      if (g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 1.0f), out})) ground = AsFloat(rd(g.base, out));
      Measure(g, bot, s);
      s.begun = now, s.tries++, s.state = Search::kLooks, s.goal = to;
      s.Begin({at.x, at.y, ground}, true, Distance2D(at, to) < kNear);
      return Halt(g, bot, now), true;
    }
    case Search::kLooks:
      if (!Spread(g, s)) {
        if (now - bot.tasked_at > 2500) bot.doing = Doing::kNothing;  // the brakes come off by themselves
        return Halt(g, bot, now), true;
      }
      if (s.way.empty() && s.things && !s.in) {  // round what stands there is no way: through it
        s.Begin(s.origin, false, s.there);
        return true;
      }
      if (s.way.empty() && s.there && !s.in && Distance2D(at, to) > 40.0f) {  // not from here: over the roads, then
        s.Begin(s.origin, true, false);
        return true;
      }
      REXLOG_INFO("[online] {} {} from {:.0f} {:.0f} {:.0f}, after {} places and {} ms: {} steps to {:.0f} {:.0f} {:.0f}", bot.name, s.way.size() < 2 ? "finds no way out" : s.in ? "finds the way in" : s.there ? "finds the way there" : "finds a way out", s.origin.x, s.origin.y, s.origin.z,
                  s.cells.size(), now - s.begun, s.way.size(), s.way.empty() ? 0.0f : s.way.back().x, s.way.empty() ? 0.0f : s.way.back().y, s.way.empty() ? 0.0f : s.way.back().z);
      bot.doing = Doing::kNothing;
      if (s.way.empty() && !s.in && g.Call(kGetPedInVehicleSeat, {bot.vehicle, kNone, 0}) == bot.ped && FindsJump(g, bot, s)) {
        REXLOG_INFO("[online] {} takes a run and jumps from {:.0f} {:.0f} {:.0f} towards {:.0f} degrees, at {:.0f} m/s", bot.name, at.x, at.y, at.z, std::fmod(std::atan2(-s.jump.x, s.jump.y) * 57.29578f + 360.0f, 360.0f), s.jump_speed);
        s.state = Search::kJumps, s.begun = s.told_at = now;
        return true;
      }
      if (s.way.size() < 2) return rest(s.way.empty() ? 2 * kRest : kRest / 2), false;  // none, or the car is on a road already
      s.state = Search::kDrives, s.next = 1, s.got_on_at = now, s.until = now + 20000 + uint32_t(1500 * s.way.size()), s.told_at = 0;
      return true;
    case Search::kJumps:
      if (Jumps(g, bot, s, now)) return true;
      return s.state = Search::kIdle, s.tries = 0, false;
    case Search::kDrives: {
      if (s.there && Distance2D(s.goal, to) > 20.0f) return bot.doing = Doing::kNothing, s.state = Search::kIdle, false;  // it has moved
      const size_t before = s.next;
      for (size_t i = s.next; i < std::min(s.way.size(), s.next + 6); i++)
        if (Distance2D(at, s.way[i]) < (s.length > 7.0f ? 5.5f : 4.5f) && std::fabs(at.z - s.way[i].z) < 3.0f) s.next = i + 1;
      if (s.next != before) s.got_on_at = now;
      if (s.next >= s.way.size()) {
        REXLOG_INFO("[online] {} has come the way out to {:.0f} {:.0f} {:.0f}, after {} ms", bot.name, at.x, at.y, at.z, now - s.begun);
        bot.detour = 0, bot.nearer_at = now, bot.doing = Doing::kNothing, s.arrived = true;
        return rest(kRest / 2), false;
      }
      // As far ahead as it goes straight: a long truck cannot follow every corner of the steps.
      size_t aim = s.next;
      const Vec ground{at.x, at.y, at.z - 0.5f};
      if (before != s.next || !s.told_at || now - s.told_at >= 4000)
        for (size_t i = s.next + 1; i < std::min(s.way.size(), s.next + 6); i++)
          if (Straight(g, s, ground, s.way[i])) aim = i;
      const Vec& goal = s.way[aim];
      if (int32_t(now - s.until) > 0 || now - s.got_on_at > (s.length > 7.0f ? 16000 : 11000) || Distance2D(at, s.way[s.next]) > 25.0f || std::fabs(at.z - s.way[s.next].z) > 7.0f) {
        REXLOG_INFO("[online] {} is off the way out at {:.0f} {:.0f} {:.0f}, step {} of {}", bot.name, at.x, at.y, at.z, s.next, s.way.size());
        bot.doing = Doing::kNothing;
        return s.state = Search::kIdle, false;
      }
      if (before == s.next && bot.doing == Doing::kElsewhere && s.told_at && now - s.told_at < 4000) return true;
      constexpr uint32_t kStraight = 1u << 24 | 4 | 16 | 32;
      // Slower where it turns.
      const Vec in = goal - at, out = aim + 1 < s.way.size() ? s.way[aim + 1] - goal : in;
      const float turn = (in.x * out.x + in.y * out.y) / std::max(1.0f, Distance2D(in, {}) * Distance2D(out, {}));
      // The game's driver stands as soon as his nose is there, while a step counts for the middle: with a truck each would
      // wait for the other.
      const float left = Distance2D(in, {}), nose = s.length > 7.0f && left > 1.0f ? 0.5f * s.length / left : 0.0f;
      g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(goal.x + in.x * nose), F(goal.y + in.y * nose), F(goal.z), F(turn > 0.9f ? 8.0f : 5.0f), F(1.0f), 0, kStraight, F(2.0f), F(15.0f)});
      bot.goal = to, bot.asked = to, bot.leg_end = goal, bot.doing = Doing::kElsewhere, bot.tasked_at = s.told_at = std::max(now, 1u), bot.nearer_at = now;
      return true;
    }
  }
  return false;
}

// ---- the same on foot -----------------------------------------------------------------------------

namespace {

// Crates, bins and cars that stand where the game's own way leads, and a wall behind: finer steps, and people get through less.
struct Afoot {
  static constexpr float kPace = 1.25f, kHalf = 0.32f, kMost = 60.0f;
  enum State { kIdle, kLooks, kWalks } state = kIdle;
  uint32_t seen_at = 0, begun = 0, rests_until = 0, told_at = 0, got_on_at = 0;
  Vec stuck_at, goal, origin;
  uint32_t stuck_since = 0;
  int stuck = 0, tries = 0;
  bool wet = false;  // out of the water: from the surface up onto a quay, and on from there
  float surface = -1e6f;
  uint32_t pulls_at = 0;
  bool felt_none = false;
  std::vector<Cell> cells;
  std::unordered_map<uint64_t, int> index;
  std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> open;
  std::vector<Vec> way;
  std::vector<Vec> walls;  // where they could not get through although it looked open
  size_t next = 0;

  // Whether the way from one to the other leads by one of those.
  bool Walled(const Vec& from, const Vec& to) const {
    const Vec along = to - from;
    const float square = std::max(0.01f, along.x * along.x + along.y * along.y);
    for (const Vec& w : walls) {
      const float part = std::clamp(((w.x - from.x) * along.x + (w.y - from.y) * along.y) / square, 0.0f, 1.0f);
      if (Distance2D(from + along * part, w) < 0.6f && std::fabs(from.z - w.z) < 2.0f) return true;
    }
    return false;
  }
  static uint64_t Key(const Vec& off) {
    const auto part = [](float v, float size) { return uint64_t(int64_t(std::lround(v / size)) + 4096) & 0xFFFF; };
    return part(off.x, kPace) << 32 | part(off.y, kPace) << 16 | part(off.z, 1.5f);
  }
  void Clear() { cells.clear(), index.clear(), way.clear(), open = {}, next = 0; }
};
std::array<Afoot, kMaxPlayers> g_afoot;

// Free for someone's shoulders, at the knee and at the chest.
bool Passes(const Game& g, uint32_t ped, const Vec& from, const Vec& to) {
  constexpr uint32_t kSolid = 1 | 2 | 16;
  const float length = Distance2D(from, to);
  if (length < 0.05f) return true;
  const Vec side = Vec{to.y - from.y, from.x - to.x, 0} * (Afoot::kHalf / length);
  for (const float high : {0.5f, 1.25f})
    for (const float edge : {0.0f, 1.0f, -1.0f}) {
      const Vec by = side * edge + Vec{0, 0, high};
      if (!LineFree(g, from + by, to + by, ped, 7, kSolid)) return false;
    }
  return true;
}

}  // namespace

// Called when somebody on foot has had to step out of where they stood wedged.
void WedgedAgain(Bot& bot, const Vec& at, uint32_t now) {
  Afoot& a = g_afoot[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (!a.stuck_since || now - a.stuck_since > 90000 || Distance2D(at, a.stuck_at) > 12.0f) a.stuck_at = at, a.stuck_since = std::max(now, 1u), a.stuck = 0, a.walls.clear();
  a.stuck++;
}

namespace {

constexpr float kAfloat = 1.0f;  // how far below the surface the feet of someone who swims count

// The hands are on the edge: up over it, as anyone gets out of a basin.
void PullsUp(const Game& g, Bot& bot, Afoot& a, const Vec& at, uint32_t now) {
  constexpr uint32_t kTaskClimb = 0x82D30118, kSetEntityVelocity = 0x82C9C2A0, kIsPedClimbing = 0x82D0CC48;
  if (g.Call(kIsPedClimbing, {bot.ped})) return a.got_on_at = now, void();
  const Vec edge = a.way[a.next], in = edge - at;
  const float flat = std::max(0.1f, Distance2D(in, {}));
  if (!a.pulls_at || now - a.pulls_at > 12000) {
    a.pulls_at = std::max(now, 1u);
    g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(in))});
    g.Call(kTaskClimb, {bot.ped, 1});
    bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    return;
  }
  const uint32_t held = now - a.pulls_at;
  if (held < 2500) return;
  a.got_on_at = now - 2000;
  if (held > 8000) {
    g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoordsNoOffset, {bot.ped, F(edge.x), F(edge.y), F(edge.z + 1.0f), 0, 0, 0});
    REXLOG_WARN("[online] {} HELPED over an edge of {:.1f} m", bot.name, edge.z + 1.0f - at.z);
    a.pulls_at = 0;
    return;
  }
  const bool over = at.z - 1.0f > edge.z + 0.1f;
  g.Call(kSetEntityVelocity, {bot.ped, F(in.x / flat * (over ? 2.5f : 0.5f)), F(in.y / flat * (over ? 2.5f : 0.5f)), F(over ? 0.8f : 4.0f)});
}

}  // namespace

// True while they feel their way or walk it.
bool FeelsWay(const Game& g, Bot& bot, const Vec& at, const Vec& to, uint32_t now) {
  Afoot& a = g_afoot[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  const Vec feet{at.x, at.y, at.z - 1.0f};
  const auto over = [&](uint32_t rest) { a.Clear(), a.state = Afoot::kIdle, a.stuck = 0, a.rests_until = now + rest, bot.doing = Doing::kNothing, bot.nearer_at = now; };
  if (now - a.seen_at > 15000) a.Clear(), a.state = Afoot::kIdle;
  a.seen_at = now;
  if (a.state == Afoot::kIdle) {
    if (a.stuck < 4 || int32_t(now - a.rests_until) < 0 || Distance2D(at, to) < 2.5f) return false;
    a.Clear(), a.state = Afoot::kLooks, a.goal = to, a.origin = feet, a.begun = now;
    a.cells.push_back({feet, -1, 0, false}), a.index[Afoot::Key({})] = 0, a.open.push({0.0f, 0});
  }
  if (a.state == Afoot::kLooks) {
    int found = -1;
    bool ended = false;
    for (int n = 0; n < 40 && found < 0; n++) {
      if (a.open.empty() || a.cells.size() > (a.wet ? 3 * kMostCells : kMostCells)) { ended = true; break; }
      const int which = a.open.top().second;
      a.open.pop();
      if (a.cells[which].done) continue;
      a.cells[which].done = true;
      const Vec here = a.cells[which].at;
      const float cost = a.cells[which].cost, left = Distance2D(here, a.goal);
      if (a.wet && left < 1.6f && std::fabs(here.z + 1.0f - a.goal.z) < 1.2f) {
        found = which;
        break;
      }
      // There, or far enough round for the game to find the rest by itself.
      if (!a.wet && ((left < 2.0f && std::fabs(here.z + 1.0f - a.goal.z) < 2.5f) || (left < 6.5f && LineFree(g, here + Vec{0, 0, 1.0f}, a.goal, bot.ped, 7, 1 | 16)) ||
          (Distance2D(here, a.origin) > 22.0f && left < Distance2D(a.origin, a.goal) - 14.0f))) {
        found = which;
        break;
      }
      for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++) {
          if (!dx && !dy) continue;
          Vec next{here.x + Afoot::kPace * float(dx), here.y + Afoot::kPace * float(dy), here.z};
          const float length = Distance2D(here, next);
          const bool swims = a.wet && here.z < a.surface - 0.5f;
          bool pulls = false;
          if (swims && g.Call(kGetGroundZ, {F(next.x), F(next.y), F(a.surface + 2.0f), g.Scratch()})) next.z = AsFloat(rd(g.base, g.Scratch())), pulls = next.z > a.surface - 0.1f;
          if (!pulls) {
            if (g.Call(kGetGroundZ, {F(next.x), F(next.y), F(here.z + 1.2f), g.Scratch()})) next.z = AsFloat(rd(g.base, g.Scratch()));
            else if (swims) next.z = a.surface - kAfloat;
            else continue;
            if (a.wet) next.z = std::max(next.z, a.surface - kAfloat);
          }
          if (Distance2D(next, a.origin) > Afoot::kMost || a.Walled(here, next)) continue;
          // Up out of the water as far as arms reach, with nothing over them and room to stand.
          const Vec high{here.x, here.y, next.z};
          if (pulls ? !LineFree(g, here + Vec{0, 0, 1.0f}, high + Vec{0, 0, 1.6f}, bot.ped, 7, 1 | 2 | 16) || !Passes(g, bot.ped, high, next) : std::fabs(next.z - here.z) > 0.9f * length && !(swims && here.z < a.surface - kAfloat - 0.1f)) continue;
          // A slope or stairs rise evenly; a ledge or the side of a staircase does so all at once, and nobody walks up that:
          // over it with the hands, where there is room.
          bool ledge = false;
          if (!pulls && next.z - here.z > 0.45f && here.z > a.surface - 0.5f) {
            const Vec half = (here + next) * 0.5f;
            ledge = g.Call(kGetGroundZ, {F(half.x), F(half.y), F(half.z + 1.0f), g.Scratch()}) && std::fabs(AsFloat(rd(g.base, g.Scratch())) - half.z) > 0.3f;
            if (ledge && (!a.wet || !Passes(g, bot.ped, high, next))) continue;
          }
          if (!pulls && !ledge && !Passes(g, bot.ped, here, next)) continue;
          const float so_far = cost + length + (ledge ? 4.0f : 0.0f);
          const auto [known, fresh] = a.index.try_emplace(Afoot::Key(next - a.origin), int(a.cells.size()));
          if (fresh) a.cells.push_back({next, which, so_far, false, ledge});
          else if (Cell& c = a.cells[known->second]; c.done || c.cost <= so_far) continue;
          else c.from = which, c.cost = so_far, c.at = next, c.ledge = ledge;
          a.open.push({so_far + Distance2D(next, a.goal) + (a.wet ? 1.5f * std::fabs(next.z + 1.0f - a.goal.z) : 0.0f), known->second});
        }
    }
    if (found < 0 && !ended) return true;
    std::vector<Vec> steps;
    std::vector<bool> ledges;
    for (int c = found; c >= 0; c = a.cells[c].from) steps.push_back(a.cells[c].at), ledges.push_back(a.cells[c].ledge);
    std::reverse(steps.begin(), steps.end()), std::reverse(ledges.begin(), ledges.end());
    // Straight wherever one sees from one step to a later one.
    for (size_t i = 0; i < steps.size();) {
      a.way.push_back(steps[i]);
      size_t far = i + 1;
      for (size_t j = i + 2; j < steps.size() && j < i + 8 && !ledges[j - 1] && !ledges[j]; j++)
        if ((!a.wet || (steps[i].z < a.surface - 0.5f) == (steps[j].z < a.surface - 0.5f)) && std::fabs(steps[j].z - steps[i].z) < 0.3f * Distance2D(steps[i], steps[j]) + 0.2f && !a.Walled(steps[i], steps[j]) && Passes(g, bot.ped, steps[i], steps[j])) far = j;
      i = far;
    }
    const size_t looked = a.cells.size();
    a.cells.clear(), a.index.clear(), a.open = {};
    if (a.way.size() < 2) {
      REXLOG_INFO("[online] {} feels no way on foot from {:.0f} {:.0f} {:.0f}, after {} places", bot.name, a.origin.x, a.origin.y, a.origin.z, looked);
      // Shut in by what stands about. Out by a few metres when nobody sees it.
      const float away = Distance2D(at, to);
      Vec next;
      a.walls.clear(), a.felt_none = true;
      if (++a.tries > 1 && !a.wet && !g.OnScreen(at, 1.5f) && SafePlace(g, at + (to - at) * (std::min(12.0f, 0.7f * away) / std::max(1.0f, away)), next) && Distance2D(next, to) < away && std::fabs(next.z - at.z) < 5.0f) {
        g.Call(kSetEntityCoords, {bot.ped, F(next.x), F(next.y), F(next.z), 1, 0, 0, 1});
        REXLOG_WARN("[online] {} HELPED: {:.0f} m on, shut in on foot", bot.name, Distance(next, at));
        a.tries = 0;
      }
      return over(12000), false;
    }
    REXLOG_INFO("[online] {} feels a way on foot from {:.0f} {:.0f} {:.0f}, after {} places and {} ms: {} legs to {:.0f} {:.0f} {:.0f}", bot.name, a.origin.x, a.origin.y, a.origin.z, looked, now - a.begun, a.way.size(),
                a.way.back().x, a.way.back().y, a.way.back().z);
    a.felt_none = false, a.state = Afoot::kWalks, a.next = 1, a.told_at = 0, a.got_on_at = now, a.tries = 0;
  }
  if (Distance2D(a.goal, to) > 8.0f) return over(0), false;  // somewhere else now
  // Four times a second: whoever is on the way up, no longer in the water and not yet over the edge, is pushed on.
  const bool rises = a.pulls_at && now - a.pulls_at < 9000 && feet.z > a.surface - 0.9f && Distance2D(at, a.way[a.next]) > 0.7f;
  if (a.wet && a.way[a.next].z > a.surface - 0.1f && Distance2D(at, a.way[a.next]) < 3.0f && (Swims(g, bot.ped) || rises)) return PullsUp(g, bot, a, at, now), true;
  // A ledge on dry land: walked up to, and then over it.
  if (a.wet && a.way[a.next].z - feet.z > 0.5f && Distance2D(at, a.way[a.next]) < 2.3f && (a.pulls_at || now - a.got_on_at > 2500)) return PullsUp(g, bot, a, at, now), true;
  a.pulls_at = 0;
  if (Distance2D(at, a.way[a.next]) < 0.8f && std::fabs(feet.z - a.way[a.next].z) < 1.6f) {
    a.told_at = 0, a.got_on_at = now;
    if (++a.next >= a.way.size()) {
      REXLOG_INFO("[online] {} has walked it, to {:.0f} {:.0f} {:.0f}", bot.name, at.x, at.y, at.z);
      return over(3000), bot.detour = 0, false;
    }
  }
  if (now - a.got_on_at > 5500 + uint32_t(500.0f * Distance2D(at, a.way[a.next])) || Distance2D(at, a.way[a.next]) > 14.0f) {
    REXLOG_INFO("[online] {} does not get on with it at {:.1f} {:.1f} {:.1f}, leg {} of {}, to {:.1f} {:.1f}", bot.name, at.x, at.y, at.z, a.next, a.way.size(), a.way[a.next].x, a.way[a.next].y);
    const Vec leg = a.way[a.next] - feet;
    if (a.walls.size() > 12) a.walls.clear();
    a.walls.push_back(feet + leg * (std::min(0.85f, 0.5f * Distance2D(leg, {})) / std::max(0.1f, Distance2D(leg, {}))));
    return over(300), a.stuck = 4, false;
  }
  if (a.told_at && now - a.told_at < 4000) return true;
  const Vec& leg = a.way[a.next];
  g.Call(kTaskGoStraightToCoord, {bot.ped, F(leg.x), F(leg.y), F(leg.z + 1.0f), F(2.0f), kNone, F(40000.0f), F(0.3f)});
  a.told_at = std::max(now, 1u), bot.doing = Doing::kGoing, bot.tasked_at = now;
  return true;
}

// ---- out of the water -----------------------------------------------------------------------------

namespace {

// Where the ways on foot begin that lead on to a place up on a ship, a pier or a quay. No question to the game tells which
// parts of its ways hang together, so somebody unseen is put on each likely spot and asked for the way from there.
struct Shore {
  struct Spot {
    Vec at;
    enum State { kOpen, kAsked, kLeads, kNot } state = kOpen;
  };
  struct Scout {
    uint32_t ped = 0, since = 0;
    size_t spot = 0;
  };
  Vec goal, from;
  bool on = false, whole = false;  // looked all round
  int ring = 0;
  uint32_t used_at = 0, none_at = 0;
  std::vector<Spot> spots;
  std::array<Scout, 3> scouts{};
};
Shore g_shore;

struct Leaves {
  bool on = false;
  bool dry = false;  // not out of the water, but from one part of the ways to another that the game has not joined to it
  uint32_t no_way_at = 0, times = 0;
  Vec no_way_to;
  size_t spot = 0;
  uint32_t since = 0, rests_until = 0;
  int failed = 0;
  std::vector<size_t> not_there;  // spots they found no way to
  Vec was;
};
std::array<Leaves, kMaxPlayers> g_leaves;

void Dismiss(const Game& g) {
  for (auto& s : g_shore.scouts) g.Delete(s.ped);
}

// Looks round for such spots, some each time, and asks from the nearest first. True when all is known.
bool AsksRound(const Game& g, const Bot& bot, const Vec& at, float surface, bool dry, uint32_t now) {
  constexpr std::array<float, 8> kRings{0.0f, 5.0f, 10.0f, 16.0f, 23.0f, 31.0f, 40.0f, 50.0f};
  constexpr std::array<float, 4> kHigh{1.5f, 5.5f, 9.5f, 14.0f};
  Shore& s = g_shore;
  if (size_t(s.ring) < kRings.size()) {
    const float ring = kRings[size_t(s.ring++)];
    for (int i = 0; i < (ring > 0 ? 10 : 1); i++)
      for (const float high : kHigh) {
        const Vec near = Vec{at.x, at.y, dry ? at.z + 1.3f * high - 9.0f : surface + high} + Vec{0, ring, 0}.Turned(0.6283f * (float(i) + 0.5f * float(s.ring % 2)));
        Vec spot;
        if (!SafePlace(g, near, spot) || (dry ? std::fabs(spot.z - at.z) > 14.0f || Distance(spot, at) < 2.5f : spot.z < surface + 0.4f || spot.z > surface + 20.0f) || Distance2D(spot, near) > 14.0f || Distance2D(spot, at) > 55.0f) continue;
        if (std::none_of(s.spots.begin(), s.spots.end(), [&](const Shore::Spot& o) { return Distance(o.at, spot) < 4.0f; })) s.spots.push_back({spot});
      }
    if (size_t(s.ring) == kRings.size())
      std::sort(s.spots.begin(), s.spots.end(), [&](const Shore::Spot& a, const Shore::Spot& b) { return Distance(a.at, at) < Distance(b.at, at); });
    return false;
  }
  constexpr uint32_t kGetNavmeshRouteResult = 0x82D3CEE8, kNoRoute = 2, kRoute = 3, kAsks = 2500;
  bool busy = false;
  for (auto& scout : s.scouts) {
    if (scout.ped) {
      auto& spot = s.spots[scout.spot];
      const uint32_t route = g.Call(kGetNavmeshRouteResult, {scout.ped});
      if (route != kRoute && route != kNoRoute && now - scout.since < kAsks) { busy = true; continue; }
      spot.state = route == kRoute ? Shore::Spot::kLeads : Shore::Spot::kNot;
      // Those beside it on the same floor hang together with it, one way or the other.
      if (spot.state == Shore::Spot::kNot)
        for (auto& o : s.spots)
          if (o.state == Shore::Spot::kOpen && std::fabs(o.at.z - spot.at.z) < 0.5f && Distance2D(o.at, spot.at) < 9.0f) o.state = Shore::Spot::kNot;
      g.Delete(scout.ped);
    }
    const auto next = std::find_if(s.spots.begin(), s.spots.end(), [](const Shore::Spot& o) { return o.state == Shore::Spot::kOpen; });
    if (next == s.spots.end()) continue;
    const Vec& from = next->at;
    scout.ped = g.Call(kCreatePed, {26, g.Call(kGetEntityModel, {bot.ped}), F(from.x), F(from.y), F(from.z), 0, 0, 0});
    if (!scout.ped) continue;
    next->state = Shore::Spot::kAsked, scout.spot = size_t(next - s.spots.begin()), scout.since = now, busy = true;
    g.Call(kSetEntityVisible, {scout.ped, 0, 0});
    g.Call(kSetBlockingOfNonTemporaryEvents, {scout.ped, 1});
    g.Call(kTaskFollowNavMeshToCoord, {scout.ped, F(s.goal.x), F(s.goal.y), F(s.goal.z), F(1.0f), 20000, F(1.0f), 0, F(40000.0f)});
  }
  return !busy;
}

}  // namespace

void ForgetShore() { g_shore = {}, g_leaves = {}; }

// Somebody swims, and what they are after lies up on a ship or a quay with no way on foot from the water: to its edge, up
// over it, and by its steps to where the ways begin. Or they stand on a part of the ways the game has not joined to the
// rest: over to that. True while they are at it.
bool LeavesWater(const Game& g, uint32_t player, const Vec* to, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Leaves& l = g_leaves[player];
  Shore& s = g_shore;
  if (s.on && !std::any_of(g_leaves.begin(), g_leaves.end(), [](const Leaves& o) { return o.on; }) && now - s.used_at > 5000) Dismiss(g);
  const bool swims = Swims(g, bot.ped);
  if (l.on && l.dry && swims) l.dry = false, g_afoot[size_t(&bot - g_match.bots.data()) % kMaxPlayers].wet = false;  // fallen in
  if (!l.on) {
    // The game has found no way on foot to what they are to do, or several times to where they want to follow: it may only be
    // a gap between two parts of its map.
    if (!swims && bot.no_way_at && bot.no_way_at != l.no_way_at) {
      l.times = Distance(bot.no_way_to, l.no_way_to) < 8.0f && bot.no_way_at - l.no_way_at < 60000 ? l.times + 1 : 1;
      l.no_way_at = bot.no_way_at, l.no_way_to = bot.no_way_to;
    }
    l.dry = !swims;
    if (l.dry) to = l.no_way_at && now - l.no_way_at < 4000 && l.times > (OnErrand(player) && Distance(g_errands[player].thing.at, l.no_way_to) < 4.0f ? 0u : 2u) ? &l.no_way_to : nullptr;
    if (!to || int32_t(now - l.rests_until) < 0) return false;
  }
  const auto ends = [&](uint32_t rest) {
    l.on = false, l.rests_until = now + rest, l.times = 0;
    Afoot& mine = g_afoot[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
    mine.Clear(), mine.state = Afoot::kIdle, mine.wet = false, mine.surface = -1e6f, mine.stuck = 0, bot.doing = Doing::kNothing;
    return false;
  };
  const Vec at = g.Coords(bot.ped);
  if (l.on && Distance(at, l.was) > 30.0f) return ends(0);  // somewhere else by now, after a death or a film
  l.was = at;
  float surface = at.z + 0.2f;
  if (g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(std::max(at.z, 0.0f) + 20.0f), g.Scratch()})) surface = std::max(surface, AsFloat(rd(g.base, g.Scratch())));
  if (!l.on) {
    const float far = Distance2D(*to, at);
    if (l.dry ? far < 4.0f || far > 330.0f || std::fabs(to->z - at.z) > 40.0f : to->z < surface + 1.0f || to->z > surface + 40.0f || far > 330.0f || at.z < surface - 6.0f) return false;
    const bool others = std::any_of(g_leaves.begin(), g_leaves.end(), [&](const Leaves& o) { return &o != &l && o.on; });
    if (l.dry && s.on && (Distance(s.goal, *to) > 6.0f || Distance2D(s.from, at) > 40.0f)) {
      if (others) return false;  // one question at a time
      Dismiss(g), s = {};
    }
    if (!s.on || Distance(s.goal, *to) > 6.0f) {
      // The same ship, another place on it: what has led to one of them leads to the other.
      const bool same = s.on && Distance(s.goal, *to) < 330.0f && std::any_of(s.spots.begin(), s.spots.end(), [](const Shore::Spot& o) { return o.state == Shore::Spot::kLeads; });
      if (!same && others) return false;
      if (!same) Dismiss(g), s = {}, s.on = true, s.from = at;
      s.goal = *to;
    }
    if (s.none_at && now - s.none_at < 60000) return false;
    if (s.none_at) Dismiss(g), s = {}, s.on = true, s.from = at, s.goal = *to;
    l.on = true, l.was = at, l.spot = SIZE_MAX, l.since = now, l.rests_until = 0, l.failed = 0, l.not_there.clear();
  }
  s.used_at = now;
  if (!swims && g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return ends(5000);
  if (l.spot == SIZE_MAX) {
    if (!swims && !l.dry) return ends(3000);
    if (bot.doing != Doing::kElsewhere) g.Call(kClearPedTasks, {bot.ped}), bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    // The nearest of those that lead on.
    float least = 1e9f;
    size_t best = SIZE_MAX, leads = 0;
    for (size_t i = 0; i < s.spots.size(); i++)
      if (s.spots[i].state == Shore::Spot::kLeads && std::find(l.not_there.begin(), l.not_there.end(), i) == l.not_there.end())
        if (const float d = Distance(s.spots[i].at, at) + 2.0f * std::fabs(s.spots[i].at.z - at.z); d < least) least = d, best = i, ++leads;
    if ((best == SIZE_MAX || (leads < 3 && now - l.since < 4000 && l.not_there.empty())) && !s.whole && now - l.since < 40000) return s.whole = AsksRound(g, bot, at, surface, l.dry, now), true;
    Dismiss(g);
    for (auto& spot : s.spots)
      if (spot.state == Shore::Spot::kAsked) spot.state = Shore::Spot::kOpen;
    // What they want is itself on a part that nothing leads to, and near.
    if (best == SIZE_MAX && l.dry && Distance2D(at, s.goal) < 48.0f) s.spots.push_back({s.goal, Shore::Spot::kNot}), best = s.spots.size() - 1, least = Distance(at, s.goal);
    if (best == SIZE_MAX) {
      REXLOG_INFO("[online] {} finds no place around from which a way leads to {:.0f} {:.0f} {:.0f}, {} looked at", bot.name, s.goal.x, s.goal.y, s.goal.z, s.spots.size());
      s.none_at = std::max(now, 1u);
      return ends(60000);
    }
    l.spot = best, l.since = now;
    const Vec& spot = s.spots[best].at;
    REXLOG_INFO("[online] {} {}, the way on begins at {:.0f} {:.0f} {:.0f}, {:.0f} m off", bot.name, l.dry ? "crosses a gap in the ways" : "gets out of the water", spot.x, spot.y, spot.z, least);
  }
  if (l.spot >= s.spots.size()) return ends(3000);
  const Vec goal = s.spots[l.spot].at;
  Afoot& mine = g_afoot[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (!swims && Distance2D(at, goal) < 2.0f && std::fabs(at.z - goal.z) < 2.0f) {
    REXLOG_INFO("[online] {} {} and goes on on foot", bot.name, l.dry ? "is across" : "is out of the water");
    bot.no_way_at = 0;
    return ends(3000);
  }
  if (l.dry && (now - l.since > 60000 || l.failed > 3)) {  // no way after all: the old means
    REXLOG_INFO("[online] {} does not get across, {:.0f} m are left", bot.name, Distance(at, goal));
    return ends(60000);
  }
  if (now - l.since > 100000 || l.failed > 3) {
    g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoords, {bot.ped, F(goal.x), F(goal.y), F(goal.z), 1, 0, 0, 1});
    REXLOG_WARN("[online] {} HELPED out of the water, to {:.0f} {:.0f} {:.0f}, {:.0f} m", bot.name, goal.x, goal.y, goal.z, Distance(at, goal));
    return ends(3000);
  }
  // Too far to feel the whole way: nearer first, along the surface.
  if (swims && Distance2D(at, goal) > 48.0f && (mine.state == Afoot::kIdle || !mine.wet)) {
    if (bot.doing != Doing::kGoing || now - bot.tasked_at > 5000) {
      g.Call(kTaskGoStraightToCoord, {bot.ped, F(goal.x), F(goal.y), F(surface), F(2.0f), kNone, F(40000.0f), F(0.5f)});
      bot.doing = Doing::kGoing, bot.tasked_at = now;
    }
    return true;
  }
  if (!swims && StandsAndFights(g, bot, now)) return mine.got_on_at = now, bot.doing = Doing::kNothing, true;
  if (mine.state == Afoot::kIdle || !mine.wet) {
    mine.Clear(), mine.state = Afoot::kLooks, mine.goal = goal, mine.origin = {at.x, at.y, at.z - 1.0f}, mine.begun = mine.seen_at = now;
    mine.wet = true, mine.surface = l.dry ? at.z - 60.0f : surface, mine.pulls_at = 0;
    mine.cells.push_back({mine.origin, -1, 0, false}), mine.index[Afoot::Key({})] = 0, mine.open.push({0.0f, 0});
  }
  if (!FeelsWay(g, bot, at, goal, now) && !(Distance2D(at, goal) < 2.5f && std::fabs(at.z - goal.z) < 2.0f)) {
    mine.wet = false;
    if (mine.felt_none && std::count_if(s.spots.begin(), s.spots.end(), [](const Shore::Spot& o) { return o.state == Shore::Spot::kLeads; }) > int(l.not_there.size()) + 1 && l.not_there.size() < 6) {
      l.not_there.push_back(l.spot), l.spot = SIZE_MAX;  // not to that one: the next
    } else {
      l.failed++;
    }
  }
  return true;
}

}  // namespace gtav::online::bots
