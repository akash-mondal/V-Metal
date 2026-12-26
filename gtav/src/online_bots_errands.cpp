// gtav - what a computer team mate does for the job itself: going somewhere, taking and bringing
// cars and bags, opening things, taking pictures, breaking things; see online_bots_mission.cpp.
//
// The script keeps a list of things for every rule of every team: places, people, vehicles and
// objects, each with what is to be done with it. The host is told in an event when someone has done
// it; what someone is doing stands in their slot. On the player's own team they take what is left
// over when there is more than one thing to do, so that the player always has their part. The teams
// without the player do all of theirs.

#include "online_bots_errands.h"

#include "online_bots.h"

namespace gtav::online::bots {

void TakeOut(const Mission& m, uint32_t player, uint32_t ped, uint32_t now);  // also in online_bots_crew.cpp
bool ListIsNew(const Mission& m, int team);                                    // also in online_bots_coop.cpp

uint32_t TextAt(const Game& g, std::string_view text) {
  const uint32_t at = g.Scratch();
  const size_t n = std::min<size_t>(text.size(), 98);
  std::copy_n(text.begin(), n, reinterpret_cast<char*>(g.base + at));
  g.base[at + n] = 0;
  return at;
}

std::string g_things_text, g_entities_text;  // for "debug things" and "debug entities"

std::array<std::vector<Thing>, 4> g_things;
std::array<Errand, kMaxPlayers> g_errands;

namespace {

constexpr uint32_t kIsEntityAttached = 0x82C9B688;  // to anything

bool Lives(const Game& g, uint32_t ped) { return ped && !g.Dead(ped); }
// Somebody or something to destroy that is destroyed: the host only has not taken it off the list yet.
bool Finished(const Game& g, const Thing& t) { return t.kind == kDestroy && t.entity && g.Dead(t.entity); }

// Off with it at the wheel: everybody goes after him, however far.
bool Drives(const Game& g, uint32_t ped) {
  const uint32_t in = ped ? g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
  return in && AsFloat(g.Call(kGetEntitySpeed, {in})) > 5.0f;
}

// Which of their team's places someone is in: one to be at, and one to get out of.
struct Here {
  uint32_t in = kNone, leaves = kNone;
};
std::array<Here, kMaxPlayers> g_here;
std::array<uint32_t, 4> g_listed{kNone, kNone, kNone, kNone};  // the rule of each team that g_things is of
// What they have without carrying it: some things do not go on a back.
std::array<uint32_t, kMaxPlayers> g_pockets;

// It is in their hand to look at, then; out of sight while they sit in something.
void ShowInHand(const Game& g, const Bot& bot, uint32_t thing) {
  constexpr uint32_t kAttachEntityToEntity = 0x82C9BBD0, kGetPedBoneIndex = 0x82D11268, kRightHand = 28422;
  const bool afoot = !g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (!g.Call(kIsEntityAttachedToEntity, {thing, bot.ped}))
    g.Call(kAttachEntityToEntity, {thing, bot.ped, g.Call(kGetPedBoneIndex, {bot.ped, kRightHand}), F(0.05f), 0, F(-0.12f), 0, 0, 0, 0, 0, 0, 0, 2, 1});
  g.Call(kSetEntityVisible, {thing, afoot && g.Call(kIsEntityAttachedToEntity, {thing, bot.ped}) ? 1u : 0u, 0});
}

void OutOfHand(const Game& g, uint32_t thing) {
  constexpr uint32_t kDetachEntity = 0x82CB26D0;
  if (g.Call(kIsEntityAttachedToAnyPed, {thing})) g.Call(kDetachEntity, {thing, 1, 1});
  g.Call(kSetEntityVisible, {thing, 1, 0});
}

std::vector<Thing> ThingsOf(const Mission& m, int team) {
  std::vector<Thing> all;
  const uint32_t rule = m.Rule(team);
  if (rule >= Mission::kRules) return all;
  for (size_t c = 0; c < std::size(kLists); c++) {
    const Lists& l = kLists[c];
    const uint32_t count = std::min(60u, m.Get(l.count));
    for (uint32_t i = 0; i < count; i++) {
      if (m.Get(l.rule + 5 * i + uint32_t(team)) != rule) continue;
      Thing t{Class(c), i, m.Get(l.kind + 5 * i + uint32_t(team)), {}, 0, 0};
      if (!t.kind) continue;
      const uint32_t file = InFile(t);
      if (t.what == Class::kPlace) {
        const Vec a = m.g.GlobalVec(file + 20), b = m.g.GlobalVec(file + 23);
        const bool box = (a.x || a.y) && (b.x || b.y);
        t.at = box ? (a + b) * 0.5f : m.g.GlobalVec(file + 2);
        t.radius = box ? 0.5f * std::max(Distance2D(a, b), m.g.GlobalFloat(file + 26)) : m.g.GlobalFloat(file + 15);
      } else {
        t.entity = m.Thing(m.Get(l.net + i));
        t.at = t.entity ? m.g.Coords(t.entity) : m.g.GlobalVec(file);
        if (!t.entity && t.kind == kDestroy && int(m.Get(l.respawns + i)) <= 0) continue;  // done
      }
      all.push_back(t);
    }
  }
  // What one of the game's own people runs away with: he is somebody to take out, though the job has no word for it.
  constexpr uint32_t kGetRelationshipBetweenPeds = 0x82D0DCB0, kLikes = 2, kPeopleNets = 13923;
  for (size_t i = 0, many = all.size(); i < many; i++) {
    const Thing t = all[i];
    if (t.what != Class::kObject || (t.kind != kDeliver && t.kind != kGet) || !t.entity || !m.g.Call(kIsEntityAttachedToAnyPed, {t.entity})) continue;
    const uint32_t holder = m.g.Call(kGetEntityAttachedTo, {t.entity});
    if (!Lives(m.g, holder) || PlayerBehind(m.g, holder) >= 0) continue;
    if (std::any_of(all.begin(), all.end(), [&](const Thing& other) { return other.entity == holder; })) continue;
    if (const uint32_t feels = m.g.Call(kGetRelationshipBetweenPeds, {holder, m.g.Call(kPlayerPedId, {})}); feels <= kLikes) continue;
    for (uint32_t p = 0; p < std::min(60u, m.Get(kLists[1].count)); p++)
      if (m.Thing(m.Get(kPeopleNets + p)) == holder) all.push_back({Class::kPerson, p, kDestroy, t.at, 0, holder});
  }
  return all;
}

// ---- where things are brought -------------------------------------------------------------------

}  // namespace

// The vehicle a team brings its things to at the rule it is at; 0 when it is a place.
uint32_t VehicleOfDrop(const Mission& m, int team) {
  constexpr uint32_t kIntoVehicle = 3;
  const uint32_t rule = m.Rule(team), b = m.TeamAt(team);
  if (rule >= Mission::kRules || m.g.Global(b + 2347 + rule) != kIntoVehicle) return 0;
  return m.Vehicle(std::min(29u, m.g.Global(b + 2365 + rule)));
}

Drop DropOf(const Mission& m, int team) {
  const uint32_t rule = m.Rule(team), b = m.TeamAt(team);
  if (rule >= Mission::kRules) return {};
  if (Drop house; HouseDrop(m, team, house)) return house;
  Drop d{m.g.GlobalVec(b + 2225 + 3 * rule), m.g.GlobalFloat(b + 2329 + rule), true};
  if (m.g.Global(b + 2347 + rule) == 1) {  // a box between two corners
    const Vec other = m.g.GlobalVec(b + 2277 + 3 * rule);
    d.radius = 0.5f * std::max(Distance2D(d.at, other), d.radius), d.at = (d.at + other) * 0.5f;
  } else if (const uint32_t vehicle = VehicleOfDrop(m, team)) {
    d.at = m.g.Coords(vehicle);
  }
  d.radius = std::clamp(d.radius, 2.5f, 400.0f);
  d.any = d.at.x || d.at.y;
  return d;
}

// ---- telling ------------------------------------------------------------------------------------

// Something is done: the event, and the points where a rule counts them (the host adds those for
// places and pictures of cars itself). The host does not mind who sends it, only for whom: whoever
// drives speaks for those who sit beside them.
bool Report(const Mission& m, uint32_t teller, uint32_t who, Reached what, uint32_t which, uint32_t now) {
  const Game& g = m.g;
  constexpr uint32_t kEventHere = 12168, kReached = 75, kPoints = 112;
  if (m.Get(kEventHere) >> who & 1) return false;  // the last one is still being looked at
  Bot& bot = g_match.bots[teller - 1];
  if (bot.arrival && now - bot.arrival < 2000) return false;
  const int team = g_match.side[who];
  const uint32_t rule = m.Rule(team), b = m.TeamAt(team);
  if (rule >= Mission::kRules) return false;
  if (what <= kPlace && CopsFirst(m, team, who)) return false;
  bot.arrival = now;
  const auto send = [&](std::initializer_list<uint32_t> event) {
    uint32_t i = 0;
    for (const uint32_t word : event) wr(g.base, g.Scratch() + 4 * i++, word);
    g.Call(kTriggerScriptEvent, {1, g.Scratch(), i, 1});
  };
  send({kReached, 0, what, who, which, rule});
  if (g.Global(b + 1646 + rule) && what != kPlace && what != kVehiclePhoto) send({kPoints, who, uint32_t(team), rule, Mission::Points(g.Global(b + 1628 + rule))});
  REXLOG_INFO("[online] {} (team {}, rule {}) has done {} with {}{}", who ? g_match.bots[who - 1].name : "the player", team, rule, int(what), which, who == teller ? "" : ", says " + bot.name);
  return true;
}

bool Done(const Mission& m, uint32_t player, Reached what, uint32_t which, uint32_t now) { return Report(m, player, player, what, which, now); }

bool Leads(const Mission& m, uint32_t player, uint32_t person) { return person < 64 && m.Slot(player, 97 + person / 32) >> (person % 32) & 1; }

namespace {

// ---- who does what ------------------------------------------------------------------------------

constexpr float kNearBy = 260.0f;

bool TakenBy(const Mission& m, uint32_t player, const Thing& t) {
  if (player && g_errands[player].on && g_errands[player].thing.Is(t)) return true;
  switch (t.what) {
    case Class::kPlace: return false;
    // Whom they lead has a bit in the slot; the field that names one goes on naming the last they had beside them.
    case Class::kPerson: return Leads(m, player, t.which) || m.Get(14501 + t.which) == player;
    case Class::kVehicle: return m.Slot(player, Mission::kVehicle) == t.which || m.Get(10274 + t.which) == player;
    // The first names the nearest one of theirs, however far: enough for a bag, but nobody has their hands on work by that.
    case Class::kObject: return (t.kind != kWork && m.Slot(player, 8) == t.which) || m.Slot(player, 24) == t.which || m.Get(12191 + t.which) == player || m.Get(12235 + t.which) == player;
  }
  return false;
}

}  // namespace

// Does a place want the whole team, or everybody? Then the host looks who is there.
bool AllOfThem(const Mission& m, int team, const Thing& t) { return m.g.Global(InFile(t) + 68 + uint32_t(team)) != 0; }

// Has one of the team mates got it, or is one of them after it?
bool SomebodyHas(const Mission& m, const Thing& t, uint32_t but) {
  if (t.what == Class::kVehicle) {
    if (const uint32_t who = DriverOf(t.which); who && who != but) return true;
    const int driver = t.entity ? PlayerBehind(m.g, m.g.Call(kGetPedInVehicleSeat, {t.entity, kNone})) : -1;
    if (driver > 0 && driver != int(but)) return true;
  }
  // Whoever comes for somebody in an aircraft waits beside it: those on the ground still have to bring them.
  const auto waits_up_there = [&](uint32_t p) {
    if (t.what != Class::kPerson || t.kind != kDeliver || Leads(m, p, t.which)) return false;
    const Bot& bot = g_match.bots[p - 1];
    const uint32_t in = bot.ped ? m.g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) : 0;
    return in && Flies(m.g, in) && AtTheControls(m.g, bot, in);
  };
  for (uint32_t p = 1; p <= g_match.bots.size(); p++)
    if (p != but && (t.what == Class::kVehicle ? g_errands[p].on && g_errands[p].thing.Is(t) : TakenBy(m, p, t) && !waits_up_there(p))) return true;
  return false;
}

namespace {

bool IsVehicleToDrive(const Mission& m, const Thing& t) {
  return t.what == Class::kVehicle && (t.kind == kDeliver || (t.kind == kGet && !NearIsEnough(m, t.which)));
}

}  // namespace

// Props out of sight that only stand for time: the script makes and takes them itself.
bool IsClock(const Mission& m, const Thing& t) {
  if (t.what != Class::kObject) return false;
  const uint32_t model = m.g.Global(InFile(t) + 15);
  if (model == 0x8AE084D2) return t.kind == kProtect;  // a bag of drugs: elsewhere it is what they came for
  if (model == 0x328D164D && t.kind == kDestroy) return m.Heist();  // in other jobs it stands there to be broken
  return model == 0x328D164D || model == 0xF046EA37;
}

// Is it the player's to do as well? Then it is done together with them.
bool Shared(const Thing& t) {
  const auto& theirs = g_things[size_t(g_match.side[0])];
  return std::any_of(theirs.begin(), theirs.end(), [&](const Thing& y) { return y.Is(t); });
}

// Is something of the same sort as another thing, so that somebody can take one instead of the other? A
// vehicle they only have to come near does not go for one they have to sit in.
static bool SameSort(const Mission& m, const Thing& a, const Thing& b) {
  return a.what == b.what && a.kind == b.kind && b.entity && !IsClock(m, b) && (a.what != Class::kVehicle || IsVehicleToDrive(m, a) == IsVehicleToDrive(m, b));
}

bool EnoughForAll(const Mission& m, int team, const Thing& t) {
  if (t.what != Class::kVehicle && t.what != Class::kObject) return false;
  const auto& all = g_things[size_t(team)];
  return std::count_if(all.begin(), all.end(), [&](const Thing& y) { return SameSort(m, t, y); }) > 1;
}

bool PlayersPart(const Mission& m, const Thing& t) {
  const Vec you = m.g.Coords(PedOf(m.g, 0));
  const Thing* part = nullptr;
  float least = 1e9f;
  for (const Thing& y : g_things[size_t(g_match.side[0])]) {
    if (!SameSort(m, t, y)) continue;
    const bool theirs = TakenBy(m, 0, y);
    if (!theirs && SomebodyHas(m, y)) continue;
    if (const float away = theirs ? -1.0f : Distance(y.at, you); away < least) least = away, part = &y;
  }
  return part && part->Is(t);
}

// Something another team has to do as well, that the player will do: not what they only look after, and
// of several of a kind the one.
bool YoursToDo(const Mission& m, const Thing& t) {
  const auto& yours = g_things[size_t(g_match.side[0])];
  const auto it = std::find_if(yours.begin(), yours.end(), [&](const Thing& y) { return y.Is(t); });
  if (it == yours.end() || it->kind == kProtect) return false;
  if (it->kind == kLeave || t.kind == kLeave) return it->kind == t.kind;
  if (t.what == Class::kPerson && t.kind == kDestroy) return false;  // a fight is everybody's
  if (t.what == Class::kPerson && t.kind == kDeliver && it->kind == kDeliver && !TakenBy(m, 0, t)) {
    // Somebody to bring: whoever is beside them. The player may be up in the air just then.
    const uint32_t you = PedOf(m.g, 0);
    return you && !m.g.Dead(you) && !m.g.Call(kGetVehiclePedIsIn, {you, 0}) && Distance(t.at, m.g.Coords(you)) < 80.0f;
  }
  return !EnoughForAll(m, g_match.side[0], *it) || PlayersPart(m, *it);
}

namespace {

bool Workable(const Mission& m, int team, const Thing& t, bool own) {
  if (IsClock(m, t)) return false;
  switch (t.what) {
    case Class::kPlace: return own ? t.kind == kGet && !AllOfThem(m, team, t) : t.kind == kGet || t.kind == kHold || t.kind == kLeave;
    case Class::kPerson: return t.kind == kGet || t.kind == kPhotograph || (!own && (t.kind == kDestroy || t.kind == kDeliver));
    case Class::kVehicle: return t.kind == kDeliver || t.kind == kGet || t.kind == kPhotograph || (t.kind == kDestroy && !own);
    case Class::kObject: return !UnderHook(m, t) && (t.kind == kDeliver || t.kind == kGet || t.kind == kWork || t.kind == kDestroy);
  }
  return false;
}

// The player's part waits for them, but not for ever: when they have not come nearer to a thing for three
// quarters of a minute, twice that in a fight and for work with the hands, one of the others does it. Somebody to bring
// is not left standing that long.
struct Patience {
  uint32_t rule = kNone, since = 0, stood_at = 0;  // stood_at: since when the player has been right beside it
  float least = 1e9f;
};
std::array<Patience, 60> g_patience, g_patience_people, g_patience_places;  // by the number of the object, the person or the place
bool WaitsInVain(const Mission& m, const Thing& t, const Vec& you, uint32_t now, bool own) {
  const bool brings = t.what == Class::kPerson && t.kind == kDeliver;
  const bool place = t.what == Class::kPlace && t.kind == kGet;
  if ((t.what != Class::kObject && !brings && !place) || t.kind == kDestroy || t.which >= g_patience.size() || TakenBy(m, 0, t)) return false;
  Patience& p = (brings ? g_patience_people : place ? g_patience_places : g_patience)[t.which];
  const uint32_t rule = m.Rule(g_match.side[0]);
  const float away = Distance(t.at, you);
  if (!p.since || p.rule != rule) p = {rule, now, 0, away};
  if (away >= 5.0f) p.stood_at = 0;
  else if (!p.stood_at) p.stood_at = now;
  // They are about to do it. What is only picked up takes nobody long.
  if (away < 5.0f && now - p.stood_at < (t.kind == kWork ? 40000u : 10000u)) p.since = now, p.least = away;
  if (away < p.least - 3.0f) p.least = away, p.since = now;
  const bool fight = !brings && int32_t(g_match.fight_until - now) > 0;
  if (place && !own) return now - p.since > 5000;  // the other team has its own way to the same place
  if (t.kind == kWork && TimePresses(m, now)) return now - p.since > 12000;  // better done by a mate than not at all
  return now - p.since > (t.kind == kWork ? 90000u : 25000u) * (fight ? 2 : 1);
}

// One vehicle for a whole team: somebody else drives. Is there a seat for them, and is it worth the way?
bool GetsIn(const Mission& m, uint32_t player, const Thing& t) {
  const Game& g = m.g;
  const uint32_t ped = g_match.bots[player - 1].ped;
  const int team = g_match.side[player];
  if (!t.entity) return true;  // to where it will be
  if (DriverOf(t.which) == player || g.Call(kIsPedInVehicle, {ped, t.entity, 0}) || FreeSeats(g, t.entity) == 0 || !MayRide(m, t.entity, team)) return false;
  return Aboard(m, t.which, team) >> team & 1 || (AsFloat(g.Call(kGetEntitySpeed, {t.entity})) < 3.0f && Distance(g.Coords(ped), t.at) < 60.0f);
}

// The next thing for someone, or none.
// Something in the air that has to go: for whoever flies, to fight or to shake off.
bool UpThere(const Game& g, const Thing& t) {
  return t.kind == kDestroy && t.entity && Flies(g, t.entity) && AsFloat(g.Call(kGetHeightAboveGround, {t.entity})) > 12.0f;
}

// A place they found no way to on foot, when there is another one that does as well: left alone for a while.
struct Shunned {
  Vec at;
  uint32_t until = 0;
};
std::array<Shunned, kMaxPlayers> g_shunned;

bool NoWayThere(const Mission& m, uint32_t player, Errand& e, uint32_t now) {
  constexpr uint32_t kPatience = 24000, kForAWhile = 240000;
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  const float away = Distance(at, e.thing.at);
  if (!e.closer_at || away < e.closest - 1.5f || g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || bot.doing == Doing::kFighting) e.closest = std::min(e.closest, away), e.closer_at = now;
  const bool none = bot.no_way_at && now - bot.no_way_at < 20000 && Distance(bot.no_way_to, e.thing.at) < 3.0f;  // the game has looked: up a cliff
  if ((away > 80.0f && !none) || now - e.closer_at < kPatience) return false;
  const int team = g_match.side[player];
  const auto& all = g_things[size_t(team)];
  if (std::none_of(all.begin(), all.end(), [&](const Thing& t) { return t.what == Class::kPlace && t.which != e.thing.which && t.kind == e.thing.kind && !Finished(g, t) && Distance(t.at, g_shunned[player].at) > 3.0f; })) return false;
  g_shunned[player] = {e.thing.at, now + kForAWhile};
  REXLOG_INFO("[online] {} finds no way to place {}, {:.0f} m from it, and tries another", bot.name, e.thing.which, away);
  return true;
}

// The same for the player's own team: where each team has to send somebody, another one's man there does not help.
bool MatesHave(const Mission& m, const Thing& t, uint32_t but) {
  if (t.what != Class::kPlace || t.kind != kGet) return SomebodyHas(m, t, but);
  for (uint32_t p = 1; p <= g_match.bots.size(); p++)
    if (p != but && g_match.side[p] == g_match.side[0] && TakenBy(m, p, t)) return true;
  return false;
}

// Whoever has taken this on from far away, while the one who asks has nothing to do and stands much nearer.
uint32_t FartherMate(const Mission& m, uint32_t player, const Thing& t, const Vec& at) {
  constexpr float kFar = 120.0f, kMuchNearer = 0.35f;
  const Game& g = m.g;
  uint32_t holder = 0;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    if (p == player || g_match.side[p] != g_match.side[player] || !g_errands[p].on || !g_errands[p].thing.Is(t)) continue;
    const uint32_t ped = g_match.bots[p - 1].ped, in = g.Call(kGetVehiclePedIsIn, {ped, 0});
    const float theirs = Distance(t.at, g.Coords(ped));
    if (holder || g_errands[p].carries || theirs < kFar || Distance(t.at, at) > kMuchNearer * theirs || (in && AsFloat(g.Call(kGetEntitySpeed, {in})) > 8.0f)) return 0;
    holder = p;
  }
  return holder;
}

bool Choose(const Mission& m, uint32_t player, const Vec& you, uint32_t now, Thing& out) {
  const Game& g = m.g;
  const int team = g_match.side[player], yours = g_match.side[0];
  const bool own = team == yours, leads = own && PlayerIdles(now);
  const Bot& bot = g_match.bots[player - 1];
  const uint32_t sits = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const bool wheel = sits && AtTheControls(g, bot, sits);
  // Whoever sits in an aircraft their team needs stays in it: nothing on the ground is for them, but a place to jump to.
  // A plane does not come down for one, either.
  const bool high = sits && Flies(g, sits) && AsFloat(g.Call(kGetHeightAboveGround, {sits})) > 12.0f;
  const bool aloft = high && (KeepsSeat(m, player) || g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {sits})}));
  std::vector<Thing> open;
  int players_part = -1;
  float nearest = 1e9f;
  // Nothing on the map but such a place, and the player does not go: the crew knows where the job is.
  const auto& all = g_things[size_t(team)];
  const bool only_hidden = leads && std::all_of(all.begin(), all.end(), [&](const Thing& t) { return HiddenPlace(m, t); });
  for (const Thing& t : all) {
    if (!Workable(m, team, t, own && !leads) || Finished(g, t)) continue;  // one that wants all of them as well: a mate who goes ahead shows the way
    if (own && t.what != Class::kPlace && !t.entity) continue;
    if (own && !only_hidden && HiddenPlace(m, t)) continue;             // the player finds these, or does not
    if (IsVehicleToDrive(m, t) && IsTrailer(g, t.entity)) continue;     // whoever drives the truck does it
    if (aloft && t.kind == kDestroy && !HasGuns(g.Call(kGetEntityModel, {sits}))) continue;  // it is for others to shoot that down: see AirAct
    if (aloft && t.entity != sits && !(wheel && UpThere(g, t)) && (t.what != Class::kPlace || (wheel && t.kind == kHold))) continue;
    open.push_back(t);
    if (!own || MatesHave(m, t, 0)) continue;
    float away = Distance(t.at, you);
    if (TakenBy(m, 0, t)) away = -1;
    if (away < nearest) nearest = away, players_part = int(open.size()) - 1;
  }
  if (own && players_part >= 0) {
    // Riding with a team mate at the wheel is their part, and the rest is for the others.
    const uint32_t rides = g.Call(kGetVehiclePedIsIn, {PedOf(g, 0), 0});
    // In whatever they ride: a place all of them have to go to is where that mate takes them.
    const bool driven = rides && PlayerBehind(g, g.Call(kGetPedInVehicleSeat, {rides, kNone})) > 0 &&
                        (open[size_t(players_part)].what == Class::kPlace || std::any_of(open.begin(), open.end(), [&](const Thing& t) { return t.entity == rides; }));
    if (driven || leads || WaitsInVain(m, open[size_t(players_part)], you, now, true)) players_part = -1;
  }
  // Whoever drives the others to a place goes there himself, though one of those behind him has it already.
  const auto takes_them = [&](const Thing& t) {
    if (!wheel || t.what != Class::kPlace || Flies(g, sits)) return false;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (p != player && g_errands[p].on && g_errands[p].thing.Is(t) && g.Call(kIsPedInVehicle, {g_match.bots[p - 1].ped, sits, 0})) return true;
    return false;
  };
  // Up in the air, with the others on their way to a place by road: there as well, once they are nearly there.
  const auto joins_them = [&](const Thing& t) {
    if (!high || !wheel || t.what != Class::kPlace) return false;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (p != player && g_errands[p].on && g_errands[p].thing.Is(t) && Distance2D(g.Coords(g_match.bots[p - 1].ped), t.at) < 1100.0f) return true;
    return false;
  };
  const Vec at = g.Coords(bot.ped);
  float least = 1e9f;
  bool found = false;
  uint32_t takes_over = 0;
  const bool sails = wheel && g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {sits})});
  for (size_t i = 0; i < open.size(); i++) {
    const Thing& t = open[i];
    const bool flees = t.what == Class::kPerson && t.kind == kDestroy && Drives(g, t.entity);
    // What they carry, and what they have begun for another team than the player's, they finish, though the player stands beside them.
    const bool carries = t.what == Class::kObject && t.entity && g.Call(kIsEntityAttachedToEntity, {t.entity, bot.ped});
    const bool begun = carries || (!own && g_errands[player].on && g_errands[player].thing.Is(t));
    // At the wheel and on the way to where all of them have to be: the player who comes up to the car wants to get in, not to go there alone.
    const bool drives_there = own && wheel && !high && t.what == Class::kPlace && Distance2D(at, t.at) > 60.0f && ((g_errands[player].on && g_errands[player].thing.Is(t)) || Distance(you, at) < 15.0f);
    if (int(i) == players_part && !flees && !carries && !drives_there) continue;
    if (own && t.what == Class::kObject && t.kind == kWork && PlayersReader(m, player, t.which)) continue;  // the other reader is for them, however long the player stands there
    if (t.what == Class::kObject && (t.kind == kDeliver || t.kind == kGet) && t.entity && g.Call(kIsEntityAttachedToAnyPed, {t.entity}) && !g.Call(kIsEntityAttachedToEntity, {t.entity, bot.ped})) continue;
    const bool photo = t.what == Class::kVehicle && t.kind == kPhotograph;  // these may be all over the town
    const bool home = t.what == Class::kVehicle && t.kind == kDeliver;      // all of them are needed
    const bool brings_you = wheel && t.what == Class::kPlace && g.Call(kIsPedInVehicle, {PedOf(g, 0), sits, 0});  // the player sits beside them
    if (own && !leads && Distance(t.at, you) > kNearBy && !photo && !home && !flees && !brings_you && !drives_there && !(sits && sits == t.entity)) continue;
    // Two places beside each other are one: whoever comes first has done it.
    if (own && t.what == Class::kPlace && players_part >= 0 && !drives_there && Distance(t.at, open[size_t(players_part)].at) < 60) continue;
    // A mate is on the way to fly or drive them all, and the player does nothing for it: they get in there without them.
    const bool boards = IsVehicleToDrive(m, t) && DriverOf(t.which) && PlayerIdles(now);
    // Away from somewhere: together with the player, but not when they stay, and nobody who is out goes back in for them.
    const bool gets_out = t.kind == kLeave && (PlayerIdles(now) || FromTheMiddle(at, t.at) > t.radius);
    // A place that wants people of every team has nothing the player could do for them: they go there and wait.
    const bool everybody = t.what == Class::kPlace && t.kind == kGet && g.Global(InFile(t) + 68 + uint32_t(team)) >= 2;
    // Nor does anybody who is nearly there turn round to fetch the player.
    const bool nearly_there = t.what == Class::kPlace && t.kind == kGet && Distance(t.at, at) < 0.5f * Distance(t.at, you);
    if (!own && YoursToDo(m, t) && !begun && !everybody && !boards && !gets_out && !nearly_there && !WaitsInVain(m, t, you, now, false)) continue;
    // Several vehicles: one for each. Only one: who drives it is settled elsewhere (ShareWheels), the others get in.
    bool all = t.what == Class::kPlace && (AllOfThem(m, team, t) || t.kind == kLeave);
    if (IsVehicleToDrive(m, t) && !EnoughForAll(m, team, t)) {
      if ((own && !boards) || !GetsIn(m, player, t)) continue;
      all = true;
    }
    // Two may go after the same one, but rather each after their own.
    const bool prey = t.what == Class::kPerson && t.kind == kDestroy, had = !all && (TakenBy(m, 0, t) || ((own ? MatesHave(m, t, player) : SomebodyHas(m, t, player)) && !takes_them(t)));
    const bool along = !own && t.what == Class::kPlace && t.kind == kGet;  // or with a mate, before they look for a way where there is none
    const uint32_t from = had && !prey && !along && t.kind != kLeave && !TakenBy(m, 0, t) && !joins_them(t) ? FartherMate(m, player, t, at) : 0;
    if (had && !from && !prey && !along && !joins_them(t)) continue;
    // Of the far ones they take what is farthest from the player; what they have to get away from comes last.
    float away = own && photo ? 20000.0f - Distance(t.at, you) : Distance(t.at, at);
    if (t.what == Class::kPlace && t.kind == kGet && t.radius > 40.0f) away = std::max(0.0f, away - t.radius);  // a whole valley: they may stand in it already
    if (carries) away = -1;  // on their back already
    if (t.kind == kLeave) away += 1e6f;
    if (had && !from) away += along ? 4000.0f : 60.0f;
    if (sails && prey && t.at.z > at.z + 12.0f && t.entity && g.Call(kGetVehiclePedIsIn, {t.entity, 0})) away += 2000.0f;  // in an aircraft: not from a boat
    if (int32_t(g_shunned[player].until - now) > 0 && Distance(t.at, g_shunned[player].at) < 3.0f) away += 5000.0f;
    if (away < least) least = away, out = t, found = true, takes_over = from;
  }
  if (takes_over) {
    REXLOG_INFO("[online] {} takes it over from {}, who is much farther from it", bot.name, g_match.bots[takes_over - 1].name);
    DropErrand(m, takes_over);
  }
  if (Testing() && !found && !open.empty()) {  // why does somebody stand about while there is work?
    static std::array<uint32_t, kMaxPlayers> told{};
    if (now - told[player] > 15000) {
      told[player] = now;
      const Thing& t = open.front();
      const uint32_t own_team = uint32_t(yours);
      REXLOG_INFO("[online] {} finds nothing to do: {} open, first {} {} kind {}, the player's part {}, yours {}, taken {} (at hand {} {}, by {} {}), had by a mate {}, in vain {}, presses {} (limit {} runs {} gone {})", bot.name, open.size(), int(t.what), t.which, int(t.kind), players_part, YoursToDo(m, t), TakenBy(m, 0, t),
                  int(m.Slot(0, 8)), int(m.Slot(0, 24)), t.what == Class::kObject ? int(m.Get(12191 + t.which)) : -9, t.what == Class::kObject ? int(m.Get(12235 + t.which)) : -9, SomebodyHas(m, t, player), WaitsInVain(m, t, you, now, own), TimePresses(m, now), m.Get(12886 + own_team), m.Get(12891 + 2 * own_team + 1), int32_t(now - m.Get(12891 + 2 * own_team)));
    }
  }
  return found || (own && FarTarget(m, player, you, now, out));
}

}  // namespace

// ---- doing it -----------------------------------------------------------------------------------

void Pose(const Game& g, Bot& bot, std::string_view scenario, const Vec& towards) {
  g.Call(kClearPedTasks, {bot.ped});
  g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(towards - g.Coords(bot.ped)))});
  g.Call(kTaskStartScenarioInPlace, {bot.ped, TextAt(g, scenario), 0, 1});
  bot.doing = Doing::kStopping;
}

bool AtTheControls(const Game& g, const Bot& bot, uint32_t vehicle) { return g.Call(kGetPedInVehicleSeat, {vehicle, kNone}) == bot.ped; }

// Is a place up in the air?
bool OverGround(const Game& g, const Vec& at) {
  if (at.z > 400) return true;
  return g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 3.0f), g.Scratch()}) && at.z - std::max(0.0f, AsFloat(rd(g.base, g.Scratch()))) > 22.0f;
}

// At the controls of a plane nobody needs any more, and the way goes on far from any runway: over the place,
// and out of the door like the others, after everybody else. True while they are at that.
bool LeavesPlane(const Mission& m, uint32_t player, uint32_t vehicle, const Vec& to, uint32_t now) {
  const Game& g = m.g;
  if (!g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {vehicle})}) || AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) < 90.0f || OverGround(g, to) || !FarFromRunway(to)) return false;
  for (uint32_t v = 0; v < std::min(30u, m.Get(kLists[2].count)); v++)
    for (int t = 0; m.Vehicle(v) == vehicle && t < m.Teams(); t++)
      if (const uint32_t rule = m.Get(kLists[2].rule + 5 * v + uint32_t(t)); !m.TeamDone(t) && rule < Mission::kRules && rule >= m.Rule(t)) return false;
  static std::array<uint32_t, kMaxPlayers> since{}, asked{};
  if (now - asked[player] > 5000) since[player] = now;
  asked[player] = now;
  bool others = false;
  for (uint32_t p = 0; p <= g_match.bots.size(); p++)
    if (const uint32_t ped = PedOf(g, p); p != player && ped && g.Call(kIsPedInVehicle, {ped, vehicle, 0})) others = true;
  if (Distance2D(g.Coords(vehicle), to) > 900.0f || (others && now - since[player] < 25000)) FlyTo(m, player, Vec{to.x, to.y, to.z + 450.0f}, 250.0f, false, now);
  else JumpTo(m, player, to, now);
  return true;
}

// On the way there; true when near enough. Passengers do not get out of a car that still drives, or whose
// driver takes them there.
bool Reach(const Mission& m, uint32_t player, const Vec& to, float within, uint32_t now) {
  struct Ride {
    uint32_t vehicle = 0, stands_since = 0, asked_at = 0;
  };
  static std::array<Ride, kMaxPlayers> rides;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const bool wheel = in && AtTheControls(g, bot, in), flies = in && Flies(g, in), own_car = InOwnCar(g, player);
  const auto climbs = [&] {
    // Rocks before every door: after a few tries they are out beside it.
    struct ShutIn {
      uint32_t vehicle = 0, since = 0, asked_at = 0;
    };
    static std::array<ShutIn, kMaxPlayers> s_shut_in{};
    constexpr uint32_t kGivesUp = 12000, kAtOnce = 16;
    ShutIn& shut = s_shut_in[player];
    if (shut.vehicle != in || now - shut.asked_at > 3000) shut = {in, now};
    shut.asked_at = now;
    const bool blocked = now - shut.since > kGivesUp && AsFloat(g.Call(kGetEntitySpeed, {in})) < 1.0f;
    if (bot.doing != Doing::kStopping || now - bot.tasked_at > 5000) {
      if (blocked) REXLOG_WARN("[online] {} HELPED out of the car, no door of it opens at {:.0f} {:.0f} {:.0f}", bot.name, at.x, at.y, at.z);
      g.Call(kTaskLeaveVehicle, {bot.ped, in, blocked ? kAtOnce : 0u}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
    return false;
  };
  // Not after somebody they have to bring aboard: for that it comes down again.
  const bool for_them = g_errands[player].on && g_errands[player].thing.what == Class::kPerson && g_errands[player].thing.kind == kDeliver;
  // Over the place, not as soon as they are in the air: whoever flies takes them there.
  static std::array<uint32_t, kMaxPlayers> aloft{}, aloft_seen{};
  if (!flies || now - aloft_seen[player] > 5000) aloft[player] = now;
  aloft_seen[player] = now;
  const auto over_it = [&] {
    if (now - aloft[player] > 150000) return true;
    return !LandsNear(g, in, to) && Distance2D(at, to) < std::min(600.0f, 100.0f + 1.8f * AsFloat(g.Call(kGetHeightAboveGround, {in})));
  };
  if (Jumps(player) || (flies && !wheel && !for_them && AsFloat(g.Call(kGetHeightAboveGround, {in})) > 60.0f && !OverGround(g, to) && over_it())) {
    if (JumpTo(m, player, to, now)) ForgetJump(player), bot.vehicle = 0, bot.lent = false;
    return false;
  }
  if (wheel && flies && LeavesPlane(m, player, in, to, now)) return false;
  if (wheel && !own_car && bot.vehicle != in) bot.vehicle = in, bot.vehicle_model = g.Call(kGetEntityModel, {in}), bot.lent = true, bot.doing = Doing::kNothing;
  if (in && !wheel) {
    Ride& r = rides[player];  // they have only just sat down, or did something else in it
    if (r.vehicle != in || now - r.asked_at > 1500) r.vehicle = in, r.stands_since = now;
    r.asked_at = now;
    if (AsFloat(g.Call(kGetEntitySpeed, {in})) > 2.0f || (flies && AsFloat(g.Call(kGetHeightAboveGround, {in})) > 4.0f)) {
      r.stands_since = now;
      return false;
    }
    if (RidesOn(g, player, in, to, now)) return false;
    const int driver = PlayerBehind(g, g.Call(kGetPedInVehicleSeat, {in, kNone}));
    // A mate drives there: nobody walks ahead because he waits at a gate.
    if (driver > 0 && Distance2D(at, to) > 25.0f && now - r.stands_since < 60000 && g_errands[driver].on && g_errands[driver].thing.what == Class::kPlace && Distance2D(g_errands[driver].thing.at, to) < 60.0f) return false;
    if (driver >= 0 && Distance2D(at, to) > 120.0f && ((driver > 0 && DriverOf(JobVehicle(m, in)) == uint32_t(driver)) || now - r.stands_since < (driver ? 12000u : 30000u))) return false;  // the player may only just have come back to that wheel
    return climbs();
  }
  // Brought to where it had to be, and the next thing is far off.
  if (wheel && flies && Distance2D(at, to) > 400.0f && AsFloat(g.Call(kGetEntitySpeed, {in})) < 2.0f && NoWayUpFrom(g, in)) return climbs();
  if (wheel && flies) {
    const Errand& own = g_errands[player];
    const bool place = own.on && own.thing.what == Class::kPlace && !OverGround(g, to) && !g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {in})});
    const Vec lands = place ? SetsDown(m, player, in, to) : to;
    if (!FlyTo(m, player, lands, std::max(8.0f, within), !OverGround(g, to), now)) {
      // Someone the others bring comes to the plane; to anything else they go themselves.
      const Errand& e = g_errands[player];
      const bool comes = !e.on || (e.thing.what == Class::kPerson && e.thing.kind == kDeliver);
      return WaitsFarOff(player) && !comes ? climbs() : false;
    }
    if (Distance2D(lands, to) > 80.0f) return climbs();                // it is outside
    return within > 7.0f || OverGround(g, to) || climbs();  // the last steps on foot
  }
  if (!in && TakesLift(m, player, to, now)) return false;
  if (Distance2D(at, to) < within && std::fabs(at.z - to.z) < std::max(3.5f, within * 0.6f)) return !own_car || climbs();
  // Upstairs, or behind what no car gets round: from here on foot.
  const bool upstairs = to.z - at.z > std::max(4.5f, within * 0.6f) && Distance2D(at, to) < (within < 7.0f ? 130.0f : 80.0f);
  if (wheel && (upstairs || (within < 7.0f && Distance2D(at, to) < 130.0f && bot.detour > 3)) && !g.Call(kIsThisModelABoat, {bot.vehicle_model})) return climbs();
  bot.slack = std::min(6.0f, 0.6f * within);
  GoTo(m, player, to, now);
  return false;
}

namespace {
// A vehicle somebody was put out of: nobody gets in until he is dead or gone, or he is up and away in it again.
struct KeptShut {
  uint32_t vehicle = 0, driver = 0, until = 0;
};
std::array<KeptShut, kMaxPlayers> g_shut;
}  // namespace

// Into a seat of it, the driver's or another; true when they sit in it.
bool Board(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t seat, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t sits = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (sits == vehicle) {
    if (bot.vehicle != vehicle) bot.vehicle = vehicle, bot.vehicle_model = g.Call(kGetEntityModel, {vehicle}), bot.lent = true, bot.doing = Doing::kNothing;
    bot.boarding_at = 0;
    return true;
  }
  if (InOwnCar(g, player)) {  // the car is left a few steps before it, not in it
    const Vec there = g.Coords(vehicle), here = g.Coords(bot.ped);
    const float away = Distance2D(there, here);
    Reach(m, player, away > 24.0f ? there + (here - there) * (24.0f / away) : here, 9.0f, now);
    return false;
  }
  if (sits) {
    if (!AtTheControls(g, bot, sits) && RidesOn(g, player, sits, g.Coords(vehicle), now)) return false;
    if (!AtTheControls(g, bot, sits) && (AsFloat(g.Call(kGetEntitySpeed, {sits})) > 2.0f || (Flies(g, sits) && AsFloat(g.Call(kGetHeightAboveGround, {sits})) > 4.0f))) return false;
    if (bot.doing != Doing::kStopping || now - bot.tasked_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, sits, 256}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    return false;
  }
  if (!bot.boarding_at && GetsDownTo(m, player, vehicle, now)) return false;
  if (Distance(g.Coords(bot.ped), g.Coords(vehicle)) > 14.0f && !bot.boarding_at) {
    Reach(m, player, g.Coords(vehicle), 12.0f, now);
    return false;
  }
  // The game's own way into a boat begins at its side, and nobody of it swims or wades there: up to that first.
  if (g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {vehicle})})) {
    struct Strokes {
      uint32_t vehicle = 0, since = 0, seen_at = 0;
      float least = 0;  // the nearest they have come, and when
      uint32_t nearer_at = 0, busy_until = 0;
      int tries = 0;
    };
    static std::array<Strokes, kMaxPlayers> s_strokes;
    Strokes& s = s_strokes[player];
    if (s.vehicle != vehicle || now - s.seen_at > 20000) s = {vehicle};
    s.seen_at = now;
    const Vec there = g.Coords(vehicle), here = g.Coords(bot.ped);
    const bool stands = bot.boarding_at && now - bot.boarding_at > 4500 && AsFloat(g.Call(kGetEntitySpeed, {bot.ped})) < 0.5f && std::fabs(here.z - there.z) < 3.0f;
    if (!s.since && (stands || g.Call(kIsPedSwimming, {bot.ped}))) s.since = std::max(now, 1u);
    if (const float left = Distance2D(there, here); s.since && now - s.since < (s.tries ? 40000u : 14000u) && left > 3.0f) {
      if (int32_t(now - s.busy_until) < 0) return bot.boarding_at = 0, false;
      if (!s.nearer_at || left < s.least - 0.8f) s.least = left, s.nearer_at = now;
      if (now - s.nearer_at > 2500) {
        // A jetty between them and the boat: up on it, and when there is nothing to climb, round its end.
        constexpr uint32_t kTaskClimb = 0x82D30118, kTaskJump = 0x82D2FDA0;
        const Vec way = (there - here) * (1.0f / std::max(1.0f, left));
        const int how = s.tries++ % 4;
        if (how == 0) REXLOG_INFO("[online] {} has something between them and the boat, {:.0f} m from it, and climbs over", bot.name, left);
        if (how < 3) {
          g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(way))});
          g.Call(how == 1 ? kTaskJump : kTaskClimb, {bot.ped, 1});
        } else {
          const float side = s.tries / 4 % 2 ? 9.0f : -9.0f;
          const Vec beside = here + Vec{-way.y * side, way.x * side, 0};
          g.Call(kTaskGoStraightToCoord, {bot.ped, F(beside.x), F(beside.y), F(beside.z), F(2.0f), kNone, F(40000.0f), F(0.3f)});
        }
        s.busy_until = now + (how < 3 ? 2200 : 4500), s.nearer_at = now, bot.doing = Doing::kNothing, bot.boarding_at = 0;
        return false;
      }
      if (bot.boarding_at || bot.doing != Doing::kElsewhere || now - bot.tasked_at > 3000) {
        g.Call(kRemovePedFromGroup, {bot.ped});
        g.Call(kTaskGoStraightToCoord, {bot.ped, F(there.x), F(there.y), F(there.z), F(2.0f), kNone, F(40000.0f), F(0.3f)});
        bot.doing = Doing::kElsewhere, bot.tasked_at = now;
      }
      bot.boarding_at = 0;
      return false;
    }
  }
  static std::array<uint32_t, kMaxPlayers> s_seats{};  // the seat each of them walks to
  uint32_t& walks_to = s_seats[player];
  if (bot.boarding_at && walks_to < 15 && seat < 15 && seat != walks_to && bot.doing == Doing::kElsewhere)
    if (const uint32_t there = g.Call(kGetPedInVehicleSeat, {vehicle, walks_to, 0}); there && there != bot.ped && PlayerBehind(g, there) >= 0) {
      g.Call(kClearPedTasks, {bot.ped});  // a mate was quicker: they would be pulled out of it
      bot.boarding_at = 0;
    }
  // Whoever is at the wheel is pulled out when that is the only door they get to: not the player, nor one of theirs.
  const uint32_t behind_wheel = g.Call(kGetPedInVehicleSeat, {vehicle, kNone, 0});
  const bool mates = behind_wheel && !g.Dead(behind_wheel) && PlayerBehind(g, behind_wheel) >= 0;
  const uint32_t how = mates ? 1 : 1 | 8;
  if (!bot.boarding_at) {
    walks_to = seat;
    g.Call(kTaskEnterVehicle, {bot.ped, vehicle, kNeverWarp, seat, F(2.0f), how, 0});
    bot.boarding_at = now, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  } else if (mates && now - bot.boarding_at > 20000 && Distance(g.Coords(bot.ped), g.Coords(vehicle)) < 6.0f && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 1.0f) {  // that door is all there is
    bot.boarding_at = 0;
    if (seat == kNone || (seat < 15 && !g.Call(kIsVehicleSeatFree, {vehicle, seat}))) return false;
    g.Call(kSetPedIntoVehicle, {bot.ped, vehicle, seat});
    REXLOG_WARN("[online] {} HELPED into seat {} beside {}, no door to it", bot.name, int(seat), PlayerBehind(g, behind_wheel) ? "a mate" : "the player");
  } else if ((now - bot.tasked_at > 15000 || (bot.doing != Doing::kElsewhere && now - bot.tasked_at > 1500)) && now - bot.boarding_at < 40000) {
    // Round it once more: the way to the door can be long, or a fight came between.
    if (Distance(g.Coords(bot.ped), g.Coords(vehicle)) > 25.0f) return bot.boarding_at = 0, false;  // it has gone on: after it
    constexpr uint32_t kDoorLockStatus = 0x82D50118;
    const uint32_t lock = g.Call(kDoorLockStatus, {vehicle});
    const Vec there = g.Coords(vehicle), here = g.Coords(bot.ped);
    REXLOG_INFO("[online] {} is not in vehicle {:X} after {} s, tries again: lock {}, seat {}, {:.1f} m from it, {:.1f} m lower, at the wheel {:X}", bot.name, vehicle, (now - bot.boarding_at) / 1000, lock, int(seat), Distance(there, here), there.z - here.z, behind_wheel);
    if (lock > 1 && std::none_of(g_shut.begin(), g_shut.end(), [&](const KeptShut& k) { return k.vehicle == vehicle; })) g.Call(kSetVehicleDoorsLocked, {vehicle, 1});  // whoever locked it is gone
    g.Call(kClearPedTasks, {bot.ped});
    walks_to = seat;
    g.Call(kTaskEnterVehicle, {bot.ped, vehicle, kNeverWarp, seat, F(2.0f), how, 0}), bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  } else if (now - bot.boarding_at > 45000 || (now - bot.boarding_at > 14000 && g.Call(kIsPedSwimming, {bot.ped}))) {  // out of the water many never find the way in
    bot.boarding_at = 0;
    if (Distance(g.Coords(bot.ped), g.Coords(vehicle)) > 25.0f) return false;
    if (seat != kNone && !g.Call(kIsVehicleSeatFree, {vehicle, seat})) seat = uint32_t(-2);
    if (seat == kNone && behind_wheel && g.Dead(behind_wheel)) {  // nobody is put where the one who drove it still sits
      const Vec out = g.Coords(vehicle) + Vec{0, 0, -4.0f};
      g.Call(kSetEntityCoords, {behind_wheel, F(out.x), F(out.y), F(out.z), 0, 0, 0, 1});
    }
    g.Call(kSetPedIntoVehicle, {bot.ped, vehicle, seat});  // no way to the door
    REXLOG_WARN("[online] {} HELPED into vehicle {:X}", bot.name, vehicle);
  }
  return false;
}

void GetOut(const Game& g, Bot& bot) {
  if (bot.vehicle) g.Call(kTaskLeaveVehicle, {bot.ped, bot.vehicle, 0});
  bot.vehicle = 0, bot.lent = false, bot.boarding_at = 0, bot.doing = Doing::kNothing;
}

namespace {

// Where a bag goes. Into a vehicle it is thrown from beside it: nobody gets to 2 m of the middle of a truck.
Drop ThrowInto(const Mission& m, int team) {
  Drop drop = DropOf(m, team);
  if (VehicleOfDrop(m, team)) drop.radius = std::max(drop.radius, 6.5f);
  return drop;
}

}  // namespace

// Out of what stands. Something may be in front of the door: then on a little, or back, and once more.
void ClimbsOut(const Game& g, uint32_t player, uint32_t in, uint32_t now) {
  struct Try {
    uint32_t vehicle = 0, at = 0, moves_until = 0;
    int many = 0;
  };
  static std::array<Try, kMaxPlayers> tries;
  constexpr uint32_t kForward = 23, kBackwards = 28, kWarpsOut = 16;
  Bot& bot = g_match.bots[player - 1];
  Try& t = tries[player];
  if (t.vehicle != in || now - t.at > 20000) t = {in, 0, 0, 0};
  if (int32_t(t.moves_until - now) > 0) return;
  if (t.at && now - t.at < 5000) return;
  const bool drives = AtTheControls(g, bot, in);
  t.at = now, bot.doing = Doing::kStopping, bot.tasked_at = now;
  if (++t.many > 9) {
    g.Call(kTaskLeaveVehicle, {bot.ped, in, kWarpsOut});
    REXLOG_WARN("[online] {} HELPED out of a vehicle whose doors are blocked", bot.name);
  } else if (t.many % 2 || !drives) {
    g.Call(kTaskLeaveVehicle, {bot.ped, in, 0});
  } else {
    REXLOG_INFO("[online] {} finds the door blocked and moves the vehicle on", bot.name);
    g.Call(kTaskVehicleTempAction, {bot.ped, in, t.many % 4 ? kForward : kBackwards, 1600});
    t.moves_until = now + 2600, t.at = now - 5000;
  }
}

namespace {

// A camera under the ceiling or high on a wall: no crate that stands on the floor. What they aim at is just before it.
bool Hangs(const Vec& at, const Vec& there) { return there.z - at.z > 1.2f && there.z - at.z < 8.0f && Distance2D(at, there) < 40.0f; }
Vec BeforeIt(const Vec& from, const Vec& there) { return there + (from - there) * (0.35f / std::max(0.35f, Distance(from, there))); }

// Something has to be broken: from a little way off, with rockets when bullets do not do it.
// What stands so that nobody sees it from close by, behind a crate or in the middle of a heap: some steps back, to a spot
// with an open line to it. True while they are on the way; `open` once they stand there.
bool StepsBack(const Game& g, uint32_t player, uint32_t thing, const Vec& at, const Vec& there, bool sees, bool& open, uint32_t now) {
  constexpr int kTurns = 16;
  constexpr float kFar[] = {12.0f, 16.0f, 9.5f, 20.0f, 7.5f, 26.0f};
  constexpr uint32_t kPlaces = kTurns * uint32_t(std::size(kFar)), kPatience = 6000, kWalks = 40000;
  struct Spot {
    uint32_t thing = 0, blind_since = 0, next = 0, since = 0, there = 0;  // there: since when they stand on it
    Vec at;
  };
  static std::array<Spot, kMaxPlayers> spots;
  Spot& s = spots[player];
  Bot& bot = g_match.bots[player - 1];
  if (s.thing != thing) s = {thing};
  if (sees && !s.since) return s.blind_since = 0, false;
  if (Distance(at, there) > 34.0f || g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return s.blind_since = 0, s.since = 0, false;
  if (!s.blind_since) s.blind_since = std::max(now, 1u);
  if (now - s.blind_since < kPatience) return false;
  const bool hangs = Hangs(at, there);
  // To its middle or over it; the last step may be hidden: a rocket does not mind.
  const auto line = [&](const Vec& from) {
    if (hangs) return LineFree(g, from + Vec{0, 0, 0.6f}, BeforeIt(from, there), thing);
    const Vec to = there + (from - there) * (1.3f / std::max(1.3f, Distance(from, there)));
    return LineFree(g, from + Vec{0, 0, 0.6f}, to + Vec{0, 0, 1.0f}, thing) || LineFree(g, from + Vec{0, 0, 0.6f}, there + Vec{0, 0, 1.8f}, thing);
  };
  if (!s.since) {
    const float first = std::atan2(at.y - there.y, at.x - there.x);
    for (int looks = 0; looks < 8 && s.next < kPlaces; looks++) {
      const uint32_t i = s.next++, turn = i % kTurns;
      const float angle = first + float((turn + 1) / 2) * (turn % 2 ? 0.3927f : -0.3927f), far = (hangs ? 0.4f : 1.0f) * kFar[i / kTurns];  // indoors there is no more room
      Vec by = there + Vec{std::cos(angle) * far, std::sin(angle) * far, 0};
      if (!g.Call(kGetGroundZ, {F(by.x), F(by.y), F(hangs ? at.z + 1.0f : std::max(at.z, there.z) + 3.0f), g.Scratch()})) continue;
      by.z = AsFloat(rd(g.base, g.Scratch())) + 1.0f;
      // Where people walk, not in a greenhouse or between two crates.
      if (Vec walked; !SafePlace(g, by, walked) || Distance2D(walked, by) > 3.0f) continue;
      else by = walked, by.z += 1.0f;
      if (std::fabs(by.z - there.z) > 6.0f || Distance2D(by, there) < (hangs ? 2.0f : 6.0f) || !line(by)) continue;
      s.at = by, s.since = std::max(now, 1u), bot.doing = Doing::kNothing;
      REXLOG_INFO("[online] {} steps back to {:.0f} {:.0f}, {:.0f} m from what they do not see", bot.name, by.x, by.y, far);
      break;
    }
    if (!s.since) {
      if (s.next < kPlaces) return false;
      REXLOG_INFO("[online] {} finds no spot to hit {:X} from", bot.name, thing);
      s.next = 0, s.blind_since = 0;
      return false;
    }
  }
  if (Distance2D(at, s.at) < 2.0f) {
    if (!s.there) s.there = std::max(now, 1u);
    if (now - s.there < 20000) return open = true, false;
    return s.since = s.there = 0, false;  // all they hit from here is something else
  }
  s.there = 0;
  if (sees && now - s.since > 2500 && Distance(at, there) > (hangs ? 2.0f : 6.0f) && line(at)) {  // from here it is as good
    s.at = at, s.there = std::max(now, 1u), bot.doing = Doing::kNothing;
    return open = true, false;
  }
  if (now - s.since > kWalks) return s.since = 0, false;  // not there, the next one
  if (bot.doing == Doing::kGoing && now - bot.tasked_at < 3500) return true;
  WalkTo(g, bot, s.at, now);
  bot.doing = Doing::kGoing, bot.tasked_at = now;
  return true;
}

void Wreck(const Mission& m, uint32_t player, Errand& e, uint32_t thing, uint32_t now) {
  constexpr uint32_t kRockets = 0xB1CA77B1, kInBursts = 0xC6EE6B4C, kTaskShootAtEntity = 0x82D5A4A0, kTaskShootAtCoord = 0x82D5A428;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped), there = g.Coords(thing);
  const float away = Distance(at, there);
  if (g.Dead(thing)) return;
  if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}); in && (in == thing || (away < 40.0f && !Flies(g, in)))) {  // not from inside
    static std::array<uint32_t, kMaxPlayers> stood{};
    if (stood[player] == in || AsFloat(g.Call(kGetEntitySpeed, {in})) < 2.0f || Halt(g, bot, now)) stood[player] = in, ClimbsOut(g, player, in, now);
    return;
  }
  bool sees = away < 65.0f && !g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) && g.Call(kHasEntityClearLosToEntity, {bot.ped, thing, 17});
  // The game asks for its foot, which may be in the ground: its middle does as well.
  const bool hangs = e.thing.what == Class::kObject && Hangs(at, there);
  const Vec middle = hangs ? BeforeIt(at, there) : there + Vec{0, 0, 1.0f};
  const bool foot = sees;
  if (!sees && away < 40.0f && away > (hangs ? 1.5f : 4.5f) && e.thing.what == Class::kObject && !g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) sees = LineFree(g, at + Vec{0, 0, 0.6f}, middle, thing);
  if (StepsBack(g, player, thing, at, there, sees, sees, now)) return void(e.work_since = 0);
  if (!sees && !(e.work_since && now - bot.tasked_at < 3500)) {
    e.work_since = 0;
    if (away > 40.0f || g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return void(Reach(m, player, there, 38.0f, now));
    return GoTo(m, player, there, now);
  }
  const bool jammed = Jammed(g, bot, e.work_since, now);
  // A rocket takes seconds to load: a new order in the middle of that, and it is never fired. What does not break for long
  // although they stand right before it is blown up for them.
  struct Vain {
    uint32_t thing = 0, since = 0, made_at = 0, lasts = 3500;
    int health = 0;
  };
  static std::array<Vain, kMaxPlayers> s_vain{};
  Vain& vain = s_vain[player];
  const int health = int(g.Call(kGetEntityHealth, {thing}));
  if (vain.thing != thing || health < vain.health - 150) vain = {thing, now, 0, vain.lasts, health};
  if (!e.work_since) vain.lasts = 3500;
  if (e.work_since && now - vain.since > 30000 && now - vain.made_at > 4000 && away > 13.0f && Distance(g.Coords(PedOf(g, 0)), there) > 14.0f) {
    constexpr uint32_t kAddOwnedExplosion = 0x82CB2820, kRocket = 4;
    if (!vain.made_at) REXLOG_WARN("[online] {} HELPED: nothing they fire breaks it from {:.0f} m, it is blown up for them", bot.name, away);
    vain.made_at = now;
    g.Call(kAddOwnedExplosion, {bot.ped, F(there.x), F(there.y), F(there.z), kRocket, F(1.0f), 1, 0, F(0.6f)});
  }
  if (e.work_since && now - bot.tasked_at < vain.lasts) return;
  if (!e.work_since) e.work_since = now;
  if (jammed) g.Call(kClearPedTasksImmediately, {bot.ped});
  for (int seat = -1; e.thing.what == Class::kVehicle && seat < 3; seat++) Provoke(g, bot, g.Call(kGetPedInVehicleSeat, {thing, uint32_t(seat), 0}));
  // A bus is long, and their own rocket kills them too. Where there is no room to step back they go nearer after a while.
  const float clear = e.thing.what == Class::kVehicle && now - e.work_since < 20000 ? 22.0f : 11.0f;
  const bool safe = Distance(g.Coords(PedOf(g, 0)), there) > 14.0f && away > clear;
  const bool rocket = safe && !hangs && now - e.work_since > (e.thing.what == Class::kVehicle ? 0u : 6000u);
  if (!safe && away <= clear && e.thing.what == Class::kVehicle) {  // back off first
    Vec back;
    if (SafePlace(g, there + (at - there) * (32.0f / std::max(1.0f, away)), back))
      g.Call(kTaskFollowNavMeshToCoord, {bot.ped, F(back.x), F(back.y), F(back.z), F(3.0f), 8000, F(1.0f), 0, F(40000.0f)});
    bot.tasked_at = now, bot.doing = Doing::kStopping;
    return;
  }
  if (rocket) g.Call(kGiveWeaponToPed, {bot.ped, kRockets, 10, 0, 1});
  const uint32_t with = rocket ? kRockets : bot.weapon, lasts = rocket ? 10000 : 4500;
  vain.lasts = lasts - 1000;
  g.Call(kSetCurrentPedWeapon, {bot.ped, with, 1});
  if (foot || e.thing.what != Class::kObject) g.Call(kTaskShootAtEntity, {bot.ped, thing, lasts, kInBursts});
  else if (hangs) g.Call(kTaskShootAtCoord, {bot.ped, F(there.x), F(there.y), F(there.z), lasts, kInBursts});
  else g.Call(kTaskShootAtCoord, {bot.ped, F(middle.x), F(middle.y), F(middle.z), lasts, kInBursts});
  bot.tasked_at = now, bot.doing = Doing::kStopping;
}

}  // namespace

// A stop at the end of the way; true when they stand.
bool Halt(const Game& g, Bot& bot, uint32_t now) {
  if (bot.doing != Doing::kStopping) {
    g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, 1, 3000});
    bot.doing = Doing::kStopping, bot.tasked_at = now;
  }
  return AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})) < 1.5f || now - bot.tasked_at > 4000;
}

namespace {

// For work with the hands, or beside somebody: out of what they drive when it is near. True when that is
// done, or when they still have to get there.
bool OnFoot(const Mission& m, uint32_t player, const Vec& near, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (!in || !AtTheControls(g, bot, in) || Flies(g, in) || InOwnCar(g, player) || Distance2D(g.Coords(in), near) > 40.0f) return true;
  if (bot.doing != Doing::kStopping || now - bot.tasked_at > 5000) g.Call(kTaskLeaveVehicle, {bot.ped, in, 0}), bot.doing = Doing::kStopping, bot.tasked_at = now;
  return false;
}

// For tests: whether somebody can be hurt by this one.
std::string Standing(const Game& g, const Bot& bot, uint32_t ped) {
  constexpr uint32_t kGetRelationshipBetweenPeds = 0x82D0DCB0, kGetPedRelationshipGroupHash = 0x82D0DD30;
  const uint32_t mine = g.Call(kGetPedRelationshipGroupHash, {bot.ped}), theirs = g.Call(kGetPedRelationshipGroupHash, {ped});
  return fmt::format("can be hurt {}, groups {:X} {:X}, he is {} to them, they {} to him, players {:X}", g.Call(0x82C9BEA8, {ped}), mine, theirs, g.Call(kGetRelationshipBetweenPeds, {bot.ped, ped}),
                     g.Call(kGetRelationshipBetweenPeds, {ped, bot.ped}), g.Call(kGetPedRelationshipGroupHash, {g.Call(kPlayerPedId, {})}));
}

void KeepShut(const Game& g, uint32_t player, uint32_t vehicle, uint32_t driver, uint32_t now) {
  constexpr uint32_t kLocked = 2;
  if (g_shut[player].vehicle != vehicle) REXLOG_INFO("[online] {} keeps the doors shut", g_match.bots[player - 1].name);
  g.Call(kSetVehicleDoorsLocked, {vehicle, kLocked});
  g_shut[player] = {vehicle, driver, now + 180000};
}

void OpenAgain(const Game& g, uint32_t player, uint32_t now) {
  constexpr uint32_t kOpen = 1;
  KeptShut& s = g_shut[player];
  if (!s.vehicle) return;
  const bool there = g.Exists(s.vehicle);
  if (there && int32_t(now - s.until) < 0 && g.Exists(s.driver) && !g.Dead(s.driver) && !g.Call(kGetVehiclePedIsIn, {s.driver, 0}) && Distance(g.Coords(s.driver), g.Coords(s.vehicle)) < 60.0f) return;
  if (there) g.Call(kSetVehicleDoorsLocked, {s.vehicle, kOpen});
  s = {};
}

// The one at its wheel is the next who has to go: to the door and out with him, before he knows of them
// and before the host is told, who then lets him drive on. True while they are at that.
bool PullsOutFirst(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  struct Try {
    uint32_t vehicle = 0, driver = 0, since = 0, out_at = 0, shot_at = 0;
    bool sees = false;
  };
  static std::array<Try, kMaxPlayers> tries;
  Try& t = tries[player];
  const bool beside = t.vehicle == vehicle && t.driver && !g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) && g.Exists(t.driver) && !g.Dead(t.driver) && !g.Call(kGetVehiclePedIsIn, {t.driver, 0}) &&
                      Distance(g.Coords(t.driver), g.Coords(bot.ped)) < 40.0f;
  // Out of it he lies beside it for a moment, then he is up, in again and away: he does not get that far.
  if (beside) {
    constexpr uint32_t kTaskShootAtEntity = 0x82D5A4A0, kTaskShootAtCoord = 0x82D5A428, kGetPedBoneCoords = 0x82D0FE88, kIsPedRagdoll = 0x82D0F2F8;
    constexpr uint32_t kShotgun = 0x1D073A89, kFullAuto = 0xC6EE6B4C, kChest = 24818;
    if (!t.out_at) {
      t.out_at = std::max(now, 1u);
      constexpr uint32_t kCannotEnterVehicles = 184;
      g.Call(kSetPedConfigFlag, {t.driver, kCannotEnterVehicles, 1});  // they stand in the door: he fights, or runs
      REXLOG_INFO("[online] {} has the driver out", bot.name);
    }
    if (now - t.out_at < 45000) {
      KeepShut(g, player, vehicle, t.driver, now);
      Provoke(g, bot, t.driver);
      const Vec there = g.Coords(t.driver), at = g.Coords(bot.ped);
      const bool sees = Distance(there, at) < 14.0f && g.Call(kHasEntityClearLosToEntity, {bot.ped, t.driver, 17});
      const bool lies = g.Call(kIsPedRagdoll, {t.driver});
      if (now - t.shot_at < (!sees || !t.sees ? 700u : 2300u)) return true;
      if (Testing()) {
        std::string tasks;
        for (uint32_t i = 0; i < 530; i++)
          if (g.Call(0x82D3D338, {bot.ped, i})) tasks += fmt::format(" {}", i);
        uint32_t held = 0;
        g.Call(0x82D57338, {bot.ped, g.Scratch(), 1}), held = rd(g.base, g.Scratch());
        REXLOG_INFO("[online] {} at the driver: {:.1f} m, sees {}, his health {}, lies {}, in {:X}, at {:.1f} {:.1f} {:.1f}, {}; own tasks{}, weapon {:X}, shoots {}", bot.name, Distance(there, at), sees,
                    g.Call(kGetEntityHealth, {t.driver}), g.Call(kIsPedRagdoll, {t.driver}), g.Call(kGetVehiclePedIsIn, {t.driver, 0}), there.x, there.y, there.z, Standing(g, bot, t.driver), tasks, held, g.Call(0x82D0C2C0, {bot.ped}));
      }
      t.shot_at = now, t.sees = sees, bot.boarding_at = 0, bot.doing = Doing::kFighting, bot.tasked_at = now;
      bot.weapon = kShotgun;
      LoadLive(g, bot, t.driver);
      Steady(g, bot, now + 2700);
      g.Call(kGiveWeaponToPed, {bot.ped, kShotgun, 60, 0, 1});
      g.Call(kSetCurrentPedWeapon, {bot.ped, kShotgun, 1});
      if (!sees) {  // round the vehicle that stands between them
        g.Call(kTaskFollowNavMeshToCoord, {bot.ped, F(there.x), F(there.y), F(there.z), F(3.0f), 6000, F(1.0f), 0, F(40000.0f)});
      } else if (lies) {  // aimed fire goes over somebody who lies there
        Vec chest = there;
        g.Call(kGetPedBoneCoords, {t.driver, kChest, F(0), F(0), F(0)}, &chest);
        g.Call(kTaskShootAtCoord, {bot.ped, F(chest.x), F(chest.y), F(chest.z), 2200, kFullAuto});
      } else {
        g.Call(kTaskShootAtEntity, {bot.ped, t.driver, 2200, kFullAuto});
      }
      return true;
    }
  }
  if (t.vehicle == vehicle && g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) == vehicle) {
    REXLOG_INFO("[online] {} has the driver's seat, he is out{}", bot.name, g.Dead(t.driver) ? " and dead" : "");
    if (t.driver && g.Exists(t.driver) && !g.Dead(t.driver) && !g.Call(kGetVehiclePedIsIn, {t.driver, 0})) KeepShut(g, player, vehicle, t.driver, now);
    t = {};
    return false;
  }
  const uint32_t driver = g.Call(kGetPedInVehicleSeat, {vehicle, kNone, 0});
  if (!driver || g.Dead(driver) || PlayerBehind(g, driver) >= 0 || Flies(g, vehicle) || AsFloat(g.Call(kGetEntitySpeed, {vehicle})) > 2.0f) return false;
  const uint32_t team = uint32_t(g_match.side[player]);
  bool to_go = false;
  for (uint32_t p = 0; p < std::min(60u, m.Get(kLists[1].count)) && !to_go; p++)
    to_go = m.Get(kLists[1].kind + 5 * p + team) == kDestroy && int(m.Get(kLists[1].rule + 5 * p + team)) >= int(m.Rule(int(team))) &&
            m.Get(kLists[1].rule + 5 * p + team) < Mission::kRules && m.Thing(m.Get(kLists[1].net + p)) == driver;
  if (!to_go) return false;
  if (Distance(g.Coords(vehicle), g.Coords(bot.ped)) > 40.0f) return Reach(m, player, g.Coords(vehicle), 12.0f, now), true;
  if (t.vehicle != vehicle) {
    t = {vehicle, driver, now, 0, 0, false};
    REXLOG_INFO("[online] {} goes to pull the driver out", bot.name);
  }
  if (now - t.since > 35000) return false;  // his door does not open: the loud way
  Board(m, player, vehicle, kNone, now);
  return true;
}

void VehicleErrand(const Mission& m, uint32_t player, Errand& e, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  const uint32_t v = e.thing.which, vehicle = m.Vehicle(v);
  if (!vehicle) {
    Reach(m, player, e.thing.at, 20, now);
    return;
  }
  const Vec at = g.Coords(vehicle);
  if (e.thing.kind == kDestroy) {
    if (!AirDestroy(m, player, vehicle, now)) Wreck(m, player, e, vehicle, now);
    return;
  }
  if ((e.thing.kind == kGet || e.thing.kind == kDeliver) && ComesToThem(g, player, vehicle, now)) return;
  if (e.thing.kind == kPhotograph) {
    // Nearer when something is in between: it has to be in the picture.
    if (!OnFoot(m, player, at, now) || !Reach(m, player, at, g.Call(kHasEntityClearLosToEntity, {bot.ped, vehicle, 17}) ? 14.0f : 4.0f, now)) return;
    if (!e.work_since) {
      e.work_since = now;
      Pose(g, bot, "WORLD_HUMAN_STAND_MOBILE", at);
    }
    if (now - e.work_since < 6000) return;
    e.told = e.told || Done(m, player, kVehiclePhoto, v, now);
    return;
  }
  // Near it is enough for some, with one of the game's own people at the wheel; for all of the crew that has to be there.
  if (!IsVehicleToDrive(m, e.thing)) {
    if (!e.told && PullsOutFirst(m, player, vehicle, now)) return;
    const float enough = float(std::min(1000u, g.Global(InFile(e.thing) + 32)));
    if (!Reach(m, player, at, std::max(3.0f, 0.8f * enough), now) || e.told) return;
    const uint32_t crew = Aboard(m, v, team);
    for (uint32_t p = 0; p <= g_match.bots.size(); p++)
      if (const uint32_t ped = PedOf(g, p); crew >> g_match.side[p] & 1 && !m.TeamDone(g_match.side[p]) && (!ped || Distance(g.Coords(ped), at) > enough)) return;
    e.told = Done(m, player, kVehicleTaken, v, now);
    return;
  }
  // One of several: at the wheel, and from there on see Drives. The only one: beside whoever drives.
  Thing now_there = e.thing;
  now_there.at = at, now_there.entity = vehicle;
  if (EnoughForAll(m, team, e.thing)) {
    if (SomebodyHas(m, now_there, player) || TakenBy(m, 0, now_there)) {
      if (bot.boarding_at && !g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) g.Call(kClearPedTasks, {bot.ped});  // they do not pull them out of it
      e.on = false;
    } else {
      Board(m, player, vehicle, kNone, now);
    }
    return;
  }
  if (!GetsIn(m, player, now_there)) {
    e.on = false;
    return;
  }
  if (Flies(g, vehicle) && AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) > 4.0f && Distance2D(at, g.Coords(bot.ped)) < 150.0f && !g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) {
    if (bot.doing != Doing::kStopping) g.Call(kClearPedTasks, {bot.ped}), bot.doing = Doing::kStopping, bot.tasked_at = now;  // it comes down to them
    bot.boarding_at = 0;
    return;
  }
  Board(m, player, vehicle, SeatToTake(m, vehicle, team, player), now);
}

// Something to do with the hands: to where it begins, and the rest is done there.
void HandErrand(const Mission& m, uint32_t player, Errand& e, uint32_t object, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t o = e.thing.which;
  if (e.work_since) {  // done, but the host has not heard it yet
    e.told = e.told || Done(m, player, kWorkDone, o, now);
    return;
  }
  const Vec at = g.Coords(object);
  const float reach = HandsReach(m, o);
  if (e.by_hand && Distance2D(g.Coords(bot.ped), at) > reach + 10.0f) {  // something has brought them away from it
    DropHands(m, player);
    e.by_hand = false;
  }
  if (!e.by_hand) {
    if (!LockInSight(m, player, o) && (!OnFoot(m, player, at, now) || !Reach(m, player, at, reach, now))) return;
    e.by_hand = true, bot.doing = Doing::kNothing;
  }
  if (!HandsOn(m, player, o, object, now)) return;
  e.told = true, e.work_since = std::max(now, 1u), bot.doing = Doing::kNothing;
}

void ObjectErrand(const Mission& m, uint32_t player, Errand& e, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t o = e.thing.which, object = m.Thing(m.Get(14014 + o));
  uint32_t& pocket = g_pockets[player];
  if (!object) {
    Reach(m, player, e.thing.at, 6, now);
    return;
  }
  if (e.thing.kind == kDestroy) {
    if (!AirDestroy(m, player, object, now)) Wreck(m, player, e, object, now);
    return;
  }
  if (e.thing.kind == kWork) return HandErrand(m, player, e, object, now);
  const Vec at = g.Coords(object);
  if (!g.Call(kIsEntityAttachedToEntity, {object, bot.ped}) && pocket != object) {
    if (g.Call(kIsEntityAttachedToAnyPed, {object})) {
      e.on = false;
      return;
    }
    if (!OnFoot(m, player, at, now) || !Reach(m, player, at, 2.0f, now)) return;
    if (!e.work_since) e.work_since = now;
    g.Call(kAttachPortablePickup, {object, bot.ped});
    m.Slot(player, 8, o), m.Slot(player, Mission::kObjectsHeld, 1);
    bot.cargo = int(o), bot.took_at = now;
    if (now - e.work_since > 3000 && !g.Call(kIsEntityAttachedToEntity, {object, bot.ped})) {
      // It does not go on the back, as in some rooms: in the pocket, then. The host only wants to be told.
      ShowInHand(g, bot, object);
      pocket = object;
      REXLOG_WARN("[online] {} HELPED: has object {} without carrying it", bot.name, o);
    }
    return;
  }
  m.Slot(player, 8, o), m.Slot(player, Mission::kObjectsHeld, 1);
  if (pocket == object) ShowInHand(g, bot, object);
  if (int(m.Get(kLists[3].respawns + o)) > 0) return;
  if (e.thing.kind == kGet) {
    if (!e.told) e.told = Done(m, player, kObjectTaken, o, now);
    return;
  }
  e.carries = true;
  const Drop drop = ThrowInto(m, g_match.side[player]);
  if (!drop.any || Distance2D(g.Coords(bot.ped), drop.at) > drop.radius * 0.9f) return;  // on the way, below
  if (!e.told && Done(m, player, kObjectHome, 1u << (o % 32), now)) {
    e.told = true;
    if (pocket == object) OutOfHand(g, object), pocket = 0;
    g.Call(kDetachPortablePickup, {object});
    bot.cargo = -1, m.Slot(player, Mission::kObjectsHeld, 0);
  }
}

// After someone who drives, in a car of their own: onto their tail, then out of the window with the
// gun that takes one hand; once the other car stands, on foot.
void HuntByCar(const Game& g, uint32_t player, uint32_t ped, float away, uint32_t now) {
  constexpr uint32_t kOneHanded = 0x13532244, kLeavesCar = 3, kShootsFromCar = 2;
  static std::array<uint32_t, kMaxPlayers> said{};
  Bot& bot = g_match.bots[player - 1];
  const uint32_t own = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}), theirs = g.Call(kGetVehiclePedIsIn, {ped, 0});
  LoadLive(g, bot, ped);
  const float speed = AsFloat(g.Call(kGetEntitySpeed, {theirs}));
  if (now - said[player] > 15000) {
    said[player] = now;
    REXLOG_INFO("[online] {} hunts from the car, {:.0f} m behind, theirs {:.0f} m/s, health {}, {}, {}", bot.name, away, speed, g.Call(kGetEntityHealth, {ped, 0}),
                g.Call(0x82D3D778, {bot.ped}) ? "shooting" : "not shooting", Standing(g, bot, ped));
  }
  if (speed < 2.0f && away < 40.0f) {
    if (bot.doing != Doing::kStopping || now - bot.tasked_at > 5000) g.Call(kTaskLeaveVehicle, {bot.ped, own, 256}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    return;
  }
  const bool close = away < (bot.doing == Doing::kFighting ? 70.0f : 35.0f);
  constexpr uint32_t kFullAuto = 0xC6EE6B4C, kIsShootingAsDriver = 0x82D3D778;
  static std::array<uint32_t, kMaxPlayers> shot_at{};
  if (close && bot.doing == Doing::kFighting && now - bot.tasked_at < 15000) {
    // Shooting from the wheel is a part of the driving, and only of one that has begun: not in the same frame.
    if (now - shot_at[player] < 600 || g.Call(kIsShootingAsDriver, {bot.ped})) return;
    shot_at[player] = now;
    g.Call(kTaskDriveBy, {bot.ped, ped, 0, F(0.0f), F(0.0f), F(0.35f), F(120.0f), 100, 1, kFullAuto});
  } else if (close) {
    if (bot.weapon != kOneHanded) bot.weapon = kOneHanded, g.Call(kGiveWeaponToPed, {bot.ped, kOneHanded, 600, 0, 1});
    g.Call(kSetCurrentPedWeapon, {bot.ped, kOneHanded, 1});
    g.Call(kSetPedCombatAttributes, {bot.ped, kLeavesCar, 0}), g.Call(kSetPedCombatAttributes, {bot.ped, kShootsFromCar, 1});
    g.Call(kSetDriverAbility, {bot.ped, F(1.0f)});
    // From behind there is only sheet metal to hit: beside the driver's window, and shooting on the way.
    constexpr uint32_t kBesideDriver = 10, kStyle = 4 | 8 | 16 | 32 | 256 | 512 | 1u << 18 | 1u << 19 | 1u << 21;
    g.Call(kTaskVehicleMission, {bot.ped, own, theirs, kBesideDriver, F(std::max(speed + 14.0f, 25.0f)), kStyle, F(3.0f), F(25.0f), 1});
    bot.doing = Doing::kFighting, bot.tasked_at = now, shot_at[player] = now;
  } else if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 5000) {
    // The game's own chase keeps its distance: 160 m behind for a minute. After it, and a good deal faster.
    constexpr uint32_t kFollow = 7, kStyle = 4 | 8 | 16 | 32 | 256 | 512 | 1u << 18 | 1u << 19 | 1u << 21;
    g.Call(kSetDriverAbility, {bot.ped, F(1.0f)});
    g.Call(kTaskVehicleMission, {bot.ped, own, theirs, kFollow, F(std::clamp(speed + 20.0f, 32.0f, 60.0f)), kStyle, F(6.0f), F(25.0f), 1});
    bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  }
}

// Someone who sits in a car that stands: to the window beside them, and in through it. The game's own
// fighting stands there and waits for a better view.
bool ThroughTheWindow(const Game& g, Bot& bot, uint32_t ped, const Vec& at, uint32_t now) {
  constexpr uint32_t kFullAuto = 0xC6EE6B4C;
  const uint32_t car = g.Call(kGetVehiclePedIsIn, {ped, 0});
  if (!car || g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || Distance(at, g.Coords(bot.ped)) > 45.0f || AsFloat(g.Call(kGetEntitySpeed, {car})) > 2.0f) return false;
  const float turn = AsFloat(g.Call(kGetEntityHeading, {car})) / 57.29578f;
  const Vec ahead{-std::sin(turn), std::cos(turn), 0}, left{-ahead.y, ahead.x, 0}, middle = g.Coords(car);
  const float side = (at - middle).x * left.x + (at - middle).y * left.y < -0.1f ? -1.0f : 1.0f;
  const Vec spot = at + left * (4.0f * side) + ahead * 2.5f;
  if (Distance2D(spot, g.Coords(bot.ped)) > 2.5f && now - bot.fought_since > 1500 && bot.doing != Doing::kFighting) {
    if (bot.doing != Doing::kGoing || now - bot.tasked_at > 3500) g.Call(kTaskGoStraightToCoord, {bot.ped, F(spot.x), F(spot.y), F(spot.z), F(3.0f), kNone, F(40000.0f), F(0.5f)}), bot.doing = Doing::kGoing, bot.tasked_at = now;
    if (!bot.push_until) bot.push_until = now + 9000;
    if (int32_t(now - bot.push_until) < 0) return true;
  }
  bot.push_until = 0;
  LoadLive(g, bot, ped);
  // By turns: at his head (the rest of him is behind the door), and the door open and out with him.
  struct Volleys {
    uint32_t ped = 0, many = 0;
  };
  static std::array<Volleys, kMaxPlayers> volleys;
  Volleys& v = volleys[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (v.ped != ped) v = {ped, 0};
  if (bot.doing == Doing::kFighting && now - bot.tasked_at < (v.many % 2 ? 2600u : 9000u)) return true;
  if (++v.many % 2) {
    constexpr uint32_t kTaskShootAtCoord = 0x82D5A428, kGetPedBoneCoords = 0x82D0FE88, kHead = 31086;
    Vec head = at;
    g.Call(kGetPedBoneCoords, {ped, kHead, F(0), F(0), F(0)}, &head);
    REXLOG_INFO("[online] {} shoots at the driver's head, {:.0f} m from it", bot.name, Distance(head, g.Coords(bot.ped)));
    g.Call(kTaskShootAtCoord, {bot.ped, F(head.x), F(head.y), F(head.z), 2500, kFullAuto});
  } else {
    constexpr uint32_t kDriver = kNone, kPullsOut = 1 | 8;
    REXLOG_INFO("[online] {} pulls the driver out", bot.name);
    g.Call(kTaskEnterVehicle, {bot.ped, car, kNeverWarp, kDriver, F(2.5f), kPullsOut, 0});
  }
  bot.doing = Doing::kFighting, bot.tasked_at = now;
  return true;
}

}  // namespace

// At the wheel, and somebody of the other side drives off with what they want: after him, and beside him. To drive to where
// he is means to brake for it, seventy metres behind him all the way.
bool HuntsDriver(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  constexpr uint32_t kGetEntityType = 0x82C9B4E8, kVehicle = 2;
  struct Held {
    uint32_t since = 0, seen_at = 0, until = 0;
  };
  static std::array<Held, kMaxPlayers> all;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (!g.Exists(vehicle) || g.Call(kGetEntityType, {vehicle}) != kVehicle || Flies(g, vehicle)) return false;
  const uint32_t driver = g.Call(kGetPedInVehicleSeat, {vehicle, kNone}), own = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (!driver || g.Dead(driver) || PlayerBehind(g, driver) >= 0 || !Drives(g, driver)) return false;
  if (!own || own == vehicle || !AtTheControls(g, bot, own) || !g.Call(kIsThisModelACar, {g.Call(kGetEntityModel, {own})})) return false;
  const float away = Distance(g.Coords(vehicle), g.Coords(own));
  if (away > 1500.0f) return false;
  Held& h = all[player];  // up against something: the way they drive elsewhere gets them off it
  if (now - h.seen_at > 3000 || AsFloat(g.Call(kGetEntitySpeed, {own})) > 2.0f) h.since = now;
  h.seen_at = now;
  if (now - h.since > 5000) h.until = now + 12000, h.since = now;
  if (int32_t(h.until - now) > 0) return false;
  if (away < 75.0f) Provoke(g, bot, driver);
  HuntByCar(g, player, driver, away, now);
  return true;
}

// ---- an ambush ----------------------------------------------------------------------------------

namespace {
struct Way {
  uint32_t vehicle = 0, since = 0, measured_at = 0, on_foot = 0;
  Vec was;
  bool comes = false;
};
std::array<Way, kMaxPlayers> g_ways;
}  // namespace

// Somebody drives what they want straight towards them: they let it come instead of meeting it, and all that goes with it,
// in the open road. True while it is on its way.
bool ComesToThem(const Game& g, uint32_t player, uint32_t vehicle, uint32_t now) {
  constexpr float kNear = 75.0f, kFar = 1200.0f;
  constexpr uint32_t kLongest = 90000, kEvery = 3000, kGetEntityType = 0x82C9B4E8, kVehicle = 2;
  Way& w = g_ways[player];
  Bot& bot = g_match.bots[player - 1];
  if (!g.Exists(vehicle) || g.Call(kGetEntityType, {vehicle}) != kVehicle) return w.on_foot = 0, false;
  const Vec at = g.Coords(vehicle), here = g.Coords(bot.ped);
  const uint32_t driver = g.Call(kGetPedInVehicleSeat, {vehicle, kNone}), in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const float away = Distance(at, here);
  if (!driver || g.Dead(driver) || PlayerBehind(g, driver) >= 0 || Flies(g, vehicle) || (in && Flies(g, in)) || away < kNear || away > kFar) return w.comes = false, w.on_foot = 0, false;
  if (w.vehicle != vehicle || now - w.measured_at > 3 * kEvery) w = {vehicle, now, now, 0, at, false};
  if (now - w.since > kLongest) return w.on_foot = 0, false;
  if (now - w.measured_at >= kEvery) {
    const bool comes = away < Distance(w.was, here) - 6.0f;  // by its own wheels, not theirs
    if (comes && !w.comes) REXLOG_INFO("[online] {} waits for vehicle {:X}, which comes their way, {:.0f} m", bot.name, vehicle, away);
    w.comes = comes, w.measured_at = now, w.was = at;
  }
  if (!w.comes) return w.on_foot = 0, false;
  // Out of the car they came in before it is there, so that they stand behind something.
  if (in && away < (g.Call(kIsPedInVehicle, {PedOf(g, 0), in, 0}) ? 170.0f : 350.0f) && AsFloat(g.Call(kGetEntitySpeed, {in})) < 2.0f) {
    w.on_foot = std::max(now, 1u);
    if (bot.doing != Doing::kStopping || now - bot.tasked_at > 5000) g.Call(kTaskLeaveVehicle, {bot.ped, in, 0}), bot.doing = Doing::kStopping, bot.tasked_at = now;
  } else if (in && AtTheControls(g, bot, in)) {
    if (bot.vehicle != in) bot.vehicle = in, bot.vehicle_model = g.Call(kGetEntityModel, {in});
    Halt(g, bot, now);
  } else if (!in) {
    w.on_foot = std::max(now, 1u);
    FightWithThem(g, bot, now, 110.0f);
  }
  return true;
}

// The same for one who has got out for it: not back into the car because the player still sits there.
bool AwaitsThem(const Game& g, uint32_t player, uint32_t now) {
  const Way& w = g_ways[player];
  return w.on_foot && now - w.on_foot < 20000 && ComesToThem(g, player, w.vehicle, now);
}

// After somebody who has to be stopped, however far he is and whatever he sits in.
void TakeOut(const Mission& m, uint32_t player, uint32_t ped, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(ped);
  if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}); Distance(at, g.Coords(bot.ped)) < (!in ? 45.0f : Flies(g, in) ? 260.0f : 75.0f)) Provoke(g, bot, ped);
  if (AirDestroy(m, player, ped, now) || BoatHunt(m, player, ped, now)) return;
  if (const float away = Distance(at, g.Coords(bot.ped)); InOwnCar(g, player) || away > 150) {
    // After someone who drives: from car to car.
    const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}), theirs = g.Call(kGetVehiclePedIsIn, {ped, 0});
    const bool from_car = away < 1500 && theirs && !Flies(g, theirs) && in && AtTheControls(g, bot, in) && g.Call(kIsThisModelACar, {g.Call(kGetEntityModel, {in})}) && (away < 260 || Drives(g, ped));
    if (from_car) return HuntByCar(g, player, ped, away, now);
    if (!Reach(m, player, at, 60, now)) return;
  }
  // Beside a driver who has stopped, and they are after somebody on foot over there: out, not a whole gunfight from the seat.
  struct Sat {
    uint32_t vehicle = 0, stands = 0, asked = 0;
  };
  static std::array<Sat, kMaxPlayers> sats;
  if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}); in && !AtTheControls(g, bot, in) && !Flies(g, in) && !g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {in})}) && !g.Call(kGetVehiclePedIsIn, {ped, 0})) {
    Sat& s = sats[player];
    if (s.vehicle != in || now - s.asked > 3000 || AsFloat(g.Call(kGetEntitySpeed, {in})) > 1.5f) s.vehicle = in, s.stands = now;
    s.asked = now;
    if (now - s.stands > 7000) {
      if (bot.doing != Doing::kStopping || now - bot.tasked_at > 5000) {
        REXLOG_INFO("[online] {} gets out to fight, {:.0f} m from the one they are after", bot.name, Distance(at, g.Coords(bot.ped)));
        g.Call(kTaskLeaveVehicle, {bot.ped, in, 0}), bot.doing = Doing::kStopping, bot.tasked_at = now;
      }
      return;
    }
  }
  if (ThroughTheWindow(g, bot, ped, at, now)) return;
  if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}); in && AtTheControls(g, bot, in) && !Flies(g, in) && !g.Call(kGetVehiclePedIsIn, {ped, 0}) && AsFloat(g.Call(kGetEntitySpeed, {in})) < 2.0f && Distance(at, g.Coords(bot.ped)) < 40.0f) {
    if (bot.doing != Doing::kStopping || now - bot.tasked_at > 5000) g.Call(kTaskLeaveVehicle, {bot.ped, in, 256}), bot.doing = Doing::kStopping, bot.tasked_at = now;  // he lies on the road
    KeepShut(g, player, in, ped, now);
    return;
  }
  Chase(g, player, ped, now);
}

namespace {

void PersonErrand(const Mission& m, uint32_t player, Errand& e, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t p = e.thing.which, ped = m.Thing(m.Get(13923 + p));
  if (!ped) {
    Reach(m, player, e.thing.at, 20, now);
    return;
  }
  const Vec at = g.Coords(ped);
  switch (e.thing.kind) {
    case kDestroy: return TakeOut(m, player, ped, now);
    case kPhotograph:
      if (!OnFoot(m, player, at, now) || !Reach(m, player, at, g.Call(kHasEntityClearLosToEntity, {bot.ped, ped, 17}) ? 14.0f : 4.0f, now)) return;
      if (!e.work_since) e.work_since = now, Pose(g, bot, "WORLD_HUMAN_STAND_MOBILE", at);
      if (now - e.work_since > 6000 && !e.told) e.told = Done(m, player, kPersonPhoto, p, now);
      return;
    case kGet:
      if (OnFoot(m, player, at, now) && Reach(m, player, at, 3.5f, now) && !e.told) e.told = Done(m, player, kPersonReached, p, now);
      return;
    default: e.told = e.told || Escorts(m, player, p, ped, DropOf(m, g_match.side[player]), now); return;
  }
}

void StartErrand(const Mission& m, uint32_t player, const Thing& t, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  Errand& e = g_errands[player];
  e = {};
  e.on = true, e.thing = t, e.rule = m.Rule(team), e.since = now;
  if (t.kind == kDeliver)
    if (const Drop drop = DropOf(m, team); drop.any) e.most += uint32_t(60.0f * Distance(t.at, drop.at));  // a millisecond a metre
  e.most += uint32_t(130.0f * Distance(g.Coords(bot.ped), t.at));  // the way there
  if (t.kind == kDestroy) e.most += 240000;                         // and they may drive off
  if (t.kind == kDestroy) e.most += uint32_t(60.0f * Distance(t.at, g.Coords(bot.ped)));
  bot.doing = Doing::kNothing, bot.boarding_at = 0, bot.detour = 0;
  if (g.Call(kIsPedGroupMember, {bot.ped, g.Call(kGetPlayerGroup, {0})})) g.Call(kRemovePedFromGroup, {bot.ped});  // not from their own, with someone they lead
  REXLOG_INFO("[online] {} (team {}) goes for {} {} kind {}", bot.name, team, int(t.what), t.which, t.kind);
}

}  // namespace

// The player is in their body now: what they had in the pocket goes on its back, for all to see.
void HandOver(const Mission& m, uint32_t player, uint32_t ped) {
  const Game& g = m.g;
  g_shunned[player] = {};
  const uint32_t pocket = std::exchange(g_pockets[player], 0);
  if (!pocket || !g.Exists(pocket)) return;
  OutOfHand(g, pocket);
  g.Call(kAttachPortablePickup, {pocket, ped});
  REXLOG_INFO("[online] the player has the bag now, on the back {}", g.Call(kIsEntityAttachedToEntity, {pocket, ped}));
}

void DropErrand(const Mission& m, uint32_t player) {
  DropHands(m, player);
  g_errands[player] = {};
  if (player > g_match.bots.size()) return;
  Bot& bot = g_match.bots[player - 1];
  if (uint32_t& pocket = g_pockets[player]; pocket && (!bot.ped || m.g.Dead(bot.ped))) {  // lies there again, for the next one
    if (m.g.Exists(pocket)) OutOfHand(m.g, pocket);
    pocket = 0;
  }
  bot.boarding_at = 0, bot.cargo = -1;
  if (bot.lent) bot.vehicle = 0, bot.lent = false;
  for (uint32_t word : {6u, 8u, 16u, 17u, 18u, 23u, 24u, 60u}) m.Slot(player, word, kNone);
  m.Slot(player, Mission::kVehiclesHeld, 0), m.Slot(player, Mission::kObjectsHeld, 0);
}

bool ListIsNew(const Mission& m, int team) { return g_listed[size_t(team)] == m.Rule(team); }

void ListErrands(const Mission& m) {
  for (int t = 0; t < m.Teams(); t++) g_listed[size_t(t)] = m.Rule(t);
  for (int t = 0; t < 4; t++) g_things[size_t(t)] = t < m.Teams() && !m.TeamDone(t) ? ThingsOf(m, t) : std::vector<Thing>{};
  if (!Testing()) return;
  if (static uint32_t turn = 0; turn++ % 16 == 0) {
    std::string all;
    for (size_t c = 1; c < 4; c++)
      for (uint32_t i = 0; i < std::min(60u, m.Get(kLists[c].count)); i++)
        if (const uint32_t e = m.Thing(m.Get(kLists[c].net + i))) all += fmt::format(" {}:{}={:X}", c, i, e);
    g_entities_text = all;
  }
  std::string& s = g_things_text;
  s = fmt::format("frame {} own {} host {} scene {} {} {} flags {:X}", g_match.frame, g_match.side[0], m.Get(10204), int(m.Get(6521)), int(m.Get(6522)), int(m.Get(6525)), m.Get(10205));
  for (int t = 0; t < m.Teams(); t++) {
    const Drop d = DropOf(m, t);
    const uint32_t r = m.Rule(t), b = m.TeamAt(t);
    s += fmt::format(" | team {} rule {} of {} drop {} {:.1f} {:.1f} {:.1f} {:.1f}", t, int(r), m.g.Global(b + 38), r < 17 ? m.g.Global(b + 2347 + r) : 0, d.at.x, d.at.y, d.at.z, d.radius);
    for (const Thing& th : g_things[size_t(t)])
      s += fmt::format(" ; {} {} {} {} {:.1f} {:.1f} {:.1f} {:.1f} {:X}", int(th.what), th.which, th.kind, th.entity, th.at.x, th.at.y, th.at.z, th.radius,
                       th.what == Class::kPlace ? m.g.Global(InFile(th) + 68 + uint32_t(t)) : th.what == Class::kObject ? m.g.Global(InFile(th) + 41) : th.what == Class::kPerson ? m.Get(14501 + th.which) : m.Get(10274 + th.which));
  }
}

// Has a team anything to do that these people can do?
bool HasErrands(const Mission& m, int team) {
  const auto& all = g_things[size_t(team)];
  return std::any_of(all.begin(), all.end(), [&](const Thing& t) { return Workable(m, team, t, false) && !YoursToDo(m, t); });
}

// A rule with nothing in it that anybody does: something to look after, time that has to pass, a scene.
bool NothingToDo(const Mission& m, int team) {
  const auto& all = g_things[size_t(team)];
  return std::all_of(all.begin(), all.end(), [&](const Thing& t) { return (t.kind == kProtect || IsClock(m, t)) && !Shared(t); });
}

// Does a team have something to do together with the player?
bool WaitsForPlayer(const Mission& m, int team) {
  const auto& all = g_things[size_t(team)];
  return WheelWaits(m, team) || std::any_of(all.begin(), all.end(), [&](const Thing& t) { return !IsClock(m, t) && t.kind != kProtect && YoursToDo(m, t); });
}

// The rule another team has to be at for something the player's team has to do with them: a place for
// everybody, a vehicle for all. kNone when there is none.
uint32_t WantedAt(const Mission& m, int team) {
  uint32_t first = kNone;
  const int own = g_match.side[0];
  for (const Thing& t : g_things[size_t(own)]) {
    const bool place = t.what == Class::kPlace && m.g.Global(InFile(t) + 68 + uint32_t(own)) == 2;
    const bool vehicle = t.what == Class::kVehicle && (t.kind == kGet || t.kind == kDeliver) && WantsAll(m, t.which) && InMask(m, t.which, team);
    if (!place && !vehicle) continue;
    const uint32_t rule = m.Get(kLists[size_t(t.what)].rule + 5 * t.which + uint32_t(team));
    if (rule < Mission::kRules && rule > m.Rule(team)) first = std::min(first, rule);
  }
  return first;
}

// Of the people the player's team has to bring somewhere, those who are not in a vehicle yet.
int StillToBoard(const Mission& m, uint32_t vehicle, const Vec& near, bool& there) {
  int many = 0;
  there = false;
  for (const Thing& t : g_things[size_t(g_match.side[0])])
    if (t.what == Class::kPerson && (t.kind == kDeliver || t.kind == kGet) && t.entity && !m.g.Dead(t.entity) &&
        !m.g.Call(kIsPedInVehicle, {t.entity, vehicle, 0}))
      many++, there |= Distance(t.at, near) < 15;
  return many;
}

// At the wheel of something their team still has to do with, or on its way with the rest of them.
bool KeepsSeat(const Mission& m, uint32_t player) {
  const Game& g = m.g;
  const uint32_t ped = g_match.bots[player - 1].ped, sits = g.Call(kGetVehiclePedIsIn, {ped, 0});
  if (!sits) return false;
  const int team = g_match.side[player];
  if (team == g_match.side[0] && g.Call(kGetPedInVehicleSeat, {sits, kNone}) != ped && !PlayerIdles(g.Call(kGetNetworkTime, {}))) return false;
  for (uint32_t v = 0; v < std::min(30u, m.Get(kLists[2].count)); v++) {
    if (m.Vehicle(v) != sits) continue;
    const uint32_t rule = m.Get(kLists[2].rule + 5 * v + uint32_t(team));
    return rule < Mission::kRules && rule >= m.Rule(team);
  }
  return false;
}

// Where a team has to be next: at something they have to take first, where they bring what they have, at a place, with someone to deal
// with. For whoever drives them there.
// Does one of the players carry what this team has to bring?
bool InHands(const Mission& m, int team) {
  const Game& g = m.g;
  const auto& all = g_things[size_t(team)];
  return std::any_of(all.begin(), all.end(), [&](const Thing& t) {
    if (t.what != Class::kObject || t.kind != kDeliver || !t.entity) return false;
    for (uint32_t p = 0; p <= g_match.bots.size(); p++)
      if (const uint32_t ped = PedOf(g, p); ped && (g_pockets[p] == t.entity || g.Call(kIsEntityAttachedToEntity, {t.entity, ped}))) return true;
    return false;
  });
}

Goal GoalFor(const Mission& m, int team) {
  const Game& g = m.g;
  if (m.TeamDone(team)) return {};
  const auto& all = g_things[size_t(team)];
  const Drop drop = DropOf(m, team);
  const auto home = [&](const Thing& t) { return drop.any && Distance2D(t.at, drop.at) < drop.radius; };
  const bool carries = InHands(m, team);  // not what an enemy still has on him
  const Goal none;
  Goal fetch;
  float least = 1e9f;
  const Vec you = g.Coords(PedOf(g, 0));
  bool brings = all.empty();
  for (const Thing& t : all) {
    if (t.kind != kDeliver) continue;
    brings = true;
    if (!t.entity || home(t)) continue;
    // What nobody has yet lies on the way there.
    bool lies = false;
    if (t.what == Class::kPerson) lies = !g.Dead(t.entity) && !g.Call(kGetVehiclePedIsIn, {t.entity, 0});
    if (t.what == Class::kObject) lies = !carries && !IsClock(m, t) && !(UnderHook(m, t) && g.Call(kIsEntityAttached, {t.entity}));
    if (t.what == Class::kVehicle) lies = !Lives(g, g.Call(kGetPedInVehicleSeat, {t.entity, kNone})) && !g.Call(kIsEntityAttached, {t.entity});
    if (const float away = Distance(t.at, you); lies && away < least) least = away, fetch = {t.at, 12.0f, kGet, t.entity};
  }
  if (fetch) return fetch;
  if (drop.any && brings) return {drop.at, drop.radius, kDeliver, VehicleOfDrop(m, team)};
  for (const bool hidden : {false, true})
    for (const Thing& t : all)
      if (t.what == Class::kPlace && (t.kind == kGet || t.kind == kHold) && HiddenPlace(m, t) == hidden) return {t.at, std::max(2.0f, t.radius), t.kind, 0};
  for (const Thing& t : all)
    if (t.kind == kDestroy && t.entity && !IsClock(m, t) && !Finished(g, t)) return {t.at, 60.0f, kDestroy, t.entity};
  for (const uint32_t kind : {uint32_t(kPhotograph), uint32_t(kGet), uint32_t(kWork), uint32_t(kCrowd)})
    for (const Thing& t : all)
      if (t.kind == kind && t.what != Class::kPlace && t.entity && !IsClock(m, t)) return {t.at, kind == kPhotograph ? 9.0f : 12.0f, kind, t.entity};
  return none;
}

// Only away from somewhere, and nothing else to do.
bool LeavesArea(const Mission& m, int team, Vec& from, float& radius) {
  if (m.TeamDone(team)) return false;
  for (const Thing& t : g_things[size_t(team)])
    if (t.what == Class::kPlace && t.kind == kLeave) return from = t.at, radius = t.radius, true;
  return false;
}

bool GoalOf(const Mission& m, int team, Vec& at, float& radius) {
  const Goal goal = GoalFor(m, team);
  if (goal) at = goal.at, radius = goal.radius;
  return bool(goal);
}

// On the way with something that takes its time: a flight, a drive across the map.
bool StillOnTheWay(const Mission& m, int team) {
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    if (g_match.side[p] != team || !g_match.bots[p - 1].ped) continue;
    const uint32_t ped = g_match.bots[p - 1].ped, in = m.g.Call(kGetVehiclePedIsIn, {ped, 0});
    if (Jumps(p) || (in && Flies(m.g, in))) return true;
    const Errand& e = g_errands[p];
    const uint32_t v = in && AtTheControls(m.g, g_match.bots[p - 1], in) ? JobVehicle(m, in) : kNone;
    const bool brings = (e.on && e.thing.kind == kDeliver) || (v != kNone && m.VehicleKind(v, team) == kDeliver);
    if (!e.on && !brings) continue;
    // It is on its way until it is home.
    const Drop drop = brings ? DropOf(m, team) : Drop{};
    if (Distance2D(m.g.Coords(ped), drop.any ? drop.at : e.thing.at) > std::max(120.0f, drop.radius)) return true;
  }
  return false;
}

bool After(uint32_t player, uint32_t ped) { return player && ped && g_errands[player].on && g_errands[player].thing.kind == kDestroy && g_errands[player].thing.entity == ped; }
bool AtWork(uint32_t player) { return player && g_errands[player].on && g_errands[player].by_hand && !g_errands[player].told; }
bool WorksByHand(const Mission&, int team) {
  for (uint32_t p = 1; p <= g_match.bots.size(); p++)
    if (g_match.side[p] == team && AtWork(p)) return true;
  return false;
}

// Is there a place on the ground for them that the player has left the aircraft for as well?
bool JumpsAfter(const Mission& m, uint32_t player, Vec& at) {
  const int team = g_match.side[player];
  for (const Thing& t : g_things[size_t(g_match.side[0])]) {
    if (t.what != Class::kPlace || t.kind != kGet || OverGround(m.g, t.at)) continue;
    const auto& theirs = g_things[size_t(team)];
    if (team != g_match.side[0] && std::none_of(theirs.begin(), theirs.end(), [&](const Thing& y) { return y.Is(t); })) continue;
    const float turn = 1.7f * float(player);
    at = t.at + Vec{std::cos(turn) * 6.0f, std::sin(turn) * 6.0f, 0};
    return true;
  }
  return LandsBy(m, player, at);
}

bool OnErrand(uint32_t player) { return g_errands[player].on && !g_errands[player].carries; }
uint32_t VehicleOfErrand(uint32_t player) { return g_errands[player].on && g_errands[player].thing.what == Class::kVehicle && g_errands[player].thing.kind != kDestroy ? g_errands[player].thing.which : kNone; }

namespace {

// Those who do not get a seat, or do not get there: since when they are missing in what the player sits in.
struct Counted {
  uint32_t vehicle = kNone, since = 0;
  float nearest = 1e9f;  // while they come nearer nobody gives them up
  bool said = false;
};
std::array<Counted, kMaxPlayers> g_counted;
std::array<std::array<Counted, 2>, kMaxPlayers> g_late;  // the same for places: one to be in, one to be out of

// A vehicle of theirs that they only have to be near, and are.
uint32_t NearOne(const Mission& m, uint32_t player, const Vec& at) {
  for (const Thing& t : g_things[size_t(g_match.side[player])])
    if (t.what == Class::kVehicle && t.kind == kGet && t.entity && NearIsEnough(m, t.which) && Distance(at, t.at) < float(m.g.Global(InFile(t) + 32))) return t.which;
  return kNone;
}

}  // namespace

// In what someone does for the job, instead of what the player does.
void ErrandSlot(const Mission& m, uint32_t player) {
  const Game& g = m.g;
  const Errand& e = g_errands[player];
  const Bot& bot = g_match.bots[player - 1];
  if (g_match.side[player] != g_match.side[0]) {
    const Here& here = g_here[player];
    m.Slot(player, 3, here.in), m.Slot(player, 4, here.in), m.Slot(player, 5, here.leaves);
    // Where the player's rule wants everybody, they count when they are there too, or have left it too. Who has
    // not come any nearer for three quarters of a minute counts all the same; that is not true, and the log says so.
    const uint32_t time = g.Call(kGetNetworkTime, {});
    for (uint32_t word : {4u, 5u}) {
      Counted& l = g_late[player][word - 4];
      const uint32_t place = m.Slot(0, word);
      if (place >= 60 || g.Global(kLists[0].file + kLists[0].stride * place + 68 + uint32_t(g_match.side[0])) != 2) {
        l = {};
        continue;
      }
      const auto& yours = g_things[size_t(g_match.side[0])];
      const auto it = std::find_if(yours.begin(), yours.end(), [&](const Thing& t) { return t.what == Class::kPlace && t.which == place; });
      const float away = it == yours.end() ? 0.0f : bot.ped ? Distance(g.Coords(bot.ped), it->at) : 1e9f;
      const bool there = it == yours.end() || away < std::max(2.0f, it->radius) + 3.0f;
      if (l.vehicle != place) l = {place, time};
      if (away < l.nearest - 5.0f) l.nearest = away, l.since = time;
      if (!there && time - l.since < 45000) continue;
      if (!there && !l.said) REXLOG_WARN("[online] {} HELPED: counts as in place {} without being there", bot.name, place);
      l.said |= !there;
      m.Slot(player, word, place);
    }
  }
  // What they really sit in, for the script counts who is aboard. Only who finds no seat any more, or has not
  // come any nearer for two minutes, is counted with the player; that is not true, and the log says so.
  const uint32_t yours = m.Slot(0, Mission::kVehicle), now = g.Call(kGetNetworkTime, {});
  uint32_t v = bot.ped ? JobVehicleWith(m, bot.ped) : kNone;
  if (v == kNone && bot.ped) v = NearOne(m, player, g.Coords(bot.ped));
  Counted& c = g_counted[player];
  if (yours >= 30 || v != kNone || c.vehicle != yours) c = {yours, now};
  if (v == kNone && yours < 30 && WantsAll(m, yours) && InMask(m, yours, g_match.side[player])) {
    const uint32_t vehicle = m.Vehicle(yours);
    if (const float away = vehicle && bot.ped ? Distance(g.Coords(vehicle), g.Coords(bot.ped)) : 0.0f; away < c.nearest - 8.0f) c.nearest = away, c.since = now;
    const bool full = vehicle && FreeSeats(g, vehicle) == 0 && g.Call(kGetPedInVehicleSeat, {vehicle, kNone});
    // With a bike for each of them, theirs is not the player's: they come as soon as the fight on the way is over.
    const auto stands_free = [&](const Thing& t) {
      return t.what == Class::kVehicle && t.kind == kGet && t.which != yours && t.entity && g.Exists(t.entity) && !g.Dead(t.entity) && !g.Call(kGetPedInVehicleSeat, {t.entity, kNone});
    };
    const auto& all = g_things[size_t(g_match.side[0])];
    const bool other = std::any_of(all.begin(), all.end(), stands_free);
    if ((full && !other) || now - c.since > (other ? 300000u : 120000u)) {
      v = yours;
      // With a seat free they are put into it where nobody looks: the rest of the job needs them there.
      const Vec here = bot.ped ? g.Coords(bot.ped) : Vec{};
      const bool seated = !full && vehicle && bot.ped && !bot.lifeless && !g.Dead(bot.ped) && FreeSeats(g, vehicle) > 0 && Unseen(g, bot.ped);
      const float away = seated ? Distance(g.Coords(vehicle), here) : 0.0f;
      if (seated) {
        g.Call(kClearPedTasksImmediately, {bot.ped});
        g.Call(kSetPedIntoVehicle, {bot.ped, vehicle, SeatToTake(m, vehicle, g_match.side[player], player)});
        REXLOG_WARN("[online] {} HELPED aboard of vehicle {}, was {:.0f} m away", bot.name, yours, away);
        c = {yours, now};
      } else {
        if (!c.said) REXLOG_WARN("[online] {} HELPED: counts as aboard of vehicle {}, {}", bot.name, yours, full ? "which is full" : "without getting there");
        c.said = true;
      }
    }
  }
  m.Slot(player, Mission::kVehicle, v);
  if (e.on && e.thing.what == Class::kPlace) m.Slot(player, 3, e.told ? e.thing.which : g_here[player].in);
}

// Something of the job's own to do; false when there is nothing for them.
// One mate is still miles from a place they set out for, and this one has come down right beside it since: theirs.
static bool TakesOverPlace(const Mission& m, uint32_t player, const Vec& you, uint32_t now, Thing& out) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  if (g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return false;
  const Vec at = g.Coords(bot.ped);
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    Errand& e = g_errands[p];
    const uint32_t ped = g_match.bots[p - 1].ped;
    if (p == player || !e.on || !ped || g_match.side[p] != g_match.side[player] || e.thing.what != Class::kPlace || e.thing.kind != kGet || AllOfThem(m, g_match.side[p], e.thing)) continue;
    const float theirs = Distance(g.Coords(ped), e.thing.at), mine = Distance(at, e.thing.at);
    if (theirs < 900.0f || mine > theirs / 4 || mine > 400.0f) continue;
    e.on = false;
    const bool mine_now = Choose(m, player, you, now, out) && out.what == Class::kPlace;
    e.on = true;
    if (!mine_now) continue;
    REXLOG_INFO("[online] {} takes over from {}, {:.0f} m instead of {:.0f}", bot.name, g_match.bots[p - 1].name, mine, theirs);
    DropErrand(m, p);
    return true;
  }
  return false;
}

void OpenDoors(const Mission& m, uint32_t now) {
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) OpenAgain(m.g, p, now);
}

bool RunErrand(const Mission& m, uint32_t player, const Vec& you, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  Errand& e = g_errands[player];
  Here& here = g_here[player];
  here = {};
  for (const Thing& t : g_things[size_t(team)])
    if (const Vec at = g.Coords(bot.ped); t.what == Class::kPlace && (t.kind == kLeave ? FromTheMiddle(at, t.at) : Distance(at, t.at)) < std::max(2.0f, t.radius)) (t.kind == kLeave ? here.leaves : here.in) = t.which;
  const auto still_open = [&] {
    const auto& all = g_things[size_t(team)];
    return m.Rule(team) == e.rule && std::any_of(all.begin(), all.end(), [&](const Thing& t) { return t.Is(e.thing) && t.kind == e.thing.kind && !Finished(g, t); });
  };
  // Up in an aircraft that is theirs since they set out: what is not a place to jump to is for the guns on board now.
  const auto aloft = [&] {
    const uint32_t in = e.on && e.thing.what != Class::kPlace && e.thing.kind != kDeliver ? g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) : 0;
    if (!in || !Flies(g, in) || !(g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {in})}) || (!AtTheControls(g, bot, in) && KeepsSeat(m, player)))) return false;
    if (AtTheControls(g, bot, in) && UpThere(g, e.thing)) return false;
    return (e.thing.what != Class::kVehicle || m.Vehicle(std::min(29u, e.thing.which)) != in) && AsFloat(g.Call(kGetHeightAboveGround, {in})) > 12.0f;
  };
  if (e.on && (m.TeamDone(team) || !still_open() || aloft())) DropErrand(m, player);
  if (!e.on) {
    // The last thing a team has to do is left open until the player's team is through.
    if (m.TeamDone(team) || (team != g_match.side[0] && !MayFinish(m, team))) return false;
    Thing next;
    if (!TakesOverPlace(m, player, you, now, next) && !Choose(m, player, you, now, next)) return false;
    StartErrand(m, player, next, now);
  }
  if (e.thing.what == Class::kPlace && here.in == e.thing.which && AllOfThem(m, team, e.thing)) e.since = now;  // there, and the others are not
  const auto drives_on = [&] {  // it is far, and they are on their way
    const uint32_t in = now - e.since < 3 * e.most ? g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) : 0;
    return in && AsFloat(g.Call(kGetEntitySpeed, {in})) > 5.0f;
  };
  if (now - e.since > e.most && !drives_on()) {
    REXLOG_INFO("[online] {} gives up {} {} for now, {:.0f} m from it", bot.name, int(e.thing.what), e.thing.which, Distance(g.Coords(bot.ped), e.thing.at));
    DropErrand(m, player);
    return false;
  }
  switch (e.thing.what) {
    case Class::kPlace: {
      if (e.thing.kind == kLeave) {
        GetAway(m, player, e.thing.at, e.thing.radius, now);
        break;
      }
      // Some places only count for who comes in a certain car.
      bool may_go = true;
      if (RightCarFor(m, player, e.thing, now, may_go) && !may_go) break;
      if (e.thing.kind == kGet && !e.told && NoWayThere(m, player, e, now)) {
        DropErrand(m, player);
        return true;
      }
      if (Reach(m, player, e.thing.at, std::max(1.5f, e.thing.radius * 0.7f), now) && !e.told && e.thing.kind == kGet && !AllOfThem(m, team, e.thing))
        e.told = Done(m, player, kPlace, e.thing.which, now);
      break;
    }
    case Class::kPerson: PersonErrand(m, player, e, now); break;
    case Class::kVehicle: VehicleErrand(m, player, e, now); break;
    case Class::kObject: ObjectErrand(m, player, e, now); break;
  }
  if (!e.on) {
    DropErrand(m, player);
    return false;
  }
  if (e.told && now - bot.arrival > 6000) e.told = false;  // the host did not hear it
  if (!e.carries || e.thing.what != Class::kObject) return true;
  // With a bag on the back: in the player's car when there is one, else on foot.
  const Drop drop = ThrowInto(m, team);
  // The player drives them there, but not one who stands about.
  const uint32_t rides = g.Call(kGetVehiclePedIsIn, {PedOf(g, 0), 0});
  const bool alone = PlayerIdles(now, 30000) && !(rides && g.Call(kIsPedInVehicle, {bot.ped, rides, 0}) && !AtTheControls(g, bot, rides));
  if (!drop.any || (team == g_match.side[0] && !alone && Distance(g.Coords(bot.ped), drop.at) > 120)) return false;
  if (Distance2D(g.Coords(bot.ped), drop.at) > drop.radius * 0.8f) Reach(m, player, drop.at, drop.radius * 0.7f, now);
  return true;
}

namespace {

// The player is driven, with somebody they have to bring: their console leaves that word to whoever sits
// at the wheel.
void NoticeBrought(const Mission& m, uint32_t player, uint32_t now) {
  static std::array<uint32_t, kMaxPlayers> there_since{};
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  const uint32_t in = m.TeamDone(team) ? 0 : g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const Drop drop = DropOf(m, team);
  bool there = false;
  if (in && drop.any && AtTheControls(g, bot, in) && (drop.radius > 60 || AsFloat(g.Call(kGetEntitySpeed, {in})) < 3.0f))
    for (const Thing& t : g_things[size_t(team)]) {
      if (t.what != Class::kPerson || t.kind != kDeliver || !Lives(g, t.entity) || !g.Call(kIsPedInVehicle, {t.entity, in, 0}) || Distance2D(t.at, drop.at) >= drop.radius) continue;
      there = true;
      if (!there_since[player]) there_since[player] = std::max(now, 1u);
      if (now - there_since[player] > 2500 && Done(m, player, kPersonHome, 1u << (t.which % 32), now)) return;
    }
  if (!there) there_since[player] = 0;
}

}  // namespace

// The other teams' objectives that are done while they are beside the player: being somewhere,
// sitting in something, having it brought along. A team's last rule ends the job: of those only what
// has to be brought by the player's team as well.
void NoticeDone(const Mission& m, uint32_t player, const Vec& you, uint32_t now) {
  const Game& g = m.g;
  const int team = g_match.side[player];
  if (team == g_match.side[0]) return NoticeBrought(m, player, now);
  if (g_errands[player].on || m.TeamDone(team)) return;
  const Bot& bot = g_match.bots[player - 1];
  const bool last = !MayFinish(m, team);
  const Vec at = g.Coords(bot.ped);
  const uint32_t sits = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const Drop drop = DropOf(m, team);
  const auto home = [&](const Vec& what) { return drop.any && Distance2D(what, drop.at) < drop.radius; };
  const auto beside = [&](const Vec& what, float reach) { return Distance(at, what) < reach || (Distance(you, what) < reach && Distance(at, what) < reach + 6.0f); };
  for (const Thing& t : g_things[size_t(team)]) {
    if (t.what == Class::kVehicle && t.kind == kDeliver && t.entity) {
      if (last && !AfterIt(m, t.which, g_match.side[0])) continue;
      if (sits != t.entity || !home(g.Coords(t.entity)) || AsFloat(g.Call(kGetEntitySpeed, {t.entity})) > 3 || !AllAboard(m, t.which, team)) continue;
      if (!Lives(g, g.Call(kGetPedInVehicleSeat, {t.entity, kNone})) || (Flies(g, t.entity) && !OverGround(g, drop.at) && AsFloat(g.Call(kGetHeightAboveGround, {t.entity})) > 5.0f)) continue;
      if (Done(m, player, kVehicleHome, t.which, now)) return;
    }
    if (last) continue;
    if (t.what == Class::kPlace && t.kind == kGet && !AllOfThem(m, team, t)) {
      const uint32_t car = g.Global(InFile(t) + 53 + uint32_t(team));  // counts only in such a car
      if (car && g.Call(kIsModelInCdimage, {car}) && (!sits || g.Call(kGetEntityModel, {sits}) != car)) continue;
      if (beside(t.at, std::max(2.0f, t.radius)) && Done(m, player, kPlace, t.which, now)) return;
    } else if (t.what == Class::kVehicle && t.entity && t.kind == kGet) {
      const bool taken = NearIsEnough(m, t.which) ? NearOne(m, player, at) == t.which : sits == t.entity && AllAboard(m, t.which, team);
      if (taken && Done(m, player, kVehicleTaken, t.which, now)) return;
    } else if (t.what == Class::kPerson && t.entity) {
      if (t.kind == kGet && beside(t.at, 5.0f) && Done(m, player, kPersonReached, t.which, now)) return;
      if (t.kind == kDeliver && home(t.at) && beside(t.at, 40.0f) && Done(m, player, kPersonHome, 1u << (t.which % 32), now)) return;
    } else if (t.what == Class::kObject && t.entity && !IsClock(m, t)) {
      // What the player takes or brings, the host counts for the friends' teams as well (mission.c L1bc5db, L1be1f7).
      if (t.kind == kDeliver && home(t.at) && Distance(at, t.at) < 6.0f && !g.Call(kIsEntityAttachedToAnyPed, {t.entity}) && Done(m, player, kObjectHome, 1u << (t.which % 32), now)) return;
    }
  }
}

namespace {
std::array<Errand, kMaxPlayers> g_helps;  // what they break together with the player
}

// The player has to bring down or to break something: they help, from where they are. What stands on the
// ground only once there is shooting: it is the player who begins. True while they are at it.
bool HelpsDestroy(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  const uint32_t rule = m.Rule(g_match.side[0]);
  const bool fight = g_match.fight_until && int32_t(g_match.fight_until - now) > 0;
  for (const Thing& t : g_things[size_t(g_match.side[0])]) {
    if (t.kind != kDestroy || (t.what != Class::kVehicle && t.what != Class::kObject) || !t.entity || g.Dead(t.entity) || IsClock(m, t)) continue;
    if (AirDestroy(m, player, t.entity, now)) return true;
    // A mate who does not get it done alone: from another side it may be easy.
    bool slow = false;
    for (uint32_t p = 1; p <= g_match.bots.size() && !slow; p++)
      slow = p != player && g_match.side[p] == g_match.side[player] && g_errands[p].on && g_errands[p].thing.Is(t) && now - g_errands[p].since > 45000;
    const float away = Distance(g.Coords(bot.ped), t.at);
    if (g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || away > (slow ? 200.0f : 62.0f)) continue;
    if (!slow && (!fight || !g.Call(kHasEntityClearLosToEntity, {bot.ped, t.entity, 17}))) continue;
    Errand& e = g_helps[player];
    if (!e.on || !e.thing.Is(t) || e.rule != rule) e = {}, e.on = true, e.thing = t, e.rule = rule, e.since = now;
    Wreck(m, player, e, t.entity, now);
    return true;
  }
  return HelpsKill(m, player, now);
}

// The car they came in is what has to be destroyed now: out of it, away from it, and at it; not while the player still
// sits in there. True while they are at it.
bool BreaksOwnCar(const Mission& m, uint32_t player, uint32_t now) {
  static std::array<uint32_t, kMaxPlayers> s_left{};  // the one they got out of
  constexpr float kWaitsAt = 24.0f;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0}), own = in ? in : s_left[player];
  if (!own || !g.Exists(own) || Flies(g, own)) return false;
  const Thing* t = nullptr;
  for (const int team : {g_match.side[player], g_match.side[0]})
    for (const Thing& x : g_things[size_t(team)])
      if (!t && x.what == Class::kVehicle && x.kind == kDestroy && x.entity == own && !IsClock(m, x)) t = &x;
  if (!t || g.Dead(own)) return s_left[player] = 0, false;
  if (s_left[player] != own) {
    s_left[player] = own;
    REXLOG_INFO("[online] {} gets out of vehicle {}: it is to be destroyed", bot.name, t->which);
  }
  if (in) {
    if (AsFloat(g.Call(kGetEntitySpeed, {in})) > 2.0f && AtTheControls(g, bot, in)) {
      bot.vehicle = in;
      Halt(g, bot, now);
    } else if (AsFloat(g.Call(kGetEntitySpeed, {in})) < 3.0f) {
      ClimbsOut(g, player, in, now);
    }
    return true;
  }
  const Vec at = g.Coords(bot.ped), there = g.Coords(own);
  if (Distance(at, there) > 80.0f) return s_left[player] = 0, false;
  bool someone = false;  // of theirs, still in it
  for (uint32_t p = 0; p <= g_match.bots.size(); p++)
    if (const uint32_t ped = PedOf(g, p); ped && !g.Dead(ped)) someone |= g.Call(kIsPedInVehicle, {ped, own, 0}) != 0;
  if (someone) {
    const Vec away = there + (at - there) * (kWaitsAt / std::max(1.0f, Distance2D(at, there)));
    if (Distance2D(at, there) < kWaitsAt * 0.7f) {
      Vec safe;
      if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 5000) WalkTo(g, bot, SafePlace(g, away, safe) ? safe : away, now), bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    } else if (bot.doing != Doing::kStopping) {
      g.Call(kClearPedTasks, {bot.ped});
      g.Call(kTaskStandStill, {bot.ped, kNone});
      bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
    return true;
  }
  Errand& e = g_helps[player];
  if (!e.on || !e.thing.Is(*t) || e.rule != m.Rule(g_match.side[0])) e = {}, e.on = true, e.thing = *t, e.rule = m.Rule(g_match.side[0]), e.since = now;
  Wreck(m, player, e, own, now);
  return true;
}

void ForgetErrands() { g_errands = {}, g_things = {}, g_here = {}, g_pockets = {}, g_shut = {}, g_patience = {}, g_patience_people = {}, g_patience_places = {}, g_counted = {}, g_helps = {}, g_late = {}, g_listed.fill(kNone); }

}  // namespace gtav::online::bots
