// gtav - what there is to do in free roam (online_bots_life.cpp). Nobody belongs to a line of it: whoever is in the lobby
// picks one that suits them, goes there in their own car, does it for a while and picks another.
#pragma once

#include "online_bots_game.h"

namespace gtav::online::bots {

enum class Kind : uint8_t {
  kCruise,    // drives about there
  kRoute,     // along the points of a way, back and forth
  kRace,      // the same against each other
  kCircles,   // round and round on one spot
  kFly,       // round a place in the air
  kDogfight,  // after each other up there
  kJump,      // out of the sky, or off a roof, with a parachute
  kSail,      // by boat between points of the water
  kScene,     // busy with something on foot
  kWalk,      // about on foot
  kClimb,     // on foot along a way
  kHunt,      // after game with a rifle
  kFight,     // against each other
  kGang,      // against the gang of the place
  kRampage,   // shoots at whatever is there, but the player
  kChased,    // with the police behind
  kMeet,      // stands beside the parked car
  kClub,      // a guest inside
  kRob,       // points a gun at a till and drives off with the police behind
  kSteal,     // takes somebody's car to the docks
  kBounty,    // the first of them flees, the others are after the money on that head
};

// What somebody likes. Everybody has some of each.
enum class Taste : uint8_t { kWheels, kSpeed, kAir, kWater, kRest, kSport, kNature, kTown, kTrouble, kCount };

struct Activity {
  const char* what;
  Kind kind;
  Taste taste;
  uint8_t least, most;    // how many it takes, and how many it takes at most
  float x = 0, y = 0, z = 0, radius = 0;  // x = 0 without a way: wherever they are
  uint8_t way = 0;        // of kWays, for those who follow one
  const char* with = "";  // vehicles that are not theirs, or what they are busy with; one of these. Empty: their own car, or craft
  const char* weapon = "";  // empty: their own
  uint8_t from = 0, to = 24;     // the hours it is done at; from > to: over midnight
  uint8_t least_min = 3, most_min = 9;  // how many minutes of the player's time
};

// Ways to follow: at most ten points each, ending with x = 0.
struct Way {
  float at[10][3];
};
inline constexpr Way kWays[] = {
    {},
    // 1: down from the top of Mount Chiliad to the south-west
    {{{501, 5593, 795}, {430, 5570, 760}, {310, 5520, 690}, {170, 5480, 590}, {20, 5420, 460}, {-140, 5330, 330}, {-300, 5210, 220}, {-470, 5080, 145}, {-640, 4960, 110}}},
    // 2: the storm drain
    {{{1100, -640, 57}, {960, -430, 40}, {700, -430, 24}, {610, -760, 11}, {600, -1200, 10}, {640, -1500, 10}, {690, -1800, 9}, {760, -2100, 9}, {860, -2350, 8}}},
    // 3: the west coast road
    {{{-1900, -560, 11}, {-2150, -350, 13}, {-2600, -80, 16}, {-3000, 180, 15}, {-3080, 760, 20}, {-2990, 1500, 28}, {-2680, 2280, 20}}},
    // 4: through the middle of town
    {{{-60, -750, 44}, {220, -830, 30}, {400, -950, 29}, {250, -1130, 29}, {-90, -1130, 26}, {-280, -880, 31}, {-150, -640, 40}}},
    // 5: the hills over Vinewood
    {{{-420, 1170, 325}, {-120, 1000, 235}, {200, 1160, 227}, {700, 1200, 325}, {980, 700, 180}, {760, 580, 125}, {300, 560, 153}, {-150, 600, 200}}},
    // 6: the runway of the airport
    {{{-1000, -3340, 14}, {-1640, -2970, 14}}},
    // 7: the runway of Sandy Shores
    {{{1060, 3080, 41}, {1720, 3255, 41}}},
    // 8: dirt round the desert track
    {{{950, 2430, 50}, {1080, 2370, 52}, {1180, 2280, 55}, {1110, 2180, 53}, {960, 2230, 50}, {880, 2340, 51}}},
    // 9: the bay before Vespucci
    {{{-1100, -1800, 0}, {-1500, -1700, 0}, {-1900, -1400, 0}, {-2150, -900, 0}, {-2400, -700, 0}, {-1900, -1700, 0}}},
    // 10: the Alamo Sea
    {{{1300, 4150, 30}, {900, 4050, 30}, {400, 4000, 30}, {0, 4100, 30}, {600, 4200, 30}, {1700, 4100, 30}, {2200, 4350, 30}}},
    // 11: the way up Mount Chiliad on foot
    {{{-570, 4960, 145}, {-300, 5210, 220}, {-140, 5330, 330}, {20, 5420, 460}, {170, 5480, 590}, {310, 5520, 690}, {430, 5570, 760}, {501, 5593, 795}}},
    // 12: along the beach
    {{{-1200, -1780, 3}, {-1320, -1620, 3}, {-1430, -1410, 2}, {-1530, -1180, 2}, {-1700, -1010, 3}, {-1870, -860, 3}}},
    // 13: the great road north
    {{{1500, 760, 77}, {1950, 1700, 80}, {2500, 2900, 40}, {2700, 3500, 55}, {2650, 4800, 40}, {1900, 6350, 41}, {400, 6570, 27}, {-400, 5980, 31}}},
    // 14: the port
    {{{900, -2950, 6}, {1200, -2950, 6}, {1200, -3250, 6}, {850, -3200, 6}}},
    // 15: the woods of Paleto
    {{{-560, 5490, 60}, {-700, 5330, 70}, {-850, 5430, 35}, {-690, 5790, 18}, {-420, 5710, 50}}},
    // 16: the great river
    {{{-1500, 4350, 3}, {-1050, 4380, 8}, {-600, 4420, 15}, {-200, 4280, 30}}},
    // 17: out on the southern sea
    {{{-300, -2900, 0}, {200, -3500, 0}, {900, -3600, 0}, {1500, -3300, 0}, {1600, -2700, 0}}},
    // 18: swimming off the beach
    {{{-1600, -1230, 0}, {-1680, -1300, 0}, {-1760, -1250, 0}, {-1740, -1150, 0}, {-1650, -1180, 0}}},
    // 19: swimming in the Alamo Sea
    {{{1340, 4190, 30}, {1300, 4130, 30}, {1220, 4120, 30}, {1190, 4180, 30}}},
    // 20: round the big golf course on foot
    {{{-1340, 60, 54}, {-1220, 100, 57}, {-1100, 60, 53}, {-1050, -20, 49}, {-1180, 0, 48}, {-1290, 20, 50}}},
    // 21: round the lake of Mirror Park
    {{{1030, -570, 57}, {1090, -540, 58}, {1140, -600, 57}, {1130, -690, 56}, {1050, -690, 57}}},
    // 22: the canals of Vespucci
    {{{-1070, -1130, 2}, {-1010, -1080, 2}, {-960, -1130, 2}, {-1030, -1180, 2}, {-1120, -1200, 2}}},
    // 23: from town to the desert
    {{{820, -120, 80}, {1130, 380, 91}, {1500, 760, 77}, {1750, 1500, 84}, {1300, 1900, 80}, {1190, 2650, 38}, {1700, 2900, 46}}},
    // 24: the ring of the freeways
    {{{260, -480, 43}, {1000, -650, 57}, {1040, -1150, 52}, {600, -1200, 42}, {-200, -1230, 37}, {-430, -900, 37}, {-420, -560, 26}}},
    // 25: the farms of Grapeseed
    {{{1700, 4800, 42}, {1950, 4620, 41}, {2250, 4800, 40}, {2450, 4950, 45}, {2180, 5150, 57}, {1850, 5050, 53}}},
    // 26: from Paleto to the lighthouse
    {{{1500, 6440, 23}, {2300, 5900, 48}, {2700, 5100, 44}, {3300, 5150, 18}}},
};

inline constexpr Activity kActivities[] = {
    // ---- in their own car ----
    {"drives about where they are", Kind::kCruise, Taste::kWheels, 1, 3},
    {"shows the car on Vinewood Boulevard", Kind::kCruise, Taste::kWheels, 1, 4, 300, 180, 104, 250, 0, "", "", 18, 4},
    {"shows the car in Del Perro", Kind::kCruise, Taste::kWheels, 1, 3, -1500, -660, 28, 250},
    {"cruises round Grove Street", Kind::kCruise, Taste::kWheels, 2, 4, 90, -1930, 20, 200},
    {"cruises through Rockford Hills", Kind::kCruise, Taste::kWheels, 1, 2, -800, -100, 37, 300},
    {"cruises through Little Seoul", Kind::kCruise, Taste::kWheels, 1, 2, -650, -900, 24, 250},
    {"cruises along the beach of Vespucci", Kind::kCruise, Taste::kWheels, 2, 4, -1200, -1300, 5, 250},
    {"looks round Mirror Park", Kind::kCruise, Taste::kTown, 1, 2, 1100, -500, 63, 250},
    {"looks round the port", Kind::kCruise, Taste::kTown, 1, 1, 900, -2500, 28, 350},
    {"explores Paleto Bay", Kind::kCruise, Taste::kNature, 1, 2, -160, 6330, 31, 300},
    {"explores Sandy Shores by car", Kind::kCruise, Taste::kNature, 1, 2, 1850, 3700, 33, 300},
    {"goes north on the great road", Kind::kRoute, Taste::kWheels, 1, 2, 0, 0, 0, 0, 13},
    {"tours the coast", Kind::kRoute, Taste::kWheels, 2, 5, 0, 0, 0, 0, 3},
    {"takes the hills over Vinewood", Kind::kRoute, Taste::kWheels, 1, 4, 0, 0, 0, 0, 5},
    {"drives to the desert", Kind::kRoute, Taste::kWheels, 1, 2, 0, 0, 0, 0, 23},
    {"drives rounds on the freeways", Kind::kRoute, Taste::kSpeed, 2, 4, 0, 0, 0, 0, 24},
    {"looks at the farms of Grapeseed", Kind::kRoute, Taste::kNature, 1, 1, 0, 0, 0, 0, 25},
    {"drives out to the lighthouse", Kind::kRoute, Taste::kNature, 1, 2, 0, 0, 0, 0, 26},
    {"turns circles where they are", Kind::kCircles, Taste::kSpeed, 1, 1, 0, 0, 0, 25, 0, "", "", 0, 24, 1, 2},
    {"turns circles on the airport", Kind::kCircles, Taste::kSpeed, 1, 2, -1250, -3000, 14, 30, 0, "", "", 0, 24, 2, 5},
    {"turns circles on a car park", Kind::kCircles, Taste::kSpeed, 2, 4, -650, -2380, 14, 30, 0, "", "", 0, 24, 2, 5},
    {"turns circles in the storm drain", Kind::kCircles, Taste::kSpeed, 1, 3, 620, -1300, 10, 25, 0, "", "", 0, 24, 2, 5},
    {"turns circles in the desert", Kind::kCircles, Taste::kSpeed, 1, 2, 1400, 3000, 40, 30, 0, "", "", 0, 24, 2, 5},
    // Against each other, in what they own.
    {"races through town", Kind::kRace, Taste::kSpeed, 4, 6, 0, 0, 0, 0, 4},
    {"races in the storm drain", Kind::kRace, Taste::kSpeed, 4, 6, 0, 0, 0, 0, 2},
    {"races up the coast", Kind::kRace, Taste::kSpeed, 4, 6, 0, 0, 0, 0, 3},
    {"races over the hills", Kind::kRace, Taste::kSpeed, 4, 6, 0, 0, 0, 0, 5},
    {"races round the freeways", Kind::kRace, Taste::kSpeed, 4, 6, 0, 0, 0, 0, 24, "", "", 20, 6},
    {"races to the desert", Kind::kRace, Taste::kSpeed, 4, 6, 0, 0, 0, 0, 23},
    {"drags on the airport", Kind::kRace, Taste::kSpeed, 2, 2, 0, 0, 0, 0, 6, "", "", 0, 24, 2, 4},
    {"drags on the airfield of Sandy Shores", Kind::kRace, Taste::kSpeed, 2, 2, 0, 0, 0, 0, 7, "", "", 0, 24, 2, 4},
    {"races dirt bikes in the desert", Kind::kRace, Taste::kSpeed, 4, 6, 0, 0, 0, 0, 8, "sanchez,sanchez2,blazer"},
    {"races trucks through the port", Kind::kRace, Taste::kSpeed, 3, 5, 0, 0, 0, 0, 14, "phantom,hauler,packer"},
    {"races lawn mowers", Kind::kRace, Taste::kSport, 4, 6, 0, 0, 0, 0, 12, "mower,caddy2,tractor"},
    {"races scooters through town", Kind::kRace, Taste::kSport, 4, 6, 0, 0, 0, 0, 4, "faggio2"},
    {"races supercars up the coast", Kind::kRace, Taste::kSpeed, 4, 6, 0, 0, 0, 0, 3, "entityxf,adder,cheetah,vacca,infernus,bullet"},
    // Standing about with it.
    {"shows the cars in Davis", Kind::kMeet, Taste::kWheels, 4, 8, -50, -1750, 29, 25, 0, "", "", 17, 5},
    {"shows the cars at the sea", Kind::kMeet, Taste::kWheels, 4, 8, -2020, -480, 11, 25},
    {"shows the cars at the observatory", Kind::kMeet, Taste::kWheels, 4, 8, -410, 1180, 325, 25, 0, "", "", 18, 5},
    {"shows the cars at the airport", Kind::kMeet, Taste::kWheels, 4, 8, -950, -2700, 14, 25},
    {"has the car done at Los Santos Customs", Kind::kMeet, Taste::kWheels, 1, 1, -356, -115, 38, 8, 0, "", "", 0, 24, 1, 3},
    {"has the car done in La Mesa", Kind::kMeet, Taste::kWheels, 1, 1, 712, -1082, 22, 8, 0, "", "", 0, 24, 1, 3},
    {"has the car done at the airport", Kind::kMeet, Taste::kWheels, 1, 1, -1142, -1987, 13, 8, 0, "", "", 0, 24, 1, 3},
    {"waits at the petrol station", Kind::kMeet, Taste::kWheels, 1, 2, -70, -1761, 29, 10, 0, "", "", 0, 24, 1, 2},
    // ---- in something that is not theirs ----
    {"rides a fast motorbike downtown", Kind::kCruise, Taste::kSpeed, 1, 3, 200, -900, 30, 300, 0, "bati,akuma,double,pcj,ruffian,hakuchou"},
    {"drives a taxi", Kind::kCruise, Taste::kTown, 1, 1, -50, -780, 44, 400, 0, "taxi"},
    {"drives a bus", Kind::kCruise, Taste::kTown, 1, 1, 420, -650, 28, 300, 0, "bus,rentalbus,tourbus"},
    {"collects the rubbish", Kind::kCruise, Taste::kTown, 1, 2, 380, -1500, 29, 300, 0, "trash", "", 4, 14},
    {"tows cars", Kind::kCruise, Taste::kTown, 1, 1, 400, -1630, 29, 300, 0, "towtruck,towtruck2"},
    {"sells tacos", Kind::kCruise, Taste::kTown, 1, 1, -1200, -1300, 5, 250, 0, "taco", "", 10, 22},
    {"drives a stretch limousine", Kind::kCruise, Taste::kTown, 1, 3, -650, 100, 60, 300, 0, "stretch"},
    {"rides a scooter", Kind::kCruise, Taste::kRest, 1, 2, -1160, -1400, 5, 250, 0, "faggio2"},
    {"rides a small bicycle", Kind::kCruise, Taste::kSport, 2, 4, -1150, -1500, 4, 200, 0, "bmx,cruiser"},
    {"drives a monster of a truck through town", Kind::kCruise, Taste::kWheels, 1, 1, 0, -1000, 29, 300, 0, "monster,marshall,sandking,dubsta3"},
    {"hurries in a fire engine", Kind::kCruise, Taste::kTown, 1, 2, 200, -1650, 29, 300, 0, "firetruk"},
    {"hurries in an ambulance", Kind::kCruise, Taste::kTown, 1, 2, 300, -1440, 29, 300, 0, "ambulance"},
    {"drives a hearse", Kind::kCruise, Taste::kTown, 1, 1, -1750, -200, 57, 250, 0, "romero"},
    {"drives a golf cart over the course", Kind::kCruise, Taste::kSport, 1, 2, -1300, 60, 53, 150, 0, "caddy", "", 7, 19},
    {"drives a buggy in the desert", Kind::kCruise, Taste::kNature, 2, 4, 1800, 3500, 38, 400, 0, "bfinjection,dune,rebel2,bodhi2,sandking"},
    {"drives a tractor", Kind::kCruise, Taste::kNature, 1, 1, 2040, 4900, 42, 200, 0, "tractor2,tractor", "", 6, 20},
    {"drives a truck in the north", Kind::kCruise, Taste::kWheels, 1, 1, -150, 6250, 31, 400, 0, "phantom,hauler,packer,rubble"},
    {"drives about the airport", Kind::kCruise, Taste::kTown, 1, 1, -1050, -2650, 14, 200, 0, "airtug,ripley,airbus"},
    {"drives a dumper in the quarry", Kind::kCruise, Taste::kWheels, 1, 1, 2900, 2780, 54, 150, 0, "dump,mixer2,rubble"},
    {"drives a police car about", Kind::kCruise, Taste::kTrouble, 1, 2, 440, -1000, 30, 300, 0, "police,police2,police3,policeb"},
    {"rides with a biker club", Kind::kCruise, Taste::kWheels, 4, 6, 980, -120, 74, 300, 0, "hexer,daemon,bagger"},
    {"drives a camper north", Kind::kRoute, Taste::kNature, 1, 3, 0, 0, 0, 0, 13, "camper,journey,surfer"},
    {"hauls a load north", Kind::kRoute, Taste::kWheels, 1, 1, 0, 0, 0, 0, 13, "mule,benson,pounder"},
    {"rides a racing bicycle up the coast", Kind::kRoute, Taste::kSport, 2, 5, 0, 0, 0, 0, 3, "tribike,tribike2,tribike3", "", 6, 20},
    {"takes the hills by motorbike", Kind::kRoute, Taste::kSpeed, 2, 4, 0, 0, 0, 0, 5, "sanchez,carbonrs,vader,nemesis"},
    {"rides a mountain bike down Mount Chiliad", Kind::kRoute, Taste::kSport, 2, 5, 0, 0, 0, 0, 1, "scorcher", "", 6, 21},
    {"rides a dirt bike down Mount Chiliad", Kind::kRoute, Taste::kSport, 2, 4, 0, 0, 0, 0, 1, "sanchez,sanchez2,blazer"},
    {"drives up Mount Chiliad", Kind::kRoute, Taste::kNature, 1, 3, 0, 0, 0, 0, 11, "mesa3,rebel2,sandking,dubsta3"},
    {"rides a quad on the beach", Kind::kRoute, Taste::kSport, 2, 4, 0, 0, 0, 0, 12, "blazer,blazer3"},
    {"rides a quad through the woods", Kind::kRoute, Taste::kNature, 2, 4, 0, 0, 0, 0, 15, "blazer,sanchez"},
    {"cycles round Mirror Park", Kind::kRoute, Taste::kSport, 1, 2, 0, 0, 0, 0, 21, "cruiser,scorcher,bmx", "", 6, 21},
    // ---- in the air ----
    {"flies over town in their own craft", Kind::kFly, Taste::kAir, 1, 1, -200, -900, 420, 700},
    {"flies along the coast in their own craft", Kind::kFly, Taste::kAir, 1, 1, -2800, 600, 260, 900},
    {"flies over the desert in their own craft", Kind::kFly, Taste::kAir, 1, 1, 1600, 3300, 300, 900},
    {"flies a fighter round the base", Kind::kFly, Taste::kAir, 2, 3, -2300, 3000, 420, 900, 0, "lazer"},
    {"fights in the air over the desert", Kind::kDogfight, Taste::kAir, 2, 4, 1000, 3200, 550, 700, 0, "lazer"},
    {"fights in the air over the sea", Kind::kDogfight, Taste::kAir, 2, 4, -3300, -900, 500, 700, 0, "lazer,buzzard"},
    {"flies stunts over the harbour", Kind::kFly, Taste::kAir, 1, 3, -900, -1700, 160, 350, 0, "stunt"},
    {"dusts the fields", Kind::kFly, Taste::kAir, 1, 1, 2100, 4900, 110, 450, 0, "duster", "", 6, 20},
    {"flies low over the Alamo Sea", Kind::kFly, Taste::kAir, 1, 1, 900, 4100, 90, 600, 0, "cuban800"},
    {"flies a private jet over town", Kind::kFly, Taste::kAir, 1, 1, -200, -900, 520, 1000, 0, "luxor,shamal,vestra,miljet"},
    {"flies a freighter to the base", Kind::kFly, Taste::kAir, 1, 1, -1700, 2300, 520, 1200, 0, "titan"},
    {"flies an airliner", Kind::kFly, Taste::kAir, 1, 1, -1300, -2400, 600, 1500, 0, "jet"},
    {"flies a small plane along the coast", Kind::kFly, Taste::kAir, 1, 1, -2800, 600, 230, 900, 0, "mammatus,velum,dodo"},
    {"has a flying lesson", Kind::kFly, Taste::kAir, 1, 2, -1300, -2900, 220, 700, 0, "velum,mammatus,stunt", "", 7, 21},
    {"flies a helicopter round the towers", Kind::kFly, Taste::kAir, 1, 1, -100, -800, 330, 300, 0, "maverick,frogger,swift"},
    {"reports from the air", Kind::kFly, Taste::kAir, 1, 1, 300, -300, 260, 400, 0, "frogger,buzzard2"},
    {"flies a police helicopter", Kind::kFly, Taste::kAir, 1, 1, 400, -1300, 200, 450, 0, "polmav"},
    {"flies an army helicopter", Kind::kFly, Taste::kAir, 1, 1, -1900, 2900, 180, 600, 0, "cargobob,annihilator,buzzard"},
    {"tours the hills by helicopter", Kind::kFly, Taste::kAir, 1, 1, 300, 1100, 480, 600, 0, "maverick,frogger"},
    {"flies a freight helicopter over the port", Kind::kFly, Taste::kAir, 1, 1, 900, -2900, 180, 400, 0, "skylift,cargobob"},
    {"hovers in an airship", Kind::kFly, Taste::kAir, 1, 1, -300, -400, 420, 500, 0, "blimp"},
    {"flies round Mount Chiliad", Kind::kFly, Taste::kAir, 1, 1, 450, 5550, 950, 500, 0, "maverick,velum,stunt"},
    {"jumps over the middle of town", Kind::kJump, Taste::kAir, 2, 5, -75, -819, 900, 60, 0, "", "", 0, 24, 2, 3},
    {"jumps over Mount Chiliad", Kind::kJump, Taste::kAir, 2, 5, 430, 5500, 1500, 120, 0, "", "", 0, 24, 2, 3},
    {"jumps to the beach", Kind::kJump, Taste::kAir, 2, 4, -1450, -1250, 800, 120, 0, "", "", 0, 24, 2, 3},
    {"jumps over the desert", Kind::kJump, Taste::kAir, 2, 5, 1700, 3250, 1000, 150, 0, "", "", 0, 24, 2, 3},
    {"jumps off the highest tower", Kind::kJump, Taste::kSport, 1, 3, -60, -780, 340, 20, 0, "", "", 0, 24, 1, 2},
    {"jumps over the dam", Kind::kJump, Taste::kSport, 2, 5, 1665, -30, 420, 40, 0, "", "", 0, 24, 1, 2},
    // ---- on the water ----
    {"races jet skis", Kind::kSail, Taste::kWater, 4, 6, 0, 0, 0, 0, 9, "seashark"},
    {"speeds across the bay", Kind::kSail, Taste::kWater, 1, 3, 0, 0, 0, 0, 9, "jetmax,squalo,suntrap,speeder"},
    {"crosses the Alamo Sea", Kind::kSail, Taste::kWater, 1, 1, 0, 0, 0, 0, 10, "dinghy2,tropic,suntrap"},
    {"rides a jet ski on the Alamo Sea", Kind::kSail, Taste::kWater, 2, 4, 0, 0, 0, 0, 10, "seashark"},
    {"goes up the river", Kind::kSail, Taste::kWater, 1, 2, 0, 0, 0, 0, 16, "dinghy2,seashark"},
    {"is out at sea in the south", Kind::kSail, Taste::kWater, 1, 1, 0, 0, 0, 0, 17, "marquis,tropic,predator"},
    {"swims off the beach", Kind::kClimb, Taste::kWater, 2, 4, 0, 0, 0, 0, 18, "", "", 8, 20},
    {"swims in the Alamo Sea", Kind::kClimb, Taste::kWater, 1, 2, 0, 0, 0, 0, 19, "", "", 8, 20},
    // ---- on foot ----
    {"walks about where they are", Kind::kWalk, Taste::kTown, 1, 2, 0, 0, 0, 120},
    {"stops for a smoke or a call", Kind::kScene, Taste::kRest, 1, 2, 0, 0, 0, 30, 0, "WORLD_HUMAN_SMOKING,WORLD_HUMAN_STAND_MOBILE,WORLD_HUMAN_LEANING,WORLD_HUMAN_HANG_OUT_STREET", "", 0, 24, 1, 3},
    {"takes pictures of the place", Kind::kScene, Taste::kTown, 1, 2, 0, 0, 0, 40, 0, "WORLD_HUMAN_TOURIST_MOBILE,WORLD_HUMAN_TOURIST_MAP,WORLD_HUMAN_MOBILE_FILM_SHOCKING", "", 7, 22, 1, 3},
    {"lies in the sun", Kind::kScene, Taste::kRest, 2, 5, -1420, -1430, 3, 40, 0, "WORLD_HUMAN_SUNBATHE,WORLD_HUMAN_SUNBATHE_BACK", "", 9, 19},
    {"lifts weights on the beach", Kind::kScene, Taste::kSport, 2, 4, -1204, -1564, 4, 8, 0, "WORLD_HUMAN_MUSCLE_FREE_WEIGHTS,WORLD_HUMAN_MUSCLE_FLEX", "", 7, 21},
    {"does yoga over the town", Kind::kScene, Taste::kSport, 1, 3, -790, 186, 72, 20, 0, "WORLD_HUMAN_YOGA", "", 6, 20},
    {"does push-ups", Kind::kScene, Taste::kSport, 1, 2, -1250, -1530, 4, 20, 0, "WORLD_HUMAN_PUSH_UPS,WORLD_HUMAN_SIT_UPS", "", 6, 21},
    {"fishes from the pier", Kind::kScene, Taste::kRest, 1, 3, -1850, -1248, 8, 10, 0, "WORLD_HUMAN_STAND_FISHING"},
    {"fishes at the Alamo Sea", Kind::kScene, Taste::kRest, 1, 2, 1300, 4215, 33, 10, 0, "WORLD_HUMAN_STAND_FISHING"},
    {"plays in the street", Kind::kScene, Taste::kTown, 1, 1, 180, -950, 30, 25, 0, "WORLD_HUMAN_MUSICIAN", "", 9, 23},
    {"stands still as a statue on the boulevard", Kind::kScene, Taste::kTown, 1, 1, 290, 180, 104, 20, 0, "WORLD_HUMAN_HUMAN_STATUE,WORLD_HUMAN_SUPERHERO", "", 9, 23},
    {"looks for the way on the boulevard", Kind::kScene, Taste::kTown, 1, 3, 290, 180, 104, 30, 0, "WORLD_HUMAN_TOURIST_MAP,WORLD_HUMAN_TOURIST_MOBILE", "", 8, 23},
    {"takes pictures of the stars' houses", Kind::kScene, Taste::kTown, 1, 2, -550, 300, 83, 40, 0, "WORLD_HUMAN_PAPARAZZI", "", 8, 22},
    {"looks over the town from the observatory", Kind::kScene, Taste::kNature, 1, 3, -430, 1110, 327, 25, 0, "WORLD_HUMAN_BINOCULARS,WORLD_HUMAN_TOURIST_MOBILE"},
    {"stands under the great sign", Kind::kScene, Taste::kNature, 1, 3, 720, 1190, 326, 25, 0, "WORLD_HUMAN_TOURIST_MOBILE,WORLD_HUMAN_SMOKING"},
    {"looks down from the highest tower", Kind::kScene, Taste::kAir, 1, 2, -75, -819, 326, 10, 0, "WORLD_HUMAN_BINOCULARS,WORLD_HUMAN_TOURIST_MOBILE"},
    {"visits the arts centre", Kind::kScene, Taste::kTown, 1, 3, -2243, 264, 174, 30, 0, "WORLD_HUMAN_TOURIST_MAP,WORLD_HUMAN_TOURIST_MOBILE,WORLD_HUMAN_DRINKING", "", 9, 20},
    {"waits for the big wheel", Kind::kScene, Taste::kRest, 1, 4, -1661, -1113, 13, 12, 0, "WORLD_HUMAN_STAND_IMPATIENT,WORLD_HUMAN_STAND_MOBILE,WORLD_HUMAN_DRINKING", "", 10, 24},
    {"queues at the cinema", Kind::kScene, Taste::kRest, 1, 3, 338, 178, 103, 8, 0, "WORLD_HUMAN_STAND_IMPATIENT,WORLD_HUMAN_STAND_MOBILE", "", 11, 24},
    {"has a drink in the square", Kind::kScene, Taste::kRest, 3, 6, 200, -930, 30, 20, 0, "WORLD_HUMAN_PARTYING,WORLD_HUMAN_DRINKING", "", 12, 3},
    {"parties on the beach", Kind::kScene, Taste::kRest, 5, 8, -1370, -1530, 4, 20, 0, "WORLD_HUMAN_PARTYING,WORLD_HUMAN_DRINKING,WORLD_HUMAN_CHEERING", "", 18, 4},
    {"camps with the hippies", Kind::kScene, Taste::kNature, 2, 5, 2476, 3780, 41, 20, 0, "WORLD_HUMAN_SMOKING,WORLD_HUMAN_DRINKING,WORLD_HUMAN_PICNIC"},
    {"camps at the lighthouse", Kind::kScene, Taste::kNature, 2, 4, 3410, 5170, 6, 20, 0, "WORLD_HUMAN_PICNIC,WORLD_HUMAN_SMOKING,WORLD_HUMAN_TOURIST_MOBILE"},
    {"has a picnic by the lake", Kind::kScene, Taste::kNature, 2, 4, 1090, -650, 56, 20, 0, "WORLD_HUMAN_PICNIC", "", 9, 20},
    {"looks for lights in the sky from the top of Mount Chiliad", Kind::kScene, Taste::kNature, 2, 4, 495, 5590, 795, 12, 0, "WORLD_HUMAN_BINOCULARS,WORLD_HUMAN_TOURIST_MOBILE", "", 21, 5},
    {"hits golf balls", Kind::kScene, Taste::kSport, 2, 4, -1330, 60, 53, 40, 0, "WORLD_HUMAN_GOLF_PLAYER", "", 7, 19},
    {"practises tennis", Kind::kScene, Taste::kSport, 2, 2, -1160, -1610, 4, 15, 0, "WORLD_HUMAN_TENNIS_PLAYER", "", 7, 21},
    {"works on a car", Kind::kScene, Taste::kWheels, 1, 1, -205, -1310, 31, 15, 0, "WORLD_HUMAN_VEHICLE_MECHANIC"},
    {"buys guns downtown", Kind::kScene, Taste::kTown, 1, 2, 18, -1112, 29, 5, 0, "WORLD_HUMAN_STAND_IMPATIENT,WORLD_HUMAN_STAND_MOBILE", "", 0, 24, 1, 2},
    {"buys guns in Hawick", Kind::kScene, Taste::kTown, 1, 2, 247, -45, 69, 5, 0, "WORLD_HUMAN_STAND_IMPATIENT,WORLD_HUMAN_STAND_MOBILE", "", 0, 24, 1, 2},
    {"buys guns in Sandy Shores", Kind::kScene, Taste::kTown, 1, 2, 1698, 3753, 34, 5, 0, "WORLD_HUMAN_STAND_IMPATIENT,WORLD_HUMAN_STAND_MOBILE", "", 0, 24, 1, 2},
    {"buys clothes in Rockford Hills", Kind::kScene, Taste::kTown, 1, 3, -716, -157, 37, 8, 0, "WORLD_HUMAN_WINDOW_SHOP_BROWSE,WORLD_HUMAN_STAND_MOBILE", "", 0, 24, 1, 3},
    {"buys clothes in Textile City", Kind::kScene, Taste::kTown, 1, 2, 418, -807, 29, 8, 0, "WORLD_HUMAN_WINDOW_SHOP_BROWSE,WORLD_HUMAN_STAND_MOBILE", "", 0, 24, 1, 3},
    {"has their hair cut", Kind::kScene, Taste::kTown, 1, 1, 139, -1703, 29, 6, 0, "WORLD_HUMAN_STAND_IMPATIENT,WORLD_HUMAN_SMOKING", "", 0, 24, 1, 2},
    {"waits for a tattoo", Kind::kScene, Taste::kTown, 1, 2, -1156, -1420, 5, 6, 0, "WORLD_HUMAN_STAND_IMPATIENT,WORLD_HUMAN_SMOKING", "", 0, 24, 1, 2},
    {"runs along the beach", Kind::kClimb, Taste::kSport, 1, 3, 0, 0, 0, 0, 12, "", "", 6, 21},
    {"hikes up Mount Chiliad", Kind::kClimb, Taste::kNature, 2, 5, 0, 0, 0, 0, 11, "", "", 6, 20},
    {"walks through the woods", Kind::kClimb, Taste::kNature, 2, 3, 0, 0, 0, 0, 15, "", "", 6, 20},
    {"walks round the golf course", Kind::kClimb, Taste::kSport, 1, 3, 0, 0, 0, 0, 20, "", "", 7, 19},
    {"runs round the lake of Mirror Park", Kind::kClimb, Taste::kSport, 1, 3, 0, 0, 0, 0, 21, "", "", 6, 21},
    {"walks along the canals", Kind::kClimb, Taste::kTown, 1, 2, 0, 0, 0, 0, 22},
    {"walks about downtown", Kind::kWalk, Taste::kTown, 1, 3, 100, -900, 30, 250},
    {"goes shopping", Kind::kWalk, Taste::kTown, 1, 3, -160, -160, 43, 100, 0, "", "", 8, 22},
    {"walks on the pier", Kind::kWalk, Taste::kRest, 1, 3, -1650, -1100, 13, 80},
    {"explores Sandy Shores", Kind::kWalk, Taste::kNature, 1, 2, 1850, 3700, 33, 150},
    {"looks round the old town of the film studios", Kind::kWalk, Taste::kTown, 1, 2, -1100, -500, 36, 80, 0, "", "", 8, 22},
    {"is a guest in the club", Kind::kClub, Taste::kRest, 2, 4, 116, -1288, 28, 6, 0, "WORLD_HUMAN_DRINKING,WORLD_HUMAN_STAND_IMPATIENT", "", 18, 5},
    // ---- after game ----
    {"hunts deer by Mount Chiliad", Kind::kHunt, Taste::kNature, 2, 3, -650, 5100, 135, 150, 0, "a_c_deer", "weapon_sniperrifle", 5, 21},
    {"hunts deer in the hills", Kind::kHunt, Taste::kNature, 2, 3, -1550, 1400, 125, 150, 0, "a_c_deer", "weapon_sniperrifle", 5, 21},
    {"hunts boar", Kind::kHunt, Taste::kNature, 2, 3, -1100, 4500, 80, 150, 0, "a_c_boar", "weapon_heavysniper", 5, 21},
    {"hunts coyotes in the desert", Kind::kHunt, Taste::kNature, 2, 3, 2350, 3300, 48, 150, 0, "a_c_coyote", "weapon_carbinerifle"},
    {"hunts mountain lions", Kind::kHunt, Taste::kNature, 2, 3, -1700, 4600, 40, 150, 0, "a_c_mtlion", "weapon_carbinerifle", 5, 21},
    // ---- trouble ----
    {"has a quarrel where they are", Kind::kFight, Taste::kTrouble, 2, 2, 0, 0, 0, 40, 0, "", "", 0, 24, 2, 4},
    {"shoots it out in Strawberry", Kind::kFight, Taste::kTrouble, 4, 8, 250, -1500, 29, 60, 0, "", "", 0, 24, 2, 5},
    {"shoots it out in the port", Kind::kFight, Taste::kTrouble, 4, 8, 1000, -3050, 6, 60, 0, "", "", 0, 24, 2, 5},
    {"shoots it out in the desert", Kind::kFight, Taste::kTrouble, 4, 8, 2350, 3050, 48, 60, 0, "", "", 0, 24, 2, 5},
    {"shoots it out on the airport", Kind::kFight, Taste::kTrouble, 4, 8, -1250, -2850, 14, 70, 0, "", "", 0, 24, 2, 5},
    {"fights over a crate that has come down", Kind::kFight, Taste::kTrouble, 4, 7, 1400, 3150, 40, 60, 0, "", "", 0, 24, 2, 5},
    {"fights over a crate on the beach", Kind::kFight, Taste::kTrouble, 4, 7, -1450, -1320, 4, 60, 0, "", "", 0, 24, 2, 5},
    {"has a fist fight on the beach", Kind::kFight, Taste::kSport, 2, 2, -1330, -1500, 4, 15, 0, "", "weapon_unarmed", 0, 24, 1, 3},
    {"fights with bats downtown", Kind::kFight, Taste::kTrouble, 2, 4, 30, -1100, 29, 20, 0, "", "weapon_bat,weapon_golfclub,weapon_crowbar", 0, 24, 1, 3},
    {"is after a bounty", Kind::kBounty, Taste::kTrouble, 3, 5, -200, -900, 30, 400, 0, "", "", 0, 24, 3, 6},
    {"is after a bounty where they are", Kind::kBounty, Taste::kTrouble, 3, 5, 0, 0, 0, 200, 0, "", "", 0, 24, 3, 6},
    {"takes on the gang of Grove Street", Kind::kGang, Taste::kTrouble, 3, 4, 100, -1940, 20, 50, 0, "", "", 0, 24, 2, 5},
    {"takes on the gang of the car wash", Kind::kGang, Taste::kTrouble, 3, 4, 340, -2050, 21, 50, 0, "", "", 0, 24, 2, 5},
    {"takes on the bikers of Stab City", Kind::kGang, Taste::kTrouble, 3, 4, 60, 3700, 39, 60, 0, "", "", 0, 24, 2, 5},
    {"rolls through town in a tank", Kind::kRampage, Taste::kTrouble, 1, 2, 0, -900, 30, 250, 0, "rhino", "", 0, 24, 3, 6},
    {"rolls over the road north in a tank", Kind::kRampage, Taste::kTrouble, 1, 1, 2500, 3000, 45, 300, 0, "rhino", "", 0, 24, 3, 6},
    {"rolls past the base in a tank", Kind::kRampage, Taste::kTrouble, 2, 3, -1600, 2750, 17, 200, 0, "rhino", "", 0, 24, 3, 6},
    {"shoots from an armoured car", Kind::kRampage, Taste::kTrouble, 1, 1, 400, -1800, 29, 250, 0, "insurgent,technical,riot", "", 0, 24, 3, 6},
    {"makes trouble with rockets", Kind::kRampage, Taste::kTrouble, 1, 2, 150, -1250, 29, 60, 0, "", "weapon_rpg,weapon_grenadelauncher", 0, 24, 2, 4},
    {"makes trouble with a minigun", Kind::kRampage, Taste::kTrouble, 1, 1, -1000, -2750, 14, 60, 0, "", "weapon_minigun", 0, 24, 2, 4},
    {"flees from the police", Kind::kChased, Taste::kTrouble, 1, 2, 0, 0, 0, 300, 0, "", "", 0, 24, 2, 5},
    {"flees with an armoured money van", Kind::kChased, Taste::kTrouble, 1, 1, 230, 220, 105, 300, 0, "stockade", "", 0, 24, 2, 5},
    {"flees from the police by motorbike", Kind::kChased, Taste::kTrouble, 1, 2, 500, 100, 95, 300, 0, "bati,akuma,sanchez", "", 0, 24, 2, 5},
    {"takes somebody's car to the docks", Kind::kSteal, Taste::kTrouble, 1, 1, 0, 0, 0, 200, 0, "", "", 0, 24, 5, 9},
    // The shops a till can be emptied in, as the game's own script has them.
    {"robs the shop in Strawberry", Kind::kRob, Taste::kTrouble, 2, 2, 24.5f, -1346.8f, 29.5f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop in Davis", Kind::kRob, Taste::kTrouble, 2, 2, -46.8f, -1758.5f, 29.4f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop in Little Seoul", Kind::kRob, Taste::kTrouble, 2, 2, -705.7f, -914.0f, 19.2f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop in Vespucci", Kind::kRob, Taste::kTrouble, 2, 2, -1221.5f, -908.5f, 12.3f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop in Morningwood", Kind::kRob, Taste::kTrouble, 2, 2, -1486.2f, -377.5f, 40.2f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop in Murrieta Heights", Kind::kRob, Taste::kTrouble, 2, 2, 1133.9f, -982.8f, 46.4f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop in Mirror Park", Kind::kRob, Taste::kTrouble, 2, 2, 1165.1f, -322.9f, 69.2f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop downtown", Kind::kRob, Taste::kTrouble, 2, 2, 372.7f, 327.0f, 103.6f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop in Sandy Shores", Kind::kRob, Taste::kTrouble, 2, 2, 1959.8f, 3740.5f, 32.3f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop in Grapeseed", Kind::kRob, Taste::kTrouble, 2, 2, 1697.6f, 4922.9f, 42.1f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop on Route 68", Kind::kRob, Taste::kTrouble, 2, 2, 549.2f, 2670.8f, 42.2f, 3, 0, "", "", 0, 24, 3, 5},
    {"robs the shop under Mount Chiliad", Kind::kRob, Taste::kTrouble, 2, 2, 1728.1f, 6415.7f, 35.0f, 3, 0, "", "", 0, 24, 3, 5},
};

// Where stolen cars go.
inline constexpr float kDocks[3] = {1204.4f, -3115.0f, 5.5f};

// What somebody of this lobby may own.
// What people own, and from which rank on. Whatever this copy of the game does not have is left out.
struct Owned {
  uint16_t rank;
  const char* names;
};
inline constexpr Owned kOwnCars[] = {
    {1, "blista,dilettante,issi2,prairie,rhapsody,panto,blista2"},
    {1, "asea,asterope,emperor,emperor2,ingot,intruder,premier,primo,regina,romero,stanier,stratum,stretch,surge,washington,glendale,warrener"},
    {1, "faggio2,sanchez,sanchez2,pcj,ruffian,blazer,blazer3,vader"},
    {1, "bodhi2,dloader,rebel,ratloader,rancherxl,sadler,bison,bobcatxl,tornado3,voodoo2,emperor2,surfer2"},
    {1, "bmx,cruiser,fixter,scorcher,tribike,tribike2,tribike3"},
    {5, "minivan,paradise,youga,surfer,camper,journey,gburrito,speedo,rumpo,burrito3,pony"},
    {6, "sultan,fusilade,futo,penumbra,buffalo,buffalo2,schwarzer,elegy2"},
    {8, "fugitive,tailgater,schafter2,superd,jackal,oracle,oracle2,sentinel,sentinel2,felon,felon2,zion,zion2,f620,exemplar,cogcabrio"},
    {10, "buccaneer,dominator,gauntlet,phoenix,picador,ruiner,sabregt,vigero,blade,slamvan,virgo,dukes"},
    {12, "baller,baller2,bjxl,cavalcade,cavalcade2,dubsta,dubsta2,fq2,granger,gresley,habanero,landstalker,mesa,patriot,radi,rocoto,seminole,serrano"},
    {15, "akuma,bagger,bati,bati2,carbonrs,daemon,double,hexer,nemesis,hakuchou,innovation,sovereign,enduro,thrust"},
    {15, "bfinjection,bifta,dune,kalahari,mesa3,rebel2,sandking,sandking2,brawler"},
    {25, "banshee,carbonizzare,comet2,coquette,feltzer2,khamelion,ninef,ninef2,rapidgt,rapidgt2,surano,alpha,jester,massacro,furoregt"},
    {30, "btype,casco,coquette2,jb700,manana,monroe,peyote,pigalle,stinger,stingergt,tornado,tornado2,ztype,feltzer3,hotknife"},
    {40, "kuruma,kuruma2,guardian,slamvan2,ratloader2,dubsta3,huntley,windsor,lectro,vindicator,crusader"},
    {50, "adder,bullet,cheetah,entityxf,infernus,vacca,voltic,turismor,zentorno,osiris"},
    {80, "insurgent2,technical,zentorno,turismor,osiris,entityxf,adder,jester2,massacro2,dune2"},
};
// What stands about in this town for whoever takes it.
inline constexpr const char* kFound[] = {
    "taxi,bus,coach,rentalbus,tourbus,airbus,trash", "ambulance,firetruk,police,police2,police3,police4,policeb,policet,sheriff,sheriff2,pranger,fbi,fbi2,lguard,pbus,riot",
    "benson,biff,hauler,mule,packer,phantom,pounder,stockade,flatbed,mixer,mixer2,rubble,tiptruck,tiptruck2", "boxville,boxville2,burrito,gburrito,pony,pony2,rumpo,speedo2,taco,bison2,bison3,towtruck,towtruck2,utillitruck,utillitruck2,utillitruck3,scrap",
    "tractor,tractor2,mower,caddy,caddy2,forklift,airtug,ripley,docktug,bulldozer,handler,dump,cutter", "barracks,barracks2,crusader,mesa3,blazer2,lguard,seminole,dune",
};
inline constexpr Owned kOwnCraft[] = {
    {1, "velum,mammatus,duster,stunt,cuban800"}, {15, "maverick,frogger,swift,buzzard2"}, {30, "dodo,velum2,vestra,luxor,shamal"}, {40, "miljet,titan,cargobob,skylift"}, {50, "buzzard,annihilator,savage,valkyrie"}, {90, "besra,buzzard,lazer,swift2,luxor2,savage"},
};
// The guns, with about the ranks they are sold at. slot: 0 one hand, 1 close, 2 long, 3 what few have, 4 no gun at all.
struct Gun {
  const char* name;
  uint16_t rank;
  uint8_t slot;
};
inline constexpr size_t kGunSlots = 5;
inline constexpr Gun kGuns[] = {
    {"weapon_pistol", 1, 0},          {"weapon_snspistol", 3, 0},        {"weapon_combatpistol", 9, 0},   {"weapon_vintagepistol", 14, 0},
    {"weapon_pistol50", 20, 0},       {"weapon_appistol", 33, 0},        {"weapon_heavypistol", 38, 0},
    {"weapon_microsmg", 5, 1},        {"weapon_sawnoffshotgun", 6, 1},   {"weapon_smg", 11, 1},           {"weapon_pumpshotgun", 14, 1},
    {"weapon_bullpupshotgun", 30, 1}, {"weapon_assaultsmg", 36, 1},      {"weapon_assaultshotgun", 37, 1}, {"weapon_combatpdw", 46, 1},
    {"weapon_gusenberg", 50, 1},      {"weapon_heavyshotgun", 60, 1},
    {"weapon_musket", 18, 2},         {"weapon_assaultrifle", 24, 2},    {"weapon_carbinerifle", 42, 2},  {"weapon_mg", 50, 2},
    {"weapon_bullpuprifle", 55, 2},   {"weapon_specialcarbine", 62, 2},  {"weapon_advancedrifle", 70, 2}, {"weapon_combatmg", 80, 2},
    {"weapon_sniperrifle", 21, 3},    {"weapon_firework", 28, 3},        {"weapon_marksmanrifle", 45, 3}, {"weapon_grenadelauncher", 60, 3},
    {"weapon_heavysniper", 90, 3},    {"weapon_rpg", 100, 3},            {"weapon_hominglauncher", 110, 3}, {"weapon_minigun", 120, 3},
    {"weapon_knife", 1, 4},           {"weapon_bat", 1, 4},              {"weapon_crowbar", 1, 4},        {"weapon_golfclub", 1, 4},
    {"weapon_hammer", 5, 4},          {"weapon_nightstick", 10, 4},      {"weapon_dagger", 20, 4},        {"weapon_hatchet", 25, 4},
    {"weapon_knuckle", 35, 4},
};
// What may be screwed onto one, when it takes it.
inline constexpr const char* kGunParts[] = {
    "component_at_pi_flsh", "component_at_ar_flsh", "component_at_pi_supp", "component_at_pi_supp_02", "component_at_ar_supp", "component_at_ar_supp_02", "component_at_sr_supp",
    "component_at_scope_macro", "component_at_scope_macro_02", "component_at_scope_small", "component_at_scope_small_02", "component_at_scope_medium", "component_at_scope_max", "component_at_ar_afgrip",
};

}  // namespace gtav::online::bots
