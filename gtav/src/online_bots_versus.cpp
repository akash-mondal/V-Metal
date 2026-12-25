// gtav - computer players in jobs of team against team with more to them than a fight: tanks and jets
// that stand about, a plane to bring through and its hunters, a house to hold; see
// online_bots_mission.cpp.

#include "online_bots_mission.h"

namespace gtav::online::bots {


namespace {

std::array<int, kMaxPlayers> g_asked{};  // how often each was told to get in
enum Kind : uint32_t { kBring = 1, kDestroy = 2, kProtect = 3, kGetIn = 4 };

constexpr uint32_t kRhino = 782665360, kLazer = uint32_t(-1281684762), kBuzzard = 788747387;
bool IsForWar(uint32_t model) { return model == kRhino || model == kLazer || model == kBuzzard; }

float NearestEnemy(const Game& g, uint32_t player, const Vec& at, Vec* where = nullptr) {
  float nearest = 1e9f;
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    if (!Enemies(player, other)) continue;
    const uint32_t ped = PedOf(g, other);
    if (!ped || g.Dead(ped)) continue;
    const Vec there = g.Coords(ped);
    if (const float away = Distance(there, at); away < nearest) {
      nearest = away;
      if (where) *where = there;
    }
  }
  return nearest;
}

bool Flies(const Game& g, const Bot& bot) {
  return bot.vehicle && (g.Call(kIsThisModelAPlane, {bot.vehicle_model}) || g.Call(kIsThisModelAHeli, {bot.vehicle_model}));
}

void GetOff(const Mission& m, uint32_t player) {
  Bot& bot = g_match.bots[player - 1];
  bot.vehicle = 0, bot.vehicle_model = 0, bot.lent = false, bot.wants = -1, bot.boarding_at = 0, bot.doing = Doing::kNothing;
  m.Slot(player, Mission::kVehicle, kNone);
}

// Into one of the job's cars, tanks or planes. True while they are on their way to it.
bool Board(const Mission& m, uint32_t player, uint32_t v, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t vehicle = m.Vehicle(v);
  const uint32_t driver = vehicle ? g.Call(kGetPedInVehicleSeat, {vehicle, kNone}) : 0;
  if (!vehicle || !g.Call(kIsVehicleDriveable, {vehicle, 0}) || (driver && driver != bot.ped)) {
    bot.wants = -1, bot.boarding_at = 0;
    return false;
  }
  if (driver == bot.ped) {
    bot.lent = true, bot.vehicle = vehicle, bot.vehicle_model = g.Call(kGetEntityModel, {vehicle});
    bot.wants = int(v), bot.boarding_at = 0, bot.took_at = now, bot.doing = Doing::kNothing;
    m.Slot(player, Mission::kVehicle, v);
    g.Call(kSetPedCombatAttributes, {bot.ped, 3, IsForWar(bot.vehicle_model) ? 0u : 1u});  // stays in it
    g.Call(kSetPedCombatAttributes, {bot.ped, 2, 1});
    g.Call(kSetPedCombatAttributes, {bot.ped, 53, 1});
    g.Call(kSetVehicleEngineOn, {vehicle, 1, 1});
    if (g.Call(kIsThisModelAHeli, {bot.vehicle_model})) g.Call(kSetHeliBladesFullSpeed, {vehicle});
    g.Call(kSetEntityLoadCollisionFlag, {vehicle, 1});  // the ground under it, wherever the player is
    REXLOG_INFO("[online] {} sits in vehicle {}", bot.name, v);
    return true;
  }
  const Vec at = g.Coords(bot.ped), there = g.Coords(vehicle);
  if (Distance(at, there) > 12.0f) {
    bot.boarding_at = 0;
    GoTo(m, player, there, now);
  } else if (!bot.boarding_at) {
    g.Call(kTaskEnterVehicle, {bot.ped, vehicle, kNone, kNone, F(2.0f), 1, 0});
    bot.boarding_at = now, bot.doing = Doing::kElsewhere, g_asked[player] = 1;
    return true;
  }
  const uint32_t waits = bot.boarding_at ? now - bot.boarding_at : 0;
  const bool needed = bot.pilot || (v == 0 && m.VehicleKind(0, g_match.side[player]) == kGetIn);  // what the job is about
  if (waits > 28000 && !needed) {  // no way to its door: on foot, or another one later
    REXLOG_INFO("[online] {} leaves vehicle {} where it is, {:.0f} m", bot.name, v, Distance(at, there));
    g.Call(kClearPedTasks, {bot.ped});
    bot.wants = -1, bot.boarding_at = 0, bot.wanted_at = now + 30000, bot.doing = Doing::kNothing;
    return false;
  }
  if (waits > 60000) {
    g.Call(kSetPedIntoVehicle, {bot.ped, vehicle, kNone});
    bot.boarding_at = now;
    REXLOG_WARN("[online] {} HELPED: put into vehicle {}, {:.0f} m, no way to its door for a minute", bot.name, v, Distance(at, there));
  } else if (waits > 7000u * uint32_t(g_asked[player]) && !g.Call(0x82D0E490 /* IS_PED_GETTING_INTO_A_VEHICLE */, {bot.ped})) {  // something has stopped them: again
    g_asked[player]++;
    g.Call(kClearPedTasks, {bot.ped});
    g.Call(kTaskEnterVehicle, {bot.ped, vehicle, kNone, kNone, F(2.0f), 1, 0});
  }
  return true;
}

// The nearest one that nobody has or is after.
int FreeRide(const Mission& m, uint32_t player, float reach, bool war_only) {
  const Game& g = m.g;
  const Vec at = g.Coords(g_match.bots[player - 1].ped);
  int best = -1;
  for (uint32_t v = 0; v < std::min(30u, m.Get(10419)); v++) {
    const uint32_t vehicle = m.Vehicle(v);
    if (!vehicle || (m.Subtype() == 4 && v == 0)) continue;  // that one is what it is about
    const float away = Distance(g.Coords(vehicle), at);
    if (away >= reach || g.Call(kGetPedInVehicleSeat, {vehicle, kNone}) || !g.Call(kIsVehicleDriveable, {vehicle, 0})) continue;
    if (war_only && !IsForWar(g.Call(kGetEntityModel, {vehicle}))) continue;
    bool taken = false;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++) taken = taken || (p != player && g_match.bots[p - 1].wants == int(v));
    if (!taken) reach = away, best = int(v);
  }
  return best;
}

// For those who are better off in one of the job's cars, tanks or planes than on foot.
bool TakeRide(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (bot.vehicle) return false;
  if (bot.wants >= 0) return Board(m, player, uint32_t(bot.wants), now);
  if (bot.wanted_at && int32_t(now - bot.wanted_at) < 4000) return false;
  bot.wanted_at = now;
  const bool far_off = NearestEnemy(g, player, g.Coords(bot.ped)) > 400.0f;
  if (!far_off && m.Subtype() == 5) {  // half of a team stays on foot
    int size = 0, sit = 0;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (g_match.side[p] == g_match.side[player]) size++, sit += g_match.bots[p - 1].wants >= 0;
    if (2 * sit >= size) return false;
  }
  bot.wants = FreeRide(m, player, 60.0f, !far_off);
  return bot.wants >= 0 && Board(m, player, uint32_t(bot.wants), now);
}

// At someone in the air, or from the air.
void Attack(const Mission& m, uint32_t player, uint32_t ped, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.vehicle), there = g.Coords(vehicle ? vehicle : ped);
  const float away = Distance(at, there);
  if (away > 900.0f) return GoTo(m, player, there + Vec{0, 0, 40}, now);
  if (Flies(g, bot)) Trigger(g, bot, vehicle ? vehicle : ped, now);
  if (bot.prey == ped && bot.doing == Doing::kFighting && now - bot.tasked_at < 7000) return;
  bot.prey = ped, bot.doing = Doing::kFighting, bot.tasked_at = now, bot.gliding = false;
  bot.target_player = PlayerBehind(g, ped);
  if (g.Call(kIsThisModelAPlane, {bot.vehicle_model}))
    g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, vehicle, ped, 0, 0, 0, 6, F(70.0f), F(-1.0f), F(-1.0f), 150, 60});
  else if (ped)
    LoadLive(g, bot, ped), g.Call(kTaskCombatPed, {bot.ped, ped, 0, 16});
  else
    g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, vehicle, 0, 0, 0, 0, 6, F(45.0f), F(40.0f), F(-1.0f), 40, 20, F(-1.0f), 0});
}

// Bringing the plane through. True while there is something of their own to do.
bool Pilot(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  const uint32_t vehicle = m.Vehicle(0), kind = m.VehicleKind(0, team), rule = m.Rule(team);
  if (!vehicle) return false;
  if (rule != g_match.stage || !g_match.stage_at) g_match.stage = rule, g_match.stage_at = now;
  if (!bot.lent) {
    if (kind == kGetIn || bot.pilot) return Board(m, player, 0, now);
    return false;
  }
  bot.pilot = true;
  if (kind == kGetIn) {
    Tell(m, player, kVehicleTaken, 0, rule, now);
    return true;
  }
  // No way through for so long: they have lost it.
  if (now - g_match.stage_at > 300000) {
    REXLOG_WARN("[online] {} HELPED: gives up the vehicle the job is about after five minutes", bot.name);
    g.Call(kSetEntityHealth, {bot.ped, 0});
    return true;
  }
  if (kind != kBring) return false;  // to the next place, as everybody
  bot.cargo = 0;
  return DriveHome(m, player, now);
}

// Those who come with it, and those who are after it.
bool Wing(const Mission& m, uint32_t player, uint32_t kind, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (TakeRide(m, player, now)) return true;
  if (!Flies(g, bot)) return false;
  if (TakesOff(g, bot, now)) return true;
  const uint32_t prize = m.Vehicle(0);
  if (!prize) return false;
  const Vec at = g.Coords(bot.vehicle), there = g.Coords(prize);
  const uint32_t driver = g.Call(kGetPedInVehicleSeat, {prize, kNone});
  const int who = driver ? PlayerBehind(g, driver) : -1;
  uint32_t foe = 0;  // the nearest enemy in the air, seen from what it is about
  float nearest = kind == kProtect ? 1500.0f : 700.0f;
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    if (!Enemies(player, other) || int(other) == who) continue;
    const uint32_t ped = PedOf(g, other), sits_in = ped && !g.Dead(ped) ? g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
    if (!sits_in || sits_in == prize) continue;
    if (const float away = Distance(g.Coords(sits_in), kind == kProtect ? there : at); away < nearest) nearest = away, foe = ped;
  }
  if (kind == kProtect || (foe && player % 3 == 0)) {
    if (foe) return Attack(m, player, foe, g.Call(kGetVehiclePedIsIn, {foe, 0}), now), true;
    const float turn = 1.3f * float(player);
    GoTo(m, player, there + Vec{std::cos(turn) * 90, std::sin(turn) * 90, 45}, now);
    return true;
  }
  // Nobody shoots at what is not off the ground yet, for a while.
  const bool waits = AsFloat(g.Call(kGetHeightAboveGround, {prize})) < 8.0f && now - g_match.began_at < 75000;
  if (waits) {
    const float turn = 1.3f * float(player) + 0.0002f * float(now);
    GoTo(m, player, there + Vec{std::cos(turn) * 500, std::sin(turn) * 500, 160.0f}, now);
    return true;
  }
  Attack(m, player, driver, prize, now);
  return true;
}

// Inside the house, each at a place of their own; at whoever they see, never after them.
void Hold(const Mission& m, uint32_t player, const Mission::Area& area, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  uint32_t seen = 0;
  float nearest = 110;
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    if (!Enemies(player, other)) continue;
    const uint32_t ped = PedOf(g, other);
    if (!ped || g.Dead(ped)) continue;
    const float away = Distance(g.Coords(ped), at);
    if (away < nearest && g.Call(kHasEntityClearLosToEntity, {bot.ped, ped, 17})) nearest = away, seen = ped;
  }
  if (seen) bot.saw_at = now, LoadLive(g, bot, seen);
  const bool strayed = Distance2D(at, area.centre) > 0.75f * area.radius;
  if (seen && !strayed) {
    if (bot.doing == Doing::kFighting && bot.prey == seen && now - bot.tasked_at < 12000) return;
    bot.prey = seen, bot.target_player = PlayerBehind(g, seen), bot.doing = Doing::kFighting, bot.tasked_at = now;
    g.Call(kTaskCombatPed, {bot.ped, seen, 0, 16});
    return;
  }
  if (bot.doing == Doing::kFighting && !strayed && now - bot.saw_at < 5000) return;
  const float turn = 2.4f * float(player);
  const Vec post = area.centre + Vec{std::cos(turn), std::sin(turn), 0} * (0.4f * area.radius);
  if (Distance2D(at, post) > std::max(3.0f, 0.2f * area.radius)) {
    GoTo(m, player, post, now);
    return;
  }
  if (bot.doing == Doing::kStopping) return;
  bot.doing = Doing::kStopping, bot.tasked_at = now;
  g.Call(kTaskCombatHatedTargets, {bot.ped, F(110.0f), 0});
}

}  // namespace

bool TakesOff(const Game& g, Bot& bot, uint32_t now) {
  if (!bot.vehicle || !g.Call(kIsThisModelAPlane, {bot.vehicle_model})) return false;
  const float height = AsFloat(g.Call(kGetHeightAboveGround, {bot.vehicle})), speed = AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle}));
  if (bot.gliding || height > 7.0f || (height > 3.5f && speed > 35.0f)) {
    if (bot.rolling_since) g.Call(kControlLandingGear, {bot.vehicle, 1}), bot.rolling_since = 0, bot.doing = Doing::kNothing;
    return false;
  }
  const Vec at = g.Coords(bot.vehicle);
  const float way = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})) * 0.01745329f;
  static std::array<uint32_t, kMaxPlayers> pushed{}, throttles{};  // by the start they belong to; when they last opened it
  const Bot* first = g_match.bots.data();
  const size_t who = first && &bot >= first && &bot < first + g_match.bots.size() ? size_t(&bot - first) + 1 : 0;
  uint32_t &push = pushed[who], &throttle = throttles[who];
  const bool coop = g_match.mode == Mode::kMission && Mission{{g}}.Coop();
  const auto away = [&] {
    g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(at.x - std::sin(way) * 1500), F(at.y + std::cos(way) * 1500), F(at.z + 220), 4,
                               F(65.0f), F(1.0f), F(-1.0f), 150, 80});
  };
  if (now - bot.rolled_at > 2000) bot.rolling_since = 0;  // an earlier start that came to nothing
  bot.rolled_at = now;
  if (!bot.rolling_since) {
    bot.rolling_since = now, throttle = 0;
    g.Call(kSetVehicleEngineOn, {bot.vehicle, 1, 1});
    away();
  }
  const uint32_t rolls = now - bot.rolling_since;
  if (rolls > (bot.lent || !coop ? 45000u : 26000u) || (coop && rolls > 16000 && !bot.lent && !g.OnScreen(at, 8.0f))) {  // something is in the way
    g.Call(kSetEntityCoords, {bot.vehicle, F(at.x), F(at.y), F(at.z + 120.0f), 1, 0, 0, 1});
    g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(60.0f)});
    REXLOG_WARN("[online] {} HELPED: lifted off, {} s on the ground and {:.0f} m/s", bot.name, rolls / 1000, speed);
    return true;
  }
  // First it is the pilot's: their own way up, and when that does not get them going, full throttle
  // straight on until it is fast enough to climb. Only who still stands there after that is pushed. In
  // co-op at once: there it has been tried with all the planes of the heists.
  constexpr uint32_t kFullAhead = 23;
  if (!coop && rolls < 14000) {
    if (rolls > 3500 && speed < 48.0f && now - throttle > 1800) {
      if (!throttle) REXLOG_INFO("[online] {} opens the throttle, {:.0f} m/s after {} ms", bot.name, speed, rolls);
      g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, kFullAhead, 2200});
      throttle = now;
    } else if (throttle > 1 && speed >= 48.0f) {
      REXLOG_INFO("[online] {} pulls up, {:.0f} m/s after {} ms", bot.name, speed, rolls);
      away();
      throttle = 1;
    }
    return true;
  }
  if (!coop && throttle > 1) away(), throttle = 1;
  const float want = coop ? std::min(62.0f, 6.0f + 0.013f * float(rolls)) : std::min(62.0f, 8.0f + 0.012f * float(rolls - 14000));
  if (speed >= want) return true;
  g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(want)});
  if (!coop && push != bot.rolling_since) {
    push = bot.rolling_since;
    REXLOG_WARN("[online] {} HELPED: pushed for take-off, had {:.0f} m/s after {} ms", bot.name, speed, rolls);
  }
  return true;
}

// A hidden place near the action, for who comes back in a job that says so.
bool NearAction(const Mission& m, uint32_t player, bool drives, Vec& at, float& heading) {
  const Game& g = m.g;
  const int team = g_match.side[player];
  const uint32_t rule = m.Rule(team);
  if (m.Coop() || rule >= Mission::kRules || !(g.Global(m.TeamAt(team) + 1620) >> rule & 1)) return false;
  Vec foe;
  const Bot& bot = g_match.bots[player - 1];
  if (NearestEnemy(g, player, bot.ped ? g.Coords(bot.ped) : g.Coords(g.Call(kPlayerPedId, {})), &foe) > 1e8f) return false;
  // On their way to somewhere: better in front of them.
  Vec ahead{};
  for (uint32_t i = 0; i < Mission::kPlaces; i++)
    for (int t = 0; t < m.Teams(); t++)
      if (t != team && m.PlaceOpen(i, t)) ahead = (m.PlaceAt(i) - foe) * (1.0f / std::max(1.0f, Distance2D(m.PlaceAt(i), foe)));
  for (int tries = 0; tries < 14; tries++) {
    const float turn = Random(0.0f, 6.28f), out = Random(90.0f, 180.0f);
    Vec want = foe + Vec{std::cos(turn), std::sin(turn), 0} * out;
    if (tries < 8 && (ahead.x != 0 || ahead.y != 0)) want = foe + Vec{ahead.x, ahead.y, 0} * Random(120.0f, 220.0f) + Vec{std::cos(turn), std::sin(turn), 0} * 25.0f;
    Vec found;
    const uint32_t out_at = g.Scratch();
    if (drives) {
      if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(want.x), F(want.y), F(want.z), out_at, out_at + 12, 1, F(3.0f), 0})) continue;
      found = {AsFloat(rd(g.base, out_at)), AsFloat(rd(g.base, out_at + 4)), AsFloat(rd(g.base, out_at + 8))};
    } else if (!SafePlace(g, want, found)) {
      continue;
    }
    if (std::fabs(found.z - foe.z) > 25 || Distance2D(found, want) > 60 || g.OnScreen(found, 3.0f) || NearestEnemy(g, player, found) < 60) continue;
    at = found, heading = HeadingOf(foe - found);
    return true;
  }
  return false;
}

bool VersusAct(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  if (bot.lent && now - bot.took_at > 2000 && !g.Call(kIsPedInVehicle, {bot.ped, bot.vehicle, 0})) GetOff(m, player);
  if (m.Subtype() == 5) {
    if (TakeRide(m, player, now)) return true;
    // No car is worth it once they can shoot.
    if (bot.lent && !IsForWar(bot.vehicle_model) && !Flies(g, bot) && NearestEnemy(g, player, g.Coords(bot.ped)) < 60) {
      g.Call(kTaskLeaveVehicle, {bot.ped, bot.vehicle, 0});
      GetOff(m, player);
      bot.wanted_at = now + 60000;
    }
    return false;
  }
  if (bot.pilot || m.VehicleKind(0, team) == kGetIn) return Pilot(m, player, now);
  if (const uint32_t kind = m.VehicleKind(0, team); kind == kProtect || kind == kDestroy) return Wing(m, player, kind, now);
  if (const Mission::Area area = m.AreaOf(team); area.any && area.radius < 80 && m.AtKillRule(team) && m.Lives(team) > 0 && !bot.vehicle) {
    Hold(m, player, area, now);
    return true;
  }
  return false;
}

void VersusDied(const Mission& m, uint32_t player) {
  if (g_match.bots[player - 1].lent) GetOff(m, player);
  g_match.bots[player - 1].wants = -1, g_match.bots[player - 1].boarding_at = 0, g_match.bots[player - 1].rolling_since = 0;
  g_match.bots[player - 1].wanted_at = 0;
}

}  // namespace gtav::online::bots
