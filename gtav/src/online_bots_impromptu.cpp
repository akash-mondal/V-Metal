// gtav - one against one in the middle of free roam (fm_impromptu_dm_controler): the first to five
// kills, on foot or in tanks; see online_bots.cpp.
//
// The script is the one of the deathmatch, statics and all, without a lobby, a job file, a leaderboard
// and a vote, so online_bots_fight.cpp plays it. What a job file would have said is decided here: where
// the computer player starts and comes back, and with which gun. So is how it begins, and that they do
// not vanish before the player's eyes when it is over.

#include "online_bots_game.h"

namespace gtav::online::bots {

namespace {

enum : uint32_t {
  kTaskWanderStandard = 0x82D2FF08,      // ped, heading (40000: any), 0
  kTaskVehicleDriveWander = 0x82D3CC68,  // ped, vehicle, speed, style
};

// What freemode keeps of such a match: G1573166.
constexpr uint32_t kFlags = 1573166, kInVehicles = 1573167, kStart = 1573168, kInstance = 1573169, kInvitation = 1573170,
                   kTimeLimit = 1573171, kOpponent = 1573177, kVehicleModel = 1573178;
constexpr uint32_t kIdle = kNone, kStartNow = 0;  // kStart; 1 once it runs

constexpr uint32_t kSlotCount = 4915, kSlots = 4916, kSlotSize = 24, kGroupCount = 1998, kHostFlags = 3898, kMiddle = 3894, kWinner = 3765;
constexpr uint32_t kKind = 1330733;  // 2: in vehicles
constexpr uint32_t kOwnScore = 1590491;
constexpr uint32_t kSettled = 8;     // the player's stage from which the script only cleans up
constexpr uint32_t kIsDuel = 5;      // PlayerInfo +0, while in one

struct Duel {
  uint32_t thread_id = 0;
  bool checked = false, released = false, told = false;
  int own_score = 0, bot_score = 0;
  Vec ground;               // the middle of where people can walk
  bool ground_kept = false;
  uint32_t away_since = 0;  // no nearer to the player since
  float away = 0;
  bool lost = false;        // looks for a place near the player
  uint32_t ped = 0;         // whose place the depth below allows for
} g_duel;

bool InVehicles(const Game& g) { return g.Global(kKind) == 2; }

}  // namespace

// They go their way, like anyone in the street, and are cleared away once nobody looks.
void Release(const Game& g, Bot& bot, bool drives_on) {
  ShowTag(g, bot, false);
  RemoveBlip(g, bot);
  if (g.Exists(bot.ped) && !g.Dead(bot.ped)) {
    g.Call(kSetEntityInvincible, {bot.ped, 0});
    g.Call(kSetPedRelationshipGroupHash, {bot.ped, Joaat("CIVMALE")});
    g.Call(kRemoveAllPedWeapons, {bot.ped, 1});
    g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 0});
    g.Call(kClearPedTasks, {bot.ped});
    if (g.Exists(bot.vehicle)) {
      g.Call(kSetVehicleDoorsLocked, {bot.vehicle, 1});
      if (drives_on) g.Call(kTaskVehicleDriveWander, {bot.ped, bot.vehicle, F(16.0f), 786603});
      else g.Call(kTaskLeaveVehicle, {bot.ped, bot.vehicle, 0});
    } else {
      g.Call(kTaskWanderStandard, {bot.ped, F(40000.0f), 0});
    }
  }
  for (uint32_t* entity : {&bot.ped, &bot.vehicle}) {
    if (g.Exists(*entity)) {
      wr(g.base, g.Scratch(), *entity);
      g.Call(kSetEntityAsNoLongerNeeded, {g.Scratch()});
    }
    *entity = 0;
  }
}

// Where the computer player starts or comes back: some way off, out of sight if there is such a place,
// and not so far out that they would lose by leaving (at 1000 m from where it began).
void DuelPlace(const Game& g, bool first, Vec& at, float& heading) {
  if (first && !InVehicles(g) && RoamPlace(g, at, heading)) return;  // where they stood when it was agreed
  const View v{g};
  const Vec me = g.Coords(g.Call(kPlayerPedId, {}));
  Vec middle{v.GetFloat(kMiddle), v.GetFloat(kMiddle + 1), v.GetFloat(kMiddle + 2)};
  if (Distance2D(middle, {}) < 1.0f) middle = me;
  const bool vehicles = InVehicles(g);
  const bool lost = g_duel.lost;
  const float nearest = vehicles ? (lost ? 70.0f : 120.0f) : lost ? 28.0f : first ? 45.0f : 55.0f;
  const float farthest = vehicles ? (lost ? 130.0f : 220.0f) : lost ? 60.0f : first ? 80.0f : 95.0f;
  float best = 1e9f;
  at = me, heading = 0;
  for (int tries = 0; tries < 16 && best > 0; tries++) {
    const float angle = Random(0.0f, 6.2832f), away = Random(nearest, farthest);
    const Vec near = me + Vec{std::cos(angle) * away, std::sin(angle) * away, 0};
    Vec place;
    if (vehicles) {
      const uint32_t out = g.Scratch();
      if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(near.x), F(near.y), F(near.z), out, out + 12, 1, F(3.0f), 0})) continue;
      place = {AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    } else if (!SafePlace(g, near, place)) {
      continue;
    }
    const float off = Distance2D(place, me);
    float cost = 0;  // nothing is wrong with it
    if (off < 0.6f * nearest) cost += 300.0f + (nearest - off);
    if (off > 2.0f * farthest) cost += 200.0f;
    if (Distance2D(place, middle) > 700.0f) cost += 400.0f;
    if (std::fabs(place.z - me.z) > 25.0f) cost += 60.0f;  // another level: a long way round
    if (g.OnScreen(place, vehicles ? 4.0f : 1.5f)) cost += 40.0f;
    if (cost < best) best = cost, at = place;
  }
  if (best > 1e8f) {  // on the water, on a mountain: wherever there is ground
    const float angle = Random(0.0f, 6.2832f);
    at = me + Vec{std::cos(angle) * 60.0f, std::sin(angle) * 60.0f, 0};
    if (g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 60.0f), g.Scratch()})) at.z = AsFloat(rd(g.base, g.Scratch()));
    REXLOG_WARN("[online] duel: no good place near {:.0f} {:.0f}", me.x, me.y);
  }
  heading = HeadingOf(me - at);
}

// The player's own gun, if it is a fair one, or one from the middle of the shelf.
uint32_t DuelWeapon(const Game& g) {
  static constexpr uint32_t kFair[] = {
      Joaat("weapon_pistol"),       Joaat("weapon_combatpistol"), Joaat("weapon_appistol"),      Joaat("weapon_microsmg"),
      Joaat("weapon_smg"),          Joaat("weapon_assaultrifle"), Joaat("weapon_carbinerifle"),  Joaat("weapon_advancedrifle"),
      Joaat("weapon_mg"),           Joaat("weapon_combatmg"),     Joaat("weapon_pumpshotgun"),   Joaat("weapon_sawnoffshotgun"),
      Joaat("weapon_assaultshotgun"), Joaat("weapon_sniperrifle"), Joaat("weapon_heavysniper")};
  const uint32_t own = g.Call(kGetSelectedPedWeapon, {g.Call(kPlayerPedId, {})});
  if (std::find(std::begin(kFair), std::end(kFair), own) != std::end(kFair)) return own;
  return Random(2) ? Joaat("weapon_smg") : Joaat("weapon_combatpistol");
}

// Freemode begins one when another player has killed the player and the two agree by pressing a button.
// Here it is told that they have. False while it cannot begin: the player is dead, in a job, indoors.
bool StartImpromptu(const Game& g, bool vehicles) {
  if (g_match.thread || !g.HasGlobal(kStart) || g.Global(kStart) != kIdle) return false;
  constexpr uint32_t kSwitching = 1312370, kInCutscene = 2398858, kProperty = 239;
  if (!g.HasGlobal(kSwitching) || !g.HasGlobal(kInCutscene)) return false;
  if (g.Global(PlayerInfo(0)) != kNone) return false;  // in a job, or in one of these
  if (g.Global(kSwitching) || g.Global(kInCutscene) || int32_t(g.Global(PlayerInfo(0) + kProperty)) > 0) return false;
  if (g.Dead(g.Call(kPlayerPedId, {}))) return false;
  g.SetGlobal(kFlags, 0), g.SetGlobal(kInvitation, kNone);
  g.SetGlobal(kInVehicles, vehicles), g.SetGlobal(kVehicleModel, vehicles ? Joaat("rhino") : 0);
  g.SetGlobal(kTimeLimit, 0);  // five minutes, as when it begins by itself
  g.SetGlobal(kOpponent, 1);
  g.SetGlobal(kInstance, 0);
  g.SetGlobal(kStart, kStartNow);
  REXLOG_INFO("[online] duel asked for, {}", vehicles ? "in tanks" : "on foot");
  return true;
}

// Among bridges, fences and roads over roads there may be no way to the player: whoever makes no
// headway, unseen, comes from somewhere nearer.
void ComeNearer(const Game& g, Bot& bot, const Vec& me) {
  const uint32_t now = g.Call(kGetNetworkTime, {});
  const bool vehicles = InVehicles(g);
  const float away = g.Exists(bot.ped) ? Distance(g.Coords(bot.ped), me) : 0;
  if (!g_match.started || g_match.over || !g.Exists(bot.ped) || bot.died_at || g.Dead(bot.ped) || away < (vehicles ? 90.0f : 38.0f) ||
      now - bot.saw_at < 3000 || !g_duel.away_since) {
    g_duel.away_since = now, g_duel.away = away;
    return;
  }
  if (away < g_duel.away - 12.0f) g_duel.away_since = now, g_duel.away = away;  // on the way
  if (now - g_duel.away_since < 8000 || g.OnScreen(g.Coords(bot.ped), 1.5f)) return;
  Vec at;
  float heading = 0;
  g_duel.lost = true;
  DuelPlace(g, false, at, heading);
  g_duel.lost = false, g_duel.away_since = now;
  if (Distance(at, me) > away - 10.0f || g.OnScreen(at, vehicles ? 4.0f : 1.5f)) return;
  const uint32_t body = vehicles && g.Exists(bot.vehicle) ? bot.vehicle : bot.ped;
  g.Call(kSetEntityCoords, {body, F(at.x), F(at.y), F(at.z), 1, 0, 0, 1});
  g.Call(kSetEntityHeading, {body, F(heading)});
  bot.detour = 0, bot.goal = {}, bot.doing = Doing::kNothing;
  REXLOG_INFO("[online] duel: {} comes from {:.0f} m instead of {:.0f}", bot.name, Distance(at, me), away);
}

void ImpromptuTick(const Game& g) {
  if (g_match.bots.empty()) return;
  if (g_duel.thread_id != g_match.thread_id) g_duel = {}, g_duel.thread_id = g_match.thread_id;
  const View v{g};
  if (!g_duel.checked) {
    if (v.Get(kSlotCount) != uint32_t(kMaxPlayers) || v.Get(kGroupCount) != uint32_t(kMaxPlayers)) {
      REXLOG_WARN("[online] duel: the script is not as expected ({} {})", v.Get(kSlotCount), v.Get(kGroupCount));
      g_match.bots.clear();
      return;
    }
    g_duel.checked = true;
  }
  Bot& bot = g_match.bots[0];
  const uint32_t own_stage = v.Get(kSlots), slot = kSlots + kSlotSize;
  if (own_stage >= kSettled) {
    if (!g_duel.released) Release(g, bot), g_duel.released = true;
    Present(g, 1);
    v.Set(slot, own_stage);
    return;
  }
  DeathmatchTick(g);
  g.SetGlobal(PlayerInfo(1), kIsDuel);
  if (own_stage >= 3) v.Set(slot + 17, v.Get(slot + 17) | 1u << 7);  // in it: it is over when one of two has gone

  // It can move on across the country, and so must the ground and the depth nobody can fall below.
  const Vec me = g.Coords(g.Call(kPlayerPedId, {}));
  // In the hills the next street, or where they come back, can be far lower: nobody fell there.
  g_match.floor = std::min(g_match.floor, me.z - 60.0f);
  if (bot.ped != g_duel.ped && g.Exists(bot.ped)) {
    g_duel.ped = bot.ped;
    g_match.floor = std::min(g_match.floor, g.Coords(bot.ped).z - 60.0f);
  }
  if (g_match.started && !g_match.over && (!g_duel.ground_kept || Distance2D(me, g_duel.ground) > 90.0f)) {
    KeepGround(g, {me + Vec{-120, -120, 0}, me + Vec{120, 120, 0}});
    g_duel.ground = me, g_duel.ground_kept = true;
  }
  ComeNearer(g, bot, me);

  const int own_score = int(g.Global(kOwnScore));
  if (g_match.started && (own_score != g_duel.own_score || bot.score != g_duel.bot_score)) {
    g_duel.own_score = own_score, g_duel.bot_score = bot.score;
    REXLOG_INFO("[online] duel: {} to {}", own_score, bot.score);
  }
  if (!g_duel.told && v.Get(kHostFlags) >> 13 & 1) {
    g_duel.told = true;
    const int winner = int(v.Get(kWinner));
    REXLOG_INFO("[online] duel over: {} won, stage {}", winner == 0 ? "the player" : winner == 1 ? "the computer player" : "nobody", own_stage);
  }
}

}  // namespace gtav::online::bots
