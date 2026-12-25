// gtav - computer players in the jobs of the mission script (fm_mission_controler): last team
// standing and versus; see online_bots.cpp.
//
// The host works everything out from three sources: who takes part, their slots (S16317, 140 words
// each) and a few words of its own. A death or a kill reaches it as an event between consoles that
// these people never send, so what that event would have changed is written here. It waits without
// a limit in three places, each for a word of every slot: that all are playing (+2 = 9), that all
// have finished (+0 = 49) and that all have counted the round (G1590567+30p+24).

#include "online_bots_mission.h"

#include "online_missing.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(gtav_online_versus_real, true, "GTAV",
                    "With --xlive_local: in last team standing, versus and capture, computer players far from the player walk, drive and fly "
                    "themselves (false = they are moved along, as before)");

REXCVAR_DEFINE_BOOL(gtav_online_bot_lives, false, "GTAV",
                    "With --xlive_local: in the jobs for one side a computer player's death costs a life as a person's does, where the job has "
                    "lives (false = it costs nothing: nobody loses a heist by what the computer does)");

namespace gtav::online::bots {

int Mission::Lives(int t) const {
  static constexpr int kMore[] = {15, 20, 30, 50, 100};
  const uint32_t code = g.Global(TeamAt(t) + 35);
  return code == 0 ? -1 : code <= 10 ? int(code) : code <= 15 ? kMore[code - 11] : int(Get(12433 + uint32_t(t)));
}

// How often someone can still fall and come back. The lives are the team's (option 0), all friendly teams'
// together, by the first team's setting (option 5), or everybody's own, where the last one is no spare.
int Mission::LivesLeft(uint32_t p) const {
  const uint32_t team = uint32_t(g_match.side[p]), options = Options();
  const bool of_team = options & 1, of_friends = !of_team && options >> 5 & 1;
  const int lives = Lives(of_friends ? 0 : int(team));
  if (lives < 0) return kEndless;
  if (!of_team && !of_friends) return lives - 1 - int(Slot(p, kDeaths));
  return lives - int(Get((of_team ? 12409 : 12414) + team));  // the host's count
}

uint32_t Mission::Points(uint32_t code) {
  switch (code) {
    case 11: return 15;
    case 12: return 20;
    case 13: return 30;
    case 14: return 50;
    case 15: return 100;
    default: return code <= 10 ? code : code >= 17 && code <= 20 ? code - 6 : code >= 21 && code <= 24 ? code - 5
                  : code >= 25 && code <= 34 ? code + 6 : 0;
  }
}

Mission::Area Mission::AreaOf(int t) const {
  const uint32_t rule = Rule(t);
  if (rule >= kRules || !(g.Global(TeamAt(t) + 1618) >> rule & 1)) return {};
  const uint32_t at = TeamAt(t) + 372 + 23 * rule;
  Area area{g.GlobalVec(at), g.GlobalFloat(at + 9), true};
  if (area.radius <= 0) {
    const Vec a = g.GlobalVec(at + 3), b = g.GlobalVec(at + 6);
    area.centre = (a + b) * 0.5f, area.radius = 0.5f * std::max(Distance2D(a, b), g.GlobalFloat(at + 10));
  }
  area.any = area.radius > 1;
  return area;
}

namespace {

// Those who are far from the player, in the jobs of team against team.
struct Far {
  uint32_t car = 0;           // from the street, for a long way
  uint32_t boards_since = 0, no_car_until = 0, out_at = 0;
  uint32_t waits_since = 0;   // for the ground
  int place = -1;             // a plane: which place it is near, since when, and is it led there?
  uint32_t near_since = 0;
  bool led = false;
};
std::array<Far, kMaxPlayers> g_far;
bool g_wide = false;  // the job is spread wider than one circle of ground to walk on
bool Real() { return REXCVAR_GET(gtav_online_versus_real); }

constexpr uint32_t kRounds = 2398837;  // bit 0: between two rounds; +8 rounds less one, +9 which, +10 all played
constexpr uint32_t RoundBlock(uint32_t p) { return 1590567 + 30 * p + 20; }

// The weapons a job hands out: a bit each in the team's part of the job file (bit 0 is armour).
constexpr uint32_t kKit[] = {
    0,          0x1B06D571, 0x5EF9FEC4, 0x22D8FE39, 0x13532244, 0x2BE6766B, 0x9D07F764, 0x7FD62962, 0xBFEFFF6D, 0x83BF0278,
    0xAF113F99, 0x05FC3C11, 0x0C472FE2, 0x1D073A89, 0x7846A318, 0xE284C527, 0xA284510B, 0xB1CA77B1, 0x42BF8A85, 0x93E220BD,
    0x2C3731D9, 0,          0x99B507EA, 0x958A4A8F, 0xC0A3098D, 0x1B06D571, 0x1D073A89, 0xC0A3098D, 0x7FD62962};
// The one gun of a job where everybody starts with the same.
uint32_t CommonGun(uint32_t index) {
  switch (index) {
    case 1: return 0x5EF9FEC4;
    case 2: return 0x22D8FE39;
    case 3: return 0x1D073A89;
    case 4: return 0x7846A318;
    case 5: return 0xE284C527;
    case 6: return 0x13532244;
    case 7: return 0x2BE6766B;
    case 8: return 0x9D07F764;
    case 9: return 0x7FD62962;
    case 10: return 0xBFEFFF6D;
    case 11: return 0x83BF0278;
    case 12: return 0xAF113F99;
    case 13: return 0x05FC3C11;
    case 14: return 0x0C472FE2;
    case 15: return 0xA284510B;
    case 16: return 0xB1CA77B1;
    case 17: return 0x42BF8A85;
    case 42: return 0x47757124;
    default: return 0x1B06D571;
  }
}

}  // namespace

// The guns of a team; none at all is possible, then they have to do without.
std::vector<uint32_t> GunsOf(const Mission& m, int team, const Bot& bot, bool& armour) {
  const Game& g = m.g;
  std::vector<uint32_t> guns;
  const uint32_t options = m.Options(), kit = g.Global(m.TeamAt(team) + 40);
  armour = kit & 1;
  // Not for them: what blows up in one's own face, and the parachute.
  for (uint32_t bit = 1; bit < std::size(kKit); bit++)
    if (kit >> bit & 1 && kKit[bit] && bit != 16 && bit != 17 && bit != 19 && bit != 20) guns.push_back(kKit[bit]);
  const bool kit_only = options >> 24 & 1 || g.Global(1657443) >> (1 + team) & 1;
  if (kit_only) return guns;
  if (options & (3u << 18)) return {CommonGun(g.Global(1622982))};
  guns.push_back(OwnGun(g, bot));  // on top of what the job gives
  return guns;
}

namespace {

// ---- who is where at the start ------------------------------------------------------------------

struct Place {
  Vec at;
  float heading = 0;
};

// A team's starting places: at first one nobody stands on, later the one farthest from the enemy.
Place ChoosePlace(const Mission& m, uint32_t player, bool first) {
  const Game& g = m.g;
  const uint32_t team = uint32_t(g_match.side[player]);
  const uint32_t count = std::min(15u, g.Global(1643419 + team));
  Place best{g.Coords(g.Call(kPlayerPedId, {})), 0};
  float best_score = -1e9f;
  for (uint32_t i = 0; i < count; i++) {
    const uint32_t at = 1643899 + 121 * team + 8 * i;
    const Place place{g.GlobalVec(at), g.GlobalFloat(at + 3)};
    float enemy = 300, friendly = 20;
    for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
      const uint32_t ped = PedOf(g, other);
      if (other == player || !ped || g.Dead(ped)) continue;
      const float away = Distance(g.Coords(ped), place.at);
      (Enemies(player, other) ? enemy : friendly) = std::min(Enemies(player, other) ? enemy : friendly, away);
    }
    if (first && !i && count > 1 && int(team) == g_match.side[0]) continue;  // the player's own
    float score = (first ? 0.0f : enemy) - (friendly < 2.5f ? 500.0f : 0.0f) - 0.1f * float(i);
    if (!first && g.OnScreen(place.at, 1.5f)) score -= 100;
    if (score > best_score) best_score = score, best = place;
  }
  return best;
}

// What a team starts in, and what it comes back in.
uint32_t TeamVehicle(const Mission& m, int team) {
  return m.Options() >> 30 & 1 ? m.g.Global(1618951 + uint32_t(team)) : 0;
}
uint32_t NextVehicle(const Mission& m, int team) {
  const uint32_t rule = m.Rule(team);
  return rule < Mission::kRules && m.g.Global(m.TeamAt(team) + 2593) >> rule & 1 ? m.g.Global(1618951 + uint32_t(team)) : 0;
}

// Team mates have their own part of a job, often two against thirty: they shoot like people who know how.
uint32_t Aim(const Mission& m, const Bot& bot) { return uint32_t(m.Coop() ? 36 + 26 * bot.skill : 32 + 38 * bot.skill); }

}  // namespace

// Somebody of the crew against the game's own people, whosever body it is.
void CoopBody(const Mission& m, Bot& bot) {
  const Game& g = m.g;
  const uint32_t ped = bot.ped;
  MakeFighter(g, bot, g.Global(1573486 + uint32_t(g_match.side[size_t(&bot - g_match.bots.data()) + 1])));
  g.Call(kSetPedCombatMovement, {ped, 1});
  AgainstMany(g, ped);
  g.Call(kSetPedCombatRange, {ped, uint32_t(1 + Random(2))});
  bot.most = 200 + int(std::min(bot.level, 100u)) * 128 / 100;
  g.Call(kSetPedMaxHealth, {ped, uint32_t(bot.most)}), g.Call(kSetEntityHealth, {ped, uint32_t(bot.most)});
  g.Call(kSetPedAccuracy, {ped, Aim(m, bot)});
  g.Call(kSetPedCanBeKnockedOffVehicle, {ped, 1});
}

namespace {

bool CreateMember(const Mission& m, uint32_t player, bool first) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  Place place = ChoosePlace(m, player, first);
  if (m.Coop() && !first) CoopPlace(m, player, place.at);
  const uint32_t model = m.Coop() ? 0 : first ? TeamVehicle(m, team) : NextVehicle(m, team);
  const bool drives = model != 0, plane = drives && g.Call(kIsThisModelAPlane, {model}), flies = plane || (drives && g.Call(kIsThisModelAHeli, {model}));
  if (!first) NearAction(m, player, drives, place.at, place.heading);
  if (!first && flies) place.at.z += plane ? 150.0f : 40.0f;
  if (!first && m.Coop() && InOthersBody(player) && g.Exists(bot.ped)) {  // the same body: it is somebody else's, who comes back to it
    ShowTag(g, bot, false), RemoveBlip(g, bot);
    g.Call(kResurrectPed, {bot.ped}), g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoords, {bot.ped, F(place.at.x), F(place.at.y), F(place.at.z), 1, 0, 0, 1});
    g.Call(kSetEntityHeading, {bot.ped, F(place.heading)});
    bot.vehicle = 0, bot.vehicle_model = 0, bot.died_at = 0, bot.loud = -1, bot.target_player = -1, bot.still_since = 0, bot.doing = Doing::kNothing;
    CoopBody(m, bot);
    if (const uint32_t gun = std::exchange(bot.weapon, 0)) Arm(g, bot, gun);
    return true;
  }
  uint32_t vehicle = 0, ped = 0;
  if (drives) {
    vehicle = g.Call(kCreateVehicle, {model, F(place.at.x), F(place.at.y), F(place.at.z + 0.3f), F(place.heading), 0, 0});
    if (!vehicle) return false;
    ped = g.Call(kCreatePedInsideVehicle, {vehicle, 26, bot.woman ? kWoman : kMan, kNone, 0, 0});
    if (!ped) {
      g.Delete(vehicle);
      return false;
    }
    Customise(g, vehicle, model);
    if (!flies) g.Call(kSetVehicleOnGroundProperly, {vehicle});
    g.Call(kSetVehicleEngineOn, {vehicle, 1, 1});
    g.Call(kSetEntityLoadCollisionFlag, {vehicle, 1});  // the ground under it, wherever the player is
    if (flies) g.Call(kSetHeliBladesFullSpeed, {vehicle});
  } else {
    ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(place.at.x), F(place.at.y), F(place.at.z), F(place.heading), 0, 0});
    if (!ped) return false;
  }
  ShowTag(g, bot, false);
  RemoveBlip(g, bot);
  g.Delete(bot.ped), g.Delete(bot.vehicle);
  bot.ped = ped, bot.vehicle = vehicle, bot.vehicle_model = drives ? model : 0;
  bot.weapon = 0, bot.died_at = 0, bot.loud = -1, bot.target_player = -1, bot.still_since = 0, bot.doing = Doing::kNothing;
  DressUp(g, bot);
  MakeFighter(g, bot, g.Global(1573486 + uint32_t(team)));
  bool armour = false;
  const std::vector<uint32_t> guns = GunsOf(m, team, bot, armour);
  bot.armed = !guns.empty();
  for (uint32_t gun : guns) Arm(g, bot, gun);
  if (!m.Coop() && guns.size() > 1) {  // in hand: what the job says, but no knife or bat
    const uint32_t bit = g.Global(m.TeamAt(team) + 88);
    uint32_t hand = bit < std::size(kKit) ? kKit[bit] : 0;
    if (std::find(guns.begin(), guns.end(), hand) == guns.end()) {
      hand = 0;
      for (uint32_t gun : guns)
        if (gun != 0x99B507EA && gun != 0x958A4A8F) hand = gun;
    }
    if (hand && hand != bot.weapon) bot.weapon = hand, g.Call(kSetCurrentPedWeapon, {ped, hand, 1});
  }
  if (armour) g.Call(kSetPedArmour, {ped, 100});
  if (vehicle && !bot.armed) g.Call(kSetBlockingOfNonTemporaryEvents, {ped, 1});  // or they stop to fight with bare hands
  if (vehicle) {
    g.Call(kSetPedCombatAttributes, {ped, 3, 0});  // stays in it
    g.Call(kSetPedCombatAttributes, {ped, 2, 1});  // and shoots out of it
    g.Call(kSetPedCombatAttributes, {ped, 53, 1});
    g.Call(kSetDriverAbility, {ped, F(1.0f)});
    g.Call(kSetDriverAggressiveness, {ped, F(0.5f + 0.5f * bot.skill)});
  }
  g.Call(kSetPedCanBeKnockedOffVehicle, {ped, 1});  // or every shot takes them off their bike
  // Those who only have to last hold the middle.
  if (m.Coop()) CoopBody(m, bot);
  else if (const Mission::Area area = m.AreaOf(team); area.any && (!m.AtKillRule(team) || (m.Subtype() == 4 && area.radius < 80 && !drives)))
    g.Call(kSetPedSphereDefensiveArea, {ped, F(area.centre.x), F(area.centre.y), F(area.centre.z), F(0.5f * area.radius), 0, 0});
  bot.sight = !m.Coop() && m.AreaOf(team).radius > 400 ? 260.0f : 110.0f;  // from roof to roof
  if (bot.sight > 200) g.Call(kSetPedSeeingRange, {ped, F(300.0f)});
  AddBlip(g, bot, vehicle ? vehicle : ped, Enemies(0, player) ? 1 : 3, 0.7f);
  if (first) g.Call(kFreezeEntityPosition, {vehicle ? vehicle : ped, 1});
  else if (flies) g.Call(kSetVehicleForwardSpeed, {vehicle, F(g.Call(kIsThisModelAPlane, {model}) ? 60.0f : 1.0f)});
  return true;
}

// ---- kills and deaths ---------------------------------------------------------------------------

// What the event of a kill would have changed. The player's own kills of these people raise no
// event either.
void CountKill(const Mission& m, uint32_t killer, uint32_t victim) {
  const Game& g = m.g;
  if (killer == victim || !Enemies(killer, victim)) return;
  const int own = g_match.side[killer], theirs = g_match.side[victim];
  m.Add(killer, Mission::kKills, 1);
  if (killer) g_match.bots[killer - 1].kills++;
  else m.Set(uint32_t(9188 + theirs), m.Get(uint32_t(9188 + theirs)) + 1);
  const uint32_t doing = m.Slot(killer, Mission::kObjective), pair = uint32_t(12063 + 5 * own + theirs);
  if (doing == 21 || doing == uint32_t(22 + theirs)) m.Set(pair, m.Get(pair) + 1);
  if (m.Over() || m.Rule(own) >= Mission::kRules || !m.Counts(own, theirs)) return;
  const uint32_t points = Mission::Points(g.Global(m.TeamAt(own) + 1628 + m.Rule(own)));
  if (!points) return;
  m.Add(killer, Mission::kScore, points);
  m.Set(uint32_t(11962 + own), m.Get(uint32_t(11962 + own)) + points);
  if (m.KillRule(own) >= 7) m.Add(killer, Mission::kRuleKills, points);
}

bool Out(const Mission& m, uint32_t player) {
  if (m.Coop()) return g_match.bots[player - 1].lifeless;
  const int lives = m.Lives(g_match.side[player]);
  return lives >= 0 && int(m.Slot(player, Mission::kDeaths)) >= lives;
}

void Died(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  int killer = -1;
  if (!KilledBy(g, bot, now, killer)) return;
  bot.died_at = now;
  bot.deaths++;
  KillLine(g, killer, player);
  if (killer >= 0) CountKill(m, uint32_t(killer), player);
  if (Far& f = g_far[player]; f.car) {
    if (bot.vehicle == f.car) bot.vehicle = 0, bot.vehicle_model = 0;  // stays in the street
    f = {};
  }
  if (m.Coop()) {
    // The host sees it in their slot (CoopSlot) and counts it for the team. Who only vanished has not died.
    if (const int left = m.LivesLeft(player); left != Mission::kEndless && g.Exists(bot.ped) && !m.Over() && REXCVAR_GET(gtav_online_bot_lives)) {
      bot.lives_used++, bot.lifeless = left <= 0;
      REXLOG_INFO("[online] {} (team {}, rule {}) has fallen, a life less: {} left{}", bot.name, g_match.side[player], m.Rule(g_match.side[player]),
                  std::max(0, left - 1), bot.lifeless ? ", is out" : "");
    }
    bot.fell_at = g.Coords(bot.ped);
    bot.vests = std::max(bot.vests, 3);  // nobody comes back with nothing on
    REXLOG_INFO("[online] {} is down at {:.0f} {:.0f} {:.0f}, time {}", bot.name, bot.fell_at.x, bot.fell_at.y, bot.fell_at.z, bot.deaths);
    ShowTag(g, bot, false);
    RemoveBlip(g, bot);
    DropErrand(m, player);
    ForgetJump(player);
    CoopLetLie(g, bot);
    return;
  }
  m.Add(player, Mission::kDeaths, 1);
  if (m.Subtype() == 6) CaptureDied(m, player);
  else VersusDied(m, player);
  if (Out(m, player)) REXLOG_INFO("[online] {} is out", bot.name);
  ShowTag(g, bot, false);
  RemoveBlip(g, bot);
}

// ---- what they do -------------------------------------------------------------------------------

// Some jobs are a run through a corridor, a river bed for one, and leaving it for long means being
// out. There the way is along its middle, 100 m at a time; where there are two, from the second into
// the first.
struct Corridor {
  Vec from, along;  // a unit vector on the ground
  float length = 0, width = 0;
  bool any = false;

  Corridor(const Game& g, uint32_t at) : from(g.GlobalVec(at + 3)), width(g.GlobalFloat(at + 10)) {
    const Vec to = g.GlobalVec(at + 6);
    length = Distance2D(from, to);
    any = g.GlobalFloat(at + 9) <= 0 && width > 1 && width < 300 && length > 2 * width;
    if (any) along = (to - from) * (1.0f / length);
  }
  float Aside(const Vec& v) const { return std::fabs((v.x - from.x) * along.y - (v.y - from.y) * along.x); }
  float Along(const Vec& v) const { return (v.x - from.x) * along.x + (v.y - from.y) * along.y; }
};

Vec NextOnTheWay(const Mission& m, int team, const Vec& at, const Vec& to, bool& narrow) {
  narrow = false;
  if (m.Rule(team) >= Mission::kRules) return to;
  const uint32_t rule = 23 * m.Rule(team);
  const Corridor run(m.g, m.TeamAt(team) + 372 + rule), entry(m.g, m.TeamAt(team) + 764 + rule);
  // Still far from it, they get there by road like everybody else.
  if (m.Coop() && run.any && (run.Aside(at) > run.width || std::fabs(run.Along(at) - std::clamp(run.Along(at), 0.0f, run.length)) > 60.0f)) return to;
  narrow = run.any;
  if (!run.any || run.Aside(to) > 0.45f * run.width || Distance2D(at, to) < 140) return to;
  if (entry.any && run.Aside(at) > 0.2f * run.width && entry.Aside(at) < 0.5f * entry.width) {
    const float cross = run.along.x * entry.along.y - run.along.y * entry.along.x;
    const Vec d = entry.from - run.from;
    if (std::fabs(cross) > 0.1f)  // where the two meet
      return run.from + run.along * std::clamp((d.x * entry.along.y - d.y * entry.along.x) / cross, 0.0f, run.length);
  }
  const float here = run.Along(at), there = run.Along(to), way = there > here ? 1.0f : -1.0f;
  const float next = (std::floor(way * here / 100.0f + 0.4f) + 1.0f) * 100.0f * way;
  return way * next < way * there ? run.from + run.along * next : to;
}

void Fight(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const bool plane = bot.vehicle && g.Call(kIsThisModelAPlane, {bot.vehicle_model});
  if (plane && TakesOff(g, bot, now)) return;
  if (bot.vehicle && !plane && !g.Call(kIsThisModelAHeli, {bot.vehicle_model})) {
    if (bot.target_player < 0 || int32_t(now - bot.chosen_at) > 9000 || g.Dead(PedOf(g, uint32_t(bot.target_player)))) ChooseTarget(g, player, now);
    if (bot.target_player < 0) return;
    const uint32_t prey = PedOf(g, uint32_t(bot.target_player));
    const float away = Distance(g.Coords(bot.ped), g.Coords(prey));
    if (away > 130 || (bot.armed && away > 45 && !g.Call(kHasEntityClearLosToEntity, {bot.ped, prey, 17}))) {  // there first
      bool narrow = false;
      GoTo(m, player, NextOnTheWay(m, g_match.side[size_t(bot.target_player)], g.Coords(bot.ped), g.Coords(prey), narrow), now);
      return;
    }
  }
  const uint32_t before = bot.tasked_at, was = bot.prey;
  if (bot.vehicle && !plane && !bot.armed && !g.Call(kIsThisModelAHeli, {bot.vehicle_model})) {  // a car is all they have: run them over
    const uint32_t prey = PedOf(g, uint32_t(bot.target_player));
    bool narrow = false;
    const Vec way = NextOnTheWay(m, g_match.side[size_t(bot.target_player)], g.Coords(bot.ped), g.Coords(prey), narrow);
    Ram(g, bot, prey, way, narrow, now);
    return;
  }
  Hunt(g, player, now);
  if (!plane || !bot.prey || bot.target_player < 0 || (bot.tasked_at == before && bot.prey == was)) return;
  g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, g.Call(kGetVehiclePedIsIn, {bot.prey, 0}), bot.prey, 0, 0, 0, 6, F(70.0f), F(-1.0f),
                             F(-1.0f), 150, 60});
}

// The place a team has to reach that is nearest, or none.
int NearestPlace(const Mission& m, int team, const Vec& at) {
  if (!m.AtPlaceRule(team) || m.PlaceRule(team) != 4) return -1;
  int best = -1;
  float nearest = 1e9f;
  for (uint32_t i = 0; i < Mission::kPlaces; i++) {
    if (!m.PlaceOpen(i, team)) continue;
    const float away = Distance(m.PlaceAt(i), at);
    if (away < nearest) nearest = away, best = int(i);
  }
  return best;
}

// An enemy who is not driving past, within so many metres.
bool FoeOnFoot(const Game& g, uint32_t player, float reach) {
  const Vec at = g.Coords(g_match.bots[player - 1].ped);
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    const uint32_t ped = Enemies(player, other) ? PedOf(g, other) : 0;
    if (!ped || g.Dead(ped) || Distance(g.Coords(ped), at) > reach) continue;
    if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {ped, 0}); !in || AsFloat(g.Call(kGetEntitySpeed, {in})) < 6.0f) return true;
  }
  return false;
}

// A car from the street is for the way only: they get out where there is somebody to fight, unless
// they bring something home. True while they do.
bool LeavesCar(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Far& f = g_far[player];
  if (!f.car || bot.vehicle != f.car) return false;
  if (!g.Call(kIsPedInVehicle, {bot.ped, f.car, 0})) {
    bot.vehicle = 0, bot.vehicle_model = 0, bot.boarding_at = 0, bot.doing = Doing::kNothing;
    return false;
  }
  if (bot.cargo >= 0 || !FoeOnFoot(g, player, 55.0f)) return false;
  if (now - f.out_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, f.car, 0}), f.out_at = now;
  return true;
}

// A long way for those on foot: in a car from the next road, as anyone would. Not in the jobs that are
// about getting there on foot. True while they get in or out.
bool RidesThere(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  Far& f = g_far[player];
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (in ? in != f.car : bot.vehicle && bot.vehicle != f.car) return false;
  if (!in) {
    const Vec at = g.Coords(bot.ped);
    if (m.Subtype() == 4 && !TeamVehicle(m, g_match.side[player])) return false;
    if (int32_t(now - f.no_car_until) < 0 || std::fabs(to.z - at.z) > 60.0f) return false;
    if (!f.boards_since && Distance2D(at, to) < 450.0f) return false;  // fetching one takes as long as running that far
    if (bot.cargo < 0 && FoeOnFoot(g, player, 60.0f)) return false;
  }
  const bool busy = TakesCar(m, player, to, now);
  if (InOwnCar(g, player)) {
    f.car = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}), f.boards_since = 0;
  } else if (!busy) {
    f.boards_since = 0;
  } else if (!f.boards_since) {
    f.boards_since = now;
  } else if (now - f.boards_since > 60000) {  // from a roof, say
    f.boards_since = 0, f.no_car_until = now + 120000;
    REXLOG_INFO("[online] {} finds no way to a car, goes on foot", bot.name);
    return false;
  }
  return busy;
}

// Is there no other way but to move them along? The ground has not come for a long time, or a plane
// goes round and round the place it should fly through.
bool NeedsHelp(const Mission& m, uint32_t player, uint32_t body, uint32_t now) {
  Far& f = g_far[player];
  const bool waits = m.g.Call(kIsEntityWaitingForWorldCollision, {body}) != 0;
  if (!waits) f.waits_since = 0;
  else if (!f.waits_since) f.waits_since = now;
  return f.led || (waits && now - f.waits_since > 8000);
}

void Act(const Mission& m, uint32_t player, uint32_t now) {
  if (m.Coop()) return CoopAct(m, player, now);
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  const Vec at = g.Coords(bot.ped);
  if (at.z < g_match.floor - 60.0f && g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 250.0f), g.Scratch()}) &&
      AsFloat(rd(g.base, g.Scratch())) > at.z + 6.0f) {  // fell through the world
    g.Call(kSetEntityHealth, {bot.ped, 0});
    return;
  }
  if (LeavesCar(m, player, now)) return;
  if (m.Subtype() == 6) {
    if (CaptureAct(m, player, now)) return;
  } else {
    if (bot.vehicle && !bot.lent) {
      if (g.Call(kIsPedInVehicle, {bot.ped, bot.vehicle, 0})) bot.boarding_at = 0;
      else if (BackIn(g, bot, now)) return;
    }
    if (VersusAct(m, player, now)) return;
  }
  const Mission::Area area = m.AreaOf(team);
  const int place = NearestPlace(m, team, at);
  if (place >= 0) {
    const bool plane = bot.vehicle && g.Call(kIsThisModelAPlane, {bot.vehicle_model});
    const Vec there = m.PlaceAt(uint32_t(place)), off = there - at;
    const float radius = m.PlaceRadius(uint32_t(place)) * (plane ? 1.4f : 1.0f);
    Far& f = g_far[player];
    if (!plane || f.place != place || Distance2D(at, there) > 1200.0f) f.place = place, f.near_since = now, f.led = false;
    else if (now - f.near_since > 75000) f.led = true;  // its turns are too wide for it
    if (std::max({std::fabs(off.x), std::fabs(off.y), std::fabs(off.z)}) <= radius) {
      const uint32_t rule = m.Rule(team);
      if (Tell(m, player, kPlace, uint32_t(place), rule, now)) REXLOG_INFO("[online] {} has reached place {}", bot.name, place);
      Fight(m, player, now);
      return;
    }
    bot.arrival = 0;
    // On the way: shoot at who comes close, but do not stay for it.
    const bool pressed = bot.armed && !bot.vehicle && Pressed(g, player, 32.0f);
    if (pressed && now % 9000 < 5000) Fight(m, player, now);
    else GoTo(m, player, there, now);
    return;
  }
  if (m.Subtype() != 6) bot.arrival = 0;
  if (area.any && Distance2D(at, area.centre) > area.radius * 0.95f) {
    GoTo(m, player, area.centre, now);
    return;
  }
  Fight(m, player, now);
}

}  // namespace

// ---- shared with capture ------------------------------------------------------------------------

// Sits in a car from the street, or is on the way to its door.
bool TakesStreetCar(uint32_t player) { return g_far[player].boards_since || (g_far[player].car && g_match.bots[player - 1].vehicle == g_far[player].car); }

// Far from the player, too, they walk, drive and fly by themselves: KeepWorld has the ground there. Only
// where that does not work are those nobody can see moved along, at the pace they would have.
void GoTo(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (const Vec* const gate = m.Coop() ? BaseGate(g.Coords(bot.ped), to) : nullptr) {
    const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
    if (!in && WalksIntoBase(g, bot, now)) return;
    if (in && !Flies(g, in) && Distance2D(g.Coords(in), *gate) < 16.0f) {
      if (bot.doing != Doing::kStopping || now - bot.tasked_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, in, 0}), bot.doing = Doing::kStopping, bot.tasked_at = now;
      return;
    }
    if (!in || !Flies(g, in)) return GoTo(m, player, *gate, now);
  }
  if (m.Coop() && (LeavesBase(m, player, to, now) || OutOfYard(m, player, to, now) || FromTheWater(m, player, to, now) || ThroughTunnel(m, player, to, now))) return;
  if (m.Coop() ? TakesCar(m, player, to, now) : Real() && RidesThere(m, player, to, now)) return;
  const Vec at = g.Coords(bot.ped);
  const bool sits = bot.vehicle && g.Call(kIsPedInVehicle, {bot.ped, bot.vehicle, 0});
  const uint32_t body = sits ? bot.vehicle : bot.ped;
  const bool plane = sits && g.Call(kIsThisModelAPlane, {bot.vehicle_model}), heli = sits && g.Call(kIsThisModelAHeli, {bot.vehicle_model});
  const bool bicycle = sits && g.Call(kIsThisModelABicycle, {bot.vehicle_model});
  bool narrow = false;
  const Vec next = plane || heli ? to : NextOnTheWay(m, g_match.side[player], at, to, narrow);
  const float speed = !sits ? 5.0f : plane ? 65.0f : heli ? 40.0f : bicycle ? 11.0f + 3.0f * bot.skill : 18.0f + 8.0f * bot.skill;
  const float seconds = std::min(0.5f, 0.001f * float(now - bot.moved_at)), away = Distance(at, g_match.viewer);
  bot.moved_at = now;
  const bool help = !m.Coop() && (Real() ? NeedsHelp(m, player, body, now) : away > 230 || g.Call(kIsEntityWaitingForWorldCollision, {body}));
  if (help && away > 150 && !g.OnScreen(at, 3.0f)) {
    if (!bot.gliding)
      REXLOG_WARN("[online] {} HELPED: moved along, {:.0f} m to go, {:.0f} m from the player{}", bot.name, Distance(at, to), away,
                  g_far[player].led ? ", the turns are too tight" : "");
    const float left = std::max(0.1f, Distance(at, next));
    Vec there = at + (next - at) * std::min(1.0f, speed * seconds / left);
    if (!plane && !heli && g.Call(kGetGroundZ, {F(there.x), F(there.y), F(std::max(at.z, there.z) + 12.0f), g.Scratch()}))
      if (const float ground = AsFloat(rd(g.base, g.Scratch())); std::fabs(ground - at.z) < 20.0f) there.z = ground + (sits ? 0.6f : 1.0f);
    g.Call(kSetEntityCoordsNoOffset, {body, F(there.x), F(there.y), F(there.z), 0, 0, 1});
    g.Call(kSetEntityHeading, {body, F(HeadingOf(next - at))});
    bot.gliding = true;
    return;
  }
  if (plane && TakesOff(g, bot, now)) return;
  if (bot.gliding) {
    bot.gliding = false, bot.doing = Doing::kNothing, bot.looked_at = 0;
    if (sits && !heli) {
      if (!plane) g.Call(kSetVehicleOnGroundProperly, {body});
      g.Call(kSetVehicleForwardSpeed, {body, F(plane ? speed : std::min(speed, 22.0f))});
    }
  }
  const bool drives = sits && !plane && !heli && !bicycle && !narrow && !g.Call(kIsThisModelABoat, {bot.vehicle_model});
  if (drives && !m.Coop() && Real() && BySight(g, bot, to, 24.0f, now)) return;
  // Near it, but on the street above: the way down goes round by the road, away from it at first.
  const bool other_level = m.Coop() && std::fabs(at.z - to.z) > 8.0f && Distance2D(at, to) > 12.0f;
  if ((m.Coop() || Real()) && drives && (Distance2D(at, to) > 110.0f || other_level)) {
    RoadTo(g, bot, to, 27.0f + (m.Coop() ? 6.0f : 8.0f) * bot.skill + (int32_t(bot.hurries_until - now) > 0 ? 11.0f : 0.0f), now);
    return;
  }
  if (sits && !plane && !heli) {
    DriveTo(g, bot, next, bicycle ? 13.0f + 4.0f * bot.skill : 24.0f + 10.0f * bot.skill, narrow, now);
    return;
  }
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < (sits ? 6000u : 3500u)) return;
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  // Over the hills on a long way, down to where it leads only on its last part.
  const float up = !m.Coop() && Distance2D(at, to) > 1300.0f ? std::max(to.z, plane ? 330.0f : 200.0f) : to.z;
  if (!sits) WalkTo(g, bot, next, now);
  else if (plane)
    g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(up), 4, F(60.0f), F(1.0f), F(-1.0f), m.Coop() ? 60u : uint32_t(std::max(60, int(up))), m.Coop() ? 40u : up > to.z ? 80u : 25u});
  else
    g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(up), 4, F(40.0f), F(1.0f), F(-1.0f), m.Coop() ? 40u : uint32_t(std::max(40, int(up))), 20, F(-1.0f), 0});
}

// In an event, the same as from every other player: 75, the participant, what, which one, and the
// rule it was wanted at. KeepSlot answers the host when it has it.
bool Tell(const Mission& m, uint32_t player, Reached what, uint32_t which, uint32_t rule, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (bot.arrival && now - bot.arrival < 2000) return false;
  const uint32_t event[] = {75, 0, what, player, which, rule};
  for (uint32_t i = 0; i < std::size(event); i++) wr(g.base, g.Scratch() + 4 * i, event[i]);
  g.Call(kTriggerScriptEvent, {1, g.Scratch(), uint32_t(std::size(event)), 1});
  const bool first = !bot.arrival;
  bot.arrival = now;
  return first;
}

namespace {

// ---- slots --------------------------------------------------------------------------------------

uint32_t ObjectiveOf(const Mission& m, int team, uint32_t now_doing) {
  if (m.Over() || m.TeamDone(team)) return 49;
  if (m.AtKillRule(team) && m.KillRule(team) >= 6 && m.KillRule(team) <= 10) return 15 + m.KillRule(team);
  if (m.AtPlaceRule(team) && m.PlaceRule(team) == 4) return 13;
  return now_doing == 49 ? 0 : now_doing;
}

// Before the script looks at them, every tick; it also puts right what the player's own script
// writes into the slot of someone they are watching.
void KeepSlot(const Mission& m, uint32_t player, uint32_t own_game) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  Present(g, player);
  g.SetGlobal(PlayerInfo(player), g.Global(PlayerInfo(0)));
  g.SetGlobal(PlayerInfo(player) + 103, uint32_t(team));
  g.SetGlobal(PlayerState(player) + 114, g.Global(PlayerState(0) + 114));  // the kind of job
  g.SetGlobal(PlayerState(player) + 208, 1);  // standing where they started
  if (bot.ped) {
    const Vec at = g.Coords(bot.ped);
    for (uint32_t i = 0; i < 3; i++) g.SetGlobal(PlayerState(player) + 209 + i, F(i == 0 ? at.x : i == 1 ? at.y : at.z));
  }
  m.Slot(player, Mission::kTeam, uint32_t(team));
  m.Slot(player, Mission::kGame, m.Get(Mission::kHostState) == 12 ? std::clamp(own_game, 9u, 12u) : own_game >= 9 ? 9 : 2);
  m.Slot(player, Mission::kEvent, kNone);
  if (own_game < 9) m.Slot(player, Mission::kIntroShot, 3), m.Slot(player, Mission::kIntroDone, 1);  // every camera waits for all
  constexpr uint32_t kGone = 1u << 7 | 1u << 8 | 1u << 17, kNever = 1u << 4 | 1u << 5 | 1u << 6 | 1u << 9 | 1u << 22,
                     kAtEnd = 1u << 4 | 1u << 5 | 1u << 12 | 1u << 15;
  uint32_t bits = m.Slot(player, Mission::kBits) & ~(kGone | kNever | kAtEnd);
  uint32_t more = (m.Slot(player, Mission::kMoreBits) | 1u | 1u << 11) & ~(1u << 5 | 1u << 10 | 1u << 14 | 1u << 15);
  // The player has lost it for all. When they have left the area only their own side is out with them: then it says so.
  constexpr uint32_t kLeftArea = 3u << 14;
  const bool strayed = m.Lost() && m.Slot(0, Mission::kMoreBits) & kLeftArea;
  const bool out = Out(m, player) || (m.Lost() && (!strayed || team == g_match.side[0]));
  if (static bool said = false; m.Lost() != said) {
    said = m.Lost();
    const uint32_t rule = std::min(m.Rule(g_match.side[0]), 16u), b = m.TeamAt(g_match.side[0]);
    const Vec you = g.Coords(PedOf(g, 0));
    std::string words;
    for (const uint32_t area : {b + 372 + 23 * rule, b + 764 + 23 * rule})
      for (uint32_t i = 0; i < 23; i++) words += fmt::format("{}{}", i ? " " : " | ", i > 0 && i < 12 ? fmt::format("{:.0f}", g.GlobalFloat(area + i)) : fmt::format("{:X}", g.Global(area + i)));
    if (said) REXLOG_WARN("[online] the player is out at rule {}: bits {:X} {:X}, at {:.0f} {:.0f} {:.0f}, areas{}", rule, m.Slot(0, Mission::kBits), m.Slot(0, Mission::kMoreBits), you.x, you.y, you.z, words);
  }
  constexpr uint32_t kEventHere = 12168;  // the host has their event, a bit each, until slot +99 bit 3
  bits = m.Get(kEventHere) >> player & 1 ? bits | 1u << 3 : bits & ~(1u << 3);
  if (out) bits |= kGone, more |= 1u << 10, m.Slot(player, Mission::kOutReason, 1);
  if (m.Get(Mission::kHostState) == 12) bits |= kAtEnd;
  constexpr uint32_t kSeenResult = 1u << 13;  // a heist waits for everybody to have seen how it ended
  more = m.Over() || m.Get(Mission::kHostState) == 12 ? more | kSeenResult : more & ~kSeenResult;
  m.Slot(player, Mission::kBits, bits);
  m.Slot(player, Mission::kMoreBits, more);
  m.Slot(player, Mission::kObjective, out ? 49 : ObjectiveOf(m, team, m.Slot(player, Mission::kObjective)));
  if (m.Coop()) CoopSlot(m, player);
}

// ---- rounds and the result ----------------------------------------------------------------------

void ClearRounds(const Mission& m) {
  const Game& g = m.g;
  const bool next_round = g.Global(kRounds) & 1;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    if (!next_round) {
      for (uint32_t w = 0; w < 10; w++) g.SetGlobal(RoundBlock(p) + w, 0);
      g.SetGlobal(RoundBlock(p) + 3, kNone);
    }
    g.SetGlobal(RoundBlock(p) + 4, 0);
  }
}

// Everyone adds the round to what they have. The last word opens the next round.
void CountRound(const Mission& m) {
  const Game& g = m.g;
  const uint32_t winner = m.Get(12428);
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const uint32_t at = RoundBlock(p), team = uint32_t(g_match.side[p]);
    if (g.Global(at + 3) == kNone) g.SetGlobal(at + 3, team);
    const bool won = winner < 4 && (team == winner || g_match.friends >> (4 * team + winner) & 1);
    const auto add = [&](uint32_t w, uint32_t n) { g.SetGlobal(at + w, g.Global(at + w) + n); };
    add(2, won);
    g.SetGlobal(at, g.Global(kRounds + 8)), g.SetGlobal(at + 1, g.Global(kRounds + 9));
    add(5, m.Slot(p, Mission::kScore));
    add(6, m.Slot(p, Mission::kKills) + m.Slot(p, Mission::kOtherKills));
    add(7, m.Slot(p, Mission::kDeaths));
    add(8, m.Slot(p, 82)), add(9, m.Slot(p, 81));
  }
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) g.SetGlobalBit(RoundBlock(p) + 4, 0, true);
  REXLOG_INFO("[online] round {} of {} to team {}", g.Global(kRounds + 9) + 1, g.Global(kRounds + 8) + 1, int(winner));
}

// ---- the match ----------------------------------------------------------------------------------

// A cutscene that is not on this device is over as soon as it would begin; the script then puts
// everyone where it ends.
void SkipMissingScene(const Mission& m) {
  constexpr uint32_t kScene = 6522, kIsCutscenePlaying = 0x82C78AA0;  // 0 loading, 1 playing, 2 its end
  if (!missing::CutsceneAskedFor() || m.Get(kScene) != 1 || m.g.Call(kIsCutscenePlaying, {})) return;
  m.Set(kScene, 2);
  REXLOG_INFO("[online] a missing cutscene was passed over");
}

void Prepare(const Mission& m) {
  const Game& g = m.g;
  g_match.friends = g.Global(1592460);
  g_far = {}, g_wide = false;
  // Nobody is there yet: this loads the roads of the whole map, until the match ends.
  if (!m.Coop() && Real()) KeepWorld(g, g.Call(kGetNetworkTime, {}));
  ClearRounds(m);
  if (const uint32_t kind = PlayerState(0) + 114; m.Subtype() == 4 && g.Global(kind) == 3) g.SetGlobal(kind, 4);  // lost between rounds
  for (int t = 0; t < m.Teams(); t++)
    if (const uint32_t model = g.Global(1618951 + uint32_t(t)); model && (m.Options() >> 30 & 1 || g.Global(m.TeamAt(t) + 2593)) && !m.Coop() &&
        g.Call(kIsModelInCdimage, {model}))
      g_match.vehicle_models.push_back(model);
}

void Begin(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  g_match.started = true;
  g_match.began_at = now;
  std::array<int, 4> size{};
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) size[size_t(g_match.side[p])]++;
  std::vector<Vec> places;
  for (int t = 0; t < m.Teams(); t++) {
    for (uint32_t i = 0; i < std::min(15u, g.Global(1643419 + uint32_t(t))); i++) places.push_back(g.GlobalVec(1643899 + 121 * uint32_t(t) + 8 * i));
    if (const Mission::Area area = m.AreaOf(t); area.any) places.push_back(area.centre);
  }
  for (uint32_t i = 0; i < Mission::kPlaces; i++)
    for (int t = 0; t < m.Teams(); t++)
      if (m.PlaceOpen(i, t)) places.push_back(m.PlaceAt(i));
  for (int t = 0; m.Subtype() == 6 && t < m.Teams(); t++) places.push_back(g.GlobalVec(1594726 + 5254 * uint32_t(t)));
  // One circle of ground to walk on for the whole job where that is wide enough; otherwise circles that
  // go with those who are far from the player (MissionTick).
  Vec low{1e9f, 1e9f, 0}, high{-1e9f, -1e9f, 0};
  for (const Vec& at : places) low = {std::min(low.x, at.x), std::min(low.y, at.y), 0}, high = {std::max(high.x, at.x), std::max(high.y, at.y), 0};
  g_wide = Real() && 0.5f * Distance2D(low, high) + 30.0f > 330.0f;
  if (!m.Coop() && !g_wide) KeepGround(g, places);
  if (!m.Coop()) REXLOG_INFO("[online] {:.0f} m from one end to the other, {}", Distance2D(low, high), !Real() ? "who is far is moved along" : g_wide ? "the ground goes with them" : "one circle of ground");
  REXLOG_INFO("[online] mission kind {} with {} computer players, teams of {} {} {} {}, lives {} {}", m.Subtype(),
              g_match.bots.size(), size[0], size[1], size[2], size[3], m.Lives(0), m.Lives(1));
  for (Bot& bot : g_match.bots) {
    if (!bot.ped) continue;
    g.Call(kFreezeEntityPosition, {bot.vehicle ? bot.vehicle : bot.ped, 0});
    if (bot.vehicle && g.Call(kIsThisModelAPlane, {bot.vehicle_model})) g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(60.0f)});
    bot.doing = Doing::kNothing, bot.armed_at = now + uint32_t(10000 + Random(20000));
    g.Call(kSetPedAccuracy, {bot.ped, Aim(m, bot)});
  }
}

void Stop(const Mission& m) {
  const Game& g = m.g;
  g_match.over = true;
  SwapBack(g, &m);
  REXLOG_INFO("[online] reasons {} {} {} {}", m.Get(13277), m.Get(13278), m.Get(13279), m.Get(13280));
  REXLOG_INFO("[online] mission over, team {} {}, scores {} {} {} {}, reason {} thing {}", g_match.side[0], m.Flag(20 + g_match.side[0]) ? "FAILED" : "is through", m.Get(11957), m.Get(11958), m.Get(11959), m.Get(11960),
              int(m.Get(13277 + uint32_t(g_match.side[0]))), int(m.Get(12385 + uint32_t(g_match.side[0]))));  // the reason
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {  // what they have earned, for the table of results
    const Bot& bot = g_match.bots[p - 1];
    const bool lost = m.Flag(20 + g_match.side[p]);
    constexpr uint32_t kCash = 81, kRp = 82;
    m.Slot(p, kCash, uint32_t((lost ? 1200 : 4000) + 150 * std::max(0, bot.kills) + 10 * Random(60)));
    m.Slot(p, kRp, uint32_t((lost ? 250 : 800) + 20 * std::max(0, bot.kills)));
  }
  for (Bot& bot : g_match.bots) {
    ShowTag(g, bot, false);
    if (!g.Exists(bot.ped) || g.Dead(bot.ped)) continue;
    g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
    g.Call(kSetEntityInvincible, {bot.ped, 1});
    if (!bot.vehicle && !g.Call(kGetVehiclePedIsIn, {bot.ped, 0}))  // that would throw them out of the player's car
      g.Call(kClearPedTasksImmediately, {bot.ped}), g.Call(kTaskStandStill, {bot.ped, kNone});
  }
}

void Play(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (bot.died_at) {
    const uint32_t pause = m.Coop() ? 0 : uint32_t(6000 - 1500 * bot.skill);
    if (Out(m, player) || now - bot.died_at < pause || g_match.frame < g_match.entity_wait) return;
    g_match.entity_wait = g_match.frame + 4;
    if (!CreateMember(m, player, false)) return;
    g.Call(kSetPedAccuracy, {bot.ped, Aim(m, bot)});
    bot.armed_at = now + uint32_t(6000 + Random(14000));
    return;
  }
  if (!bot.ped) {  // the job began before there was a place for them
    bot.died_at = now;
    return;
  }
  if (!g.Exists(bot.ped) || g.Dead(bot.ped)) {
    Died(m, player, now);
    return;
  }
  if ((g_match.frame + player) % 8) return;  // the rest is not for every frame
  Recover(g, bot, now, m.Coop() ? 50 + bot.most / 2 : 150);
  if (m.Coop()) Refresh(g, bot, now);
  Act(m, player, now);
  const Vec at = g.Coords(bot.ped);
  ShowTag(g, bot, Distance(at, g_match.viewer) < (Enemies(0, player) ? 25.0f : 80.0f) && g.OnScreen(at, 0.6f));
}

}  // namespace

void MissionPoints(uint8_t* base, uint32_t player, uint32_t points) {
  const uint32_t at = g_match.statics + 4 * (Mission::kSlots + Mission::kSlotSize * player + Mission::kScore);
  wr(base, at, rd(base, at) + points);
}

// The second part of a job may have more teams than the first, whose teams everybody still is in, and one that nobody is in
// has lost it at once: of the computer players, the last of a team that can spare one goes there.
void FillTeams(const Mission& m, uint32_t count) {
  constexpr uint32_t kLeast = 1592449;
  const Game& g = m.g;
  const auto least = [&](int team) { return std::clamp(int(g.Global(kLeast + uint32_t(team))), 1, 4); };
  std::array<int, 4> size{};
  for (uint32_t p = 0; p <= count; p++) size[size_t(g_match.side[p])]++;
  for (int t = 0; t < m.Teams(); t++)
    for (uint32_t p = count; p >= 1 && size[size_t(t)] < least(t); p--) {
      const int from = g_match.side[p];
      if (from == t || size[size_t(from)] <= least(from)) continue;
      size[size_t(from)]--, size[size_t(t)]++, g_match.side[p] = t;
      g.SetGlobal(PlayerInfo(p) + 103, uint32_t(t));
      REXLOG_INFO("[online] {} goes from team {} to team {}, which has too few", g_match.bots[p - 1].name, from, t);
    }
}

void MissionTick(const Game& g) {
  const Mission m{{g}};
  const uint32_t count = uint32_t(g_match.bots.size()), now = g.Call(kGetNetworkTime, {});
  if (!count) return;
  if (!g_match.prepared) {
    g_match.prepared = true;
    Prepare(m);
    // The teams change places between two rounds: whoever was with the player still is.
    const bool next_round = g.Global(kRounds) & 1;
    const int turn = next_round ? int(g.Global(PlayerInfo(0) + 103)) - int(g.Global(RoundBlock(0) + 3)) + m.Teams() : 0;
    for (uint32_t p = 1; p <= count; p++) {
      const int team = int(g.Global(next_round ? RoundBlock(p) + 3 : PlayerInfo(p) + 103));
      g_match.side[p] = (std::clamp(team, 0, m.Teams() - 1) + turn) % m.Teams();
    }
  }
  // The script runs before the player has chosen a team: whom the lobby moves for them, moves here too.
  if (const uint32_t screen = g.Global(PlayerInfo(0) + 163); !g_match.started && !(g.Global(kRounds) & 1) && screen >= 20 && screen <= 36)
    for (uint32_t p = 1; p <= count; p++) g_match.side[p] = std::clamp(int(g.Global(PlayerInfo(p) + 103)), 0, m.Teams() - 1);
  const uint32_t own_game = m.Slot(0, Mission::kGame), host = m.Get(Mission::kHostState);
  g_match.side[0] = std::clamp(int(g.Global(PlayerInfo(0) + 103)), 0, m.Teams() - 1);
  if (!g_match.started && m.Coop() && SecondPartNext(g)) FillTeams(m, count);
  for (uint32_t p = 1; p <= count; p++) KeepSlot(m, p, own_game);
  SkipMissingScene(m);
  if (m.Heist()) HeistTick(m, own_game, now);
  if (host == 0) return;

  if (!g_match.started && host == 9 && g_match.frame >= g_match.entity_wait && ModelsReady(g)) {
    for (uint32_t p = 1; p <= count; p++) {
      Bot& bot = g_match.bots[p - 1];
      if (bot.ped) continue;
      g_match.entity_wait = g_match.frame + 2;
      if (CreateMember(m, p, true)) g_match.floor = std::min(g_match.floor, g.Coords(bot.ped).z);
      else REXLOG_WARN("[online] {} could not be placed", bot.name);
      break;
    }
  }
  if (!g_match.started && own_game == 9) Begin(m, now);
  if (!g_match.started) return;

  if (m.Heist() && HeistHolds()) return;
  SwapTick(m, now);
  if (!g_match.over && (m.Over() || host == 12)) Stop(m);
  if (!g_match.over) {
    const uint32_t own = g.Call(kPlayerPedId, {});
    const bool dead = g.Dead(own);
    if (!dead) {
      g_match.own_dead = false, g_match.own_down_at = 0;
    } else if (!g_match.own_dead) {  // an explosion only says a moment later whose it was
      if (!g_match.own_down_at) g_match.own_down_at = now;
      const int killer = PlayerBehind(g, g.Call(kGetPedSourceOfDeath, {own}));
      if (killer >= 0 || now - g_match.own_down_at >= 400) {
        KillLine(g, killer, 0);
        if (killer > 0) CountKill(m, uint32_t(killer), 0);
        g_match.own_dead = true;
      }
    }
    if (m.Coop()) CoopTick(m, now), WorkTick(m, now);
    else if (Real()) {
      if (g_wide) KeepWorld(g, now);
      PilotFrame(m);  // planes that roll out on a runway (FlyTo)
    }
    for (uint32_t p = 1; p <= count; p++) Play(m, p, now);
    return;
  }
  if (host == 12 && !g_match.counted && m.Get(12428) != kNone) g_match.counted = true, CountRound(m);
  for (uint32_t p = 1; p <= count; p++) Votes(g, p);
}

}  // namespace gtav::online::bots
