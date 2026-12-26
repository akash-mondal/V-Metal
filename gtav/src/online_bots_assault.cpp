// gtav - computer team mates at a guarded place: they come together, see to the guards first, and only then take what
// stands there; see online_bots_coop.cpp.

#include <algorithm>

#include "online_bots_errands.h"

namespace gtav::online::bots {

namespace {

constexpr uint32_t kRelationshipBetweenPeds = 0x82D0DCB0, kDislikes = 4, kHates = 5, kNeutral = 3;

struct Assault {
  uint32_t rounds = 0;  // how often they went on with guards left
  Vec goal;
  bool on = false;
  uint32_t since = 0, waits_since = 0, goes_on_until = 0, saw_at = 0, fewest_at = 0, stormed_at = 0;
  uint32_t closes_since = 0, closed_at = 0;  // on the way to where shooting is worth it
  uint32_t steps_at = 0;                     // on to a place right before them
  uint32_t off_at = 0, kills = 0;            // when nobody was left for a moment, and how many they had got when it began
  Vec closes_to;
  size_t fewest = 0;
};
struct Along {  // with a mate, to help
  Vec to;
  uint32_t mate = 0, whom = 0, at = 0;  // whose errand it is; whom they went along with last, and when
};
std::array<Assault, kMaxPlayers> g_assaults;
std::array<Along, kMaxPlayers> g_along;
std::array<uint32_t, 60> g_living;  // of the job's people, for CountGuards
std::array<uint32_t, 60> g_wanted_by;  // the teams, by bits, that were after them while they lived
struct Tally {
  uint32_t rule = kNone, dead = 0, short_since = 0;
};
std::array<Tally, 4> g_tallies;  // of those each team is after

struct Foe {
  uint32_t ped = 0;
  float to_goal = 0, to_bot = 0;
  bool fights = false;
};

// What they are after themselves, as long as they do not have it yet and it stands somewhere.
bool IsAfter(const Mission& m, uint32_t player, Vec& at) {
  const Game& g = m.g;
  const uint32_t sits = g.Call(kGetVehiclePedIsIn, {g_match.bots[player - 1].ped, 0});
  for (uint32_t v = 0; v < 30; v++) {
    if (DriverOf(v) != player) continue;
    const uint32_t vehicle = m.Vehicle(v);
    if (!vehicle || vehicle == sits || AsFloat(g.Call(kGetEntitySpeed, {vehicle})) > 4.0f) return false;
    at = g.Coords(vehicle);
    return true;
  }
  const Errand& e = g_errands[player];
  if (!e.on || e.carries || e.by_hand || e.thing.kind == kLeave || e.thing.kind == kProtect || e.thing.kind == kCrowd) return false;
  if (e.thing.what == Class::kPerson && e.thing.kind == kDeliver && SomebodyHas(m, e.thing, player)) return false;
  if (e.thing.entity && e.thing.entity == sits) return false;
  at = e.thing.entity && g.Exists(e.thing.entity) ? g.Coords(e.thing.entity) : e.thing.at;
  return !OverGround(g, at);
}

// The same, or what the mate is after whom they go along with.
bool ComesFor(const Mission& m, uint32_t player, Vec& at) {
  if (IsAfter(m, player, at)) return true;
  if (!g_along[player].mate) return false;
  at = g_along[player].to;
  return true;
}

// Where a mate brings what they have got.
bool Brings(const Mission& m, uint32_t player, Vec& at) {
  const uint32_t sits = m.g.Call(kGetVehiclePedIsIn, {g_match.bots[player - 1].ped, 0});
  bool has = g_errands[player].on && g_errands[player].carries;
  for (uint32_t v = 0; v < 30 && sits && !has; v++) has = DriverOf(v) == player && m.Vehicle(v) == sits;
  const Drop drop = DropOf(m, g_match.side[player]);
  at = drop.at;
  return has && (drop.at.x != 0 || drop.at.y != 0);
}

// Somebody a team still has to bring, to reach or to look after, or one of a crowd that has to be kept quiet.
bool WantedAlive(const Mission& m, uint32_t i) {
  for (uint32_t c = 0; c < std::min(10u, m.Get(15203)); c++)
    if (m.Get(15183 + c) == i) return true;
  const Lists& people = kLists[size_t(Class::kPerson)];
  for (uint32_t t = 0; t < uint32_t(m.Teams()); t++)
    if (const uint32_t rule = m.Get(people.rule + 5 * i + t); rule < Mission::kRules && rule >= m.Rule(int(t)) && m.Get(people.kind + 5 * i + t) != kDestroy) return true;
  return false;
}

// Somebody another team is there to see to just now, and not this one: more of them may come for as long as that takes.
bool ForOthers(const Mission& m, uint32_t i, int team) {
  const Lists& people = kLists[size_t(Class::kPerson)];
  bool others = false;
  for (int t = 0; t < m.Teams(); t++) {
    if (m.TeamDone(t) || m.Get(people.rule + 5 * i + uint32_t(t)) != m.Rule(t) || m.Get(people.kind + 5 * i + uint32_t(t)) != kDestroy) continue;
    if (t == team) return false;
    others = true;
  }
  return others;
}

// Whoever guards the place, and whoever is after this one. Never somebody the job wants alive.
std::vector<Foe> FoesAt(const Mission& m, uint32_t player, const Vec& goal) {
  constexpr float kAround = 65.0f, kBeside = 50.0f, kInTheWay = 30.0f;
  const Game& g = m.g;
  const uint32_t own = g_match.bots[player - 1].ped, you = PedOf(g, 0);
  const Vec here = g.Coords(own);
  const Lists& people = kLists[size_t(Class::kPerson)];
  std::vector<Foe> foes;
  for (uint32_t i = 0; i < std::min(60u, m.Get(people.count)); i++) {
    const uint32_t ped = m.Thing(m.Get(people.net + i));
    if (!ped || g.Dead(ped)) continue;
    if (WantedAlive(m, i)) continue;
    Foe foe{ped};
    const Vec there = g.Coords(ped);
    foe.to_goal = Distance(there, goal), foe.to_bot = Distance(there, here);
    if (foe.to_goal > kAround && foe.to_bot > kBeside) continue;
    if (LiftBetween(m, here, there)) continue;
    if (ForOthers(m, i, g_match.side[player]) && (foe.to_bot > kInTheWay || !g.Call(kHasEntityClearLosToEntity, {own, ped, 17}))) continue;
    foe.fights = g.Call(kIsPedInCombat, {ped, 0});
    if (foe.to_goal > kAround && !foe.fights) continue;
    const uint32_t feels = g.Call(kRelationshipBetweenPeds, {ped, you});
    if (feels != kDislikes && feels != kHates && !(foe.fights && feels == kNeutral)) continue;
    if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {ped, 0}); in && (Flies(g, in) || AsFloat(g.Call(kGetEntitySpeed, {in})) > (After(player, ped) ? 1.5f : 8.0f))) continue;
    foes.push_back(foe);
  }
  return foes;
}

// Before a place with several guards the first to arrive wait for the others, out of sight and earshot.
bool Gathers(const Mission& m, uint32_t player, Assault& a, uint32_t now) {
  constexpr float kNear = 95.0f, kFar = 190.0f;
  constexpr uint32_t kLongest = 70000;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const float away = Distance2D(g.Coords(bot.ped), a.goal);
  if (away < kNear || away > kFar) return false;
  if (a.waits_since && now - a.waits_since > kLongest) return false;
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (in && !InOwnCar(g, player)) return false;
  const uint32_t you = PedOf(g, 0);
  if (you && !g.Dead(you) && Distance2D(g.Coords(you), a.goal) < 60.0f && g.Call(kIsPedShooting, {you})) return false;  // it has begun
  bool others = false;
  for (uint32_t p = 1; p <= g_match.bots.size() && !others; p++) {
    const uint32_t mate = g_match.bots[p - 1].ped;
    if (p == player || !mate || g.Dead(mate) || g_match.bots[p - 1].lifeless || g_match.side[p] != g_match.side[player]) continue;
    if (Vec theirs; ComesFor(m, p, theirs) && Distance2D(theirs, a.goal) > 250.0f) continue;  // they have something else to do
    const float left = Distance2D(g.Coords(mate), a.goal);
    others = left > kFar + 40.0f && left < 6000.0f;
  }
  if (!others || FoesAt(m, player, a.goal).size() < 4) return false;
  if (!a.waits_since) {
    a.waits_since = std::max(now, 1u);
    REXLOG_INFO("[online] {} waits for the others, {:.0f} m before a guarded place", bot.name, away);
  }
  if (in) return Halt(g, bot, now), true;
  if (bot.doing != Doing::kStopping) g.Call(kClearPedTasks, {bot.ped}), g.Call(kTaskStandStill, {bot.ped, kNone}), bot.doing = Doing::kStopping, bot.tasked_at = now;
  return true;
}

}  // namespace

// Whom the crew has once had with them, and still has to bring, does not run off from the shooting around them.
void KeepTogether(const Mission& m, uint32_t now) {
  constexpr uint32_t kIsPedFleeing = 0x82D0D8D0, kPeople = 60;
  constexpr uint32_t kLikes = 2;
  static std::array<uint32_t, kPeople> came{}, called_at{};
  const Game& g = m.g;
  for (uint32_t i = 0; i < kPeople; i++) {
    const uint32_t ped = m.Thing(m.Get(13923 + i));
    if (!ped || g.Dead(ped)) { came[i] = 0; continue; }
    for (uint32_t p = 0; p <= g_match.bots.size() && came[i] != ped; p++)
      if (Leads(m, p, i)) came[i] = ped;
    // After a scene it is somebody new who stands there for them: a friend is one all the same.
    if (!WantedAlive(m, i) || !g.Call(kIsPedFleeing, {ped}) || g.Call(kGetVehiclePedIsIn, {ped, 0}) || g.Call(kRelationshipBetweenPeds, {ped, PedOf(g, 0)}) > (came[i] == ped ? kNeutral : kLikes)) continue;
    g.Call(kClearPedTasks, {ped});
    g.Call(kSetPedFleeAttributes, {ped, 0, 0});
    g.Call(kSetBlockingOfNonTemporaryEvents, {ped, 1});
    if (now - called_at[i] > 10000) REXLOG_INFO("[online] person {} runs from the shooting at {:.0f} {:.0f} and is called back", i, g.Coords(ped).x, g.Coords(ped).y);
    called_at[i] = std::max(now, 1u);
  }
}

// A player looks who stands behind the one he shoots at; the crew and the guards do not. Whom the crew has to bring
// alive takes a good third of what hits them, as the cars do, no shot is deadly by itself, and none of the crew's harms them.
void LastsUnderFire(const Mission& m, uint32_t now) {
  constexpr uint32_t kDamagedByEntity = 0x82C9AB38, kClearLastDamage = 0x82C9BC40, kPeople = 60;
  struct Person {
    uint32_t ped = 0, told = 0;
    int health = 0;
  };
  static std::array<Person, kPeople> all{};
  static uint32_t looked_at = 0;
  const Game& g = m.g;
  if (now - looked_at > 500) {
    looked_at = now;
    for (uint32_t i = 0; i < kPeople; i++) {
      const uint32_t ped = WantedAlive(m, i) ? m.Thing(m.Get(13923 + i)) : 0;
      Person& a = all[i];
      if (ped && a.ped == ped) continue;
      a = {};
      if (!ped || g.Dead(ped) || g.Call(kRelationshipBetweenPeds, {ped, PedOf(g, 0)}) > kNeutral) continue;
      a = {ped, 0, int(g.Call(kGetEntityHealth, {ped}))};
      g.Call(kSetPedSuffersCriticalHits, {ped, 0});
    }
  }
  for (uint32_t i = 0; i < kPeople; i++) {
    Person& a = all[i];
    const uint32_t ped = a.ped;
    if (!ped) continue;
    if (!g.Exists(ped) || g.Dead(ped)) {
      if (Testing()) REXLOG_INFO("[online] person {}, who had to live, is dead or gone, had {}", i, a.health);
      a = {};
      continue;
    }
    int health = int(g.Call(kGetEntityHealth, {ped}));
    if (health < a.health && health > 0) {
      uint32_t by = 0;
      for (uint32_t p = 1; p <= g_match.bots.size() && !by; p++)
        if (const Bot& bot = g_match.bots[p - 1]; bot.ped && g.Call(kDamagedByEntity, {ped, bot.ped, 1})) by = p;
      const int was = health;
      health = by ? a.health : std::max(health, a.health - std::max(1, (a.health - health) * 2 / 5));
      g.Call(kSetEntityHealth, {ped, uint32_t(health)});
      g.Call(kClearLastDamage, {ped});
      if (Testing() && now - a.told > 500) {
        a.told = now;
        REXLOG_INFO("[online] person {} is hit, {} to {}, by {}: {} left", i, a.health, was, by ? g_match.bots[by - 1].name : "others", health);
      }
    }
    a.health = health;
  }
}

// The board at the end names for everybody how many of the game's own people they have killed. The consoles of the
// others would count that themselves.
// And where a rule asks for so many of them, the script counts what a player has done: whoever else of those it wants
// is dead belongs to that as well.
void CountGuards(const Mission& m, uint32_t now) {
  constexpr uint32_t kGetPedSourceOfDeath = 0x82D0DAC8, kPeopleKilled = 67, kTeamScore = 11957, kRuleScore = 11962, kPointsEach = 1628, kPointsWanted = 1646;
  const Game& g = m.g;
  const Lists& people = kLists[size_t(Class::kPerson)];
  for (int t = 0; t < 4; t++)
    if (const uint32_t rule = t < m.Teams() ? m.Rule(t) : kNone; g_tallies[size_t(t)].rule != rule) g_tallies[size_t(t)] = {rule};
  for (uint32_t i = 0; i < std::min(60u, m.Get(people.count)); i++) {
    const uint32_t ped = m.Thing(m.Get(people.net + i));
    uint32_t& living = g_living[i];
    if (!ped || living != ped) {
      living = ped && !g.Dead(ped) ? ped : 0, g_wanted_by[i] = 0;
      continue;
    }
    if (!g.Dead(ped)) {
      g_wanted_by[i] = 0;
      for (int t = 0; t < m.Teams(); t++)
        if (m.Rule(t) < Mission::kRules && m.Get(people.rule + 5 * i + uint32_t(t)) == m.Rule(t) && m.Get(people.kind + 5 * i + uint32_t(t)) == kDestroy) g_wanted_by[i] |= 1u << t;
      continue;
    }
    living = 0;
    for (size_t t = 0; t < g_tallies.size(); t++) g_tallies[t].dead += g_wanted_by[i] >> t & 1;
    const uint32_t by = g.Call(kGetPedSourceOfDeath, {ped});
    for (uint32_t p = 1; by && p <= g_match.bots.size(); p++) {
      Bot& bot = g_match.bots[p - 1];
      if (by != bot.ped && by != bot.vehicle) continue;
      bot.kills++, m.Add(p, kPeopleKilled, 1);
      REXLOG_INFO("[online] {} has killed person {}, their {}.", bot.name, i, bot.kills);
      break;
    }
  }
  for (int t = 0; t < m.Teams(); t++) {
    Tally& tally = g_tallies[size_t(t)];
    if (tally.rule >= Mission::kRules || !tally.dead || !g.Global(m.TeamAt(t) + kPointsWanted + tally.rule)) continue;
    const uint32_t has = m.Get(kRuleScore + uint32_t(t)), owed = tally.dead * Mission::Points(g.Global(m.TeamAt(t) + kPointsEach + tally.rule));
    if (has >= owed) tally.short_since = 0;
    else if (!tally.short_since) tally.short_since = std::max(now, 1u);
    else if (now - tally.short_since > 2500) {  // the word of the player's own may still be on its way
      REXLOG_INFO("[online] team {} has taken out {} of those it is after, {} of {} points were counted", t, tally.dead, has, owed);
      m.Set(kRuleScore + uint32_t(t), owed), m.Set(kTeamScore + uint32_t(t), m.Get(kTeamScore + uint32_t(t)) + owed - has);
      tally.short_since = 0;
    }
  }
}

// In some jobs the guards belong to a group that has nothing against anybody, and only their orders make them shoot. The
// game's own fighting passes over such people, and bullets go through them: whoever fights with the crew is an enemy.
void MakeFoes(const Mission& m) {
  const Game& g = m.g;
  const Lists& people = kLists[size_t(Class::kPerson)];
  for (uint32_t i = 0; i < std::min(60u, m.Get(people.count)); i++) {
    const uint32_t ped = m.Thing(m.Get(people.net + i));
    if (!ped || g.Dead(ped) || !g.Call(kIsPedInCombat, {ped, 0})) continue;
    for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
      const uint32_t whom = PedOf(g, p);
      if (!whom || !g.Exists(whom) || !g.Call(kIsPedInCombat, {ped, whom})) continue;
      if (const uint32_t feels = g.Call(kRelationshipBetweenPeds, {ped, PedOf(g, 0)}); feels == kNeutral && !WantedAlive(m, i) && !g_match.bots.empty()) Provoke(g, g_match.bots[p ? p - 1 : 0], ped);
      break;
    }
  }
}

// A long way from the player the bullets of two of the game's people mostly go through each other. Whoever stands in
// plain sight of a guard for some seconds and has not hurt them by then is given what a fair shot would have done.
void HitsFromAfar(const Game& g, uint32_t player, const Foe& foe, uint32_t now, bool hurries = false) {
  constexpr uint32_t kApplyDamageToPed = 0x82D0DFC8, kWound = 45;
  constexpr float kFar = 90.0f;
  const uint32_t kPatience = hurries ? 2000 : 6000, kBetween = hurries ? 800 : 1800;
  const float kReach = hurries ? 45.0f : 32.0f;
  struct Aim {
    uint32_t ped = 0, since = 0, seen = 0, hit_at = 0;
    int health = 0;
    bool said = false;
  };
  static std::array<Aim, kMaxPlayers> s_aims{};
  Aim& aim = s_aims[player];
  const Bot& bot = g_match.bots[player - 1];
  if (foe.to_bot > kReach || bot.doing != Doing::kFighting || Distance(g.Coords(foe.ped), g_match.viewer) < kFar) return;
  const int health = int(g.Call(kGetEntityHealth, {foe.ped})) + int(g.Call(kGetPedArmour, {foe.ped}));
  if (aim.ped != foe.ped || now - aim.seen > 5000) aim = {foe.ped, now, now, 0, health};
  aim.seen = now;
  if (health < aim.health) aim.since = now;  // their own bullets do it
  aim.health = health;
  if (now - aim.since < kPatience || now - aim.hit_at < kBetween) return;
  if (!aim.said) REXLOG_INFO("[online] {} HELPED from afar: {:.0f} m from a guard and nothing hits, the wounds are made", bot.name, foe.to_bot);
  g.Call(kApplyDamageToPed, {foe.ped, kWound, 1});
  aim.said = true, aim.hit_at = now;
  aim.health = std::max(0, health - int(kWound));
}

// ---- the alarm -----------------------------------------------------------------------------------

// "Without alerting them": the job marks everybody who has noticed the crew, and calls the alarm off once all of those are
// down. So nobody stands by, or drives on, while one of them lives.
struct Pursuit {
  uint32_t ped = 0, asked_at = 0, unseen_since = 0, began = 0, stands_since = 0;
  float gap = 0;  // the nearest they have come to him, and when
  uint32_t nearer_at = 0;
};
std::array<Pursuit, kMaxPlayers> g_witnesses;

bool Minds(const Mission& m, int team, uint32_t i) {
  constexpr uint32_t kPeople = 1592429 + 34757 + 1, kEach = 268, kBits = 179, kUntilRule = 186;
  const Game& g = m.g;
  const uint32_t file = kPeople + kEach * i, bits = g.Global(file + kBits), rule = m.Rule(team);
  const int32_t of = int32_t(g.Global(file + kUntilRule + uint32_t(team)));
  if (of < 0 || (bits >> 29 & 1) || !(g.Global(file + kBits + 1) >> 9 & 1)) return false;
  const bool from = bits >> (5 + 2 * team) & 1, until = bits >> (4 + 2 * team) & 1;
  return from ? int32_t(rule) >= of : until ? int32_t(rule) <= of : int32_t(rule) == of;
}

bool HasNoticed(const Mission& m, int team, uint32_t i) {
  constexpr uint32_t kMarked = 10204 + 1916, kInAWord = 31;
  return (m.Get(kMarked + i / kInAWord) >> (i % kInAWord) & 1) && Minds(m, team, i);
}

bool AlarmRuns(const Mission& m, int team) {
  constexpr uint32_t kTimer = 10204 + 2186;
  return !m.TeamDone(team) && m.Get(kTimer + 2 * uint32_t(team) + 1);
}

bool AfterWitness(uint32_t player) { return g_witnesses[player].ped != 0; }

bool StopsAlarm(const Mission& m, uint32_t player, uint32_t now) {
  constexpr float kInReach = 110.0f, kWalks = 320.0f;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Pursuit& hunt = g_witnesses[player];
  const int team = g_match.side[player];
  const auto over = [&] {
    if (hunt.ped) bot.prey = 0, bot.doing = Doing::kNothing, Storm(g, bot, 0);
    hunt = {};
    return false;
  };
  if (!AlarmRuns(m, team) || AtWork(player)) return over();
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (in && Flies(g, in)) return over();
  // The driver drives on, and the others shoot out of the windows: that is quick, and all of them stay together. On foot
  // only from where the car had to be, or when it has stood for long.
  const bool rolls = in && AsFloat(g.Call(kGetEntitySpeed, {in})) > 2.5f;
  if (in && AtTheControls(g, bot, in)) {
    bool drives = rolls || OnErrand(player);
    for (uint32_t p = 0; p <= g_match.bots.size() && !drives; p++)
      if (const uint32_t ped = PedOf(g, p); p != player && ped && !g.Dead(ped) && g.Call(kIsPedInVehicle, {ped, in, 0})) drives = true;
    if (drives) return hunt = {}, false;
  }
  const Vec here = g.Coords(bot.ped);
  const Lists& people = kLists[size_t(Class::kPerson)];
  uint32_t best = 0, which = 0;
  float least = kWalks;
  for (uint32_t i = 0; i < std::min(60u, m.Get(people.count)); i++) {
    if (!HasNoticed(m, team, i)) continue;
    const uint32_t ped = m.Thing(m.Get(people.net + i));
    if (!ped || g.Dead(ped)) continue;
    float away = Distance(g.Coords(ped), here);
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)  // one each, as long as there are enough of them
      if (p != player && g_witnesses[p].ped == ped && Distance(g.Coords(g_match.bots[p - 1].ped), g.Coords(ped)) < away) away += 45.0f;
    if (ped == hunt.ped) away -= now - hunt.began < 9000 ? 80.0f : 15.0f;  // not to and fro between two
    if (away < least) least = away, best = ped, which = i;
  }
  if (!best) return over();
  if (hunt.ped != best) {
    const Vec there = g.Coords(best);
    REXLOG_INFO("[online] {} goes after person {}, who has noticed them, {:.0f} m away at {:.0f} {:.0f} {:.0f}{}", bot.name, which, Distance(there, here), there.x, there.y, there.z, in ? ", from the car" : "");
    hunt = {best, 0, 0, now, hunt.stands_since}, bot.prey = 0, bot.doing = Doing::kNothing;
  }
  Provoke(g, bot, best);
  const Foe foe{best, 0, Distance(g.Coords(best), here)};
  const bool sees = foe.to_bot < kInReach && g.Call(kHasEntityClearLosToEntity, {bot.ped, best, 17});
  if (sees) hunt.unseen_since = 0;
  else if (!hunt.unseen_since) hunt.unseen_since = std::max(now, 1u);
  if (in) {
    if (rolls || !hunt.stands_since) hunt.stands_since = std::max(now, 1u);
    if (!AtTheControls(g, bot, in)) {
      const int driver = PlayerBehind(g, g.Call(kGetPedInVehicleSeat, {in, kNone}));
      const bool on_the_way = driver > 0 ? OnErrand(uint32_t(driver)) : driver == 0;
      if (rolls || !hunt.unseen_since || now - hunt.unseen_since < 1500 || now - hunt.stands_since < (on_the_way ? 9000u : 1500u)) return GunnerAct(m, player, in, now);
    }
    if (!hunt.asked_at || now - hunt.asked_at > 4000) {
      g.Call(kTaskLeaveVehicle, {bot.ped, in, 256});
      hunt.asked_at = std::max(now, 1u), bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
    return true;
  }
  if (sees) HitsFromAfar(g, player, foe, now, true);
  // He runs as fast as they do, and nobody would ever get him: after some steps he turns round on them.
  static uint32_t s_turned = 0, s_turned_at = 0;
  if (!hunt.nearer_at || foe.to_bot < hunt.gap - 4.0f) hunt.gap = foe.to_bot, hunt.nearer_at = std::max(now, 1u);
  if (foe.to_bot > 25.0f && now - hunt.nearer_at > 6000 && AsFloat(g.Call(kGetEntitySpeed, {best})) > 2.0f && !g.Call(kGetVehiclePedIsIn, {best, 0}) && (s_turned != best || now - s_turned_at > 12000)) {
    constexpr uint32_t kFightsArmedPeople = 5, kFleesAlways = 17, kFightsAlways = 46;
    s_turned = best, s_turned_at = now;
    g.Call(kClearPedTasks, {best});
    g.Call(kSetPedFleeAttributes, {best, 0, 0});
    g.Call(kSetPedCombatAttributes, {best, kFleesAlways, 0});
    g.Call(kSetPedCombatAttributes, {best, kFightsArmedPeople, 1});
    g.Call(kSetPedCombatAttributes, {best, kFightsAlways, 1});
    g.Call(kTaskCombatPed, {best, bot.ped, 0, 16});
    REXLOG_INFO("[online] person {} runs no farther and turns on {}, {:.0f} m", which, bot.name, foe.to_bot);
  }
  if (!bot.storm_until || int32_t(bot.storm_until - now) < 3000) bot.storm_until ? void(bot.storm_until = now + 12000) : Storm(g, bot, now + 12000);
  Chase(g, player, best, now);
  return true;
}

bool OneStepsOnto(const Mission& m, uint32_t player, const Thing& t) {
  return OnErrand(player) && t.what == Class::kPlace && t.kind == kGet && !AllOfThem(m, g_match.side[player], t) && !m.g.Call(kGetVehiclePedIsIn, {g_match.bots[player - 1].ped, 0});
}

// True while they wait for each other or fight; everything else they are after waits as long.
bool SeesToGuards(const Mission& m, uint32_t player, uint32_t now) {
  constexpr uint32_t kNoneFalls = 45000, kLongest = 240000, kGoesOn = 40000;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Assault& a = g_assaults[player];
  if (bot.storm_until && int32_t(now - bot.storm_until) > 0) Storm(g, bot, 0), a.stormed_at = now;
  if (AtWork(player)) return false;
  Vec goal;
  if (!ComesFor(m, player, goal)) {
    if (a.on) bot.doing = Doing::kNothing;
    a = {};
    return false;
  }
  if (Distance2D(goal, a.goal) > 40.0f) a = {}, a.goal = goal;
  if (a.goes_on_until && int32_t(a.goes_on_until - now) > 0) return false;
  // A few steps from a place that only wants one of them there: onto it, whoever shoots, before they turn to the guards.
  // Nor is a lock they have before them left for later: it takes one shot.
  if (const Thing& t = g_errands[player].thing; OneStepsOnto(m, player, t) || (OnErrand(player) && t.what == Class::kObject && t.kind == kWork)) {
    const Vec at = g.Coords(bot.ped);
    if (t.what == Class::kObject ? LockInSight(m, player, t.which) : Distance2D(at, t.at) < 14.0f && std::fabs(at.z - t.at.z) < 3.0f) {
      if (!a.steps_at || now - a.steps_at > 40000) a.steps_at = std::max(now, 1u);
      if (now - a.steps_at < 12000) return false;
    }
  }
  if (!FightNear(player, now)) {
    if (a.on) {
      a.on = false, a.off_at = std::max(now, 1u), bot.doing = Doing::kNothing;
      REXLOG_INFO("[online] {} has seen to the guards, {} s", bot.name, (now - a.since) / 1000);
    }
    return Gathers(m, player, a, now);
  }
  const Vec here = g.Coords(bot.ped);
  const float away = Distance2D(here, goal);
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (in && !InOwnCar(g, player)) return false;
  if (!a.on && away > 160.0f) return false;  // still on the way
  const std::vector<Foe> foes = FoesAt(m, player, goal);
  if (foes.empty()) {
    if (a.on) {
      a.on = false, a.off_at = std::max(now, 1u), bot.doing = Doing::kNothing;
      REXLOG_INFO("[online] {} has seen to the guards, {} s", bot.name, (now - a.since) / 1000);
    }
    return false;
  }
  if (in) {  // out of the car, not right between them
    const bool close = away < 105.0f || std::any_of(foes.begin(), foes.end(), [](const Foe& f) { return f.fights && f.to_bot < 60.0f; });
    if (!close) return a.on = false;
  }
  if (!a.on && a.off_at && now - a.off_at < 15000 && a.kills == bot.kills) {
    a.on = true, a.saw_at = a.stormed_at = now;  // one who walks in and out of reach: still the same fight, their patience goes on
  } else if (!a.on) {
    a.on = true, a.since = a.fewest_at = a.saw_at = a.stormed_at = now, a.fewest = foes.size(), a.kills = bot.kills;
    REXLOG_INFO("[online] {} sees to {} guards first, {:.0f} m from what they came for", bot.name, foes.size(), away);
  }
  if (in) return Reach(m, player, here, 9.0f, now), true;
  if (foes.size() < a.fewest || a.kills != bot.kills) a.fewest = std::min(a.fewest, foes.size()), a.fewest_at = now, a.kills = bot.kills;
  // One upstairs whom nobody gets at is no reason to let the clock of the job run out.
  // Nor are those who only come running along the road, more and more of them, while nobody guards the place itself.
  constexpr float kGuards = 35.0f;
  const bool in_the_way = JobIsTimed(m) && std::none_of(foes.begin(), foes.end(), [&](const Foe& f) { return Distance(g.Coords(f.ped), goal) < kGuards; });
  const bool presses = TimePresses(m, now);
  const uint32_t patience = presses ? kNoneFalls / 3 : in_the_way ? kNoneFalls / 2 : kNoneFalls, longest = in_the_way ? (presses ? kLongest / 6 : kLongest / 3) : kLongest;
  if (now - a.fewest_at > (foes.size() > 2 ? 2 * patience : patience) || now - a.since > longest) {
    REXLOG_INFO("[online] {} goes on after {} s, {} guards are left", bot.name, (now - a.since) / 1000, foes.size());
    // Every time they come away from it with nothing done they let themselves be kept less: it can be a long way past them.
    a.on = false, a.goes_on_until = std::max(now + kGoesOn * std::min(++a.rounds * 2 - 1, 7u), 1u), bot.doing = Doing::kNothing;
    bot.detour = 0, bot.nearer_at = 0;  // what kept them was the fight
    return false;
  }
  bot.boarding_at = 0;
  const Foe *seen = nullptr, *nearest = nullptr;
  std::vector<const Foe*> all;
  for (const Foe& f : foes) all.push_back(&f);
  std::sort(all.begin(), all.end(), [](const Foe* x, const Foe* y) { return x->to_bot < y->to_bot; });
  nearest = all.front();
  for (size_t i = 0; i < std::min<size_t>(all.size(), 6) && !seen; i++)
    if (all[i]->to_bot < 120.0f && g.Call(kHasEntityClearLosToEntity, {bot.ped, all[i]->ped, 17})) seen = all[i];
  if (seen) a.saw_at = now;
  if (seen) HitsFromAfar(g, player, *seen, now);
  // From so far off nobody hits much: when nobody falls they run on to where it is worth it.
  constexpr float kTooFar = 72.0f, kNearEnough = 48.0f;
  const Foe& next = seen ? *seen : *nearest;
  if (a.closes_since ? next.to_bot > kNearEnough && now - a.closes_since < 25000 : next.to_bot > kTooFar && now - std::max({a.fewest_at, a.closed_at, a.since}) > 6000) {
    if (!a.closes_since) {
      a.closes_since = std::max(now, 1u), a.closes_to = g.Coords(next.ped), bot.doing = Doing::kNothing;
      Storm(g, bot, 0);
      bot.prey = 0, bot.detour = 0, bot.nearer_at = 0;
      REXLOG_INFO("[online] {} moves up, the nearest guard is {:.0f} m away", bot.name, next.to_bot);
    }
    if (Distance2D(here, a.closes_to) < 12.0f) a.closes_to = g.Coords(next.ped);  // one goal for the whole way: a new one is a new search
    GoTo(m, player, a.closes_to, now);
    return true;
  }
  if (a.closes_since) a.closes_since = 0, a.closed_at = a.stormed_at = now, EndRun(g, bot), bot.doing = Doing::kNothing;
  // Nobody falls: out of their cover and up to the nearest one, the sooner the fewer are left.
  // Not when they are badly hurt themselves and there are several.
  const int strength = int(g.Call(kGetEntityHealth, {bot.ped})) - 100 + int(g.Call(kGetPedArmour, {bot.ped}));
  if (seen && !bot.storm_until && (foes.size() < 2 || strength > 110) && now - std::max(a.fewest_at, a.stormed_at) > (foes.size() < 5 ? 8000 : 16000)) Storm(g, bot, std::max(now + 18000, 1u));
  if (seen && bot.storm_until) {
    // The same one as before, and when bullets do nothing, right up to them round their cover.
    uint32_t whom = seen->ped;
    for (const Foe* f : all)
      if (f->ped == bot.prey && f->to_bot < seen->to_bot + 12.0f) whom = f->ped;
    Chase(g, player, whom, now);
    return true;
  }
  if (seen || (now - a.saw_at < 5000 && nearest->to_bot < 90.0f)) {
    if (bot.prey) bot.prey = 0, bot.push_until = now, bot.doing = Doing::kNothing;
    return FightWithThem(g, bot, now, 110.0f), true;
  }
  Chase(g, player, nearest->ped, now);  // to where they see one again
  return true;
}

// The player has both hands on a panel, a drill or a lock and cannot shoot: whoever is free comes to them, takes on those
// who shoot at them, and otherwise stands beside them.
bool ShieldsPlayer(const Mission& m, uint32_t player, uint32_t now) {
  constexpr uint32_t kAtObject = 24;  // the object the player has their hands on
  constexpr float kNear = 32.0f, kComes = 70.0f, kBeside = 6.0f;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  static std::array<uint32_t, kMaxPlayers> s_since{};
  const uint32_t you = PedOf(g, 0), object = m.Slot(0, kAtObject);
  const bool busy = you && !g.Dead(you) && object < 60 && !g.Call(kGetVehiclePedIsIn, {you, 0});
  if (!busy || AtWork(player) || (OnErrand(player) && FightNear(player, now)) || g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return s_since[player] = 0, false;
  const Vec at = g.Coords(you), here = g.Coords(bot.ped);
  if (Distance(at, here) > kComes) return s_since[player] = 0, false;
  uint32_t worst = 0;
  float least = kNear;
  for (const Foe& f : FoesAt(m, player, at)) {
    if (f.to_goal > kNear || !f.fights) continue;
    const bool sees = g.Call(kHasEntityClearLosToEntity, {f.ped, you, 17});
    const float weight = f.to_goal + (sees ? 0.0f : 15.0f);
    if (weight < least) least = weight, worst = f.ped;
  }
  if (!s_since[player]) {
    s_since[player] = std::max(now, 1u);
    REXLOG_INFO("[online] {} covers the player, who has their hands full, {:.0f} m away", bot.name, Distance(at, here));
  }
  if (worst) return Chase(g, player, worst, now), true;
  if (OnErrand(player) || Distance(at, here) < kBeside + 2.0f) return false;
  Reach(m, player, at, kBeside, now);
  return true;
}

bool AtGuards(uint32_t player) { return g_assaults[player].on || g_along[player].mate; }

// Who has nothing to do goes along with a mate who has: nobody takes on a guarded place alone. From the player's side only
// when the player stays where they are, far from it.
bool GoesAlong(const Mission& m, uint32_t player, uint32_t now) {
  constexpr uint32_t kStays = 15000;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Along& a = g_along[player];
  const uint32_t sits = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const uint32_t before = now - a.at < 90000 ? a.whom : 0;
  a.mate = a.whom = 0;
  if (OnErrand(player)) return false;
  const bool helm = sits && AtTheControls(g, bot, sits) && g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {sits})});
  if (sits && !InOwnCar(g, player) && !helm) {
    // Beside the mate they go along with, in that one's car: they stay in it until it is there.
    const uint32_t driver = g.Call(kGetPedInVehicleSeat, {sits, kNone, 0});
    const int who = driver && !g.Dead(driver) ? PlayerBehind(g, driver) : -1;
    if (!before || who <= 0 || who == int(player) || g_match.side[size_t(who)] != g_match.side[player] || !InOwnCar(g, uint32_t(who))) return false;
    a.at = now, a.whom = before;
    if (FightNear(player, now)) GunnerAct(m, player, sits, now);
    return true;
  }
  const Vec here = g.Coords(bot.ped);
  uint32_t mate = 0;
  Vec to;
  float least = 1e9f;
  bool brings = false;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const uint32_t ped = g_match.bots[p - 1].ped;
    if (p == player || !ped || g.Dead(ped) || g_match.side[p] != g_match.side[player]) continue;
    Vec at;
    const bool after = IsAfter(m, p, at);
    if (!after && !Brings(m, p, at)) continue;
    const float away = Distance2D(at, here) - (p == before ? 200.0f : 0.0f);
    if (away < least) least = away, mate = p, to = at, brings = !after;
  }
  if (!mate) return false;
  if (g_match.side[player] == g_match.side[0]) {
    const uint32_t you = PedOf(g, 0);
    const float left = you ? Distance2D(g.Coords(you), to) : 1e9f;
    const bool stays = left > 250.0f && PlayerIdles(now, kStays), behind = left < 150.0f && !brings && Distance2D(here, to) > 170.0f;
    if (left < 150.0f && brings) return false;
    // A mate not far off fights for something alone: with them, rather than behind the next wall.
    const bool helps = left < 150.0f && !brings && g_assaults[mate].on && now - g_assaults[mate].since > 8000;
    if (!before && !stays && !behind && !helps) return false;
  }
  if (!before) REXLOG_INFO("[online] {} goes along with {}, {:.0f} m", bot.name, g_match.bots[mate - 1].name, Distance2D(here, to));
  a.at = now, a.whom = mate;
  if (!brings) a.mate = mate, a.to = to;
  if (g.Call(kIsPedGroupMember, {bot.ped, g.Call(kGetPlayerGroup, {0})})) g.Call(kRemovePedFromGroup, {bot.ped});
  if (Distance2D(here, to) < (brings ? 45.0f : 25.0f)) return FightWithThem(g, bot, now, 70), true;
  // To beside it: where it stands itself nobody can walk.
  const float left = Distance2D(here, to);
  GoTo(m, player, left < 160.0f ? to + (here - to) * (20.0f / left) : to, now);
  return true;
}

void ForgetAssaults(uint32_t player) { g_witnesses[player] = {}, g_assaults[player] = {}, g_along[player] = {}; }
void ForgetAssaults() { g_witnesses = {}, g_assaults = {}, g_along = {}, g_living = {}, g_wanted_by = {}, g_tallies = {}; }

}  // namespace gtav::online::bots
