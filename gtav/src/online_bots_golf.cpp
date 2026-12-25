// gtav - computer players on the golf course (golf_mp); see online_bots.cpp.
//
// Everyone plays in turn, whoever is farthest from the pin first. The script shows the others from
// what their consoles report, and it has a computer golfer of its own for the game without a
// session: that one chooses club, aim and power, swings, and the ball flies and rolls as the
// player's does. Here a computer player is one of those from the start of a shot until the ball
// lies still, and someone at another console the rest of the time, whose reports are written here.
// The change of turns, the cards and the results then go the same way as among people.
//
// A shot that takes too long is worked out instead, so that a round always goes on.
//
// The computer golfer's state would be overwritten from the report in the same frame, so the report
// follows it at every command the script gives (GolfBetween), not only once a frame.

#include "online_bots_game.h"

namespace gtav::online::bots {

namespace {

enum : uint32_t {
  kSetEntityVelocity = 0x82C9C2A0,
};

// The script's statics. What is an array has its length in the word before.
enum : uint32_t {
  // What the host decides.
  kRoundState = 704,
  kHostFlags = 705,
  kHostNotes = 706,
  kHoleScores = 709,  // 74 words a participant, 4 a hole
  kTotals = 781,      // the same
  kBallIds = 1153,
  kTurn = 1159,       // whose, as a participant
  kHole = 1160,
  // What everyone reports, 17 words a participant.
  kReports = 1189,
  kCardOwners = 1343,  // 40 words a golfer
  // The game on this console.
  kPlayState = 1544,
  kSwing = 1545,
  kPowerNow = 1548,
  kGolfers = 1560,  // 63 words each
  kGolferCount = 1942,
  kCurrent = 1943,  // whose turn, as a golfer
  kOwnGolfer = 1951,
  kHoles = 1979,    // length, par, flag
  kBag = 2036,      // which club is in each place
  kListMade = 2951,
};
constexpr uint32_t kPlaces = 6, kLastHole = 8;

namespace report {
enum : uint32_t {
  kMatch = 0, kRound = 1, kState = 2, kFlags = 3, kReady = 4, kBallId = 5, kBall = 6, kAim = 9,
  kAway = 10, kStrokes = 11, kLie = 12, kClub = 13, kShot = 14, kPower = 15,
};
}
namespace golfer {
enum : uint32_t {
  kState = 0, kControl = 1, kPed = 2, kObject = 3, kBall = 7, kTarget = 10, kAway = 13, kAim = 14, kClub = 17,
  kStrokes = 18, kShot = 19, kSwingStage = 20, kFlags = 22, kLie = 23, kSkill = 33, kStand = 60,
};
}

enum RoundState : uint32_t { kPlaying = 6, kRoundOver = 11 };
enum State : uint32_t { kOnTee = 0, kSetUp = 1, kApproach = 2, kAddress = 3, kSwinging = 4, kInFlight = 5, kLanded = 6, kShotOver = 7, kInHole = 8, kTurnOver = 9, kHoleDone = 10 };
enum Control : uint32_t { kThisConsole = 2, kOtherConsole = 3, kComputer = 4 };
enum Lie : uint32_t { kRough = 0, kFairway = 2, kGreen = 3, kTeeBox = 5, kCup = 8 };

constexpr uint32_t kTurnChanges = 8192, kHoleOver = 16384;  // the host's flags
constexpr uint32_t kNextIsChosen = 2;                       // the host's notes
// In a report.
constexpr uint32_t kHoled = 2, kShotDone = 4, kSwingEvents = 32 | 64 | 0x2000000, kTurnSeen = 8192, kHoleSeen = 32768, kResultSeen = 131072, kCardRead = 4194304;
constexpr uint32_t kStandsAtBall = 128, kMayBePlaced = 1048576;
constexpr uint32_t kOverLimit = 16384;  // of a golfer: too many strokes, the hole is over for them

constexpr Vec kTees[] = {{-1370.93f, 173.98f, 57.01f}, {-1107.26f, 157.15f, 62.04f}, {-1312.97f, 125.64f, 56.39f},
                         {-1218.56f, 107.48f, 57.04f}, {-1098.15f, 69.50f, 53.09f},  {-987.70f, -105.42f, 39.59f},
                         {-1117.79f, -104.07f, 40.84f}, {-1272.63f, 38.40f, 48.75f}, {-1138.38f, 0.60f, 47.98f}};
constexpr Vec kPins[] = {{-1114.12f, 220.79f, 63.78f}, {-1322.07f, 158.77f, 56.69f}, {-1237.42f, 112.99f, 56.09f},
                         {-1096.54f, 7.85f, 49.63f},   {-957.39f, -90.41f, 39.16f},  {-1103.52f, -115.16f, 40.44f},
                         {-1290.63f, 2.75f, 49.22f},   {-1034.94f, -83.14f, 42.92f}, {-1294.78f, 83.51f, 53.80f}};

struct Round : View {
  uint32_t Report(uint32_t player, uint32_t field) const { return Get(kReports + 17 * player + field); }
  void Report(uint32_t player, uint32_t field, uint32_t v) const { Set(kReports + 17 * player + field, v); }
  void Raise(uint32_t player, uint32_t bits) const { Report(player, report::kFlags, Report(player, report::kFlags) | bits); }
  void Lower(uint32_t player, uint32_t bits) const { Report(player, report::kFlags, Report(player, report::kFlags) & ~bits); }
  Vec ReportedBall(uint32_t player) const { return VecAt(kReports + 17 * player + report::kBall); }
  void ReportedBall(uint32_t player, const Vec& v) const { VecAt(kReports + 17 * player + report::kBall, v); }

  uint32_t Golfer(uint32_t i, uint32_t field) const { return Get(kGolfers + 63 * i + field); }
  void Golfer(uint32_t i, uint32_t field, uint32_t v) const { Set(kGolfers + 63 * i + field, v); }
  Vec GolferVec(uint32_t i, uint32_t field) const { return VecAt(kGolfers + 63 * i + field); }
  void GolferVec(uint32_t i, uint32_t field, const Vec& v) const { VecAt(kGolfers + 63 * i + field, v); }
  uint32_t GolferCount() const { return std::min(Get(kGolferCount), kPlaces); }
  int GolferOf(uint32_t player) const {
    for (uint32_t i = 0; i < GolferCount(); i++)
      if (Get(kCardOwners + 40 * i) == player) return int(i);
    return -1;
  }

  uint32_t Hole() const { return std::min(Get(kHole), kLastHole); }
  uint32_t Par() const {
    const uint32_t par = Get(kHoles + 3 * Hole() + 1);
    return par >= 2 && par <= 6 ? par : 4;
  }
  Vec Pin() const { return kPins[Hole()]; }
  bool LooksRight() const { return Get(707) == kPlaces && Get(1188) == kPlaces && Get(1303) == kPlaces && Get(1559) == kPlaces && Get(1978) == kLastHole + 1; }

 private:
  Vec VecAt(uint32_t s) const { return {GetFloat(s), GetFloat(s + 1), GetFloat(s + 2)}; }
  void VecAt(uint32_t s, const Vec& v) const { Set(s, F(v.x)), Set(s + 1, F(v.y)), Set(s + 2, F(v.z)); }
};

struct Player {
  enum Step { kWaiting, kShooting, kGiven, kResting } step = kWaiting;
  uint32_t step_at = 0;
  uint32_t state = 0, state_at = 0;  // of the computer golfer
  uint32_t idle_since = 0;           // it is their turn and nothing happens
  uint32_t strokes = 0;              // before this shot
  Vec from;
  bool at_ball = false, good = false, holed = false;
  int putts = 0, misses = 0;         // a miss: the swing ended and no ball flew
  // Where they look on from.
  int watches = -1;
  Vec watched_ball;
  uint32_t look_again = 0;
  int tries = 0;

  void To(Step to, uint32_t now) { step = to, step_at = now; }
};

std::array<Player, kPlaces> g_players;  // by participant; the first is not used
uint32_t g_id = 0;                      // the script these are about
uint32_t g_began = 0, g_unknown = 0, g_list_tries = 0;
uint32_t g_shooter = 0;                 // who is a computer golfer now
uint32_t g_hole = 0;                    // the last one that was played
bool g_known = false, g_everyone = false, g_hole_told = false, g_end_told = false;
bool g_for_person = false;              // see PlayForPerson
uint32_t g_person_since = 0;

void Forget() {
  g_players = {};
  g_began = g_unknown = g_list_tries = g_shooter = g_hole = g_person_since = 0;
  g_known = g_everyone = g_hole_told = g_end_told = g_for_person = false;
}

bool Ground(const Game& g, Vec& at, float reach) {
  if (!g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + reach), g.Scratch()})) return false;
  const float z = AsFloat(rd(g.base, g.Scratch()));
  if (!(std::fabs(z - at.z) <= reach)) return false;
  at.z = z;
  return true;
}

void Stand(const Game& g, const Bot& bot, const Vec& at, float heading) {
  g.Call(kSetEntityCoords, {bot.ped, F(at.x), F(at.y), F(at.z), 1, 0, 0, 1});
  g.Call(kSetEntityHeading, {bot.ped, F(heading)});
  g.Call(kTaskStandStill, {bot.ped, kNone});
}

// ---- who takes part -----------------------------------------------------------------------------

bool Create(const Round& r, uint32_t player) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = kTees[0] + Vec{1.5f * float(player) - 3.0f, -3.5f, -0.1f};  // beside the player
  bot.ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(at.x), F(at.y), F(at.z), F(0.0f), 0, 0});
  if (!bot.ped) return false;
  DressUp(g, bot);
  g.Call(kSetEntityInvincible, {bot.ped, 1});
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  g.Call(kFreezeEntityPosition, {bot.ped, 1});  // only ever moved from here
  Stand(g, bot, at, 0);
  AddBlip(g, bot, bot.ped, 0, 0.6f);
  g_players[player].watches = -1;
  if (const int i = r.GolferOf(player); i >= 0 && r.Get(kListMade)) r.Golfer(uint32_t(i), golfer::kPed, bot.ped);
  return true;
}

void Remove(const Game& g, Bot& bot) {
  ShowTag(g, bot, false);
  RemoveBlip(g, bot);
  g.Delete(bot.ped);
}

void LeaveOut(const Game& g, uint32_t first) {
  for (uint32_t p = first; p <= g_match.bots.size(); p++) {
    REXLOG_WARN("[online] {} cannot take part", g_match.bots[p - 1].name);
    Remove(g, g_match.bots[p - 1]);
  }
  g_match.bots.resize(first - 1);
}

// The script makes its list of golfers once, from whoever has a body then, waits for ever for one
// who is dead and cannot play for one who is gone. True once everybody is there; the round is held
// back until then.
bool Gather(const Round& r, uint32_t now) {
  const Game& g = r.g;
  uint32_t missing = 0;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    Bot& bot = g_match.bots[p - 1];
    if (bot.ped && (!g.Exists(bot.ped) || g.Dead(bot.ped))) {
      REXLOG_WARN("[online] {} is gone and comes back", bot.name);
      Remove(g, bot);
    }
    if (bot.ped) continue;
    if (!missing) missing = p;
    if (missing != p || !ModelsReady(g) || g_match.frame < g_match.entity_wait) continue;
    g_match.entity_wait = g_match.frame + 5;
    if (Create(r, p)) missing = p < g_match.bots.size() ? p + 1 : 0;
  }
  if (g_everyone) return true;
  if (missing && now - g_began < 45000) return false;
  if (missing) LeaveOut(g, missing);
  g_everyone = true;
  REXLOG_INFO("[online] golf with {} computer players, holes {} to {}", g_match.bots.size(), r.Get(2665) + 1, r.Get(2666) + 1);
  return true;
}

// Somebody who has no card would never get a turn, but would be waited for.
void CheckList(const Round& r, uint32_t state) {
  if (!r.Get(kListMade) || state < 2 || state >= kPlaying || g_match.frame % 60) return;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    if (r.GolferOf(p) >= 0) continue;
    REXLOG_WARN("[online] {} has no card, golfers {}", g_match.bots[p - 1].name, r.Get(kGolferCount));
    if (++g_list_tries > 5) LeaveOut(r.g, p);
    r.Set(kListMade, 0);  // makes it again
    return;
  }
}

// ---- a shot -------------------------------------------------------------------------------------

float PuttChance(const Bot& bot, float away) {
  return std::clamp(1.05f - away * (0.11f - 0.06f * bot.skill), 0.10f + 0.15f * bot.skill, 0.97f);
}

// The report of someone whose shot the script plays here.
void Mirror(const Round& r, uint32_t player, uint32_t i) {
  static constexpr std::pair<uint32_t, uint32_t> kSame[] = {
      {report::kState, golfer::kState},   {report::kAim, golfer::kAim},         {report::kAway, golfer::kAway},
      {report::kStrokes, golfer::kStrokes}, {report::kLie, golfer::kLie},       {report::kClub, golfer::kClub},
      {report::kShot, golfer::kShot},     {report::kBall, golfer::kBall},       {report::kBall + 1, golfer::kBall + 1},
      {report::kBall + 2, golfer::kBall + 2}};
  for (const auto& [to, from] : kSame) r.Report(player, to, r.Golfer(i, from));
  r.Report(player, report::kPower, r.Get(kPowerNow));
}

void OnTheTee(const Round& r, uint32_t player) {
  const uint32_t hole = r.Hole();
  r.Report(player, report::kState, kOnTee);
  r.Report(player, report::kStrokes, 0);
  r.Report(player, report::kLie, kTeeBox);
  r.Report(player, report::kAway, r.Get(kHoles + 3 * hole));
  r.ReportedBall(player, kTees[hole]);
}

// Hands the golfer back to "another console".
void HandBack(const Round& r, uint32_t i) {
  r.Golfer(i, golfer::kFlags, r.Golfer(i, golfer::kFlags) & ~kOverLimit);
  r.Golfer(i, golfer::kControl, kOtherConsole);
  r.Golfer(i, golfer::kState, kShotOver);
  g_shooter = 0;
}

void AfterShot(const Round& r, uint32_t player, bool holed, uint32_t now, const char* how) {
  Player& me = g_players[player];
  me.holed = holed;
  me.To(Player::kResting, now);
  REXLOG_INFO("[online] {} hole {} stroke {}: {:.0f} m to {:.1f} m, lie {}{}{}", g_match.bots[player - 1].name, r.Hole() + 1, r.Report(player, report::kStrokes),
              Distance2D(me.from, r.Pin()), Distance2D(r.ReportedBall(player), r.Pin()), int(r.Report(player, report::kLie)), holed ? ", in" : "", how);
}

// The same by arithmetic, for a tap-in and for when the script does not get on with it.
void WorkOut(const Round& r, uint32_t player, uint32_t i, uint32_t now) {
  const Game& g = r.g;
  const Bot& bot = g_match.bots[player - 1];
  Player& me = g_players[player];
  const bool given = me.step == Player::kGiven;
  const Vec pin = r.Pin();
  const float away = Distance2D(me.from, pin);
  const uint32_t strokes = me.strokes + 1;
  const bool in = given || strokes >= r.Par() + 3 || (away < 12.0f && Random(0.0f, 1.0f) < PuttChance(bot, away));
  Vec to = pin;
  uint32_t lie = kCup;
  if (!in) {
    const float go = std::min(away, 160.0f + 50.0f * bot.skill), miss = std::max(0.5f, go * (0.08f - 0.04f * bot.skill)), angle = Random(0.0f, 6.2832f);
    const Vec side{std::cos(angle), std::sin(angle), 0};
    to = me.from + (pin - me.from) * (go / std::max(away, 0.1f)) + side * miss;
    if (!Ground(g, to, 25.0f)) to = pin + side * 6.0f;  // no world there; around the pin it is level
    lie = Distance2D(to, pin) < 10.0f ? kGreen : kFairway;
  }
  if (g_shooter == player) {  // whatever it was in the middle of
    r.Set(kSwing, 0);
    r.Golfer(i, golfer::kSwingStage, 0);
  }
  HandBack(r, i);
  r.Report(player, report::kState, kShotOver);
  r.Report(player, report::kStrokes, strokes);
  r.Report(player, report::kLie, lie);
  r.Report(player, report::kAway, F(Distance2D(to, pin)));
  r.ReportedBall(player, to);
  if (const uint32_t ball = r.Golfer(i, golfer::kObject); g.Exists(ball)) {
    g.Call(kSetEntityCoords, {ball, F(to.x), F(to.y), F(to.z + 0.03f), 1, 0, 0, 1});
    g.Call(kSetEntityVelocity, {ball, 0, 0, 0});
  }
  AfterShot(r, player, in, now, given ? ", given" : ", worked out");
}

void BeginShot(const Round& r, uint32_t player, uint32_t i, uint32_t now) {
  const Bot& bot = g_match.bots[player - 1];
  Player& me = g_players[player];
  // After a hole the host has already chosen who is first and notes it. It only forgets the note
  // when it sees someone address the ball, and would let the same one play again after a tap-in.
  r.Set(kHostNotes, r.Get(kHostNotes) & ~kNextIsChosen);
  me.from = r.ReportedBall(player);
  me.strokes = r.Report(player, report::kStrokes);
  me.at_ball = false, me.misses = 0;
  if (!me.strokes) me.putts = 0;
  const uint32_t lie = r.Report(player, report::kLie);
  const float away = Distance2D(me.from, r.Pin());
  if (lie == kGreen && away < 1.2f) return me.To(Player::kGiven, now);

  // The computer golfer knows three grades. Off the green 1 is up to 8 degrees and a fifth of the
  // power wrong and 2 half of that aside; on it 0 misjudges the slope and 1 hardly ever misses.
  const bool putt = lie == kGreen, late = me.strokes >= r.Par() + 2;
  me.good = late || (putt ? me.putts >= 2 || Random(0.0f, 1.0f) < PuttChance(bot, away) : Random(0.0f, 1.0f) < 0.5f + 0.45f * bot.skill);
  me.putts += putt;
  r.Golfer(i, golfer::kSkill, putt ? (me.good ? 1 : 0) : me.good ? 2 : 1);

  constexpr uint32_t kFlightEnded = 4, kClockRanOut = 131072;
  r.Golfer(i, golfer::kFlags, r.Golfer(i, golfer::kFlags) & ~(kFlightEnded | kClockRanOut | kOverLimit));
  r.GolferVec(i, golfer::kBall, me.from);
  r.Golfer(i, golfer::kStrokes, me.strokes);
  r.Golfer(i, golfer::kLie, lie);
  r.Golfer(i, golfer::kAway, r.Report(player, report::kAway));
  r.Golfer(i, golfer::kState, me.strokes ? kSetUp : kOnTee);
  r.Golfer(i, golfer::kControl, kComputer);
  g_shooter = player;
  me.state = r.Golfer(i, golfer::kState), me.state_at = now;
  me.To(Player::kShooting, now);
  Mirror(r, player, i);
}

// The script does not move its computer golfer to the ball when there are others.
void StepUp(const Round& r, uint32_t player, uint32_t i) {
  const Vec ball = r.GolferVec(i, golfer::kBall);
  const float aim = AsFloat(r.Golfer(i, golfer::kAim)), a = aim * 0.01745329f;
  const uint32_t club = r.Get(kBag + std::min(r.Golfer(i, golfer::kClub), 13u));
  constexpr uint32_t kPutter = 19;
  const Vec off = club == kPutter ? Vec{0.10f, -0.55f, 0} : club <= 5 ? Vec{0.15f, -1.08f, 0} : club <= 13 ? Vec{0.16f, -0.81f, 0} : Vec{0.03f, -0.75f, 0};
  Vec at = ball + Vec{off.x * std::cos(a) - off.y * std::sin(a), off.x * std::sin(a) + off.y * std::cos(a), 0};
  Ground(r.g, at, 3.0f);
  Stand(r.g, g_match.bots[player - 1], at, aim);
  r.GolferVec(i, golfer::kStand, at);
  g_players[player].watches = -1;
  // Off the green the ball starts towards the target, and who holds a button to skip the shot has
  // it put down right there. Both should miss a little.
  if (r.Golfer(i, golfer::kLie) != kGreen) {
    const float miss = Distance2D(ball, r.GolferVec(i, golfer::kTarget)) * (g_players[player].good ? 0.02f : 0.06f), angle = Random(0.0f, 6.2832f);
    if (miss < 25.0f) r.GolferVec(i, golfer::kTarget, r.GolferVec(i, golfer::kTarget) + Vec{miss * std::cos(angle), miss * std::sin(angle), 0});
  }
}

void Shoot(const Round& r, uint32_t player, uint32_t i, uint32_t now) {
  Player& me = g_players[player];
  const uint32_t state = r.Golfer(i, golfer::kState);
  if (state != me.state) {
    me.misses += me.state == kSwinging && state == kAddress;
    me.state = state, me.state_at = now;
  }
  const bool ours = r.Golfer(i, golfer::kControl) == kComputer && state <= kHoleDone;
  if (ours) Mirror(r, player, i);
  // Not already when it is in the hole: that stroke is counted on the way to the next state.
  if (ours && (state == kShotOver || state >= kTurnOver)) {
    const bool holed = state == kHoleDone || r.Golfer(i, golfer::kLie) == kCup || (r.Golfer(i, golfer::kFlags) & kOverLimit);
    HandBack(r, i);
    r.Report(player, report::kState, kShotOver);
    return AfterShot(r, player, holed, now, "");
  }
  if (ours && state == kAddress && !me.at_ball) me.at_ball = true, StepUp(r, player, i);
  static constexpr uint32_t kLongest[] = {10000, 10000, 10000, 20000, 15000, 40000, 10000, 10000, 10000};
  if (ours && me.misses < 2 && now - me.state_at < kLongest[state] && now - me.step_at < 90000) return;
  REXLOG_WARN("[online] {} is stuck in state {}, control {}, for {} ms, after {} misses", g_match.bots[player - 1].name, state, r.Golfer(i, golfer::kControl), now - me.state_at, me.misses);
  WorkOut(r, player, i, now);
}

// While someone else plays: a few steps to the side of the ball and behind it, out of the picture
// of whoever plays.
void LookOn(const Round& r, uint32_t player) {
  Player& me = g_players[player];
  constexpr uint32_t kLastCard = 4;
  const uint32_t current = r.Get(kCurrent);
  if (r.Get(kPlayState) == kLastCard) return;  // the hole is the first again, and nobody goes there
  if (g_match.frame < me.look_again || current >= r.GolferCount() || r.Golfer(current, golfer::kState) > kAddress) return;
  me.look_again = g_match.frame + 10;
  const Vec ball = r.GolferVec(current, golfer::kBall), pin = r.Pin();
  if ((ball.x == 0 && ball.y == 0) || (me.watches == int(current) && Distance2D(ball, me.watched_ball) < 1.0f)) return;
  static constexpr float kSides[] = {1.9f, -2.1f, 2.6f, -1.6f, 2.2f};
  const float angle = std::atan2(pin.y - ball.y, pin.x - ball.x) + kSides[(player - 1) % std::size(kSides)], far = 5.5f + 0.7f * float(player);
  Vec at = ball + Vec{far * std::cos(angle), far * std::sin(angle), 0};
  if (!Ground(r.g, at, 5.0f) && ++me.tries < 30) return;  // not loaded yet
  me.tries = 0, me.watches = int(current), me.watched_ball = ball;
  Stand(r.g, g_match.bots[player - 1], at, HeadingOf(ball - at));
}

void Play(const Round& r, uint32_t player, uint32_t i, uint32_t host, uint32_t now) {
  Player& me = g_players[player];
  switch (me.step) {
    case Player::kShooting: return Shoot(r, player, i, now);
    case Player::kGiven:
      if (now - me.step_at > 1200) WorkOut(r, player, i, now);
      return;
    case Player::kResting:
      if (now - me.step_at < 1500 || (host & kTurnChanges)) return;
      r.Report(player, report::kState, me.holed ? kHoleDone : kTurnOver);
      r.Lower(player, kSwingEvents), r.Raise(player, me.holed ? kHoled | kShotDone : kShotDone);
      me.idle_since = now;
      return me.To(Player::kWaiting, now);
    case Player::kWaiting: break;
  }
  if (r.Get(kTurn) != player || r.Get(kPlayState) != 2 || (host & (kTurnChanges | kHoleOver))) {
    me.idle_since = now;
    return LookOn(r, player);
  }
  if (r.Get(kCurrent) == i && !(r.Report(player, report::kFlags) & (kHoled | kShotDone | kTurnSeen))) return BeginShot(r, player, i, now);
  if (now - me.idle_since < 10000) return;
  REXLOG_WARN("[online] {} has the turn but not the ball: golfer {} of {}, flags {:X}", g_match.bots[player - 1].name, r.Get(kCurrent), i, r.Report(player, report::kFlags));
  me.idle_since = now;
  r.Raise(player, kShotDone);  // lets the host choose again
}

// For tests: one that writes control 4 into the player's own golfer has all of the player's
// shots played by the script too, each from the moment the player could swing.
void PlayForPerson(const Round& r, uint32_t host, uint32_t now) {
  const uint32_t own = r.Get(kOwnGolfer);
  if (own >= r.GolferCount()) return;
  const uint32_t control = r.Golfer(own, golfer::kControl), state = r.Golfer(own, golfer::kState);
  if (control == kComputer && !g_for_person) {
    g_for_person = true;
    REXLOG_INFO("[online] the player's shots are played for them");
    r.Golfer(own, golfer::kControl, kThisConsole);
    return;
  }
  if (!g_for_person) return;
  if (control == kThisConsole) {
    const bool may = state == kAddress && r.Get(kTurn) == 0 && r.Get(kCurrent) == own && r.Get(kPlayState) == 2 && !(host & (kTurnChanges | kHoleOver)) &&
                     (r.Report(0, report::kReady) & kStandsAtBall);
    if (!may || now - g_person_since < 1000) return;
    g_person_since = now;
    r.Golfer(own, golfer::kSkill, r.Golfer(own, golfer::kLie) == kGreen ? 1 : 2);
    r.Golfer(own, golfer::kControl, kComputer);
  } else if (control == kComputer) {
    const bool shooting = state >= kAddress && state <= kInHole && state != kShotOver;
    if (shooting && now - g_person_since < 70000) return;
    g_person_since = now;
    r.Golfer(own, golfer::kControl, kThisConsole);
    REXLOG_INFO("[online] the player hole {} stroke {}: {:.1f} m left, lie {}", r.Hole() + 1, r.Golfer(own, golfer::kStrokes),
                Distance2D(r.GolferVec(own, golfer::kBall), r.Pin()), int(r.Golfer(own, golfer::kLie)));
  }
}

void TellScores(const Round& r, uint32_t state, uint32_t host) {
  const uint32_t count = uint32_t(g_match.bots.size());
  if (!(host & kHoleOver)) {
    g_hole_told = false;
    if (state == kPlaying) g_hole = r.Hole();
  } else if (!g_hole_told) {
    g_hole_told = true;
    std::string text;
    for (uint32_t p = 0; p <= count; p++) text += fmt::format(" {} ({})", r.Get(kHoleScores + 74 * p + 4 * g_hole), r.Get(kTotals + 74 * p));
    REXLOG_INFO("[online] hole {} over, strokes and totals:{}", g_hole + 1, text);
  }
  if (state < kRoundOver || g_end_told) return;
  g_end_told = true;
  uint32_t best = 0, ties = 0;
  for (uint32_t p = 1; p <= count; p++) {
    const int mine = int(r.Get(kTotals + 74 * p)), least = int(r.Get(kTotals + 74 * best));
    g_match.bots[p - 1].score = mine;
    if (mine < least) best = p, ties = 0;
    else ties += mine == least;
  }
  REXLOG_INFO("[online] golf over: {} wins with {}{}, the player has {}", best ? g_match.bots[best - 1].name : "the player", r.Get(kTotals + 74 * best),
              ties ? " (a tie)" : "", r.Get(kTotals));
}

}  // namespace

void GolfTick(const Game& g) {
  if (g_id != g_match.thread_id) g_id = g_match.thread_id, Forget();
  if (g_match.bots.empty()) return;
  const Round r{{g}};
  if (!g_known) {
    // The lengths of the arrays are the first thing the script writes.
    if (!r.LooksRight()) {
      if (++g_unknown < 300) return;
      REXLOG_WARN("[online] golf: lengths {} {} {} {} {}, nobody takes part", r.Get(707), r.Get(1188), r.Get(1303), r.Get(1559), r.Get(1978));
      g_match.bots.clear();
      return;
    }
    g_known = true;
    if (g_match.bots.size() > kPlaces - 1) g_match.bots.resize(kPlaces - 1);
  }
  const uint32_t now = g.Call(kGetNetworkTime, {});
  if (!g_began) g_began = now;
  const bool everyone = Gather(r, now);
  const uint32_t state = r.Get(kRoundState), host = r.Get(kHostFlags), own = r.Report(0, report::kFlags);
  if (everyone) CheckList(r, state);

  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    Bot& bot = g_match.bots[p - 1];
    Player& me = g_players[p];
    Present(g, p);
    // The host moves on when everyone is as far as it is itself.
    const uint32_t round = r.Report(0, report::kRound);
    r.Report(p, report::kMatch, r.Report(0, report::kMatch));
    r.Report(p, report::kRound, everyone ? round : std::min(round, 1u));
    r.Report(p, report::kReady, r.Report(p, report::kReady) | kStandsAtBall | kMayBePlaced);
    if (state < kPlaying) {
      r.Report(p, report::kFlags, 0);
      r.Report(p, report::kBallId, kNone);
      OnTheTee(r, p);
      me.idle_since = now;
      continue;
    }
    // They leave a card when the player does, and at the end they have seen what the player has.
    const uint32_t shared = kCardRead | (state >= kRoundOver ? kResultSeen : 0);
    r.Report(p, report::kFlags, (r.Report(p, report::kFlags) & ~shared) | (own & shared));
    if (host & kTurnChanges) r.Raise(p, kTurnSeen), r.Lower(p, kShotDone);
    else r.Lower(p, kTurnSeen);
    if ((host & kHoleOver) && (r.Report(p, report::kFlags) & kHoled)) {
      r.Lower(p, kHoled | kShotDone | kSwingEvents), r.Raise(p, kHoleSeen);
      OnTheTee(r, p);
      me.putts = 0;
      me.To(Player::kWaiting, now);
    }
    if ((g_match.frame + p) % 16 == 0) ShowTag(g, bot, state == kPlaying && g.Exists(bot.ped) && Distance(g.Coords(bot.ped), g_match.viewer) < 60.0f);
    const int i = r.GolferOf(p);
    if (i < 0) continue;
    const uint32_t ball = r.Get(kBallIds + uint32_t(i));
    r.Report(p, report::kBallId, g.Call(kNetworkDoesNetworkIdExist, {ball}) ? ball : kNone);
    if (state == kPlaying) Play(r, p, uint32_t(i), host, now);
    else if (g_shooter == p) HandBack(r, uint32_t(i));
  }
  if (state == kPlaying) PlayForPerson(r, host, now);
  TellScores(r, state, host);
}

void GolfBetween(const Game& g) {
  if (!g_shooter || g_id != g_match.thread_id) return;
  const Round r{{g}};
  const int i = r.GolferOf(g_shooter);
  if (i >= 0 && r.Golfer(uint32_t(i), golfer::kControl) == kComputer && r.Golfer(uint32_t(i), golfer::kState) <= kInHole) Mirror(r, g_shooter, uint32_t(i));
}

}  // namespace gtav::online::bots
