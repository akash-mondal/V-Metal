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
};

struct Search {
  enum State { kIdle, kLooks, kDrives, kRests } state = kIdle;
  uint32_t vehicle = 0, until = 0, begun = 0, told_at = 0, seen_at = 0, got_on_at = 0;
  int tries = 0;
  bool things = true;  // what stands about counts as a wall
  bool there = false;  // straight to where they want to get: it is near and may lie in the very yard they stand in
  Vec origin, goal;
  std::vector<Cell> cells;
  std::unordered_map<uint64_t, int> index;
  std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> open;
  std::vector<Vec> way;
  size_t next = 0;

  static uint64_t Key(const Vec& off) {
    const auto part = [](float v, float size) { return uint64_t(int64_t(std::lround(v / size)) + 4096) & 0xFFFF; };
    return part(off.x, kStep) << 32 | part(off.y, kStep) << 16 | part(off.z, 2.5f);
  }
  float Left(const Vec& at) const { return there ? Distance2D(at, goal) : 0.0f; }
  void Begin(const Vec& at, bool with_things, bool all_the_way) {
    origin = at, things = with_things, there = all_the_way;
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

// Room for a car from one step to the next, over ground it can climb.
bool Fits(const Game& g, const Search& s, const Vec& from, float dx, float dy, Vec& to, float& harder) {
  constexpr float kHeadroom = 2.0f, kSteepest = 0.42f;
  to = {from.x + dx, from.y + dy, from.z};
  if (!g.Call(kGetGroundZ, {F(to.x), F(to.y), F(from.z + kHeadroom), g.Scratch()})) return false;
  to.z = AsFloat(rd(g.base, g.Scratch()));
  const float length = Distance2D(from, to);
  if (std::fabs(to.z - from.z) > kSteepest * length) return false;
  const uint32_t what = s.things ? 1 | 16 : 1;
  const Vec up{0, 0, 0.75f}, side = Vec{dy, -dx, 0} * (kHalfWidth / length);
  for (const float edge : {0.0f, 1.0f, -1.0f})
    if (!LineFree(g, from + side * edge + up, to + side * edge + up, s.vehicle, 7, what)) return false;
  // A kerb or a low rail: the wheels may hang on it, so only where nothing else leads on.
  const Vec low{0, 0, 0.35f};
  harder = LineFree(g, from + low, to + low, s.vehicle, 7, what) ? 0.0f : 30.0f;
  // No drop between the two.
  const Vec middle = (from + to) * 0.5f;
  if (!g.Call(kGetGroundZ, {F(middle.x), F(middle.y), F(middle.z + kHeadroom), g.Scratch()})) return false;
  return std::fabs(AsFloat(rd(g.base, g.Scratch())) - middle.z) < 1.2f;
}

// Some steps farther. True when it is over, with or without a way.
bool Spread(const Game& g, Search& s) {
  for (int n = 0; n < kAtOnce; n++) {
    if (s.open.empty() || s.cells.size() > kMostCells) return true;
    const int which = s.open.top().second;
    s.open.pop();
    if (s.cells[which].done) continue;
    s.cells[which].done = true;
    const Vec at = s.cells[which].at;
    const float cost = s.cells[which].cost;
    if (s.there ? Distance2D(at, s.goal) < 7.0f && std::fabs(at.z - s.goal.z) < 4.0f : RoadAt(g, at)) {
      for (int c = which; c >= 0; c = s.cells[c].from) s.way.push_back(s.cells[c].at);
      std::reverse(s.way.begin(), s.way.end());
      return true;
    }
    for (int dx = -1; dx <= 1; dx++)
      for (int dy = -1; dy <= 1; dy++) {
        if (!dx && !dy) continue;
        Vec to;
        float length = kStep * (dx && dy ? 1.4142f : 1.0f), harder = 0;
        if (!Fits(g, s, at, kStep * dx, kStep * dy, to, harder) || Distance2D(to, s.origin) > kFarthest) continue;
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

}  // namespace

bool LooksForWayOut(const Bot& bot) {
  const Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  return s.state == Search::kLooks && s.vehicle == bot.vehicle;
}

bool OnWayOut(const Bot& bot) {
  const Search& s = g_search[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  return s.state == Search::kDrives && s.vehicle == bot.vehicle;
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
      float ground = at.z - 0.6f;
      if (g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 1.0f), out})) ground = AsFloat(rd(g.base, out));
      s.begun = now, s.tries++, s.state = Search::kLooks, s.goal = to;
      s.Begin({at.x, at.y, ground}, true, Distance2D(at, to) < kNear);
      return Halt(g, bot, now), true;
    }
    case Search::kLooks:
      if (!Spread(g, s)) {
        if (now - bot.tasked_at > 2500) bot.doing = Doing::kNothing;  // the brakes come off by themselves
        return Halt(g, bot, now), true;
      }
      if (s.way.empty() && s.things) {  // round what stands there is no way: through it
        s.Begin(s.origin, false, s.there);
        return true;
      }
      if (s.way.empty() && s.there && Distance2D(at, to) > 40.0f) {  // not from here: over the roads, then
        s.Begin(s.origin, true, false);
        return true;
      }
      REXLOG_INFO("[online] {} {} from {:.0f} {:.0f} {:.0f}, after {} places and {} ms: {} steps to {:.0f} {:.0f} {:.0f}", bot.name, s.way.size() < 2 ? "finds no way out" : s.there ? "finds the way there" : "finds a way out", s.origin.x, s.origin.y, s.origin.z,
                  s.cells.size(), now - s.begun, s.way.size(), s.way.empty() ? 0.0f : s.way.back().x, s.way.empty() ? 0.0f : s.way.back().y, s.way.empty() ? 0.0f : s.way.back().z);
      bot.doing = Doing::kNothing;
      if (s.way.size() < 2) return rest(s.way.empty() ? 2 * kRest : kRest / 2), false;  // none, or the car is on a road already
      s.state = Search::kDrives, s.next = 1, s.got_on_at = now, s.until = now + 20000 + uint32_t(1500 * s.way.size()), s.told_at = 0;
      return true;
    case Search::kDrives: {
      if (s.there && Distance2D(s.goal, to) > 20.0f) return bot.doing = Doing::kNothing, s.state = Search::kIdle, false;  // it has moved
      const size_t before = s.next;
      for (size_t i = s.next; i < std::min(s.way.size(), s.next + 3); i++)
        if (Distance2D(at, s.way[i]) < 4.5f && std::fabs(at.z - s.way[i].z) < 3.0f) s.next = i + 1;
      if (s.next != before) s.got_on_at = now;
      if (s.next >= s.way.size()) {
        REXLOG_INFO("[online] {} has come the way out to {:.0f} {:.0f} {:.0f}, after {} ms", bot.name, at.x, at.y, at.z, now - s.begun);
        bot.detour = 0, bot.nearer_at = now, bot.doing = Doing::kNothing;
        return rest(kRest / 2), false;
      }
      const Vec& goal = s.way[s.next];
      if (int32_t(now - s.until) > 0 || now - s.got_on_at > 11000 || Distance2D(at, goal) > 25.0f || std::fabs(at.z - goal.z) > 7.0f) {
        REXLOG_INFO("[online] {} is off the way out at {:.0f} {:.0f} {:.0f}, step {} of {}", bot.name, at.x, at.y, at.z, s.next, s.way.size());
        bot.doing = Doing::kNothing;
        return s.state = Search::kIdle, false;
      }
      if (before == s.next && bot.doing == Doing::kElsewhere && s.told_at && now - s.told_at < 4000) return true;
      constexpr uint32_t kStraight = 1u << 24 | 4 | 16 | 32;
      // Slower where it turns.
      const Vec in = goal - at, out = s.next + 1 < s.way.size() ? s.way[s.next + 1] - goal : in;
      const float turn = (in.x * out.x + in.y * out.y) / std::max(1.0f, Distance2D(in, {}) * Distance2D(out, {}));
      g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(goal.x), F(goal.y), F(goal.z), F(turn > 0.9f ? 8.0f : 5.0f), F(1.0f), 0, kStraight, F(2.0f), F(15.0f)});
      bot.goal = to, bot.asked = to, bot.leg_end = goal, bot.doing = Doing::kElsewhere, bot.tasked_at = s.told_at = std::max(now, 1u), bot.nearer_at = now;
      return true;
    }
  }
  return false;
}

}  // namespace gtav::online::bots
