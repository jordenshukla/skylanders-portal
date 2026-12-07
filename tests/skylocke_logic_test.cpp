// SkyLocke's shops, prices and claw (portal/skylocke_logic.h).

#include <set>
#include <string>
#include <vector>

#include "portal/run_logic.h"
#include "portal/skylocke_logic.h"
#include "test_util.h"

using namespace skylanders::portal;
using namespace skylanders::portal::skylocke;

namespace {
constexpr const char* kSsa = "Spyro's Adventure";

bool Has(const std::vector<Candidate>& v, const std::string& name) {
  for (const Candidate& c : v) {
    if (run::NameKey(c.name) == run::NameKey(name)) return true;
  }
  return false;
}
}  // namespace

int main() {
  // The roster: Spyro's Adventure's 32 characters, no items, sidekicks or later games.
  const std::vector<Candidate> roster = Roster(kSsa);
  CHECK(roster.size() == 32);
  CHECK(Has(roster, "Spyro") && Has(roster, "Wham-Shell") && Has(roster, "Zook"));
  CHECK(!Has(roster, "Anvil Rain") && !Has(roster, "Gill Runt") && !Has(roster, "Jet-Vac"));
  for (const Candidate& c : roster) CHECK(c.element != Element::kNone);
  CHECK(Roster("Giants").size() > roster.size());
  CHECK(Has(Roster("Giants"), "Jet-Vac"));

  // Tiers and prices.
  CHECK(Tier(kSsa, "Zap") == 1);
  CHECK(Tier(kSsa, "Chop Chop") == 2);
  CHECK(Tier(kSsa, "Stealth Elf") == 3);
  CHECK(Tier("Giants", "Stealth Elf") == 2);  // an older toy: a tier lower
  CHECK(Tier("Giants", "Zap") == 1);          // never below 1
  CHECK(Tier("Giants", "Jet-Vac") == 2);      // not in the table
  CHECK(StorePrice(kSsa, "Zap") == 300 && StorePrice(kSsa, "Hex") == 1000);
  CHECK(BargainPrice(kSsa, "Zap") == 150);
  CHECK(StarterEligible(kSsa, "Chop Chop") && !StarterEligible(kSsa, "Spyro"));

  // The starter offers: four, each of another element, none of tier 3, the same for the same seed
  // whatever the round, another set for another seed (most of the time).
  {
    const auto offers = Stock(Shop::kStarter, kSsa, roster, "", "", 1234, 0);
    CHECK(offers.size() == kStarterOffers);
    std::set<Element> elements;
    for (const Candidate& c : offers) {
      elements.insert(c.element);
      CHECK(Tier(kSsa, c.name) <= 2);
    }
    CHECK(elements.size() == kStarterOffers);
    const auto again = Stock(Shop::kStarter, kSsa, roster, "", "", 1234, 7);
    CHECK(again.size() == offers.size());
    for (size_t i = 0; i < offers.size() && i < again.size(); ++i) CHECK(offers[i].name == again[i].name);
    int differ = 0;
    for (uint32_t seed = 1; seed <= 10; ++seed) {
      differ += Stock(Shop::kStarter, kSsa, roster, "", "", seed, 0)[0].name != offers[0].name ? 1 : 0;
    }
    CHECK(differ >= 5);
  }

  // The Toy Store: six, none owned or fallen; the same stock in the same round, another in the next.
  {
    const std::string owned = "Chop Chop;Zap", fallen = "Spyro";
    const auto store = Stock(Shop::kStore, kSsa, roster, owned, fallen, 99, 3);
    CHECK(store.size() == kStoreSlots);
    CHECK(!Has(store, "Chop Chop") && !Has(store, "Zap") && !Has(store, "Spyro"));
    const auto same = Stock(Shop::kStore, kSsa, roster, owned, fallen, 99, 3);
    for (size_t i = 0; i < store.size(); ++i) CHECK(store[i].name == same[i].name);
    bool changed = false;
    const auto next = Stock(Shop::kStore, kSsa, roster, owned, fallen, 99, 4);
    for (size_t i = 0; i < store.size(); ++i) changed |= store[i].name != next[i].name;
    CHECK(changed);
    // A Skylander bought leaves the stock; the others stay where they were.
    const auto after = Stock(Shop::kStore, kSsa, roster, owned + ";" + store[0].name, fallen, 99, 3);
    CHECK(!Has(after, store[0].name));
    for (size_t i = 1; i < store.size(); ++i) CHECK(Has(after, store[i].name));
  }

  // The Bargain Bin: tier 1 only, three at most, and empty once all of them are gone.
  {
    const auto bin = Stock(Shop::kBargain, kSsa, roster, "", "", 5, 0);
    CHECK(bin.size() == kBargainSlots);
    for (const Candidate& c : bin) CHECK(Tier(kSsa, c.name) == 1);
    const std::string all_tier1 = "Boomer;Dino-Rang;Double Trouble;Slam Bam;Sonic Boom;Voodood;Warnado;Wham-Shell;Zap;Zook";
    CHECK(Stock(Shop::kBargain, kSsa, roster, all_tier1, "", 5, 0).empty());
  }

  // The claw: a prize neither owned nor fallen; nothing when none is left; the zone and the swing.
  {
    for (uint32_t r = 0; r < 50; ++r) {
      const std::string prize = ClawPrize(roster, "Spyro;Zap", "Hex", r * 7919u);
      CHECK(!prize.empty() && prize != "Spyro" && prize != "Zap" && prize != "Hex");
    }
    std::string everyone;
    for (const Candidate& c : roster) everyone = run::ListAdd(everyone, c.name);
    CHECK(ClawPrize(roster, everyone, "", 3).empty());
    CHECK(ClawGrabs(0.5f) && !ClawGrabs(0.1f) && !ClawGrabs(0.9f));
    CHECK(ClawPosition(0.0, 0) == 0.0f);
    CHECK(ClawPosition(0.75, 0) > 0.99f);   // the far end at half a swing
    CHECK(ClawPosition(1.5, 0) < 0.01f);    // back after a whole one
    CHECK(ClawPosition(0.75, 5) < 0.99f);   // faster in a later round: elsewhere by then
    for (double t = 0; t < 10; t += 0.13) CHECK(ClawPosition(t, 3) >= 0.0f && ClawPosition(t, 3) <= 1.0f);
  }

  // Level credits and challenges: 400 at Normal, more for each harder one, more damage taken.
  CHECK(LevelReward(0) == 400);
  CHECK(LevelReward(1) == 600 && LevelReward(2) == 900 && LevelReward(3) == 1400);
  CHECK(LevelReward(99) == LevelReward(kChallengeCount - 1));
  CHECK(kChallenges[0].damage_percent == 100);
  for (uint32_t c = 1; c < kChallengeCount; ++c) {
    CHECK(LevelReward(c) > LevelReward(c - 1));
    CHECK(kChallenges[c].damage_percent > kChallenges[c - 1].damage_percent);
  }

  // Standing and the end of a run.
  CHECK(Standing("Spyro;Zap;Hex", "Zap") == std::vector<std::string>({"Spyro", "Hex"}));
  CHECK(!RunOver("", "", 0, 0));                  // no starter taken yet
  CHECK(!RunOver("Spyro", "", 0, 0));             // still standing
  CHECK(RunOver("Spyro", "Spyro", 50, 150));      // nobody standing, nothing affordable
  CHECK(!RunOver("Spyro", "Spyro", 100, 150));    // a claw try left
  CHECK(!RunOver("Spyro", "Spyro", 99, 90));      // the Bargain Bin
  CHECK(RunOver("Spyro", "Spyro", 99, 0));        // nothing in stock, no claw try

  return Finish("skylocke_logic");
}
