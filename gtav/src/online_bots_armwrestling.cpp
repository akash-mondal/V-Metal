// gtav - a computer player at the arm wrestling tables (am_armwrestling); see online_bots.cpp.
//
// S1044 is what the host decides, S1077 the array of participants. The arm is a number from -1 to
// +1 that the host moves by what both have pulled since it last looked; who gets it to their end
// has won the round. After a round the player can ask for another, as often as they like.
//
// The script gives the host's side to the second participant. The computer player therefore has to
// be the first: for this script the two numbers are swapped (online_bots.cpp), and here slot 0 is
// the computer player's, slot 1 the person's. They sit across the table and move in step, which the
// script does for both once the computer player has been given the same kind of task.
//
// How fast a stick can be moved depends on the pad, and with keys on how many frames there are. So
// the computer player pulls about as hard as the player has shown they can, from their first pull on.

#include "online_bots_game.h"

namespace gtav::online::bots {

namespace {

enum : uint32_t {
  // New here.
  kAttachEntityToEntity = 0x82C9BBD0,  // who, to what, bone, place, rotation, and six more as the script has them
  kDetachEntity = 0x82CB26D0,
  kTaskMoveNetworkByName = 0x82D5D0E8,
  kIsTaskMoveNetworkActive = 0x82D3DE20,
  kTaskPlayAnim = 0x82D3D070,
  kRequestAnimDict = 0x82CF0DE0,
  kHasAnimDictLoaded = 0x82CF0DF0,
};

enum : uint32_t {
  // The person's own side of the script.
  kTable = 432,          // where it stands
  kOwnPull = 484,        // what the stick has done since it was last written down
  kSeat = 480,           // the thing they are attached to
  kAcross = 482,         // who sits on the other side
  kNextRound = 1390,     // there has been a round before
  kInPlace = 1398,       // both have their arms up
  // What the host decides.
  kHostState = 1044,
  kPhase = 1045,         // 0 before a round, 1 pulling, 2 decided
  kPlacesLength = 1049,
  kPlaces = 1050,        // where the arm was lately: the last one with a time is where it is
  kTimesLength = 1068,
  kTimes = 1069,
  kWinsOther = 1060,
  kWinsPerson = 1061,
  kFlags = 1062,
  kReadUpTo = 1063,      // in the other side's list of pulls
  // The participants.
  kSlotsLength = 1077,
  kSlots = 1078,
  kSlotSize = 39,
};

// In a participant's slot.
enum Field : uint32_t {
  kState = 0,
  kPlayer = 1,
  kName = 2,             // 16 words
  kPullsLength = 18,
  kPulls = 19,           // 15 of them, in a ring
  kStrength = 36,
  kBits = 37,
  kWriteAt = 38,
};

enum State : uint32_t { kApproaching = 2, kSitting = 3, kGripping = 4, kCountdown = 5, kWalkingUp = 6, kIntro = 7, kAtTable = 8, kAgain = 9, kLeaving = 10 };
enum Phase : uint32_t { kBefore = 0, kPulling = 1, kDecided = 2 };
enum Flag { kArmDown = 3, kAnotherRound = 5, kGo = 6 };
enum Bit { kIntroSeen = 1, kArmUp = 3, kReady = 4, kFacePulls = 5, kSeesArmDown = 6, kTaskRuns = 9, kPoseDone = 10, kStill = 11 };

constexpr uint32_t kOther = 0, kPerson = 1;
constexpr uint32_t kDistanceKnown = 2397012;  // a global: how far the other one has to the table, by event

// The steps of the player that the computer player takes with them. Never bit 0, which says that
// the table is taken and throws the player out, nor 7 and 12, for who has left.
constexpr uint32_t kTogether = 1u << kIntroSeen | 1u << 2 | 1u << kArmUp | 1u << kReady | 1u << kFacePulls | 1u << 8 | 1u << kPoseDone;

struct Table : View {
  uint32_t Slot(uint32_t who, uint32_t field) const { return Get(kSlots + kSlotSize * who + field); }
  float SlotFloat(uint32_t who, uint32_t field) const { return AsFloat(Slot(who, field)); }
  void Slot(uint32_t who, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * who + field, v); }
  bool Has(uint32_t who, int bit) const { return Slot(who, kBits) >> bit & 1; }
  void Give(uint32_t who, int bit) const { Slot(who, kBits, Slot(who, kBits) | 1u << bit); }
  bool Flag(int bit) const { return Get(kFlags) >> bit & 1; }
  float Arm() const {
    for (uint32_t i = 8; i-- > 0;)
      if (Get(kTimes + i)) return GetFloat(kPlaces + i);
    return 0;
  }
  bool Right() const {
    return Get(kSlotsLength) == 4 && Get(kPlacesLength) == 8 && Get(kTimesLength) == 8 && Slot(kOther, kPullsLength) == 15 && Slot(kPerson, kPullsLength) == 15;
  }
};

struct Bout {
  uint32_t id = 0;
  uint32_t began_at = 0, looked = 0;
  bool right = false, warned = false, alone = false;
  // At the table.
  bool seated = false, up = false;
  uint32_t asked_at = 0;
  std::string face;
  // How far the script has come, to see when it does not go on.
  uint32_t state = kNone, state_at = 0, phase = kNone, phase_at = 0, down_at = 0;
  // The round.
  bool pulling = false;
  uint32_t index = 0, pull_at = 0, pulls_from = 0, seen = 0;
  float unread = 0, lately = 0, best = 3.0f;  // what the player pulls each time
  float frames = 0, moving = 0, new_frames = 0, new_moving = 0;  // see Counts; new: since their last pull
  float form = 1, surge = 1;
  uint32_t surge_at = 0, surge_until = 0;
  uint32_t told_at = 0, told_state = kNone, told_phase = kNone;
} g_table;

constexpr uint32_t kPullEvery = 350;  // ms, as the script writes the player's own down

uint32_t Text(const Game& g, const char* text) {
  static std::unordered_map<std::string, uint32_t> texts;
  uint32_t& at = texts[text];
  if (!at) {
    const std::string_view all = text;
    at = REX_KERNEL_MEMORY()->SystemHeapAlloc(64);  // one of them is longer than GuestText takes
    for (uint32_t i = 0; i < 64; i++) g.base[at + i] = i < all.size() && i < 63 ? uint8_t(all[i]) : 0;
  }
  return at;
}

constexpr const char* kDictionary = "mini@arm_wrestling";

// ---- at the table -------------------------------------------------------------------------------

// Unseen above the table until the player has sat down.
void Appear(const Table& t, Bot& bot) {
  const Game& g = t.g;
  if (g.Exists(bot.ped)) return;
  bot.ped = 0, g_table.seated = false;
  const uint32_t dictionary = Text(g, kDictionary);
  const bool moves = g.Call(kHasAnimDictLoaded, {dictionary});
  if (!moves) g.Call(kRequestAnimDict, {dictionary});
  if (!ModelsReady(g) || !moves || g_match.frame < g_match.entity_wait) return;
  const Vec at{t.GetFloat(kTable), t.GetFloat(kTable + 1), t.GetFloat(kTable + 2)};
  if (at.x == 0 && at.y == 0) return;
  g_match.entity_wait = g_match.frame + 3;
  bot.ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(at.x), F(at.y), F(at.z + 1.0f), 0, 0, 0});
  if (!bot.ped) return;
  DressUp(g, bot);
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  g.Call(kSetEntityInvincible, {bot.ped, 1});
  g.Call(kSetEntityCollision, {bot.ped, 0, 0});
  g.Call(kFreezeEntityPosition, {bot.ped, 1});
  g.Call(kSetEntityVisible, {bot.ped, 0});
  REXLOG_INFO("[online] {} comes to the table at {:.1f} {:.1f} {:.1f}, skill {:.2f}", bot.name, at.x, at.y, at.z, bot.skill);
}

// Across from the player, tied to what the player is tied to: the two sit exactly as the paired
// movements want them.
void Sit(const Table& t, Bot& bot) {
  const Game& g = t.g;
  const uint32_t seat = t.Get(kSeat);
  if (g_table.seated || !bot.ped || !g.Exists(seat)) return;
  g_table.seated = true;
  g.Call(kFreezeEntityPosition, {bot.ped, 0});
  g.Call(kClearPedTasksImmediately, {bot.ped});
  g.Call(kAttachEntityToEntity, {bot.ped, seat, kNone, F(0.245f), F(1.195f), F(0.0f), F(0.0f), F(0.0f), F(180.0f), 0, 0, 0, 0, 2, 1});
  g.Call(kSetEntityVisible, {bot.ped, 1});
  const Vec at = g.Coords(bot.ped), own = g.Coords(g.Call(kPlayerPedId, {}));
  REXLOG_INFO("[online] {} sits down, {:.2f} m from the player", bot.name, Distance(at, own));
}

// Before the script takes the seat away.
void StandUp(const Table& t, const Bot& bot) {
  if (g_table.up || !g_table.seated || !t.g.Exists(bot.ped)) return;
  g_table.up = true;
  t.g.Call(kDetachEntity, {bot.ped, 1, 0});
  t.g.Call(kFreezeEntityPosition, {bot.ped, 1});
}

// The face, over what the arms do.
void Face(const Table& t, const Bot& bot, uint32_t state, uint32_t phase) {
  const char* face = nullptr;
  bool stays = false;
  if (state == kAtTable && phase == kPulling) {
    if (t.Has(kPerson, kFacePulls)) face = "expression_idle_b_face", stays = true;
  } else if (phase == kDecided && (state == kAtTable || state == kAgain)) {
    stays = t.Has(kPerson, kPoseDone);
    face = stays ? "stand_idle_b_face" : t.Flag(1) ? "win_b_ped_b_face" : "win_a_ped_b_face";
  } else if (state == kAtTable && phase == kBefore) {
    face = t.Get(kNextRound) ? "idle_to_nuetral_b_face" : "nuetral_idle_b_face";
  }
  if (!face || g_table.face == face) return;
  g_table.face = face;
  t.g.Call(kTaskPlayAnim, {bot.ped, Text(t.g, kDictionary), Text(t.g, face), F(4.0f), F(-4.0f), kNone, stays ? 33u : 32u, 0, 0, 0, 0});
}

bool Moves(const Table& t, const Bot& bot) { return bot.ped && t.g.Call(kIsTaskMoveNetworkActive, {bot.ped}); }

// The task both have, of which the script moves both from step to step.
void StartMoving(const Table& t, const Bot& bot, uint32_t state, uint32_t now) {
  if (!g_table.seated || state < kGripping || state > kIntro || (g_table.asked_at && now - g_table.asked_at < 500) || Moves(t, bot)) return;
  if (g_table.asked_at) REXLOG_INFO("[online] {} does not move yet, asked again", bot.name);
  g_table.asked_at = now;
  t.g.Call(kTaskMoveNetworkByName, {bot.ped, Text(t.g, "arm_wrestling_sweep_paired_b_rev3"), F(0.0f), 1, Text(t.g, kDictionary), 0});
}

// ---- the round ----------------------------------------------------------------------------------

void ForgetPulls(const Table& t) { t.Slot(kOther, kPulls, 0), t.Slot(kOther, kWriteAt, 0); }

// The host reads the list from where it last stopped up to where it is written, and counts on an
// event to clear what it has read, which nobody here receives. So only the first place is used, and
// the two marks are moved for it.
void WritePull(const Table& t, float pull) {
  const bool read = t.Slot(kOther, kWriteAt) != 1 || t.Get(kReadUpTo) != 0;
  if (!read) pull += t.SlotFloat(kOther, kPulls);
  t.Slot(kOther, kPulls, F(pull)), t.Slot(kOther, kWriteAt, 1), t.Set(kReadUpTo, 0);
}

// The host looks at the pulls every 425 ms, and if the player's stick does not move in that very frame
// all they have pulled since the last time is lost. With keys, or a stick held against its edge, that
// is often. So this is how much of their pulling counts, 0 .. 1.
float Counts() { return g_table.frames > 0 ? g_table.moving / g_table.frames : 1.0f; }

void Watch(const Table& t) {
  Bout& m = g_table;
  m.new_frames += 1.0f, m.new_moving += t.Has(kPerson, kStill) ? 0.0f : 1.0f;
  const uint32_t index = t.Slot(kPerson, kWriteAt);
  if (index < 15 && index != m.index) {
    m.index = index;
    float pull = t.SlotFloat(kPerson, kPulls + (index + 14) % 15);
    if (!(pull > 0)) pull = m.unread;  // the host was faster
    if (pull >= 0 && pull < 1000) {
      // The first pulls of a round say most: three of them can already decide it. Later a harder one
      // is noticed sooner than a weaker one.
      m.seen++;
      m.lately += (pull - m.lately) * std::max(pull > m.lately ? 0.5f : 0.25f, 1.0f / float(m.seen));
      m.best = std::max(m.best * 0.998f, m.lately);
      if (pull > 0 && m.seen > 1) m.frames += m.new_frames, m.moving += m.new_moving;  // the first has a pause before it
      if (m.frames > 600.0f) m.frames *= 0.5f, m.moving *= 0.5f;
    }
    m.new_frames = m.new_moving = 0;
  }
  m.unread = t.GetFloat(kOwnPull);
}

void Pull(const Table& t, const Bot& bot, uint32_t now) {
  Bout& m = g_table;
  if (!m.pulling) {  // "go"
    m.pulling = true;
    ForgetPulls(t);
    m.index = t.Slot(kPerson, kWriteAt), m.unread = 0, m.seen = 0;
    m.new_frames = m.new_moving = 0;
    m.lately = 0.6f * m.best;
    m.form = (0.82f + 0.13f * bot.skill) * Random(0.9f, 1.1f);
    m.pulls_from = now, m.pull_at = now + uint32_t(420 + Random(180));  // not before the player's first one
    m.surge = 1, m.surge_until = now, m.surge_at = now + uint32_t(3000 + Random(4000));
    REXLOG_INFO("[online] arm wrestling: go, form {:.2f}, the player's best {:.1f}", m.form, m.best);
  }
  Watch(t);
  if (int32_t(now - m.pull_at) < 0) return;
  m.pull_at = now + kPullEvery;
  if (int32_t(now - m.surge_until) >= 0) m.surge = 1;
  if (int32_t(now - m.surge_at) >= 0) {
    m.surge = Random(3) ? 1.3f : 0.7f;  // a push, or out of breath
    m.surge_until = now + 1200, m.surge_at = m.surge_until + uint32_t(3000 + Random(4000));
  }
  const float arm = t.Arm();
  float pull = std::max(1.0f + 0.4f * bot.skill, (0.45f * m.best + 0.55f * m.lately) * Counts() * m.form) * m.surge * Random(0.85f, 1.15f);
  // Nobody holds out for ever: after a while whoever is behind gives way.
  const float late = std::clamp(0.015f * (0.001f * float(now - m.pulls_from) - 20.0f), 0.0f, 0.6f);
  pull *= arm > 0 ? 1.0f - late : 1.0f + late;
  WritePull(t, pull);
  if (now - m.told_at > 4000) {
    m.told_at = now;
    REXLOG_INFO("[online] arm wrestling: arm at {:.2f}, player pulls {:.1f} and {:.0f} % of it counts, {} {:.1f}", arm, m.lately, 100 * Counts(), bot.name, pull);
  }
}

// ---- a match that does not stop half way --------------------------------------------------------

// Each step waits for something both people do. If it does not come the round goes on without it.
void KeepGoing(const Table& t, uint32_t now) {
  Bout& m = g_table;
  const uint32_t state = t.Slot(kPerson, kState), phase = t.Get(kPhase);
  if (state != m.state) m.state = state, m.state_at = now;
  if (phase != m.phase) m.phase = phase, m.phase_at = now;
  const uint32_t here = now - m.state_at;
  const auto on = [&](const char* what) { REXLOG_WARN("[online] arm wrestling: no {} after {} ms, goes on without", what, here); };
  if ((state == kGripping && here > 12000) || (state == kWalkingUp && here > 10000) || (state == kIntro && here > 30000)) {
    if (!t.Has(kPerson, kIntroSeen)) on(state == kGripping ? "grip" : state == kWalkingUp ? "walk" : "intro");
    t.Give(kPerson, kIntroSeen);  // the host goes on, and at the table so does the player
    if (state == kWalkingUp) t.Slot(kPerson, kState, kIntro);
  }
  if (state == kAtTable && phase == kBefore && t.Get(kNextRound) && !t.Has(kPerson, kArmUp) && std::min(here, now - m.phase_at) > 8000) {
    on("arms up");
    t.Give(kPerson, kArmUp), t.Set(kInPlace, 1);
  }
  if (state == kAgain && !t.Flag(kAnotherRound) && !t.Has(kPerson, kPoseDone) && here > 8000) {
    on("end of the pose");
    t.Give(kPerson, kPoseDone);
  }
  // The arm is down, and the player's own picture of it is behind.
  const bool down = state == kAtTable && phase == kPulling && t.Flag(kArmDown) && std::fabs(t.Arm()) >= 1.0f;
  if (!down) {
    m.down_at = now;
  } else if (now - m.down_at > 4000 && !t.Has(kPerson, kSeesArmDown)) {
    on("arm down");
    t.Give(kPerson, kSeesArmDown);
  }
}

void FillSlot(const Table& t, const Bot& bot, uint32_t state) {
  // The same step as the player, but never one of leaving: that would end it for them.
  t.Slot(kOther, kState, std::min(state, uint32_t(kAgain)));
  t.Slot(kOther, kPlayer, 1);
  for (uint32_t w = 0; w < 16; w++) t.Slot(kOther, kName + w, w < 8 ? rd(t.g.base, bot.name_at + 4 * w) : 0);
  // Three quarters of what the player has trained: it is worth something.
  const float trained = t.SlotFloat(kPerson, kStrength);
  t.Slot(kOther, kStrength, F(1.0f + 0.75f * (trained > 1.0f && trained < 2.0f ? trained - 1.0f : 0.0f)));
  uint32_t bits = t.Slot(kPerson, kBits) & kTogether;
  if (Moves(t, bot)) bits |= 1u << kTaskRuns;
  if (t.Flag(kArmDown)) bits |= 1u << kSeesArmDown;
  t.Slot(kOther, kBits, bits);
}

void Report(const Table& t, Bot& bot, uint32_t state, uint32_t phase) {
  Bout& m = g_table;
  if (state == m.told_state && phase == m.told_phase) return;
  REXLOG_INFO("[online] arm wrestling: player's state {}, host's {}, phase {}", state, t.Get(kHostState), phase);
  if (phase == kDecided && m.told_phase == kPulling)
    REXLOG_INFO("[online] arm wrestling: {} wins after {:.1f} s, player {} : {} {}", t.Flag(2) ? "the player" : bot.name,
                0.001f * float(m.phase_at - m.pulls_from), t.Get(kWinsPerson), t.Get(kWinsOther), bot.name);
  m.told_state = state, m.told_phase = phase;
}

}  // namespace

void ArmWrestlingTick(const Game& g) {
  if (g_match.bots.empty()) return;
  const Table t{{g}};
  const uint32_t now = g.Call(kGetNetworkTime, {});
  if (g_table.id != g_match.thread_id) g_table = {}, g_table.id = g_match.thread_id, g_table.began_at = now;
  Bot& bot = g_match.bots[0];
  Present(g, 1);
  g.SetGlobal(PlayerInfo(1), 15);  // what they are doing: arm wrestling
  if (!g_table.right) {
    g_table.right = t.Right();
    if (!g_table.right) {
      if (++g_table.looked > 300 && !g_table.warned) {
        g_table.warned = true;
        REXLOG_WARN("[online] arm wrestling: the arrays are not where they should be: {} {} {} {}", t.Get(kSlotsLength), t.Get(kPlacesLength), t.Get(kTimesLength),
                    t.Slot(kOther, kPullsLength));
      }
      return;
    }
  }
  if (t.Slot(kPerson, kState) < kLeaving) Appear(t, bot);
  // The player walks up once the other one's distance to the table is known, and then looks once who
  // sits across: not before there is someone. Without anyone they wrestle with thin air, but go on.
  if (t.Slot(kPerson, kState) <= kApproaching) {
    if (!bot.ped && !g_table.alone && now - g_table.began_at > 25000) {
      g_table.alone = true;
      REXLOG_WARN("[online] {} cannot come to the table", bot.name);
    }
    g.SetGlobal(kDistanceKnown, bot.ped || g_table.alone ? F(5.0f) : 0);
  }
  KeepGoing(t, now);
  const uint32_t state = t.Slot(kPerson, kState), phase = t.Get(kPhase);
  if (state >= kGripping && state < kLeaving && bot.ped) {
    if (t.Get(kAcross) != bot.ped) t.Set(kAcross, bot.ped);
    Sit(t, bot);
    StartMoving(t, bot, state, now);
    Face(t, bot, state, phase);
  }
  FillSlot(t, bot, state);
  if (phase == kPulling && state == kAtTable && t.Flag(kGo)) {
    g_match.started = true;
    Pull(t, bot, now);
  } else {
    g_table.pulling = false;
    if (phase != kPulling) ForgetPulls(t);
  }
  Report(t, bot, state, phase);
  if (state >= kLeaving) {
    if (!g_match.over) REXLOG_INFO("[online] arm wrestling: over, player {} : {} {}", t.Get(kWinsPerson), t.Get(kWinsOther), bot.name);
    g_match.over = true;
    StandUp(t, bot);
  }
  bot.score = int(t.Get(kWinsOther));
}

}  // namespace gtav::online::bots
