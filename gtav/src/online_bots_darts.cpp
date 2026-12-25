// gtav - a computer player at the dart board (am_darts); see online_bots.cpp.
//
// Two people, 301 points, a double or the bull to finish. S1647 is what the host decides, S1726 the
// array of participants. Whoever throws only says where the dart goes: the other side lets it fly,
// sees what it hit and counts it, and the host takes the points off. So all there is to do here is
// to choose a place on the board, miss it a little, and write down one dart at a time.
//
// The script shows copies of both people, never the people themselves: the computer player stands
// unseen beside the board for as long as it takes to copy them.

#include "online_bots_game.h"

namespace gtav::online::bots {

namespace {

enum : uint32_t {
  // What the host decides.
  kHostState = 1647,
  kTurnOf = 1649,        // one word a participant, see Turn
  kPointsLength = 1666,
  kPointsLeft = 1667,    // one word a participant, and so on for these
  kLegs = 1677,
  kSets = 1682,
  kDart = 1688,          // 0 .. 2, of the turn
  kWinner = 1690,
  kCounted = 1704,       // the dart that is in the board is dealt with
  // The participants.
  kSlotsLength = 1726,
  kSlots = 1727,
  kSlotSize = 60,
  // The three darts of the person's own side, and the board.
  kDartsLength = 537,
  kThrowFrom = 128,      // in the board's own frame
  kBoardHeading = 620,
};

// In a participant's slot.
enum Field : uint32_t {
  kState = 0,
  kThrowing = 1,         // 0 aims, 1 flies, 2 has hit, 3 done
  kWatching = 2,         // the same steps for who looks on
  kName = 4,             // 16 words
  kDartAt = 22,
  kDartWay = 25,         // from where it goes to where it comes from
  kDartTarget = 28,
  kDartEnd = 31,
  kDartRotation = 37,
  kDartScore = 40,
  kDartDistance = 42,
  kDartLanded = 43,
  kDartFlying = 44,
  kThrown = 49,
  kDouble = 52,
  kSeen = 53,
  kNextLeg = 55,
  kLeaving = 56,
  kBits = 57,
  kParticipant = 58,
  kSide = 59,
};

enum Turn : uint32_t { kThrows = 0, kWaits = 1, kResult = 2, kLegOver = 3 };
enum State : uint32_t { kLoading = 5, kCopying = 6, kThrowOff = 12, kPlaying = 16, kMatchOver = 18, kNextLegState = 19 };
constexpr uint32_t kPerson = 0, kOther = 1;

// Loaded, seen the intro, the splash and who begins, there, and has seen the dart. Nothing of this
// has to wait for anything. The bits left out mean practice alone, no time left or gone.
constexpr uint32_t kReadyForAll = 1u << 1 | 1u << 8 | 1u << 11 | 1u << 12 | 1u << 15 | 1u << 20 | 1u << 21;

struct Board : View {
  uint32_t Slot(uint32_t who, uint32_t field) const { return Get(kSlots + kSlotSize * who + field); }
  void Slot(uint32_t who, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * who + field, v); }
  void SlotVec(uint32_t who, uint32_t field, const Vec& v) const {
    Slot(who, field, F(v.x)), Slot(who, field + 1, F(v.y)), Slot(who, field + 2, F(v.z));
  }
  bool Right() const { return Get(kSlotsLength) == 4 && Get(kPointsLength) == 4 && Get(kDartsLength) == 3; }
};

struct Play {
  uint32_t match = 0;
  uint32_t began_at = 0, looked = 0;
  bool right = false, warned = false;
  bool thrown = false;
  uint32_t throw_at = 0, thrown_at = 0;
  uint32_t state = kNone, turn = kNone;  // when last looked at
} g_play;

// ---- the board ----------------------------------------------------------------------------------

struct Aim {
  int number;  // 25: the bull
  int times;
};

// The best that a finish from here can begin with.
Aim Choose(int left) {
  if (left == 50) return {25, 2};
  if (left <= 40 && left % 2 == 0) return {left / 2, 2};
  if (left <= 40) {
    for (int leave : {32, 16, 8, 4, 2})
      if (leave < left && left - leave <= 20) return {left - leave, 1};
    return {1, 1};
  }
  if (left <= 60)
    for (int leave : {40, 32, 36, 24, 20})
      if (left - leave >= 1 && left - leave <= 20) return {left - leave, 1};
  if (left <= 110)
    for (int leave : {40, 32, 36, 24, 16, 20, 8, 12, 28, 4, 50}) {
      const int need = left - leave;
      if (need > 0 && need % 3 == 0 && need / 3 <= 20) return {need / 3, 3};
    }
  return {20, 3};
}

// Where that is, in metres from the middle of the board: x to the right, z up. The script measures
// from a point that is a few millimetres off.
Vec PlaceOf(const Aim& aim) {
  static constexpr int kAround[] = {20, 1, 18, 4, 13, 6, 10, 15, 2, 17, 3, 19, 7, 16, 8, 11, 14, 9, 12, 5};
  constexpr float kOffX = 0.0041f, kOffZ = 0.0002f;
  float radius = 0, angle = 0;
  if (aim.number != 25) {
    radius = aim.times == 3 ? 0.1345f : aim.times == 2 ? 0.2196f : 0.175f;
    for (int i = 0; i < 20; i++)
      if (kAround[i] == aim.number) angle = float(i) * 18.0f / 57.29578f;
  }
  return {radius * std::sin(angle) - kOffX, 0, radius * std::cos(angle) - kOffZ};
}

float Gauss() {
  return std::sqrt(-2.0f * std::log(Random(0.0001f, 1.0f))) * std::cos(Random(0.0f, 6.2832f));
}

// Writes down one dart. A careful person at the pad is about a centimetre off; the best computer
// player a little less, and all of them have a bad one now and then.
void Throw(const Board& b, const Bot& bot, uint32_t state) {
  const int left = int(b.Get(kPointsLeft + kOther));
  const Aim aim = state == kThrowOff ? Aim{25, 2} : Choose(std::clamp(left, 2, 501));
  const float lack = 1.0f - std::clamp(bot.skill, 0.0f, 1.0f);
  float spread = 0.0075f + 0.028f * std::pow(lack, 2.2f);
  if (Random(0.0f, 1.0f) < 0.06f + 0.10f * lack) spread *= 3.0f;
  Vec to = PlaceOf(aim);
  to.x = std::clamp(to.x + Gauss() * spread, -0.33f, 0.33f);
  to.z = std::clamp(to.z + Gauss() * spread, -0.29f, 0.29f);
  to.y = -0.213f;

  Vec from{b.GetFloat(kThrowFrom), b.GetFloat(kThrowFrom + 1), b.GetFloat(kThrowFrom + 2)};
  if (!(from.y < -1.0f && from.y > -5.0f)) from = {-0.0035f, -2.3055f, 0.099f};
  const float side = (to.x - from.x) / (to.y - from.y);
  Vec end = to;  // of its feathers
  end.x -= 0.08f * side;
  const Vec back = from - end;
  b.SlotVec(kOther, kDartAt, from);
  b.SlotVec(kOther, kDartWay, back * (1.0f / Distance(back, {})));
  b.SlotVec(kOther, kDartTarget, to);
  b.SlotVec(kOther, kDartEnd, end);
  b.SlotVec(kOther, kDartRotation, {90.0f, Random(0.0f, 90.0f), b.GetFloat(kBoardHeading) - std::atan(side) * 57.29578f});
  b.Slot(kOther, kDartLanded, 0), b.Slot(kOther, kDartFlying, 1);
  // Thrown, and already done with it: who looks on asks for no more than that.
  b.Slot(kOther, kThrown, 1), b.Slot(kOther, kThrowing, 3), b.Slot(kOther, kWatching, 0);
  REXLOG_INFO("[online] {} throws dart {} at {} x{} with {} left, {:.3f} {:.3f}", bot.name, b.Get(kDart) + 1, aim.number, aim.times, left, to.x, to.z);
}

// ---- who is there -------------------------------------------------------------------------------

// Unseen and out of the way: only there to be copied.
void Appear(const Board& b, Bot& bot, uint32_t now) {
  const Game& g = b.g;
  if (g.Exists(bot.ped)) return;
  bot.ped = 0;
  if (b.Slot(kPerson, kState) > kCopying) return;  // copied by now
  if (ModelsReady(g) && g_match.frame >= g_match.entity_wait) {
    g_match.entity_wait = g_match.frame + 3;
    constexpr Vec kBeside{1991.16f, 3045.98f, 46.2151f};
    bot.ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(kBeside.x), F(kBeside.y), F(kBeside.z), F(57.78f), 0, 0});
    if (bot.ped) {
      DressUp(g, bot);
      g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
      g.Call(kSetEntityInvincible, {bot.ped, 1});
      g.Call(kSetEntityCollision, {bot.ped, 0, 0});
      g.Call(kFreezeEntityPosition, {bot.ped, 1});
      g.Call(kSetEntityVisible, {bot.ped, 0});
      REXLOG_INFO("[online] {} is at the dart board, skill {:.2f}", bot.name, bot.skill);
      return;
    }
  }
  // Without anyone to copy the script would wait for ever: rather the player twice.
  if (now - g_play.began_at < 25000) return;
  bot.ped = g.Call(kPlayerPedId, {});
  REXLOG_WARN("[online] {} cannot come to the dart board, looks like the player", bot.name);
}

// Everything in the slot but the darts.
void FillSlot(const Board& b, const Bot& bot, uint32_t state) {
  b.Slot(kOther, kState, state <= kNextLegState ? state : uint32_t(kNextLegState));
  for (uint32_t w = 0; w < 16; w++) b.Slot(kOther, kName + w, w < 8 ? rd(b.g.base, bot.name_at + 4 * w) : 0);
  b.Slot(kOther, kParticipant, kOther), b.Slot(kOther, kSide, 0);
  b.Slot(kOther, kDouble, 0);  // the script knows a double by itself; this would only spoil a bust
  b.Slot(kOther, kSeen, 1), b.Slot(kOther, kNextLeg, 1), b.Slot(kOther, kLeaving, 0);
  b.Slot(kOther, kBits, kReadyForAll);
}

void TakeTurn(const Board& b, const Bot& bot, uint32_t state, uint32_t now) {
  const uint32_t turn = b.Get(kTurnOf + kOther);
  const bool up = turn == kThrows && (state == kThrowOff || state == kPlaying);
  if (up && g_play.thrown) {
    // On its way. If nobody has taken it up after a while, once more.
    if (b.Slot(kPerson, kWatching) != 0 || b.Get(kCounted)) g_play.thrown_at = now;
    if (now - g_play.thrown_at < 6000) return;
    REXLOG_WARN("[online] {}'s dart was not seen, throws again", bot.name);
  }
  g_play.thrown = false;
  b.Slot(kOther, kThrown, 0), b.Slot(kOther, kThrowing, 0);
  b.Slot(kOther, kWatching, turn == kWaits ? 3 : 0);  // has seen whatever the player throws
  const bool ready = up && !b.Get(kCounted) && !b.Slot(kPerson, kThrowing) && !b.Slot(kPerson, kWatching);
  if (!ready) {
    g_play.throw_at = 0;
  } else if (!g_play.throw_at) {
    g_play.throw_at = now + uint32_t(1600 + Random(1900));
  } else if (int32_t(now - g_play.throw_at) >= 0) {
    Throw(b, bot, state);
    g_play.thrown = true, g_play.thrown_at = now, g_play.throw_at = 0;
  }
}

void Report(const Board& b, Bot& bot, uint32_t state) {
  const uint32_t turn = b.Get(kTurnOf + kOther);
  const int own = int(b.Get(kPointsLeft)), theirs = int(b.Get(kPointsLeft + kOther));
  if (turn != g_play.turn && (state == kThrowOff || state == kPlaying)) {
    if (turn == kResult && g_play.turn == kThrows && state == kPlaying)
      REXLOG_INFO("[online] {} scores {}, {} left", bot.name, int(b.Slot(kPerson, kDartScore)), theirs);
    else if (turn == kResult && g_play.turn == kThrows)
      REXLOG_INFO("[online] {} is {:.3f} m from the bull", bot.name, AsFloat(b.Slot(kPerson, kDartDistance)));
    else if (turn <= kWaits)
      REXLOG_INFO("[online] darts: {} to throw, player {} left, {} {} left", turn == kThrows ? bot.name : "player", own, bot.name, theirs);
    else if (turn == kLegOver && state == kThrowOff)  // here the winner is a side, and the player's is 1
      REXLOG_INFO("[online] darts: {} begins", b.Get(kWinner) == 1 ? "the player" : bot.name);
    else if (turn == kLegOver)
      REXLOG_INFO("[online] darts: decided, winner {}, legs {}:{}, sets {}:{}", b.Get(kWinner), b.Get(kLegs), b.Get(kLegs + 1), b.Get(kSets), b.Get(kSets + 1));
  }
  g_play.turn = turn;
  if (state != g_play.state) {
    REXLOG_INFO("[online] darts: player's state {}, host's {}", state, b.Get(kHostState));
    if (state == kMatchOver) REXLOG_INFO("[online] darts: the match is over, {} has won", b.Get(kWinner) == kOther ? bot.name : "the player");
  }
  g_play.state = state;
}

}  // namespace

void DartsTick(const Game& g) {
  if (g_match.bots.empty()) return;
  const Board b{{g}};
  const uint32_t now = g.Call(kGetNetworkTime, {});
  if (g_play.match != g_match.thread_id) g_play = {}, g_play.match = g_match.thread_id, g_play.began_at = now;
  Bot& bot = g_match.bots[0];
  Present(g, 1);
  g.SetGlobal(PlayerInfo(1), 14);  // what they are doing: darts
  // The script sets the lengths of its arrays up after its first commands.
  if (!g_play.right) {
    g_play.right = b.Right();
    if (!g_play.right) {
      if (++g_play.looked > 300 && !g_play.warned) {
        g_play.warned = true;
        REXLOG_WARN("[online] darts: the arrays are not where they should be: {} {} {}", b.Get(kSlotsLength), b.Get(kPointsLength), b.Get(kDartsLength));
      }
      return;
    }
  }
  Appear(b, bot, now);
  // The script copies the two people once, right after loading, and later waits for the copies: not
  // before there is someone to copy. Loading looks again at what is there and does nothing else.
  if (b.Slot(kPerson, kState) == kCopying && !bot.ped) b.Slot(kPerson, kState, kLoading);
  const uint32_t state = b.Slot(kPerson, kState);
  FillSlot(b, bot, state);
  TakeTurn(b, bot, state, now);
  Report(b, bot, state);
  if (!g_match.started && state == kThrowOff) g_match.started = true;
  if (!g_match.over && state >= kMatchOver && state != kNextLegState) g_match.over = true;
  bot.score = int(b.Get(kLegs + kOther));
}

}  // namespace gtav::online::bots
