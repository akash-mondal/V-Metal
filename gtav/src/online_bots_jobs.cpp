// gtav - what the contact missions and the other jobs for one side ask of team mates beyond the heists: a container
// under the hook, targets all over the town, somebody who runs away, a trailer nobody can sit in, places without a
// mark, another team's last rule that yours waits for; see online_bots_errands.cpp for the rest.

#include "online_bots_errands.h"

namespace gtav::online::bots {
namespace {

enum : uint32_t {
  kIsEntityAttached = 0x82C9B688,  // to anything
  kGetParachuteState = 0x82D0CD48,
  kRelationshipBetweenPeds = 0x82D0DCB0,
  // The helicopter with the hook.
  kDetachFromCargobob = 0x82D52F10,
  kAttachEntityToCargobob = 0x82D52FC8,
  kKeepAttached = 0x82D52FE8,
  kHookAt = 0x82D53008,
  kHasRope = 0x82D53060,
  kMakeRope = 0x82D530A0,
  kRopeLength = 0x82D530C0,
};

bool FightIsOn(uint32_t now) { return g_match.fight_until && int32_t(g_match.fight_until - now) > 0; }

struct Lift {
  uint32_t vehicle = 0, near_since = 0, asked_at = 0, told_at = 0, said_at = 0;
  bool looked = false, roof = false;  // what it stands under
  Vec over;                           // then: where the sky is open beside it, at the height to hover at
  float rope = 0;
  uint32_t drags_since = 0;           // out from under it, with the load on the hook
  bool brought = false;               // out from under it, by those on the ground
};
std::array<Lift, kMaxPlayers> g_lifts;

constexpr float kContainerHigh = 2.9f, kRope = 6.0f;

// A road on pillars or a roof over the load: the hook comes down beside it, on a longer rope, where the open sky is
// nearest, and the helicopter stays over the edge.
void LooksAbove(const Game& g, Lift& l, const Vec& load) {
  const auto ground = [&](float x, float y) {
    const uint32_t z = g.Scratch();
    return g.Call(kGetGroundZ, {F(x), F(y), F(load.z + 60.0f), z}) ? AsFloat(rd(g.base, z)) : load.z + 99.0f;
  };
  l.looked = true, l.roof = false;
  if (ground(load.x, load.y) < load.z + kContainerHigh + 3.0f) return;
  for (float r = 4.0f; r <= 24.0f && !l.roof; r += 1.5f)
    for (int i = 0; i < 24 && !l.roof; i++) {
      const Vec at = load + Vec{r * std::cos(i * 0.2618f), r * std::sin(i * 0.2618f), 0};
      if (ground(at.x, at.y) > load.z + kContainerHigh || ground(at.x + 1.0f, at.y) > load.z + 6.0f || ground(at.x - 1.0f, at.y) > load.z + 6.0f || ground(at.x, at.y + 1.0f) > load.z + 6.0f ||
          ground(at.x, at.y - 1.0f) > load.z + 6.0f)
        continue;
      l.over = at, l.roof = true;
    }
  if (!l.roof) return;
  float top = load.z;  // of all the rotors could strike
  for (int i = 0; i < 24; i++)
    for (const float r : {4.0f, 8.0f, 12.0f}) {
      const float z = ground(l.over.x + r * std::cos(i * 0.2618f), l.over.y + r * std::sin(i * 0.2618f));
      if (z < load.z + 60.0f) top = std::max(top, z);
    }
  l.over.z = top + 6.5f;
  l.rope = std::clamp(l.over.z - load.z - kContainerHigh, kRope, 40.0f);
}

// Slowly to a point close over the ground, lower than a flight ever goes, so that the hook comes to it.
void Hover(const Game& g, const Bot& bot, Lift& l, const Vec& under, uint32_t now) {
  if (now - l.asked_at < 2500) return;
  l.asked_at = now;
  const float way = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})) / 57.29578f;
  const Vec to = under + Vec{std::sin(way) * 1.8f, -std::cos(way) * 1.8f, kRope};  // the hook hangs a little before the middle
  g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), 4, F(6.0f), F(1.0f), F(-1.0f), uint32_t(std::max(4, int(to.z))), 4, F(-1.0f), 0});
}

}  // namespace

bool HasHook(uint32_t model) { return model == Joaat("cargobob") || model == Joaat("cargobob2") || model == Joaat("cargobob3"); }

// Nobody gets out of the army's shut base on wheels or on foot: they take one of the job's helicopters nobody flies,
// and without one they stay and keep their heads down.
bool LeavesBase(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  if (!InBase(at) || InBase(to)) return false;
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (in && Flies(g, in)) return false;
  uint32_t best = 0;
  float away = 600.0f;
  for (uint32_t v = 0; v < 30; v++) {
    const uint32_t entity = m.Vehicle(v);
    if (!entity || !g.Exists(entity) || g.Dead(entity) || !Flies(g, entity) || g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {entity})})) continue;
    if (!g.Call(kIsVehicleSeatFree, {entity, kNone}) || AsFloat(g.Call(kGetHeightAboveGround, {entity})) > 6.0f) continue;
    if (const float d = Distance2D(at, g.Coords(entity)); d < away) best = entity, away = d;
  }
  if (best) return Board(m, player, best, kNone, now), true;
  if (FightNear(player, now)) return FightWithThem(g, bot, now, 60), true;
  if (bot.doing != Doing::kStopping || now - bot.tasked_at > 8000) {
    if (in) g.Call(kTaskLeaveVehicle, {bot.ped, in, 0});
    else g.Call(kTaskStandStill, {bot.ped, kNone});
    if (bot.doing != Doing::kStopping) REXLOG_INFO("[online] {} stays in the base: nothing left to fly out with", bot.name);
    bot.doing = Doing::kStopping, bot.tasked_at = now;
  }
  return true;
}

// A yard with one way out, on which no road is drawn: the game's drivers make straight for the street behind its walls. A
// truck with a trailer swings wide into the lane.
bool OutOfYard(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  constexpr Vec kBend{867.0f, -921.0f, 25.0f}, kLane{847.0f, -917.0f, 25.0f}, kStreet{797.0f, -917.0f, 25.0f};
  constexpr uint32_t kStraight = 1u << 24 | 4 | 16 | 32, kBack = 28;
  struct Stuck {
    Vec was;
    uint32_t since = 0, times = 0;
  };
  static std::array<Stuck, kMaxPlayers> s_stuck;
  const auto inside = [](const Vec& p) { return p.z > 20 && p.z < 34 && ((p.x > 845 && p.x < 884 && p.y > -978 && p.y < -893) || (p.x > 801 && p.x <= 845 && p.y > -925 && p.y < -909)); };
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  Stuck& s = s_stuck[player];
  if (!inside(at) || inside(to)) return s = {}, false;
  if (!bot.vehicle || !g.Call(kIsPedInVehicle, {bot.ped, bot.vehicle, 0}) || Flies(g, bot.vehicle)) return false;
  if (bot.backing_until) {
    if (int32_t(now - bot.backing_until) < 0) return true;
    bot.backing_until = 0, bot.doing = Doing::kNothing;
  }
  if (Distance2D(at, s.was) > 2.0f || !s.since) s.was = at, s.since = now;
  if (now - s.since > 7000) {
    s.since = now;
    if (++s.times > 6) return false;  // as everywhere else
    g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, kBack, 1500});
    bot.backing_until = now + 1500;
    return true;
  }
  const Vec next = at.x < 852 ? kStreet : at.y < -928 ? kBend : kLane;
  if (bot.doing == Doing::kElsewhere && Distance2D(bot.asked, next) < 1.0f && now - bot.tasked_at < 8000) return true;
  g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(next.x), F(next.y), F(next.z), F(7.0f), F(1.0f), 0, kStraight, F(2.0f), F(4.0f)});
  bot.asked = bot.leg_end = next, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  return true;
}

// A place without a mark: the job file has more than one spot at which the rule is passed, and shows only one.
bool HiddenPlace(const Mission& m, const Thing& t) { return t.what == Class::kPlace && (m.g.Global(InFile(t) + 51) & 1); }

// Nobody sits in a trailer; whoever drives the truck for it brings it (see LoadFor).
bool IsTrailer(const Game& g, uint32_t vehicle) {
  constexpr uint32_t kTrailers[] = {Joaat("tanker"),       Joaat("tanker2"),     Joaat("armytanker"), Joaat("armytrailer"), Joaat("armytrailer2"), Joaat("trailers"), Joaat("trailers2"),
                                    Joaat("trailers3"),    Joaat("trailerlogs"), Joaat("trflat"),     Joaat("tvtrailer"),   Joaat("docktrailer"),  Joaat("freighttrailer")};
  return vehicle && std::find(std::begin(kTrailers), std::end(kTrailers), g.Call(kGetEntityModel, {vehicle})) != std::end(kTrailers);
}

uint32_t TrailerOf(const Game& g, uint32_t truck) {
  constexpr uint32_t kGetVehicleTrailerVehicle = 0x82D51618;
  const uint32_t out = g.Scratch();
  wr(g.base, out, 0);
  return g.Call(kGetVehicleTrailerVehicle, {truck, out}) ? rd(g.base, out) : 0;
}

bool HitchUp(const Game& g, uint32_t truck, uint32_t trailer, float within) {
  g.Call(0x82D4F2E0 /* ATTACH_VEHICLE_TO_TRAILER */, {truck, trailer, F(within)});
  return TrailerOf(g, truck) == trailer;
}

// Too large to carry: it only goes under the hook of a helicopter.
bool UnderHook(const Mission& m, const Thing& t) {
  if (t.what != Class::kObject) return false;
  const uint32_t model = m.g.Global(InFile(t) + 15);
  return model == Joaat("prop_contr_03b_ld") || model == 0xD647866B;
}

// At the controls of the helicopter with the hook, when a container has to be brought: over it, on the hook, to where
// it belongs, down, and off. The player's own when they fly one themselves. True while they are at it.
bool LiftsLoad(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (!HasHook(g.Call(kGetEntityModel, {vehicle}))) return false;
  const uint32_t you = PedOf(g, 0), rides = you ? g.Call(kGetVehiclePedIsIn, {you, 0}) : 0;
  if (rides && rides != vehicle && HasHook(g.Call(kGetEntityModel, {rides}))) return false;
  Lift& l = g_lifts[player];
  if (l.vehicle != vehicle) l = {}, l.vehicle = vehicle;
  const int team = g_match.side[player];
  const Drop drop = DropOf(m, team);
  for (const Thing& t : g_things[size_t(team)]) {
    if (!UnderHook(m, t) || t.kind != kDeliver || !t.entity || !drop.any) continue;
    const Vec here = g.Coords(vehicle), load = g.Coords(t.entity);
    const bool hangs = g.Call(kIsEntityAttachedToEntity, {t.entity, vehicle}) != 0, home = Distance2D(load, drop.at) < drop.radius * 0.8f;
    if (!hangs && home) {  // it is there, and the host has not heard it
      if (l.told_at && now - l.told_at > 6000 && Done(m, player, kObjectHome, 1u << (t.which % 32), now)) l.told_at = now;
      return false;
    }
    if (!hangs && g.Call(kIsEntityAttached, {t.entity})) continue;  // somebody else has it
    // Of two with a hook the nearer one.
    const auto nearer = [&] {
      for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
        const uint32_t ped = PedOf(g, p), in = p != player && ped && !g.Dead(ped) ? g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
        if (!in || in == vehicle || g_match.side[p] != team || !HasHook(g.Call(kGetEntityModel, {in})) || g.Call(kGetPedInVehicleSeat, {in, uint32_t(-1)}) != ped) continue;
        if (Distance2D(g.Coords(in), load) + (p < player ? -60.0f : 60.0f) < Distance2D(here, load)) return true;
      }
      return false;
    };
    if (!hangs && nearer()) continue;
    if (!hangs) {
      if (!g.Call(kHasRope, {vehicle})) g.Call(kMakeRope, {vehicle, 0}), g.Call(kRopeLength, {vehicle, F(kRope), F(4.0f), 1});
      l.drags_since = 0;
      if (Distance2D(here, load) > 35.0f) {
        l.near_since = 0;
        FlyTo(m, player, load + Vec{0, 0, 24.0f}, 25.0f, false, now);
        return true;
      }
      if (!l.near_since) l.near_since = now, l.asked_at = 0, l.looked = false, LeaveGround(player);
      if (!l.looked) {
        LooksAbove(g, l, load);
        if (l.roof) {
          g.Call(kRopeLength, {vehicle, F(l.rope), F(l.rope), 1});
          REXLOG_INFO("[online] {} finds the container under a roof: comes down beside it, {:.0f} m from it, on {:.0f} m of rope", bot.name, Distance2D(l.over, load), l.rope);
        }
      }
      const Vec top = load + Vec{0, 0, kContainerHigh};
      Hover(g, bot, l, l.roof ? l.over - Vec{0, 0, kRope} : top + Vec{0, 0, 0.6f}, now);
      Vec hook;
      g.Call(kHookAt, {vehicle}, &hook);
      // Between masts and walls they may never come right over it: after half a minute the hook need not be that near.
      const float reach = 2.6f + std::clamp(0.0003f * (float(now - l.near_since) - 25000.0f), 0.0f, 12.0f);
      if (l.roof ? Distance2D(hook, l.over) < 3.5f && Distance2D(here, l.over) < 5.0f && std::fabs(hook.z - top.z) < 5.0f : Distance(hook, top) < reach) {
        const float off = Distance(hook, top);
        if (!l.roof && off > 4.5f) g.Call(kSetEntityCoords, {t.entity, F(hook.x), F(hook.y), F(std::max(load.z, hook.z - kContainerHigh)), 1, 0, 0, 1});
        g.Call(kAttachEntityToCargobob, {vehicle, t.entity, kNone, F(0.0f), F(0.0f), F(kContainerHigh)});
        g.Call(kKeepAttached, {vehicle, 1});
        if (g.Call(kIsEntityAttachedToEntity, {t.entity, vehicle})) {
          l.near_since = 0, l.asked_at = 0, l.drags_since = l.roof ? now : 0;
          if (!l.roof && Distance(hook, top) > 4.5f) REXLOG_WARN("[online] {} HELPED: has the container on the hook, {:.1f} m from it", bot.name, Distance(hook, top));
          else REXLOG_INFO("[online] {} has the container on the hook, {:.1f} m from it", bot.name, Distance(hook, top));
        }
      }
      // The rope does not reach it there. Those on the ground have a lifter for that, which only a player knows how to use.
      if (Vec patch; l.roof && !l.brought && l.near_since && now - l.near_since > 30000 && PatchNear(g, vehicle, load, here, patch)) {
        l.brought = true, l.looked = l.roof = false, l.near_since = 0;
        g.Call(kSetEntityCoords, {t.entity, F(patch.x), F(patch.y), F(patch.z + 0.1f), 1, 0, 0, 1});
        g.Call(kRopeLength, {vehicle, F(kRope), F(4.0f), 1});
        REXLOG_WARN("[online] {} HELPED: the container is brought out from under the roof, {:.0f} m", bot.name, Distance2D(patch, load));
        return true;
      }
      if (l.near_since && now - l.near_since > 60000 && now - l.said_at > 60000) {
        REXLOG_WARN("[online] SKIPPED: {} tries for {} s and does not get the container on the hook, {:.1f} m from it", bot.name, (now - l.near_since) / 1000, Distance(hook, top));
        l.said_at = now;
      }
      return true;
    }
    m.Slot(player, 8, t.which), m.Slot(player, Mission::kObjectsHeld, 1);
    if (l.drags_since) {  // from under the roof first, level, and then up
      const Vec out = l.over - load;
      const float d = std::max(0.1f, std::hypot(out.x, out.y));
      if (Distance2D(load, l.over) > 2.0f && now - l.drags_since < 25000) {
        const float on = std::min(16.0f, 0.001f * float(now - l.drags_since));
        Hover(g, bot, l, l.over + Vec{out.x / d * on, out.y / d * on, -kRope}, now);
        return true;
      }
      REXLOG_INFO("[online] {} has it out from under the roof, {:.1f} m from the edge", bot.name, Distance2D(load, l.over));
      l.drags_since = 0, l.near_since = 0;
      g.Call(kRopeLength, {vehicle, F(kRope), F(kRope), 0});
    }
    if (Distance2D(here, drop.at) > std::clamp(drop.radius * 0.5f, 6.0f, 30.0f)) {
      l.near_since = 0;
      FlyTo(m, player, drop.at + Vec{0, 0, 40.0f}, std::clamp(drop.radius * 0.4f, 5.0f, 25.0f), false, now);
      return true;
    }
    if (!l.near_since) l.near_since = now, l.asked_at = 0, LeaveGround(player);
    Vec ground = drop.at;
    if (g.Call(kGetGroundZ, {F(here.x), F(here.y), F(here.z), g.Scratch()})) ground.z = AsFloat(rd(g.base, g.Scratch()));
    Hover(g, bot, l, ground + Vec{0, 0, kContainerHigh + 0.4f}, now);
    // Down there, or as low as they come here: it hangs over the place for half a minute.
    if (!home || (load.z - ground.z > 1.5f && now - l.near_since < 30000)) return true;
    if (!Done(m, player, kObjectHome, 1u << (t.which % 32), now)) return true;
    REXLOG_INFO("[online] {} puts the container down {:.1f} m over the ground", bot.name, load.z - ground.z);
    l.told_at = now, l.near_since = 0;
    g.Call(kDetachFromCargobob, {vehicle, vehicle});  // as the script has it for a player
    m.Slot(player, Mission::kObjectsHeld, 0);
    LeaveGround(player);
    return true;
  }
  return false;
}

// A container to bring, and nobody at the controls of a helicopter with a hook: whoever is nearest to one gets in.
bool FetchesHook(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  const int team = g_match.side[player];
  const auto& things = g_things[size_t(team)];
  const Drop drop = DropOf(m, team);
  if (!drop.any || std::none_of(things.begin(), things.end(), [&](const Thing& t) { return UnderHook(m, t) && t.kind == kDeliver && t.entity && Distance2D(t.at, drop.at) > drop.radius * 0.8f; })) return false;
  const auto pilots = [&](uint32_t vehicle) { return g.Call(kGetPedInVehicleSeat, {vehicle, kNone, 0}); };
  static uint32_t s_who = 0, s_what = 0, s_since = 0, s_asked = 0;
  if (now - s_asked > 15000 || (s_who && (s_who > g_match.bots.size() || !PedOf(g, s_who) || g.Dead(PedOf(g, s_who))))) s_who = 0;
  uint32_t best = 0;
  float least = 400.0f;
  const Vec here = g.Coords(g_match.bots[player - 1].ped);
  for (uint32_t v = 0; v < 30; v++) {
    const uint32_t vehicle = m.Vehicle(v);
    if (!vehicle || g.Dead(vehicle) || !HasHook(g.Call(kGetEntityModel, {vehicle})) || !g.Call(kIsVehicleDriveable, {vehicle, 0})) continue;
    if (const uint32_t ped = pilots(vehicle); ped && !g.Dead(ped)) return false;
    if (const float away = Distance(g.Coords(vehicle), here); away < least) least = away, best = vehicle;
  }
  if (!best) return false;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const uint32_t ped = p == player ? 0 : PedOf(g, p);
    // Once somebody is on the way it stays with them: the nearest one is another one every few steps.
    if (s_who != player && ped && !g.Dead(ped) && g_match.side[p] == team && (p == s_who || Distance(g.Coords(ped), g.Coords(best)) + (p < player ? -1.0f : 1.0f) < least)) return false;
  }
  if (s_who != player || s_what != best) s_who = player, s_what = best, s_since = now;
  s_asked = now;
  // Up on a bridge or a roof, where the last one has set it down and climbed off: there may be no way up on foot. That
  // is not real, and the log says so.
  if (now - s_since > 45000 && g.Call(kGetVehiclePedIsIn, {g_match.bots[player - 1].ped, 0}) != best) {
    g.Call(kSetPedIntoVehicle, {g_match.bots[player - 1].ped, best, kNone});
    REXLOG_WARN("[online] {} HELPED into the helicopter with the hook, {:.0f} m, {:.0f} m higher", g_match.bots[player - 1].name, least, g.Coords(best).z - here.z);
    s_since = now;
    return true;
  }
  static uint32_t said = 0;
  if (now - said > 30000) {
    said = now;
    REXLOG_INFO("[online] {} goes back to the helicopter with the hook, {:.0f} m", g_match.bots[player - 1].name, least);
  }
  Board(m, player, best, kNone, now);
  return true;
}

// With the police behind the player some rules do not count (MC_LOSE_COPS): the script stops the player there, and a team
// mate who tells the host must not go past it. Someone else of the crew may, unless the rule wants all of them clean.
bool CopsFirst(const Mission& m, int team, uint32_t who) {
  constexpr uint32_t kWanted = 83, kLoseThemFirst = 1771, kRuleBits = 2529;
  const uint32_t rule = m.Rule(team), b = m.TeamAt(team);
  if (rule >= Mission::kRules || !(m.g.Global(b + kLoseThemFirst) >> rule & 1) || int(m.Slot(0, kWanted)) <= 0) return false;
  const uint32_t bits = m.g.Global(b + kRuleBits + rule);
  if (team != g_match.side[0]) return bits >> 12 & 1;  // no team may have them behind it
  if (!(m.Slot(0, Mission::kBits) >> 4 & 1)) return false;  // the script does not hold the player up yet
  if (bits >> 4 & 1 || !who) return true;
  const uint32_t ped = PedOf(m.g, who), in = ped ? m.g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
  return in && in == m.g.Call(kGetVehiclePedIsIn, {PedOf(m.g, 0), 0});
}

namespace {
struct Way {
  Vec to;
  uint32_t since = 0, asked_at = 0;
};
std::array<Way, kMaxPlayers> g_ways;
}  // namespace

// Whoever drives the player then drives on, from road to road, until they have lost them. True while they do.
bool LosesCops(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Way& w = g_ways[player];
  const uint32_t model = g.Call(kGetEntityModel, {vehicle});
  if (!g.Call(kIsPedInVehicle, {PedOf(g, 0), vehicle, 0}) || Flies(g, vehicle) || g.Call(kIsThisModelABoat, {model}) || !CopsFirst(m, g_match.side[0], player)) {
    if (w.since) {
      REXLOG_INFO("[online] {} has driven from the police for {} s, {} stars now", bot.name, (now - w.since) / 1000, int(m.Slot(0, 83)));
      w = {}, bot.doing = Doing::kNothing;
    }
    return false;
  }
  if (!w.since) {
    w.since = std::max(now, 1u);
    REXLOG_INFO("[online] {} drives on until the police have lost them, {} stars", bot.name, int(m.Slot(0, 83)));
  }
  const Vec here = g.Coords(vehicle);
  if (!w.asked_at || now - w.asked_at > 40000 || Distance2D(here, w.to) < 90.0f) {
    const float way = AsFloat(g.Call(kGetEntityHeading, {vehicle})) / 57.29578f;
    for (const float turn : {0.0f, 0.7f, -0.7f, 1.4f, -1.4f, 2.2f, -2.2f, 3.1f}) {
      const Vec far = here + Vec{-std::sin(way + turn) * 1100.0f, std::cos(way + turn) * 1100.0f, 0};
      const uint32_t out = g.Scratch();
      if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(far.x), F(far.y), F(far.z), out, out + 12, 1, F(3.0f), 0})) continue;
      const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
      if (Distance2D(node, here) < 500.0f) continue;
      w.to = node, w.asked_at = now, bot.doing = Doing::kNothing;
      break;
    }
    if (!w.asked_at) return false;  // no road round here
  }
  RoadTo(g, bot, w.to, 42.0f, now);
  return true;
}

// Another team's last rule is left open until yours is through. But when yours only looks after what they bring home,
// at its own last rule, it is over when they are there: then they may.
bool LastIsTheirs(const Mission& m, int team) {
  const int own = g_match.side[0];
  if (team == own || m.Rule(own) + 1 < std::min(Mission::kRules, m.g.Global(m.TeamAt(own) + 38))) return false;
  const auto &yours = g_things[size_t(own)], &theirs = g_things[size_t(team)];
  if (std::any_of(yours.begin(), yours.end(), [&](const Thing& t) { return t.kind != kProtect && !IsClock(m, t); })) return false;
  return std::any_of(yours.begin(), yours.end(), [&](const Thing& t) {
    return t.kind == kProtect && std::any_of(theirs.begin(), theirs.end(), [&](const Thing& y) { return y.Is(t) && y.kind == kDeliver; });
  });
}

// Somebody the player has to take out who is nobody's enemy: a lawyer, a witness who runs. Those nobody fights by
// himself. It is the player who begins; one who lets them walk on for long leaves it to them. From far off they take the
// long gun, stay with one until he is down, and leave the one the player aims at to the player. True while they are at it.
bool HelpsKill(const Mission& m, uint32_t player, uint32_t now) {
  constexpr uint32_t kSniper = 0x05FC3C11, kInBursts = 0xC6EE6B4C, kShootAt = 0x82D5A4A0;
  constexpr uint32_t kSingleBullet = 0x82CB2F50, kAimsAt = 0x82D133B8, kWaits = 6000, kBetween = 1700;
  constexpr float kSees = 110.0f, kFar = 30.0f;
  struct Sharp {
    uint32_t target = 0, seen_at = 0, since = 0, order_at = 0, shot_at = 0;
    bool long_gun = false, told = false;
  };
  static std::array<Sharp, kMaxPlayers> s_sharp{};
  static std::array<uint32_t, 8> s_ours{};  // no enemies until they shot at them
  static size_t s_next = 0;
  Sharp& s = s_sharp[player];
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const auto away_with_it = [&] {
    if (s.long_gun) g.Call(kSetCurrentPedWeapon, {bot.ped, bot.weapon, 1});
    s = {};
    return false;
  };
  if (g_match.side[player] != g_match.side[0] || g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || g.Call(kCountPedsInCombatWithTarget, {bot.ped})) return away_with_it();
  const Vec at = g.Coords(bot.ped);
  uint32_t target = 0;
  float best = 1e9f, gap = 0;
  for (const Thing& t : g_things[size_t(g_match.side[0])]) {
    if (t.what != Class::kPerson || t.kind != kDestroy || !t.entity || g.Dead(t.entity)) continue;
    if (const uint32_t feels = g.Call(kRelationshipBetweenPeds, {t.entity, bot.ped}); (feels == 4 || feels == 5) && std::find(s_ours.begin(), s_ours.end(), t.entity) == s_ours.end()) continue;  // an enemy: they fight him anyway
    const float away = Distance(t.at, at);
    const float counts = away + (g.Call(kAimsAt, {0, t.entity}) ? 200.0f : 0.0f) - (t.entity == s.target ? 100.0f : 0.0f);
    if (away < kSees && counts < best && g.Call(kHasEntityClearLosToEntity, {bot.ped, t.entity, 17})) best = counts, gap = away, target = t.entity;
  }
  if (!target) return s.target && now - s.seen_at < 1500 ? true : away_with_it();
  if (!s.since) s.since = std::max(now, 1u);
  s.seen_at = now;
  if (!FightIsOn(now) && now - s.since < kWaits) return false;
  if (s.target != target) {
    s.target = target, s.order_at = 0, s.shot_at = now;
    REXLOG_INFO("[online] {} helps with somebody who is no enemy, {:.0f} m{}", bot.name, gap, gap > kFar ? ", with the long gun" : "");
  }
  if (std::find(s_ours.begin(), s_ours.end(), target) == s_ours.end()) s_ours[s_next++ % s_ours.size()] = target;
  if (gap < kFar) {
    Chase(g, player, target, now);
    return true;
  }
  if (!s.long_gun) g.Call(kGiveWeaponToPed, {bot.ped, kSniper, 60, 0, 1}), g.Call(kSetCurrentPedWeapon, {bot.ped, kSniper, 1}), s.long_gun = true;
  LoadLive(g, bot, target);
  Provoke(g, bot, target);
  if (!s.order_at || now - s.order_at > 3500) {
    g.Call(kShootAt, {bot.ped, target, 4000, kInBursts});
    s.order_at = now, bot.doing = Doing::kFighting, bot.tasked_at = now;
  }
  // What the computer's own people fire does a tenth of the harm and mostly goes wide at such a distance, and he is round
  // the corner in no time: once they have had him in their sights for a moment, the round is made for them.
  const uint32_t aims = uint32_t(2300.0f - 1100.0f * bot.skill);
  if (now - s.shot_at < (s.told ? std::max(aims, kBetween) : aims)) return true;
  s.shot_at = now;
  const Vec there = g.Coords(target), way = (there - at) * (1.0f / std::max(gap, 1.0f));
  const float spread = 0.12f + 0.35f * (1.0f - bot.skill);
  const Vec from = at + way * 0.9f + Vec{0, 0, 0.55f}, to = there + Vec{Random(-spread, spread), Random(-spread, spread), 0.25f + Random(-spread, spread)};
  if (!s.told) REXLOG_WARN("[online] {} HELPED: {:.0f} m with the long gun, the round is made for them", bot.name, gap);
  s.told = true;
  g.Call(kSingleBullet, {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z), 130, 1, kSniper, bot.ped, 1, 0, F(-1.0f)});
  return true;
}

// Targets all over the town: some of the crew take one far away, by their own car, while the player does what is nearest
// to them. One mate always stays with the player, and nobody leaves in a fight.
bool FarTarget(const Mission& m, uint32_t player, const Vec& you, uint32_t now, Thing& out) {
  constexpr float kFar = 450.0f, kOnePlace = 150.0f;
  const Game& g = m.g;
  const int own = g_match.side[0];
  if (g_match.side[player] != own || m.Heist() || FightIsOn(now)) return false;
  const Bot& bot = g_match.bots[player - 1];
  if (const uint32_t sits = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}); sits && (Flies(g, sits) || AsFloat(g.Call(kGetEntitySpeed, {sits})) > 2.0f)) return false;
  uint32_t mates = 0, gone = 0;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    if (g_match.side[p] != own || !g_match.bots[p - 1].ped) continue;
    mates++;
    gone += p != player && g_errands[p].on && g_errands[p].thing.kind == kDestroy;
  }
  if (gone + 2 > mates) return false;
  const auto open = [&](const Thing& t) { return t.kind == kDestroy && (t.what == Class::kPerson || t.what == Class::kVehicle) && t.entity && !g.Dead(t.entity); };
  const Thing* yours = nullptr;
  float least = 1e9f;
  for (const Thing& t : g_things[size_t(own)])
    if (const float away = Distance(t.at, you); open(t) && away < least) least = away, yours = &t;
  if (!yours) return false;
  const Vec at = g.Coords(bot.ped);
  bool found = false;
  least = 1e9f;
  for (const Thing& t : g_things[size_t(own)]) {
    if (!open(t) || Distance(t.at, you) < kFar || Distance(t.at, yours->at) < kOnePlace) continue;
    // Not up in the air and not out at sea.
    const uint32_t craft = t.what == Class::kVehicle ? t.entity : g.Call(kGetVehiclePedIsIn, {t.entity, 0});
    if (craft && (Flies(g, craft) || g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {craft})}))) continue;
    // Who is on the way here comes by himself.
    if (AsFloat(g.Call(kGetEntitySpeed, {craft ? craft : t.entity})) > 3.0f || (t.what == Class::kPerson && g.Call(kIsPedInCombat, {t.entity, 0}))) continue;
    bool taken = false;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++) taken |= p != player && g_errands[p].on && Distance(g_errands[p].thing.at, t.at) < kOnePlace;
    if (const float away = Distance(t.at, at); !taken && away < least) least = away, out = t, found = true;
  }
  if (found) REXLOG_INFO("[online] {} takes a target {:.0f} m away, the player has one at {:.0f} m", bot.name, least, Distance(yours->at, you));
  return found;
}

// The player has jumped out of the aircraft after something that is no place: down beside them.
bool LandsBy(const Mission& m, uint32_t player, Vec& at) {
  const Game& g = m.g;
  const uint32_t you = PedOf(g, 0);
  if (g_match.side[player] != g_match.side[0] || !you || g.Dead(you) || g.Call(kGetVehiclePedIsIn, {you, 0})) return false;
  if (AsFloat(g.Call(kGetHeightAboveGround, {you})) > 5.0f && int(g.Call(kGetParachuteState, {you})) < 0) return false;
  const float turn = 1.7f * float(player);
  at = g.Coords(you) + Vec{std::cos(turn) * 8.0f, std::sin(turn) * 8.0f, 0};
  if (g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 1.0f), g.Scratch()})) at.z = AsFloat(rd(g.base, g.Scratch()));
  return true;
}

void ForgetJobs() { g_lifts = {}, g_ways = {}; }

}  // namespace gtav::online::bots
