// gtav - in a job the crew does together the player can change places with anybody of it, with story mode's character
// wheel: the crew is on it, each with their part of the job. The bodies stay where they are and go on with what they
// do; who is in them changes, and with that whose part of the job is whose. The computer player of the chosen body
// takes over the one the player leaves. When the job is over everybody is themselves again.
//
// The game's own command for it (CHANGE_PLAYER_PED) knows about network games. The job's script looks at every use up
// which team somebody is on, in their slot, so that is all it has to be told.
#include "online_bots_errands.h"
#include "online_bots_mission.h"
#include "native/renderer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace gtav::online::bots {

// "debug swap N" and "debug wheel N", with gtav_debug_commands only.
std::atomic<int> g_swap_asked{-1}, g_wheel_shown{-1};

namespace {

// How wide a face is, and how far from the middle in the upper place, at the sides and in the lower one, in the
// graphic's own measure (the wheel is 126 wide); and how high the two lines over it are.
constexpr std::array<float, 6> kWheel{92.0f, 29.5f, 34.0f, 35.0f, 0.13f, 0.163f};

enum : uint32_t {
  kChangePlayerPed = 0x82D132E8,
  kIsHelpShown = 0x82C81660,
  kBeginHelp = 0x82C80798,
  kEndHelp = 0x82C807A8,
  kIsScreenFadedIn = 0x82C766B0,
  kIsHeadBlendFinished = 0x82D0ECF0,
  kGetPedDrawable = 0x82D0E970,
  kGetPedTexture = 0x82D0E9B0,
  kStartPlayerSwitch = 0x82D1AAD8,
  kStopPlayerSwitch = 0x82CD7530,
  kIsSwitchSafe = 0x82CF11B0,
  kIsSwitchOn = 0x82CF1220,
  kIdealSwitch = 0x82CF1278,
  kSwitchState = 0x82CF12B8,
  kShortSwitchState = 0x82CF12D0,
  kSetPlayerTeam = 0x82CE8838,
  kSetEntityAsMissionEntity = 0x82CACA20,
  kSetPedAsGroupLeader = 0x82D0D570,
  kGetPedMaxHealth = 0x82D0E0D8,
  kIsPlayerControlOn = 0x82CE9818,
  kIsPauseMenuActive = 0x82C835F0,
  kIsCutscenePlaying = 0x82C78AA0,
  kGetParachuteState = 0x82D0CD48,
  kRemoveWeaponFromPed = 0x82D57638,
  kSetPedAmmo = 0x82D5CD78,
  kGetAmmo = 0x82D574F8,
  kHasPedGotWeapon = 0x82D5C080,
  kRegisterHeadshot = 0x82D117C0,
  kGetPlayerName = 0x82CE8848,
  kUnregisterHeadshot = 0x82CE6F58,
  kHeadshotReady = 0x82CE6FE0,
  kHeadshotTexture = 0x82CE7028,
  kDisableAllControls = 0x82CE4548,
  kDisableControl = 0x82CE4528,
  kControlPressed = 0x82CE3F60,
  kDisabledControlPressed = 0x82CE41B0,
  kDisabledControlNormal = 0x82CE4288,
  kRequestMovie = 0x82C7E650,
  kMovieLoaded = 0x82C7E690,
  kMovieNoLongerNeeded = 0x82C7E750,
  kBeginMethod = 0x82C7E900,
  kEndMethod = 0x82C6AE68,
  kAddInt = 0x82C7EAC0,
  kAddBool = 0x82C7EAE0,
  kAddName = 0x82C7EB08,
  kDrawMovie = 0x82CA0F60,
  kDrawRect = 0x82CA0778,
  kGfxAlign = 0x82C7CDD8,
  kGfxAlignParams = 0x82C7CDF8,
  kResetGfxAlign = 0x82C6AC78,
  kWidescreenFormat = 0x82C82768,
  kGetSafeZone = 0x82C7CE28,
  kAlignGraphics = 0x82C7CDD8,
  kAlignOffsets = 0x82C7CDF8,
  kAlignGraphicsReset = 0x82C6AC78,
  kHideHudThisFrame = 0x82C82F08,
  kShowsWheel = 0x82C82910,
  kPlaySoundFrontend = 0x82C719A8,
  kPlaySound = 0x82C71970,
  kStopSound = 0x82C71AC0,
  kGetSoundId = 0x82C71918,
  kReleaseSoundId = 0x82C71958,
  kSetAudioFlag = 0x82C72F98,
  kStartAudioScene = 0x82C72B20,
  kStopAudioScene = 0x82C72B78,
  kSetTimeScale = 0x82C86EE8,
  kPlayEffect = 0x82C7EEA8,
  kStopEffect = 0x82C7EF20,
  kSetTextFont = 0x82C81388,
  kSetTextScale = 0x82C812B8,
  kSetTextColour = 0x82CA1EE0,
  kSetTextCentre = 0x82C812D8,
  kSetTextShadow = 0x82C6C300,
  kBeginText = 0x82C80640,
  kEndText = 0x82C80688
};

constexpr uint32_t kEverybody = 4;  // the wheel has four places
constexpr int kNobody = -1;
constexpr uint32_t kShort = 3;      // the kind of flight for somebody close by

struct Swap {
  uint32_t match = 0;                       // the job it belongs to
  std::array<uint8_t, kMaxPlayers> body{};  // whose body somebody is in: a place in the job, 0 = the player's
  std::vector<uint32_t> lent;               // guns the player's own body was given for the time somebody else is in it
  std::vector<std::pair<uint32_t, uint32_t>> ammo;  // and what was left in its own
  // On the way to somebody: the camera.
  uint32_t to = 0, since = 0, type = 0;
  bool traded = false;
  bool ever = false;            // they have changed places in this job
  uint32_t left = 0, left_at = 0, left_step = 0;  // who has the body they were in last
  struct Seat {
    uint32_t ped = 0, vehicle = 0, seat = 0;
  };
  std::array<Seat, 2> seats;  // where the two sat when they changed places
  uint32_t drives_on = 0;       // they still steer what the player is in now, since when
  // The look of the body the player is in, see KeepLook.
  uint32_t wears = 0, faced_at = 0, looked_at = 0;
  std::array<std::array<uint32_t, 2>, 12> worn{};
  // The wheel.
  uint32_t movie = 0, held_since = 0, began = 0;
  bool open = false, told = false;
  // As in story mode: the colours of the screen, the sound and the slow time that go with it.
  bool shines = false, flies = false;
  uint32_t hum = kNone, paced_at = 0;
  float pace = 1.0f;
  int chosen = kNobody, marked = kNobody;  // places on it
  std::array<uint32_t, kEverybody> picture{}, pictured{};
  uint32_t pictures_at = 0;
  // What the wheel's graphic has been given: which face at which place, and the bar for a name there, by its number.
  std::array<uint32_t, kEverybody> faced{}, bar{}, loads{};
  uint32_t ready_since = 0;
} s;

void Fresh() {
  if (s.match == g_match.thread_id) return;
  s = {};
  s.match = g_match.thread_id;
  for (size_t i = 0; i < s.body.size(); i++) s.body[i] = uint8_t(i);
}

bool AnySwapped() {
  for (size_t i = 0; i <= g_match.bots.size() && i < s.body.size(); i++)
    if (s.body[i] != i) return true;
  return false;
}

// Who is in somebody's body now.
uint32_t WhoIsIn(uint32_t body) {
  for (uint32_t i = 0; i <= g_match.bots.size(); i++)
    if (s.body[i] == body) return i;
  return 0;
}

// The gun a computer player takes in hand in the player's own body, and what is put right when the player is back.
void ArmOwnBody(const Mission& m, Bot& bot, int team) {
  const Game& g = m.g;
  bool armour = false;
  bot.weapon = 0;
  for (const uint32_t gun : GunsOf(m, team, bot, armour)) {
    if (!g.Call(kHasPedGotWeapon, {bot.ped, gun, 0})) s.lent.push_back(gun);
    else s.ammo.emplace_back(gun, g.Call(kGetAmmo, {bot.ped, gun}));
    Arm(g, bot, gun);
  }
}

void PutGunsRight(const Game& g, uint32_t ped) {
  for (const uint32_t gun : s.lent) g.Call(kRemoveWeaponFromPed, {ped, gun});
  for (const auto& [gun, left] : s.ammo) {
    g.Call(kSetPedInfiniteAmmo, {ped, 0, gun});
    if (int32_t(left) >= 0) g.Call(kSetPedAmmo, {ped, gun, left});
  }
  s.lent.clear(), s.ammo.clear();
}

void KeepsGoing(const Game& g, uint32_t ped);

decltype(s.seats)::value_type SeatNow(const Game& g, uint32_t ped) {
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {ped, 0});
  for (int seat = -1; in && seat < 15; seat++)
    if (g.Call(kGetPedInVehicleSeat, {in, uint32_t(seat), 0}) == ped) return {ped, in, uint32_t(seat)};
  return {};
}

// The game can put somebody out of what they sit in when the player leaves or takes their body, up in the air too.
void KeepsSeats(const Game& g) {
  constexpr uint32_t kAtOnce = 400, kOnTheWay = 2500, kIsPedSittingInVehicle = 0x82D0C6D8;
  if (!s.ever || !s.left_at) return;
  const uint32_t after = g.Call(kGetNetworkTime, {}) - s.left_at;
  if (after > kOnTheWay) return void(s.seats = {});
  for (const auto& [ped, vehicle, seat] : s.seats) {
    if (!ped || !g.Exists(ped) || g.Dead(ped) || !g.Exists(vehicle) || g.Dead(vehicle)) continue;
    const bool moves = AsFloat(g.Call(kGetEntitySpeed, {vehicle})) > 3.0f || (Flies(g, vehicle) && AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) > 4.0f);
    const uint32_t there = g.Call(kGetPedInVehicleSeat, {vehicle, seat, 0});
    if ((after > kAtOnce && !moves) || (there && there != ped)) continue;
    if (there && (g.Call(kIsPedSittingInVehicle, {ped, vehicle}) || after < 100)) continue;  // half in it nothing they are told reaches them
    g.Call(kSetPedIntoVehicle, {ped, vehicle, seat});
    if (seat == kNone && ped != g.Call(kPlayerPedId, {})) KeepsGoing(g, ped);
    REXLOG_INFO("[online] {} was out of seat {} {} ms after the change and sits there again", ped == g.Call(kPlayerPedId, {}) ? "the player" : "the one left behind", int(seat), after);
  }
}

// The player into the body of computer player `p`, and that one into the player's. `m` is null when the job's script is gone.
bool Trade(const Game& g, const Mission* m, uint32_t p) {
  Bot& bot = g_match.bots[p - 1];
  const uint32_t mine = g.Call(kPlayerPedId, {}), theirs = bot.ped;
  if (!g.Exists(theirs) || !g.Exists(mine) || mine == theirs) return false;
  const uint32_t health = g.Call(kGetEntityHealth, {mine}), armour = g.Call(kGetPedArmour, {mine}), most = g.Call(kGetPedMaxHealth, {mine});
  // With the computer player's guns the player has to reload and look after what is left, as with their own.
  std::vector<uint32_t> guns;
  if (m && s.body[p] != 0) {
    bool vest = false;
    guns = GunsOf(*m, g_match.side[p], bot, vest);
  }
  if (m) DropErrand(*m, p);
  ForgetPilot(p), ForgetAir(p), ForgetAssaults(p), ForgetWay(p);
  ShowTag(g, bot, false), RemoveBlip(g, bot);
  g.Call(kRemovePedFromGroup, {theirs});
  g.Call(kSetBlockingOfNonTemporaryEvents, {theirs, 0});
  g.Call(kSetEntityInvincible, {theirs, 0});
  s.seats = {SeatNow(g, mine), SeatNow(g, theirs)};
  g.Call(kChangePlayerPed, {0, theirs, 1, 0});
  if (g.Call(kPlayerPedId, {}) != theirs) {
    REXLOG_WARN("[online] the player could not take the place of {}", bot.name);
    return false;
  }
  g.Call(kSetEntityAsMissionEntity, {mine, 1, 1});  // or it is taken for a passer-by and goes
  g.Call(kSetPedAsGroupLeader, {theirs, g.Call(kGetPlayerGroup, {0})});
  g.Call(kRemovePedFromGroup, {mine});  // it would get out of what it sits in to follow the player
  if (s.body[p] == 0) PutGunsRight(g, theirs);  // back in their own
  for (const uint32_t gun : guns) {
    constexpr uint32_t kPlenty = 450;
    if (!g.Call(kHasPedGotWeapon, {theirs, gun, 0})) continue;
    g.Call(kSetPedInfiniteAmmo, {theirs, 0, gun});
    g.Call(kSetPedAmmo, {theirs, gun, kPlenty});
  }
  std::swap(s.body[0], s.body[p]);
  s.wears = theirs, s.faced_at = s.looked_at = 0;
  std::swap(g_match.side[0], g_match.side[p]);
  bot.ped = mine, bot.vehicle = 0, bot.vehicle_model = 0, bot.lent = false, bot.boarding_at = 0, bot.doing = Doing::kNothing;
  bot.loud = -1, bot.posted = false, bot.target_player = -1, bot.prey = 0, bot.died_at = 0, bot.down_at = 0;
  if (!m) return true;
  ForgetWheels(g, p);
  s.ever = true, s.left = p, s.left_at = g.Call(kGetNetworkTime, {}), s.left_step = 0;
  HandOver(*m, p, theirs);
  const int team = g_match.side[p], own = g_match.side[0];
  constexpr uint32_t kOwnTeam = 1573468, kTeamGroups = 1573486;
  for (const uint32_t who : {0u, p}) {
    m->Slot(who, Mission::kTeam, uint32_t(g_match.side[who]));
    g.SetGlobal(PlayerInfo(who) + 103, uint32_t(g_match.side[who]));
  }
  g.SetGlobal(kOwnTeam, uint32_t(own));
  g.Call(kSetPlayerTeam, {0, uint32_t(own)});
  g.Call(kSetPedRelationshipGroupHash, {theirs, g.Global(kTeamGroups + uint32_t(own))});
  // What one of the bodies carries is with whoever is in it now.
  constexpr uint32_t kHolder = 12191, kObjects = 10420;
  for (uint32_t o = 0; o < std::min(m->Get(kObjects), 16u); o++)
    if (const uint32_t holder = m->Get(kHolder + o); holder == 0 || holder == p) m->Set(kHolder + o, holder ? 0 : p);
  // What the script does when a rule is new it does again: the words, the marks on the map.
  for (const uint32_t seen : {490u, 4039u, 4985u, 7218u, 7219u}) m->Set(seen, kNone);
  // The one who has the player's body now fights as they did before, with what health that one has.
  CoopBody(*m, bot);
  if (s.body[p] == 0) ArmOwnBody(*m, bot, team);
  else {
    bot.weapon = 0;
    bool vest = false;
    for (const uint32_t gun : GunsOf(*m, team, bot, vest)) Arm(g, bot, gun);
  }
  bot.most = int(std::max(most, 200u));
  g.Call(kSetPedMaxHealth, {mine, uint32_t(bot.most)}), g.Call(kSetEntityHealth, {mine, health}), g.Call(kSetPedArmour, {mine, armour});
  bot.health = int(health);
  KeepsSeats(g);
  return true;
}

// Whoever comes back to life as the player gets a new body, for which the game only knows the player's own clothes; and it
// drops the face of a body that was not the player's at first, but waits for it, with a black screen, before anybody comes
// back to life. In somebody else's body the look is seen to here.
void KeepLook(const Game& g, uint32_t now) {
  if (!s.body[0]) return;
  const uint32_t ped = g.Call(kPlayerPedId, {});
  if (ped == s.wears) {
    // What they have on now, a uniform or a mask of the job, too.
    if (!g.Dead(ped) && now - s.looked_at > 2000) {
      s.looked_at = now;
      for (uint32_t c = 0; c < s.worn.size(); c++) s.worn[c] = {g.Call(kGetPedDrawable, {ped, c}), g.Call(kGetPedTexture, {ped, c})};
    }
    if (g.Call(kIsHeadBlendFinished, {ped})) return;
    if (s.faced_at && now - s.faced_at < 8000) return;  // it takes a second or two; to begin again would be to never get it done
    s.faced_at = std::max(now, 1u);
    PutOnFace(g, ped, g_match.bots[s.body[0] - 1].look);
    return;
  }
  Bot body = g_match.bots[s.body[0] - 1];
  body.ped = ped;
  DressUp(g, body);
  for (uint32_t c = 1; c < s.worn.size() && s.looked_at; c++) g.Call(kSetPedComponentVariation, {ped, c, s.worn[c][0], s.worn[c][1], 0});
  REXLOG_INFO("[online] {}'s new body has their clothes on", body.name);
  s.wears = ped, s.faced_at = std::max(now, 1u), s.looked_at = std::max(now, 1u);
}

// ---- when ---------------------------------------------------------------------------------------

// Hands and eyes on something, on the way down, in a scene, dead: not now.
bool Free(const Mission& m) {
  const Game& g = m.g;
  const uint32_t ped = g.Call(kPlayerPedId, {});
  return !g_match.over && !m.Over() && !m.Lost() && !g.Dead(ped) && g.Call(kIsPlayerControlOn, {0}) && g.Call(kIsScreenFadedIn, {}) && !g.Call(kIsPauseMenuActive, {}) &&
         !g.Call(kIsCutscenePlaying, {}) && !g.Call(kIsSwitchOn, {}) && g.Call(kGetParachuteState, {ped}) == kNone;
}

bool MayGoTo(const Mission& m, uint32_t body) {
  const uint32_t p = WhoIsIn(body);
  if (!p || p > g_match.bots.size()) return false;
  const Bot& bot = g_match.bots[p - 1];
  return bot.ped && !bot.lifeless && !bot.died_at && !Jumps(p) && m.g.Exists(bot.ped) && !m.g.Dead(bot.ped);
}

void Effect(const Game& g, uint32_t what, const char* name) {
  if (what == kPlayEffect) g.Call(what, {TextAt(g, name), 0, 0});
  else g.Call(what, {TextAt(g, name)});
}

// A sound that goes on until the next one, or none.
void Hum(const Game& g, const char* name) {
  if (s.hum != kNone) g.Call(kStopSound, {s.hum}), g.Call(kReleaseSoundId, {s.hum}), s.hum = kNone;
  if (name) s.hum = g.Call(kGetSoundId, {}), g.Call(kPlaySound, {s.hum, TextAt(g, name), 0, 0, 0});
}

// The colours the screen has with the wheel. With a long flight they stay until the first of its steps upwards.
void Shine(const Game& g, bool on) {
  if (s.shines == on) return;
  s.shines = on;
  if (!on) Effect(g, kStopEffect, "SwitchHUDIn");
  Effect(g, kPlayEffect, on ? "SwitchHUDIn" : "SwitchHUDOut");
  g.Call(kSetAudioFlag, {TextAt(g, "ActivateSwitchWheelAudio"), uint32_t(on)});
}

// What is heard while the camera is on its way.
void Whoosh(const Game& g, bool on) {
  if (s.flies == on) return;
  s.flies = on;
  if (on) {
    g.Call(kPlaySound, {kNone, TextAt(g, "CHARACTER_CHANGE_UP_MASTER"), 0, 0, 0});
    if (s.type == kShort) {
      constexpr std::string_view kSet = "SHORT_PLAYER_SWITCH_SOUND_SET";
      const uint32_t set = g.Scratch() + 64, name = TextAt(g, "slow");
      std::copy_n(kSet.data(), kSet.size() + 1, reinterpret_cast<char*>(g.base + set));
      g.Call(kPlaySound, {kNone, name, set, 0, 0});
    }
    Hum(g, "CHARACTER_CHANGE_SKY_MASTER");
    g.Call(kStartAudioScene, {TextAt(g, "CHARACTER_CHANGE_IN_SKY_SCENE")});
  } else {
    Hum(g, nullptr);
    g.Call(kStopAudioScene, {TextAt(g, "CHARACTER_CHANGE_IN_SKY_SCENE")});
  }
}

// A tenth of the time while they choose, there and back in a quarter of a second.
void Pace(const Game& g, uint32_t now) {
  constexpr float kSlow = 0.1f, kEach = 0.9f / 250.0f;
  const float to = s.open ? kSlow : 1.0f, step = kEach * float(std::min(now - s.paced_at, 60u));
  s.paced_at = now;
  if (s.pace == to) return;
  s.pace = s.pace < to ? std::min(to, s.pace + step) : std::max(to, s.pace - step);
  g.Call(kSetTimeScale, {F(s.pace)});
}

// While the camera goes up nobody steers what the player was in, and later the computer player does: it goes on as it went.
void KeepsGoing(const Game& g, uint32_t ped) {
  constexpr uint32_t kTaskVehicleDriveWander = 0x82D3CC68, kGo = 4, kDrivesFast = 4 | 8 | 16 | 32 | 256 | 512 | 1u << 18 | 1u << 19;
  const uint32_t rides = g.Call(kGetVehiclePedIsIn, {ped, 0});
  if (!rides || g.Call(kGetPedInVehicleSeat, {rides, kNone}) != ped) return;
  const uint32_t model = g.Call(kGetEntityModel, {rides});
  const float speed = AsFloat(g.Call(kGetEntitySpeed, {rides}));
  const float way = AsFloat(g.Call(kGetEntityHeading, {rides})) * 0.0174533f;
  const Vec at = g.Coords(rides), ahead = at + Vec{-std::sin(way) * 1500.0f, std::cos(way) * 1500.0f, 0.0f};
  if (g.Call(kIsThisModelAPlane, {model})) {
    if (AsFloat(g.Call(kGetHeightAboveGround, {rides})) < 12.0f) return;
    const float height = std::max(at.z, 60.0f);
    g.Call(kTaskPlaneMission, {ped, rides, 0, 0, F(ahead.x), F(ahead.y), F(height), kGo, F(std::max(speed, 60.0f)), F(1.0f), F(-1.0f), uint32_t(int(height)), 45});
  } else if (g.Call(kIsThisModelAHeli, {model})) {
    if (AsFloat(g.Call(kGetHeightAboveGround, {rides})) < 3.0f) return;
    const float share = speed > 8.0f ? 0.2f : 0.0f;
    g.Call(kTaskHeliMission, {ped, rides, 0, 0, F(at.x + (ahead.x - at.x) * share), F(at.y + (ahead.y - at.y) * share), F(at.z), kGo, F(std::max(speed, 10.0f)), F(5.0f), F(-1.0f), uint32_t(int(at.z)), 10, F(-1.0f), 0});
  } else if (speed > 4.0f) {
    g.Call(kTaskVehicleDriveWander, {ped, rides, F(speed), kDrivesFast});
  }
}

void GoTo(const Mission& m, uint32_t body, uint32_t now) {
  const Game& g = m.g;
  const uint32_t p = WhoIsIn(body);
  const Bot& bot = g_match.bots[p - 1];
  const uint32_t mine = g.Call(kPlayerPedId, {});
  const Vec from = g.Coords(mine), to = g.Coords(bot.ped);
  s.to = p, s.since = now, s.traded = false;
  s.type = g.Call(kIdealSwitch, {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z)});
  KeepsGoing(g, mine);
  g.Call(kStartPlayerSwitch, {mine, bot.ped, 0, s.type});
  Whoosh(g, true);
  REXLOG_INFO("[online] the player goes to {} (part {}), {:.0f} m away, camera {}", body ? g_match.bots[body - 1].name : std::string("their own body"), g_match.side[p], Distance(from, to), s.type);
}

// The script counts who is left of every team one player a frame. Between two of them a trade would make it count the
// one twice and the other not at all, and a team with nobody left has lost: only when all are through.
bool Counted(const Mission& m) {
  constexpr uint32_t kCountsNext = 6589;
  return m.Get(kCountsNext) > g_match.bots.size();
}

// The camera goes up over the one, across, and down to the other; in between they change places. For somebody close by
// it only turns to them.
void Goes(const Mission& m, uint32_t now) {
  constexpr uint32_t kUp = 2, kTooLong = 40000;
  const Game& g = m.g;
  const bool on = g.Call(kIsSwitchOn, {}) != 0;
  const uint32_t state = !on ? 99 : g.Call(s.type == kShort ? kShortSwitchState : kSwitchState, {});
  if (static uint32_t last = kNone; state != last) {
    last = state;
    std::string seen;
    for (const char* e : {"SwitchHUDIn", "SwitchHUDOut", "SwitchShortNeutralIn", "SwitchShortNeutralMid", "SwitchOpenNeutralIn"})
      if (g.Call(0x82C7EF68, {TextAt(g, e)})) seen += std::string(" ") + e;
    REXLOG_INFO("[online] camera at {} after {} ms, effects{}", int(state), now - s.since, seen);
  }
  g.Call(kDisableAllControls, {0});
  if (s.type == kShort || state > 3) Shine(g, false);
  if (!s.traded && Counted(m) && (state > (s.type == kShort ? 0 : kUp) || now - s.since > 15000)) {
    s.traded = true;
    if (!MayGoTo(m, s.body[s.to]) || !Trade(g, &m, s.to)) {  // fell in the meantime
      g.Call(kStopPlayerSwitch, {});
      Whoosh(g, false), Shine(g, false);
      s.to = 0;
      return;
    }
    const std::string whose = s.body[0] ? g_match.bots[s.body[0] - 1].name : std::string("themselves");
    REXLOG_INFO("[online] the player is in the body of {} now, part {}", whose, g_match.side[0]);
  }
  if (on && now - s.since < kTooLong) return;
  if (on) g.Call(kStopPlayerSwitch, {});
  Whoosh(g, false), Shine(g, false);
  s.to = 0;
  // What the computer player was at. Somebody at a wheel goes on until the player takes it.
  const uint32_t ped = g.Call(kPlayerPedId, {}), rides = g.Call(kGetVehiclePedIsIn, {ped, 0});
  if (rides && g.Call(kGetPedInVehicleSeat, {rides, kNone}) == ped) s.drives_on = std::max(now, 1u);
  else g.Call(kClearPedTasks, {ped});
}

void DrivesOn(const Game& g, uint32_t now) {
  if (!s.drives_on) return;
  const uint32_t ped = g.Call(kPlayerPedId, {});
  bool takes = now - s.drives_on > 20000 || !g.Call(kGetVehiclePedIsIn, {ped, 0});
  // Walking and driving, steering, throttle, brake, flying, getting out.
  for (const uint32_t control : {30u, 31u, 59u, 60u, 71u, 72u, 75u, 87u, 88u, 89u, 90u, 107u, 108u}) takes |= std::fabs(AsFloat(g.Call(kDisabledControlNormal, {0, control}))) > 0.25f;
  if (!takes) return;
  s.drives_on = 0;
  g.Call(kClearPedTasks, {ped});
}

// Does the body the player has left go on?
void LooksBack(const Mission& m) {
  constexpr std::array<uint32_t, 5> kLooks = {700, 2500, 6000, 15000, 30000};
  const Game& g = m.g;
  if (!s.left || s.left_step >= kLooks.size() || s.left > g_match.bots.size() || g.Call(kGetNetworkTime, {}) - s.left_at < kLooks[s.left_step]) return;
  const Bot& bot = g_match.bots[s.left - 1];
  const uint32_t rides = g.Exists(bot.ped) ? g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) : 0;
  const Vec at = g.Coords(bot.ped);
  const Errand& e = g_errands[s.left];
  REXLOG_INFO("[online] left behind: {} after {} ms at {:.0f} {:.0f} {:.0f}, doing {}, speed {:.0f}{}, {} {} kind {}", bot.name, kLooks[s.left_step], at.x, at.y, at.z, int(bot.doing),
              AsFloat(g.Call(kGetEntitySpeed, {rides ? rides : bot.ped})), !rides ? " on foot" : g.Call(kGetPedInVehicleSeat, {rides, kNone}) == bot.ped ? " at the wheel" : " as a passenger", e.on ? "after" : "no errand", e.on ? int(e.thing.which) : -1,
              e.on ? int(e.thing.kind) : -1);
  s.left_step++;
}

// ---- the wheel ----------------------------------------------------------------------------------

void Method(const Game& g, const char* name, std::initializer_list<uint32_t> numbers, uint32_t flags = 0) {
  g.Call(kBeginMethod, {s.movie, TextAt(g, name)});
  uint32_t i = 0;
  for (const uint32_t n : numbers) g.Call(flags >> i++ & 1 ? kAddBool : kAddInt, {n});
  g.Call(kEndMethod, {});
}

// The wheel's place for a body: the player's own at the bottom, where story mode has the online character, the crew left,
// up and right. Places count clockwise from the top.
constexpr std::array<uint32_t, kEverybody> kPlaceOf = {2, 3, 0, 1};
// A graphic past the script commands, which only call the functions it has for them: its parts, by their paths. The
// game's own player for it (GFxMovieView) is asked, the way the game's own calls end up there (sub_82280EC0).
class Movie {
 public:
  Movie(const Game& g, uint32_t handle) : g(g) {
    constexpr uint32_t kHandles = 0x83B53200, kMovies = 0x839F7F10, kViews = 0x839FE2B0, kViewOf = 0x822772A8;
    if (!handle || handle > 10) return;
    id = rd(g.base, kHandles + 64 * (handle - 1));
    if (id >= 50) return;
    entry = rd(g.base, kMovies) + 432 * id;
    const uint32_t which = rd(g.base, entry + 128), state = rd(g.base, entry + 392);
    if (which != kNone && (state == 3 || state == 5)) view = g.Engine(kViewOf, {kViews, which});
  }
  explicit operator bool() const { return view != 0; }
  mutable uint32_t type = 0;  // of what Get found: 0 nothing, 2 yes or no, 3 a number, 4 a text, 8 a part of the graphic

  double Get(const std::string& path) const {
    const uint32_t value = Value(0, 0, 0);
    Ask(kGet, {value, Path(path)});
    type = rd(g.base, value + 4) & 15;
    const double number = std::bit_cast<double>(uint64_t(rd(g.base, value + 8)) << 32 | rd(g.base, value + 12));
    g.Engine(kLetGo, {value});
    return type == 3 ? number : type == 2 ? double(g.base[value + 8]) : std::nan("");
  }
  void Set(const std::string& path, double number) const {
    const uint64_t bits = std::bit_cast<uint64_t>(number);
    const uint32_t value = Value(3, uint32_t(bits >> 32), uint32_t(bits));
    Ask(kSet, {Path(path), value, 1});
  }
  // With a text, or with a part of the graphic when `part` is a path.
  void Invoke(const std::string& path, const std::string& text, bool part = false) const {
    const uint32_t value = Value(0, 0, 0), answer = value + 16, words = value + 32;
    if (part) {
      Ask(kGet, {value, Path(text)});
    } else {
      for (size_t i = 0; i <= text.size() && i < 55; i++) g.base[words + i] = i < text.size() ? uint8_t(text[i]) : 0;
      Value(4, words, 0);
    }
    for (uint32_t i = 0; i < 16; i += 4) wr(g.base, answer + i, 0);
    Ask(kInvoke, {Path(path), answer, value, 1});
    g.Engine(kLetGo, {answer});
    if (part) g.Engine(kLetGo, {value});
  }

 private:
  enum : uint32_t { kSet = 64, kGet = 68, kInvoke = 92, kLetGo = 0x82240D10 };
  uint32_t Path(const std::string& path) const {
    const uint32_t at = g.Scratch();
    for (size_t i = 0; i <= path.size() && i < 95; i++) g.base[at + i] = i < path.size() ? uint8_t(path[i]) : 0;
    g.base[at + 95] = 0;
    return at;
  }
  uint32_t Value(uint32_t type, uint32_t high, uint32_t low) const {
    const uint32_t at = g.Scratch() + 96;
    wr(g.base, at, 0), wr(g.base, at + 4, type), wr(g.base, at + 8, high), wr(g.base, at + 12, low);
    return at;
  }
  void Ask(uint32_t what, std::initializer_list<uint32_t> args) const {
    constexpr uint32_t kLocks = 0x839F6860, kLock = 0x832164F8, kUnlock = 0x83216558;
    const uint32_t current = rd(g.base, g.ctx.r13.u32) + 12, before = rd(g.base, current);
    g.Engine(kLock, {kLocks + 32 * id});
    wr(g.base, current, entry);
    uint32_t a[4] = {}, n = 0;
    for (const uint32_t arg : args) a[n++] = arg;
    g.Engine(rd(g.base, rd(g.base, view) + what), {view, a[0], a[1], a[2], a[3]});
    wr(g.base, current, before);
    g.Engine(kUnlock, {kLocks + 32 * id});
  }
  const Game& g;
  uint32_t id = 0, entry = 0, view = 0;
};

uint32_t BodyAt(uint32_t place) { return uint32_t(std::find(kPlaceOf.begin(), kPlaceOf.end(), place) - kPlaceOf.begin()); }

uint32_t PedIn(const Game& g, uint32_t body) {
  const uint32_t who = WhoIsIn(body);
  return who ? g_match.bots[who - 1].ped : g.Call(kPlayerPedId, {});
}

// The wheel as story mode has it knows three characters and, below, the one from online: that place takes any portrait
// and cuts it to its shape. So all four places are that one here, turned round the middle, each with an upright face.
constexpr std::array<int, kEverybody> kTurned = {180, -90, 0, 90};
std::string PlaceIn(uint32_t place) { return fmt::format("TIMELINE.hotswapchar{}", place); }
std::string InsideOf(uint32_t place) { return PlaceIn(place) + ".mc.imagesMC.stateMC."; }

// One face for one place. True when there is nothing left to do.
bool Face(const Game& g, const Movie& movie, uint32_t place) {
  constexpr uint32_t kOnline = 4, kLastPart = 90, kPartsAtOnce = 12;
  const uint32_t picture = s.picture[BodyAt(place)];
  const std::string in = InsideOf(place), face = in + "mpMC.multiplayerPIC.";
  if (movie.Get(PlaceIn(place) + ".mc.imagesMC._currentframe") != kOnline) return false;  // has been told, not done yet
  // The bar for a name lies over the face and has only a number for a name.
  for (uint32_t i = 0; s.bar[place] < kLastPart && i < kPartsAtOnce; i++) {
    const std::string part = in + fmt::format("instance{}.", ++s.bar[place]);
    if (std::fabs(movie.Get(part + "_height") - 12.2) < 0.3) movie.Set(part + "_visible", 0), s.bar[place] = kLastPart;
  }
  if (!picture || !g.Call(kHeadshotReady, {picture})) return false;
  if (s.faced[place] != picture) {
    const uint32_t name = g.Call(kHeadshotTexture, {picture});
    if (!name) return false;
    std::string file;
    for (uint32_t at = name; file.size() < 23 && g.base[at]; at++) file += char(g.base[at]);
    movie.Set(PlaceIn(place) + "._rotation", kTurned[place]);
    movie.Set(face + "_rotation", 0);
    movie.Invoke(face + "loadMovie", fmt::format("img://{0}/{0}", file));
    movie.Set(in + "mpMC.multiplayerShadow._visible", 0);
    movie.Set(in + "multiplayerTF._visible", 0);
    movie.Invoke(in + "mpMC.setMask", in + "mpMaskMC", true);
    s.faced[place] = picture, s.loads[place] = 4;
  }
  if (s.loads[place]) {  // it is there when the graphic has gone on, and only then has it a size
    if (--s.loads[place]) return false;
    const double scale = movie.Get(face + "_xscale"), wide = movie.Get(face + "_width");
    if (!(scale > 0.01 && wide > 0.01)) return s.loads[place] = 4, false;
    // Where its corner has to be for the middle of the upright face to be where it belongs, seen from the turned place.
    constexpr float kGroupX = 0.75f, kGroupY = 7.45f;
    const float turn = float(-kTurned[place]) / 57.29578f, c = std::cos(turn), n = std::sin(turn), half = 0.5f * kWheel[0];
    const float x = place == 1 ? kWheel[2] : place == 3 ? -kWheel[2] : 0.0f;
    const float y = place == 0 ? -kWheel[1] : place == 2 ? kWheel[3] : 3.0f;
    movie.Set(face + "_xscale", scale * 2.0 * half / wide);
    movie.Set(face + "_yscale", scale * 2.0 * half / wide);
    movie.Set(face + "_rotation", -kTurned[place]);
    movie.Set(face + "_x", x * c - y * n - kGroupX - half * (c - n));
    movie.Set(face + "_y", x * n + y * c - kGroupY - half * (n + c));
  }
  return s.bar[place] >= kLastPart;
}

// The face goes before its picture does.
void Unface(const Game& g, uint32_t place) {
  if (!s.faced[place]) return;
  if (const Movie movie(g, s.movie); movie) movie.Invoke(InsideOf(place) + "mpMC.multiplayerPIC.unloadMovie", "");
  s.faced[place] = 0;
}

// A picture in the finer size and with a clear background. The game's command for those has one place for the whole game
// (sub_82680F70), but the size and the camera hang only on a mark each picture has. An old one of the same person, without
// the mark, is not to be handed out again.
uint32_t PictureOf(const Game& g, uint32_t ped) {
  constexpr uint32_t kPictures = 0x83AAC9FC, kList = 832, kMany = 836, kOne = 36, kUsed = 24, kSeeThrough = 27;
  const uint32_t pictures = rd(g.base, kPictures), list = pictures ? rd(g.base, pictures + kList) : 0;
  const uint32_t many = list ? rd(g.base, pictures + kMany) >> 16 : 0;
  uint32_t plain = 0;  // one bit each
  for (uint32_t i = 0; i < std::min(many, 32u); i++)
    if (uint8_t* one = g.base + list + kOne * i; one[kUsed] && !one[kSeeThrough]) one[kSeeThrough] = 2, plain |= 1u << i;
  const uint32_t picture = g.Call(kRegisterHeadshot, {ped});
  for (uint32_t i = 0; i < std::min(many, 32u); i++)
    if (plain >> i & 1) g.base[list + kOne * i + kSeeThrough] = 0;
  if (picture && picture <= many) g.base[list + kOne * (picture - 1) + kSeeThrough] = 1;
  return picture;
}

// The pictures are taken ahead of time, one after the other: the game needs a moment for each.
void Pictures(const Game& g, uint32_t now) {
  if (s.pictures_at && now - s.pictures_at < 1500) return;
  s.pictures_at = std::max(now, 1u);
  for (uint32_t body = 0; body < kEverybody && body <= g_match.bots.size(); body++) {
    const uint32_t ped = PedIn(g, body);
    if (!ped || !g.Exists(ped) || g.Dead(ped) || (s.picture[body] && s.pictured[body] == ped)) continue;
    if (s.picture[body]) Unface(g, kPlaceOf[body]), g.Call(kUnregisterHeadshot, {s.picture[body]});
    s.picture[body] = PictureOf(g, ped), s.pictured[body] = ped;
    return;
  }
}

// `name`: words in guest memory, instead of a text of the game's.
void Write(const Game& g, uint32_t name, const char* label, float x, float y, float size, uint32_t font, uint32_t alpha) {
  g.Call(kSetTextFont, {font});
  g.Call(kSetTextScale, {F(size), F(size)});
  g.Call(kSetTextColour, {240, 240, 240, alpha});
  g.Call(kSetTextCentre, {1});
  g.Call(kSetTextShadow, {});
  g.Call(kBeginText, {TextAt(g, name ? "STRING" : label)});  // kept where it is until the end
  if (name) g.Call(kAddTextPlayerName, {name});
  g.Call(kEndText, {F(x), F(y)});
}

// The text for a team's part: one of the game's list, or the job's own (Pilot, Gunner, ...).
std::string PartName(const Mission& m, int team) {
  constexpr uint32_t kNames = 1592429 + 21109, kOwnNames = 1592429 + 21114, kOwn = 38;
  if (m.Teams() < 2 || team < 0 || team > 3) return {};
  const Game& g = m.g;
  const uint32_t which = g.Global(kNames + uint32_t(team));
  if (which != kOwn) return fmt::format("FMMC_TEAM_{}", which);
  std::string label;
  for (uint32_t at = g.GlobalAt(kOwnNames + 4 * uint32_t(team)); label.size() < 15 && g.base[at]; at++) label += char(g.base[at]);
  return label;
}

constexpr uint32_t kSelector = 13112, kSelectorAgain = kSelector + 3, kSelectorShown = kSelector + 4, kSelectorOff = kSelector + 6, kSelectorBusy = kSelector + 12;

void Shut(const Game& g, bool goes = false) {
  if (!s.open) return;
  s.open = false, s.chosen = kNobody;
  Hum(g, nullptr);
  if (!goes) Shine(g, false);
  if (s.movie) Method(g, "SET_SWITCH_VISIBLE", {0});
  g.SetGlobal(kSelectorShown, 0);
  native::g_clear_portraits = false;
}

void Draw(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  constexpr uint32_t kAvailable = 1, kOnlineCharacter = 3;
  if (!s.open) {
    s.open = true, s.marked = kNobody, s.ready_since = now;
    Shine(g, true), Hum(g, "CHARACTER_CHANGE_DPAD_DOWN_MASTER");
    for (uint32_t place = 0; place < kEverybody; place++)
      Method(g, "SET_SWITCH_SLOT", {place, kAvailable, kOnlineCharacter, uint32_t(BodyAt(place) == s.body[0])}, 1u << 3);
    Method(g, "SET_SWITCH_HINTED_ALL", {0, 0, 0, 0}, 0xF);
    Method(g, "SET_SWITCH_COUNTER_ALL", {0, 0, 0, 0});
    Method(g, "SET_SWITCH_VISIBLE", {1});
  }
  bool ready = true;
  if (const Movie movie(g, s.movie); movie)
    for (uint32_t place = 0; place < kEverybody; place++) {
      const bool there = BodyAt(place) <= g_match.bots.size();
      movie.Set(PlaceIn(place) + "._visible", there);
      if (!there) continue;
      ready = Face(g, movie, place) && ready;
      const bool may = BodyAt(place) == s.body[0] || MayGoTo(m, BodyAt(place));
      movie.Set(InsideOf(place) + "mpMC.multiplayerPIC._alpha", may ? 100 : 30);
    }
  const int place = s.chosen == kNobody ? int(kPlaceOf[std::min<uint32_t>(s.body[0], kEverybody - 1)]) : s.chosen;
  if (place != s.marked) {
    if (s.marked != kNobody) g.Call(kPlaySoundFrontend, {kNone, TextAt(g, "CHARACTER_CHANGE_CHARACTER_01_MASTER"), 0, 0, 0});
    s.marked = place;
    Method(g, "SET_PLAYER_SELECTED", {uint32_t(place)});
  }
  for (const uint32_t part : {6u, 7u, 8u, 9u, 15u}) g.Call(kHideHudThisFrame, {part});
  g.Call(kShowsWheel, {1});
  g.SetGlobal(kSelectorShown, 1);  // the job's own lines in that corner go
  native::g_clear_portraits = true;
  // Where and how story mode draws it (the script selector): measured from the lower right corner of what the TV shows,
  // and round on every screen. The first time it is made ready beside the screen: a graphic only goes on when it is drawn.
  constexpr uint32_t kRight = 'R', kBottom = 'B', kSqueezed = 3;
  constexpr float kWide = 0.098f * 1.3333f, kHigh = 0.175f, x = 0.5f * kWide, y = 0.087f;
  const bool show = ready || now - s.ready_since > 1500;
  g.Call(kAlignGraphics, {kRight, kBottom});
  g.Call(kAlignOffsets, {F(0), F(0), F(0), F(0)});
  g.Call(kWidescreenFormat, {kSqueezed});
  g.Call(kDrawMovie, {s.movie, F(show ? x : -3.0f), F(y), F(kWide), F(kHigh), 255, 255, 255, 255, 0});
  g.Call(kAlignGraphicsReset, {});
  if (!show) return;
  // Who that is, and what they do in this job: over its middle, as seen from the screen's upper left corner.
  const float edge = 0.5f + 0.5f * AsFloat(g.Call(kGetSafeZone, {}));
  const float over_x = edge - 0.5f * 0.098f * (16.0f / 9.0f) / native::WidescreenAspect(), over_y = edge - y;
  const uint32_t body = BodyAt(uint32_t(place));
  if (body > g_match.bots.size()) return;
  const std::string part = PartName(m, g_match.side[WhoIsIn(body)]);
  if (!part.empty()) Write(g, 0, part.c_str(), over_x, over_y - kWheel[4], 0.36f, 0, 210);
  Write(g, body ? g_match.bots[body - 1].name_at : g.Call(kGetPlayerName, {0}), nullptr, over_x, over_y - kWheel[5], 0.5f, 4, 255);
}

// Held down it shows the crew, the right stick points at one of them, and with letting go the player is them. A short
// press stays what it is online, the list of players.
void Wheel(const Mission& m, uint32_t now) {
  constexpr uint32_t kCharacterWheel = 19, kPointsLr = 13, kPointsUd = 12;
  const Game& g = m.g;
  const int shown = g_wheel_shown;
  const bool held = shown >= 0 || g.Call(kControlPressed, {0, kCharacterWheel}) || g.Call(kDisabledControlPressed, {0, kCharacterWheel});
  if (!held || !Free(m)) {
    const int chosen = s.chosen;
    s.held_since = 0;
    if (!s.open) return;
    const uint32_t body = held || chosen == kNobody ? s.body[0] : BodyAt(uint32_t(chosen));
    const bool goes = body != s.body[0] && MayGoTo(m, body);
    Shut(g, goes);
    if (goes) GoTo(m, body, now);
    return;
  }
  if (!s.held_since) s.held_since = std::max(now, 1u);
  if (now - s.held_since < 250) return;
  if (!s.movie) s.movie = g.Call(kRequestMovie, {TextAt(g, "PLAYER_SWITCH")});
  if (!s.movie || !g.Call(kMovieLoaded, {s.movie})) return;
  // The stick is the wheel's as long as it is there; walking and driving go on.
  for (const uint32_t control : {1u, 2u, 12u, 13u, 14u, 15u, 16u, 17u, 20u, 24u, 25u, 27u, 37u, 44u, 46u, 68u, 69u, 70u, 74u, 85u, 91u, 92u, 114u, 140u, 141u, 142u}) g.Call(kDisableControl, {0, control});
  const float right = AsFloat(g.Call(kDisabledControlNormal, {0, kPointsLr})), down = AsFloat(g.Call(kDisabledControlNormal, {0, kPointsUd}));
  if (shown > 0) s.chosen = (shown - 1) % int(kEverybody);
  else if (right * right + down * down > 0.09f) s.chosen = std::fabs(down) > std::fabs(right) ? (down < 0 ? 0 : 2) : (right > 0 ? 1 : 3);
  Draw(m, now);
}

// Story mode's own wheel has the same button and the same graphic, and leads out of the session. It asks for these two
// anew in every frame (the first is what the jobs keep it shut with, too).
void NoStoryWheel(const Game& g) {
  for (const uint32_t off : {kSelectorOff, kSelectorBusy})
    if (!g.Global(off)) g.SetGlobal(off, 1);
}

// Pictures and the wheel's movie are the game's again.
void LetGo(const Game& g) {
  Shut(g);
  Whoosh(g, false), Shine(g, false);
  if (s.pace != 1.0f) s.pace = 1.0f, g.Call(kSetTimeScale, {F(1.0f)});
  if (const Movie movie(g, s.movie); movie) {  // story mode has the same graphic: as it was, and all told to it again
    for (uint32_t place = 0; place < kEverybody; place++) Unface(g, place), movie.Set(PlaceIn(place) + "._rotation", 0), movie.Set(PlaceIn(place) + "._visible", 1);
    g.SetGlobal(kSelectorAgain, 1);
  }
  s.bar = {};
  for (uint32_t& picture : s.picture)
    if (picture) g.Call(kUnregisterHeadshot, {picture}), picture = 0;
  s.pictured = {};
  if (s.movie) wr(g.base, g.Scratch(), s.movie), g.Call(kMovieNoLongerNeeded, {g.Scratch()}), s.movie = 0;
}

}  // namespace

void SwapTick(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  Fresh();
  if (!m.Coop() || !g_match.started || g_match.bots.empty()) return;
  KeepLook(g, now);
  Pace(g, now);
  KeepsSeats(g);
  if (s.to) return Goes(m, now);
  DrivesOn(g, now);
  LooksBack(m);
  if (const int asked = g_swap_asked.exchange(-1); asked >= 0) {
    if (Free(m) && uint32_t(asked) != s.body[0] && MayGoTo(m, uint32_t(asked))) return GoTo(m, uint32_t(asked), now);
    REXLOG_WARN("[online] not now: free {}, may {}", Free(m), MayGoTo(m, uint32_t(asked)));
  }
  NoStoryWheel(g);
  Pictures(g, now);
  Wheel(m, now);
  if (!s.began) s.began = std::max(now, 1u);
  if (s.told || now - s.began < 25000 || !Free(m) || g.Call(kIsHelpShown, {})) return;
  s.told = true;
  g.Call(kBeginHelp, {TextAt(g, "STRING")});
  g.Call(kAddTextPlayerName, {TextAt(g, "Hold ~INPUT_CHARACTER_WHEEL~ to change places with one of your crew.")});
  g.Call(kEndHelp, {0, 0, 1, kNone});
}

bool CrewWheel() { return g_match.thread_id && s.match == g_match.thread_id && s.began && !g_match.over; }

bool ChangesPlaces() { return g_match.thread_id && s.match == g_match.thread_id && s.ever; }

bool InOthersBody(uint32_t player) { return s.match == g_match.thread_id && player < s.body.size() && s.body[player] != player; }
uint32_t NameOver(const Game& g, const Bot& bot) {
  const size_t player = size_t(&bot - g_match.bots.data()) + 1;
  if (player > g_match.bots.size() || !InOthersBody(uint32_t(player))) return bot.name_at;
  const uint32_t body = s.body[player];
  return body ? g_match.bots[body - 1].name_at : g.Call(kGetPlayerName, {0});
}
bool OnTheWayTo(uint32_t player) { return s.match == g_match.thread_id && s.to == player && player && !s.traded; }

// The job is over, or its script is about to go: everybody into their own body, at once.
void SwapBack(const Game& g, const Mission* m) {
  if (s.match != g_match.thread_id || !g_match.thread_id) return;
  LetGo(g);
  if (s.to) g.Call(kStopPlayerSwitch, {}), s.to = 0;
  if (s.body[0] == 0) return;
  const uint32_t p = WhoIsIn(0);
  Bot& bot = g_match.bots[p - 1];
  if (!g.Exists(bot.ped)) {
    REXLOG_WARN("[online] the player's own body is gone");
    return;
  }
  if (g.Dead(bot.ped)) g.Call(kResurrectPed, {bot.ped}), g.Call(kClearPedTasksImmediately, {bot.ped});
  if (g.Dead(g.Call(kPlayerPedId, {}))) g.Call(kResurrectPed, {g.Call(kPlayerPedId, {})});
  if (Trade(g, m, p)) REXLOG_INFO("[online] the player is themselves again");
}

}  // namespace gtav::online::bots
