// gtav - computer players for the online modes played on this device alone (--xlive_local).
//
// The online job scripts run complete on the session host: they place, rank, score and show every
// participant from two sources only. One is that participant's slot in an array of the script (and
// of the script globals), which its own console would fill in; the other is a set of script
// commands that say who is there. This fills in both for players 1..N, who are ordinary people of
// the game world driven with its own AI tasks. The script does the rest as it always did: the
// grid, the countdown, positions, the results, the vote for the next job.
//
// Here: who they are, the lobby, the commands and the vote. The modes: online_bots_race.cpp,
// online_bots_fight.cpp. Script addresses are of title update 27; statics are "S<n>", globals
// "G<n>".

#include "online_bots.h"
#include "online_missing.h"
#include "online_bots_game.h"
#include "online_bots_mission.h"
#include "online_bots_race.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <atomic>
#include <array>
#include <cstring>
#include <iterator>
#include <random>
#include <utility>

REXCVAR_DECLARE(bool, xlive_local);
REXCVAR_DECLARE(bool, gtav_debug_commands);
REXCVAR_DEFINE_INT32(gtav_online_bots, -1, "GTAV",
                     "With --xlive_local: computer players in a match (-1 = fill every place, but none in contact missions for one; 0 = none)");
REXCVAR_DEFINE_INT32(gtav_online_duel, 0, "GTAV",
                     "With --xlive_local: begins a one against one in free roam (1 = on foot, 2 = in tanks), then goes back to 0");
REXCVAR_DEFINE_INT32(gtav_online_bot_skill, 3, "GTAV",
                     "With --xlive_local: how good computer players are (1 = easy, 2 = medium, 3 = tough, 4 = brutal)");

namespace gtav::online::bots {

Match g_match;

void GangTick(const Game& g);           // online_bots_gang.cpp
constexpr Mode kGangAttack = Mode(100);  // apart from the modes of a lobby

namespace {

uint32_t g_watched = 0;  // the ped the player watches when they are out; see WatchTick

std::mt19937& Rng() {
  static std::mt19937 rng{std::random_device{}()};
  return rng;
}

}  // namespace

SameDice::SameDice(uint32_t seed) : before(new std::mt19937(Rng())) { Rng().seed(seed); }
SameDice::~SameDice() { Rng() = *static_cast<std::mt19937*>(before), delete static_cast<std::mt19937*>(before); }

int Random(int below) { return below > 0 ? int(Rng()() % uint32_t(below)) : 0; }
float Random(float low, float high) { return low + (high - low) * float(Rng()() % 100001) / 100000.0f; }

uint32_t Game::Call(uint32_t handler, std::initializer_list<uint32_t> args, Vec* vector) const {
  static std::unordered_map<uint32_t, PPCFunc*> functions;
  PPCFunc*& fn = functions[handler];
  if (!fn) fn = REX_KERNEL_STATE()->function_dispatcher()->GetFunction(handler);
  if (!fn) return 0;
  const PPCContext saved = ctx;
  // What a command is given: where the result goes, the arguments, and room for up to four vectors
  // it returns by address, which are copied to where they belong afterwards (+12 how many, +16
  // where, +32 the vectors).
  const uint32_t call = CallFrame(), argv = call + 112, result = call + 176;
  for (uint32_t i = 0; i < 112; i += 4) wr(base, call + i, 0);
  wr(base, call + 0, result);
  wr(base, call + 4, uint32_t(args.size()));
  wr(base, call + 8, argv);
  uint32_t i = 0;
  for (uint32_t a : args) wr(base, argv + 4 * i++, a);
  for (i = 0; i < 4; i++) wr(base, result + 4 * i, 0);
  ctx.r1.u32 = (ctx.r1.u32 - 768) & ~15u;
  ctx.r3.u64 = call;
  fn(ctx, base);
  const uint32_t r = rd(base, result);
  if (vector) *vector = {AsFloat(r), AsFloat(rd(base, result + 4)), AsFloat(rd(base, result + 8))};
  for (i = 0; i < std::min(4u, rd(base, call + 12)); i++)
    for (uint32_t w = 0; w < 3; w++) wr(base, rd(base, call + 16 + 4 * i) + 4 * w, rd(base, call + 32 + 16 * i + 4 * w));
  ctx = saved;
  return r;
}

uint32_t Game::Engine(uint32_t function, std::initializer_list<uint32_t> args) const {
  PPCFunc* fn = REX_KERNEL_STATE()->function_dispatcher()->GetFunction(function);
  if (!fn) return 0;
  const PPCContext saved = ctx;
  ctx.r1.u32 = (ctx.r1.u32 - 768) & ~15u;
  PPCRegister* const to[] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8};
  size_t i = 0;
  for (uint32_t a : args)
    if (i < std::size(to)) to[i++]->u64 = a;
  fn(ctx, base);
  const uint32_t r = ctx.r3.u32;
  ctx = saved;
  return r;
}

// A text of up to 31 characters in the guest's memory, for good.
uint32_t GuestText(uint8_t* base, std::string_view text, uint32_t at) {
  if (!at) at = REX_KERNEL_MEMORY()->SystemHeapAlloc(32);
  std::memset(base + at, 0, 32);
  std::memcpy(base + at, text.data(), std::min<size_t>(text.size(), 31));
  return at;
}

namespace {

// ---- who they are -------------------------------------------------------------------------------

// The people of a lobby stay together from job to job, as far as they do not leave.
std::vector<Bot> g_crew;
uint32_t g_job_ended = 0;  // when the last job did

Bot NewPerson(const Game& g, size_t index) {
  static std::array<uint32_t, kMaxPlayers> texts{};
  Bot bot;
  do bot = RandomPerson(std::max(1u, g.Global(PlayerInfo(0) + 184)));
  while (std::any_of(g_crew.begin(), g_crew.end(), [&](const Bot& b) { return b.name == bot.name; }));
  texts[index] = GuestText(g.base, bot.name, texts[index]);
  bot.name_at = texts[index];
  return bot;
}

void GatherCrew(const Game& g, size_t count) {
  while (g_crew.size() < count) g_crew.push_back(NewPerson(g, g_crew.size()));
}

// After a job about half of them leave, and others come.
void SomeLeave(const Game& g) {
  for (size_t i = 0; i < g_crew.size(); i++)
    if (Random(2)) g_crew[i] = NewPerson(g, i);
}

// ---- the lobby ----------------------------------------------------------------------------------
//
// The launcher keeps the list of the lobby in script globals: 18 entries of 48 words from
// G2399529, how many in G2400510. Once the host starts the job (state 20 and on) its team and
// vehicle screens count active players.

constexpr uint32_t kEntries = 2399529, kEntrySize = 48, kInLobby = 2400510, kRedraw = 2400503, kOwnEntry = 2400516;
constexpr uint32_t kReady = 1590567;  // 30 words a player: what they are doing in a lobby

struct Lobby {
  size_t shown = 0;
  uint32_t next_at = 0;
  uint32_t frame = 0;
  bool started = false;  // the job is on its way
  bool open = false;
  bool part_given = false;  // of a heist, before they can choose
  int side = -1;         // the player's in the next round
} g_lobby;

constexpr uint32_t kJobType = 1592429, kJobSubtype = 1592430, kJobPlaces = 1592441;

// A contact mission made so that one can do it alone is left to the player, unless the setting asks for a crew. The job
// file gives the fewest people per team. Whatever is better in company keeps its computer players.
bool DoneAlone(const Game& g) {
  constexpr uint32_t kTeams = 1592446, kLeast = 1592449;
  const uint32_t type = g.Global(kJobType), subtype = g.Global(kJobSubtype);
  if (type != 0 || subtype < 2 || subtype > 3) return false;
  uint32_t least = 0;
  for (uint32_t t = 0; t < std::clamp(g.Global(kTeams), 1u, 4u); t++) least += g.Global(kLeast + t);
  return least <= 1;
}

// How many computer players the job gets: every place is taken, but where all are on one side four
// of them are enough, or there is nothing left to do for the player.
size_t WantedBots(const Game& g) {
  // The race a new character is taken to has an opponent of its own, and would wait for whoever else signed up.
  constexpr uint32_t kDoing = 114, kFirstRace = 2;
  if (g.Global(PlayerInfo(0) + kDoing) >> kFirstRace & 1) return 0;
  const uint32_t type = g.Global(kJobType), subtype = g.Global(kJobSubtype);
  constexpr uint32_t kParachuting = 8, kGolf = 11, kTennis = 12, kArmWrestling = 15;  // between them the range and darts
  if (type >= kTennis && type <= kArmWrestling) return REXCVAR_GET(gtav_online_bots) != 0;
  if (type > 3 && type != kParachuting && type != kGolf) return 0;
  // Golf, working together and heists have no more places. A jump has a helicopter for each of up to eight.
  const bool few = type == kGolf || (type == 0 && (subtype <= 3 || subtype == 7));
  const int places = PlaylistOn(g) && PlaylistPlaces(g) > 0 ? std::min(int(g.Global(kJobPlaces)), PlaylistPlaces(g)) : int(g.Global(kJobPlaces));
  const int free = std::clamp(places, 1, few ? 4 : kMaxInMatch) - 1;
  const int asked = REXCVAR_GET(gtav_online_bots), count = asked < 0 ? (DoneAlone(g) ? 0 : free) : std::min(asked, free);
  return size_t(PairLobby(g) ? std::max(1, (count - 1) | 1) : count);  // nobody without a partner
}

// Everyone's team, the player's own (they choose it) first; -1 where there are none. The job file
// gives the smallest and the largest number of people per team of a mission. In the next round the
// player changes sides, and everyone else moves on with them: ties go by how far a team is from
// the player's.
std::array<int, kMaxPlayers> LobbyTeams(const Game& g, size_t bots) {
  std::array<int, kMaxPlayers> team;
  team.fill(-1);
  const uint32_t type = g.Global(1592429);
  const bool mission = type == 0;
  if (PairLobby(g)) {
    for (size_t p = 0; p <= bots; p++) team[p] = int(p / 2);
    return team;
  }
  if (!mission && !(type == 1 && g.Global(2397047) == 1)) return team;
  const int count = std::clamp(int(g.Global(mission ? 1592446 : 2397048)) + (mission ? 0 : 2), 1, 4);
  const int own = std::clamp(int(g.Global(PlayerInfo(0) + 103)), 0, count - 1);
  std::array<int, 4> size{}, least{}, most{};
  for (int t = 0; t < count; t++) {
    least[size_t(t)] = mission ? std::clamp(int(g.Global(1592449 + uint32_t(t))), 0, kMaxInMatch) : 0;
    most[size_t(t)] = mission ? std::clamp(int(g.Global(1592454 + uint32_t(t))), 0, kMaxInMatch) : 0;
  }
  team[0] = own, size[size_t(own)]++;
  for (size_t p = 1; p <= bots; p++) {
    float best = 1e9f;
    for (int i = 1; i <= count; i++) {
      const int t = (own + i) % count;
      const int now = size[size_t(t)], limit = most[size_t(t)] ? most[size_t(t)] : kMaxInMatch;
      float full = now < least[size_t(t)] ? float(now) / float(least[size_t(t)]) - 2.0f : float(now) / float(limit);
      if (now >= limit) full += 100;
      if (full < best) best = full, team[p] = t;
    }
    size[size_t(team[p])]++;
  }
  return team;
}

// Computer players have the player's own gamer handle but for these bits: a mark, a number of their
// own and their place.
constexpr uint32_t kMark = 0x00B00000, kMarkBits = 0xFFFE0000;

constexpr uint32_t kRoundsState = 2398837;  // bit 0: a job of several rounds is between two of them

// The list of the lobby: the player's own entry is left alone.
void ShowInList(const Game& g, uint32_t own_entry) {
  const uint32_t own_at = kEntries + kEntrySize * own_entry;
  bool changed = false;
  size_t k = 0;
  for (uint32_t i = 0; i < uint32_t(kMaxPlayers); i++) {
    if (i == own_entry) continue;
    const uint32_t at = kEntries + kEntrySize * i;
    if (k >= g_lobby.shown) {
      if (g.Global(at) == g.Global(own_at) && ((g.Global(at + 1) ^ g.Global(own_at + 1)) & kMarkBits) == kMark) {
        for (uint32_t w = 0; w < 25; w++) g.SetGlobal(at + w, 0);
        g.SetGlobal(at + 41, 0);
        changed = true;
      }
      continue;
    }
    Bot& bot = g_crew[k++];
    if (!bot.handle[1]) bot.handle = {g.Global(own_at), g.Global(own_at + 1) ^ (kMark | uint32_t(Random(4096)) << 5 | uint32_t(k))};
    if (g.Global(at) == bot.handle[0] && g.Global(at + 1) == bot.handle[1] && g.Global(at + 41) & 4) continue;
    changed = true;
    for (uint32_t w = 0; w < 13; w++) g.SetGlobal(at + w, g.Global(own_at + w));
    g.SetGlobal(at, bot.handle[0]), g.SetGlobal(at + 1, bot.handle[1]);
    for (uint32_t w = 0; w < 8; w++) g.SetGlobal(at + 13 + w, rd(g.base, bot.name_at + 4 * w));
    for (uint32_t w = 21; w < 25; w++) g.SetGlobal(at + w, 0);
    g.SetGlobal(at + 26, 0), g.SetGlobal(at + 27, 0);
    g.SetGlobal(at + 36, kNone);
    g.SetGlobal(at + 37, bot.level);
    for (uint32_t w = 38; w < 48; w++) g.SetGlobal(at + w, 0);
    g.SetGlobal(at + 41, 4);  // has joined
    g.SetGlobal(at + 44, 2);  // no crew to ask for
  }
  if (g.Global(kInLobby) != g_lobby.shown + 1) g.SetGlobal(kInLobby, uint32_t(g_lobby.shown + 1)), changed = true;
  if (changed) g.SetGlobal(kRedraw, 1);
}

// The scene before a heist copies the bodies of everyone in the lobby, and waits until each has one.
// The crew's stand out of sight below the player until the job makes its own.
bool HeistLobby(const Game& g) {
  const uint32_t subtype = g.Global(kJobSubtype);
  return g.Global(kJobType) == 0 && (subtype == 1 || subtype == 7);
}
void LobbyBodies(const Game& g) {
  constexpr uint32_t kSceneSeen = 1588640;  // 76 words a player
  const uint32_t own = g.Call(kPlayerPedId, {});
  for (uint32_t p = 1; p <= g_lobby.shown; p++) {
    g.SetGlobal(kSceneSeen + 76 * p, g.Global(kSceneSeen));
    Bot& bot = g_crew[p - 1];
    if (g.Exists(bot.ped)) continue;
    bot.ped = 0;
    if (!ModelsReady(g, {})) return;
    const Vec at = g.Coords(own) + Vec{float(p), 0, -12.0f};
    bot.ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(at.x), F(at.y), F(at.z), 0, 0, 0});
    if (!bot.ped) return;
    g.Call(kFreezeEntityPosition, {bot.ped, 1});
    g.Call(kSetEntityCollision, {bot.ped, 0, 0});
    g.Call(kSetEntityVisible, {bot.ped, 0, 0});
    g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
    DressUp(g, bot);
  }
}
void NoLobbyBodies(const Game& g) {
  for (Bot& bot : g_crew)
    if (bot.ped) g.Delete(bot.ped);
}

void LobbyTick(const Game& g, uint32_t statics) {
  // A heist wants an apartment with a planning board, and friends in it. Away from it, and without
  // these two words, it is a job like any other, with a lobby.
  const uint32_t state = g.Global(PlayerInfo(0) + 163), own_entry = g.Global(kOwnEntry), now = g.Call(kGetNetworkTime, {});
  // Stays so in the job, and for its second part and another attempt, which begin out in the street.
  constexpr uint32_t kAtOnce = 120000;
  const bool goes_on = HeistFromHome() && (SecondPartNext(g) || (g_job_ended && now - g_job_ended < kAtOnce));
  if (state >= 1 && state <= 10) SetHeistFromHome(HeistLobby(g) && (goes_on || InOwnFlat(g)));
  // A scene of a heist leaves its crew together, and the next lobby is held in that same session. The
  // lobby's clock has run since the scene, and would close the screen for the clothes at once.
  constexpr uint32_t kSameSession = 2398911, kLobbySlots = 1590567, kLobbyClock = 17, kReadyBits = 1 << 5 | 7 << 16;
  if (state >= 1 && state <= 9 && HeistLobby(g) && g.Global(kSameSession)) {
    g.SetGlobal(kLobbySlots, g.Global(kLobbySlots) & ~uint32_t(kReadyBits));
    for (const uint32_t i : {0u, 1u}) g.SetGlobal(kLobbySlots + kLobbyClock + i, 0);
  }
  if (HeistLobby(g) && !HeistFromHome()) {
    constexpr uint32_t kFinale = 6815, kSetUp = 6816;
    wr(g.base, statics + 4 * kFinale, 0), wr(g.base, statics + 4 * kSetUp, 0);
  }
  const bool next_round = g.Global(kRoundsState) & 1;  // straight to the next, with no list of people
  // In some versus jobs the best of the winners are the small team of the next round, and the mission
  // script has told the player their side. The launcher has one of the small team deal out the
  // sides, begins with that one, and finds nobody but the player for it.
  constexpr uint32_t kOptions2 = 1592438, kSmallTeam = 1u << 10;
  if (next_round && state >= 1 && state <= 37 && g.Global(kJobType) == 0 && (g.Global(kOptions2) & kSmallTeam)) {
    constexpr uint32_t kSlots = 2761, kSlotSize = 85, kDealt = 77, kSides = 5;  // sides: a word in every four
    if (g_lobby.side < 0) {
      g_lobby.side = std::clamp(int(g.Global(PlayerInfo(0) + 103)), 0, 3);
      std::string rows;
      for (uint32_t i = 0; i < std::min(18u, g.Global(1660717)); i++) rows += fmt::format(" {}:{}", int(g.Global(1660719 + 35 * i)), int(g.Global(1660720 + 35 * i)));
      REXLOG_INFO("[online] next round on side {}, small team {}, launcher {}, participant {}, table{}", g_lobby.side, g.Global(2399040), state, int(g.Call(kParticipantId, {})), rows);
    }
    if (const uint32_t own = g.Call(kParticipantId, {}); own < 32) {
      const uint32_t slot = statics + 4 * (kSlots + kSlotSize * own);
      for (uint32_t i = 0; i < 18; i++) wr(g.base, slot + 4 * (kSides + 4 * i), uint32_t(g_lobby.side));
      wr(g.base, slot + 4 * kDealt, rd(g.base, slot + 4 * kDealt) | 1u << 3);
    }
  }
  if (state < 1 || state > 37 || own_entry >= uint32_t(kMaxPlayers) || (!g.Global(kInLobby) && !next_round)) {
    if (g_lobby.open) {
      REXLOG_INFO("[online] lobby closed");
      NoLobbyBodies(g);
    }
    const int side = next_round && state >= 1 ? g_lobby.side : -1;
    g_lobby = {};
    g_lobby.side = side;
    return;
  }
  if (!g_lobby.shown && !next_round && !g_lobby.open) {  // someone else each time, but for those of the job just over
    constexpr uint32_t kTogether = 90000;
    if ((!g_job_ended || now - g_job_ended > kTogether) && !PlaylistOn(g)) NoLobbyBodies(g), g_crew.clear();
  }
  g_lobby.open = true;
  const size_t wanted = WantedBots(g);
  g_lobby.started = state >= 20 || next_round;
  GatherCrew(g, wanted);
  if (g_lobby.shown > wanted) g_lobby.shown = wanted;
  if (g_lobby.started) {
    g_lobby.shown = wanted;
  } else if (g_lobby.shown < wanted && int32_t(now - g_lobby.next_at) >= 0) {
    if (!g_lobby.shown) REXLOG_INFO("[online] lobby: {} places, {} computer players", g.Global(kJobPlaces), wanted);
    g_lobby.shown++;
    g_lobby.next_at = now + uint32_t(250 + Random(900));
  }
  if (g.Global(kInLobby)) ShowInList(g, own_entry);
  const bool finale_from_home = HeistFromHome() && HeistLobby(g) && g.Global(kJobSubtype) == 1;  // the parts are given at the board
  if (const uint32_t subtype = g.Global(kJobSubtype); !finale_from_home && !g_lobby.part_given && state >= 10 && state <= 20 && g.Global(kJobType) == 0 && (subtype == 1 || subtype == 7)) {
    const uint32_t part = uint32_t(HeistPart(g));
    g.SetGlobal(1592477, part), g.SetGlobal(2399555 + 48 * own_entry, part);
    g_lobby.part_given = true;
    REXLOG_INFO("[online] heist: the player's part is {}", part);
  }
  if (!g_lobby.started) return;

  // The screens after it: everyone is there, has a team and is ready.
  auto team = LobbyTeams(g, g_lobby.shown);
  if (finale_from_home) {
    if (state == 26) CrewBoard(g, uint32_t(g_lobby.shown), now);
    for (uint32_t p = 1; p <= g_lobby.shown; p++)
      if (const int part = PartOnBoard(g, p); state >= 25 && part >= 0 && part < 4) team[p] = part;
  }
  for (uint32_t p = 1; p <= g_lobby.shown; p++) {
    const uint32_t info = PlayerInfo(p);
    g.SetGlobal(2394222 + p, 1);
    g.SetGlobalBit(2394219, int(p), true);
    g.SetGlobal(info + 163, state);
    if (g.Global(info + 178) == 8) g.SetGlobal(info + 178, 0);
    g.SetGlobal(info + 184, g_crew[p - 1].level);
    g.SetGlobal(info + 103, uint32_t(team[p]));
    g.SetGlobalBit(info + 106, 5, false);
    g.SetGlobalBit(kReady + 30 * p, 5, true);
    g.SetGlobal(kReady + 30 * p + 19, 1);
  }
  if (PairLobby(g)) PairLobbyTick(g, uint32_t(g_lobby.shown));
  if (HeistLobby(g) && state < 37) LobbyBodies(g);
}

// ---- the match ----------------------------------------------------------------------------------

constexpr uint32_t kPlayerOk = 2394222;  // one word a player: may be looked at

// A gang attack has no lobby: two to four of those who are about come and join in.
size_t GangGuests() {
  const int asked = REXCVAR_GET(gtav_online_bots);
  return size_t(asked < 0 ? 2 + Random(3) : std::min(asked, 4));
}

void StartMatch(const Game& g, Mode mode, uint32_t thread, uint32_t id) {
  g_match = {};
  g_match.mode = mode;
  g_match.thread = thread, g_match.thread_id = id;
  g_match.statics = rd(g.base, thread + 84);
  // One against one there may be no job any more, or never was, that says so.
  const bool pair = mode == Mode::kTennis || mode == Mode::kRange || mode == Mode::kDarts || mode == Mode::kArmWrestling || mode == Mode::kImpromptu;
  // Whoever is about and likes a race.
  const int asked = REXCVAR_GET(gtav_online_bots);
  const size_t count = mode == Mode::kSprint ? size_t(asked < 0 ? 3 + Random(4) : std::min(asked, 7)) : pair ? size_t(REXCVAR_GET(gtav_online_bots) != 0 || mode == Mode::kImpromptu) : mode == kGangAttack ? GangGuests() : WantedBots(g);
  GatherCrew(g, count);
  NoLobbyBodies(g);
  g_match.bots.assign(g_crew.begin(), g_crew.begin() + ptrdiff_t(count));
  REXLOG_INFO("[online] match {}: {} places, {} computer players", id, g.Global(kJobPlaces), count);
  for (const Bot& bot : g_match.bots) REXLOG_INFO("[online]   {}, rank {}, skill {:.2f}, {}", bot.name, bot.level, bot.skill, bot.woman ? "woman" : "man");
}

// The job's script is gone, and with it all it had created. Nobody of the match is left in free
// roam, or it would wait for them.
void EndMatch(const Game& g) {
  REXLOG_INFO("[online] match {} ended", g_match.thread_id);
  if (g_match.mode == Mode::kMission) SwapBack(g, nullptr);  // nothing to do when the script has ended by itself
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    Bot& bot = g_match.bots[p - 1];
    ShowTag(g, bot, false);
    if (p <= g_crew.size()) g_crew[p - 1].look = bot.look;
    const uint32_t info = PlayerInfo(p);
    for (uint32_t w : {5u, 6u, 7u, 8u, 163u, 165u}) g.SetGlobal(info + w, 0);
    g.SetGlobal(info + 14, g.Global(info + 14) & ~(3u << 4));
    g.SetGlobalBit(info + 49, 23, false);
    for (uint32_t w : {0u, 165u, 208u, 218u}) g.SetGlobal(PlayerState(p) + w, 0);
    g.SetGlobal(kPlayerOk + p, 0);
    g.SetGlobalBit(kReady + 30 * p, 5, false);
    g.SetGlobal(kReady + 30 * p + 19, 0);
  }
  if (!g_match.bots.empty() && !(g.Global(kRoundsState) & 1) && !PlaylistOn(g) && !SecondPartNext(g)) SomeLeave(g);
  g_job_ended = std::max(1u, g.Call(kGetNetworkTime, {}));
  g_match = {};
  g_watched = 0;
  CoopEnd(g);
}

}  // namespace

void ScriptEnds(PPCContext& ctx, uint8_t* base, uint32_t thread) {
  if (thread && thread == g_match.thread && g_match.mode == Mode::kMission) SwapBack(Game{ctx, base}, nullptr);
}

std::vector<Bot>& Crew(const Game& g, size_t count) {
  GatherCrew(g, count);
  return g_crew;
}

void FirstInCrew(const Game& g, size_t who) {
  if (!who || who >= g_crew.size()) return;
  std::swap(g_crew[0], g_crew[who]);
  std::swap(g_crew[0].name_at, g_crew[who].name_at);  // every place has its own text in guest memory
  for (size_t i : {size_t(0), who}) GuestText(g.base, g_crew[i].name, g_crew[i].name_at);
}

// ---- shared by the modes ------------------------------------------------------------------------

bool ModelsReady(const Game& g, std::initializer_list<uint32_t> more) {
  bool ready = true;
  const auto need = [&](uint32_t model) {
    if (!g.Call(kHasModelLoaded, {model})) g.Call(kRequestModel, {model}), ready = false;
  };
  for (uint32_t model : g_match.vehicle_models) need(model);
  for (uint32_t model : more) need(model);
  need(kMan), need(kWoman);
  return ready;
}

void ShowTag(const Game& g, Bot& bot, bool show) {
  if (!show) {
    if (bot.tag != kNone) g.Call(kRemoveGamerTag, {bot.tag});
    bot.tag = kNone, bot.tag_shown = false;
    return;
  }
  if (bot.tag == kNone) {
    static const uint32_t empty = GuestText(g.base, "", 0);
    bot.tag = g.Call(kCreateFakeGamerTag, {bot.ped, NameOver(g, bot), 0, 0, empty, 0});
    if (bot.tag >= 32) bot.tag = kNone;
  }
  if (bot.tag == kNone || bot.tag_shown) return;
  bot.tag_shown = true;
  g.Call(kSetGamerTagVisibility, {bot.tag, 0, 1});  // the name
}

void AddBlip(const Game& g, Bot& bot, uint32_t entity, uint32_t colour, float scale) {
  bot.blip = g.Call(kAddBlipForEntity, {entity});
  if (!bot.blip) return;
  g.Call(kSetBlipScale, {bot.blip, F(scale)});
  g.Call(kSetBlipColour, {bot.blip, colour});
  g.Call(kSetBlipAsShortRange, {bot.blip, 1});
}

void RemoveBlip(const Game& g, Bot& bot) {
  if (!bot.blip) return;
  wr(g.base, g.Scratch(), bot.blip);
  g.Call(kRemoveBlip, {g.Scratch()});
  bot.blip = 0;
}

void Feed(const Game& g, const char* label, std::initializer_list<uint32_t> names) {
  static std::unordered_map<std::string, uint32_t> labels;
  uint32_t& at = labels[label];
  if (!at) at = GuestText(g.base, label, 0);
  g.Call(kBeginFeedPost, {at});
  for (uint32_t name : names) g.Call(kAddTextPlayerName, {name});
  g.Call(kEndFeedPostTicker, {0, 1});
}

void Present(const Game& g, uint32_t player) {
  const uint32_t info = PlayerInfo(player);
  g.SetGlobal(kPlayerOk + player, 1);
  g.SetGlobal(PlayerState(player), 4);
  // May be watched by those who are done.
  g.SetGlobalBit(PlayerState(player) + 165, 30, true);
  g.SetGlobalBit(PlayerState(player) + 165, 31, false), g.SetGlobalBit(PlayerState(player) + 165, 2, false);
  g.SetGlobalBit(info + 114, 6, true), g.SetGlobalBit(info + 114, 2, false);
  g.SetGlobal(info + 163, 0);  // not in a lobby
  if (g.Global(info + 178) == 8) g.SetGlobal(info + 178, 0);  // not a spectator
  g.SetGlobal(info + 184, g_match.bots[player - 1].level);
  g.SetGlobalBit(info + 49, 14, false);
  g.SetGlobalBit(info + 285, 0, true);
  g.SetGlobal(info + 287, 0);
}

void Votes(const Game& g, uint32_t player) {
  Bot& bot = g_match.bots[player - 1];
  const uint32_t mine = PlayerInfo(0), theirs = PlayerInfo(player);
  // "Continue" on the results and the state of the vote screen follow the player's own.
  constexpr uint32_t kJobVote = 1u << 4 | 1u << 5;
  g.SetGlobal(theirs + 14, (g.Global(theirs + 14) & ~kJobVote) | (g.Global(mine + 14) & kJobVote));
  g.SetGlobal(theirs + 5, g.Global(mine + 5));
  g.SetGlobalBit(theirs + 49, 23, g.Global(mine + 49) >> 23 & 1);
  g.SetGlobalBit(theirs + 7, 0, g.Global(mine + 7) & 1);
  const uint32_t screen = g.Global(mine + 8);
  g.SetGlobal(theirs + 8, screen);
  if (screen == 1 || screen == 3) {  // a new round
    g.SetGlobal(theirs + 6, 0);
    bot.vote_wait = 30 + Random(300);
  }
  const uint32_t flags = g.Global(867113);
  const bool voting = g.Global(867112) == 1 && (flags >> 6 & 1) && g.Global(867017) == kNone;
  if (!voting || g.Global(theirs + 6) || --bot.vote_wait > 0) return;
  const uint32_t own_vote = g.Global(mine + 6);
  // Less than half of the votes before the player has voted, or theirs would decide alone.
  if (!own_vote && (g.Global(867061) + 1) * 2 >= g_match.bots.size() + 1) return;
  if (own_vote && bot.follows_player && own_vote < 1u << 18) {
    g.SetGlobal(theirs + 6, own_vote);
    return;
  }
  // One of the six jobs on the screen now.
  const uint32_t page = flags >> 5 & 1 ? 12 : flags >> 2 & 1 ? 6 : 0;
  std::vector<uint32_t> tiles;
  for (uint32_t i = page; i < page + 6; i++)
    if (g.Global(867021 + i) != kNone) tiles.push_back(i);
  if (!tiles.empty()) g.SetGlobal(theirs + 6, 1u << tiles[size_t(Random(int(tiles.size())))]);
}

namespace {

// ---- which script is asking ---------------------------------------------------------------------

enum Scope : uint8_t { kNowhere = 0, kInLobbyScreens = 1, kInJob = 2, kInLobbyList = 4, kInRoam = 8, kInPlaylist = 16 };

constexpr uint32_t kRaceScript = 0xEB004E0E, kDeathmatchScript = 0xE62128CB, kMissionScript = 0x6C2CE225,
                   kSurvivalScript = 0x514A6D17, kParachuteScript = 0xBE3E7D03,
                   kGolfScript = 0xCF654B49, kTennisScript = 0xE3940B1C, kRangeScript = 0x1F538C61, kDartsScript = 0x2A10CF0C,
                   kArmWrestlingScript = 0x3C77F4AA, kImpromptuScript = 0xAD453307, kGangScript = 0x055EDE8C, kSprintScript = 0x804DA739,
                   kLauncherScript = 0xA3FB8A5E, kFreemodeScript = 0xC875557D, kPlaylistScript = 0x56E10D97;

Mode ModeOf(uint32_t script) {
  switch (script) {
    case kRaceScript: return Mode::kRace;
    case kDeathmatchScript: return Mode::kDeathmatch;
    case kMissionScript: return Mode::kMission;
    case kSurvivalScript: return Mode::kSurvival;
    case kParachuteScript: return Mode::kParachute;
    case kGolfScript: return Mode::kGolf;
    case kTennisScript: return Mode::kTennis;
    case kRangeScript: return Mode::kRange;
    case kDartsScript: return Mode::kDarts;
    case kArmWrestlingScript: return Mode::kArmWrestling;
    case kImpromptuScript: return Mode::kImpromptu;
    case kGangScript: return kGangAttack;
    case kSprintScript: return Mode::kSprint;
    default: return Mode::kNone;
  }
}

bool g_inside = false;               // a command called from here, not from a script
std::vector<Bot>* g_people = nullptr;  // whom the calling script knows
size_t g_people_count = 0;

Bot* Person(uint32_t player) { return player >= 1 && player <= g_people_count ? &(*g_people)[player - 1] : nullptr; }

// The session starts a job once as many people as its minimum have asked for it, and only the
// player ever does. One is enough for all of them: the lobby counts the computer players too, and
// still refuses a job that has too few with them.
void OnePersonIsEnough(const Game& g) {
  const auto one = [&](uint32_t at) {
    if (g.HasGlobal(at) && g.Global(at) > 1 && g.Global(at) < 32) g.SetGlobal(at, 1);
  };
  // The tables of jobs, 75 words each: Rockstar's, the verified ones and the player's own. Then the
  // jobs the session has open, the one that is in no table and the one that is loaded.
  for (uint32_t i = 0; i < 518; i++) one(794146 + 75 * i);
  for (uint32_t i = 0; i < 50; i++) one(838543 + 75 * i);
  for (uint32_t i = 0; i < 62; i++) one(842866 + 75 * i);
  for (uint32_t i = 0; i < 18; i++)
    if (g.HasGlobal(2379188) && g.Global(2379122 + 74 * i)) one(2379188 + 74 * i);
  if (g.HasGlobal(2380454) && g.Global(2380454)) one(2380511);
  if (g_lobby.shown) one(1592442);
}

// Free roam starts tennis and arm wrestling only for two people on the network, whatever the lobby
// says. An activity marked as downloaded content needs one. The mark is there only while the request
// is being judged: left on, free roam would go and look for that content.
void OnePersonMayPlay(const Game& g) {
  constexpr uint32_t kRequests = 2388296, kWaiting = 3, kDefinitions = 1319721, kCounts = 1320504;
  static uint32_t marked = 0;  // the activity, or 0
  if (!marked && (!g.HasGlobal(kJobType) || (g.Global(kJobType) != 12 && g.Global(kJobType) != 15))) return;
  const uint32_t activity = marked ? marked : g.Global(kJobType) == 15 ? 53 : 57;
  if (!g.HasGlobal(kRequests) || !g.HasGlobal(kCounts)) return;
  bool waiting = false;
  for (uint32_t r = 0; r < 16; r++)
    if (g.Global(kRequests + 40 * r) == kWaiting && g.Global(kRequests + 40 * r + 3) == activity) waiting = true;
  if (waiting == (marked != 0)) return;
  const uint32_t count = g.Global(kCounts + 6 * activity), first = g.Global(kCounts + 6 * activity + 1);
  if (count < 1 || count > 32 || first > 130 || first + count > 130) {
    static bool told = false;
    if (!told) REXLOG_WARN("[online] activity {}: odd definitions, {} from {}", activity, count, first);
    told = true;
    return;
  }
  for (uint32_t i = first; i < first + count; i++) g.SetGlobalBit(kDefinitions + 6 * i, 3, waiting);
  marked = waiting ? activity : 0;
  REXLOG_INFO("[online] activity {}: one person is {}enough", activity, waiting ? "" : "no longer ");
}

// ---- watching -----------------------------------------------------------------------------------
//
// The game's own spectator camera needs someone the network knows and does nothing without; this
// one follows from behind.

void WatchTick(const Game& g) {
  static uint32_t camera = 0, shown = 0;
  static Vec from;
  static float heading = 0;
  if (!g.Exists(g_watched)) g_watched = 0;
  if (!g_watched) {
    if (camera) {
      g.Call(kRenderScriptCams, {0, 0, 3000, 1, 0});
      g.Call(kDestroyCam, {camera, 0});
      g.Call(kSetFocusEntity, {g.Call(kPlayerPedId, {})});
    }
    camera = shown = 0;
    return;
  }
  const uint32_t vehicle = g.Call(kGetVehiclePedIsIn, {g_watched, 0});
  const Vec at = g.Coords(g_watched);
  const float wanted = AsFloat(g.Call(kGetEntityHeading, {vehicle ? vehicle : g_watched}));
  const bool fresh = shown != g_watched;
  heading += fresh ? wanted - heading : std::remainder(wanted - heading, 360.0f) * 0.06f;
  const float away = vehicle ? 7.5f : 3.6f, angle = heading / 57.29578f;
  const Vec behind = at + Vec{std::sin(angle) * away, -std::cos(angle) * away, vehicle ? 2.6f : 1.5f};
  from = fresh ? behind : from + (behind - from) * 0.15f;
  if (!camera) {
    static const uint32_t kind = GuestText(g.base, "DEFAULT_SCRIPTED_CAMERA", 0);
    camera = g.Call(kCreateCamWithParams, {kind, F(from.x), F(from.y), F(from.z), 0, 0, 0, F(50.0f), 1, 2});
    g.Call(kRenderScriptCams, {1, 0, 3000, 1, 0});
  }
  if (fresh) {
    g.Call(kSetFocusEntity, {g_watched});
    REXLOG_INFO("[online] watching {:X}, camera {:X}", g_watched, camera);
  }
  shown = g_watched;
  g.Call(kSetCamCoord, {camera, F(from.x), F(from.y), F(from.z)});
  g.Call(kPointCamAtCoord, {camera, F(at.x), F(at.y), F(at.z + 0.6f)});
}

// Where the crew's bodies are in the guest's memory, for the engine's own code on any thread.
std::array<std::atomic<uint32_t>, kMaxPlayers> g_bodies;

void KnowBodies(const Game& g) {
  constexpr uint32_t kThings = 0x83DDDCD0;
  const uint32_t things = rd(g.base, kThings), list = things ? rd(g.base, things) : 0, size = things ? rd(g.base, things + 12) : 0;
  for (size_t i = 0; i < g_bodies.size(); i++) {
    const uint32_t ped = i < g_match.bots.size() ? g_match.bots[i].ped : 0;
    g_bodies[i].store(ped && list && g.Exists(ped) ? rd(g.base, list + (ped >> 8) * size + 4) : 0, std::memory_order_relaxed);
  }
}

// Once a frame, whichever script is first.
void EveryFrame(const Game& g) {
  KnowBodies(g);
  // In a solo session (type 10) the scripts offer no job made for more than one player. The next
  // closest thing, by invitation only (11), has all of them, and nobody can come here anyway.
  constexpr uint32_t kSessionType = 1315324;
  if (g.HasGlobal(kSessionType) && g.Global(kSessionType) == 10) {
    g.SetGlobal(kSessionType, 11);
    REXLOG_INFO("[online] solo session shown as one by invitation");
  }
  if (g.Frame() % 64 == 0 || g_lobby.shown) OnePersonIsEnough(g);
  // Nobody is kept waiting by someone who does nothing: the session never throws the player out.
  constexpr uint32_t kIdleFor = 1325828;
  if (g.HasGlobal(kIdleFor)) g.SetGlobal(kIdleFor, 0);
  if (g_match.thread && rd(g.base, g_match.thread + 4) != g_match.thread_id) EndMatch(g);
  PlaylistOver(g);
  AfterHeist(g);
  SecondPart(g);
  HeistMoney(g);
  missing::EveryFrame(g);
  OnePersonMayPlay(g);
  if (const int duel = REXCVAR_GET(gtav_online_duel); duel > 0 && StartImpromptu(g, duel == 2))
    rex::cvar::SetFlagByName("gtav_online_duel", "0");
}

// Whom the calling script should know. Moves the lobby or the match on once a frame, before the
// script looks at it.
Scope Where(PPCContext& ctx, uint8_t* base) {
  if (g_inside) return kNowhere;
  const Game g{ctx, base};
  const uint32_t thread = g.Thread();
  if (!thread) return kNowhere;
  const uint32_t frame = g.Frame();
  static uint32_t last_frame = 0;
  g_inside = true;
  if (frame != last_frame) last_frame = frame, EveryFrame(g);
  Scope scope = kNowhere;
  switch (const uint32_t script = rd(base, thread + 176)) {
    case kLauncherScript:
      if (frame != g_lobby.frame) {
        {  // the lobby's states and why it ends
          static std::array<uint32_t, 5> last{};
          const uint32_t statics = rd(base, thread + 84);
          const std::array<uint32_t, 5> at{g.Global(PlayerInfo(0) + 163), g.Global(2401217), rd(base, statics + 4 * 4575),
                                           g.Global(PlayerInfo(0) + 103), g.Global(PlayerInfo(0) + 106)};
          if (at != last)
            REXLOG_INFO("[online] launcher state {} reason {} listed {} team {} bits {:X}", at[0], int(at[1]), int(at[2]), int(at[3]), at[4]);
          last = at;
        }
        LobbyTick(g, rd(base, thread + 84));
        g_lobby.frame = frame;
      }
      g_people = &g_crew, g_people_count = g_lobby.shown;
      scope = !g_lobby.shown ? kNowhere : g_lobby.started ? Scope(kInLobbyScreens | kInLobbyList) : kInLobbyList;
      break;
    case kRaceScript:
    case kParachuteScript:
    case kDeathmatchScript:
    case kSurvivalScript:
    case kGolfScript:
    case kTennisScript:
    case kRangeScript:
    case kDartsScript:
    case kArmWrestlingScript:
    case kImpromptuScript:
    case kSprintScript:
    case kGangScript:
    case kMissionScript: {
      if (script == kMissionScript && !WantedBots(g)) break;
      const uint32_t id = rd(base, thread + 4);
      if (thread != g_match.thread || id != g_match.thread_id) {
        if (g_match.thread) EndMatch(g);
        StartMatch(g, ModeOf(script), thread, id);
      }
      if (frame != g_match.frame) {
        g_match.frame = frame;
        g.Call(kGetFinalRenderedCamCoord, {}, &g_match.viewer);
        WatchTick(g);
        for (Bot& bot : g_match.bots)
          if ((frame & 7) == 0 && g.Exists(bot.ped)) bot.seen_at = g.Coords(bot.ped);
        if (g_match.mode == kGangAttack) GangTick(g);
        else switch (g_match.mode) {
          case Mode::kRace: RaceTick(g); break;
          case Mode::kParachute: ParachuteTick(g); break;
          case Mode::kMission: MissionTick(g); break;
          case Mode::kSurvival: SurvivalTick(g); break;
          case Mode::kGolf: GolfTick(g); break;
          case Mode::kTennis: TennisTick(g); break;
          case Mode::kRange: RangeTick(g); break;
          case Mode::kDarts: DartsTick(g); break;
          case Mode::kArmWrestling: ArmWrestlingTick(g); break;
          case Mode::kImpromptu: ImpromptuTick(g); break;
          case Mode::kSprint: SprintTick(g); break;
          default: DeathmatchTick(g);
        }
      }
      if (g_match.mode == Mode::kGolf) GolfBetween(g);
      g_people = &g_match.bots, g_people_count = g_match.bots.size();
      scope = g_match.bots.empty() ? kNowhere : kInJob;
      break;
    }
    case kPlaylistScript: {
      static uint32_t playlist_frame = 0;
      if (frame != playlist_frame) {
        playlist_frame = frame;
        PlaylistTick(g, rd(base, thread + 84), uint32_t(g_match.thread ? g_match.bots.size() : g_lobby.started ? g_lobby.shown : 0));
        GatherCrew(g, PlaylistPeople());
      }
      g_people = &g_crew, g_people_count = PlaylistPeople();
      scope = kInPlaylist;
      break;
    }
    case kFreemodeScript: {
      static uint32_t roam_frame = 0;
      OnePersonMayPlay(g);
      if (frame != roam_frame) roam_frame = frame, RoamTick(g), LifeTick(g, LobbyAway(g), Indoors(g));
      if (std::vector<Bot>* shown = RoamShown()) g_people = shown, g_people_count = 1, scope = kInRoam;
      break;
    }
    default: break;
  }
  g_inside = false;
  return scope;
}

// ---- the commands that say who is there ---------------------------------------------------------

struct Request {
  uint8_t* base;
  uint32_t call;
  PPCContext* ctx;
  uint32_t Arg(uint32_t i) const { return rd(base, rd(base, call + 8) + 4 * i); }
  void SetArg(uint32_t i, uint32_t v) const { wr(base, rd(base, call + 8) + 4 * i, v); }
  bool Answer(uint32_t v) const {
    wr(base, rd(base, call), v);
    return true;
  }
  // Who a gamer handle in memory belongs to: 1..N, or 0.
  uint32_t Holder(uint32_t handle) const {
    for (uint32_t i = 0; handle && i < g_people_count; i++) {
      const Bot& bot = (*g_people)[i];
      if (bot.handle[1] && rd(base, handle) == bot.handle[0] && rd(base, handle + 4) == bot.handle[1]) return i + 1;
    }
    return 0;
  }
};

// Each answers for a computer player and leaves everyone else to the game's own command.
struct Command {
  uint32_t address;
  uint8_t scopes;
  bool (*answer)(const Request&);
  void (*after)(const Request&) = nullptr;  // puts the game's own answer right
};
constexpr auto kYes = [](const Request& r) { return Person(r.Arg(0)) && r.Answer(1); };
constexpr auto kNo = [](const Request& r) { return Person(r.Arg(0)) && r.Answer(0); };
constexpr auto kSame = [](const Request& r) { return Person(r.Arg(0)) && r.Answer(r.Arg(0)); };
constexpr auto kPed = [](const Request& r) {
  const Bot* bot = Person(r.Arg(0));
  return bot && r.Answer(bot->ped);
};
constexpr auto kName = [](const Request& r) {
  const Bot* bot = Person(r.Arg(0));
  return bot && r.Answer(bot->name_at);
};
constexpr auto kOurHandle = [](const Request& r) { return r.Holder(r.Arg(0)) && r.Answer(1); };
constexpr auto kNotOurHandle = [](const Request& r) { return r.Holder(r.Arg(0)) && r.Answer(0); };
constexpr auto kWatch = [](const Request& r) {
  const uint32_t ped = r.Arg(0) ? r.Arg(1) : 0;
  const bool ours = ped && std::any_of(g_people->begin(), g_people->end(), [&](const Bot& b) { return b.ped == ped; });
  g_watched = ours ? ped : 0;
  return ours;
};
// Tennis and arm wrestling give the host's side to their second participant. Only there the player is
// participant 1 and the computer player participant 0; the player numbers stay as they are.
bool Swapped() { return g_people != &g_crew && (g_match.mode == Mode::kTennis || g_match.mode == Mode::kArmWrestling) && !g_match.bots.empty(); }
// Everyone's participant number is given here, the player's too: the game may have given them any.
constexpr auto kNumber = [](const Request& r) {
  const uint32_t who = r.Arg(0);
  return r.Answer(who > g_people_count ? kNone : Swapped() ? who ^ 1 : who);
};
constexpr auto kOwnNumber = [](const Request& r) { return r.Answer(Swapped()); };
constexpr uint8_t kMembers = kInJob | kInPlaylist, kPlayers = kMembers | kInLobbyScreens, kEverywhere = kPlayers | kInLobbyList,
                  kAlsoInRoam = kPlayers | kInRoam, kJobOrRoam = kInJob | kInRoam;

// The board of a finale says what the set-up has cost its leader. Here it costs nothing (HeistMoney).
bool g_leaders_cost = false;

constexpr Command kCommands[] = {
    // GET_FILENAME_FOR_AUDIO_CONVERSATION: a line whose text is not there is called "NULL". Jobs take the first
    // letter for the number of the speaker, N is 23, and with 16 speakers that ends the whole job.
    {0x82C80A38, kInJob, [](const Request&) { return false; }, [](const Request& r) {
       constexpr uint32_t kNoughts = 0x83993E18;
       const auto text = [&](uint32_t at) { return at ? reinterpret_cast<const char*>(r.base + at) : ""; };
       const std::string_view line = text(r.Arg(0));
       if (!line.ends_with("SL") || std::strcmp(text(rd(r.base, rd(r.base, r.call))), "NULL") || std::strcmp(text(kNoughts), "0000")) return;
       REXLOG_WARN("[online] no text for the line {}", line);
       r.Answer(kNoughts);
     }},
    {0x82C7E900, kInLobbyScreens, [](const Request& r) {  // BEGIN_SCALEFORM_MOVIE_METHOD(movie, name)
       g_leaders_cost = r.Arg(1) && !std::strcmp(reinterpret_cast<const char*>(r.base + r.Arg(1)), "SET_LEADER_COST");
       return false;
     }},
    {0x82C7EAC0, kInLobbyScreens, [](const Request& r) {  // SCALEFORM_MOVIE_METHOD_ADD_PARAM_INT
       if (g_leaders_cost) r.SetArg(0, 0);
       return false;
     }},
    {0x82CDDAD0, kMembers, [](const Request& r) {  // NETWORK_IS_PARTICIPANT_ACTIVE
       if (g_match.mode != Mode::kTennis || g_people == &g_crew || r.Arg(0)) return r.Answer(r.Arg(0) <= g_people_count);
       return r.Answer(g_match.bots[0].ped || g_match.started);  // not before there is someone to look at
     }},
    {0x82CDD9A0, kMembers, kNumber},  // NETWORK_GET_PLAYER_INDEX(participant)
    {0x82CDD9E0, kMembers, kNumber},  // NETWORK_GET_PARTICIPANT_INDEX(player)
    {0x82CDDE50, kMembers, kOwnNumber},  // PARTICIPANT_ID
    {0x82CDDC30, kMembers, kOwnNumber},  // NETWORK_GET_HOST_OF_THIS_SCRIPT
    {0x82CDDB78, kJobOrRoam | kInPlaylist, kYes},    // NETWORK_IS_PLAYER_A_PARTICIPANT
    {0x82CDDE08, kInJob, [](const Request& r) {  // NETWORK_IS_PLAYER_A_PARTICIPANT_ON_SCRIPT(player, name, instance)
       const uint32_t name = r.Arg(1);  // also asked about the big wheel and the roller coaster
       return Person(r.Arg(0)) && name && r.Answer(Joaat(reinterpret_cast<const char*>(r.base + name)) == rd(r.base, g_match.thread + 176));
     }},
    {0x82CDDB38, kAlsoInRoam, kYes},  // NETWORK_IS_PLAYER_ACTIVE
    {0x82CDDA58, kPlayers, kYes},  // NETWORK_IS_PLAYER_CONNECTED
    {0x82CE8CD0, kAlsoInRoam, [](const Request& r) {  // IS_PLAYER_PLAYING
       const Bot* bot = Person(r.Arg(0));
       return bot && r.Answer(g_people == &g_crew || (bot->ped && !bot->died_at));
     }},
    {0x82CE8B28, kJobOrRoam, [](const Request& r) {  // IS_PLAYER_DEAD
       const Bot* bot = Person(r.Arg(0));
       return bot && r.Answer(!bot->ped || bot->died_at);
     }},
    {0x82CE9818, kInJob, kYes},    // IS_PLAYER_CONTROL_ON
    {0x82CE8618, kAlsoInRoam, kPed},  // GET_PLAYER_PED
    {0x82CE86A0, kAlsoInRoam, kPed},  // GET_PLAYER_PED_SCRIPT_INDEX
    {0x82CE8848, kAlsoInRoam, kName},  // GET_PLAYER_NAME
    {0x82CDE810, kAlsoInRoam, kName},  // the same, for texts
    {0x82CE87C8, kAlsoInRoam, [](const Request& r) {  // GET_PLAYER_TEAM
       const Bot* bot = Person(r.Arg(0));
       if (g_match.mode == Mode::kMission || g_match.mode == Mode::kSurvival) return bot && r.Answer(uint32_t(g_match.side[r.Arg(0)]));
       if (g_match.mode == Mode::kRace && bot && rd(r.base, g_match.statics + 4 * race::kMode) != race::kNoContact &&
           (rd(r.base, g_match.statics + 4 * race::kMode) == race::kRally || rd(r.base, g_match.statics + 4 * race::kTeamOption) == 1))
         return r.Answer(r.Arg(0) / 2);
       const bool teams = g_match.mode == Mode::kDeathmatch && bot && bot->team >= 0;
       return bot && r.Answer(uint32_t(teams ? bot->team : -1));
     }},
    {0x82CE8838, kAlsoInRoam, [](const Request& r) { return Person(r.Arg(0)) != nullptr; }},  // SET_PLAYER_TEAM
    // Watching someone when the player is out.
    {0x82CF4C50, kInJob, kWatch},  // NETWORK_SET_IN_SPECTATOR_MODE(on, ped)
    {0x82CF4C70, kInJob, kWatch},  // .._EXTENDED
    {0x82CE06B0, kInJob, [](const Request& r) { return g_watched != 0 && r.Answer(1); }},  // NETWORK_IS_IN_SPECTATOR_MODE
    {0x82CE8C10, kJobOrRoam, kNo},     // GET_PLAYER_WANTED_LEVEL
    {0x82CE00E0, kInJob, kNo},     // IS_SPHERE_VISIBLE_TO_PLAYER
    {0x82CE0E30, kInJob, kNo},     // NETWORK_IS_PLAYER_CONCEALED
    {0x82CE0DC8, kJobOrRoam, [](const Request& r) {  // NETWORK_ARE_PLAYERS_IN_SAME_TUTORIAL_SESSION
       return (Person(r.Arg(0)) || Person(r.Arg(1))) && r.Answer(1);
     }},
    {0x82CDD8C0, kMembers, [](const Request& r) { return r.Answer(uint32_t(g_people_count + 1)); }},  // NETWORK_GET_NUM_PARTICIPANTS
    {0x82CDDA20, kMembers, [](const Request& r) { return r.Answer(uint32_t(g_people_count + 1)); }},  // .._NUM_CONNECTED_PLAYERS
    {0x82CDDA98, kMembers, [](const Request& r) { return r.Answer(uint32_t(g_people_count + 1)); }},  // .._TOTAL_NUM_PLAYERS
    {0x82CF4818, kJobOrRoam, [](const Request& r) {  // NETWORK_GET_PLAYER_INDEX_FROM_PED
       const uint32_t ped = r.Arg(0);
       for (size_t i = 0; ped && i < g_people_count; i++)
         if ((*g_people)[i].ped == ped) return r.Answer(uint32_t(i + 1));
       return false;
     }},
    {0x82D0C0C0, kJobOrRoam, [](const Request& r) {  // IS_PED_A_PLAYER
       const uint32_t ped = r.Arg(0);
       return ped && std::any_of(g_people->begin(), g_people->end(), [&](const Bot& b) { return b.ped == ped; }) &&
              r.Answer(1);
     }},
    {0x82CDDEF8, kInRoam, [](const Request& r) {  // NETWORK_GET_ENTITY_KILLER_OF_PLAYER(player, &weapon)
       if (r.Arg(0) || !Person(1)) return false;
       if (r.Arg(1)) wr(r.base, r.Arg(1), RoamWeapon());
       return r.Answer(Person(1)->ped);
     }},
    // By gamer handle.
    {0x82CDE438, kAlsoInRoam, [](const Request& r) {  // NETWORK_HANDLE_FROM_PLAYER(player, &handle, words)
       const Bot* bot = Person(r.Arg(0));
       const uint32_t at = r.Arg(1);
       if (!bot || !at) return false;
       const uint32_t words = std::min(13u, r.Arg(2));
       for (uint32_t i = 0; i < words; i++) wr(r.base, at + 4 * i, i < 2 ? bot->handle[i] : 0);
       return true;
     }},
    {0x82CF4A00, kEverywhere, kOurHandle},     // NETWORK_IS_HANDLE_VALID
    {0x82CDE738, kEverywhere, kOurHandle},     // NETWORK_IS_GAMER_IN_MY_SESSION
    {0x82CDE6B8, kPlayers, [](const Request& r) {  // NETWORK_GET_PLAYER_FROM_GAMER_HANDLE
       const uint32_t player = r.Holder(r.Arg(0));
       return player && r.Answer(player);
     }},
    {0x82CDEBC8, kEverywhere, kNotOurHandle},  // NETWORK_IS_FRIEND
    {0x82CDF790, kEverywhere, kNotOurHandle},  // NETWORK_CLAN_PLAYER_IS_ACTIVE
    {0x82CDEF78, kEverywhere, kNotOurHandle},  // NETWORK_GAMER_HAS_HEADSET
    {0x82CDEFB8, kEverywhere, kNotOurHandle},  // NETWORK_IS_GAMER_TALKING
    {0x82CDF038, kEverywhere, kNotOurHandle},  // NETWORK_IS_GAMER_MUTED_BY_ME
    {0x82CDC900, kEverywhere, kNotOurHandle},  // NETWORK_IS_TRANSITION_HOST_FROM_HANDLE
    {0x82D13B38, kAlsoInRoam, [](const Request& r) {  // TRIGGER_SCRIPT_EVENT(queue, &data, words, player bits)
       const uint32_t data = r.Arg(1);
       if (g_match.mode == Mode::kMission && data && rd(r.base, data) == 111 && BotAt(rd(r.base, data + 8))) {
         MissionPoints(r.base, rd(r.base, data + 8), rd(r.base, data + 12));
         return true;
       }
       if (g_people == RoamShown() && data && rd(r.base, data) == 41) RoamAsked();  // invited to a duel
       const uint32_t bits = r.Arg(3), real = bits & ~(((1u << g_people_count) - 1) << 1);
       if (real == bits) return false;
       r.SetArg(3, real);  // no bits at all would mean the player themselves
       return real == 0;
     }},
};

PPCFunc* g_original[std::size(kCommands)] = {};

template <size_t I>
void Entry(PPCContext& ctx, uint8_t* base) {
  if ((Where(ctx, base) & kCommands[I].scopes) && kCommands[I].answer(Request{base, ctx.r3.u32, &ctx})) return;
  const uint32_t call = ctx.r3.u32;
  g_original[I](ctx, base);
  if (kCommands[I].after) kCommands[I].after(Request{base, call, &ctx});
}

template <size_t... I>
void InstallAll(std::index_sequence<I...>) {
  auto* functions = REX_KERNEL_STATE()->function_dispatcher();
  const auto install = [&](size_t i, PPCFunc* entry) {
    g_original[i] = functions->GetFunction(kCommands[i].address);
    if (g_original[i]) functions->SetFunction(kCommands[i].address, entry);
    else REXLOG_WARN("[online] script command {:08X} not found in the function table", kCommands[i].address);
  };
  (install(I, Entry<I>), ...);
}

}  // namespace

bool Testing() { return REXCVAR_GET(gtav_debug_commands); }

std::string Describe(PPCContext& ctx, uint8_t* base) {
  std::string text = fmt::format("mode {} thread {} bots {}", int(g_match.mode), g_match.thread_id, g_match.bots.size());
  for (size_t i = 0; i < g_match.bots.size(); i++) {
    const Bot& b = g_match.bots[i];
    text += fmt::format(" | {} {:X} {:X} side {} kills {} deaths {} score {} dead {} enemy {} at {:.1f} {:.1f} {:.1f} skill {:.2f} {} doing {} detour {} goal {:.0f} {:.0f} leg {:.0f} {:.0f} wants {} cargo {}",
                        i + 1, b.ped, b.vehicle, g_match.side[i + 1], b.kills, b.deaths, b.score, b.died_at ? 1 : 0,
                        Enemies(0, uint32_t(i + 1)) ? 1 : 0, b.seen_at.x, b.seen_at.y, b.seen_at.z, b.skill, b.name, int(b.doing), b.detour, b.goal.x, b.goal.y,
                        b.leg_end.x, b.leg_end.y, b.wants, b.cargo);
    const Game g{ctx, base};
    if (b.ped && g.Exists(b.ped) && !g.Dead(b.ped)) {
      const uint32_t enemy = b.target_player >= 0 ? PedOf(g, uint32_t(b.target_player)) : b.prey;
      const bool there = enemy && g.Exists(enemy);
      text += fmt::format(" hp {}+{} on {} {:.0f} m sees {} shoots {}", int(g.Call(kGetEntityHealth, {b.ped})), int(g.Call(kGetPedArmour, {b.ped})), b.target_player,
                          there ? Distance(g.Coords(b.ped), g.Coords(enemy)) : -1.0f, there ? g.Call(kHasEntityClearLosToEntity, {b.ped, enemy, 17}) : 0, g.Call(0x82D0C2C0, {b.ped}));
    }
  }
  return text + RoamDescribe() + LifeDescribe();
}

void Install() {
  if (REXCVAR_GET(xlive_local) && !g_original[0]) InstallAll(std::make_index_sequence<std::size(kCommands)>{});
}

bool IsCrew(uint32_t body) {
  for (const auto& b : g_bodies)
    if (body && b.load(std::memory_order_relaxed) == body) return true;
  return false;
}

}  // namespace gtav::online::bots

// May this person (r4) open a gate that opens by itself? In an online session most say: players only
// (bits 2 and 4 of r5), and the crew are players.
REX_EXTERN(__imp__sub_825C7778);
REX_HOOK_RAW(sub_825C7778) {
  constexpr uint32_t kPlayersOnly = 1u << 2 | 1u << 4;
  if ((ctx.r5.u32 & kPlayersOnly) && gtav::online::bots::IsCrew(ctx.r4.u32)) ctx.r5.u64 = ctx.r5.u32 & ~kPlayersOnly;
  __imp__sub_825C7778(ctx, base);
}
