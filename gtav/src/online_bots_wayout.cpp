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
  float half = kHalfWidth, length = 5.0f;  // of the vehicle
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
  const Vec up{0, 0, 0.75f}, side = Vec{dy, -dx, 0} * (s.half / length);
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

// Straight from here to a later step, with room to either side.
bool Straight(const Game& g, const Search& s, const Vec& at, const Vec& to) {
  const float length = Distance2D(at, to);
  if (length < 1.0f || std::fabs(to.z - at.z) > 0.25f * length + 0.8f) return false;
  const Vec up{0, 0, 0.75f}, side = Vec{to.y - at.y, at.x - to.x, 0} * ((s.half + 0.25f) / length);
  for (const float edge : {0.0f, 1.0f, -1.0f})
    if (!LineFree(g, at + side * edge + up, to + side * edge + up, s.vehicle, 7, s.things ? 1 | 16 : 1)) return false;
  const Vec low{0, 0, 0.35f};
  return LineFree(g, at + low, to + low, s.vehicle, 7, s.things ? 1 | 16 : 1);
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
      constexpr uint32_t kGetModelDimensions = 0x82C88388;
      g.Call(kGetModelDimensions, {bot.vehicle_model, out, out + 16});
      const auto size = [&](uint32_t i) { return AsFloat(rd(g.base, out + 16 + 4 * i)) - AsFloat(rd(g.base, out + 4 * i)); };
      s.half = std::clamp(0.5f * size(0), 0.8f, 1.45f), s.length = std::clamp(size(1), 3.0f, 14.0f);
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
      for (size_t i = s.next; i < std::min(s.way.size(), s.next + 6); i++)
        if (Distance2D(at, s.way[i]) < (s.length > 7.0f ? 5.5f : 4.5f) && std::fabs(at.z - s.way[i].z) < 3.0f) s.next = i + 1;
      if (s.next != before) s.got_on_at = now;
      if (s.next >= s.way.size()) {
        REXLOG_INFO("[online] {} has come the way out to {:.0f} {:.0f} {:.0f}, after {} ms", bot.name, at.x, at.y, at.z, now - s.begun);
        bot.detour = 0, bot.nearer_at = now, bot.doing = Doing::kNothing;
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
      g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(goal.x), F(goal.y), F(goal.z), F(turn > 0.9f ? 8.0f : 5.0f), F(1.0f), 0, kStraight, F(2.0f), F(15.0f)});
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
      if (a.open.empty() || a.cells.size() > kMostCells) { ended = true; break; }
      const int which = a.open.top().second;
      a.open.pop();
      if (a.cells[which].done) continue;
      a.cells[which].done = true;
      const Vec here = a.cells[which].at;
      const float cost = a.cells[which].cost, left = Distance2D(here, a.goal);
      // There, or far enough round for the game to find the rest by itself.
      if ((left < 2.0f && std::fabs(here.z + 1.0f - a.goal.z) < 2.5f) || (left < 6.5f && LineFree(g, here + Vec{0, 0, 1.0f}, a.goal, bot.ped, 7, 1 | 16)) ||
          (Distance2D(here, a.origin) > 22.0f && left < Distance2D(a.origin, a.goal) - 14.0f)) {
        found = which;
        break;
      }
      for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++) {
          if (!dx && !dy) continue;
          Vec next{here.x + Afoot::kPace * float(dx), here.y + Afoot::kPace * float(dy), here.z};
          if (!g.Call(kGetGroundZ, {F(next.x), F(next.y), F(here.z + 1.2f), g.Scratch()})) continue;
          next.z = AsFloat(rd(g.base, g.Scratch()));
          const float length = Distance2D(here, next);
          if (std::fabs(next.z - here.z) > 0.9f * length || Distance2D(next, a.origin) > Afoot::kMost || a.Walled(here, next) || !Passes(g, bot.ped, here, next)) continue;
          const auto [known, fresh] = a.index.try_emplace(Afoot::Key(next - a.origin), int(a.cells.size()));
          if (fresh) a.cells.push_back({next, which, cost + length, false});
          else if (Cell& c = a.cells[known->second]; c.done || c.cost <= cost + length) continue;
          else c.from = which, c.cost = cost + length, c.at = next;
          a.open.push({cost + length + Distance2D(next, a.goal), known->second});
        }
    }
    if (found < 0 && !ended) return true;
    std::vector<Vec> steps;
    for (int c = found; c >= 0; c = a.cells[c].from) steps.push_back(a.cells[c].at);
    std::reverse(steps.begin(), steps.end());
    // Straight wherever one sees from one step to a later one.
    for (size_t i = 0; i < steps.size();) {
      a.way.push_back(steps[i]);
      size_t far = i + 1;
      for (size_t j = i + 2; j < steps.size() && j < i + 8; j++)
        if (std::fabs(steps[j].z - steps[i].z) < 0.3f * Distance2D(steps[i], steps[j]) + 0.2f && !a.Walled(steps[i], steps[j]) && Passes(g, bot.ped, steps[i], steps[j])) far = j;
      i = far;
    }
    const size_t looked = a.cells.size();
    a.cells.clear(), a.index.clear(), a.open = {};
    if (a.way.size() < 2) {
      REXLOG_INFO("[online] {} feels no way on foot from {:.0f} {:.0f} {:.0f}, after {} places", bot.name, a.origin.x, a.origin.y, a.origin.z, looked);
      // Shut in by what stands about. Out by a few metres when nobody sees it.
      const float away = Distance2D(at, to);
      Vec next;
      a.walls.clear();
      if (++a.tries > 1 && !g.OnScreen(at, 1.5f) && SafePlace(g, at + (to - at) * (std::min(12.0f, 0.7f * away) / std::max(1.0f, away)), next) && Distance2D(next, to) < away && std::fabs(next.z - at.z) < 5.0f) {
        g.Call(kSetEntityCoords, {bot.ped, F(next.x), F(next.y), F(next.z), 1, 0, 0, 1});
        REXLOG_WARN("[online] {} HELPED: {:.0f} m on, shut in on foot", bot.name, Distance(next, at));
        a.tries = 0;
      }
      return over(12000), false;
    }
    REXLOG_INFO("[online] {} feels a way on foot from {:.0f} {:.0f} {:.0f}, after {} places and {} ms: {} legs to {:.0f} {:.0f} {:.0f}", bot.name, a.origin.x, a.origin.y, a.origin.z, looked, now - a.begun, a.way.size(),
                a.way.back().x, a.way.back().y, a.way.back().z);
    a.state = Afoot::kWalks, a.next = 1, a.told_at = 0, a.got_on_at = now, a.tries = 0;
  }
  if (Distance2D(a.goal, to) > 8.0f) return over(0), false;  // somewhere else now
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

}  // namespace gtav::online::bots
