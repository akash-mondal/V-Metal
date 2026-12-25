// gtav - a computer opponent for tennis (tennis); see online_bots.cpp.
//
// The script runs a match of two on both consoles. This one is the host and plays the person's side;
// it moves the ball, keeps the score and judges what the opponent hits. The opponent's console would
// say when it serves and hits, judge what the person hits, and answer every step of the match. That
// is what is done here. The script has a computer player of its own, but only for the side it plays
// itself.
//
// The script knows the host as participant 1 and side 1, so the two change places: the opponent is
// participant and side 0 (see the commands in online_bots.cpp). In every array of two, side 0 is
// theirs.
//
// The ball flies by simple arithmetic at 60 steps a second. It is repeated here step for step, to
// know where a shot will come down and which one lands where it should.

#include "online_bots_game.h"

namespace gtav::online::bots {

namespace {

enum : uint32_t {
  kIsTennisMode = 0x82CA5438,
  kPlaySwing = 0x82CA5478,
  kSwingComplete = 0x82CA54A8,
  kSwingCanBeInterrupted = 0x82CA54E8,
  kGetAnimTime = 0x82C9AD08,
  kIsPlayingAnim = 0x82CAC920,
  kRequestDictionary = 0x82CF0DE0,
  kHasDictionaryLoaded = 0x82CF0DF0,
  kTaskAnim = 0x82D3D070,
  kStopAnim = 0x82D5A2D8,
  kGoStraight = 0x82D2FE40,
  kSetCanRagdoll = 0x82D0F398,
  kSetMoveRate = 0x82D11550,
  kGetBoneIndex = 0x82D11268,
  kAttachEntity = 0x82C9BBD0,
  kDetachEntity = 0x82CB26D0,
};

constexpr uint32_t kThem = 0, kPerson = 1;  // the sides

// Statics. What the host decides.
constexpr uint32_t kMatch = 713, kServer = 714, kLastHit = 715, kPointTo = 716, kServeSide = 717, kPlay = 718, kScore = 721, kServesTried = 741,
                   kSet = 742, kPointToCopy = 2694;
// What each console says of itself: 57 words, the opponent's first.
constexpr uint32_t kTheirSlot = 777, kPersonSlot = 834, kNextPlay = 1, kResult = 4, kHitAt = 6, kHitSpeed = 9, kHitType = 12, kSlotFlags = 13,
                   kServePower = 19;
constexpr uint32_t kHowManyListed = 1013;
// The two people: 94 words, the opponent first.
constexpr uint32_t kTheirs = 1016, kPersons = 1110, kEnd = 1, kPersonFlags = 2, kPed = 32, kShotKind = 34, kAt = 37, kForward = 40, kRight = 43,
                   kSex = 59, kServeAim = 76;
// The court and the ball.
constexpr uint32_t kServiceLine = 1221, kNetMiddle = 1233, kNetTop = 1244, kHalfLength = 2673, kWidth = 2676;
constexpr uint32_t kBall = 1262, kBounces = 1263, kTouchedAt = 1264, kIgnoreBodies = 1265, kSpin = 1266, kDip = 1267, kBouncedAt = 1275, kTossedAt = 1281,
                   kBallType = 1284, kBallFlags = 1286, kBallAt = 1292, kBallSpeed = 1272, kFrames = 1296;  // the last counts the script's own
constexpr uint32_t kReach = 1319, kSwings = 1551;  // where the racket meets the ball, 3 words a swing; its animation, 12
constexpr uint32_t kMarkerFlags = 3680, kMarkerTime = 3775;

enum Play : uint32_t { kRally = 12, kPoint = 14, kScored = 15, kMatchOver = 20 };
enum SlotFlag : uint32_t {
  kFault = 4, kServeLeaves = 8, kLoaded = 16, kPhaseDone = 128, kServePending = 512, kSecondServe = 4096, kHitPending = 0x1000000,
  kCutscene = 0x10000000
};
enum BallFlag : uint32_t { kStopped = 4, kPowerServe = 32 };
enum Verdict : uint32_t { kServeOut = 230, kOut = 231, kTwice = 232 };  // the events of the other console
enum Kind : uint32_t { kFlat = 0, kTopspin = 1, kLob = 2, kSlice = 3 };

// How often they go wrong; the first things to change if they are too hard or too easy.
constexpr float kSlip = 0.17f, kSlipSkill = 0.11f, kSlipStretch = 0.22f;

constexpr uint32_t kWhole = 4 * 60;  // steps looked ahead

struct Ground {
  Vec net;            // the middle, on the ground
  Vec along, across;  // of length 1: from end 0 to end 1, and along the net
  float half = 0, width = 0, service = 0, post = 0, middle = 0;
  bool ok = false;
  float Along(const Vec& p) const { return (p.x - net.x) * along.x + (p.y - net.y) * along.y; }
  float Across(const Vec& p) const { return (p.x - net.x) * across.x + (p.y - net.y) * across.y; }
  Vec Place(float a, float c, float up = 0) const { return net + along * a + across * c + Vec{0, 0, up}; }
  float NetTop(float c) const {  // above the ground; none beyond the posts
    const float r = std::fabs(c) / (0.834f * width);
    return r > 1 ? -100.0f : middle + (post - middle) * r;
  }
  bool Around(const Vec& p) const {  // beyond this the script lets the ball go
    return std::fabs(Along(p)) < half * 1.191f && std::fabs(Across(p)) < 0.9f * width;
  }
};

struct Ball {
  Vec at, v;
  float spin = 0, dip = 0;  // two clocks of the script
  uint32_t type = 0, bounces = 0;
  bool fast = false;
};

// One step of the script's; true when it touches the ground. over: how far above the net, if it
// has crossed it.
bool Step(const Ground& c, Ball& b, float* over = nullptr) {
  const float quick = b.fast ? 1.75f : 1.0f, dt = quick / 60.0f, s = 0.5f;
  if (b.type == 1 && b.spin > 0.455f && b.dip < 0.1f) {
    b.v.z -= s * quick, b.dip += dt;
  } else if (b.type == 2 && b.bounces >= 1) {
    b.v = b.v * (1.0f - 0.1f * s), b.type = 0;
  } else if (b.type == 2 && b.spin > 0.05f) {
    b.v.x *= 1.0f + 0.015f * s, b.v.y *= 1.0f + 0.015f * s;
  }
  b.spin += dt;
  const Vec was = b.at;
  const float a0 = c.Along(was), a1 = c.Along(was + b.v * dt);
  if ((a0 < 0) != (a1 < 0)) {
    const Vec p = was + b.v * (dt * a0 / (a0 - a1));
    const float above = p.z - c.net.z - c.NetTop(c.Across(p));
    if (over) *over = above;  // a shot being thought of: the net is asked for afterwards
    else if (above <= 0) {
      const float into = b.v.x * c.along.x + b.v.y * c.along.y;
      b.v = b.v - c.along * (1.4f * into), b.v.z *= 0.4f;
    }
  }
  b.at = was + b.v * dt;
  bool touched = false;
  if (b.at.z < c.net.z) {
    const float part = was.z > b.at.z ? std::clamp((was.z - c.net.z) / (was.z - b.at.z), 0.0f, 1.0f) : 0.0f;
    b.at = was + b.v * (dt * part), b.at.z += 0.05f;
    b.v.z = -b.v.z < 0.01f ? 0.0f : -b.v.z;
    b.bounces++, touched = true;
  }
  const float drag = Distance(b.v, {}) * 0.065f;
  b.v = b.v + (b.v * -drag + Vec{0, 0, -9.8f}) * dt;
  return touched;
}

// The way of a ball until it touches the ground twice or is gone.
struct Path {
  std::array<Vec, kWhole> at;
  int count = 0, first = -1;  // the step at which it first touches the ground
  Vec landing;
};

void Follow(const Ground& c, Ball b, Path& path) {
  path.count = 0, path.first = b.bounces ? 0 : -1;
  path.landing = {};
  while (path.count < int(path.at.size()) && b.bounces < 2 && c.Around(b.at)) {
    path.at[size_t(path.count++)] = b.at;
    if (Step(c, b) && b.bounces == 1) path.first = path.count, path.landing = b.at;
  }
}

// The speed that brings a ball from one place down at another: as fast as allowed, if it can clear
// the net by that much, or slower and higher.
bool Solve(const Ground& c, const Vec& from, const Vec& to, uint32_t type, float fastest, float clearance, Vec& out) {
  const float far = Distance2D(from, to);
  if (far < 1.0f) return false;
  const Vec way{(to.x - from.x) / far, (to.y - from.y) / far, 0};
  for (float flat = fastest; flat > 4.5f; flat *= 0.93f) {
    float low = -10.0f, high = 18.0f, over = 0, off = 0;
    for (int i = 0; i < 18; i++) {
      const float up = i == 17 ? low : 0.5f * (low + high);  // the last one is the answer
      Ball b{from, way * flat + Vec{0, 0, up}, 0, 0, type, 0, false};
      over = 100.0f;
      for (int step = 0; step < 300 && !Step(c, b, &over); step++) {}
      off = Distance2D(from, b.at) - far;
      if (i == 17) break;
      if (off < 0) low = up;
      else high = up;
    }
    out = way * flat + Vec{0, 0, low};
    if (over > clearance && std::fabs(off) < 0.5f) return true;
  }
  return false;
}

struct Court : View {
  Vec At(uint32_t s) const { return {GetFloat(s), GetFloat(s + 1), GetFloat(s + 2)}; }
  void Put(uint32_t s, const Vec& v) const { Set(s, F(v.x)), Set(s + 1, F(v.y)), Set(s + 2, F(v.z)); }
  bool Flag(uint32_t flag) const { return Get(kPersonSlot + kSlotFlags) & flag; }
  void Flag(uint32_t flag, bool on) const {
    const uint32_t v = Get(kPersonSlot + kSlotFlags);
    Set(kPersonSlot + kSlotFlags, on ? v | flag : v & ~flag);
  }
  uint32_t EndOf(uint32_t side) const { return Get(kTheirs + 94 * side + kEnd) & 1; }
  float Sign(uint32_t side) const { return EndOf(side) ? 1.0f : -1.0f; }  // of Along, on their half
  // Where a point begins: the half of the width someone at this end serves from and receives in.
  float Half(float end) const { return ((Get(kServeSide) == 1) != (end > 0)) ? 1.0f : -1.0f; }
  uint32_t Points(uint32_t side) const { return Get(kScore + 8 * side); }
  uint32_t Games(uint32_t side) const { return Get(kScore + 8 * side + 2 + std::min(Get(kSet), 4u)); }
  uint32_t Sets(uint32_t side) const { return Get(kScore + 8 * side + 7); }

  Ground Measure() const {
    Ground c;
    c.net = At(kNetMiddle);
    const Vec half = At(kHalfLength), width = At(kWidth);
    c.half = std::hypot(half.x, half.y), c.width = std::hypot(width.x, width.y);
    c.ok = c.half > 9 && c.half < 15 && c.width > 6 && c.width < 13 && (c.net.x != 0 || c.net.y != 0);
    if (!c.ok) return c;
    c.along = Vec{half.x, half.y, 0} * (1.0f / c.half), c.across = Vec{width.x, width.y, 0} * (1.0f / c.width);
    c.service = std::fabs(c.Along(At(kServiceLine)));
    if (c.service < 5 || c.service > 8) c.service = 6.4f;
    c.post = GetFloat(kNetTop + 2) - c.net.z, c.middle = GetFloat(kNetTop + 5) - c.net.z;
    if (!(c.post > 0.7f && c.post < 1.6f)) c.post = 1.148f;
    if (!(c.middle > 0.6f && c.middle < 1.5f)) c.middle = 0.928f;
    return c;
  }
  Ball Live() const {
    return {At(kBallAt), At(kBallSpeed), GetFloat(kSpin), GetFloat(kDip), Get(kBallType), Get(kBounces), (Get(kBallFlags) & kPowerServe) != 0};
  }
  // Where the racket is when it meets the ball: to the right, ahead, above their middle.
  Vec Reach(uint32_t swing) const {
    const Vec v = At(kReach + 3 * swing);
    if (std::fabs(v.x) > 0.3f && std::fabs(v.x) < 2 && v.y > 0.1f && v.y < 2) return v;
    return {swing >= 12 ? 0.83f : -0.82f, 0.67f, 0};
  }
  float Lead(uint32_t swing) const {  // seconds from the beginning of the swing to there
    const uint32_t at = kSwings + 12 * swing;
    const float lead = (GetFloat(at + 1) - GetFloat(at)) * float(int(Get(at + 3))) / 30.0f;
    return lead > 0.1f && lead < 0.7f ? lead : 0.27f;
  }
};

struct Plan {
  bool made = false, leave = false;
  Vec ball, stand;
  uint32_t swing = 0;
  float lead = 0.27f, stretch = 0;
  enum Slip { kGood, kAir, kNet, kLong, kWide } slip = kGood;
};

struct Opponent {
  uint32_t match = 0;  // the thread this is about
  bool checked = false, broken = false, there = false, hidden = false, told_end = false;
  uint32_t play = 0, now = 0;
  float frame = 0.03f;  // seconds since the last
  // Getting about.
  Vec was_at, asked, stuck_at;
  uint32_t asked_at = 0;
  float speed = 0, run = 5.0f;  // metres a second: now, and the best seen
  // Serving.
  uint32_t serve_at = 0, tossed_at = 0, told_at = 0;
  int tosses = 0;
  bool serving = false;         // the animation is on
  // The ball the person has hit.
  bool theirs = false, serve = false, landed = false, good = false;
  uint32_t ball_at = 0, stopped_at = 0, reaction = 300;
  Vec landed_before;
  Plan plan;
  bool swinging = false, sent = false, missed = false;
  uint32_t swing_at = 0, sent_at = 0, lost_at = 0;
  // What was said about it.
  bool judged = false;
  uint32_t judged_at = 0, verdict = 0, value = 0;
  uint32_t ours_at = 0;         // their own ball: since when it flies
  int strokes = 0, hits = 0, short_of = 0, slips = 0;
};
Opponent g_them;

uint32_t Dictionary(const Court& s, const Bot& bot) {
  static const uint32_t man = GuestText(s.g.base, "mini@tennis", 0), woman = GuestText(s.g.base, "mini@tennis@female", 0);
  const uint32_t sex = s.Get(kTheirs + kSex);  // as the script sees them: 1 a man, 0 a woman, 2 not looked at yet
  return (sex < 2 ? sex == 0 : bot.woman) ? woman : man;
}

uint32_t ServeClip(const Game& g) {
  static const uint32_t clip = GuestText(g.base, "serve", 0);
  return clip;
}

// To the net. The script's own word for it turns round a second after they have changed ends.
float Facing(const Court& s, const Ground& c) { return HeadingOf(c.along * -s.Sign(kThem)); }

// Where they stand while nothing flies: to serve, or to wait for the serve.
Vec Post(const Court& s, const Ground& c) {
  const float end = s.Sign(kThem), side = s.Half(end);
  if (s.Get(kServer) == kThem) return c.Place(end * c.half * 1.025f, side * 0.25f * c.width);
  return c.Place(end * (c.half + 0.6f), side * 0.34f * c.width);
}

void PutAt(const Court& s, const Ground& c, const Bot& bot, const Vec& to) {
  s.g.Call(kClearPedTasksImmediately, {bot.ped});
  s.g.Call(kSetEntityCoords, {bot.ped, F(to.x), F(to.y), F(to.z), 1, 0, 0, 1});
  s.g.Call(kSetEntityHeading, {bot.ped, F(Facing(s, c))});
  g_them.asked_at = 0, g_them.was_at = s.g.Coords(bot.ped);
}

void Go(const Court& s, const Ground& c, const Bot& bot, const Vec& to, bool run) {
  const Vec at = s.g.Coords(bot.ped);
  if (Distance2D(at, to) < 0.35f) return;
  const uint32_t now = g_them.now;
  // Told again when it is somewhere else, or when they do not get there.
  if (g_them.asked_at && Distance2D(g_them.asked, to) < 0.25f) {
    if (now - g_them.asked_at < 700) return;
    const bool stuck = Distance2D(at, g_them.stuck_at) < 0.2f;
    g_them.stuck_at = at;
    if (!stuck) {
      g_them.asked_at = now;
      return;
    }
  }
  g_them.asked = to, g_them.asked_at = now, g_them.stuck_at = at;
  s.g.Call(kGoStraight, {bot.ped, F(to.x), F(to.y), F(to.z), F(run ? 2.0f : 1.0f), kNone, F(Facing(s, c)), F(0.25f)});
}

// ---- the person ---------------------------------------------------------------------------------

bool ServedIn(const Court& s, const Ground& c, const Vec& p) {
  const float end = s.Sign(kThem), a = c.Along(p) * end, side = c.Across(p) * s.Half(end);
  return a > 0 && a <= c.service && side >= 0 && side <= 0.5f * c.width;
}

bool OnTheirHalf(const Court& s, const Ground& c, const Vec& p) {
  const float a = c.Along(p) * s.Sign(kThem);
  return a > 0 && a <= c.half && std::fabs(c.Across(p)) <= 0.5f * c.width;
}

// The same words the script writes when it hears the event.
void WriteVerdict(const Court& s) {
  const bool second = g_them.verdict == kServeOut && g_them.value < 2;
  if (!second) {
    const uint32_t winner = g_them.verdict == kServeOut ? kThem : g_them.value;
    s.Set(kPointTo, winner), s.Set(kPointToCopy, winner);
  }
  s.Flag(kPhaseDone, false);
  if (g_them.verdict == kServeOut) s.Flag(kFault | (second ? kSecondServe : 0), true);
  s.Set(kPersonSlot + kNextPlay, second ? 16 : 14);
  s.Set(kPersonSlot, second ? 18 : 15);
}

void Say(const Court& s, uint32_t verdict, uint32_t value) {
  const Game& g = s.g;
  std::array<uint32_t, 16> event{};
  event[0] = verdict, event[8] = value;
  for (uint32_t i = 0; i < event.size(); i++) wr(g.base, g.Scratch() + 4 * i, event[i]);
  g.Call(kTriggerScriptEvent, {1, g.Scratch(), uint32_t(event.size()), 1});
  g_them.judged = true, g_them.judged_at = g_them.now, g_them.verdict = verdict, g_them.value = value;
  REXLOG_INFO("[online] tennis: {} {}", verdict == kServeOut ? "serve out, try" : verdict == kOut ? "out, point to side" : "not reached, point to side",
              value);
}

// Says what became of the ball the person has hit, once.
void Judge(const Court& s, const Ground& c) {
  Opponent& me = g_them;
  const uint32_t bounces = s.Get(kBounces);
  if (bounces >= 1 && !me.landed) {
    Vec place = s.At(kBouncedAt);
    if (Distance(place, me.landed_before) < 0.001f) place = s.At(kBallAt);  // gone without touching the ground
    me.landed = true;
    me.good = place.z - c.net.z < 0.6f && (me.serve ? ServedIn(s, c, place) : OnTheirHalf(s, c, place));
    if (!me.good) return me.serve ? Say(s, kServeOut, s.Get(kServesTried)) : Say(s, kOut, kThem);
  }
  if (bounces >= 2) return me.good ? Say(s, kTwice, kPerson) : Say(s, kOut, kThem);
  // A ball that lies somewhere, or was forgotten.
  if (!(s.Get(kBallFlags) & kStopped)) me.stopped_at = 0;
  else if (!me.stopped_at) me.stopped_at = me.now;
  if ((me.stopped_at && me.now - me.stopped_at > 1000) || me.now - me.ball_at > 9000) {
    if (me.serve && !me.good) return Say(s, kServeOut, s.Get(kServesTried));
    return me.good ? Say(s, kTwice, kPerson) : Say(s, kOut, kThem);
  }
}

// ---- their game ---------------------------------------------------------------------------------

void MakePlan(const Court& s, const Ground& c, const Bot& bot, const Path& path) {
  Opponent& me = g_them;
  Plan& plan = me.plan;
  plan = {}, plan.made = true;
  const Vec at = s.g.Coords(bot.ped);
  const float end = s.Sign(kThem);
  Vec ahead = s.At(kTheirs + kForward), right = s.At(kTheirs + kRight);
  ahead.z = right.z = 0;
  // A ball that is clearly going out is left alone.
  if (path.first > 0) {
    const float a = c.Along(path.landing) * end, side = std::fabs(c.Across(path.landing));
    plan.leave = a < 0 || a > c.half + 0.5f || side > 0.5f * c.width + 0.5f || (me.serve && !ServedIn(s, c, path.landing));
  } else if (path.first < 0) {
    plan.leave = true;
  }
  if (plan.leave) return;
  float best = 1e9f;
  for (int i = path.first + 2; i < path.count; i++) {
    const Vec& p = path.at[size_t(i)];
    const float height = p.z - c.net.z, time = float(i) / 60.0f;
    if (height < 0.3f || height > 1.8f || c.Along(p) * end < 1.0f) continue;
    const uint32_t level = height > 1.35f ? 0 : height < 0.72f ? 2 : 1;
    for (uint32_t hand : {12u, 0u}) {
      const Vec reach = s.Reach(hand + level);
      const Vec stand = p - right * reach.x - ahead * reach.y;
      const float need = std::max(0.0f, Distance2D(stand, at) - 0.4f) / me.run + 0.12f;
      const float cost = 0.6f * std::fabs(height - 0.95f) + 3.0f * std::max(0.0f, need - time) + 0.15f * need + (hand ? 0.0f : 0.05f);
      if (cost >= best) continue;
      best = cost;
      plan.ball = p, plan.stand = {stand.x, stand.y, c.net.z}, plan.swing = hand + level;
      plan.stretch = std::clamp(need / std::max(time, 0.05f), 0.0f, 1.3f);
    }
  }
  if (best > 1e8f) {
    plan.leave = true;
    return;
  }
  plan.lead = s.Lead(plan.swing);
  const float dice = Random(0.0f, 1.0f), slip = kSlip - kSlipSkill * bot.skill + kSlipStretch * plan.stretch * plan.stretch * (1.1f - bot.skill);
  if (dice < slip) {
    const float part = dice / slip;
    plan.slip = part < 0.2f ? Plan::kAir : part < 0.5f ? Plan::kNet : part < 0.8f ? Plan::kLong : Plan::kWide;
    me.slips++;
  }
}

// What they hit, from where the racket meets the ball.
void Strike(const Court& s, const Ground& c, const Bot& bot) {
  Opponent& me = g_them;
  const Plan& plan = me.plan;
  const float end = -s.Sign(kThem);
  const Vec person = s.At(kPersons + kAt);
  const float back = c.Along(person) * end, aside = c.Across(person), room = 0.5f * c.width - 0.6f;
  // Where the person is not, more often the better they are.
  float side = aside > 0 ? -1.0f : 1.0f;
  if (Random(0.0f, 1.0f) > 0.35f + 0.4f * bot.skill) side = Random(-0.6f, 0.6f);
  float across = side * Random(0.35f, 0.85f) * room, depth = Random(6.0f + bot.skill, 9.8f);
  float fastest = 18.0f + 8.0f * bot.skill + Random(-2.0f, 2.0f), clearance = 0.3f;
  uint32_t kind = kFlat, type = 0;
  const float dice = Random(0.0f, 1.0f);
  if (back < 6.0f && dice < 0.55f) {
    kind = kLob, depth = Random(9.0f, 10.8f), fastest = 13.0f, clearance = 3.0f;
  } else if (dice > 0.86f) {
    kind = kSlice, type = 2, fastest *= 0.75f;
  } else if (dice > 0.5f) {
    kind = kTopspin, type = 1;
  }
  if (plan.slip == Plan::kLong) depth = c.half + Random(0.6f, 1.8f), fastest = 34.0f;  // the air stops slower ones before that
  if (plan.slip == Plan::kWide) across = (across > 0 ? 1.0f : -1.0f) * (0.5f * c.width + Random(0.3f, 1.0f));
  Vec v;
  if (!Solve(c, plan.ball, c.Place(end * depth, across), type, fastest, clearance, v)) {
    // Deep in a corner, or right at the net: anything that gets over.
    kind = kFlat, type = 0;
    if (!Solve(c, plan.ball, c.Place(end * 7.5f, 0), type, 24.0f, 0.1f, v)) v = c.along * (end * 9.0f) + Vec{0, 0, 7.0f};
  }
  for (int i = 0; plan.slip == Plan::kNet && i < 40; i++) {  // lower, until it is in the net
    Ball b{plan.ball, v, 0, 0, type, 0, false};
    float over = 100.0f;
    for (int step = 0; step < 300 && over > 50.0f && !Step(c, b, &over); step++) {}
    if (over < -0.05f || over > 50.0f) break;  // there, or on the ground before
    v.z -= 0.3f;
  }
  s.Put(kPersonSlot + kHitAt, plan.ball), s.Put(kPersonSlot + kHitSpeed, v), s.Set(kPersonSlot + kHitType, type);
  s.Set(kTheirs + kShotKind, kind);
  s.Set(kIgnoreBodies, s.g.Frame() + 5);
  s.Set(kBallFlags, s.Get(kBallFlags) & ~(kPowerServe | kStopped));
  s.Flag(kHitPending, true);  // the script turns the ball round when it is there
  me.sent = true, me.sent_at = me.now;
}

void EndSwing(const Court& s, const Bot& bot) {
  Opponent& me = g_them;
  if (!me.swinging) return;
  const uint32_t since = me.now - me.swing_at;
  const bool done = since > 450 && (s.g.Call(kSwingComplete, {bot.ped}) || s.g.Call(kSwingCanBeInterrupted, {bot.ped}));
  if (!done && since < 1200) return;
  me.swinging = false, me.asked_at = 0;
  s.g.Call(kClearPedTasks, {bot.ped});
}

// The person has hit the ball: go there, hit it back.
void Return(const Court& s, const Ground& c, const Bot& bot) {
  Opponent& me = g_them;
  static Path path;
  const Game& g = s.g;
  if (me.judged || me.sent || me.missed) return;
  Follow(c, s.Live(), path);
  if (!me.plan.made) {
    if (me.now - me.ball_at < me.reaction || !path.count) return;
    MakePlan(s, c, bot, path);
  }
  Plan& plan = me.plan;
  if (plan.leave) return;
  // How long until it is where they mean to meet it.
  int step = -1;
  float nearest = 0.6f;
  for (int i = std::max(path.first, 0); path.first >= 0 && i < path.count; i++)
    if (const float away = Distance(path.at[size_t(i)], plan.ball); away < nearest) nearest = away, step = i;
  if (step < 0) {  // it goes another way, or is past
    if (me.swinging) me.missed = true;
    else if (!me.lost_at) me.lost_at = me.now;
    else if (me.now - me.lost_at > 120) plan.made = false, me.lost_at = 0;
    return;
  }
  me.lost_at = 0;
  const float left = float(step) / 60.0f;
  const float off = Distance2D(g.Coords(bot.ped), plan.stand);
  if (!me.swinging) {
    if (left <= plan.lead + 0.02f) {
      const uint32_t clip = g_match.statics + 4 * (kSwings + 12 * plan.swing + 4);
      g.Call(kClearPedTasks, {bot.ped});
      const float to_net = Facing(s, c);  // not with their back to it, whichever way they came
      if (std::fabs(std::remainder(AsFloat(g.Call(kGetEntityHeading, {bot.ped})) - to_net, 360.0f)) > 50.0f)
        g.Call(kSetEntityHeading, {bot.ped, F(to_net)});
      if (off < 2.5f && g.Call(kIsTennisMode, {bot.ped}))
        g.Call(kPlaySwing, {bot.ped, Dictionary(s, bot), clip, s.Get(kSwings + 12 * plan.swing), F(1.0f), 0});
      me.swinging = true, me.swing_at = me.now;
    } else {
      Go(s, c, bot, plan.stand, true);
    }
  }
  if (left > std::max(0.1f, 1.6f * me.frame)) return;
  if (off > 1.6f || plan.slip == Plan::kAir) {
    me.missed = true, me.short_of += off > 1.6f;
    REXLOG_INFO("[online] tennis: {} misses the ball, {:.1f} m from it, needed {:.2f} of the time, runs {:.1f} m/s", bot.name, off, plan.stretch,
                me.run);
    return;
  }
  Strike(s, c, bot);
}

void Serve(const Court& s, const Ground& c, const Bot& bot) {
  Opponent& me = g_them;
  const Game& g = s.g;
  const Vec post = Post(s, c), at = g.Coords(bot.ped);
  const uint32_t dictionary = Dictionary(s, bot), clip = ServeClip(g), ball = s.Get(kBall);
  const Vec toss = {post.x, post.y, c.net.z + 2.95f};  // where the racket meets the ball
  if (!me.serve_at) me.serve_at = me.now + uint32_t(1800 + Random(1400));
  if (int32_t(me.now - me.serve_at) < 0) return Go(s, c, bot, post, false);
  if (!g.Call(kHasDictionaryLoaded, {dictionary})) g.Call(kRequestDictionary, {dictionary});

  // What the serve will be; the script lets the ball go at the right moment of the animation, or
  // at once when there is none.
  const auto tell = [&] {
    const bool second = s.Get(kServesTried) >= 1;
    const float dice = Random(0.0f, 1.0f), fault = second ? 0.05f : 0.26f - 0.12f * bot.skill;
    // Across the box: 0 at the middle, 1 half a metre beyond the outer line. The ball comes down
    // before it gets there, so one aimed close to the middle would be on the wrong side of it.
    const float out = Random(0.22f, 0.9f);
    const int aim = int(256.0f * (s.Get(kServeSide) == 1 ? 1.0f - out : out)) - 128;
    int power;
    if (dice < fault) {
      power = 6;  // into the net
    } else if (second) {
      power = 3 + Random(3);
    } else if (dice > 1.0f - 0.08f * bot.skill) {
      power = 0;
    } else {
      power = bot.skill > 0.8f ? 1 + Random(2) : 1 + Random(3);
    }
    s.Set(kPersonSlot + kServePower, uint32_t(power));
    s.Set(kPersons + kServeAim, uint32_t(aim));  // read from the person's side: the event leaves it there
    s.Put(kTossedAt, toss);
    s.Set(kTouchedAt, s.Get(kFrames));  // or something it lay on counts as where it came down
    s.Set(kIgnoreBodies, g.Frame() + 5);
    s.Set(kBallFlags, power == 0 ? s.Get(kBallFlags) | kPowerServe : s.Get(kBallFlags) & ~kPowerServe);
    s.Flag(kServeLeaves, true);
    me.told_at = me.now;
    REXLOG_INFO("[online] tennis: {} serves, power {}, aim {}, try {}", bot.name, power, aim, s.Get(kServesTried) + 1);
  };

  if (me.told_at) {
    if (me.now - me.told_at < 4000) {
      // The script lets it go from where it is at this moment of the animation. From lower than
      // this the fast ones end in the net, every time.
      if (g.Exists(ball) && g.Call(kIsPlayingAnim, {bot.ped, dictionary, clip, 3}) &&
          AsFloat(g.Call(kGetAnimTime, {bot.ped, dictionary, clip})) >= 0.72f) {
        const Vec up = g.Coords(ball);
        REXLOG_INFO("[online] tennis: the ball is hit {:.2f} m up", up.z - c.net.z);
        if (up.z < c.net.z + 2.85f || Distance2D(up, post) > 1.5f) {
          g.Call(kDetachEntity, {ball, 0, 1});
          g.Call(kSetEntityCoords, {ball, F(toss.x), F(toss.y), F(toss.z), 1, 0, 0, 1});
        }
      }
      return;
    }
    g.Call(kStopAnim, {bot.ped, dictionary, clip, F(-8.0f)});  // it did not leave
    me.serving = false;
    return tell();
  }
  if (me.tossed_at) {
    if (g.Call(kIsPlayingAnim, {bot.ped, dictionary, clip, 3})) return tell();
    if (me.now - me.tossed_at < 1500) return;
    if (me.tosses >= 2) return tell();
  }
  const float off = Distance2D(at, post);
  if (off > 0.6f && me.now - me.serve_at < 4000) return Go(s, c, bot, post, false);
  if (off > 0.25f) PutAt(s, c, bot, post);
  g.Call(kClearPedTasks, {bot.ped});
  g.Call(kSetEntityHeading, {bot.ped, F(Facing(s, c))});
  if (g.Exists(ball) && !g.Call(kIsEntityAttachedToEntity, {ball, bot.ped}))  // it goes up with the hand
    g.Call(kAttachEntity, {ball, bot.ped, g.Call(kGetBoneIndex, {bot.ped, 60309}), 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 2, 1});
  g.Call(kTaskAnim, {bot.ped, dictionary, clip, F(8.0f), F(-8.0f), kNone, 0, 0, 0, 0, 0});
  me.tossed_at = me.now, me.tosses++, me.serving = true;
}

// A point is being played.
void Rally(const Court& s, const Ground& c, const Bot& bot) {
  Opponent& me = g_them;
  const Game& g = s.g;
  s.Set(kTheirs + kPersonFlags, s.Get(kTheirs + kPersonFlags) | 1024);  // the ball does not stop at them
  g.Call(kSetMoveRate, {bot.ped, F(1.0f + 0.2f * bot.skill)});
  EndSwing(s, bot);
  if (me.serving && !s.Flag(kServePending)) {  // the ball is away: back to their feet
    const uint32_t dictionary = Dictionary(s, bot), clip = ServeClip(g);
    const bool on = g.Call(kIsPlayingAnim, {bot.ped, dictionary, clip, 3});
    if (!on || AsFloat(g.Call(kGetAnimTime, {bot.ped, dictionary, clip})) > 0.855f || me.now - me.told_at > 4000) {
      if (on) g.Call(kStopAnim, {bot.ped, dictionary, clip, F(-8.0f)});
      me.serving = false, me.asked_at = 0;
    }
  }

  if (s.Flag(kServePending)) {
    me.theirs = false, me.ours_at = 0;
    if (s.Get(kServer) == kThem) Serve(s, c, bot);
    else Go(s, c, bot, Post(s, c), false);
    return;
  }

  // Their stroke is done when the script has taken it.
  if (me.sent) {
    if (!s.Flag(kHitPending)) {
      me.sent = false, me.theirs = false, me.ours_at = me.now, me.hits++, me.strokes++;
      s.Set(kLastHit, kThem);
      s.Set(kMarkerFlags, s.Get(kMarkerFlags) | 0x20000000), s.Set(kMarkerTime, 0);  // where it will land
    } else if (me.now - me.sent_at > 700 || s.Get(kBounces) >= 2) {
      s.Flag(kHitPending, false);
      me.sent = false, me.missed = true;
    }
  }

  if (s.Get(kLastHit) == kPerson) {
    if (!me.theirs) {
      me.theirs = true, me.serve = me.strokes == 0 && s.Get(kServer) == kPerson;
      me.strokes++;
      me.landed = me.good = me.judged = me.missed = me.sent = false;
      me.ball_at = me.now, me.stopped_at = 0, me.ours_at = 0;
      me.landed_before = s.At(kBouncedAt);
      me.plan = {}, me.lost_at = 0;
      me.reaction = uint32_t(330.0f - 170.0f * bot.skill) + uint32_t(Random(90));
    }
    if (!me.judged) Judge(s, c);
    if (!me.judged) return Return(s, c, bot);
    // The event was lost, or came at the wrong moment.
    if (me.now - me.judged_at > 600 && s.Get(kPersonSlot) < 12) {
      REXLOG_INFO("[online] tennis: nobody heard {}", me.verdict);
      WriteVerdict(s);
      me.judged_at = me.now;
    }
    return;
  }

  // Their own ball flies; the script judges that one. Only if it lies on the ground, or in the
  // person's arms, someone has to say so.
  if (!me.ours_at) me.ours_at = me.now;
  if (!me.strokes) me.strokes = 1;
  me.theirs = false;
  if (!(s.Get(kBallFlags) & kStopped)) me.stopped_at = 0;
  else if (!me.stopped_at) me.stopped_at = me.now;
  if ((me.stopped_at && me.now - me.stopped_at > 1200) || me.now - me.ours_at > 12000) {
    me.verdict = kTwice, me.value = me.now - me.ours_at > 12000 && !s.Get(kBounces) ? kPerson : kThem;
    REXLOG_INFO("[online] tennis: a ball nobody plays, point to side {}", me.value);
    WriteVerdict(s);
    me.ours_at = me.now, me.stopped_at = 0;
    return;
  }
  if (!me.swinging && !me.serving) Go(s, c, bot, c.Place(s.Sign(kThem) * (c.half + 0.4f), 0), true);
}

// ---- being there --------------------------------------------------------------------------------

bool Layout(const Court& s) {  // is it the script these numbers are of?
  Opponent& me = g_them;
  if (me.checked) return !me.broken;
  me.checked = true;
  me.broken = s.Get(776) != 4 || s.Get(1015) != 2 || s.Get(1005) != 2 || s.Get(1318) < 21 || s.Get(1318) > 200 || s.Get(1550) < 21 || s.Get(1550) > 200;
  if (me.broken)
    REXLOG_WARN("[online] tennis: the script is another one, arrays {} {} {} {} {}", s.Get(776), s.Get(1015), s.Get(1005), s.Get(1318), s.Get(1550));
  return !me.broken;
}

bool Appear(const Court& s, const Ground& c, Bot& bot) {
  const Game& g = s.g;
  if (!ModelsReady(g) || g_match.frame < g_match.entity_wait) return false;
  g_match.entity_wait = g_match.frame + 30;
  const Vec at = c.Place(s.Sign(kThem) * (c.half + 0.6f), 0);
  const Vec to_net = c.along * -s.Sign(kThem);
  ShowTag(g, bot, false);  // of the one before
  bot.ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(at.x), F(at.y), F(at.z + 1.0f), F(HeadingOf(to_net)), 0, 0});
  if (!bot.ped) {
    REXLOG_WARN("[online] tennis: {} cannot come", bot.name);
    return false;
  }
  DressUp(g, bot);
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  g.Call(kSetEntityInvincible, {bot.ped, 1});
  g.Call(kSetCanRagdoll, {bot.ped, 0});
  g.Call(kSetEntityLoadCollisionFlag, {bot.ped, 1});
  // The script asks for them once, when both are listed.
  if (s.Get(kHowManyListed) >= 2) s.Set(kTheirs + kPed, bot.ped);
  g_them.hidden = false, g_them.asked_at = 0, g_them.was_at = g.Coords(bot.ped);
  REXLOG_INFO("[online] tennis: {} is there, skill {:.2f}, ped {:X}, statics at {:X}", bot.name, bot.skill, bot.ped, g_match.statics);
  return true;
}

// The host goes on once both consoles are at the same step: theirs is always where the person's is.
void Agree(const Court& s) {
  s.Set(kTheirSlot, s.Get(kPersonSlot));
  s.Set(kTheirSlot + kNextPlay, s.Get(kPersonSlot + kNextPlay));
  constexpr uint32_t kBoth = kLoaded | kPhaseDone;
  s.Set(kTheirSlot + kSlotFlags, (s.Get(kTheirSlot + kSlotFlags) & ~kBoth) | (s.Get(kPersonSlot + kSlotFlags) & kBoth));
}

void NewPhase(const Court& s, const Bot& bot, uint32_t play) {
  Opponent& me = g_them;
  if (play == kScored) {  // the point is in the score only now
    const uint32_t to = s.Get(kPointTo);
    REXLOG_INFO("[online] tennis: point to {}, points {}:{} games {}:{} sets {}:{} (person first), {} strokes", to == kThem ? bot.name : "the player",
                s.Points(kPerson), s.Points(kThem), s.Games(kPerson), s.Games(kThem), s.Sets(kPerson), s.Sets(kThem), me.strokes);
  }
  if (play >= kMatchOver && !me.told_end) {
    me.told_end = true, g_match.over = true;
    REXLOG_INFO("[online] tennis over: games {}:{} sets {}:{} (person first), result {}; {} hit {}, slipped {}, came late {}, ran {:.1f} m/s",
                s.Games(kPerson), s.Games(kThem), s.Sets(kPerson), s.Sets(kThem), int(s.Get(kPersonSlot + kResult)), bot.name, me.hits, me.slips,
                me.short_of, me.run);
  }
  me.play = play;
  if (me.serving) s.g.Call(kStopAnim, {bot.ped, Dictionary(s, bot), ServeClip(s.g), F(-8.0f)});
  me.serve_at = me.tossed_at = me.told_at = 0, me.tosses = 0, me.serving = false;
  me.theirs = me.judged = me.sent = me.missed = false;
  if (play < kPoint) me.strokes = 0;
  me.ours_at = me.stopped_at = 0;
  me.plan = {};
}

}  // namespace

void TennisTick(const Game& g) {
  const Court s{{g}};
  if (g_match.bots.empty()) return;
  Bot& bot = g_match.bots[0];
  Opponent& me = g_them;
  if (me.match != g_match.thread_id) me = {}, me.match = g_match.thread_id;
  const uint32_t before = me.now;
  me.now = g.Call(kGetNetworkTime, {});
  Present(g, 1);
  g.SetGlobal(PlayerInfo(1), g.Global(PlayerInfo(0)));
  if (!Layout(s)) return;  // without an opponent the script gives up after 20 seconds

  Agree(s);
  const Ground c = s.Measure();
  if (!c.ok) return;  // not measured yet
  if (!g.Exists(bot.ped)) {
    if (me.there) REXLOG_WARN("[online] tennis: {} was taken away", bot.name);
    me.there = Appear(s, c, bot);
    if (!me.there) return;
  }
  if (g.Dead(bot.ped)) {  // falls through the world, or worse
    g.Delete(bot.ped);
    return;
  }

  // How fast they really are.
  const Vec at = g.Coords(bot.ped);
  const float seconds = before ? float(me.now - before) * 0.001f : 0.0f;
  if (seconds > 0.005f && seconds < 0.2f) {
    const float speed = Distance2D(at, me.was_at) / seconds;
    if (speed < 9.0f) me.speed += (speed - me.speed) * std::min(1.0f, 6.0f * seconds);
    me.run = std::clamp(std::max(me.run * (1.0f - 0.01f * seconds), me.speed), 3.5f, 7.5f);
  }
  me.was_at = at, me.frame = std::clamp(seconds, 0.005f, 0.2f);

  const uint32_t state = s.Get(kMatch), own = s.Get(kPersonSlot), play = s.Get(kPlay);
  if (state < 9) return;
  if (!g_match.started) {
    g_match.started = true;
    REXLOG_INFO("[online] tennis with {}: court {:.1f} by {:.1f} m, {} serves first", bot.name, 2 * c.half, c.width,
                s.Get(kServer) == kThem ? bot.name : "the player");
  }
  if (play != me.play) NewPhase(s, bot, play);

  // The script shows two others while they change ends, and hides players, which these are not.
  const bool hide = s.Flag(kCutscene);
  if (hide != me.hidden) {
    me.hidden = hide;
    g.Call(kSetEntityVisible, {bot.ped, hide ? 0u : 1u, 0});
  }
  if ((g_match.frame & 15) == 0) ShowTag(g, bot, !hide && own < 20 && play < kMatchOver && Distance(at, g_match.viewer) < 120.0f);

  if (play == kRally) return Rally(s, c, bot);
  // Between the points they go where the next one begins. What nobody can see is done at once: the
  // way to the other end, and the first time.
  EndSwing(s, bot);
  if (play >= kMatchOver || own >= 20 || me.swinging) return;
  const Vec post = Post(s, c);
  const bool wrong_end = c.Along(at) * s.Sign(kThem) < 0;
  if (hide || own < 9 || wrong_end || Distance2D(at, post) > 16.0f) {
    if (Distance2D(at, post) > 0.6f) PutAt(s, c, bot, post);
    return;
  }
  Go(s, c, bot, post, Distance2D(at, post) > 5.0f);
}

}  // namespace gtav::online::bots
