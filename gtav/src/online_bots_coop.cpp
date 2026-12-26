// gtav - computer team mates: contact missions, the other jobs for one side, and heists; see
// online_bots_mission.cpp.
//
// Those on the player's own team stay with them: they follow on foot, take a seat in the same car or
// come behind in one of their own, and shoot when there is shooting. The game's own companions do
// the walking and the getting in and out; what is here decides when. A team mate who falls is back
// at once, somewhere behind, as long as the job has a life left for them.

#include "online_bots_errands.h"

#include <cstring>


namespace gtav::online::bots {

bool ListIsNew(const Mission& m, int team);  // online_bots_errands.cpp

namespace {

constexpr uint32_t kRideModel = Joaat("granger");

struct Leader {
  uint32_t ped = 0, vehicle = 0;
  Vec at;
  bool dead = false, moving = false, by_road = false;
  bool high = false;  // in the air, where nobody can be put beside them
  bool afloat = false;
  Vec stood;          // the last place where they were not
  uint32_t moved_at = 0;
  Vec stays_at;       // and since when they are about there
  uint32_t stays_since = 0;
} g_you;

void LookAtLeader(const Game& g) {
  g_you.ped = g.Call(kPlayerPedId, {});
  g_you.vehicle = g.Call(kGetVehiclePedIsIn, {g_you.ped, 0});
  g_you.at = g.Coords(g_you.ped);
  g_you.dead = g.Dead(g_you.ped);
  const float height = AsFloat(g.Call(kGetHeightAboveGround, {g_you.vehicle ? g_you.vehicle : g_you.ped}));
  // Out at sea the ground is that of the sea.
  g_you.afloat = height > 5.0f && (g_you.vehicle ? g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {g_you.vehicle})}) != 0 : Swims(g, g_you.ped));
  g_you.high = height > 25.0f && !g_you.afloat;
  if (height < 5.0f && !g_you.dead) g_you.stood = g_you.at;
  g_you.moving = AsFloat(g.Call(kGetEntitySpeed, {g_you.vehicle ? g_you.vehicle : g_you.ped})) > 3.0f;
  const uint32_t model = g_you.vehicle ? g.Call(kGetEntityModel, {g_you.vehicle}) : 0;
  g_you.by_road = model && !g.Call(kIsThisModelAPlane, {model}) && !g.Call(kIsThisModelAHeli, {model}) && !g.Call(kIsThisModelABoat, {model});
}

// Somewhere near a place where nobody sees them appear.
bool HiddenPlace(const Game& g, const Vec& around, float least, float most, Vec& out) {
  for (int tries = 0; tries < 10; tries++) {
    const float turn = Random(0.0f, 6.283f), away = Random(least, most);
    Vec at;
    if (!SafePlace(g, around + Vec{away * std::cos(turn), away * std::sin(turn), 0}, at)) continue;
    // Not on a roof, nor under one's feet, as long as there is something else.
    if (Distance(at, around) > 1.6f * most || std::fabs(at.z - around.z) > (tries < 7 ? 3.5f : 12.0f) || g.OnScreen(at, 1.2f)) continue;
    out = at;
    return true;
  }
  return false;
}

void JoinGroup(const Game& g, Bot& bot) {
  const uint32_t group = g.Call(kGetPlayerGroup, {0});
  if (g.Call(kIsPedGroupMember, {bot.ped, group})) return;
  g.Call(kSetPedAsGroupMember, {bot.ped, group});
  g.Call(kSetPedNeverLeavesGroup, {bot.ped, 1});
  g.Call(kSetPedCanTeleportToGroupLeader, {bot.ped, group, 0});  // on their own feet, see Accompany
  g.Call(kSetGroupSeparationRange, {group, F(500.0f)});
}

// ---- fighting -----------------------------------------------------------------------------------

bool FightIsOn(uint32_t now) { return g_match.fight_until && int32_t(g_match.fight_until - now) > 0; }

// The fight as it is for one of them: what goes on kilometres away does not make them draw their guns.
constexpr float kFightReach = 300.0f;
std::array<uint32_t, kMaxPlayers> g_near_fight;

}  // namespace

bool FightNear(uint32_t player, uint32_t now) { return g_near_fight[player] && int32_t(g_near_fight[player] - now) > 0; }

namespace {

// Nobody shoots first in a job that may want to stay quiet: a fight is on when someone is after the
// player or one of them, or when the player shoots.
void Listen(const Game& g, uint32_t now) {
  constexpr uint32_t kIsPedCurrentWeaponSilenced = 0x82D58178;
  bool fight = g.Call(kCountPedsInCombatWithTarget, {g_you.ped}) ||
               (g.Call(kIsPedShooting, {g_you.ped}) && !g.Call(kIsPedCurrentWeaponSilenced, {g_you.ped}));
  std::array<bool, kMaxPlayers> shot_at{};
  shot_at[0] = fight;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const uint32_t ped = g_match.bots[p - 1].ped;
    shot_at[p] = ped && !g.Dead(ped) && g.Call(kCountPedsInCombatWithTarget, {ped});
    fight |= shot_at[p];
  }
  for (uint32_t p = 1; fight && p <= g_match.bots.size(); p++)
    for (uint32_t q = 0; q <= g_match.bots.size(); q++)
      if (shot_at[q] && g_match.bots[p - 1].ped && (p == q || Distance(g.Coords(PedOf(g, q)), g.Coords(g_match.bots[p - 1].ped)) < kFightReach)) g_near_fight[p] = (now + 9000) | 1;
  if (fight && !FightIsOn(now)) {
    std::string who;
    for (const Bot& bot : g_match.bots) who += fmt::format(" {}:{}", bot.name, bot.ped ? g.Call(kCountPedsInCombatWithTarget, {bot.ped}) : 0);
    REXLOG_INFO("[online] a fight is on: {} after the player, shooting {}, after them{}", g.Call(kCountPedsInCombatWithTarget, {g_you.ped}), g.Call(kIsPedShooting, {g_you.ped}), who);
  }
  if (fight) g_match.fight_until = now + 9000;
}

// People far from the camera are only thought about now and then: fine for a crowd, but a crew that fights a long way from
// the player would aim and fire at a quarter of its pace.
void ThinkEverywhere(const Mission& m, uint32_t player, uint32_t now) {
  constexpr uint32_t kForcePedAiAndAnimationUpdate = 0x82D10FF0;
  constexpr float kFar = 60.0f;
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  if (!FightNear(player, now) || bot.doing != Doing::kFighting) return;
  if (g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || Distance(g.Coords(bot.ped), g_you.at) < kFar) return;
  g.Call(kForcePedAiAndAnimationUpdate, {bot.ped, 0, 0});
}

// As long as it is quiet nobody takes notice of them, nor they of anybody: a guard who fights with
// one of them has seen the crew, and in some jobs that is the end of it.
void Behave(const Mission& m, uint32_t player, uint32_t now) {
  constexpr uint32_t kBystanders = Joaat("CIVMALE"), kSetPedCanBeTargetted = 0x82D0CA98;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  // Whoever sits in something stays in it: left to themselves they get out to fight, the driver too. What they
  // do from there they are told. And nobody stops at the door of a car to shoot back first.
  constexpr uint32_t kGetScriptTaskStatus = 0x82D3D380, kEntersVehicle = 0x950B6492, kNoTask = 7;
  const bool aboard = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || g.Call(kGetScriptTaskStatus, {bot.ped, kEntersVehicle}) != kNoTask;
  // Nor does a hit take over from the way to something: what they walk on would sleep until the shooting is over.
  bool after = OnErrand(player) || AtGuards(player) || AfterWitness(player) || IsWing(player);
  for (uint32_t v = 0; v < 30 && !after; v++) after = DriverOf(v) == player;
  const bool goes_on = after && (bot.doing == Doing::kGoing || bot.doing == Doing::kElsewhere);
  const bool steady = bot.steady_until && int32_t(bot.steady_until - now) > 0;
  const int loud = !(FightNear(player, now) || bot.doing == Doing::kFighting) ? 0 : aboard || goes_on || steady ? 2 : 1;
  if (bot.loud == loud) return;
  bot.loud = loud;
  g.Call(kSetPedRelationshipGroupHash, {bot.ped, loud ? g.Global(1573486 + uint32_t(g_match.side[player])) : kBystanders});
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, uint32_t(loud != 1)});
  g.Call(kSetPedCanBeTargetted, {bot.ped, 0});
}

}  // namespace

// True while they are at it.
bool FightWithThem(const Game& g, Bot& bot, uint32_t now, float reach) {
  if (!FightNear(uint32_t(&bot - g_match.bots.data()) + 1, now)) {
    if (bot.doing == Doing::kFighting) g.Call(kClearPedTasks, {bot.ped}), bot.doing = Doing::kNothing;
    return false;
  }
  if (bot.doing == Doing::kFighting && now - bot.tasked_at < 5000) return true;
  if (bot.doing == Doing::kFighting && g.Call(kIsPedInCombat, {bot.ped, 0})) return true;
  LoadLive(g, bot, 0);
  g.Call(kTaskCombatHatedTargets, {bot.ped, F(reach), 0});
  bot.doing = Doing::kFighting, bot.tasked_at = now;
  return true;
}

namespace {

// ---- getting about together ---------------------------------------------------------------------

struct Ride {
  uint32_t vehicle = 0, asked_at = 0, waits_since = 0;
};
std::array<Ride, 2> g_rides;
std::array<uint32_t, kMaxPlayers> g_boards;  // what someone was last told to get into, for Bot::boarding_at

// Those who fall behind: how near they have been to the player, and since when they come no nearer.
struct Behind {
  uint32_t since = 0, asked_at = 0;
  float least = 1e9f;
};
std::array<Behind, kMaxPlayers> g_behind;

// True when somebody has not come nearer for so long; only then are they helped.
bool LostFor(uint32_t player, float away, uint32_t most, uint32_t now) {
  Behind& b = g_behind[player];
  if (now - b.asked_at > 5000 || away < b.least - 10.0f) b = {now, now, away};
  b.asked_at = now;
  return now - b.since > most;
}

// Out of sight to a place near the player. That is not real, and the log says so.
bool HelpAlong(const Game& g, uint32_t player, const char* why, float away) {
  Bot& bot = g_match.bots[player - 1];
  Vec near;
  if ((g.OnScreen(g.Coords(bot.ped), 3.0f) && away < 150) || !HiddenPlace(g, g_you.high ? g_you.stood : g_you.at, 14, 40, near)) return false;
  g.Call(kClearPedTasksImmediately, {bot.ped});
  g.Call(kSetEntityCoords, {bot.ped, F(near.x), F(near.y), F(near.z), 1, 0, 0, 1});
  bot.doing = Doing::kNothing, g_behind[player] = {};
  REXLOG_WARN("[online] {} HELPED {} to the player, {:.0f} m", bot.name, why, away);
  return true;
}

// A car of their own for those who find no seat, from where nobody looks.
bool BringRide(const Game& g, Ride& ride, const Vec& crew, uint32_t now) {
  if (g.Exists(ride.vehicle) && g.Call(kIsVehicleDriveable, {ride.vehicle, 0}) &&
      (Distance(g.Coords(ride.vehicle), g_you.at) < 400 || g.Call(kGetPedInVehicleSeat, {ride.vehicle, kNone})))
    return true;
  if (now - ride.asked_at < 3000 || !ModelsReady(g, {kRideModel})) return false;
  ride.asked_at = now;
  if (ride.vehicle) wr(g.base, g.Scratch(), ride.vehicle), g.Call(kSetEntityAsNoLongerNeeded, {g.Scratch()}), ride.vehicle = 0;
  const float heading = AsFloat(g.Call(kGetEntityHeading, {g_you.vehicle ? g_you.vehicle : g_you.ped})) / 57.29578f;
  for (float away : {12.0f, 30.0f, 55.0f}) {  // on the road next to the crew, not to the player
    const Vec behind = crew + Vec{std::sin(heading) * away, -std::cos(heading) * away, 0};
    const uint32_t out = g.Scratch();
    if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(behind.x), F(behind.y), F(behind.z), out, out + 12, 1, F(3.0f), 0})) continue;
    const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    if (Distance(node, behind) > 60 || g.OnScreen(node, 4.0f)) continue;
    ride.vehicle = g.Call(kCreateVehicle, {kRideModel, F(node.x), F(node.y), F(node.z + 0.4f), F(HeadingOf(g_you.at - node)), 0, 0});
    if (!ride.vehicle) return false;
    g.Call(kSetVehicleOnGroundProperly, {ride.vehicle});
    g.Call(kSetVehicleEngineOn, {ride.vehicle, 1, 1});
    return true;
  }
  return false;
}

// Is one of theirs still on the way to a door of it? For a while the driver waits.
bool StillBoarding(const Game& g, Ride& ride, uint32_t now) {
  const Vec at = g.Coords(ride.vehicle);
  bool some = false;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const uint32_t ped = g_match.bots[p - 1].ped;
    some |= ped && g_boards[p] == ride.vehicle && !g.Dead(ped) && !g.Call(kIsPedInVehicle, {ped, ride.vehicle, 0}) && Distance(g.Coords(ped), at) < 70.0f;
  }
  if (!some) ride.waits_since = 0;
  else if (!ride.waits_since) ride.waits_since = std::max(now, 1u);
  return some && now - ride.waits_since < 25000;
}

// The seat in a car of their own, that they walk to and get into: the first of the four drives.
void RideAlong(const Mission& m, uint32_t player, uint32_t place, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Ride& ride = g_rides[std::min<size_t>(place / 4, g_rides.size() - 1)];
  const bool aboard = ride.vehicle && g.Call(kIsPedInVehicle, {bot.ped, ride.vehicle, 0});
  if (!aboard && (InOwnCar(g, player) || Distance(g.Coords(bot.ped), g_you.at) > 170)) return GoTo(m, player, g_you.at, now);  // too far for that one
  if (!BringRide(g, ride, g.Coords(bot.ped), now)) return;
  if (!g.Call(kIsPedInVehicle, {bot.ped, ride.vehicle, 0})) {
    uint32_t seat = place % 4 ? place % 4 - 1 : kNone;
    if (g_boards[player] != ride.vehicle) g_boards[player] = ride.vehicle, bot.boarding_at = 0, bot.doing = Doing::kNothing;
    const uint32_t there = g.Call(kGetPedInVehicleSeat, {ride.vehicle, seat});  // a body does not keep the wheel
    const bool body = there && g.Dead(there);
    if (there && !body && there != bot.ped && FreeSeats(g, ride.vehicle)) seat = uint32_t(-2);  // a mate has it: any other
    if (seat == uint32_t(-2) || body || g.Call(kIsVehicleSeatFree, {ride.vehicle, seat})) Board(m, player, ride.vehicle, seat, now);
    return;
  }
  if (const uint32_t driver = g.Call(kGetPedInVehicleSeat, {ride.vehicle, kNone}); driver != bot.ped) {
    // The driver fell or has something else to do: the first of the others takes the wheel, from outside.
    const bool alone = place % 4 == 0 && (!driver || g.Dead(driver)) && AsFloat(g.Call(kGetEntitySpeed, {ride.vehicle})) < 2.0f;
    if (!alone) {
      GunnerAct(m, player, ride.vehicle, now);
    } else if (bot.doing != Doing::kStopping || now - bot.tasked_at > 4000) {
      REXLOG_INFO("[online] {} takes the wheel of the car they came in, the driver is gone", bot.name);
      g.Call(kTaskLeaveVehicle, {bot.ped, ride.vehicle, 256}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
    return;
  }
  if (StillBoarding(g, ride, now)) return;
  const Vec at = g.Coords(ride.vehicle);
  if (Distance(at, g_you.at) > 220) {  // far behind: by road, as over any long way
    bot.vehicle = ride.vehicle, bot.vehicle_model = kRideModel, bot.lent = true;
    if (!ThroughTunnel(m, player, g_you.at, now)) RoadTo(g, bot, g_you.at, 38.0f, now);
    return;
  }
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 6000) return;
  g.Call(kSetDriverAbility, {bot.ped, F(1.0f)});
  constexpr uint32_t kBehind = kNone, kStyle = 786468;
  if (g_you.vehicle) g.Call(kTaskVehicleEscort, {bot.ped, ride.vehicle, g_you.vehicle, kBehind, F(45.0f), kStyle, F(9.0f), 20, F(20.0f)});
  else g.Call(kTaskVehicleDriveToCoord, {bot.ped, ride.vehicle, F(g_you.at.x), F(g_you.at.y), F(g_you.at.z), F(25.0f), F(1.0f), 0, kStyle, F(8.0f), F(20.0f)});
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
}

// Stays in what they have, not far from the player; in another seat than the driver's with a gun.
void StayWithIt(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (g.Call(kGetPedInVehicleSeat, {vehicle, kNone}) != bot.ped) {
    if (!GunnerAct(m, player, vehicle, now) && bot.doing == Doing::kFighting) bot.doing = Doing::kNothing;
    return;
  }
  const uint32_t model = g.Call(kGetEntityModel, {vehicle});
  bot.vehicle = vehicle, bot.vehicle_model = model, bot.lent = true;
  if (KeepsDriving(m, player, vehicle, now)) return;
  // As long as the player only stands about, a truck stays where it is: in a narrow yard every turn costs it something.
  const float away = Distance(g.Coords(vehicle), g_you.at);
  if (g_match.side[player] == g_match.side[0] && away > (g_you.moving ? 25.0f : 60.0f)) return GoTo(m, player, g_you.at, now);
  if (bot.goal.x || bot.goal.y) Halt(g, bot, now);
}

// Beside the player, whatever they do.
void Accompany(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t sits = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const Vec at = g.Coords(bot.ped);
  const float away = Distance(at, g_you.at);
  const float height = sits || Jumps(player) ? AsFloat(g.Call(kGetHeightAboveGround, {bot.ped})) : 0.0f;
  // Up there the group is no good: it would take them all out of the door behind the player, with or without a parachute.
  if (sits && height > 12.0f && Flies(g, sits)) g.Call(kRemovePedFromGroup, {bot.ped});
  // Over the place where the team has to be on the ground: out of the door, whether the player has gone first or not.
  if (sits && sits == g_you.vehicle && height > 60.0f && !Jumps(player) && !AtTheControls(g, bot, sits)) {
    struct Over {
      int team = -1;
      uint32_t rule = 0, since = 0;
    };
    static std::array<Over, kMaxPlayers> overs;
    Over& over = overs[player];
    const int team = g_match.side[player];
    if (over.team != team || over.rule != m.Rule(team) || now < over.since) over = {team, m.Rule(team), now};
    if (Vec down; now - over.since > 6000 + 1500 * (player % 4) && JumpsAfter(m, player, down) && Distance2D(at, down) < 600.0f) {
      if (JumpTo(m, player, down, now)) ForgetJump(player), bot.vehicle = 0, bot.lent = false;
      return;
    }
  }
  if (Vec down; Jumps(player) || (sits && sits != g_you.vehicle && height > 60.0f && !KeepsSeat(m, player) && JumpsAfter(m, player, down))) {
    if (!JumpsAfter(m, player, down)) down = g_you.stood;
    if (JumpTo(m, player, down, now)) ForgetJump(player), bot.vehicle = 0, bot.lent = false;
    return;
  }
  // At the controls of what the player sits in, or of an aircraft: they fly or drive it.
  if (sits && (sits == g_you.vehicle || height > 12.0f || Flies(g, sits)) && g.Call(kGetPedInVehicleSeat, {sits, kNone}) == bot.ped) {
    if (Flies(g, sits) && ClearsTheWay(m, player, sits, now)) return;
    return StayWithIt(m, player, sits, now);
  }
  if (sits && sits != g_you.vehicle && KeepsSeat(m, player)) return StayWithIt(m, player, sits, now);
  if (sits && height > 12.0f && g_match.side[player] != g_match.side[0]) return StayWithIt(m, player, sits, now);  // in a seat up there
  if (bot.lent && !sits) bot.vehicle = 0, bot.lent = false;
  if (sits && sits != g_you.vehicle && height > 12) {  // up in the air without the player: whoever flies it brings them down
    if (LostFor(player, away, 60000, now)) HelpAlong(g, player, "out of the air", away);
    return;
  }
  // Beside a mate who is on the way they stay, whether the player rides with somebody else or is on foot. The group would
  // take them out of the door at any speed, to follow the player.
  if (const uint32_t driver = sits && sits != g_you.vehicle ? g.Call(kGetPedInVehicleSeat, {sits, kNone, 0}) : 0; driver && driver != bot.ped && !g.Dead(driver) && PlayerBehind(g, driver) >= 0) {
    static std::array<uint32_t, kMaxPlayers> rolled;  // when it last moved: at a corner or a light nobody gets out
    uint32_t& at_last = rolled[player];
    if (AsFloat(g.Call(kGetEntitySpeed, {sits})) > 3.0f || at_last > now) at_last = std::max(now, 1u);
    if (at_last && now - at_last < 8000) {
      bot.boarding_at = 0;
      if (g.Call(kIsPedGroupMember, {bot.ped, g.Call(kGetPlayerGroup, {0})})) g.Call(kRemovePedFromGroup, {bot.ped});
      GunnerAct(m, player, sits, now);
      return;
    }
  }
  // The group brings along who is left behind: into the sky, too.
  if (g_you.high && (sits != g_you.vehicle || Flies(g, sits))) g.Call(kRemovePedFromGroup, {bot.ped});
  else JoinGroup(g, bot);
  // Room for whoever the player has to bring somewhere.
  bool there = false;
  const int others = g_you.vehicle ? StillToBoard(m, g_you.vehicle, g_you.at, there) : 0;
  if (g_you.vehicle && sits == g_you.vehicle && there && int(FreeSeats(g, g_you.vehicle)) < others) {
    uint32_t last = 0;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (g_match.bots[p - 1].ped && g.Call(kIsPedInVehicle, {g_match.bots[p - 1].ped, sits, 0})) last = p;
    if (last == player && AsFloat(g.Call(kGetHeightAboveGround, {sits})) < 6) {
      if (bot.doing != Doing::kStopping || now - bot.tasked_at > 4000)
        g.Call(kTaskLeaveVehicle, {bot.ped, sits, 0}), bot.doing = Doing::kStopping, bot.tasked_at = now;
      return;
    }
  }
  if (g_you.vehicle && sits == g_you.vehicle) {
    bot.boarding_at = 0;
    if (!GunnerAct(m, player, sits, now) && bot.doing == Doing::kFighting) bot.doing = Doing::kNothing;
    return;
  }
  if (!sits && away > 70 && !(g_you.high && g_match.side[player] != g_match.side[0]) && LostFor(player, away, 90000, now)) {
    // With the player in the air or out at sea only a seat beside them helps.
    const bool only_way = g_you.vehicle && (Flies(g, g_you.vehicle) || g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {g_you.vehicle})}));
    if (only_way && MayRide(m, g_you.vehicle, g_match.side[player]) && PutAboard(m, player, g_you.vehicle)) return;
    if (HelpAlong(g, player, "after ninety seconds without a way", away)) return;
  }
  // Far behind somebody on the ground: after them by car, and out of it only once they are there. Not on foot from
  // kilometres away because the player has got into something, nor out of the car they have only just got into.
  const bool own = InOwnCar(g, player);
  if ((own ? away > 35.0f : !sits && away > 170.0f) && (!g_you.vehicle || (!g_you.high && (g_you.by_road || !g_you.moving)))) return GoTo(m, player, g_you.at, now);
  if (g_you.vehicle) {
    // Seats go by number; those who are getting in already have theirs.
    uint32_t before = 0;
    for (uint32_t p = 1; p < player; p++) {
      const Bot& other = g_match.bots[p - 1];
      before += g_match.with_player[p] && other.ped && g.Call(kGetVehiclePedIsIn, {other.ped, 0}) != g_you.vehicle;
    }
    const int free = MayRide(m, g_you.vehicle, g_match.side[player]) ? std::max(0, int(FreeSeats(g, g_you.vehicle)) - others) : 0;
    // The player does not wait for them, or only stops at a light.
    // An aircraft that stands is not off yet, whatever its engine does.
    const bool leaves = Flies(g, g_you.vehicle) ? AsFloat(g.Call(kGetHeightAboveGround, {g_you.vehicle})) > 4.0f && PlayerBehind(g, g.Call(kGetPedInVehicleSeat, {g_you.vehicle, kNone})) <= 0
                                                : away > 45 || (g_you.moving && away > 12) || (sits && now - g_you.moved_at < 5000);
    // Whoever was nowhere near when it took off has no seat in it: what they have to do is where they are.
    static std::array<uint32_t, kMaxPlayers> near_it{};
    if (away < 90.0f) near_it[player] = g_you.vehicle;
    const bool missed = leaves && Flies(g, g_you.vehicle) && near_it[player] != g_you.vehicle;
    if (int(before) < free && !missed && !(leaves && g_you.by_road)) {
      const uint32_t seat = SeatToTake(m, g_you.vehicle, g_match.side[player], player);  // where the job has them, or at a gun
      if (seat == kNone && Flies(g, g_you.vehicle) && ClearsTheWay(m, player, g_you.vehicle, now)) return;
      if (g_boards[player] != g_you.vehicle) g_boards[player] = g_you.vehicle, bot.boarding_at = 0;
      if (!leaves && Flies(g, g_you.vehicle) && AsFloat(g.Call(kGetHeightAboveGround, {g_you.vehicle})) > 4.0f) {
        bot.boarding_at = 0;  // one of theirs is bringing it down to them
        FightWithThem(g, bot, now, 70);
        return;
      }
      if (!leaves && Flies(g, g_you.vehicle) && away > 90.0f) {
        bot.boarding_at = 0;  // it comes to them, they do not walk after it
        FightWithThem(g, bot, now, 70);
        return;
      }
      if (!bot.boarding_at) bot.boarding_at = now, bot.doing = Doing::kNothing;
      const uint32_t tried = now - bot.boarding_at;
      // No way to the door, or an aircraft or a boat that is off without them.
      if ((tried > 45000 && away < 14) || (leaves && tried > 5000 && (!g.OnScreen(at, 1.0f) || away > 30))) {
        g.Call(kSetPedIntoVehicle, {bot.ped, g_you.vehicle, seat});
        bot.doing = Doing::kNothing, bot.boarding_at = 0;
        REXLOG_WARN("[online] {} HELPED into the player's vehicle, {:.0f} m, {}", bot.name, away, leaves ? "it was leaving" : "no way to the door");
      } else if (bot.doing != Doing::kGoing || now - bot.tasked_at > 12000) {
        g.Call(kTaskEnterVehicle, {bot.ped, g_you.vehicle, kNeverWarp, seat, F(3.0f), 1, 0});
        bot.doing = Doing::kGoing, bot.tasked_at = now;
      } else if (now - bot.tasked_at > 9000) {
        bot.doing = Doing::kNothing;  // asks again
      }
      return;
    }
    if (missed) bot.boarding_at = 0;
    if (g_you.by_road) RideAlong(m, player, before - uint32_t(leaves ? 0 : std::min(int(before), free)), now);
    else if (!sits) FightWithThem(g, bot, now, 70);
    return;
  }
  bot.boarding_at = 0;
  if (sits) {
    // Beside a mate at the controls: nobody gets out on the way, least of all in the air.
    const uint32_t driver = g.Call(kGetPedInVehicleSeat, {sits, kNone, 0});
    if ((Flies(g, sits) && AsFloat(g.Call(kGetHeightAboveGround, {sits})) > 4.0f) || (driver && driver != bot.ped && !g.Dead(driver) && AsFloat(g.Call(kGetEntitySpeed, {sits})) > 3.0f)) {
      if (driver != bot.ped) GunnerAct(m, player, sits, now);
      return;
    }
    if (away < 35) {
      if (bot.doing != Doing::kStopping || now - bot.tasked_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, sits, 256}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    } else if (sits == g_rides[0].vehicle || sits == g_rides[1].vehicle) {
      if (g.Call(kGetPedInVehicleSeat, {sits, kNone}) == bot.ped) RideAlong(m, player, sits == g_rides[1].vehicle ? 4 : 0, now);
    } else {
      g.Call(kTaskLeaveVehicle, {bot.ped, sits, 256}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
    return;
  }
  if (away > 70) {
    if (bot.doing != Doing::kGoing || now - bot.tasked_at > 3500) {
      WalkTo(g, bot, g_you.at, now);
      bot.doing = Doing::kGoing, bot.tasked_at = now;
    }
    return;
  }
  // A fight nobody can end (a helicopter that circles) does not keep them from the player's side: some shooting, some way.
  struct Apart {
    uint32_t since = 0, seen_at = 0;
  };
  static std::array<Apart, kMaxPlayers> aparts;
  Apart& apart = aparts[player];
  if (now - apart.seen_at > 5000) apart.since = now;
  if (FightNear(player, now)) apart.seen_at = now;
  if (away > 14.0f && now - apart.seen_at < 1000 && (now - apart.since) % 27000 > 15000) {
    if (bot.doing != Doing::kGoing || now - bot.tasked_at > 3500) {
      WalkTo(g, bot, g_you.at, now);
      bot.doing = Doing::kGoing, bot.tasked_at = now;
    }
    return;
  }
  if (FightWithThem(g, bot, now, 80)) return;
  // A floor above or below them, or half way on the ladder between: the game's groups take that for beside the player.
  constexpr uint32_t kGetIsTaskActive = 0x82D3D338, kOnLadder = 1;
  if (std::fabs(at.z - g_you.at.z) > 3.5f || g.Call(kGetIsTaskActive, {bot.ped, kOnLadder})) {
    if (bot.doing != Doing::kGoing || now - bot.tasked_at > 3500) {
      WalkTo(g, bot, g_you.at, now);
      bot.doing = Doing::kGoing, bot.tasked_at = now;
    }
    return;
  }
  if (bot.doing != Doing::kNothing) g.Call(kClearPedTasks, {bot.ped}), bot.doing = Doing::kNothing;  // the group does the rest
}

// ---- the other teams ----------------------------------------------------------------------------
//
// In a job of several teams each has a list of rules, and a rule may wait until another team has
// got to a certain one of theirs. Teams without the player do their part when somebody waits for
// it. The last rule of such a team stays open until the player's team is through: finishing first
// would end the job for everyone.

struct Part {
  uint32_t rule = kNone, since = 0, asked_at = 0, moved_at = 0;
  Vec at;
  bool said = false, skipped = false, paid = false;  // stands by, for what; went on without having done it; has the points
  bool works = false;                                // had something to do that the one who does it gets points for
  uint32_t teller = 0, score = 0, more_time = 0;     // who told the host last; the points at the beginning; how often it got more time
  uint32_t timed_rule = kNone, rule_time = 0;        // the same for a single step
  std::array<uint32_t, 6> wanted{};                  // the vehicles to be brought or taken
  bool wrecked = false;                              // one of those is a wreck
};
std::array<Part, 4> g_parts;
std::array<bool, 4> g_wasted;  // a rule of theirs is over because what it was about is destroyed
std::array<bool, 4> g_failed;
struct Owed {
  uint32_t points = 0, had = 0, to = 0, since = 0;
};
std::array<Owed, 4> g_owed;

uint32_t RuleCount(const Mission& m, int t) { return std::min(Mission::kRules, m.g.Global(m.TeamAt(t) + 38)); }
// The rule another team has to be at before this one can go on; kNone when there is none.
uint32_t WaitsFor(const Mission& m, int t, int other) {
  return m.g.Global(m.TeamAt(t) + 4847 + 2 + 5 * m.Rule(t) + uint32_t(other));
}

}  // namespace

// The host's own way to pass a rule: it finishes what belongs to it and goes on to the next.
void PassRule(const Mission& m, int t, uint32_t now) {
  constexpr uint32_t kRequests = 10206, kTarget = 11786;
  Part& part = g_parts[size_t(t)];
  if (m.Get(kRequests) >> (17 + t) & 1 || now - part.asked_at < 1500) return;
  part.asked_at = now;
  m.Set(kTarget + uint32_t(t), kNone);
  m.Set(kRequests, m.Get(kRequests) | 1u << (17 + t));
  part.skipped = true;
  // A door that opens at the end of it does not notice otherwise.
  constexpr uint32_t kDoor = 150, kOpened = 12453;
  if (m.Rule(t) < Mission::kRules && m.g.Global(m.TeamAt(t) + kDoor + m.Rule(t)) != kNone) m.Set(kOpened, m.Get(kOpened) | 1u << m.Rule(t));
  REXLOG_INFO("[online] team {}: rule {} is passed for them", t, m.Rule(t));
}

namespace {

// ---- what the script ends itself ----------------------------------------------------------------
//
// Where a team only stands by, the rule ends as it does for people: another team gets to one of
// theirs, its time is over, everybody has seen a scene or has a mask on, somebody brings home what
// they look after. In all the jobs of the five heists there is no rule of that kind that ends
// otherwise, but for the last of a team.

constexpr uint32_t kMaskRule = 14, kSceneRule = 16;

// Something the job wants from the players themselves at the rule a team is at; 0 for none.
uint32_t PlayerRule(const Mission& m, int t) {
  if (m.Rule(t) >= Mission::kRules) return 0;
  for (uint32_t i = 0; i < std::min(17u, m.Get(10416)); i++)
    if (m.Get(15648 + 5 * i + uint32_t(t)) == m.Rule(t)) return m.Get(10540 + 5 * i + uint32_t(t));
  return 0;
}

// How the job file writes the time for a rule.
uint32_t ClockMs(uint32_t code) {
  if (code >= 20 && code <= 28) return (code - 19) * 1000;
  if (code <= 5) return code * 10000;
  if (code <= 15) return (code - 5) * 60000;
  return code <= 19 ? (code - 13) * 300000 : 0;
}
constexpr uint32_t kRuleClock = 12172, kRuleLimit = 206, kFailsLate = 2592;

bool LooksAfter(int t) {
  const auto& all = g_things[size_t(t)];
  return !all.empty() && std::all_of(all.begin(), all.end(), [](const Thing& y) { return y.kind == kProtect; });
}
// The team that brings home what this one looks after, or -1.
int Bringer(const Mission& m, int t) {
  for (int k = 0; k < m.Teams(); k++)
    for (const Thing& y : g_things[size_t(k)])
      if (k != t && y.kind == kDeliver)
        for (const Thing& mine : g_things[size_t(t)])
          if (mine.kind == kProtect && mine.Is(y)) return k;
  return -1;
}

enum class Ends { kByThem, kTeam, kScene, kMasks, kTime, kDelivery };
const char* NameOf(Ends e) {
  static constexpr const char* kNames[] = {"NOTHING ends it", "until another team is further", "until a scene is seen", "until all have their masks on", "until its time is over", "until another team brings it home"};
  return kNames[size_t(e)];
}
Ends EndOf(const Mission& m, int t, uint32_t now, uint32_t& left) {
  const uint32_t rule = m.Rule(t), b = m.TeamAt(t);
  left = 0;
  if (rule >= Mission::kRules) return Ends::kByThem;
  if (const uint32_t kind = PlayerRule(m, t); kind == kSceneRule || kind == kMaskRule) return kind == kSceneRule ? Ends::kScene : Ends::kMasks;
  for (int k = 0; k < m.Teams(); k++)
    if (const uint32_t theirs = k == t ? kNone : WaitsFor(m, t, k); int(theirs) > 0 && m.Rule(k) < theirs) return Ends::kTeam;
  if (const uint32_t limit = ClockMs(m.g.Global(b + kRuleLimit + rule)); limit && (!(m.g.Global(b + kFailsLate) >> rule & 1) || LooksAfter(t))) {
    const uint32_t clock = kRuleClock + 2 * uint32_t(t);
    const int32_t gone = m.Get(clock + 1) ? std::max(0, int32_t(now - m.Get(clock))) : 0;
    left = uint32_t(std::max(0, int32_t(limit) + 20000 - gone));
    return Ends::kTime;
  }
  return Bringer(m, t) >= 0 ? Ends::kDelivery : Ends::kByThem;
}

// ---- scenes the player has no part in -----------------------------------------------------------
//
// The host waits until everybody of the teams a scene is for has seen it. It takes them as long as
// it lasts: the job file has the length of every shot, but not that of a film.

struct Show {
  int scene = -1;
  uint32_t since = 0, takes = 0, half = 0;  // half: when it counts as half-way, 0 for never
  bool seen = false;
};
std::array<Show, 4> g_shows;  // by the team whose scene it is

// The team whose scene this team watches now, or -1.
int ShowFor(const Mission& m, int team) {
  constexpr uint32_t kRuns = 12566, kFor = 12585;
  for (int t = 0; t < m.Teams(); t++)
    if (const uint32_t scene = m.Get(kRuns + uint32_t(t)); scene < 10 && (t == team || m.Get(kFor) >> (4 * t + team) & 1)) return t;
  return -1;
}

// A film, not shots with the game's own cameras. It starts once somebody of the team it is for says they are there.
constexpr uint32_t kReady = 1u << 16;  // in Mission::kBits
bool IsFilm(const Mission& m, int team) {
  const uint32_t scene = m.Get(12566 + uint32_t(team));
  return scene >= 5 && scene < 10;
}

void WatchScenes(const Mission& m, uint32_t now) {
  constexpr uint32_t kRuns = 12566, kMidpoints = 12159, kShots = 1592429 + 56046 + 1, kEach = 1269, kFilm = 20000, kStage = 6521, kFilmStage = 6522;
  const int yours = ShowFor(m, g_match.side[0]);
  // Who has come into a body of the team since the film was called for has not said that they are there.
  if (yours >= 0 && yours == g_match.side[0] && IsFilm(m, yours) && m.Get(kStage) == 3 && !m.Get(kFilmStage)) m.Slot(0, Mission::kBits, m.Slot(0, Mission::kBits) | kReady);
  for (int t = 0; t < m.Teams(); t++) {
    Show& show = g_shows[size_t(t)];
    const uint32_t scene = m.Get(kRuns + uint32_t(t));
    if (scene >= 10 || t == yours) {
      if (show.scene >= 0) REXLOG_INFO("[online] the scene of team {} is over", t);
      show = {};
      continue;
    }
    if (show.scene != int(scene)) {
      show = {int(scene), now};
      if (scene < 5) {
        const uint32_t at = kShots + kEach * scene, many = std::min(30u, m.g.Global(at + 43)), half = m.g.Global(at + 44);
        for (uint32_t i = 0; i < many; i++) {
          if (i == half && i) show.half = show.takes;
          show.takes += std::min(60000u, m.g.Global(at + 46 + i));
        }
      }
      const bool known = show.takes > 0;
      if (!known) show.takes = kFilm;
      REXLOG_INFO("[online] team {} watches scene {}, {:.1f} s{}", t, scene, 0.001f * float(show.takes), known ? "" : ", a length nobody has written down");
    }
    if (show.half && now - show.since > show.half && m.Rule(t) < Mission::kRules) m.Set(kMidpoints + uint32_t(t), m.Get(kMidpoints + uint32_t(t)) | 1u << m.Rule(t)), show.half = 0;
    if (!show.seen && now - show.since > show.takes) {
      show.seen = true;
      REXLOG_INFO("[online] team {} has seen scene {}", t, scene);
    }
  }
}

// Whoever has a part in a film stands afterwards where it ends. The computer's crew has only waited for it, maybe with
// a door between that the film opened for the others: they come in with it like everybody else.
struct Film {
  int scene = -1;
  uint32_t teams = 0;
};
std::array<Film, 4> g_films;  // by the team whose film it is

void ComeInWithFilm(const Mission& m, const Film& film) {
  constexpr uint32_t kFilms = 1592429 + 62392 + 1, kEach = 434, kStarts = 19, kEnds = 32;
  constexpr float kHasPart = 101.0f, kBeside = 1.7f;
  const Game& g = m.g;
  const auto written = [](const Vec& v) { return v.x != 0.0f || v.y != 0.0f; };
  const Vec up{0, 0, 0.6f};
  const uint32_t job = kFilms + kEach * uint32_t(film.scene);
  uint32_t nth = 0;
  Vec middle = g.GlobalVec(job + kStarts);
  if (film.teams >> g_match.side[0] & 1) {
    nth = 1;
    const Vec you = g.Coords(PedOf(g, 0));
    if (!written(middle)) middle = you - Vec{0, 0, 1.0f};
  }
  if (!written(middle)) return;
  for (uint32_t player = 1; player <= g_match.bots.size(); player++) {
    Bot& bot = g_match.bots[player - 1];
    if (!(film.teams >> g_match.side[player] & 1)) continue;
    const uint32_t place = nth++;
    if (bot.lifeless || !g.Exists(bot.ped) || g.Dead(bot.ped) || g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || Jumps(player)) continue;
    const Vec at = g.Coords(bot.ped), end = place < 4 ? g.GlobalVec(job + kEnds + 3 * place) : Vec{};
    const Vec there = written(end) ? end : middle;
    const float away = Distance(at, there);
    if (away > kHasPart || (away < 25.0f && LineFree(g, at + up, there + up, bot.ped, 4))) continue;
    Vec to = end;
    bool found = written(end);
    for (int k = 0; k < 8 && !found; k++) {
      const float turn = 1.5708f * float(player) + 0.7854f * float(k);
      to = there + Vec{kBeside * std::cos(turn), kBeside * std::sin(turn), 0};
      if (!LineFree(g, there + up, to + up, bot.ped, 4) || !g.Call(kGetGroundZ, {F(to.x), F(to.y), F(to.z + 1.0f), g.Scratch()})) continue;
      const float floor = AsFloat(rd(g.base, g.Scratch()));
      found = std::fabs(floor - there.z) < 1.2f;
      to.z = floor;
    }
    if (!found) {
      REXLOG_WARN("[online] {} finds no place where the film ended, {:.0f} m away", bot.name, away);
      continue;
    }
    g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoords, {bot.ped, F(to.x), F(to.y), F(to.z), 1, 0, 0, 1});
    bot.doing = Doing::kNothing;
    ForgetWay(player);
    REXLOG_INFO("[online] {} stands where the film ended, was {:.0f} m away", bot.name, away);
  }
}

void AfterFilms(const Mission& m) {
  constexpr uint32_t kFor = 12585;
  for (int t = 0; t < m.Teams(); t++) {
    Film& film = g_films[size_t(t)];
    if (IsFilm(m, t)) {
      film = {int(m.Get(12566 + uint32_t(t))) - 5, 1u << t | (m.Get(kFor) >> (4 * t) & 15)};
      continue;
    }
    if (film.scene >= 0 && !m.Over()) ComeInWithFilm(m, film);
    film = {};
  }
}

// ---- masks --------------------------------------------------------------------------------------
//
// Where the job wants everybody's mask on, and whenever the player wears one: one after the other,
// with the game's own clip for on foot or for the seat they are in.

struct Mask {
  uint32_t since = 0, put_at = 0;
  bool on = false;
};
std::array<Mask, kMaxPlayers> g_masks;
bool g_masked = false;  // the player has had one on

// A text that stays in the guest's memory.
uint32_t Text(const Game& g, std::string_view text) {
  static std::unordered_map<std::string, uint32_t> known;
  uint32_t& at = known[std::string(text)];
  if (!at) {
    at = REX_KERNEL_MEMORY()->SystemHeapAlloc(uint32_t(text.size() + 1));
    std::memcpy(g.base + at, text.data(), text.size());
    g.base[at + text.size()] = 0;
  }
  return at;
}

void PutMasks(const Mission& m, uint32_t now) {
  constexpr uint32_t kFace = 1, kDoesAnimDictExist = 0x82CF0D68, kRequestAnimDict = 0x82CF0DE0, kHasAnimDictLoaded = 0x82CF0DF0, kRemoveAnimDict = 0x82CF0E30,
                     kTaskPlayAnim = 0x82D3D070, kGetNumberOfPedDrawables = 0x82D1F7D8, kUpperBody = 48, kAtFace = 700;
  static constexpr const char* kInCar[] = {"mp_masks@standard_car@ds@", "mp_masks@standard_car@ps@", "mp_masks@standard_car@rds@", "mp_masks@standard_car@rps@"};
  static uint32_t last = 0;
  const Game& g = m.g;
  const uint32_t you = PedOf(g, 0);
  const uint32_t yours = you && !g.Dead(you) ? g.Call(kGetPedDrawableVariation, {you, kFace}) : 0;
  bool wanted = false, some = false;
  for (int t = 0; t < m.Teams(); t++) wanted |= PlayerRule(m, t) == kMaskRule;
  if (!wanted && !m.Heist()) return;
  if (yours) g_masked = true;
  const bool off = !wanted && !yours && g_masked && !g.Dead(you);
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const Bot& bot = g_match.bots[p - 1];
    Mask& k = g_masks[p];
    if (!bot.ped || g.Dead(bot.ped)) {
      k = {};
      continue;
    }
    const uint32_t many = g.Call(kGetNumberOfPedDrawables, {bot.ped, kFace});
    k.on = g.Call(kGetPedDrawableVariation, {bot.ped, kFace}) != 0;
    some |= k.on;
    if (off) {
      if (!k.on || now - last < 900) continue;
      g.Call(kSetPedComponentVariation, {bot.ped, kFace, 0, 0, 0});
      last = now;
      REXLOG_INFO("[online] {} takes the mask off", bot.name);
      continue;
    }
    if (k.on || (!wanted && !yours)) {
      k.since = k.put_at = 0;
      continue;
    }
    if (many < 2) {  // no mask in the files: the job must not wait for ever
      if (!k.since) REXLOG_WARN("[online] {} HELPED: there is no mask to put on, it counts", bot.name);
      k.since = std::max(now, 1u), k.on = true;
      continue;
    }
    if (k.put_at) {
      if (now - k.put_at < kAtFace) continue;
      const uint32_t mask = yours && yours < many ? yours : 1 + (3 * p + 1) % (many - 1);
      g.Call(kSetPedComponentVariation, {bot.ped, kFace, mask, yours == mask ? g.Call(kGetPedTextureVariation, {you, kFace}) : 0, 0});
      k = {0, 0, true};
      REXLOG_INFO("[online] {} puts a mask on, number {}", bot.name, mask);
      continue;
    }
    if (!k.since) {  // the next one begins when the one before is at it
      if (now - last < 900 || AtWork(p)) continue;
      k.since = last = std::max(now, 1u);
    }
    // The clip for where they are; none for a motorcycle or a seat further back.
    const char* clips = "mp_masks@on_foot";
    if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) {
      clips = nullptr;
      if (g.Call(kIsThisModelACar, {g.Call(kGetEntityModel, {in})}))
        for (uint32_t seat = 0; seat < 4 && !clips; seat++)
          if (g.Call(kGetPedInVehicleSeat, {in, seat - 1}) == bot.ped) clips = kInCar[seat];
    }
    if (clips && g.Call(kDoesAnimDictExist, {Text(g, clips)}) && now - k.since < 5000) {
      g.Call(kRequestAnimDict, {Text(g, clips)});
      if (!g.Call(kHasAnimDictLoaded, {Text(g, clips)})) continue;
      g.Call(kTaskPlayAnim, {bot.ped, Text(g, clips), Text(g, "put_on_mask"), F(8.0f), F(-8.0f), kNone, kUpperBody, 0, 0, 0, 0});
      g.Call(kRemoveAnimDict, {Text(g, clips)});
    } else {
      REXLOG_INFO("[online] {} has no clip for a mask here ({})", bot.name, clips ? clips : "seat");
    }
    k.put_at = now;
  }
  if (off && !some) g_masked = false;
}

// ---- hacking with the phone ---------------------------------------------------------------------
//
// Some rules end when someone has hacked something with their phone from the passenger seat. The
// job file lists the moments: the rule, the team and the vehicle. Whoever gets there says so in
// their slot, the host picks somebody who sits in that vehicle and does not drive, and waits until
// they have done it.

struct PhoneHack {
  uint32_t what = kNone, by = 0, since = 0, done_at = 0;
  uint32_t level = 0, level_at = 0, takes = 0, calm_at = 0;  // the puzzle: three boards one after the other
  int health = 0, car = 0;
  bool away = false, phone = false;
  uint32_t lost_at = 0;  // since when the host has nobody at it
};
PhoneHack g_phone;

struct PhoneMoment {
  static constexpr uint32_t kFirst = 1592429 + 52956, kEach = 39, kMany = 1592429 + 55940;
  uint32_t rule, team, bits, vehicle;
  static PhoneMoment At(const Mission& m, uint32_t i) {
    const uint32_t at = kFirst + kEach * i;
    return {m.g.Global(at + 2), m.g.Global(at + 3), m.g.Global(at + 9), m.g.Global(at + 16)};
  }
  bool Hack() const { return bits >> 28 & 1; }
};
bool PhoneDone(const Mission& m, uint32_t i) { return m.Get(14319 + i / 32) >> (i % 32) & 1; }

// The hack a team's rule asks for, not yet begun; kNone when there is none.
uint32_t PhoneWaits(const Mission& m, int t) {
  const uint32_t many = std::min(69u, m.g.Global(PhoneMoment::kMany));
  for (uint32_t i = 0; i < many; i++)
    if (const auto at = PhoneMoment::At(m, i); at.Hack() && at.team == uint32_t(t) && at.rule == m.Rule(t) && !PhoneDone(m, i)) return i;
  return kNone;
}

constexpr uint32_t kUseMobilePhone = 0x82D5F750, kIsRunningMobilePhone = 0x82D0F3F8, kUsesPhone = 184;
constexpr uint32_t kNoPhone[] = {242, 243};  // no writing, no talking: set for everybody in the street

void PutPhoneAway(const Game& g, uint32_t ped) {
  constexpr uint32_t kTaskClearLookAt = 0x82D3D2E8;
  if (!g.Exists(ped)) return;
  g.Call(kUseMobilePhone, {ped, 0, 0});
  for (const uint32_t flag : kNoPhone) g.Call(kSetPedConfigFlag, {ped, flag, 1});
  g.Call(kTaskClearLookAt, {ped});
  g.Call(kSetPedConfigFlag, {ped, kUsesPhone, 0});
}

// One board of the puzzle: nine seconds for the best, seventeen for the others, more or less.
void NextBoard(const Bot& bot, uint32_t now) {
  g_phone.level_at = now, g_phone.takes = uint32_t(17000 - 8000 * bot.skill + Random(-1500.0f, 2500.0f));
}

// What the console of somebody who hacks does: the phone held as for writing, the eyes on it, the
// word to the others that they are at it. Every mistake begins the board again, and so does whoever
// shoots at them or at the car. True when the last board is done.
bool Hacks(const Mission& m, uint32_t who, uint32_t now) {
  constexpr uint32_t kBoards = 3, kInHand = 28422, kShows = 1u << 23, kTaskLookAtCoord = 0x82D3D2A8, kGetPedBoneCoords = 0x82D0FE88, kGetVehicleEngineHealth = 0x82D50A18;
  const Game& g = m.g;
  const Bot& bot = g_match.bots[who - 1];
  PhoneHack& h = g_phone;
  const uint32_t in = bot.ped && !g.Dead(bot.ped) ? g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) : 0;
  if (!in || g.Call(kGetPedInVehicleSeat, {in, kNone}) == bot.ped) {
    if (!h.away) REXLOG_INFO("[online] {} cannot go on with the phone, not in a seat for it", bot.name);
    h.away = true, h.level = 0, h.phone = false;
    m.Slot(who, Mission::kMoreBits, m.Slot(who, Mission::kMoreBits) & ~kShows);
    return false;
  }
  const int health = int(g.Call(kGetEntityHealth, {bot.ped})), car = int(AsFloat(g.Call(kGetVehicleEngineHealth, {in})) + float(int(g.Call(kGetEntityHealth, {in}))));
  if (h.away) h.away = false, h.health = health, h.car = car, NextBoard(bot, now);
  // The player sees the little screen of whoever sits beside them.
  const bool beside = in == g_you.vehicle && g.Call(kGetPedInVehicleSeat, {in, 0}) == bot.ped;
  const uint32_t more = m.Slot(who, Mission::kMoreBits);
  m.Slot(who, Mission::kMoreBits, beside ? more | kShows : more & ~kShows);
  if (!g.Call(kIsRunningMobilePhone, {bot.ped})) {
    for (const uint32_t flag : kNoPhone) g.Call(kSetPedConfigFlag, {bot.ped, flag, 0});
    g.Call(kUseMobilePhone, {bot.ped, 1, 2});
  } else {
    if (!h.phone) REXLOG_INFO("[online] {} has the phone out", bot.name);
    h.phone = true;
    Vec hand;
    g.Call(kGetPedBoneCoords, {bot.ped, kInHand, F(0), F(0), F(0)}, &hand);
    g.Call(kTaskLookAtCoord, {bot.ped, F(hand.x), F(hand.y), F(hand.z), kNone, 0, 2});
  }
  g.Call(kSetPedConfigFlag, {bot.ped, kUsesPhone, 1});
  if (health < h.health || car < h.car - 15) {
    if (int32_t(now - h.calm_at) >= 0) REXLOG_INFO("[online] {} is shot at and loses the board, {} of {} done", bot.name, h.level, kBoards);
    h.calm_at = now + 2500;
  }
  h.health = health, h.car = car;
  if (int32_t(now - h.calm_at) < 0) {
    NextBoard(bot, now);
    return false;
  }
  if (!h.phone && now - h.since < 20000) return NextBoard(bot, now), false;  // not without a phone in the hand
  if (now - h.level_at < h.takes) return false;
  if (Random(0.0f, 1.0f) < 0.45f - 0.35f * bot.skill) {
    REXLOG_INFO("[online] {} runs into a wall on board {}", bot.name, h.level + 1);
    NextBoard(bot, now);
    return false;
  }
  NextBoard(bot, now);
  return ++h.level >= kBoards;
}

void HackByPhone(const Mission& m, uint32_t now) {
  constexpr uint32_t kHacks = 14312, kState = 14315, kTarget = 121, kTook = 86, kHowMany = 87;
  constexpr uint32_t kWorked = 1u << 3, kFailed = 1u << 8, kShows = 1u << 23, kSucceeded = 327;
  const Game& g = m.g;
  const uint32_t bots = uint32_t(g_match.bots.size()), who = m.Get(kHacks);
  for (uint32_t p = 1; p <= bots; p++)
    if (p != who && m.Slot(p, Mission::kMoreBits) & (kWorked | kFailed)) {
      m.Slot(p, Mission::kMoreBits, m.Slot(p, Mission::kMoreBits) & ~(kWorked | kFailed | kShows)), m.Slot(p, kTarget, kNone);
      PutPhoneAway(g, g_match.bots[p - 1].ped);
      g_phone.by = 0, g_phone.done_at = now;
    }
  if (who > 0 && who <= bots) {
    const Bot& bot = g_match.bots[who - 1];
    if (g_phone.by != who) {
      const uint32_t what = g_phone.what;
      g_phone = {}, g_phone.what = what, g_phone.by = who, g_phone.since = now, g_phone.away = true;
      REXLOG_INFO("[online] {} hacks {} with the phone, skill {:.2f}", bot.name, int(m.Slot(who, kTarget)), bot.skill);
    }
    g_phone.lost_at = 0;
    if (m.Slot(who, Mission::kMoreBits) & kWorked || !Hacks(m, who, now)) return;
    // Through: what their console would tell the others.
    const int team = g_match.side[who];
    const uint32_t event[] = {kSucceeded, who, 1, uint32_t(team)};
    for (uint32_t i = 0; i < std::size(event); i++) wr(g.base, g.Scratch() + 4 * i, event[i]);
    g.Call(kTriggerScriptEvent, {1, g.Scratch(), uint32_t(std::size(event)), 1});
    m.Slot(who, Mission::kMoreBits, (m.Slot(who, Mission::kMoreBits) | kWorked) & ~kShows);
    m.Slot(who, kTarget, kNone), m.Slot(who, kTook, now - g_phone.since), m.Add(who, kHowMany, 1);
    if (m.Rule(team) < Mission::kRules) m.Add(who, Mission::kScore, Mission::Points(m.g.Global(m.TeamAt(team) + 1628 + m.Rule(team))));
    REXLOG_INFO("[online] {} has hacked it, {:.0f} s{}", bot.name, 0.001f * float(now - g_phone.since), g_phone.phone ? "" : " HELPED: the phone was never seen");
    return;
  }
  // The host passes the rule of the hacker's team; the one it was for may be another, that goes on when
  // the first is further. Only when nothing of the kind happens is it passed for them.
  if (g_phone.what != kNone && g_phone.done_at) {
    const auto at = PhoneMoment::At(m, g_phone.what);
    const bool waits = at.team < 4 && at.rule == m.Rule(int(at.team)) && at.bits >> 20 & 1;
    if (waits && now - g_phone.done_at < 15000) return;
    if (waits) {
      REXLOG_WARN("[online] SKIPPED: team {} does not go on by itself after the hack", at.team);
      PassRule(m, int(at.team), now);
    }
    g_phone = {};
  }
  // The host has not taken who was named, or whoever was at it fell or got out: after a while the next one.
  if (g_phone.what != kNone) {
    if (!g_phone.lost_at) g_phone.lost_at = std::max(now, 1u);
    if (int32_t(now - g_phone.lost_at) < (g_phone.by ? 5000 : 20000)) return;
    REXLOG_INFO("[online] nobody is at hack {} any more, somebody else begins", g_phone.what);
    for (uint32_t p = 1; p <= bots; p++)
      if (m.Slot(p, kTarget) == g_phone.what) m.Slot(p, kTarget, kNone), PutPhoneAway(g, g_match.bots[p - 1].ped);
    g_phone = {};
  }
  if (m.Get(kState) & 1) return;
  for (int t = 0; t < m.Teams(); t++) {
    const uint32_t i = m.TeamDone(t) ? kNone : PhoneWaits(m, t);
    if (i == kNone) continue;
    const uint32_t vehicle = m.Thing(m.Get(13983 + std::min(29u, PhoneMoment::At(m, i).vehicle)));
    if (!vehicle) continue;
    uint32_t hacker = 0;
    for (uint32_t p = 1; p <= bots; p++)
      if (g_match.bots[p - 1].ped && g.Call(kIsPedInVehicle, {g_match.bots[p - 1].ped, vehicle, 0}) && g.Call(kGetPedInVehicleSeat, {vehicle, kNone}) != g_match.bots[p - 1].ped &&
          (!hacker || g_match.side[p] == t))
        hacker = p;
    // They read what is asked of them first.
    if (!hacker || now - g_parts[size_t(t)].since < uint32_t(9000 - 5000 * g_match.bots[hacker - 1].skill)) continue;
    m.Slot(hacker, kTarget, i), g_phone.what = i;
    return;
  }
}

// A scene may begin with a team mate who opens something with their phone: everyone waits for it.
void OpenByPhone(const Mission& m, uint32_t now) {
  constexpr uint32_t kShots = 6521, kShown = 9152, kWaits = 9153, kHacked = 1u << 3, kOpens = 1u << 4;
  static uint32_t since = 0;
  if (g_match.bots.empty() || !g_match.bots[0].ped) return;
  const bool waits = m.Get(kShots) == 2 && m.Get(kShown) >> 30 & 1 && m.Get(kWaits) >> 30 & 1 && !(m.Get(kWaits) >> 29 & 1);
  const uint32_t bits = m.Slot(1, Mission::kMoreBits);
  if (!waits || m.Slot(0, Mission::kMoreBits) & kHacked) {  // or it is the player who does it
    if (bits & kOpens) m.Slot(1, Mission::kMoreBits, bits & ~kOpens), PutPhoneAway(m.g, g_match.bots[0].ped);
    since = 0;
  } else if (!since) {
    since = std::max(now, 1u);
    m.g.Call(kUseMobilePhone, {g_match.bots[0].ped, 1, 2});
  } else if (now - since > 3500) {
    m.Slot(1, Mission::kMoreBits, bits | kOpens);
  }
}

// Is a team getting on with it? Someone of theirs moves, shoots or works.
bool GetsOn(const Mission& m, int t, Part& part, uint32_t now) {
  const Game& g = m.g;
  float moved = 0;
  Vec all;
  int many = 0;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++)
    if (const Bot& bot = g_match.bots[p - 1]; g_match.side[p] == t && bot.ped) {
      all = all + g.Coords(bot.ped), many++;
      if (g.Call(kIsPedShooting, {bot.ped})) moved = 100;
    }
  if (many) all = all * (1.0f / float(many));
  if (moved > 0 || Distance(all, part.at) > 12.0f || WorksByHand(m, t)) part.at = all, part.moved_at = now;
  return now - part.moved_at < 150000;
}

// ---- points -------------------------------------------------------------------------------------
//
// The host counts places, time and what is looked after. For what somebody brings, takes, opens,
// photographs or destroys their own console adds the points to their slot; computer players have no
// console, so it is done here, and only for a rule that was really done.

int Need(const Mission& m, int t) {
  const int needed = int(m.g.Global(m.TeamAt(t) + 37));
  return needed < 0 ? int(m.Get(11745 + uint32_t(t))) : std::max(1, needed);
}
constexpr uint32_t kTeamScore = 11957;

bool EarnsPoints(const Mission& m, int t) {
  const auto& all = g_things[size_t(t)];
  return std::any_of(all.begin(), all.end(), [&](const Thing& y) { return y.what != Class::kPlace && y.kind != kProtect && y.kind != kLeave && !IsClock(m, y); });
}

void Earn(const Mission& m, int t, uint32_t player, uint32_t points) {
  if (!player || g_match.side[player] != t) {
    player = 0;
    for (uint32_t p = 1; p <= g_match.bots.size() && !player; p++)
      if (g_match.side[p] == t && g_match.bots[p - 1].ped) player = p;
  }
  if (!player) return;
  m.Add(player, Mission::kScore, points);
  REXLOG_INFO("[online] {} has {} points for rule {} of team {}", g_match.bots[player - 1].name, points, g_parts[size_t(t)].rule, t);
}

uint32_t PointsOf(const Mission& m, int t, uint32_t rule) { return rule < Mission::kRules ? Mission::Points(m.g.Global(m.TeamAt(t) + 1628 + rule)) : 0; }

// Somebody has told the host that something is done. At a team's last rule the job is judged at once,
// so the points have to be there with the word.
void Told(const Mission& m, uint32_t player) {
  const int t = g_match.side[player];
  Part& part = g_parts[size_t(t)];
  part.teller = player;
  if (part.paid || part.rule != m.Rule(t) || part.rule + 1 < RuleCount(m, t) || !EarnsPoints(m, t)) return;
  part.paid = true;
  Earn(m, t, player, PointsOf(m, t, part.rule));
}

// A rule is over: were the points for it counted? Somebody of theirs gets them when not.
void Settle(const Mission& m, int t, const Part& part, uint32_t now) {
  if (part.wrecked && !part.teller) {
    g_wasted[size_t(t)] = true;
    REXLOG_INFO("[online] team {} has lost what rule {} was about", t, part.rule);
    return;
  }
  const uint32_t points = PointsOf(m, t, part.rule);
  if (!points || !part.works || part.skipped || part.paid) return;
  constexpr uint32_t kReason = 12375, kTimeOver = 18;
  bool linked = false;
  for (int k = 0; k < m.Teams(); k++)
    if (const uint32_t theirs = k == t ? kNone : m.g.Global(m.TeamAt(t) + 4847 + 2 + 5 * part.rule + uint32_t(k)); int(theirs) > 0 && m.Rule(k) >= theirs) linked = true;
  if (!part.teller && (linked || m.Get(kReason + uint32_t(t)) == kTimeOver)) return;
  g_owed[size_t(t)] = {points, part.score, part.teller, now};
}
void PayOwed(const Mission& m, uint32_t now) {
  for (int t = 0; t < m.Teams(); t++) {
    Owed& o = g_owed[size_t(t)];
    if (!o.points || now - o.since < 600) continue;  // the player's own console may still be adding them
    const uint32_t rose = m.Get(kTeamScore + uint32_t(t)) - o.had;
    if (int32_t(rose) >= 0 && rose < o.points) Earn(m, t, o.to, o.points - rose);
    o = {};
  }
}

// What a team is to bring or take can be destroyed on the way; its points are lost with it then.
void MindWrecks(const Mission& m, int t, Part& part) {
  for (const Thing& y : g_things[size_t(t)]) {
    if (y.what != Class::kVehicle || !y.entity || (y.kind != kDeliver && y.kind != kGet)) continue;
    if (std::find(part.wanted.begin(), part.wanted.end(), y.entity) != part.wanted.end()) continue;
    if (const auto free = std::find(part.wanted.begin(), part.wanted.end(), 0u); free != part.wanted.end()) *free = y.entity;
  }
  for (uint32_t car : part.wanted)
    if (car && !part.wrecked && m.g.Exists(car) && m.g.Dead(car)) {
      part.wrecked = true;
      REXLOG_INFO("[online] team {} has lost vehicle {:X}, wanted at rule {}", t, car, part.rule);
    }
}

// The player's team has done everything and has not failed, but points are missing: they must not lose
// the job by that. The other teams' points do not matter then: their last rule is still open (MayFinish).
// When what they had to bring is destroyed the points are missing rightly.
void SaveScore(const Mission& m) {
  constexpr uint32_t kCounted = 11967;  // what the host has added of everybody's points
  const int own = g_match.side[0];
  const Part& last = g_parts[size_t(own)];
  if (g_wasted[size_t(own)] || (last.wrecked && !last.teller)) return;
  if (!g_match.started || !m.TeamDone(own) || m.Flag(20 + own) || m.Lost() || int(m.Get(kTeamScore + uint32_t(own))) >= Need(m, own)) return;
  for (uint32_t p = 0; p <= g_match.bots.size(); p++)  // what came with the last rule, as the host does it
    if (const uint32_t has = m.Slot(p, Mission::kScore), counted = m.Get(kCounted + p); g_match.side[p] == own && int32_t(has - counted) > 0)
      m.Set(kTeamScore + uint32_t(own), m.Get(kTeamScore + uint32_t(own)) + has - counted), m.Set(kCounted + p, has);
  if (int(m.Get(kTeamScore + uint32_t(own))) >= Need(m, own)) return;
  if (last.works && !last.teller && !last.paid) {  // nobody has done it: what they came for is gone, with a car over a cliff
    g_wasted[size_t(own)] = true;
    REXLOG_INFO("[online] team {} has not done its last rule and is over: lost", own);
    return;
  }
  REXLOG_WARN("[online] HELPED: the player's team is through with {} points of {}", m.Get(kTeamScore + uint32_t(own)), Need(m, own));
  m.Set(kTeamScore + uint32_t(own), uint32_t(Need(m, own)));
}

// ---- time ---------------------------------------------------------------------------------------

// The clocks of the teams without the player run as they do for people, but a computer player who is
// slow must not lose the job for the player: shortly before its end such a team gets more time. When
// the team waits for the player it gets that once; then the job is lost, as it would be with people.
// Where the player's team has a clock of its own running, that one decides.
void MoreTime(const Mission& m, uint32_t now) {
  constexpr uint32_t kJobLimit = 12886, kJobClock = 12891, kShort = 10000, kMore = 45000;
  const uint32_t own = uint32_t(g_match.side[0]);
  const bool yours = m.Get(kJobLimit + own) && m.Get(kJobClock + 2 * own + 1);
  // In a heist the player's own clock depends on the crew as well: it gets more time too, but only twice.
  // With one of them at the wheel of what the team has to bring it is not the player who is slow: up to four times then.
  bool they_bring = false;
  for (uint32_t v = 0; v < 30 && m.Heist() && !they_bring; v++)
    if (const uint32_t car = m.Vehicle(v); car && m.g.Exists(car) && m.VehicleKind(v, int(own)) == kDeliver && AfterIt(m, v, int(own)))
      if (const uint32_t driver = m.g.Call(kGetPedInVehicleSeat, {car, kNone, 0})) they_bring = PlayerBehind(m.g, driver) > 0;
  if (Part& part = g_parts[own]; yours && m.Heist() && part.more_time < (they_bring ? 4 : 2) && !m.TeamDone(int(own)) && !m.Flag(20 + own)) {
    constexpr uint32_t kCushion = 180000;
    const uint32_t clock = kJobClock + 2 * own, limit = m.Get(kJobLimit + own);
    if (const int32_t gone = int32_t(now - m.Get(clock)); gone > 0 && uint32_t(gone) + kShort >= limit) {
      part.more_time++;
      m.Set(clock, now - limit + std::min(limit, kCushion));
      REXLOG_WARN("[online] HELPED: the player's team at rule {} gets {} s more for the job, the {}. time", m.Rule(int(own)), std::min(limit, kCushion) / 1000, part.more_time);
    }
  }
  // So does the clock of a single step, on which one of the crew may be the one who drives: twice for each step.
  if (const uint32_t rule = m.Rule(int(own)), b = m.TeamAt(int(own)); m.Heist() && rule < Mission::kRules && !m.TeamDone(int(own)) && !m.Flag(20 + own) && (m.g.Global(b + kFailsLate) >> rule & 1)) {
    constexpr uint32_t kCushion = 90000;
    Part& part = g_parts[own];
    if (part.timed_rule != rule) part.timed_rule = rule, part.rule_time = 0;
    const uint32_t clock = kRuleClock + 2 * own, limit = ClockMs(m.g.Global(b + kRuleLimit + rule));
    const int32_t gone = limit && m.Get(clock + 1) ? int32_t(now - m.Get(clock)) : 0;
    if (gone > 0 && uint32_t(gone) + kShort >= limit && part.rule_time < 2) {
      part.rule_time++;
      m.Set(clock, now - limit + std::min(limit, kCushion));
      REXLOG_WARN("[online] HELPED: the player's team gets {} s more for step {}, the {}. time", std::min(limit, kCushion) / 1000, rule, part.rule_time);
    }
  }
  for (int t = 0; t < m.Teams(); t++) {
    if (t == int(own) || m.TeamDone(t) || m.Flag(20 + t) || m.Rule(t) >= Mission::kRules) continue;
    Part& part = g_parts[size_t(t)];
    const auto look = [&](uint32_t clock, uint32_t limit, const char* what) {
      if (!limit || !m.Get(clock + 1)) return;
      const int32_t gone = int32_t(now - m.Get(clock));
      if (gone < 0 || uint32_t(gone) + kShort < limit) return;
      const bool with_you = WaitsForPlayer(m, t) && !yours;
      if (with_you && part.more_time) return;
      part.more_time++;
      m.Set(clock, now - limit + std::min(limit, kMore));
      if (part.more_time > 2 && part.more_time % 10) return;
      REXLOG_WARN("[online] HELPED: team {} at rule {} gets more time, {}, the {}. time{}", t, m.Rule(t), what, part.more_time, with_you ? "; it waits for the player, there will be no more" : "");
    };
    const uint32_t rule = m.Rule(t), b = m.TeamAt(t);
    if (m.g.Global(b + kFailsLate) >> rule & 1 && !LooksAfter(t)) look(kRuleClock + 2 * uint32_t(t), ClockMs(m.g.Global(b + kRuleLimit + rule)), "for the rule");
    look(kJobClock + 2 * uint32_t(t), m.Get(kJobLimit + uint32_t(t)), "for the job");
  }
}

// "Without alerting them": from the moment one of them has noticed something, the job gives the crew three seconds for the
// last of them. Four people can count to three together, a player and their bots can't: it waits as long as they are at it,
// but not for ever. The bots put silencers on for it.
void KeepsQuiet(const Mission& m, uint32_t now) {
  constexpr uint32_t kTimer = 10204 + 2186, kLongest = 45000, kWhileAfterThem = 90000, kForEach = 12000, kAtMost = 180000;
  constexpr uint32_t kGiveComponent = 0x82D57B90, kTakesComponent = 0x82D57ED0, kHasComponent = 0x82D57C80, kSelectedWeapon = 0x82D57A40;
  struct Alarm {
    uint32_t since = 0, began = 0;
    int witnesses = 0;
  };
  static std::array<Alarm, 4> s_alarms{};
  static uint32_t s_looked = 0;
  const Game& g = m.g;
  if (g_match.bots.empty()) return;
  for (int t = 0; t < std::min(4, m.Teams()); t++) {
    const uint32_t timer = kTimer + 2 * uint32_t(t);
    uint32_t& since = s_alarms[size_t(t)].since;
    if (!AlarmRuns(m, t)) { since = 0; continue; }
    Alarm& alarm = s_alarms[size_t(t)];
    if (!since || now < since) {
      since = alarm.began = std::max(now, 1u), alarm.witnesses = 0;
      REXLOG_WARN("[online] HELPED: team {} has been noticed at rule {} and gets up to {} s for the rest of them", t, m.Rule(t), kLongest / 1000);
    }
    // Whenever one of those is down there is a little more time for the others: not all of them see the crew at once.
    int witnesses = 0;
    for (uint32_t i = 0; i < std::min(60u, m.Get(kLists[size_t(Class::kPerson)].count)); i++)
      if (HasNoticed(m, t, i))
        if (const uint32_t ped = m.Thing(m.Get(kLists[size_t(Class::kPerson)].net + i)); ped && !g.Dead(ped)) witnesses++;
    if (witnesses < alarm.witnesses) since = std::min(now, since + kForEach * uint32_t(alarm.witnesses - witnesses));
    alarm.witnesses = witnesses;
    bool hunts = false;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++) hunts |= g_match.side[p] == t && AfterWitness(p);
    if (now - since < (hunts ? kWhileAfterThem : kLongest) && now - alarm.began < kAtMost) m.Set(timer, now);
  }
  if (now - s_looked < 2000) return;
  s_looked = now;
  const uint32_t people = std::min(60u, m.Get(kLists[size_t(Class::kPerson)].count));
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const int team = g_match.side[p];
    const uint32_t ped = g_match.bots[p - 1].ped;
    if (!ped || g.Dead(ped) || m.TeamDone(team) || m.Get(kTimer + 2 * uint32_t(team) + 1)) continue;
    const auto minds = [&](uint32_t i) {
      if (!Minds(m, team, i)) return false;
      const uint32_t person = m.Thing(m.Get(kLists[size_t(Class::kPerson)].net + i));
      return person && !g.Dead(person);
    };
    bool quiet = false;
    for (uint32_t i = 0; i < people && !quiet; i++) quiet = minds(i);
    if (!quiet) continue;
    const uint32_t weapon = g.Call(kSelectedWeapon, {ped});
    for (const uint32_t silencer : {0x837445AAu, 0xA73D4664u, 0xC304849Au, 0x65EA7EBBu, 0xE608B35Eu})
      if (g.Call(kTakesComponent, {weapon, silencer}) && !g.Call(kHasComponent, {ped, weapon, silencer})) {
        g.Call(kGiveComponent, {ped, weapon, silencer});
        REXLOG_INFO("[online] {} puts a silencer on {:X}", g_match.bots[p - 1].name, weapon);
      }
  }
}

// ---- going on -----------------------------------------------------------------------------------

void OtherTeams(const Mission& m, uint32_t now) {
  const int own = g_match.side[0];
  for (int t = 0; t < m.Teams(); t++) {
    Part& part = g_parts[size_t(t)];
    if (part.rule != m.Rule(t)) {
      if (part.rule != kNone) Settle(m, t, part, now);
      REXLOG_INFO("[online] team {} is at rule {} of {}{}", t, int(m.Rule(t)), RuleCount(m, t), part.since ? fmt::format(", after {:.0f} s", 0.001f * float(now - part.since)) : "");
      const Vec at = part.at;
      part = {};
      part.rule = m.Rule(t), part.since = part.moved_at = now, part.at = at, part.score = m.Get(kTeamScore + uint32_t(t));
      continue;
    }
    if (now - part.since < 700) continue;  // until the things of the new rule are known
    part.works |= EarnsPoints(m, t);
    MindWrecks(m, t, part);
    if (part.said || t == own || m.TeamDone(t) || !NothingToDo(m, t) || PhoneWaits(m, t) != kNone) continue;
    part.said = true;
    uint32_t left = 0;
    const Ends end = EndOf(m, t, now, left);
    const bool last = m.Rule(t) + 1 >= RuleCount(m, t);
    if (end == Ends::kByThem && !last) REXLOG_WARN("[online] team {} stands by at rule {}: {}", t, m.Rule(t), NameOf(end));
    else REXLOG_INFO("[online] team {} stands by at rule {} {}", t, m.Rule(t), last ? "until the player's team is through" : NameOf(end));
  }
  PayOwed(m, now);
  if (m.Teams() < 2 || m.TeamDone(own) || m.Rule(own) >= Mission::kRules) return;
  // Nobody runs ahead while the player watches a scene.
  constexpr uint32_t kShots = 6521, kScene = 6522;
  if (m.Get(kShots) || m.Get(kScene)) {
    for (Part& part : g_parts) part.since = part.moved_at = now;
    return;
  }
  const uint32_t waited = now - g_parts[size_t(own)].since;
  // They do their part with their own hands. Only when nobody has moved for two and a half minutes, so
  // that the player would wait for ever, does it count as done; that is a fault, and says so.
  const auto stuck = [&](int t) {
    Part& part = g_parts[size_t(t)];
    uint32_t left = 0;
    if (const Ends end = EndOf(m, t, now, left); end != Ends::kByThem) {  // the script sees to it
      const bool waits = end == Ends::kTime ? left > 0 : end == Ends::kScene || end == Ends::kMasks ? now - part.since < 240000 : true;
      if (waits) part.moved_at = now;
      else REXLOG_WARN("[online] SKIPPED: rule {} of team {} should have ended by now, {}", m.Rule(t), t, NameOf(end));
      return !waits;
    }
    const bool with_you = WaitsForPlayer(m, t);  // it is not their fault then
    const bool can = with_you || HasErrands(m, t) || PhoneWaits(m, t) != kNone || int(m.Get(14312)) >= 0 || StillOnTheWay(m, t);
    const bool gets_on = GetsOn(m, t, part, now);
    if (with_you && !gets_on) part.moved_at = now - 120000;
    const bool over = (!gets_on && !with_you) || (!can && now - part.since > 25000);
    if (over) REXLOG_WARN("[online] SKIPPED: rule {} of team {}, {}", m.Rule(t), t, can ? "they are stuck" : "nobody knows how to do it");
    return over;
  };
  for (int t = 0; t < m.Teams(); t++) {
    if (t == own || m.TeamDone(t) || m.Flag(20 + t)) continue;
    const uint32_t rule = m.Rule(t), rules = RuleCount(m, t);
    uint32_t needed = WaitsFor(m, own, t);
    if (needed == kNone || int(needed) < 0 || rule >= needed) needed = WantedAt(m, t);
    if (rule + 1 >= rules || needed == kNone || int(needed) < 0 || rule >= needed) continue;
    // Something of theirs may in turn wait for a third team: that one is seen to first.
    bool blocked = false;
    const int bringer = Bringer(m, t);
    for (int k = 0; k < m.Teams(); k++) {
      if (k == t || k == own || m.TeamDone(k)) continue;
      const uint32_t theirs = WaitsFor(m, t, k);
      if (k != bringer && !(int(theirs) > 0 && m.Rule(k) < theirs)) continue;
      if (m.Rule(k) + 1 >= RuleCount(m, k)) continue;
      blocked = true;
      if (waited > 10000 && stuck(k)) PassRule(m, k, now);
    }
    if (!blocked && waited > 10000 && stuck(t)) PassRule(m, t, now);
  }
}

// ---- places the whole team has to be in ---------------------------------------------------------

struct Late {
  uint32_t place = kNone, since = 0;
  bool said = false;
};
std::array<Late, kMaxPlayers> g_late_in, g_late_out;
constexpr uint32_t kPlaceIn = 3, kPlaceAll = 4, kPlaceOut = 5;

// True when somebody does not manage it for so long; then it counts for them, and the log says so.
bool TooLate(Late& late, uint32_t player, uint32_t place, const char* what, uint32_t now) {
  if (late.place != place) late = {place, now};
  if (now - late.since < 45000) return false;
  if (!late.said) REXLOG_WARN("[online] {} HELPED: counts as {} place {} without it", g_match.bots[player - 1].name, what, place);
  return late.said = true;
}

// Where those on the player's team really are: in the place the player is in, or still inside one that
// has to be left. The host waits for them as it does for people.
void PlacesOf(const Mission& m, uint32_t player, uint32_t now) {
  const Bot& bot = g_match.bots[player - 1];
  const auto& all = g_things[size_t(g_match.side[player])];
  const uint32_t yours = m.Slot(0, kPlaceAll) != kNone ? m.Slot(0, kPlaceAll) : m.Slot(0, kPlaceIn);
  const bool alive = bot.ped && !m.g.Dead(bot.ped);
  const Vec at = alive ? m.g.Coords(bot.ped) : Vec{};
  uint32_t in = kNone, out = kNone;
  bool wanted = false;
  for (const Thing& t : all) {
    if (t.what != Class::kPlace) continue;
    const float radius = std::max(2.0f, t.radius);
    if (t.kind == kLeave) {
      if (alive && FromTheMiddle(at, t.at) < radius) out = t.which;
      continue;
    }
    wanted |= t.which == yours;
    if (alive && Distance(at, t.at) < radius + 3.0f && (in == kNone || t.which == yours)) in = t.which;
  }
  if (!wanted || in == yours) g_late_in[player] = {};
  else if (TooLate(g_late_in[player], player, yours, "being in", now)) in = yours;
  if (out == kNone || m.Slot(0, kPlaceOut) != kNone) g_late_out[player] = {};
  else if (TooLate(g_late_out[player], player, out, "out of", now)) out = kNone;
  m.Slot(player, kPlaceIn, in), m.Slot(player, kPlaceAll, in), m.Slot(player, kPlaceOut, out);
}

// A place for the whole team or for everybody (2), and the player stands in it: they step in as well.
// True while they do.
bool StepsIn(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  const int own = g_match.side[0];
  const uint32_t yours = m.Slot(0, kPlaceAll);
  const Bot& bot = g_match.bots[player - 1];
  if (yours == kNone || g_you.vehicle || g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return false;
  for (const Thing& t : g_things[size_t(own)]) {
    if (t.what != Class::kPlace || t.which != yours || t.kind == kLeave) continue;
    if (const uint32_t who = m.g.Global(InFile(t) + 68 + uint32_t(own)); !who || (who != 2 && g_match.side[player] != own)) continue;
    const float radius = std::max(2.0f, t.radius), away = Distance(g.Coords(bot.ped), t.at);
    if (away < radius || away > radius + 60.0f) return false;
    Reach(m, player, t.at, radius * 0.7f, now);
    return true;
  }
  return false;
}

// Who leads a heist and what they take of it: the player, all; see HeistMoney.
void LeadHeist(const Mission& m) {
  if (!m.Heist()) return;
  constexpr uint32_t kLeads = 1u << 20;
  m.g.SetGlobal(2402638, 1), m.g.SetGlobal(2402659, 100);
  m.Slot(0, Mission::kBits, m.Slot(0, Mission::kBits) | kLeads);
}

}  // namespace

// Some rules have an area that a player who has been in it may not leave: two of them at most, round.
bool InBounds(const Mission& m, int team, const Vec& at) {
  constexpr uint32_t kAreas[2] = {372, 764}, kMustStay[2] = {1618, 1624}, kStride = 23, kRadius = 9;
  const uint32_t rule = m.Rule(team), about = m.TeamAt(team);
  if (rule >= Mission::kRules) return true;
  for (size_t i = 0; i < 2; i++) {
    const uint32_t area = about + kAreas[i] + kStride * rule;
    const float radius = m.g.GlobalFloat(area + kRadius);
    if (radius > 0.0f && m.g.Global(about + kMustStay[i]) >> rule & 1 && Distance(m.g.GlobalVec(area), at) > radius - 3.0f) return false;
  }
  return true;
}

// Where someone has walked themselves, the last places: from there they get on, and never sit in a fenced
// yard or on a roof nobody can leave. After a start somewhere else that is sure again once they are far from it.
struct Trail {
  std::array<Vec, 14> at;
  uint32_t many = 0, looked_at = 0;
  Vec began;
  bool sure = true;
};
std::array<Trail, kMaxPlayers> g_trails;

void Tread(const Mission& m, uint32_t player, uint32_t now) {
  Trail& t = g_trails[player];
  const Bot& bot = g_match.bots[player - 1];
  if (now - t.looked_at < 700) return;
  t.looked_at = now;
  if (!bot.ped || m.g.Dead(bot.ped) || m.g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || m.g.Call(kGetInteriorFromEntity, {bot.ped})) return;
  const Vec at = m.g.Coords(bot.ped);
  if (!t.sure && Distance2D(at, t.began) < 90.0f) return;
  t.sure = true;
  if ((t.many && Distance(at, t.at[(t.many - 1) % t.at.size()]) < 9.0f) || AsFloat(m.g.Call(kGetHeightAboveGround, {bot.ped})) > 1.4f) return;
  t.at[t.many++ % t.at.size()] = at;
}

bool OnOwnTrail(const Mission& m, uint32_t player, const Vec& fell, Vec& at) {
  const Trail& t = g_trails[player];
  float best = 130.0f;
  bool found = false;
  for (uint32_t i = 0; i < std::min<uint32_t>(t.many, uint32_t(t.at.size())); i++) {
    const float away = Distance(t.at[i], fell);
    if (away < 14.0f || away >= best || !InBounds(m, g_match.side[player], t.at[i]) || (Distance(t.at[i], g_match.viewer) < 150.0f && m.g.OnScreen(t.at[i], 1.0f))) continue;
    best = away, at = t.at[i], found = true;
  }
  return found;
}

// Where someone who fell comes back: near the player, or where they were when they have a part of their
// own; but not before the player's eyes, nor where nobody may go just now.
bool PlaceNear(const Mission& m, uint32_t player, Vec& at, bool& sure) {
  constexpr uint32_t kGetInteriorFromCollision = 0x82C85578;
  const Vec fell = g_match.bots[player - 1].fell_at;
  // One of the player's own team as well, when what they have to do lies there and the player is far from it.
  const auto works_there = [&] {
    const auto& all = g_things[size_t(g_match.side[0])];
    return std::any_of(all.begin(), all.end(), [&](const Thing& t) { return !IsClock(m, t) && Distance(t.at, fell) < 250.0f && Distance(t.at, g_you.at) > 250.0f; });
  };
  const bool own_part = (fell.x || fell.y) && Distance(fell, g_you.at) > 80.0f && (g_match.side[player] != g_match.side[0] || works_there());
  // On board of a ship, with the player in a boat beside it or still on the way: there again, not in the sea and not on the shore.
  const bool aboard = !own_part && fell.z > 1.5f && (g_you.high || g_you.afloat) && Distance(fell, g_you.at) < 600.0f && m.g.Call(kGetWaterHeight, {F(fell.x), F(fell.y), F(fell.z + 20.0f), m.g.Scratch()});
  const Vec around = own_part || aboard ? fell : g_you.high ? g_you.stood : g_you.at;
  const int team = g_match.side[player];
  // Where nobody may leave, close by: from farther off the way back may lead round a house and out of it.
  const bool bounded = !InBounds(m, team, around + Vec{130.0f, 0, 0}) || !InBounds(m, team, around - Vec{130.0f, 0, 0});
  const bool outside = !m.g.Call(kGetInteriorFromEntity, {own_part || aboard ? g_match.bots[player - 1].ped : g_you.ped});
  if ((own_part || aboard) && outside && OnOwnTrail(m, player, fell, at)) return sure = true;
  const auto indoors = [&](const Vec& p) { return m.g.Call(kGetInteriorFromCollision, {F(p.x), F(p.y), F(p.z + 0.6f)}) != 0; };
  Vec pen;
  bool penned = false;
  for (int i = bounded ? 4 : 0; i < 12; i++) {
    if (!(i < 4 ? HiddenPlace(m.g, around, 25, 60, at) : HiddenPlace(m.g, around, 5, 30, at)) || !InBounds(m, team, at)) continue;
    // Not on the other side of the wall when they are in a building: the way in from there can be a long one.
    // Nor on another floor, from which a locked door or a lift may be the only way.
    if (!outside && (!indoors(at) || std::fabs(at.z - around.z) > 3.5f)) continue;
    if (!outside || !Penned(m.g, at)) return true;
    if (!penned) pen = at, penned = true;  // behind a fence there may be no way out of
  }
  if (penned) {
    // The one they come back to stands in such a corner themselves: where they went before, or where they fell, is better.
    if (OnOwnTrail(m, player, fell, at) && !Penned(m.g, at)) return sure = true;
    if ((fell.x || fell.y) && InBounds(m, team, fell) && !Penned(m.g, fell)) return at = fell, true;
    return at = pen, true;
  }
  if (!outside && (fell.x || fell.y) && Distance(fell, around) < 60.0f && !m.g.OnScreen(fell, 1.2f) && InBounds(m, team, fell) && indoors(fell)) return at = fell, true;
  at = InBounds(m, team, around) || !(fell.x || fell.y) ? around : fell;
  return true;
}
bool CoopPlace(const Mission& m, uint32_t player, Vec& at) {
  Trail& t = g_trails[player];
  t.sure = false;
  const bool found = PlaceNear(m, player, at, t.sure);
  t.began = at;
  return found;
}

// The body stays where it is, for the game to clear away.
void CoopLetLie(const Game& g, Bot& bot) {
  wr(g.base, g.Scratch(), bot.ped);
  g.Call(kSetEntityAsNoLongerNeeded, {g.Scratch()});
  bot.ped = 0;
}

static bool g_spares_again = false;
void SparesAgain() { g_spares_again = true; }

static std::array<uint32_t, 32> g_tipped_at{};  // when a vehicle of the job has been set up again last

// What the crew has come to take is not shot to pieces before anybody sits in it: their own bullets and those of the
// guards round it would all end in it, and the job with that.
// Nor may it lie there on its side: the job sets fire to what lies like that for twenty seconds, and a parked bike does as
// soon as somebody gets on the one next to it.
void SparesCars(const Mission& m, uint32_t now) {
  constexpr uint32_t kSetEntityProofs = 0x82C9C1A8, kIsEntityUpright = 0x82C9BA68, kResetVehicleStuckTimer = 0x82D50B60;
  static std::array<uint32_t, 32> s_spared{}, s_fell_at{};
  static std::array<bool, 32> s_held{}, s_rubs{};
  const Game& g = m.g;
  const bool again = std::exchange(g_spares_again, false);
  for (uint32_t v = 0; v < s_spared.size(); v++) {
    const uint32_t handle = m.Vehicle(v);
    if (!handle || !g.Exists(handle)) { s_spared[v] = 0, s_held[v] = s_rubs[v] = false; continue; }
    const uint32_t wheel = g.Call(kGetPedInVehicleSeat, {handle, uint32_t(-1)}), driver = wheel && g.Dead(wheel) ? 0 : wheel;
    // Somebody of the crew beside the empty wheel, at a gun mostly, does not get it out of there either.
    const uint32_t beside = driver ? 0 : g.Call(kGetPedInVehicleSeat, {handle, 0});
    bool cares = false;  // somebody they are to bring still sits in it, or stands right beside, and the crew is out of it
    for (uint32_t p = 1; p <= g_match.bots.size() && !cares; p++)
      if (const uint32_t led = LedBy(g, p); led && (!driver || driver == led)) cares = Distance(g.Coords(led), g.Coords(handle)) < 12.0f;
    const bool empty = cares || (!driver && (!beside || PlayerBehind(g, beside) >= 0));
    // One of the crew who waits at the wheel for the others can't get out of the way (the boat under the bridge).
    const bool waits = driver && PlayerBehind(g, driver) > 0 && AsFloat(g.Call(kGetEntitySpeed, {handle})) < 2.5f && (!Flies(g, handle) || AsFloat(g.Call(kGetHeightAboveGround, {handle})) < 4.0f);
    bool wanted = false;
    for (int team = 0; (empty || waits) && team < 4; team++) wanted |= AfterIt(m, v, team);
    wanted |= cares || (empty && MustLast(m, handle));  // nor before its turn comes: the tanker in the middle of the fight for the farm
    // Somebody has to destroy it now: then it is like any other.
    bool target = false;
    for (int team = 0; team < m.Teams(); team++) target |= !m.TeamDone(team) && m.VehicleKind(v, team) == kDestroy;
    if (target) wanted = false;
    // With a bot at the wheel it lies there just as well, a bus with the whole crew in it: from inside nobody gets it up.
    const bool lies = !g.Call(kIsEntityUpright, {handle, F(50.0f)}) && ((wanted && empty) || (driver && PlayerBehind(g, driver) > 0 && !Flies(g, handle) && AsFloat(g.Call(kGetEntitySpeed, {handle})) < 1.5f));
    if (!lies) s_fell_at[v] = 0;
    else if (!s_fell_at[v]) s_fell_at[v] = std::max(now, 1u);
    else if (now - s_fell_at[v] > 2500) {
      const Vec at = g.Coords(handle);
      const uint32_t heading = g.Call(kGetEntityHeading, {handle});
      g.Call(kSetEntityCoords, {handle, F(at.x), F(at.y), F(at.z + 0.6f), 1, 0, 0, 1});  // off the ground it lies on: turned where it is, it would stand in it
      g.Call(kSetEntityRotation, {handle, F(0), F(0), heading, 2, 1});
      g.Call(kSetVehicleOnGroundProperly, {handle});
      for (uint32_t how = 0; how < 4; how++) g.Call(kResetVehicleStuckTimer, {handle, how});
      if (empty) REXLOG_INFO("[online] vehicle {} had tipped over and is set up again", v);
      else REXLOG_WARN("[online] {} HELPED: vehicle {} had tipped over under them and is set up again", g_match.bots[size_t(PlayerBehind(g, driver)) - 1].name, v);
      s_fell_at[v] = 0, g_tipped_at[v] = std::max(now, 1u);
    }
    // The job sets fire to what has stood wedged in for some seconds, which is there for a player who gives up. The crew frees
    // it, see RoadTo, and what stands empty waits for its turn. Nor is what they are still after lost with those who drive it
    // now: the prison bus gets stuck where it is brought to.
    bool after = false;
    for (int team = 0; driver && PlayerBehind(g, driver) < 0 && !target && team < 4; team++) after |= AfterIt(m, v, team);
    static std::array<uint32_t, 32> s_freed_at{};
    if (now - s_freed_at[v] > 1500 && ((driver && PlayerBehind(g, driver) > 0) || (empty && wanted) || after)) {
      s_freed_at[v] = now;
      for (uint32_t how = 0; how < 4; how++) g.Call(kResetVehicleStuckTimer, {handle, how});
    }
    // Nor blown up under those who sit in it and wait, or who fly what the job is lost with: nobody dodges a missile there.
    // The same for one of the job's own people at the controls whom it is lost with: the game lets him run into a mast.
    const bool pilots = driver && PlayerBehind(g, driver) < 0 && Flies(g, handle) && MustLive(m, driver, 0);
    wanted |= pilots;
    // Without anybody at the wheel it takes every rocket that is meant for those around it. And a bot drives straight on
    // before a helicopter that fires rockets, where a player would swerve: what the job is lost with is not lost in two hits.
    const bool rolls = Cushioned(handle), held = rolls || (wanted && (waits || empty)) || (cares && !target) || pilots || (driver && !target && PlayerBehind(g, driver) > 0 && MustLast(m, handle));
    // Wedged in between a wall and a pile of logs it rubs itself to pieces under a bot in seconds: a player would see that.
    const bool rubs = rolls || (driver && PlayerBehind(g, driver) > 0 && !Flies(g, handle) && MustLast(m, handle));
    if (!again && wanted == (s_spared[v] == handle) && held == s_held[v] && rubs == s_rubs[v]) continue;
    g.Call(kSetEntityProofs, {handle, wanted, held, held, wanted || rubs, 0, 0, 0, 0});  // nor pushed to pieces, by a trailer's truck or the next car of their own
    s_spared[v] = wanted ? handle : 0, s_held[v] = held, s_rubs[v] = rubs;
  }
}

// The game's own drivers now and then miss a bend. What the job is about does not lie down there then, on the slope or in the
// lake, until it is lost: with a bot at the wheel it is set back to where it left the road, before everybody's eyes, too.
void CatchesFalls(const Mission& m, uint32_t now) {
  constexpr uint32_t kGetSubmergedLevel = 0x82C9B8F8, kSetVehicleUndriveable = 0x82D4FD80;
  struct Way {
    uint32_t handle = 0, at = 0, asked = 0, fell = 0, stands = 0, top_at = 0;
    Vec road;
    float along = 0, top = 0;  // top: how high they were a moment ago
    Vec put;
    uint32_t put_at = 0, times = 0;  // where they have been set back last, and how often there
    std::array<Vec, 3> firm;         // where it stood on its wheels, now and a little earlier
    std::array<float, 3> facing{};
    uint32_t firm_at = 0, seen_at = 0, over_at = 0;
    float seen_z = 0;
  };
  // Over the edge of a ship or a quay with a bot at the wheel: the job is lost the moment it goes under, so it is caught in
  // the air. Back to where it stood a moment ago; over it once more, and it goes to the nearest road.
  const auto Overboard = [](const Game& g, Way& w, Bot& bot, uint32_t v, uint32_t handle, uint32_t now) {
    constexpr uint32_t kIsVehicleOnAllWheels = 0x82D50260, kSetEntityVelocity = 0x82C9C2A0;
    const Vec at = g.Coords(handle);
    const uint32_t since = now - w.seen_at;
    if (w.seen_at && !since) return false;
    const float falls = w.seen_at && since < 1000 ? (w.seen_z - at.z) * 1000.0f / float(since) : 0.0f;
    w.seen_z = at.z, w.seen_at = std::max(now, 1u);
    if (falls < 5.0f) {
      if (falls < 2.0f && now - w.firm_at > 1200 && g.Call(kIsVehicleOnAllWheels, {handle})) {
        w.firm = {at, w.firm[0], w.firm[1]}, w.facing = {AsFloat(g.Call(kGetEntityHeading, {handle})), w.facing[0], w.facing[1]};
        w.firm_at = std::max(now, 1u);
      }
      return false;
    }
    if (Flies(g, handle) || g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {handle})}) || TrailerOf(g, handle)) return false;
    const uint32_t out = g.Scratch();
    if (!g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(at.z + 20.0f), out})) return false;
    const float surface = AsFloat(rd(g.base, out));
    if (at.z - surface > 40.0f || at.z < surface - 3.0f || (g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z), out}) && AsFloat(rd(g.base, out)) > surface - 1.0f)) return false;  // onto dry ground
    Vec back = w.firm[2];
    float turn = w.facing[2];
    const bool again = w.over_at && now - w.over_at < 120000;
    if (again || Distance2D(back, {}) < 1.0f || Distance2D(back, at) > 150.0f) {
      if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, 1, F(3.0f), 0})) return false;
      back = {AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))}, turn = AsFloat(rd(g.base, out + 12));
      if (Distance2D(back, at) > 250.0f) return false;
    }
    w.over_at = std::max(now, 1u), w.seen_at = 0, w.fell = w.stands = 0;
    g.Call(kSetEntityCoords, {handle, F(back.x), F(back.y), F(back.z + 0.3f), 1, 0, 0, 1});
    g.Call(kSetEntityHeading, {handle, F(turn)});
    g.Call(kSetEntityVelocity, {handle, 0, 0, 0});
    g.Call(kSetVehicleOnGroundProperly, {handle});
    g.Call(kSetVehicleEngineOn, {handle, 1, 1});
    bot.doing = Doing::kNothing, bot.detour = 0, bot.looked_at = now, bot.was_at = back, bot.backing_until = 0;
    REXLOG_WARN("[online] {} HELPED: vehicle {} goes over the edge above the water at {:.0f} {:.0f} and is set {}, {:.0f} m", bot.name, v, at.x, at.y, again ? "on the nearest road" : "back", Distance(back, at));
    return true;
  };
  static std::array<Way, 32 + kMaxPlayers> ways{};  // the job's, and what each of the crew came in
  const Game& g = m.g;
  const uint32_t you_ride = g.Call(kGetVehiclePedIsIn, {PedOf(g, 0), 0});
  for (uint32_t v = 0; v < ways.size(); v++) {
    uint32_t handle = v < 32 ? m.Vehicle(v) : 0;
    if (v >= 32 && v - 32 < g_match.bots.size())
      if (const uint32_t ped = g_match.bots[v - 32].ped; ped && !g.Dead(ped)) handle = g.Call(kGetVehiclePedIsIn, {ped, 0});
    if (v >= 32 && handle && (JobVehicle(m, handle) != kNone || g.Call(kGetPedInVehicleSeat, {handle, kNone, 0}) != g_match.bots[v - 32].ped)) handle = 0;
    Way& w = ways[v];
    if (!handle || !g.Exists(handle) || g.Dead(handle)) { w = {}; continue; }
    if (w.handle != handle) w = {handle};
    const uint32_t driver = g.Call(kGetPedInVehicleSeat, {handle, kNone, 0});
    const int who = driver ? PlayerBehind(g, driver) : 0;
    if (who > 0 && Overboard(g, w, g_match.bots[size_t(who) - 1], v, handle, now)) continue;
    if (now - w.asked < 300) continue;
    w.asked = now;
    if (Flies(g, handle) || g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {handle})})) continue;
    const Vec at = g.Coords(handle);
    const uint32_t out = g.Scratch();
    if (g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, 1, F(3.0f), 0})) {
      const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
      if (Distance2D(node, at) < 9.0f && std::fabs(node.z - at.z) < 3.0f) {
        const float along = AsFloat(rd(g.base, out + 12)), heading = AsFloat(g.Call(kGetEntityHeading, {handle}));
        w.road = node, w.along = std::fabs(std::remainder(along - heading, 360.0f)) < 90.0f ? along : along + 180.0f;
        w.at = std::max(now, 1u), w.fell = w.stands = 0, w.top = at.z, w.top_at = now;
        continue;
      }
    }
    if (at.z > w.top || now - w.top_at > 20000) w.top = at.z, w.top_at = now;
    // The player, or somebody else at the wheel: theirs to get out of it. Whoever has brought it here did so by road, though.
    if (driver && who <= 0) { w.fell = w.stands = 0; continue; }
    if (!w.at || Distance2D(w.road, at) > 250.0f) continue;
    const float down = w.road.z - at.z;
    // Faster than any road leads down, or rolled over on the way, or down there for long and not where they want to go.
    const bool rolled = v < g_tipped_at.size() && g_tipped_at[v] && int32_t(g_tipped_at[v] - w.at) > 0;
    const bool lost = who > 0 && now - w.at > 45000 && Distance2D(g_match.bots[size_t(who) - 1].asked, at) > 60.0f;
    if (!w.fell && down > 5.0f && (w.top - at.z > 7.0f || rolled || lost)) w.fell = std::max(now, 1u);
    const bool sinks = AsFloat(g.Call(kGetSubmergedLevel, {handle})) > 0.5f;
    if (!w.fell && !sinks) continue;
    bool target = false;  // somebody has to destroy it: let it lie
    for (int team = 0; v < 32 && team < m.Teams(); team++) target |= !m.TeamDone(team) && m.VehicleKind(v, team) == kDestroy;
    const bool again = w.times && now - w.put_at < 180000 && Distance(w.put, w.road) < 15.0f;
    if (target || (again && w.times >= 3)) continue;
    if (AsFloat(g.Call(kGetEntitySpeed, {handle})) > 2.0f) w.stands = 0;
    else if (!w.stands) w.stands = std::max(now, 1u);
    if (!sinks && (!w.stands || now - w.stands < 2500)) continue;
    // Their own one, and the player looks at it from outside: they get out of it by themselves, then.
    if (v >= 32 && handle != you_ride && g.OnScreen(at, 4.0f) && Distance(at, g_match.viewer) < 200.0f) continue;
    w.times = again ? w.times + 1 : 1, w.put = w.road, w.put_at = now;
    const uint32_t trailer = TrailerOf(g, handle);
    const float turn = w.along / 57.29578f;
    g.Call(kSetEntityCoords, {handle, F(w.road.x), F(w.road.y), F(w.road.z + 0.5f), 1, 0, 0, 1});
    g.Call(kSetEntityHeading, {handle, F(w.along)});
    if (trailer) {
      g.Call(kSetEntityCoords, {trailer, F(w.road.x + std::sin(turn) * kHitched), F(w.road.y - std::cos(turn) * kHitched), F(w.road.z + 0.8f), 1, 0, 0, 1});
      g.Call(kSetEntityHeading, {trailer, F(w.along)});
      HitchUp(g, handle, trailer, 20.0f);
    }
    g.Call(kSetVehicleOnGroundProperly, {handle});
    g.Call(kSetVehicleForwardSpeed, {handle, F(0)});
    g.Call(kSetVehicleUndriveable, {handle, 0});
    g.Call(kSetVehicleEngineOn, {handle, 1, 1});
    if (who > 0) {
      Bot& bot = g_match.bots[size_t(who) - 1];
      bot.doing = Doing::kNothing, bot.detour = 0, bot.looked_at = now, bot.was_at = w.road, bot.backing_until = 0;
    }
    REXLOG_WARN("[online] {} HELPED: vehicle {} {}, {:.0f} m down, and is set back on the road, {:.0f} m", who > 0 ? g_match.bots[size_t(who) - 1].name : "The crew", v,
                sinks ? "went into the water" : "fell off the road", down, Distance(w.road, at));
    w.fell = w.stands = 0, w.at = std::max(now, 1u);
  }
}

// A player ducks away under fire, or stops to clear the road. A bot drives on through it: what the job has them bring
// takes a good third of what hits it as long as one of them has the wheel, and its engine and tyres last with it.
void LastsOnTheRoad(const Mission& m) {
  constexpr uint32_t kTyresCanBurst = 0x82D4EFC0, kGetEngine = 0x82D50A18, kSetEngine = 0x82D50A58, kGetTank = 0x82D50A68, kSetTank = 0x82D50AA8;
  struct Car {
    uint32_t handle = 0;
    int health = 0;
    bool ours = false, had = false;
  };
  static std::array<Car, 32> cars{};
  const Game& g = m.g;
  for (uint32_t v = 0; v < cars.size(); v++) {
    const uint32_t handle = m.Vehicle(v);
    Car& c = cars[v];
    if (!handle || !g.Exists(handle) || g.Dead(handle) || (Flies(g, handle) && !MustLast(m, handle))) { c = {}; continue; }  // what the job is lost with, in the air as well
    const uint32_t driver = g.Call(kGetPedInVehicleSeat, {handle, kNone, 0});
    const bool ours = driver && PlayerBehind(g, driver) > 0;
    // Their truck, which the crew is about to take: a player shoots at whoever drives it, not at the tank.
    bool hunted = false;
    if (driver && PlayerBehind(g, driver) < 0 && MustLast(m, handle))
      for (int team = 0; team < 4; team++) hunted |= AfterIt(m, v, team);
    int health = int(g.Call(kGetEntityHealth, {handle}));
    if (c.handle != handle) c = {handle, health, false};
    if (ours != c.ours) g.Call(kTyresCanBurst, {handle, !ours}), c.ours = ours;
    // Nor does it burn out behind them when they get out of it.
    if (ours) c.had = true;
    else if (driver) c.had = false;
    if ((ours || hunted || (c.had && MustLast(m, handle))) && health > 0) {
      if (health < c.health) health = std::max(health, c.health - std::max(1, (c.health - health) * 2 / 5)), g.Call(kSetEntityHealth, {handle, uint32_t(health)});
      const float least = 350.0f + std::min(650.0f, 0.65f * float(health));
      if (AsFloat(g.Call(kGetEngine, {handle})) < least) g.Call(kSetEngine, {handle, F(least)});
      if (AsFloat(g.Call(kGetTank, {handle})) < least) g.Call(kSetTank, {handle, F(least)});
    }
    c.health = health;
  }
}

// For tests: what an entity has been hurt with so far.
std::string HurtBy(const Game& g, uint32_t entity) {
  std::string by;
  for (const char* const name : {"WEAPON_EXPLOSION", "WEAPON_RAMMED_BY_CAR", "WEAPON_RUN_OVER_BY_CAR", "WEAPON_FALL", "WEAPON_HELI_CRASH", "WEAPON_DROWNING", "WEAPON_DROWNING_IN_VEHICLE", "WEAPON_FIRE", "WEAPON_RPG", "WEAPON_GRENADELAUNCHER", "WEAPON_STICKYBOMB", "WEAPON_MINIGUN", "WEAPON_CARBINERIFLE", "WEAPON_PISTOL", "WEAPON_COMBATPISTOL", "WEAPON_APPISTOL", "WEAPON_MICROSMG", "WEAPON_SMG", "WEAPON_ADVANCEDRIFLE",
                                 "WEAPON_MG", "WEAPON_COMBATMG", "WEAPON_PUMPSHOTGUN", "WEAPON_ASSAULTSHOTGUN", "WEAPON_SNIPERRIFLE", "WEAPON_HEAVYSNIPER",
                                 "WEAPON_ASSAULTRIFLE", "VEHICLE_WEAPON_PLAYER_LAZER", "VEHICLE_WEAPON_PLAYER_BUZZARD", "VEHICLE_WEAPON_SPACE_ROCKET"})
    if (g.Call(0x82D57720 /* HAS_ENTITY_BEEN_DAMAGED_BY_WEAPON */, {entity, Joaat(name), 0})) by += std::string(" ") + name;
  return by;
}

// For tests: what the job's vehicles go through, and what of.
void WatchCars(const Mission& m) {
  struct Car {
    uint32_t handle = 0;
    float body = 0, engine = 0, tank = 0;
    bool drives = true;
  };
  static std::array<Car, 32> cars{};
  const Game& g = m.g;
  for (uint32_t v = 0; v < cars.size(); v++) {
    const uint32_t handle = m.Vehicle(v);
    Car& c = cars[v];
    if (!handle || !g.Exists(handle)) { c = {}; continue; }
    const float body = float(int32_t(g.Call(kGetEntityHealth, {handle}))), engine = AsFloat(g.Call(0x82D50A18, {handle})), tank = AsFloat(g.Call(0x82D50A68, {handle}));
    const bool drives = g.Call(kIsVehicleDriveable, {handle, 0});
    if (c.handle != handle) c = {handle, body, engine, tank, drives};
    if (engine > c.engine - 120 && tank > c.tank - 120 && drives == c.drives) continue;
    const Vec at = g.Coords(handle);
    const std::string by = HurtBy(g, handle);
    REXLOG_INFO("[online] vehicle {} at {:.0f} {:.0f} {:.0f}: body {:.0f} to {:.0f}, engine {:.0f} to {:.0f}, tank {:.0f} to {:.0f}, {}, speed {:.0f}, hit by{}", v, at.x, at.y, at.z, c.body, body, c.engine, engine, c.tank, tank,
                drives ? "drives" : "DOES NOT DRIVE", AsFloat(g.Call(kGetEntitySpeed, {handle})), by.empty() ? " nothing known" : by);
    c = {handle, body, engine, tank, drives};
  }
}

// For tests: everybody has to go where they are needed. Whoever is suddenly far from where they were a moment ago
// has been put there, by the game, by its script or by mistake of ours, and that is written down.
void NoteJumps(const Game& g, uint32_t now) {
  constexpr uint32_t kIsCutscenePlaying = 0x82C78AA0, kIsScreenFadedIn = 0x82C766B0;
  struct Was {
    uint32_t ped = 0, when = 0;
    Vec at;
  };
  static std::array<Was, kMaxPlayers> was;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const Bot& bot = g_match.bots[p - 1];
    Was& w = was[p];
    if (!bot.ped || bot.lifeless || !g.Exists(bot.ped) || g.Dead(bot.ped)) {
      w.ped = 0;
      continue;
    }
    const Vec at = g.Coords(bot.ped);
    const uint32_t gone = now - w.when;
    if (w.ped == bot.ped && gone < 3000 && Distance(at, w.at) > 30.0f + 0.13f * float(gone)) {
      const bool scene = g.Call(kIsCutscenePlaying, {}) || !g.Call(kIsScreenFadedIn, {});
      if (scene) REXLOG_INFO("[online] {} is moved {:.0f} m by a scene, to {:.0f} {:.0f} {:.0f}", bot.name, Distance(at, w.at), at.x, at.y, at.z);
      else REXLOG_WARN("[online] {} JUMPED {:.0f} m at once, from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f}, doing {}, in {:X}", bot.name, Distance(at, w.at), w.at.x, w.at.y, w.at.z, at.x, at.y, at.z, int(bot.doing),
                       g.Call(kGetVehiclePedIsIn, {bot.ped, 0}));
    }
    w = {bot.ped, now, at};
  }
}

// Off a ladder, or pushed over the edge beside it by the mate who comes after: a player gets hold of the rungs again, or
// lands on his feet more often than not. They come down as fast as one slides, and live.
void BreaksFalls(const Game& g, uint32_t now) {
  constexpr uint32_t kIsPedFalling = 0x82D0CBC8, kSetEntityVelocity = 0x82C9C2A0, kParachuteState = 0x82D0CD48;
  constexpr float kSlides = -5.0f, kDeepest = 32.0f;
  struct Fall {
    float z = 0;
    uint32_t seen = 0, told = 0, spared = 0, until = 0;  // who can't be hurt just now: the game counts the height, however slow they are at the end
  };
  static std::array<Fall, kMaxPlayers> falls;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const Bot& bot = g_match.bots[p - 1];
    Fall& f = falls[p];
    if (f.spared && (f.spared != bot.ped || int32_t(now - f.until) > 0)) {
      if (g.Exists(f.spared)) g.Call(kSetEntityInvincible, {f.spared, 0});
      f.spared = 0;
    }
    if (!bot.ped || bot.lifeless || !g.Exists(bot.ped) || g.Dead(bot.ped) || !g.Call(kIsPedFalling, {bot.ped})) { f.seen = 0; continue; }
    const float z = g.Coords(bot.ped).z;
    const uint32_t since = now - f.seen;
    const float speed = f.seen && since ? (z - f.z) * 1000.0f / float(since) : 0.0f;
    if (!f.seen || since) f.z = z, f.seen = std::max(now, 1u);
    if (speed > kSlides - 1.0f || int(g.Call(kParachuteState, {bot.ped})) >= 0 || AsFloat(g.Call(kGetHeightAboveGround, {bot.ped})) > kDeepest) continue;
    g.Call(kSetEntityVelocity, {bot.ped, 0, 0, F(kSlides)});
    if (!f.spared) g.Call(kSetEntityInvincible, {bot.ped, 1}), f.spared = bot.ped;
    f.until = now + 1500;
    if (now - f.told > 5000) REXLOG_INFO("[online] {} falls at {:.0f} m/s, {:.0f} m above the ground, and slides instead", bot.name, -speed, AsFloat(g.Call(kGetHeightAboveGround, {bot.ped})));
    f.told = now;
  }
}

// For tests: those of the job's own people it is lost with, once a second while they live, and what they died of.
void WatchPeople(const Mission& m, uint32_t now) {
  struct Who {
    uint32_t ped = 0, said_at = 0;
    bool dead = false;
  };
  static std::array<Who, 60> all{};
  const Game& g = m.g;
  for (uint32_t p = 0; p < all.size(); p++) {
    const uint32_t ped = MustLive(m, p) ? m.Thing(m.Get(13923 + p)) : 0;
    Who& w = all[p];
    if (w.ped != ped) w = {ped, 0, false};
    if (!ped || w.dead) continue;
    w.dead = g.Dead(ped);
    if (!w.dead && now - w.said_at < 1000) continue;
    w.said_at = now;
    const uint32_t in = g.Call(kGetVehiclePedIsIn, {ped, 0});
    const Vec at = g.Coords(ped);
    REXLOG_INFO("[online] must live: person {} at {:.0f} {:.0f} {:.0f}, {:.0f} m above the ground, {:.0f} m/s, health {}, in {:X} with {} (engine {:.0f}), seat 0 {}, {:.0f} m from the player{}", p, at.x, at.y, at.z,
                AsFloat(g.Call(kGetHeightAboveGround, {in ? in : ped})), AsFloat(g.Call(kGetEntitySpeed, {in ? in : ped})), int(g.Call(kGetEntityHealth, {ped})), in, in ? int(g.Call(kGetEntityHealth, {in})) : 0,
                in ? AsFloat(g.Call(0x82D50A18, {in})) : 0.0f, in && g.Call(kGetPedInVehicleSeat, {in, kNone, 0}) == ped ? "his" : "not his", Distance(at, g_you.at),
                w.dead ? " DEAD, hurt by" + HurtBy(g, ped) + (in ? " / the vehicle by" + HurtBy(g, in) : "") : "");
  }
}

// A bot at the wheel hits a wall now and then: nobody beside it goes through the windscreen, and least of all the player,
// who could do nothing about it. In a car of their own it is as always.
void PutBeltsOn(const Game& g) {
  constexpr uint32_t kThroughTheWindscreen = 32;
  static std::array<uint32_t, kMaxPlayers> belted{};
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    const uint32_t ped = PedOf(g, p), in = ped ? g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
    const bool on = in && PlayerBehind(g, g.Call(kGetPedInVehicleSeat, {in, kNone, 0})) > 0;
    if (on == (belted[p] == ped && ped)) continue;
    if (ped) g.Call(kSetPedConfigFlag, {ped, kThroughTheWindscreen, !on});
    belted[p] = on ? ped : 0;
  }
}

void CoopTick(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  BreaksFalls(g, now);
  if (Testing() && (g_match.frame & 3) == 2) NoteJumps(g, now);
  if (Testing() && (g_match.frame & 7) == 3) WatchCars(m), WatchPeople(m, now);
  if ((g_match.frame & 1) == 0) LastsOnTheRoad(m);
  LastsUnderFire(m, now);  // before the next shot
  if ((g_match.frame & 7) == 5) SparesCars(m, now), CatchesFalls(m, now), HookWaits(m, now), KeepTogether(m, now), PutBeltsOn(g);
  LookAtLeader(g);
  if (g_you.moving) g_you.moved_at = now;
  // In a boat, or swimming, and hands off: the water carries them along, they stay all the same.
  if (g_you.stays_since && (g_you.afloat || (g_you.ped && g.Call(kIsPedSwimming, {g_you.ped})))) {
    constexpr uint32_t kControlNormal = 0x82CE40C0, kDisabledControlNormal = 0x82CE4288;
    bool steers = false;
    for (const uint32_t control : {30u, 31u, 59u, 60u, 71u, 72u})
      for (const uint32_t which : {kControlNormal, kDisabledControlNormal}) steers |= std::fabs(AsFloat(g.Call(which, {0, control}))) > 0.25f;
    if (!steers && Distance(g_you.at, g_you.stays_at) < 60.0f) g_you.stays_at = g_you.at;
  }
  if (!g_you.stays_since || g_you.dead || Distance(g_you.at, g_you.stays_at) > 8.0f) g_you.stays_at = g_you.at, g_you.stays_since = std::max(now, 1u);
  if ((g_match.frame & 7) == 0) Listen(g, now), MakeFoes(m), CountGuards(m, now), ListErrands(m), ShareWings(m, now), ShareWheels(m, now), HackByPhone(m, now), OpenByPhone(m, now);
  if ((g_match.frame & 7) == 5) PutMasks(m, now), OpenDoors(m, now);
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) g_match.with_player[p] = !OnErrand(p);
  if (Testing() && (g_match.frame & 7) == 1) {  // who is noticed by whom
    static std::array<uint32_t, 60> seen{};
    for (uint32_t p = 0; p < 60; p++) {
      const uint32_t ped = m.Thing(m.Get(13923 + p));
      if (!ped || g.Dead(ped)) { seen[p] = 0; continue; }
      int whom = -1;
      for (uint32_t b = 0; b <= g_match.bots.size() && whom < 0; b++)
        if (g.Exists(PedOf(g, b)) && g.Call(kIsPedInCombat, {ped, PedOf(g, b)})) whom = int(b);
      if (whom < 0 ? seen[p] : seen[p] == uint32_t(whom) + 1) continue;
      if (whom < 0 && !g.Call(kIsPedInCombat, {ped, 0})) continue;
      seen[p] = whom < 0 ? 99 : uint32_t(whom) + 1;
      const Vec at = g.Coords(ped);
      REXLOG_INFO("[online] person {} at {:.0f} {:.0f} {:.0f} fights {} ({:.0f} m), sees the player {}, fight on {}, group {:X} thinks {} of them, {} of the player, {} of bystanders; loud {}", p, at.x, at.y, at.z, whom < 0 ? "someone" : whom ? g_match.bots[size_t(whom) - 1].name : "the player",
                  whom < 0 ? 0.0f : Distance(at, g.Coords(PedOf(g, uint32_t(whom)))), g.Call(kHasEntityClearLosToEntity, {ped, g_you.ped, 17}), FightIsOn(now), g.Call(0x82D0DD30, {ped}), whom < 0 ? 0 : g.Call(0x82D0DCB0, {ped, PedOf(g, uint32_t(whom))}), g.Call(0x82D0DCB0, {ped, g_you.ped}),
                  g.Call(0x82CE6560, {g.Call(0x82D0DD30, {ped}), Joaat("CIVMALE")}), whom > 0 ? g_match.bots[size_t(whom) - 1].loud : -9);
    }
  }
  LeadHeist(m);
  KeepWorld(g, now);
  PastOpenDoors(g);
  GoOnDuringScene(m);
  PilotFrame(m);
  if (m.Heist()) HeistJobTick(m, now);
  WatchScenes(m, now);
  AfterFilms(m);
  MoreTime(m, now);
  KeepsQuiet(m, now);
  OtherTeams(m, now);
}

// The script asks everyone where they are, whether they sit in the car, have seen the scene, have a mask
// on. Places, cars and masks are what they really do; a scene they have seen as soon as the player
// has, and one without the player they watch themselves. Nobody of theirs is ever wanted.
void CoopSlot(const Mission& m, uint32_t player) {
  constexpr uint32_t kWanted = 83, kWantedOf = 84, kAmmo = 94;
  constexpr uint32_t kSeen = 3u << 6, kSeenResult = 1u << 1, kBegins = 1u << 6;
  constexpr uint32_t kMasked = 1u << 19, kLeads = 1u << 20, kWatches = 1u << 29;
  const uint32_t doing = m.Slot(0, Mission::kObjective);
  const bool lost = m.Lost(), lives = lost && m.Slot(0, Mission::kOutReason) == 1;  // the job fails with them
  const Bot& who = g_match.bots[player - 1];
  m.Slot(player, Mission::kObjective, m.Over() || lost || who.lifeless ? 49 : doing < 49 ? doing : 9);
  if (!who.lifeless && g_match.side[player] == g_match.side[0]) PlacesOf(m, player, m.g.Call(kGetNetworkTime, {}));  // for another team see ErrandSlot
  for (int t = 0; t < m.Teams() && player == 1; t++)  // the player's team fails with "60 + team" when it is another's fault
    if (m.Flag(20 + t) && !g_failed[size_t(t)]) {
      g_failed[size_t(t)] = true;
      REXLOG_WARN("[online] team {} has FAILED at rule {}, reason {} thing {}", t, int(m.Rule(t)), int(m.Get(13277 + uint32_t(t))), int(m.Get(12385 + uint32_t(t))));
      if (const uint32_t who = m.Get(12385 + uint32_t(t)); (m.Get(13277 + uint32_t(t)) == 1 || m.Get(13277 + uint32_t(t)) == 8) && who < 60) {
        const Game& g = m.g;
        const uint32_t ped = m.Thing(m.Get(13923 + who));
        const Vec at = ped ? g.Coords(ped) : Vec{};
        REXLOG_WARN("[online] person {} is {} at {:.0f} {:.0f} {:.0f}, cause {:08X} from {:X}", who, !ped ? "gone" : g.Dead(ped) ? "dead" : "alive", at.x, at.y, at.z, ped ? g.Call(0x82D0DB08, {ped}) : 0, ped ? g.Call(0x82D0DAC8, {ped}) : 0);
      }
    }
  m.Slot(player, Mission::kVehicle, m.Slot(0, Mission::kVehicle));
  m.Slot(player, Mission::kOutReason, lives || who.lifeless);
  m.Slot(player, Mission::kDeaths, uint32_t(std::max(who.lives_used, lives ? std::max(0, m.Lives(g_match.side[player])) + 1 : 0)));
  m.Slot(player, kWanted, 0), m.Slot(player, kWantedOf, 0);
  m.Slot(player, kAmmo, std::max(1u, m.Slot(player, kAmmo)));
  const int shown = ShowFor(m, g_match.side[player]);
  uint32_t seen = shown >= 0 ? m.Slot(0, Mission::kMoreBits) & kSeen : 0;  // nothing left from the last one
  bool watches = false;
  if (shown >= 0 && shown != ShowFor(m, g_match.side[0])) {
    const Show& show = g_shows[size_t(shown)];
    watches = show.scene >= 0 && !show.seen, seen = watches ? kBegins : show.seen ? kSeen : 0;
  }
  m.Slot(player, Mission::kBits, (m.Slot(player, Mission::kBits) & ~(kLeads | kMasked | kWatches | kReady)) | (g_masks[player].on ? kMasked : 0) | (watches ? kWatches : 0) | (IsFilm(m, g_match.side[player]) ? kReady : 0));
  m.Slot(player, Mission::kMoreBits, (m.Slot(player, Mission::kMoreBits) & ~(kSeen | kSeenResult)) | seen | (m.Slot(0, Mission::kMoreBits) & kSeenResult));
  if (player == 1) SaveScore(m);
  if (!who.lifeless) return ErrandSlot(m, player);
  for (uint32_t word : {kPlaceIn, kPlaceAll, kPlaceOut, uint32_t(Mission::kVehicle)}) m.Slot(player, word, kNone);  // is nowhere any more
}

// How somebody got to where they are, and how long they have been behind: of no use in another body.
void ForgetWay(uint32_t player) { g_behind[player] = {}, g_trails[player] = {}, g_late_in[player] = {}, g_late_out[player] = {}, g_near_fight[player] = 0; }

// The player has gone nowhere for a minute, reads the news or answers the door: the mates go on without them. And one
// who changes places with them has a part in all of it: nobody waits for what they may be about to do.
bool PlayerStays(uint32_t now, uint32_t since) { return g_you.stays_since && now - g_you.stays_since > since; }
bool TimePresses(const Mission& m, uint32_t now) {
  constexpr uint32_t kJobLimit = 12886, kJobClock = 12891;
  const uint32_t own = uint32_t(g_match.side[0]), limit = m.Get(kJobLimit + own), clock = kJobClock + 2 * own;
  return limit && m.Get(clock + 1) && int32_t(now - m.Get(clock)) > int32_t(limit / 2);
}
bool JobIsTimed(const Mission& m) {
  const uint32_t own = uint32_t(g_match.side[0]);
  return m.Get(12886 + own) && m.Get(12891 + 2 * own + 1);
}
bool PlayerIdles(uint32_t now, uint32_t since) { return ChangesPlaces() || PlayerStays(now, since); }

// A place that counts only once people of every team are in it, or out of it (2: everybody, 3: of the teams named, 4 and
// more: so many of them all): the player's team is never through there without the others.
bool AllTogether(const Mission& m, int team) {
  for (const int of : {team, g_match.side[0]})
    for (const Thing& t : g_things[size_t(of)])
      if (t.what == Class::kPlace && m.g.Global(kLists[0].file + kLists[0].stride * t.which + 68 + uint32_t(of)) >= 2) return true;
  return false;
}

bool MayFinish(const Mission& m, int team) {
  const int own = g_match.side[0];
  return team == own || m.TeamDone(own) || m.Rule(team) + 1 < RuleCount(m, team) || LastIsTheirs(m, team) || AllTogether(m, team);
}

namespace {

// Under fire on the way to something: a few seconds for whoever they can see, then on, and far enough
// that it is worth it. A way is looked for anew after each stop.
bool ShootsBack(const Mission& m, uint32_t player, uint32_t now) {
  struct Stop {
    uint32_t until = 0, next = 0;
  };
  static std::array<Stop, kMaxPlayers> stops;
  Stop& stop = stops[player];
  if (stop.until && int32_t(now - stop.until) > 60000) stop = {};
  if (stop.until && int32_t(stop.until - now) > 0) return true;
  if (stop.next && int32_t(stop.next - now) > 0) return false;
  const uint32_t threat = UnderFire(m, player, 70.0f);
  const bool sees = threat != 0;
  const auto& things = g_things[size_t(g_match.side[player])];  // those they are after themselves: no need to walk on
  const bool prey = std::any_of(things.begin(), things.end(), [&](const Thing& t) { return t.kind == kDestroy && t.entity == threat; });
  stop.next = std::max(1u, now + (!sees ? 800u : prey ? 9000u : AtWork(player) ? 20000u : 17000u));
  if (sees) stop.until = std::max(1u, now + 5000u);
  return sees;
}

void ActCoop(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Behave(m, player, now);
  ThinkEverywhere(m, player, now);
  const int team = g_match.side[player];
  if (Jumps(player)) {  // out of an aircraft and under the parachute: down first
    Vec down;
    if (OnErrand(player) || !JumpsAfter(m, player, down)) down = JumpGoal(player);
    if (JumpTo(m, player, down, now)) ForgetJump(player), bot.vehicle = 0, bot.lent = false;
    return;
  }
  if (!g_errands[player].carries && (ComesAboard(m, player, now) || ClearsSky(m, player, now))) return;
  // The rule has changed a moment ago: what they know is still that of the last one.
  if (!ListIsNew(m, team) || !ListIsNew(m, g_match.side[0])) return;
  // Both hands and eyes are on the phone; the others see to whoever shoots.
  if (g_phone.by == player && !g_phone.away && m.Get(14312) == player) return;
  // Whoever watches a scene stands there; the player sees them do nothing else.
  if (const int shown = ShowFor(m, team); shown >= 0 && (shown == ShowFor(m, g_match.side[0]) ? IsFilm(m, shown) : !g_shows[size_t(shown)].seen) && !FightIsOn(now) && !g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) {
    if (bot.doing != Doing::kStopping) g.Call(kClearPedTasks, {bot.ped}), g.Call(kTaskStandStill, {bot.ped, kNone}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    return;
  }
  if (StopsAlarm(m, player, now)) return;
  if (SeesToGuards(m, player, now)) return;
  if (BreaksOwnCar(m, player, now)) return;
  if (AwaitsThem(g, player, now)) return;
  if (FliesWing(m, player, now)) return NoticeDone(m, player, g_you.at, now);
  if (Drives(m, player, now)) return NoticeDone(m, player, g_you.at, now);
  if (HoldCrowd(m, player, now)) return;  // whatever else goes on
  if (ShieldsPlayer(m, player, now)) return;
  const bool on_foot = !g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (on_foot && !AtWork(player) && ThroughVaultDoor(g, player, OnErrand(player) ? &g_errands[player].thing.at : nullptr, now)) return;
  // Somebody is after them in particular. Whoever works with their hands leaves that to a mate beside them.
  const auto covered = [&] {
    for (uint32_t p = 0; p <= g_match.bots.size(); p++)
      if (const uint32_t mate = PedOf(g, p); p != player && mate && !g.Dead(mate) && !AtWork(p) && Distance(g.Coords(mate), g.Coords(bot.ped)) < 30.0f) return true;
    return false;
  };
  // At the door of what they have to get into they get in; and work that takes a minute is not begun again every few seconds.
  const bool at_door = bot.boarding_at && now - bot.boarding_at < 20000;
  if (OnErrand(player) && on_foot && !at_door && g.Call(kCountPedsInCombatWithTarget, {bot.ped}) && !(AtWork(player) && covered()) && ShootsBack(m, player, now)) {
    FightWithThem(g, bot, now, 60);
    return;
  }
  // Over a cliff or through the water after the player: before anything they do together with the player.
  const bool own_work = OnErrand(player) ? !Shared(g_errands[player].thing) : team != g_match.side[0] && MayFinish(m, team) && HasErrands(m, team);
  if (on_foot && LeavesTunnel(m, player, now)) return;
  if (on_foot && !SwimsOver(player, now) && LeavesWater(g, player, UpFromTheWater(m, player, now), now)) return;
  if (on_foot && !own_work && FollowsBySea(m, player, now)) {
    if (g_errands[player].on && !g_errands[player].carries) DropErrand(m, player);
    return;
  }
  if (on_foot && OnErrand(player) && g_errands[player].thing.what == Class::kPlace && (team != g_match.side[0] || PlayerIdles(now)) && DivesThere(m, player, now)) return;
  // What they were getting into beside the player does not count for the vehicle of an errand.
  if (OnErrand(player) && g_boards[player]) g_boards[player] = 0, bot.boarding_at = 0;
  // Beside a driver, with somebody after them: out of the window, or with the gun of the seat, until it stands.
  const uint32_t in = on_foot ? 0 : g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const bool rides = in && !AtTheControls(g, bot, in) && !Jumps(player);
  const bool on_the_way = rides && (AsFloat(g.Call(kGetEntitySpeed, {in})) > 2.0f || (Flies(g, in) && AsFloat(g.Call(kGetHeightAboveGround, {in})) > 4.0f));
  const bool to_jump = OnErrand(player) && g_errands[player].thing.what == Class::kPlace && in && Flies(g, in);
  if (on_the_way && OnErrand(player) && !to_jump && FightNear(player, now) && GunnerAct(m, player, in, now)) return;
  if (RunErrand(m, player, g_you.at, now)) return;
  NoticeDone(m, player, g_you.at, now);
  const bool pilot = in && Flies(g, in) && AtTheControls(g, bot, in), aloft = pilot && AsFloat(g.Call(kGetHeightAboveGround, {in})) > 12.0f;
  if (pilot) {
    if (bot.vehicle != in) bot.vehicle = in, bot.vehicle_model = g.Call(kGetEntityModel, {in}), bot.doing = Doing::kNothing;
    bot.lent = true;
    if (LiftsLoad(m, player, in, now)) return;
  }
  if (aloft && AirAct(m, player, in, now)) return;
  if (pilot && MeetsThem(m, player, in, now)) return;
  // Nobody lets go of the controls up there, whatever the job wants just now.
  if (aloft) {
    if (Vec down; JumpsAfter(m, player, down) && LeavesPlane(m, player, in, down, now)) return;
    struct Hold {
      Vec at;
      uint32_t used = 0;
    };
    static std::array<Hold, kMaxPlayers> holds;  // round and round where they were left
    Hold& hold = holds[player];
    if (now - hold.used > 3000) {
      hold.at = g.Coords(in), hold.at.z = std::max(hold.at.z, 120.0f);
      if (g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {in})}))  // its circles are wide: over the hills round about
        for (const Vec& to : {Vec{900, 0, 0}, Vec{-900, 0, 0}, Vec{0, 900, 0}, Vec{0, -900, 0}}) hold.at.z = std::max(hold.at.z, HighestOn(g, hold.at, hold.at + to) + 120.0f);
    }
    hold.used = now;
    // The others are long gone: after them, and above them again.
    if (!m.Heist() && Distance2D(hold.at, g_you.at) > 700.0f) hold.at = {g_you.at.x + 70.0f * (player % 2 ? 1.0f : -1.0f), g_you.at.y + 45.0f * float(player % 3), g_you.at.z + 130.0f};
    return void(FlyTo(m, player, hold.at, 120.0f, false, now));
  }
  if (on_foot && FetchesHook(m, player, now)) return;
  if (HoldPost(m, player, now)) return;
  if (FollowsBySea(m, player, now)) return;
  if (HelpsDestroy(m, player, now)) return;
  if (GoesAlong(m, player, now)) return;
  if (own_work && team != g_match.side[0] && !WaitsForPlayer(m, team)) {  // their own part goes on in a moment
    if (!on_the_way || !GunnerAct(m, player, in, now)) FightWithThem(g, bot, now, 60);
    return;
  }
  if (StepsIn(m, player, now)) return;
  Accompany(m, player, now);
}

}  // namespace

// Getting in from the water the game can stay in the last picture of it for good: they are in the seat and do not sit,
// and nothing they are told there reaches them.
void SitsDown(const Game& g, uint32_t player, uint32_t now) {
  constexpr uint32_t kIsPedSittingInVehicle = 0x82D0C6D8, kLongest = 6000;
  struct Half {
    uint32_t vehicle = 0, since = 0, tries = 0;
  };
  static std::array<Half, kMaxPlayers> halves{};
  const Bot& bot = g_match.bots[player - 1];
  auto& [vehicle, since, tries] = halves[player];
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (!in || g.Call(kIsPedSittingInVehicle, {bot.ped, in})) return void(vehicle = 0);
  if (vehicle != in) vehicle = in, since = now, tries = 0;
  if (now - since < kLongest * (1 + 5 * tries)) return;  // some never do, and it does not matter
  tries++;
  for (int seat = -1; seat < 15; seat++) {
    if (g.Call(kGetPedInVehicleSeat, {in, uint32_t(seat), 0}) != bot.ped) continue;
    g.Call(kSetPedIntoVehicle, {bot.ped, in, uint32_t(seat)});
    REXLOG_INFO("[online] {} had not quite sat down in seat {} and does now", bot.name, seat);
    break;
  }
  since = now;
}

void CoopAct(const Mission& m, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  if (bot.ped && !m.g.Dead(bot.ped)) SitsDown(m.g, player, now);
  // Up in the air at the controls of something nobody told them about (a scene has put them there): they fly it.
  if (!bot.vehicle)
    if (const uint32_t in = m.g.Call(kGetVehiclePedIsIn, {bot.ped, 0}); in && Flies(m.g, in) && AtTheControls(m.g, bot, in) && AsFloat(m.g.Call(kGetHeightAboveGround, {in})) > 12.0f) {
      bot.vehicle = in, bot.vehicle_model = m.g.Call(kGetEntityModel, {in}), bot.lent = true, bot.doing = Doing::kNothing;
      REXLOG_INFO("[online] {} takes over the controls in the air", bot.name);
    }
  const uint32_t told = bot.arrival;
  Tread(m, player, now);
  ActCoop(m, player, now);
  if (bot.arrival != told && bot.arrival == now) Told(m, player);
}

void CoopEnd(const Game& g) {
  g_rides = {}, g_boards = {}, g_behind = {};
  g_trails = {};
  g_parts = {}, g_wasted = {}, g_owed = {}, g_shows = {}, g_films = {}, g_phone = {}, g_masks = {}, g_masked = false;
  g_late_in = {}, g_late_out = {}, g_near_fight = {}, g_failed = {};
  ForgetAssaults();
  ForgetErrands();
  ForgetWheels();
  ForgetHands();
  ForgetAir();
  ForgetPeople(), ForgetShore();
  ForgetJobs();
  ForgetPilots();
  ForgetWorld(g);
  ForgetWork();
  HeistEnd(g);
}

}  // namespace gtav::online::bots
