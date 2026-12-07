#pragma once
// SkyLocke (a Nuzlocke with a shop economy): the plain rules, without the menu, the settings or
// ReXGlue, so they are unit-tested (tests/skylocke_logic_test.cpp); portal_rex/run_rules.cpp keeps
// the state in the run file and portal_rex/portal_menu.cpp shows the shops.
//
// The rules (the owner's SkyLocke design, 2026-12-05):
// - Only owned Skylanders can be played. Every way to get one costs credits:
//   - Toy Store: full price, the bigger selection (every tier).
//   - Bargain Bin: used Skylanders of the lowest tier at a discount, a small selection.
//   - Claw machine ("Test your luck"): a try costs a little; a grab in the zone wins a random
//     Skylander, a miss wins nothing.
// - At the start of a run one Skylander is free from the Toy Store: four offers, each of another
//   element, from the Skylanders that may be offered at the start.
// - Credits are shared by all Skylanders, one wallet. They come only from finishing a level for the
//   first time (the owner's change, 2026-12-07: not from the coins picked up): kLevelCredits, more
//   for a harder challenge chosen before the level (kChallenges: the Skylanders take more damage).
// - Switch between owned Skylanders at any time (the portal menu).
// - A Skylander out of health has fallen (the Nuzlocke, run_rules.h): never playable again, and
//   never in a shop again.
// - The shops restock after every level finished for the first time (the run's `round`). The stock
//   comes from the run's seed and round, so it stays the same between starts and only what was
//   bought (or fell) leaves it.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "portal/figure_info.h"

namespace skylanders::portal::skylocke {

// The prices and odds, in credits. A level finished for the first time brings kLevelCredits at the
// Normal challenge.
inline constexpr uint32_t kLevelCredits = 400;
inline constexpr uint32_t kTierPrice[] = {0, 300, 600, 1000};  // Toy Store, by tier 1 to 3
inline constexpr uint32_t kBargainPercent = 50;                 // of the Toy Store price
inline constexpr uint32_t kClawPrice = 100;
inline constexpr size_t kStoreSlots = 6;
inline constexpr size_t kBargainSlots = 3;
inline constexpr size_t kStarterOffers = 4;
// The claw's zone: where on its swing (0 to 1) a grab wins.
inline constexpr float kClawZoneStart = 0.42f;
inline constexpr float kClawZoneEnd = 0.58f;

// The challenges a level can be played at: how much of a hit's damage the Skylanders take, in
// percent, and the level's credits, in percent of kLevelCredits. Chosen in the shop, and taken for a
// level when it starts (a change in the middle counts from the next level). Index 0 is Normal.
struct Challenge {
  uint32_t damage_percent;
  uint32_t reward_percent;
};
inline constexpr Challenge kChallenges[] = {{100, 100}, {150, 150}, {200, 225}, {300, 350}};
inline constexpr uint32_t kChallengeCount = sizeof(kChallenges) / sizeof(kChallenges[0]);

// A challenge index brought into range (a bad number from the run file: the hardest).
uint32_t ClampChallenge(uint32_t challenge);
// The credits a first finish brings at `challenge`.
uint32_t LevelReward(uint32_t challenge);

// A Skylander the run can sell: its character name and element.
struct Candidate {
  std::string name;
  Element element = Element::kNone;
};

// Every Skylander `game` can use (its own and the earlier games'; the Minis from Trap Team on), one
// per character, in the catalog's order. No sidekick figures, vehicles, traps, items or creation
// crystals. An unknown game: every game's.
std::vector<Candidate> Roster(std::string_view game);

// A character's tier, 1 (cheap) to 3 (strong): a short table of Spyro's Adventure's Skylanders
// (the owner can tune it), 2 for every other one. A Skylander of an earlier game than `game` is a
// tier lower (an older toy), never below 1.
int Tier(std::string_view game, std::string_view character);
uint32_t StorePrice(std::string_view game, std::string_view character);
uint32_t BargainPrice(std::string_view game, std::string_view character);

// Whether a character may be one of the starter offers: tier 1 or 2 (no strong one for free).
bool StarterEligible(std::string_view game, std::string_view character);

enum class Shop : uint32_t { kStarter = 0, kStore = 1, kBargain = 2, kClaw = 3 };

// A shop's stock now: candidates of `roster` that are neither owned nor fallen (';' lists of
// names, any spelling), shuffled by `seed` and `round`, at most the shop's slots. The Bargain Bin
// takes tier 1 only; the starter offers are one per element (kStarterOffers different elements,
// from StarterEligible ones).
std::vector<Candidate> Stock(Shop shop, std::string_view game, const std::vector<Candidate>& roster,
                             std::string_view owned, std::string_view fallen, uint32_t seed, uint32_t round);

// The Skylander a claw win brings: any candidate neither owned nor fallen, chosen by `random`;
// empty when none is left.
std::string ClawPrize(const std::vector<Candidate>& roster, std::string_view owned, std::string_view fallen,
                      uint32_t random);

// Whether a claw stopped at `position` (0 to 1 on its swing) grabbed something.
bool ClawGrabs(float position);
// The claw's position `seconds` after it started: back and forth, a swing a second and a half,
// faster with each round so later tries are harder.
float ClawPosition(double seconds, uint32_t round);

// Whether the run is over: no Skylander owned is still standing, the starter has been taken (a
// run that never had one isn't over), and the credits buy nothing: neither the cheapest stock
// offered nor a claw try.
bool RunOver(std::string_view owned, std::string_view fallen, uint32_t credits, uint32_t cheapest_offer);

// The owned Skylanders still standing.
std::vector<std::string> Standing(std::string_view owned, std::string_view fallen);

}  // namespace skylanders::portal::skylocke
