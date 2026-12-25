// gtav - a race to a point, agreed in the middle of free roam (from the interaction menu): whoever is
// there first gets everybody's stake; see online_bots.cpp.
//
// The script has no grid, no lap and no checkpoint. People who are near come to the start, put their
// money in, wait for the countdown and find their own way. So do these: they drive up in their own car
// one after the other, stop beside the player, and are a participant for the script from then on.

#include "online_bots_mission.h"

#include <rex/cvar.h>

REXCVAR_DECLARE(int32_t, gtav_online_bots);

namespace gtav::online::bots {

namespace {

// The host's: S84. Everybody's: S111, four words each after the count.
constexpr uint32_t kState = 84, kWinner = 86, kStart = 88, kFinish = 91, kBegan = 97, kStage = 106;
constexpr uint32_t kPeople = 111, kPersonSize = 4;
enum Person : uint32_t { kPersonState = 0, kStake = 2, kPersonStage = 3 };
enum Stage : uint32_t { kLobby = 0, kCountdown = 1, kRacing = 2, kResult = 3, kLeaving = 4 };
// Free roam's own script hears who has arrived, and writes it down here for the host.
constexpr uint32_t kSomebodyArrived = 2410912 + 26 + 45, kArrivedAt = 2410912 + 26 + 46 + 1;
constexpr uint32_t kMostStake = 262145 + 148, kStakeFactor = 262145 + 147;
constexpr uint32_t kIsSprint = 32;  // PlayerInfo +0, while in one

enum : uint32_t {
  kGetModelMaxSpeed = 0x82D322E8,
  kIsAnyVehicleNearPoint = 0x82D5F260,
};
constexpr uint32_t kBrake = 1;  // of TASK_VEHICLE_TEMP_ACTION

// The player, once a frame.
struct {
  uint32_t ped = 0, vehicle = 0;
  Vec at;
} g_you;

struct Racer {
  Vec place;                 // beside the start
  bool parked = false, off = false, home = false;
  uint32_t goes_at = 0, near_at = 0, near_since = 0;
  float nearest = 1e9f, pace = 1;
};

struct Sprint {
  uint32_t thread_id = 0;
  bool checked = false, odd = false, released = false;
  std::vector<Bot> waiting;  // on their way to the player, nobody has seen them yet
  uint32_t next_at = 0, model = 0;
  std::array<Racer, kMaxPlayers> racers{};
  int told = -1;
} g_sprint;

uint32_t PersonAt(uint32_t player, Person field) { return kPeople + 1 + kPersonSize * player + field; }

// What the script would let someone of that rank put in for such a distance.
uint32_t Stake(const Game& g, int level, float distance) {
  const float factor = g.GlobalFloat(kStakeFactor), far = distance > 1000 ? distance / 1000 : distance;
  const float base = std::round(float(std::clamp(level, 10, 40) * 4) * far * 0.25f / 25.0f) * 25.0f;
  return std::max(uint32_t(std::lround(50.0f * factor)), std::min(uint32_t(std::lround(base * factor)), g.Global(kMostStake)));
}

// Something as fast as what the player has, or a street car when they are on foot.
uint32_t CarFor(const Game& g) {
  static constexpr uint32_t kCars[] = {Joaat("sultan"), Joaat("buffalo"), Joaat("dominator"), Joaat("fusilade"), Joaat("schafter2"), Joaat("gauntlet"), Joaat("sentinel"),
                                       Joaat("penumbra"), Joaat("jackal"), Joaat("feltzer2"), Joaat("ninef"), Joaat("rapidgt"), Joaat("banshee"), Joaat("comet2"),
                                       Joaat("coquette"), Joaat("carbonizzare"), Joaat("surano"), Joaat("jester"), Joaat("cheetah"), Joaat("infernus")};
  const float own = g_you.vehicle ? AsFloat(g.Call(kGetModelMaxSpeed, {g.Call(kGetEntityModel, {g_you.vehicle})})) : 0.0f;
  std::vector<uint32_t> fit;
  for (const float slack : {3.0f, 8.0f, 1e9f}) {
    for (uint32_t model : kCars)
      if (g.Call(kIsModelInCdimage, {model}) && (own < 20 || std::fabs(AsFloat(g.Call(kGetModelMaxSpeed, {model})) - own) < slack)) fit.push_back(model);
    if (fit.size() > 2) break;
  }
  return fit.empty() ? Joaat("sultan") : fit[size_t(Random(int(fit.size())))];
}

// On a road some way off, out of sight, and where they will stop beside the player.
bool Comes(const Game& g, Bot& bot, Racer& racer) {
  const uint32_t out = g.Scratch();
  const auto road = [&](const Vec& near, Vec& at, float& heading) {
    if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(near.x), F(near.y), F(near.z), out, out + 12, 1, F(3.0f), 0})) return false;
    at = {AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    heading = AsFloat(rd(g.base, out + 12));
    return true;
  };
  Vec at;
  float heading = 0;
  bool found = false;
  for (int tries = 0; tries < 8 && !found; tries++) {
    const float angle = Random(0.0f, 6.2832f), away = Random(70.0f, 170.0f);
    if (!road(g_you.at + Vec{std::cos(angle) * away, std::sin(angle) * away, 0}, at, heading)) continue;
    const float off = Distance2D(at, g_you.at);
    found = off > 50 && off < 230 && std::fabs(at.z - g_you.at.z) < 30 && !g.OnScreen(at, 4.0f) && !g.Call(kIsAnyVehicleNearPoint, {F(at.x), F(at.y), F(at.z), F(6.0f)});
  }
  if (!found) return false;
  const size_t place = g_match.bots.size();
  for (float away = 9.0f + 7.0f * float(place); away < 70; away += 6.0f) {  // the nearest free bit of road
    float turned = 0;
    const float angle = 2.4f * float(place) + 0.1f * away;
    if (!road(g_you.at + Vec{std::cos(angle) * away, std::sin(angle) * away, 0}, racer.place, turned)) continue;
    bool free = Distance2D(racer.place, g_you.at) > 6;
    for (size_t i = 0; i < place; i++) free = free && Distance2D(g_sprint.racers[i + 1].place, racer.place) > 6.5f;
    if (free) break;
  }
  const uint32_t model = g_sprint.model;
  bot.vehicle = g.Call(kCreateVehicle, {model, F(at.x), F(at.y), F(at.z + 0.4f), F(heading), 0, 0});
  if (!bot.vehicle) return false;
  bot.ped = g.Call(kCreatePedInsideVehicle, {bot.vehicle, 26, bot.woman ? kWoman : kMan, kNone, 0, 0});
  if (!bot.ped) {
    g.Delete(bot.vehicle);
    return false;
  }
  bot.vehicle_model = model, bot.doing = Doing::kNothing;
  Customise(g, bot.vehicle, model);
  g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
  g.Call(kSetVehicleEngineOn, {bot.vehicle, 1, 1});
  g.Call(kSetModelAsNoLongerNeeded, {model});
  DressUp(g, bot);
  PutOnHelmet(g, bot);
  g.Call(kSetPedRelationshipGroupHash, {bot.ped, Joaat("CIVMALE")});
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  g.Call(kSetDriverAbility, {bot.ped, F(1.0f)});
  g.Call(kSetDriverAggressiveness, {bot.ped, F(0.4f + 0.5f * bot.skill)});
  AddBlip(g, bot, bot.ped, 0, 0.8f);
  return true;
}

// One after the other, as people do who have seen the invitation.
void Gather(const Game& g, uint32_t now) {
  Sprint& s = g_sprint;
  if (s.waiting.empty() || int32_t(now - s.next_at) < 0) return;
  if (!s.model) s.model = CarFor(g);
  if (!ModelsReady(g, {s.model})) return;
  Bot bot = s.waiting.front();
  Racer& racer = s.racers[g_match.bots.size() + 1];
  racer = {};
  if (!Comes(g, bot, racer)) {
    s.next_at = now + 700;
    return;
  }
  s.waiting.erase(s.waiting.begin());
  g_match.bots.push_back(bot);
  s.model = 0, s.next_at = now + uint32_t(900 + Random(2500));
  REXLOG_INFO("[online] sprint: {} comes to the start, {:.0f} m away", bot.name, Distance(g.Coords(bot.ped), g_you.at));
}

// To their place, and there they wait. Whoever is still on the way when it begins, begins from there.
void WaitAtStart(const Game& g, uint32_t player, uint32_t now, bool counting) {
  Bot& bot = g_match.bots[player - 1];
  Racer& racer = g_sprint.racers[player];
  const float away = Distance2D(g.Coords(bot.vehicle), racer.place);
  if (!counting && !racer.parked && away > 5) {
    DriveTo(g, bot, racer.place, away > 40 ? 15.0f : 6.0f, false, now);
    return;
  }
  if (racer.parked && bot.doing == Doing::kStopping && now - bot.tasked_at < 20000) return;
  racer.parked = true;
  g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, kBrake, 30000});
  bot.doing = Doing::kStopping, bot.tasked_at = now;
}

void Arrives(const Game& g, uint32_t player, uint32_t now) {
  const View v{g};
  Racer& racer = g_sprint.racers[player];
  racer.home = true;
  const uint32_t took = std::max(1u, now - v.Get(kBegan));
  g.SetGlobal(kArrivedAt + player, took), g.SetGlobal(kSomebodyArrived, 1);
  REXLOG_INFO("[online] sprint: {} is there after {:.1f} s, the player has {:.0f} m to go", g_match.bots[player - 1].name, float(took) / 1000, Distance2D(g_you.at, {v.GetFloat(kFinish), v.GetFloat(kFinish + 1), 0}));
}

// All out to the finish, by whatever way they think best.
void RaceOn(const Game& g, uint32_t player, uint32_t now) {
  const View v{g};
  Bot& bot = g_match.bots[player - 1];
  Racer& racer = g_sprint.racers[player];
  const Vec finish{v.GetFloat(kFinish), v.GetFloat(kFinish + 1), v.GetFloat(kFinish + 2)};
  if (!racer.goes_at) racer.goes_at = now + uint32_t(150 + 900 * (1.0f - bot.skill)), racer.near_at = now;
  if (int32_t(now - racer.goes_at) < 0) return;
  if (!racer.off) racer.off = true, bot.doing = Doing::kNothing;
  const Vec at = g.Coords(bot.ped);
  const float away = Distance2D(at, finish);
  if (!racer.home && away < 6.8f && std::fabs(at.z - finish.z) < 22) Arrives(g, player, now);
  if (racer.home) {
    if (bot.doing != Doing::kStopping) {
      const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
      if (in) g.Call(kTaskVehicleTempAction, {bot.ped, in, kBrake, 30000});
      else g.Call(kClearPedTasks, {bot.ped});
      bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
    return;
  }
  if (away < racer.nearest - 4) racer.nearest = away, racer.near_at = now;
  const Mission m{{g}};  // only for the ways that are shared with the jobs
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  // Cars do not get everywhere: the last bit on foot.
  if (away < 90 && now - racer.near_at > 9000) {
    if (in) {
      if (bot.doing != Doing::kStopping || now - bot.tasked_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, in, 256}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    } else if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 3500) {
      WalkTo(g, bot, finish, now), bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    }
    return;
  }
  if (!in) {
    if (BackIn(g, bot, now)) return;
    bot.boarding_at = 0;
    if (TakesCar(m, player, finish, now)) return;  // wrecked: another one
    if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 3500) WalkTo(g, bot, finish, now), bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    return;
  }
  bot.boarding_at = 0;
  if (in != bot.vehicle) bot.vehicle = in, bot.vehicle_model = g.Call(kGetEntityModel, {in}), bot.doing = Doing::kNothing;
  // Good drivers use what the car has. Far behind they try harder, far ahead they take fewer risks;
  // who flies has no use for that.
  const float lead = Distance2D(g_you.at, finish) - away;
  const float pace = g_you.vehicle && Flies(g, g_you.vehicle) ? 1.0f : lead > 250 ? std::max(0.85f, 1.0f - (lead - 250) / 3000) : lead < -200 ? std::min(1.12f, 1.0f - (lead + 200) / 3000) : 1.0f;
  if (std::fabs(pace - racer.pace) > 0.03f) {
    racer.pace = pace;
    g.Call(kSetVehicleCheatPowerIncrease, {bot.vehicle, F(std::max(1.0f, pace))});
    if (bot.doing == Doing::kElsewhere) bot.tasked_at = now - 60000;  // told anew
  }
  const float most = AsFloat(g.Call(kGetModelMaxSpeed, {bot.vehicle_model}));
  const float speed = std::max(24.0f, (0.74f + 0.24f * bot.skill) * pace * most);
  if (away < 110 && std::fabs(at.z - finish.z) < 9 && now - racer.near_at < 4000) {  // near, and still getting nearer
    // Across the line, not up to it.
    const Vec beyond = finish + (finish - at) * (14.0f / std::max(1.0f, away));
    if (bot.doing == Doing::kGoing && now - bot.tasked_at < 4000) return;
    constexpr uint32_t kThrough = 4 | 8 | 16 | 32 | 256 | 512 | 1u << 18 | 1u << 21;
    g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(beyond.x), F(beyond.y), F(finish.z), F(std::min(speed, 26.0f)), F(1.0f), 0, kThrough, F(3.0f), F(40.0f)});
    bot.doing = Doing::kGoing, bot.tasked_at = now;
    return;
  }
  RoadTo(g, bot, finish, speed, now);
}

}  // namespace

void SprintTick(const Game& g) {
  Sprint& s = g_sprint;
  const View v{g};
  if (s.thread_id != g_match.thread_id) {
    s = {};
    s.thread_id = g_match.thread_id;
    s.waiting = std::move(g_match.bots);
    g_match.bots.clear();
  }
  if (s.odd || !g.HasGlobal(kArrivedAt)) return;
  if (!s.checked) {
    if (v.Get(kPeople) != uint32_t(kMaxPlayers)) {
      if (!v.Get(kPeople)) return;  // it has not begun yet
      s.odd = true;
      REXLOG_WARN("[online] sprint: the script is not as expected ({})", v.Get(kPeople));
      return;
    }
    s.checked = true;
    s.next_at = g.Call(kGetNetworkTime, {}) + 1500;
  }
  const uint32_t now = g.Call(kGetNetworkTime, {}), stage = v.Get(kStage);
  g_you.ped = g.Call(kPlayerPedId, {}), g_you.at = g.Coords(g_you.ped), g_you.vehicle = g.Call(kGetVehiclePedIsIn, {g_you.ped, 0});
  const uint32_t own_state = v.Get(PersonAt(0, kPersonState)), own_stage = v.Get(PersonAt(0, kPersonStage));
  if (own_state >= 2 || own_stage >= kLeaving) {  // over, or the player has gone
    if (!s.released)
      for (uint32_t p = 1; p <= g_match.bots.size(); p++) Release(g, g_match.bots[p - 1], true);
    s.released = true;
    return;
  }
  if (stage == kLobby && v.Get(kState) <= 1) Gather(g, now);
  KeepWorld(g, now);
  const float way = Distance2D({v.GetFloat(kStart), v.GetFloat(kStart + 1), 0}, {v.GetFloat(kFinish), v.GetFloat(kFinish + 1), 0});
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    Bot& bot = g_match.bots[p - 1];
    Present(g, p);
    g.SetGlobal(PlayerInfo(p), stage == kLobby ? kNone : kIsSprint);
    v.Set(PersonAt(p, kPersonState), 1);
    if (stage == kLobby) v.Set(PersonAt(p, kStake), Stake(g, bot.level, way));
    v.Set(PersonAt(p, kPersonStage), stage == kLobby ? kLobby : std::min<uint32_t>(own_stage, kResult));
    if (!g.Exists(bot.ped)) continue;
    if (g.Dead(bot.ped)) {
      if (bot.blip) {
        RemoveBlip(g, bot), ShowTag(g, bot, false);
        REXLOG_INFO("[online] sprint: {} is dead and out of it", bot.name);
      }
      continue;
    }
    const Vec at = g.Coords(bot.ped);
    ShowTag(g, bot, Distance(at, g_match.viewer) < 90.0f && g.OnScreen(at, 0.6f));
    if (stage == kLobby || own_stage < kRacing) WaitAtStart(g, p, now, stage != kLobby);
    else RaceOn(g, p, now);
  }
  if (const int winner = int(v.Get(kWinner)); stage >= kRacing && winner != s.told) {
    s.told = winner;
    const Bot* who = winner > 0 ? BotAt(uint32_t(winner)) : nullptr;
    const std::string name = who ? who->name : winner == 0 ? "the player" : "nobody";
    REXLOG_INFO("[online] sprint: {} has won", name);
  }
}

}  // namespace gtav::online::bots
