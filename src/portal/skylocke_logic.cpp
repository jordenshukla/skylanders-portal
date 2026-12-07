#include "portal/skylocke_logic.h"

#include <algorithm>
#include <cmath>

#include "portal/figure_catalog.h"
#include "portal/run_logic.h"

namespace skylanders::portal::skylocke {
namespace {

constexpr std::string_view kGameOrder[] = {"Spyro's Adventure", "Giants",        "Swap Force",
                                           "Trap Team",         "SuperChargers", "Imaginators"};

int GameRank(std::string_view game) {
  for (size_t i = 0; i < std::size(kGameOrder); ++i) {
    if (kGameOrder[i] == game) return int(i);
  }
  return -1;
}

// Spyro's Adventure's tiers (a first guess, to tune by playing): the ones left out are tier 2.
constexpr std::string_view kTier1[] = {"Boomer",  "Dino-Rang", "Double Trouble", "Slam Bam", "Sonic Boom",
                                       "Voodood", "Warnado",   "Wham-Shell",     "Zap",      "Zook"};
constexpr std::string_view kTier3[] = {"Drobot", "Eruptor", "Ghost Roaster", "Hex",
                                       "Lightning Rod", "Spyro", "Stealth Elf", "Wrecking Ball"};

bool In(std::string_view character, std::span<const std::string_view> list) {
  const std::string key = run::NameKey(character);
  return std::any_of(list.begin(), list.end(), [&](std::string_view n) { return run::NameKey(n) == key; });
}

// The game a character first came in (the catalog is in release order), -1 if not known.
int HomeRank(std::string_view character) {
  const std::string key = run::NameKey(character);
  for (const SkylanderInfo& sky : AllSkylanders()) {
    if (run::IsRunCharacter(sky) && run::NameKey(CharacterName(sky)) == key) return GameRank(sky.game);
  }
  return -1;
}

Element ElementOfCharacter(std::string_view character) {
  const std::string key = run::NameKey(character);
  for (const SkylanderInfo& sky : AllSkylanders()) {
    if (run::IsRunCharacter(sky) && run::NameKey(CharacterName(sky)) == key) return FigureElement(sky);
  }
  return Element::kNone;
}

// A small, well-mixed random number generator (splitmix32), so a seed gives the same stock on every
// machine and in every build (std::shuffle's results differ between standard libraries).
uint32_t Mix(uint32_t x) {
  x += 0x9E3779B9u;
  x = (x ^ (x >> 16)) * 0x21F0AAADu;
  x = (x ^ (x >> 15)) * 0x735A2D97u;
  return x ^ (x >> 15);
}

struct Random {
  uint32_t state;
  uint32_t Next() { return state = Mix(state); }
  size_t Below(size_t n) { return n ? size_t(Next() % uint32_t(n)) : 0; }
};

template <typename T>
void Shuffle(std::vector<T>& v, Random& random) {
  for (size_t i = v.size(); i > 1; --i) std::swap(v[i - 1], v[random.Below(i)]);
}

bool Available(const Candidate& c, std::string_view owned, std::string_view fallen) {
  return !run::ListHas(owned, c.name) && !run::ListHas(fallen, c.name);
}

}  // namespace

std::vector<Candidate> Roster(std::string_view game) {
  std::vector<Candidate> out;
  for (const std::string& name : run::RunCharactersOf(game)) out.push_back({name, ElementOfCharacter(name)});
  return out;
}

int Tier(std::string_view game, std::string_view character) {
  int tier = 2;
  if (In(character, kTier1)) tier = 1;
  if (In(character, kTier3)) tier = 3;
  const int rank = GameRank(game), home = HomeRank(character);
  if (rank >= 0 && home >= 0 && home < rank) tier = std::max(1, tier - 1);
  return tier;
}

uint32_t StorePrice(std::string_view game, std::string_view character) {
  return kTierPrice[Tier(game, character)];
}

uint32_t BargainPrice(std::string_view game, std::string_view character) {
  return StorePrice(game, character) * kBargainPercent / 100;
}

bool StarterEligible(std::string_view game, std::string_view character) { return Tier(game, character) <= 2; }

std::vector<Candidate> Stock(Shop shop, std::string_view game, const std::vector<Candidate>& roster,
                             std::string_view owned, std::string_view fallen, uint32_t seed, uint32_t round) {
  // Each shop and round has its own order; the starter offers belong to the run, not a round.
  Random random{Mix(seed ^ Mix(uint32_t(shop) * 0x10001u + (shop == Shop::kStarter ? 0 : round)))};
  // Shuffled before owned and fallen ones are left out, so the order stays put: a Skylander bought
  // leaves its slot to the next in line and the others don't move.
  std::vector<Candidate> shuffled;
  for (const Candidate& c : roster) {
    if (shop == Shop::kBargain && Tier(game, c.name) != 1) continue;
    if (shop == Shop::kStarter && (!StarterEligible(game, c.name) || c.element == Element::kNone)) continue;
    shuffled.push_back(c);
  }
  Shuffle(shuffled, random);
  std::vector<Candidate> pool;
  for (const Candidate& c : shuffled) {
    if (Available(c, owned, fallen)) pool.push_back(c);
  }
  std::vector<Candidate> out;
  if (shop == Shop::kStarter) {
    // The first of each element in the shuffled pool: the elements come in a random order too.
    for (const Candidate& c : pool) {
      if (out.size() >= kStarterOffers) break;
      if (std::none_of(out.begin(), out.end(), [&](const Candidate& o) { return o.element == c.element; })) {
        out.push_back(c);
      }
    }
    return out;
  }
  const size_t slots = shop == Shop::kBargain ? kBargainSlots : shop == Shop::kStore ? kStoreSlots : 0;
  for (size_t i = 0; i < pool.size() && out.size() < slots; ++i) out.push_back(pool[i]);
  return out;
}

std::string ClawPrize(const std::vector<Candidate>& roster, std::string_view owned, std::string_view fallen,
                      uint32_t random) {
  std::vector<const Candidate*> left;
  for (const Candidate& c : roster) {
    if (Available(c, owned, fallen)) left.push_back(&c);
  }
  if (left.empty()) return {};
  return left[random % left.size()]->name;
}

uint32_t ClampChallenge(uint32_t challenge) { return std::min(challenge, kChallengeCount - 1); }

uint32_t LevelReward(uint32_t challenge) {
  return kLevelCredits * kChallenges[ClampChallenge(challenge)].reward_percent / 100;
}

bool ClawGrabs(float position) { return position >= kClawZoneStart && position <= kClawZoneEnd; }

float ClawPosition(double seconds, uint32_t round) {
  // A swing (there and back) of 1.5 s at first, 10 % shorter each round, never under 0.6 s.
  const double period = std::max(0.6, 1.5 * std::pow(0.9, double(std::min<uint32_t>(round, 20))));
  const double phase = std::fmod(std::max(0.0, seconds), period) / period;  // 0 to 1
  return float(phase < 0.5 ? phase * 2 : 2 - phase * 2);
}

std::vector<std::string> Standing(std::string_view owned, std::string_view fallen) {
  std::vector<std::string> out;
  for (const std::string& name : run::SplitList(owned)) {
    if (!run::ListHas(fallen, name)) out.push_back(name);
  }
  return out;
}

bool RunOver(std::string_view owned, std::string_view fallen, uint32_t credits, uint32_t cheapest_offer) {
  if (run::SplitList(owned).empty() || !Standing(owned, fallen).empty()) return false;
  return credits < kClawPrice && (cheapest_offer == 0 || credits < cheapest_offer);
}

}  // namespace skylanders::portal::skylocke
