// gtav - computer players in survival (fm_horde_controler): up to three people who hold the place
// with the player, against ten waves; see online_bots.cpp.
//
// The host waits without a limit for a bit in everyone's slot (S8347, 12 words each) at four
// points: before the intro, before the first wave, after a wave and before the next one. It counts
// dead enemies itself, whoever shot them; who it was is only looked up for the lists.
//
// Nobody is healed or gets a gun between two waves: what lies about is laid out anew then (func_73e22,
// func_8888b), and that is all there is, for the player and for them.

#include "online_bots_game.h"

namespace gtav::online::bots {

// online_bots_fight.cpp
bool Fetch(const Game& g, uint32_t player, bool quiet, uint32_t now);

namespace {

constexpr uint32_t kSlots = 8347, kSlotSize = 12;
enum Field : uint32_t { kMain = 0, kBits = 1, kKills = 2, kWaveKills = 3, kVehicles = 4, kDeaths = 5, kScore = 6,
                        kHeadshots = 7, kXp = 8, kStage = 9, kIdle = 11 };
enum Bit : uint32_t { kPlaced = 1u << 1, kSummarySeen = 1u << 2, kReady = 1u << 3, kLeft = 1u << 4, kLate = 1u << 5,
                      kNextWave = 1u << 6, kFighter = 1u << 7, kLate2 = 1u << 8 };
enum Stage : uint32_t { kWaiting = 2, kFight = 3, kWaveDone = 4, kPause = 5, kDown = 6, kTheEnd = 8 };
constexpr uint32_t kHostStage = 6455, kResult = 6456, kWave = 7681;
constexpr uint32_t kGroups = 1573775, kEnemies = 1573795;  // relationship groups: one a player, and theirs

struct Hold {
  uint32_t thread_id = 0;
  uint32_t kill_at = 0;   // when one of them last died
  bool hunting = false;   // out for the last ones, who do not come
} g_hold;

struct Survival : View {
  uint32_t Slot(uint32_t p, uint32_t field) const { return Get(kSlots + kSlotSize * p + field); }
  void Slot(uint32_t p, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * p + field, v); }
  void Add(uint32_t p, uint32_t field, uint32_t n) const { Slot(p, field, Slot(p, field) + n); }
  Vec Centre() const { return g.GlobalVec(1592501); }
  float Reach() const { return std::clamp(0.3f * GetFloat(2916), 18.0f, 40.0f); }
};

// Those who attack: the script lets go of each when it dies, so they are remembered from before.
void SeeEnemies(const Survival& s) {
  const auto see = [&](uint32_t id) {
    if (id == kNone || !id || !s.g.Call(kNetworkDoesNetworkIdExist, {id})) return;
    const uint32_t ped = s.g.Call(kNetToEntity, {id});
    if (ped && std::find(g_match.foes.begin(), g_match.foes.end(), ped) == g_match.foes.end()) g_match.foes.push_back(ped);
  };
  for (uint32_t squad = 0; squad < 12; squad++)
    if (const uint32_t at = 6625 + 88 * squad; s.Get(at + 1) == 1)
      for (uint32_t i = 0; i < 7; i++) see(s.Get(at + 3 + 12 * i));
  for (uint32_t h = 0; h < 3; h++)
    for (uint32_t k = 0; k < 3; k++) see(s.Get(7710 + 22 * h + 4 + 3 * k));
  for (uint32_t v = 0; v < 4; v++)
    for (uint32_t k = 0; k < 4; k++) see(s.Get(7777 + 22 * v + 4 + 3 * k));
}

void CountKills(const Survival& s, uint32_t now) {
  std::erase_if(g_match.foes, [&](uint32_t ped) {
    if (!s.g.Exists(ped)) return true;
    if (!s.g.Dead(ped)) return false;
    g_hold.kill_at = now;
    const int who = PlayerBehind(s.g, s.g.Call(kGetPedSourceOfDeath, {ped}));
    if (who > 0) {
      s.Add(uint32_t(who), kKills, 1), s.Add(uint32_t(who), kWaveKills, 1), s.Add(uint32_t(who), kXp, 10);
      const uint32_t bone = s.g.Call(kGetPedLastDamageBone, {ped, s.g.Scratch()}) ? rd(s.g.base, s.g.Scratch()) : 0;
      if (bone == 31086 || bone == 39317) s.Add(uint32_t(who), kHeadshots, 1);
      g_match.bots[size_t(who - 1)].kills++;
    }
    return true;
  });
}

void Aim(const Survival& s, const Bot& bot) {
  s.g.Call(kSetPedAccuracy, {bot.ped, uint32_t(42 + 26 * bot.skill) + 2 * s.Get(kWave)});
}

void HoldPlace(const Survival& s, const Bot& bot) {
  const Vec centre = s.Centre();
  s.g.Call(kSetPedCombatMovement, {bot.ped, 1});
  s.g.Call(kSetPedSphereDefensiveArea, {bot.ped, F(centre.x), F(centre.y), F(centre.z), F(s.Reach()), 0, 0});
}

// The guns the job gives to everyone at the start (func_83018: a bit each, 0 is armour), on top of their own.
constexpr uint32_t kKit = 1592501 + 40;
constexpr uint32_t kGuns[] = {0,          0x1B06D571, 0x5EF9FEC4, 0x22D8FE39, 0x13532244, 0x2BE6766B, 0x9D07F764, 0x7FD62962,
                              0xBFEFFF6D, 0x83BF0278, 0xAF113F99, 0x05FC3C11, 0x0C472FE2, 0x1D073A89, 0x7846A318, 0xE284C527};
constexpr uint32_t kSmall[] = {1, 2, 14, 3, 4, 13}, kLarge[] = {5, 11, 12, 15, 8, 9, 10, 6, 7};  // the best one last: it is in hand

bool Create(const Survival& s, uint32_t player) {
  const Game& g = s.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec centre = s.Centre(), own = g.Coords(g.Call(kPlayerPedId, {}));
  const float turn = 2.1f * float(player) + Random(-0.5f, 0.5f), away = Random(4.0f, 9.0f);
  const Vec around = Distance(own, centre) < 30 && !g.Dead(g.Call(kPlayerPedId, {})) ? own : centre;
  const Vec near = around + Vec{away * std::cos(turn), away * std::sin(turn), 0};
  Vec at;
  if (!SafePlace(g, near, at) || Distance(at, centre) > 40) at = around;
  const uint32_t ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(at.x), F(at.y), F(at.z), F(turn * 57.3f), 0, 0});
  if (!ped) return false;
  ShowTag(g, bot, false);
  RemoveBlip(g, bot);
  g.Delete(bot.ped);
  bot.ped = ped, bot.weapon = 0, bot.died_at = 0, bot.prey = 0, bot.doing = Doing::kNothing;
  DressUp(g, bot);
  MakeFighter(g, bot, g.Global(kGroups + player));
  g.Call(kSetPedCombatRange, {ped, 1});
  AgainstMany(g, ped);
  bot.most = 200 + int(std::clamp(bot.level, 60u, 100u)) * 128 / 100;  // with their rank, as the player's; ten waves are nothing for beginners
  g.Call(kSetPedMaxHealth, {ped, uint32_t(bot.most)}), g.Call(kSetEntityHealth, {ped, uint32_t(bot.most)});
  g.Call(kSetPedArmour, {ped, 100});
  const uint32_t kit = g.Global(kKit);
  for (uint32_t bit : kSmall)
    if (kit >> bit & 1) Arm(g, bot, kGuns[bit]);
  Arm(g, bot, OwnGun(g, bot));
  for (uint32_t bit : kLarge)
    if (kit >> bit & 1) Arm(g, bot, kGuns[bit]);
  HoldPlace(s, bot);
  Aim(s, bot);
  AddBlip(g, bot, ped, 3, 0.7f);
  return true;
}

// Between two waves: a place of their own around the middle.
void TakePlace(const Survival& s, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 12000) return;
  const float turn = 2.1f * float(player) + Random(-0.8f, 0.8f), away = Random(0.2f, 0.6f) * s.Reach();
  const Vec to = s.Centre() + Vec{away * std::cos(turn), away * std::sin(turn), 0};
  WalkTo(s.g, bot, to, now);
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
}

void Defend(const Survival& s, uint32_t player, uint32_t now) {
  const Game& g = s.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped), centre = s.Centre();
  if (!g_hold.hunting && Distance2D(at, centre) > 2.0f * s.Reach()) {
    if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 3500) return;
    WalkTo(g, bot, centre, now);
    bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    return;
  }
  // Behind their cover with nobody in view they are only waited out: whom they can see comes first, and when there is
  // nobody for a while and some are close, one of them goes out to where they see them.
  struct Look {
    uint32_t saw_at = 0, out_until = 0;
  };
  static std::array<Look, kMaxPlayers> looks{};
  Look& look = looks[player];
  const auto sees = [&](uint32_t ped) { return g.Call(kHasEntityClearLosToEntity, {bot.ped, ped, 17}) != 0; };
  const bool gone = !bot.prey || !g.Exists(bot.prey) || g.Dead(bot.prey), in_view = !gone && sees(bot.prey);
  if (in_view || !look.saw_at || g_hold.hunting) look.saw_at = std::max(now, 1u);
  const uint32_t vest = g.Call(kGetPedArmour, {bot.ped});
  if (look.out_until && (gone || in_view || g_hold.hunting || vest < 30 || int32_t(now - look.out_until) > 0)) {
    look.out_until = 0, look.saw_at = std::max(now, 1u);
    if (!g_hold.hunting) HoldPlace(s, bot), bot.doing = Doing::kNothing;
  }
  if (look.out_until) return GoFor(g, bot, bot.prey, now);
  if (!gone && now - bot.chosen_at < (g_hold.hunting ? 12000u : in_view ? 6000u : 2000u) && (g_hold.hunting || bot.doing == Doing::kFighting)) {
    if (g_hold.hunting) GoFor(g, bot, bot.prey, now);
    else LoadLive(g, bot, bot.prey);
    return;
  }
  uint32_t best = 0;
  float least = 1e9f;
  for (uint32_t ped : g_match.foes) {
    if (g.Dead(ped)) continue;
    const float away = Distance(g.Coords(ped), at);
    float cost = away * Random(0.8f, 1.25f);
    for (const Bot& other : g_match.bots) cost *= &other != &bot && other.prey == ped ? 1.3f : 1.0f;  // not all at one
    if (!g_hold.hunting && away < 90.0f && cost * 0.35f < least && sees(ped)) cost *= 0.35f, look.saw_at = std::max(now, 1u);
    if (cost < least) least = cost, best = ped;
  }
  bot.chosen_at = now;
  if (!best) {
    bot.prey = 0;
    TakePlace(s, player, now);
    return;
  }
  if (g_hold.hunting) return GoFor(g, bot, best, now);
  const bool strong = int(g.Call(kGetEntityHealth, {bot.ped})) > 100 + (bot.most - 100) / 2 && vest > 60;
  bool alone = true;
  int there = 0;  // nobody runs into a whole group of them
  for (uint32_t ped : g_match.foes) there += !g.Dead(ped) && Distance(g.Coords(ped), g.Coords(best)) < 20.0f;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) alone &= p == player || !looks[p].out_until;
  if (alone && strong && there <= 2 && now - look.saw_at > 6000 && Distance2D(g.Coords(best), centre) < 1.6f * s.Reach()) {
    look.out_until = std::max(now + 10000, 1u);
    g.Call(0x82D0F628 /* REMOVE_PED_DEFENSIVE_AREA */, {bot.ped, 0});
    g.Call(kSetPedCombatMovement, {bot.ped, 2});
    bot.doing = Doing::kNothing;
    return GoFor(g, bot, best, now);
  }
  if (best == bot.prey && bot.doing == Doing::kFighting) return;
  LoadLive(g, bot, best);
  g.Call(kTaskCombatPed, {bot.ped, best, 0, 16});
  bot.prey = best, bot.doing = Doing::kFighting, bot.tasked_at = now;
}

// Some of the attackers stay behind a wall or lose their way, and the wave does not end before the
// last one is dead. When nobody has died for a while the computer players go out and look for them.
void GoOut(const Survival& s, uint32_t now) {
  int alive = 0, near = 0;
  for (const uint32_t ped : g_match.foes)
    if (!s.g.Dead(ped)) alive++, near += Distance2D(s.g.Coords(ped), s.Centre()) < 2.0f * s.Reach();
  const bool quiet = now - g_match.stage_at > 60000 && now - g_hold.kill_at > (alive <= 3 ? 10000u : 35000u);
  const bool hunting = alive && (quiet || (g_hold.hunting && (alive <= 6 || !near)));  // until others are at the place again
  if (hunting == g_hold.hunting) return;
  g_hold.hunting = hunting;
  REXLOG_INFO("[online] survival: {} left, {}", alive, hunting ? "the computer players go out" : "they come back");
  for (Bot& bot : g_match.bots) {
    if (!bot.ped || bot.died_at) continue;
    bot.doing = Doing::kNothing;
    if (!hunting) { HoldPlace(s, bot); continue; }
    s.g.Call(0x82D0F628 /* REMOVE_PED_DEFENSIVE_AREA */, {bot.ped, 0});
    s.g.Call(kSetPedCombatMovement, {bot.ped, 2});
  }
}

uint32_t FinalScore(const Survival& s, uint32_t p, uint32_t now) {
  const uint32_t waves = s.Get(kResult) == 1 ? 10 : s.Get(kWave) - 1;
  const int time = int(waves) * (2500 - int((now - g_match.began_at) / 1000));
  return s.Slot(p, kKills) * 100 + s.Slot(p, kHeadshots) * 200 + s.Slot(p, kVehicles) * 400 +
         uint32_t(std::max(0, time)) + (s.Slot(p, kDeaths) ? 0 : 5000);
}

}  // namespace

void SurvivalTick(const Game& g) {
  const Survival s{{g}};
  const uint32_t stage = s.Get(kHostStage), own_main = s.Slot(0, kMain), now = g.Call(kGetNetworkTime, {});
  const uint32_t count = uint32_t(g_match.bots.size());
  if (!count) return;
  g_match.side = {};
  if (g_hold.thread_id != g_match.thread_id) g_hold = {}, g_hold.thread_id = g_match.thread_id;
  const bool new_stage = stage != g_match.stage;
  if (new_stage) {
    REXLOG_INFO("[online] survival stage {} wave {} result {}", stage, s.Get(kWave), s.Get(kResult));
    g_match.stage = stage, g_match.stage_at = now;
    if (stage == kFight && !g_match.began_at) g_match.began_at = now;
  }
  for (uint32_t p = 1; p <= count; p++) {
    Bot& bot = g_match.bots[p - 1];
    Present(g, p);
    g.SetGlobal(PlayerInfo(p) + 103, 0);
    s.Slot(p, kMain, own_main >= 6 ? own_main : 2);
    s.Slot(p, kIdle, 0);
    uint32_t bits = (s.Slot(p, kBits) | kPlaced | kReady | kFighter) & ~(kLeft | kLate | kLate2 | kSummarySeen | kNextWave);
    if (stage == kPause) bits |= kNextWave;
    if (stage == kWaveDone && (now - g_match.stage_at > 1500 + 900 * p || s.Slot(0, kBits) & kSummarySeen)) bits |= kSummarySeen;
    s.Slot(p, kBits, bits);
    if (stage <= kWaiting) {
      for (uint32_t w : {kKills, kWaveKills, kVehicles, kDeaths, kHeadshots, kXp}) s.Slot(p, w, 0);
      s.Slot(p, kStage, kWaiting);
    } else {
      s.Slot(p, kStage, stage == kFight && bot.died_at ? uint32_t(kDown) : stage);
    }
    if (stage == kPause && new_stage) s.Slot(p, kWaveKills, 0);
  }

  if (stage >= kFight && stage <= kPause) SeeEnemies(s), CountKills(s, now);
  if ((stage == kFight || g_hold.hunting) && g_match.frame % 16 == 0) GoOut(s, now);
  if (stage != kTheEnd && own_main >= 2 && g_match.frame >= g_match.entity_wait && ModelsReady(g)) {
    for (uint32_t p = 1; p <= count; p++) {  // at the start, and those who fell in a wave after it
      const Bot& bot = g_match.bots[p - 1];
      if (bot.ped && !(bot.died_at && stage != kFight)) continue;
      g_match.entity_wait = g_match.frame + 4;
      Create(s, p);
      break;
    }
  }
  if (stage == kTheEnd) {
    if (!g_match.over) {
      g_match.over = true;
      REXLOG_INFO("[online] survival over: {} after wave {}", s.Get(kResult) == 1 ? "won" : "lost", s.Get(kWave));
      for (uint32_t p = 1; p <= count; p++) {
        Bot& bot = g_match.bots[p - 1];
        s.Slot(p, kScore, FinalScore(s, p, now)), s.Add(p, kXp, 100);
        ShowTag(g, bot, false);
        if (!g.Exists(bot.ped) || g.Dead(bot.ped)) continue;
        g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
        g.Call(kSetEntityInvincible, {bot.ped, 1});
        g.Call(kClearPedTasksImmediately, {bot.ped});
        g.Call(kTaskStandStill, {bot.ped, kNone});
      }
    }
    for (uint32_t p = 1; p <= count; p++) Votes(g, p);
    return;
  }

  for (uint32_t p = 1; p <= count; p++) {
    Bot& bot = g_match.bots[p - 1];
    if (!bot.ped || bot.died_at) continue;
    if (!g.Exists(bot.ped) || g.Dead(bot.ped)) {
      bot.died_at = now;
      if (stage == kFight) s.Add(p, kDeaths, 1);
      ShowTag(g, bot, false);
      RemoveBlip(g, bot);
      REXLOG_INFO("[online] {} is down in wave {}", bot.name, s.Get(kWave));
      continue;
    }
    if (stage == kPause && new_stage) {
      Aim(s, bot);
      g.Call(kSetPedArmour, {bot.ped, 100});  // there is time to put on another
      if (bot.packed_for == g_match.thread_id) bot.vests = std::min(10, bot.vests + 2);  // and to pick some up, as players do
      bot.doing = Doing::kNothing, bot.prey = 0;
    }
    if ((g_match.frame + p) % 8) continue;
    Recover(g, bot, now, 50 + bot.most / 2);
    Refresh(g, bot, now);
    if (Fetch(g, p, stage != kFight, now)) continue;
    if (stage == kFight) Defend(s, p, now);
    else if (stage == kPause) TakePlace(s, p, now);
    const Vec at = g.Coords(bot.ped);
    ShowTag(g, bot, Distance(at, g_match.viewer) < 80 && g.OnScreen(at, 0.6f));
  }
}

}  // namespace gtav::online::bots
