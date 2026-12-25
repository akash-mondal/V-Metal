// gtav - a computer player at the shooting range (range_modern_mp), beside the player; see
// online_bots.cpp.
//
// S159 is what the host decides (the player's machine), S210 the array of participants, 80 words
// each. The player is A and always participant 0, the computer player B and participant 1. A console
// only reports where its player stands in the round and what they chose; hits travel as events and
// change the targets on every console. The computer player's are written into the targets here.

#include "online_bots_game.h"

namespace gtav::online::bots {

namespace {

enum : uint32_t {
  kTaskAimGunAtCoord = 0x82D5A3F0,    // ped, x, y, z, how long, ,
  kSetPedShootsAtCoord = 0x82D1CD90,  // ped, x, y, z, 1
  kSetPedCanBeTargetted = 0x82D0CA98,
  kSetPedInfiniteAmmoClip = 0x82D575D0,
};

// Of the host.
constexpr uint32_t kAlone = 0, kPhase = 159, kHostBits = 160, kChooser = 161, kResult = 164, kRoundsWon = 165, kMatchesWon = 169,
                   kRound = 177;
constexpr uint32_t kPoints = 162;  // of A, then of B
// Of everyone. The first word of an array is its length.
constexpr uint32_t kSlotCount = 210, kSlots = 211, kSlotSize = 80;
constexpr uint32_t kCardCount = 3734, kCards = 3735, kCardSize = 322;
constexpr uint32_t kTargetCount = 2872, kTargets = 2873, kTargetSize = 6, kTargetTotal = 36;
enum Field { kConsole = 0, kStep = 1, kPage = 2, kCursor = 3, kBits = 6, kPlayer = 7, kCategory = 11, kChallenge = 12, kGun = 13 };
enum Bit : uint32_t { kChosen = 1, kCountedDown = 2, kArmed = 8, kTargetsUp = 32, kResultKnown = 64, kIsB = 0x40000000 };
enum Console { kEntering = 0, kAssets = 3, kReadyToPlay = 4, kInMatches = 5, kLeavingRange = 11, kGone = 14 };
enum Step { kMenu = 2, kTooSlow = 3, kChoiceMade = 4, kCountdown = 5, kShooting = 6, kTimeUp = 7 };
enum Challenge : uint32_t { kColours = 0, kGrid = 1, kDoors = 2 };
enum Card { kShots = 6, kRoundShots = 7, kHits = 8, kRoundHits = 9, kRoundMisses = 10 };

// Per category of guns, as the player's menu lists them.
constexpr uint32_t kGuns[5][3] = {{0x1B06D571, 0x5EF9FEC4, 0x22D8FE39},
                                  {0x13532244, 0x2BE6766B, 0},
                                  {0xBFEFFF6D, 0x83BF0278, 0xAF113F99},
                                  {0x1D073A89, 0x7846A318, 0xE284C527},
                                  {0x9D07F764, 0x7FD62962, 0}};

// Lane B in each of the two ranges.
struct Lane {
  Vec at;
  float heading;
};
constexpr Lane kLanes[2] = {{{14.2448f, -1097.87f, 28.8348f}, 345.171f}, {{820.811f, -2163.26f, 28.6568f}, 177.149f}};

// How good they are: seconds from one shot to the next, and how many go wrong.
constexpr float kSlowest = 1.45f, kFastest = 1.0f, kMissesWorst = 0.32f, kMissesBest = 0.12f, kWrongWorst = 0.10f, kWrongBest = 0.04f;

struct Range : View {
  uint32_t Slot(uint32_t player, uint32_t field) const { return Get(kSlots + kSlotSize * player + field); }
  void Slot(uint32_t player, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * player + field, v); }
  uint32_t Target(uint32_t i) const { return Get(kTargets + kTargetSize * i + 3); }
  void Target(uint32_t i, uint32_t clear, uint32_t set) const { Set(kTargets + kTargetSize * i + 3, (Target(i) & ~clear) | set); }
  void Count(Card what) const { Set(kCards + kCardSize + what, Get(kCards + kCardSize + what) + 1); }
};

struct Day {
  uint32_t thread_id = 0;
  uint32_t came_at = 0;     // the script's first moment
  bool checked = false, with_ped = false;
  uint32_t step = 0;        // the player's, when last looked at
  uint32_t menu_at = 0, category = 0, gun = 0, challenge = 0;
  int aim = -1;             // the target they point at
  bool on_purpose = true;   // or a slip: the wrong colour
  uint32_t shoot_at = 0, next_at = 0;
  std::array<uint32_t, 2> rounds{}, matches{};
} g_day;

// Is it one of theirs, and can it be hit now? Something that is just turning cannot.
bool Mine(const Range& r, uint32_t challenge, uint32_t i) {
  const uint32_t t = r.Target(i);
  switch (challenge) {
    case kColours: return i < 8 && t & 2 && !(t & (32 | 64));
    case kGrid: return i < 28 && t & 1 && !(t & (4 | 8));  // one the player has turned over
    default: break;
  }
  if (i >= 4) return i < kTargetTotal && t & 2 && !(t & (32 | 64 | 512 | 1024 | 2048));
  if (!(t & 2) || t & (4 | 8)) return false;
  // A door that hides some of theirs.
  for (uint32_t k = 4 + 8 * i; k < 12 + 8 * i; k++)
    if (r.Target(k) & 2 && !(r.Target(k) & (1024 | 2048))) return true;
  return false;
}
bool NotMine(const Range& r, uint32_t challenge, uint32_t i) {
  const uint32_t t = r.Target(i);
  return challenge == kColours && i < 8 && t & 1 && !(t & (32 | 64));
}

int PickTarget(const Range& r, uint32_t challenge, bool own) {
  std::array<int, kTargetTotal> open{};
  int count = 0, doors = 0;
  for (uint32_t i = 0; i < kTargetTotal; i++) {
    if (!(own ? Mine(r, challenge, i) : NotMine(r, challenge, i))) continue;
    open[size_t(count++)] = int(i);
    if (challenge == kDoors && i < 4) doors++;
  }
  if (!count) return -1;
  // Doors come first in the list: now and then one of them even while there is something to shoot at.
  if (doors && doors < count && Random(5)) return open[size_t(doors + Random(count - doors))];
  return open[size_t(Random(count))];
}

Vec TargetPlace(const Game& g, const Range& r, uint32_t i, const Vec& from) {
  for (uint32_t part : {1u, 0u, 2u}) {
    const uint32_t entity = r.Get(kTargets + kTargetSize * i + part);
    if (g.Exists(entity)) return g.Coords(entity);
  }
  const float heading = AsFloat(g.Call(kGetEntityHeading, {g_match.bots[0].ped})) / 57.29578f;
  return from + Vec{-10.0f * std::sin(heading), 10.0f * std::cos(heading), 0.6f};
}

// What the event of a hit does on the player's console.
void Hit(const Range& r, uint32_t challenge, uint32_t i) {
  if (challenge == kGrid) {
    r.Target(i, 1, 4);
  } else if (challenge == kColours) {
    r.Target(i, 128, 32 | 256 | (r.Target(i) & 2 ? 128u : 0u));  // 128: the right colour
  } else {
    r.Target(i, 0, i < 4 ? 8 : 1024);
  }
}

bool ComeIn(const Range& r) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[0];
  const Vec own = g.Coords(g.Call(kPlayerPedId, {}));
  const Lane& lane = kLanes[Distance2D(own, kLanes[1].at) < Distance2D(own, kLanes[0].at)];
  bot.ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(lane.at.x), F(lane.at.y), F(lane.at.z), F(lane.heading), 0, 0});
  if (!bot.ped) return false;
  bot.goal = lane.at;
  bot.weapon = 0;
  g.Call(kSetEntityCoords, {bot.ped, F(lane.at.x), F(lane.at.y), F(lane.at.z), 1, 0, 0, 1});
  g.Call(kSetEntityHeading, {bot.ped, F(lane.heading)});
  DressUp(g, bot);
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  g.Call(kSetEntityInvincible, {bot.ped, 1});
  g.Call(kSetPedCanBeTargetted, {bot.ped, 0});
  g.Call(kSetPedDropsWeaponsWhenDead, {bot.ped, 0});
  g.Call(kTaskStandStill, {bot.ped, kNone});
  g_day.with_ped = true;
  REXLOG_INFO("[online] range: {} is on lane B, skill {:.2f}", bot.name, bot.skill);
  return true;
}

// Their turn to choose: through the three pages of the menu as a person would, in view of the player.
// True once they have.
bool Choose(const Range& r, uint32_t now) {
  Day& d = g_day;
  if (!d.menu_at) {
    d.menu_at = now;
    d.category = uint32_t(Random(5));
    d.gun = uint32_t(Random(kGuns[d.category][2] ? 3 : 2));
    d.challenge = uint32_t(Random(3));
  }
  const uint32_t since = now - d.menu_at;
  r.Slot(1, kPage, std::min(2u, since / 1700));
  r.Slot(1, kCursor, since > 900 ? d.category : 0);
  r.Slot(1, kCursor + 1, since > 2600 ? d.gun : 0);
  r.Slot(1, kCursor + 2, since > 4200 ? d.challenge : 0);
  if (since < 5000) return false;
  r.Slot(1, kCategory, d.category), r.Slot(1, kChallenge, d.challenge), r.Slot(1, kGun, kGuns[d.category][d.gun]);
  return true;
}

void Shoot(const Range& r, uint32_t now) {
  const Game& g = r.g;
  const Bot& bot = g_match.bots[0];
  Day& d = g_day;
  const uint32_t challenge = std::min(2u, r.Slot(0, kChallenge));
  if (d.aim < 0) {
    if (int32_t(now - d.next_at) < 0) return;
    const bool slip = Random(0.0f, 1.0f) < kWrongWorst + (kWrongBest - kWrongWorst) * bot.skill;
    d.aim = slip ? PickTarget(r, challenge, false) : -1;
    d.on_purpose = d.aim < 0;
    if (d.on_purpose) d.aim = PickTarget(r, challenge, true);
    if (d.aim < 0) return;
    if (d.with_ped) {
      const Vec at = TargetPlace(g, r, uint32_t(d.aim), g.Coords(bot.ped));
      g.Call(kTaskAimGunAtCoord, {bot.ped, F(at.x), F(at.y), F(at.z), 6000, 0, 0});
    }
    // Whoever is ahead takes their time, so that a round stays open.
    const int ahead = int(r.Get(kPoints + 1)) - int(r.Get(kPoints));
    const float lead = float(ahead) / (challenge == kColours ? 100.0f : challenge == kGrid ? 2.0f : 1.0f);
    const float pace = (kSlowest + (kFastest - kSlowest) * bot.skill) * std::clamp(1.0f + 0.07f * lead, 0.8f, 1.8f);
    d.shoot_at = now + uint32_t(1000.0f * pace * Random(0.75f, 1.3f));
    return;
  }
  const uint32_t i = uint32_t(d.aim);
  if (!(d.on_purpose ? Mine(r, challenge, i) : NotMine(r, challenge, i))) {  // it has turned away
    d.aim = -1, d.next_at = now + 150;
    return;
  }
  if (int32_t(now - d.shoot_at) < 0) return;
  const bool hit = Random(0.0f, 1.0f) >= kMissesWorst + (kMissesBest - kMissesWorst) * bot.skill;
  if (d.with_ped) {
    Vec at = TargetPlace(g, r, i, g.Coords(bot.ped));
    if (!hit) at = at + Vec{Random(-0.6f, 0.6f), 0, Random(0.3f, 0.7f)};
    g.Call(kSetPedShootsAtCoord, {bot.ped, F(at.x), F(at.y), F(at.z), 1});
    // The bullet is real: it must not break what the script still needs.
    for (uint32_t part : {1u, 2u})
      if (const uint32_t entity = r.Get(kTargets + kTargetSize * i + part); g.Exists(entity)) g.Call(kSetEntityHealth, {entity, 5000});
  }
  r.Count(kShots), r.Count(kRoundShots);
  if (hit) Hit(r, challenge, i), r.Count(kHits), r.Count(kRoundHits);
  else r.Count(kRoundMisses);
  d.aim = -1, d.next_at = now + 60;
}

// Between the rounds: gun down, on their lane.
void Rest(const Range& r) {
  const Game& g = r.g;
  const Bot& bot = g_match.bots[0];
  g_day.aim = -1;
  if (!g_day.with_ped) return;
  g.Call(kClearPedTasks, {bot.ped});
  if (Distance2D(g.Coords(bot.ped), bot.goal) > 0.5f)
    g.Call(kSetEntityCoords, {bot.ped, F(bot.goal.x), F(bot.goal.y), F(bot.goal.z), 1, 0, 0, 1});
  g.Call(kTaskStandStill, {bot.ped, kNone});
}

void Follow(const Range& r) {  // what a test can follow
  static constexpr const char* kNames[] = {"colours", "grid", "doors"};
  for (size_t side = 0; side < 2; side++) {
    const uint32_t rounds = r.Get(kRoundsWon + uint32_t(side)), matches = r.Get(kMatchesWon + uint32_t(side));
    if (rounds > g_day.rounds[side])
      REXLOG_INFO("[online] range: round {} ({}) to {}, {} : {}", r.Get(kRound), kNames[std::min(2u, r.Slot(0, kChallenge))],
                  side ? "the computer player" : "the player", int(r.Get(kPoints)), int(r.Get(kPoints + 1)));
    if (matches > g_day.matches[side])
      REXLOG_INFO("[online] range: match to {}, {} : {} matches", side ? "the computer player" : "the player", r.Get(kMatchesWon), r.Get(kMatchesWon + 1));
    g_day.rounds[side] = rounds, g_day.matches[side] = matches;
  }
}

}  // namespace

void RangeTick(const Game& g) {
  if (g_match.bots.empty()) return;
  const Range r{{g}};
  const uint32_t now = g.Call(kGetNetworkTime, {});
  if (g_day.thread_id != g_match.thread_id) g_day = {}, g_day.thread_id = g_match.thread_id, g_day.came_at = now;
  if (!g_day.checked) {
    const bool known = r.Get(kSlotCount) == 4 && r.Get(kTargetCount) == kTargetTotal && r.Get(kCardCount) == 4;
    if (!known) {
      // Another build of the script: nobody is there, and it sends the player away by itself.
      REXLOG_WARN("[online] range: the script is not as expected ({} {} {})", r.Get(kSlotCount), r.Get(kTargetCount), r.Get(kCardCount));
      g_match.bots.clear();
      return;
    }
    g_day.checked = true;
  }
  Bot& bot = g_match.bots[0];
  Present(g, 1);
  g.SetGlobal(PlayerInfo(1), g.Global(PlayerInfo(0)));

  // The host waits for a list of who was let in, which only a start through the lobby fills.
  const uint32_t console = r.Slot(0, kConsole), step = r.Slot(0, kStep);
  if (r.Get(kPhase) == 0 && now - g_day.came_at > 8000) {
    REXLOG_WARN("[online] range: the host had no list of people, started without");
    r.Set(kChooser, 0), r.Set(kPoints, 0), r.Set(kPoints + 1, 0), r.Set(kResult, 0);
    r.Set(kHostBits, r.Get(kHostBits) | 4096);
    r.Set(kPhase, 3);
  }
  if (r.Get(kPhase)) r.Set(kAlone, 0);

  // Where the player is in the script, they are too: a frame later, which no step minds.
  r.Slot(1, kConsole, console), r.Slot(1, kStep, step);
  r.Slot(1, kPlayer, 1);
  uint32_t bits = (r.Slot(0, kBits) & (kCountedDown | kArmed | kTargetsUp)) | kIsB;
  if ((step == kMenu || step == kTooSlow) && r.Get(kChooser) == 1) {
    if (Choose(r, now)) bits |= kChosen;
  } else {
    g_day.menu_at = 0;
    if (step >= kChoiceMade)
      for (uint32_t w : {uint32_t(kCategory), uint32_t(kChallenge), uint32_t(kGun)}) r.Slot(1, w, r.Slot(0, w));
  }
  if (step == kTimeUp) {  // both wait up to 90 frames for the other's count; nobody will send it
    bits |= kResultKnown;
    r.Slot(0, kBits, r.Slot(0, kBits) | kResultKnown);
  }
  r.Slot(1, kBits, bits);

  if (!g.Exists(bot.ped)) bot.ped = 0, g_day.with_ped = false;
  if (!bot.ped && console >= kAssets && console <= kInMatches && ModelsReady(g) && g_match.frame >= g_match.entity_wait) {
    g_match.entity_wait = g_match.frame + 30;
    if (!ComeIn(r)) REXLOG_WARN("[online] range: {} could not be placed", bot.name);
  }
  if (g_day.with_ped && console == kInMatches && step >= kChoiceMade && r.Slot(0, kGun)) {
    const uint32_t before = bot.weapon;
    Arm(g, bot, r.Slot(0, kGun));
    if (bot.weapon != before) g.Call(kSetPedInfiniteAmmoClip, {bot.ped, 1});
  }

  if (step != g_day.step) {
    if (step == kCountdown) {
      for (uint32_t w : {uint32_t(kRoundShots), uint32_t(kRoundHits), uint32_t(kRoundMisses)}) r.Set(kCards + kCardSize + w, 0);
      Rest(r);
    }
    if (step == kShooting && g_day.step == kCountdown) {
      g_day.aim = -1, g_day.next_at = now + uint32_t(Random(400.0f, 1000.0f));
      g_match.started = true;
      REXLOG_INFO("[online] range: round begins, challenge {} gun {:X}", r.Slot(0, kChallenge), r.Slot(0, kGun));
    }
    if (g_day.step == kShooting) Rest(r);
    g_day.step = step;
  }
  if (console == kInMatches && step == kShooting) Shoot(r, now);
  bot.score = int(r.Get(kPoints + 1)), bot.kills = int(r.Get(kRoundsWon + 1));
  Follow(r);

  if (console >= kLeavingRange && !g_match.over) {
    g_match.over = true;
    Rest(r);
    REXLOG_INFO("[online] range over: {} to {} matches", r.Get(kMatchesWon), r.Get(kMatchesWon + 1));
  }
  if (console >= kGone) g.Delete(bot.ped), g_day.with_ped = false;
}

}  // namespace gtav::online::bots
