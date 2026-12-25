// gtav - computer team mates in a lift: into the cabin, and down or up together with whoever goes with them; see
// online_bots.cpp.
//
// Such a lift is no floor that moves: the job's script sets the player down on the other storey while it shows a short
// scene, and it offers that only while the other one of the team stands in the cabin too. No way on foot leads through it.

#include "online_bots_errands.h"
#include "online_bots_game.h"
#include "online_bots_mission.h"

namespace gtav::online::bots {

namespace {

struct Lift {
  Vec top, bottom;  // the floor of the cabin on both storeys
  float heading;    // of those who step out
};
constexpr Lift kLifts[] = {{{3540.65f, 3675.5f, 27.12f}, {3540.65f, 3675.1f, 19.99f}, 168.3f}};  // the laboratory
constexpr float kReach = 170.0f;

// Has the job that lift? It has a place in the cabin then.
bool Runs(const Mission& m, const Lift& lift) {
  static uint32_t s_thread = 0, s_place = kNone;
  if (s_thread != g_match.thread_id || s_place == kNone) {
    s_thread = g_match.thread_id, s_place = 0;
    const Lists& places = kLists[size_t(Class::kPlace)];
    for (uint32_t i = 0; i < std::min(20u, m.Get(places.count)); i++)
      if (Distance(m.g.GlobalVec(places.file + places.stride * i + 2), lift.top) < 3.0f) s_place = i + 1;
  }
  return s_place != 0;
}

bool Alive(const Game& g, uint32_t player) {
  const uint32_t ped = PedOf(g, player);
  return ped && g.Exists(ped) && !g.Dead(ped);
}

const Lift* Between(const Mission& m, const Vec& a, const Vec& b) {
  for (const Lift& lift : kLifts) {
    if (Distance2D(a, lift.top) > kReach || Distance2D(b, lift.top) > kReach || std::max(a.z, b.z) > lift.top.z + 7.0f) continue;
    const float middle = 0.5f * (lift.top.z + lift.bottom.z);
    if ((a.z > middle) != (b.z > middle) && Runs(m, lift)) return &lift;
  }
  return nullptr;
}

}  // namespace

bool LiftBetween(const Mission& m, const Vec& a, const Vec& b) { return m.Coop() && Between(m, a, b); }

// On the way to somewhere on another storey. True while they walk to the cabin, wait in it or are being taken.
bool TakesLift(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  constexpr uint32_t kRides = 3000, kFar = 400;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  static std::array<uint32_t, kMaxPlayers> s_in{};  // since when all are in the cabin
  if (!m.Coop() || g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return false;
  const Vec at = g.Coords(bot.ped);
  const Lift* lift = Between(m, at, to);
  if (!lift) return s_in[player] = 0, false;
  const float middle = 0.5f * (lift->top.z + lift->bottom.z);
  const bool down = at.z > middle;
  const Vec cabin = down ? lift->top : lift->bottom, other = down ? lift->bottom : lift->top;
  // Each has a corner, and there is room for the player.
  const Vec stand = cabin + Vec{player % 2 ? 0.55f : -0.55f, player % 4 < 2 ? 0.9f : 0.2f, 0};
  if (Distance2D(at, stand) > 1.3f || std::fabs(at.z - cabin.z) > 2.5f) {
    s_in[player] = 0;
    if (Distance2D(at, stand) < 5.0f && std::fabs(at.z - cabin.z) < 2.5f) {
      if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 3000) {  // past the doors, which no way on foot is known through
        g.Call(kTaskGoStraightToCoord, {bot.ped, F(stand.x), F(stand.y), F(stand.z), F(1.0f), kNone, F(HeadingOf(stand - at)), F(0.3f)});
        bot.doing = Doing::kElsewhere, bot.tasked_at = now;
      }
    } else {
      WalkTo(g, bot, stand, now);
    }
    return true;
  }
  const auto gone = [&](const Vec& p) { return (p.z > middle) != down && Distance2D(p, lift->top) < float(kFar); };
  const auto inside = [&](const Vec& p) { return Distance2D(p, cabin) < 2.6f && std::fabs(p.z - cabin.z) < 2.5f; };
  bool ready = true, followed = false;
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    if (p == player || g_match.side[p] != g_match.side[player] || !Alive(g, p)) continue;
    const Vec there = g.Coords(PedOf(g, p));
    if (gone(there)) followed |= p == 0;
    else if (p == 0) ready = false;  // it is the player who presses the button, and they cannot without somebody in here
    else if (Distance2D(there, cabin) < 60.0f) ready &= inside(there);
  }
  if (bot.doing != Doing::kStopping) {
    g.Call(kClearPedTasks, {bot.ped});
    g.Call(kTaskStandStill, {bot.ped, kNone});
    bot.doing = Doing::kStopping, bot.tasked_at = now;
  }
  bot.nearer_at = now, bot.detour = 0;
  if (!ready && !followed) return s_in[player] = 0, true;
  if (!s_in[player]) s_in[player] = std::max(now, 1u);
  if (!followed && now - s_in[player] < kRides) return true;
  const Vec out = other + Vec{player % 2 ? 0.45f : -0.45f, player % 4 < 2 ? 0.5f : -0.3f, 0};
  g.Call(kClearPedTasks, {bot.ped});
  g.Call(kSetEntityCoords, {bot.ped, F(out.x), F(out.y), F(out.z), 1, 0, 0, 1});
  g.Call(kSetEntityHeading, {bot.ped, F(lift->heading)});
  s_in[player] = 0, bot.doing = Doing::kNothing;
  REXLOG_INFO("[online] {} takes the lift {}{}", bot.name, down ? "down" : "up", followed ? ", with the player" : "");
  return true;
}

}  // namespace gtav::online::bots
