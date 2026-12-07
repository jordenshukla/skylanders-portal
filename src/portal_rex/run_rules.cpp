#include "portal_rex/run_rules.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <atomic>

#include <rex/logging.h>

#include "dev/where.h"
#include "portal/figure_info.h"
#include "portal/run_logic.h"

REXCVAR_DEFINE_BOOL(run_soul_gems, false, "Portal",
                    "Soul Gem run: the portal menu puts on only the starters and the Skylanders freed in this run "
                    "(Soul Gems found, levels finished), one run for all six games (soul_gem_run.txt in the "
                    "figures folder)");
REXCVAR_DEFINE_INT32(run_team_size, 0, "Portal",
                     "In a level, each player puts on at most this many different Skylanders through "
                     "the portal menu (0: no limit; the hubs don't count)")
    .range(0, 6);
REXCVAR_DEFINE_BOOL(run_nuzlocke, false, "Portal",
                    "Nuzlocke: a Skylander that runs out of health has fallen for the rest of the run and the "
                    "portal menu won't put it on again (one run for all six games, soul_gem_run.txt in the "
                    "figures folder)");
REXCVAR_DEFINE_BOOL(run_skylocke, false, "Portal",
                    "SkyLocke: a Nuzlocke with shops. Only owned Skylanders can be played; levels finished "
                    "bring the credits that buy them in the portal menu's shop (the run is kept with the "
                    "game save where the game asks for that, else soul_gem_run.txt in the figures folder)");
REXCVAR_DECLARE(std::string, portal_menu_games);
REXCVAR_DECLARE(std::string, portal_figures_dir);

namespace skylanders::run {
namespace {

namespace logic = portal::run;
using Clock = std::chrono::steady_clock;

std::mutex g_mutex;  // the teams, the story levels and the run state below
logic::Teams g_teams;              // this level's teams
std::vector<std::string> g_story;  // this game's story levels

// The run file as last read or written, looked at again once a second at most (the cards ask
// every frame; another game may have written it before this one started).
struct RunFile {
  std::filesystem::path path;
  logic::RunState state;
  std::filesystem::file_time_type time{};
  Clock::time_point checked{};
  bool read = false;
  bool readable = true;  // false: the file is there but couldn't be opened; `state` is the last one read
  uint64_t generation = 0;  // goes up whenever `state` changes (the cards' cache)
};
RunFile g_file;

// This game: the last of the portal menu's games (each game lists the ones before it and itself);
// "" when the list is empty, and then every game's starters count (run_logic.h).
std::string ThisGame() {
  const std::vector<std::string> games = logic::SplitList(REXCVAR_GET(portal_menu_games));
  return games.empty() ? std::string() : games.back();
}

// A run per game save (RunsPerSave): the folder of the save being played, empty until the game opened
// one. g_save_mutex.
std::atomic<bool> g_per_save{false};
std::mutex g_save_mutex;
std::filesystem::path g_save_folder;

std::filesystem::path SaveFolder() {
  std::lock_guard lock(g_save_mutex);
  return g_save_folder;
}

// Whether the run waits for the game to say which save it plays (no run to read or write yet).
bool WaitingForSave() { return g_per_save.load() && SaveFolder().empty(); }

std::filesystem::path RunFilePath() {
  if (g_per_save.load()) {
    const std::filesystem::path folder = SaveFolder();
    return folder.empty() ? std::filesystem::path() : folder / "challenge_run.txt";
  }
  const std::string dir = REXCVAR_GET(portal_figures_dir);
  if (dir.empty()) return {};
  return std::filesystem::path(std::u8string(dir.begin(), dir.end())) / "soul_gem_run.txt";
}

// g_file up to date (g_mutex held).
const logic::RunState& State() {
  // Once a second at most (the cards ask in every frame): the path from the setting only then.
  const Clock::time_point now = Clock::now();
  if (g_file.read && now - g_file.checked < std::chrono::seconds(1)) return g_file.state;
  g_file.checked = now;
  const std::filesystem::path path = RunFilePath();
  if (WaitingForSave()) {
    // No save played yet: no run either, and nothing may be written (readable = false).
    if (g_file.readable || !g_file.read) {
      g_file.state = {};
      ++g_file.generation;
    }
    g_file.path.clear();
    g_file.read = true;
    g_file.readable = false;
    return g_file.state;
  }
  std::error_code ec;
  const auto time = path.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(path, ec);
  if (g_file.read && g_file.readable && path == g_file.path &&
      (ec ? std::filesystem::file_time_type{} : time) == g_file.time) {
    return g_file.state;
  }
  logic::RunState state;
  if (!ec && !path.empty()) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
      // There but not readable right now (a virus scan, another program): keep the last state and try
      // again in a second; an empty run here would be written back over the file at the next find.
      if (g_file.readable) REXLOG_WARN("Run: the run file can't be read right now, trying again");
      if (path != g_file.path) {  // another folder: nothing known of its run yet
        g_file.state = {};
        ++g_file.generation;
      }
      g_file.path = path;
      g_file.read = true;  // the once-a-second check above applies
      g_file.readable = false;
      return g_file.state;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    state = logic::ParseRunState(text);
  }
  g_file.path = path;
  g_file.time = ec ? std::filesystem::file_time_type{} : time;
  g_file.read = true;
  g_file.readable = true;
  g_file.state = std::move(state);
  ++g_file.generation;
  return g_file.state;
}

// Writes `state` as the run file, through a temporary file (g_mutex held). Kept for the session
// even when there's no folder or the write fails.
void Write(const logic::RunState& state) {
  if (WaitingForSave()) {
    REXLOG_WARN("Run: no game save loaded yet, the change isn't kept");
    return;
  }
  g_file.state = state;
  g_file.read = true;
  g_file.readable = true;
  ++g_file.generation;
  g_file.path = RunFilePath();
  if (g_file.path.empty()) return;
  std::error_code ec;
  const std::filesystem::path temp = std::filesystem::path(g_file.path) += ".new";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out << logic::FormatRunState(state);
    // Checked after the close: a full disk shows only when the buffer goes out, and a cut-off file
    // renamed over the run would lose every Skylander freed in all six games.
    out.close();
    if (!out) {
      REXLOG_WARN("Run: could not write the run file next to the figures");
      std::filesystem::remove(temp, ec);
      return;
    }
  }
  // A virus scan or another program may hold the file for a moment: three tries.
  for (int attempt = 0; attempt < 3; ++attempt) {
    std::filesystem::rename(temp, g_file.path, ec);
    if (!ec) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (ec) REXLOG_WARN("Run: could not keep the run file ({})", ec.message());
  g_file.time = std::filesystem::last_write_time(g_file.path, ec);
  g_file.checked = Clock::now();
}

// The cards ask for every figure in every frame: each figure's character key once (empty for one
// the run doesn't lock), and the keys the run lets on (starters, freed) again only when the run's
// list or portal_menu_games changed.
struct Cache {
  std::unordered_map<const portal::SkylanderInfo*, std::string> key_of;
  std::unordered_map<const portal::SkylanderInfo*, bool> mini_of;  // IsMiniToy, once per figure
  uint64_t generation = 0;
  std::string games;
  bool built = false;
  std::unordered_set<std::string> open_keys;
  std::unordered_set<std::string> fallen_keys;  // Nuzlocke: the run's fallen characters
  std::unordered_set<std::string> owned_keys;   // SkyLocke: the run's owned characters
  Clock::time_point games_checked{};  // portal_menu_games looked at (once a second)
  bool sidekicks_are_minis = false;     // this game takes the sidekick figures as Minis (Trap Team on)
};
Cache g_cache;  // UI thread

const std::string& KeyOf(const portal::SkylanderInfo& sky) {
  auto it = g_cache.key_of.find(&sky);
  if (it == g_cache.key_of.end()) {
    const std::string_view character = portal::CharacterName(sky);
    const bool run = logic::IsRunCharacter(sky) || logic::IsMiniSidekick(sky);
    it = g_cache.key_of.emplace(&sky, run ? logic::NameKey(character) : std::string()).first;
  }
  return it->second;
}

// g_mutex held.
void RefreshOpen() {
  const logic::RunState& state = State();
  // The games' list once a second (a string copy per card per frame otherwise).
  const Clock::time_point now = Clock::now();
  if (g_cache.built && g_file.generation == g_cache.generation && now - g_cache.games_checked < std::chrono::seconds(1)) {
    return;
  }
  g_cache.games_checked = now;
  std::string games = REXCVAR_GET(portal_menu_games);
  if (g_cache.built && g_file.generation == g_cache.generation && games == g_cache.games) return;
  const std::string& open = state.open;
  g_cache.open_keys.clear();
  for (const std::string_view name : logic::StartersOf(ThisGame())) g_cache.open_keys.insert(logic::NameKey(name));
  // A run file from before the fix keeps Imaginators' gem code names ("WeedWhacker" for Ambush).
  for (const std::string& name : logic::SplitList(open)) {
    const std::string_view sensei = logic::SenseiOfGemCode(name);
    g_cache.open_keys.insert(logic::NameKey(sensei.empty() ? std::string_view(name) : sensei));
  }
  g_cache.fallen_keys.clear();
  for (const std::string& name : logic::SplitList(state.fallen)) g_cache.fallen_keys.insert(logic::NameKey(name));
  g_cache.owned_keys.clear();
  for (const std::string& name : logic::SplitList(state.owned)) g_cache.owned_keys.insert(logic::NameKey(name));
  g_cache.sidekicks_are_minis = logic::SidekicksAreMinis(games);
  g_cache.generation = g_file.generation;
  g_cache.games = std::move(games);
  g_cache.built = true;
}

// SetCrystalClassProvider (any thread), and per class number its Senseis' names and its name once
// the provider knew them (the game's class table doesn't change while it runs; UI thread).
std::mutex g_crystal_mutex;
CrystalClassProvider g_crystal_provider;
struct KnownClass {
  std::vector<std::string> senseis;  // CharacterName
  std::string name_en;
  std::string name_de;
};
std::unordered_map<uint8_t, KnownClass> g_crystal_classes;

// The class of a creation crystal whose Imaginator is locked in this run, else null. UI thread.
const KnownClass* LockedCrystalClass(const portal::SkylanderInfo& sky, const portal::FigureStats* stats) {
  if (!REXCVAR_GET(run_soul_gems) || !stats || !stats->creation_class || sky.category != "Creation Crystals") {
    return nullptr;
  }
  const uint8_t number = *stats->creation_class;
  auto known = g_crystal_classes.find(number);
  if (known == g_crystal_classes.end()) {
    CrystalClassProvider provider;
    {
      std::lock_guard lock(g_crystal_mutex);
      provider = g_crystal_provider;
    }
    if (!provider) return nullptr;
    std::optional<CrystalClass> found = provider(number);
    // Nothing yet (the game's files still loading, or a number no class has): free, asked again.
    if (!found || found->senseis.empty()) return nullptr;
    KnownClass entry{{}, std::move(found->name_en), std::move(found->name_de)};
    for (const uint16_t id : found->senseis) {
      if (const portal::SkylanderInfo* sensei = portal::FindSkylander(id, 0)) {
        entry.senseis.emplace_back(portal::CharacterName(*sensei));
      }
    }
    known = g_crystal_classes.emplace(number, std::move(entry)).first;
  }
  std::lock_guard lock(g_mutex);
  RefreshOpen();
  return logic::CrystalLocked(true, known->second.senseis, g_cache.open_keys) ? &known->second : nullptr;
}

}  // namespace

void SetStoryLevels(std::vector<std::string> levels) {
  std::lock_guard lock(g_mutex);
  g_story = std::move(levels);
}

bool PermadeathOn() { return REXCVAR_GET(run_nuzlocke) || REXCVAR_GET(run_skylocke); }

bool SkyLockeOn() { return REXCVAR_GET(run_skylocke); }

bool Fallen(const portal::SkylanderInfo& sky) {
  if (!PermadeathOn()) return false;
  const std::string& key = KeyOf(sky);
  if (key.empty()) return false;
  std::lock_guard lock(g_mutex);
  RefreshOpen();
  return g_cache.fallen_keys.contains(key);
}

bool Locked(const portal::SkylanderInfo& sky) {
  if (Fallen(sky)) return true;
  // SkyLocke: only the ones bought or won (a Mini's toy is a companion before Trap Team, free).
  if (SkyLockeOn()) {
    const std::string& key = KeyOf(sky);
    if (!key.empty()) {
      std::lock_guard lock(g_mutex);
      RefreshOpen();
      const bool companion = !g_cache.sidekicks_are_minis && logic::IsMiniToy(sky);
      if (!companion && !g_cache.owned_keys.contains(key)) return true;
    }
  }
  if (!REXCVAR_GET(run_soul_gems)) return false;
  const std::string& key = KeyOf(sky);
  if (key.empty()) return false;
  std::lock_guard lock(g_mutex);
  RefreshOpen();
  // A Mini's toy (a sidekick figure, a Mini, a variant of one) is a companion in the games with
  // sidekicks, free like the traps and vehicles.
  if (!g_cache.sidekicks_are_minis) {
    auto mini = g_cache.mini_of.find(&sky);
    if (mini == g_cache.mini_of.end()) mini = g_cache.mini_of.emplace(&sky, logic::IsMiniToy(sky)).first;
    if (mini->second) return false;
  }
  return !g_cache.open_keys.contains(key);
}

bool LockedMessage(const portal::SkylanderInfo& sky, bool german, std::string& why) {
  if (!Locked(sky)) return false;
  const std::string name(portal::CharacterName(sky));
  if (Fallen(sky)) {
    why = german ? fmt::format("{} ist in diesem Durchlauf gefallen.", name)
                 : fmt::format("{} has fallen in this run.", name);
    return true;
  }
  if (SkyLockeOn() && !logic::NameKey(name).empty()) {
    std::lock_guard lock(g_mutex);
    if (!logic::ListHas(State().owned, name)) {
      why = german ? fmt::format("{} geh\xC3\xB6rt dir noch nicht: Kauf ihn im Shop (Optionen).", name)
                   : fmt::format("You don't own {} yet: buy it in the shops (Options).", name);
      return true;
    }
  }
  // What frees this one: a Skylander with a Soul Gem in this game only by it (never a level's reward),
  // the others only by levels.
  std::string game;
  {
    std::lock_guard lock(g_mutex);
    game = ThisGame();
  }
  if (logic::HasSoulGem(game, name)) {
    why = german ? fmt::format("{} ist in diesem Durchlauf noch gesperrt: Finde den Seelenstein.", name)
                 : fmt::format("{} is locked in this run: find the Soul Gem.", name);
  } else {
    why = german ? fmt::format("{} ist in diesem Durchlauf noch gesperrt: Schlie\xC3\x9F"
                               "e Level zum ersten Mal ab.",
                               name)
                 : fmt::format("{} is locked in this run: finish levels for the first time.", name);
  }
  return true;
}

void SetCrystalClassProvider(CrystalClassProvider provider) {
  std::lock_guard lock(g_crystal_mutex);
  g_crystal_provider = std::move(provider);
}

bool CrystalLocked(const portal::SkylanderInfo& sky, const portal::FigureStats* stats) {
  return LockedCrystalClass(sky, stats) != nullptr;
}

bool CrystalLockedMessage(const portal::SkylanderInfo& sky, const portal::FigureStats* stats, bool german,
                          std::string& why) {
  const KnownClass* c = LockedCrystalClass(sky, stats);
  if (!c) return false;
  // A Sensei comes free by its Soul Gem or, without one in this game, with a first level finish.
  why = german ? fmt::format("Dieser Imaginator ist in diesem Durchlauf noch gesperrt: Er braucht einen freien "
                             "{}-Sensei.",
                             c->name_de)
               : fmt::format("This Imaginator is locked in this run: it needs a free {} Sensei.", c->name_en);
  return true;
}

bool InPlay() { return !logic::IsHubLevel(dev::CurrentLevel()); }

bool KeepsTiredOut() { return REXCVAR_GET(run_team_size) > 0 || REXCVAR_GET(run_soul_gems) || PermadeathOn(); }

bool TeamRefuses(uint32_t user, const portal::SkylanderInfo& lead, bool german, std::string& why) {
  const int32_t size = REXCVAR_GET(run_team_size);
  if (size <= 0) return false;
  const std::string key = logic::NameKey(portal::CharacterName(lead));
  std::lock_guard lock(g_mutex);
  g_teams.Follow(dev::CurrentLevel());
  if (!g_teams.Refuses(user, key, size_t(size))) return false;
  why = german ? fmt::format("Dein Team f\xC3\xBCr dieses Level ist voll ({}): Spiel einen von ihnen.", size)
               : fmt::format("Your team for this level is full ({}): play one of them.", size);
  return true;
}

void Placed(uint32_t user, const portal::SkylanderInfo& lead) {
  const int32_t size = REXCVAR_GET(run_team_size);
  if (size <= 0) return;
  const std::string key = logic::NameKey(portal::CharacterName(lead));
  std::lock_guard lock(g_mutex);
  g_teams.Follow(dev::CurrentLevel());
  if (g_teams.Add(user, key)) {
    REXLOG_INFO("Run: player {}'s team in {}: {} of {}", user + 1, g_teams.level(), g_teams.Count(user), size);
  }
}

bool SoulGemFound(std::string_view skylander, bool from_save) {
  if (!REXCVAR_GET(run_soul_gems) || logic::NameKey(skylander).empty()) return false;
  // A movie in a hub can be one watched again; a gem's bit in the save comes only from a pickup (Swap
  // Force has two gems in its hub, Woodburrow).
  if (const std::string level = dev::CurrentLevel(); !from_save && logic::IsHubLevel(level)) {
    REXLOG_INFO("Run: {}'s Soul Gem in {} not counted (a hub, the gems are found in levels)", skylander,
                level.empty() ? std::string("no level yet") : level);
    return false;
  }
  std::lock_guard lock(g_mutex);
  logic::RunState state = State();
  if (!g_file.readable) {
    REXLOG_WARN("Run: {}'s Soul Gem not saved, the run file can't be read right now", skylander);
    return false;
  }
  if (logic::IsStarter(ThisGame(), skylander) || logic::ListHas(state.open, skylander)) return false;
  state.open = logic::ListAdd(state.open, skylander);
  // The run was played in this game: its starters stay free in the games after it (run_logic.h WithStarters).
  state.open = logic::WithStarters(state.open, ThisGame());
  Write(state);
  REXLOG_INFO("Run: {}'s Soul Gem found, {} free in this run", skylander, logic::SplitList(state.open).size());
  return true;
}

// ---- SkyLocke ----

namespace {

std::atomic<uint32_t> g_pending_credits{0};  // picked up, not written yet

// The state with the credits not written yet in it, and a seed (g_mutex held). Write() it to keep
// both.
logic::RunState SkyLockeState() {
  logic::RunState state = State();
  const uint64_t credits = uint64_t(state.credits) + g_pending_credits.exchange(0);
  state.credits = uint32_t(std::min<uint64_t>(credits, 0xFFFFFFFFu));
  while (state.seed == 0) state.seed = std::random_device{}();
  return state;
}

// The challenge each level was started at (the one chosen when it began), so a level is paid at the
// challenge it was played at even if the choice changed in the middle. g_challenge_mutex.
std::mutex g_challenge_mutex;
std::unordered_map<std::string, uint32_t> g_level_challenge;

// The challenge `level` is paid at: the one it started at, else the one chosen now (g_mutex held).
uint32_t ChallengeOf(std::string_view level, const logic::RunState& state) {
  std::lock_guard lock(g_challenge_mutex);
  auto it = g_level_challenge.find(std::string(level));
  return portal::skylocke::ClampChallenge(it != g_level_challenge.end() ? it->second : state.challenge);
}

// The shops' level key: a first finish in SkyLocke is the run's `done` too, so a level played again
// doesn't restock (with a Soul Gem run, LevelFinished adds it itself). A first finish also pays the
// level's credits, at the challenge it was played at. The credits paid (0: not a first finish).
uint32_t RestockAfter(std::string_view level, uint32_t* challenge) {
  const std::string game = ThisGame();
  std::lock_guard lock(g_mutex);
  if (!g_file.readable || game.empty()) return 0;
  logic::RunState state = SkyLockeState();
  if (!logic::FirstFinish(game, level, state.done)) {
    Write(state);  // the credits at least
    return 0;
  }
  ++state.round;
  if (!REXCVAR_GET(run_soul_gems)) state.done = logic::ListAdd(state.done, logic::LevelKey(game, level));
  const uint32_t played_at = ChallengeOf(level, state);
  const uint32_t reward = portal::skylocke::LevelReward(played_at);
  state.credits = uint32_t(std::min<uint64_t>(uint64_t(state.credits) + reward, 0xFFFFFFFFu));
  if (challenge) *challenge = played_at;
  Write(state);
  REXLOG_INFO("SkyLocke: {} finished for the first time at challenge {}: +{} credits ({}), the shops restock "
              "(round {})",
              level, played_at, reward, state.credits, state.round);
  return reward;
}

std::vector<Offer> OffersOf(portal::skylocke::Shop shop, const logic::RunState& state) {
  namespace sl = portal::skylocke;
  std::vector<Offer> out;
  if (shop == sl::Shop::kClaw) return out;
  // The free starter only at the start, the shops only after it.
  if ((shop == sl::Shop::kStarter) != state.owned.empty()) return out;
  const std::string game = ThisGame();
  // The menu asks every frame, and a stock walks the catalog for each Skylander: kept until anything
  // it depends on changes.
  struct Cached {
    std::string key;
    std::vector<Offer> offers;
  };
  static Cached cached[4];
  const std::string key = game + '\n' + state.owned + '\n' + state.fallen + '\n' + std::to_string(state.seed) +
                          '\n' + std::to_string(state.round);
  Cached& entry = cached[size_t(shop) & 3];
  if (entry.key == key) return entry.offers;
  static std::string roster_game;
  static std::vector<sl::Candidate> roster;
  if (roster.empty() || roster_game != game) {
    roster = sl::Roster(game);
    roster_game = game;
  }
  for (const sl::Candidate& c : sl::Stock(shop, game, roster, state.owned, state.fallen, state.seed, state.round)) {
    const uint32_t price = shop == sl::Shop::kStarter ? 0
                           : shop == sl::Shop::kBargain ? sl::BargainPrice(game, c.name)
                                                        : sl::StorePrice(game, c.name);
    out.push_back({c.name, c.element, price, sl::Tier(game, c.name)});
  }
  entry = {key, out};
  return out;
}

}  // namespace

void AddCredits(uint32_t amount) {
  if (!SkyLockeOn() || amount == 0) return;
  g_pending_credits.fetch_add(amount);
}

void FlushCredits() {
  if (g_pending_credits.load() == 0) return;
  std::lock_guard lock(g_mutex);
  if (!g_file.readable) return;
  Write(SkyLockeState());
}

uint32_t Credits() {
  std::lock_guard lock(g_mutex);
  const uint64_t credits = uint64_t(State().credits) + g_pending_credits.load();
  return uint32_t(std::min<uint64_t>(credits, 0xFFFFFFFFu));
}

std::vector<Offer> ShopOffers(portal::skylocke::Shop shop) {
  std::lock_guard lock(g_mutex);
  logic::RunState state = State();
  if (!g_file.readable) return {};  // no save loaded yet (or the file can't be read): nothing to sell
  if (state.seed == 0) {  // a seed now, so the offers shown are the ones bought
    state = SkyLockeState();
    Write(state);
  }
  return OffersOf(shop, state);
}

std::vector<std::string> OwnedNames() {
  std::lock_guard lock(g_mutex);
  return logic::SplitList(State().owned);
}

BuyResult Buy(portal::skylocke::Shop shop, std::string_view name) {
  std::lock_guard lock(g_mutex);
  if (!g_file.readable) return BuyResult::kGone;
  logic::RunState state = SkyLockeState();
  for (const Offer& offer : OffersOf(shop, state)) {
    if (logic::NameKey(offer.name) != logic::NameKey(name)) continue;
    if (state.credits < offer.price) return BuyResult::kNotEnough;
    state.credits -= offer.price;
    state.owned = logic::ListAdd(state.owned, offer.name);
    Write(state);
    REXLOG_INFO("SkyLocke: {} bought for {} ({} credits left, {} owned)", offer.name, offer.price, state.credits,
                logic::SplitList(state.owned).size());
    return BuyResult::kBought;
  }
  return BuyResult::kGone;
}

bool PayClaw() {
  std::lock_guard lock(g_mutex);
  if (!g_file.readable) return false;
  logic::RunState state = SkyLockeState();
  if (state.credits < portal::skylocke::kClawPrice) return false;
  state.credits -= portal::skylocke::kClawPrice;
  Write(state);
  return true;
}

std::string ClawStopped(float position) {
  namespace sl = portal::skylocke;
  if (!sl::ClawGrabs(position)) {
    REXLOG_INFO("SkyLocke: the claw missed ({:.2f})", position);
    return {};
  }
  std::lock_guard lock(g_mutex);
  if (!g_file.readable) return {};
  logic::RunState state = SkyLockeState();
  const std::string prize = sl::ClawPrize(sl::Roster(ThisGame()), state.owned, state.fallen, std::random_device{}());
  if (prize.empty()) return {};
  state.owned = logic::ListAdd(state.owned, prize);
  Write(state);
  REXLOG_INFO("SkyLocke: the claw won {} ({:.2f})", prize, position);
  return prize;
}

uint32_t Round() {
  std::lock_guard lock(g_mutex);
  return State().round;
}

bool RunIsOver() {
  if (!SkyLockeOn()) return false;
  std::lock_guard lock(g_mutex);
  logic::RunState state = State();  // read only: the credits not written yet stay pending
  state.credits = uint32_t(std::min<uint64_t>(uint64_t(state.credits) + g_pending_credits.load(), 0xFFFFFFFFu));
  uint32_t cheapest = 0;
  for (const auto shop : {portal::skylocke::Shop::kStore, portal::skylocke::Shop::kBargain}) {
    for (const Offer& offer : OffersOf(shop, state)) {
      if (cheapest == 0 || offer.price < cheapest) cheapest = offer.price;
    }
  }
  return portal::skylocke::RunOver(state.owned, state.fallen, state.credits, cheapest);
}

std::vector<std::string> LevelFinished(std::string_view level, uint32_t* credits, uint32_t* challenge) {
  std::vector<std::string> freed;
  if (credits) *credits = 0;
  if (SkyLockeOn()) {
    const uint32_t paid = RestockAfter(level, challenge);
    if (credits) *credits = paid;
  }
  if (!REXCVAR_GET(run_soul_gems)) return freed;
  const std::string game = ThisGame();
  std::lock_guard lock(g_mutex);
  logic::RunState state = State();
  if (!g_file.readable) {
    REXLOG_WARN("Run: {} finished, but the run file can't be read right now", level);
    return freed;
  }
  if (game.empty() || !logic::FirstFinish(game, level, state.done)) return freed;
  // The ones still locked, spread over the story levels not done yet (this one counted).
  const std::vector<std::string> candidates = logic::RewardCandidates(game);
  size_t left = 0;
  for (const std::string& name : candidates) left += logic::ListHas(state.open, name) ? 0 : 1;
  size_t levels_left = 0;
  for (const std::string& story : g_story) {
    if (logic::IsHubLevel(story)) continue;  // never finished
    levels_left += logic::ListHas(state.done, logic::LevelKey(game, story)) ? 0 : 1;
  }
  const size_t count = g_story.empty() ? std::min<size_t>(left, 1) : logic::RewardCount(left, std::max<size_t>(levels_left, 1));
  std::random_device random;
  for (size_t i = 0; i < count; ++i) {
    const std::string name = logic::PickReward(candidates, state.open, random());
    if (name.empty()) break;
    state.open = logic::ListAdd(state.open, name);
    freed.push_back(name);
  }
  state.done = logic::ListAdd(state.done, logic::LevelKey(game, level));
  state.open = logic::WithStarters(state.open, game);  // this game's starters stay free later (WithStarters)
  Write(state);
  REXLOG_INFO("Run: {} finished for the first time: {} freed ({} still locked, {} story levels to go)", level,
              freed.size(), left - freed.size(), levels_left > 0 ? levels_left - 1 : 0);
  return freed;
}

bool SkylanderFell(const portal::SkylanderInfo& sky) {
  if (!PermadeathOn() || KeyOf(sky).empty()) return false;
  const std::string name(portal::CharacterName(sky));
  std::lock_guard lock(g_mutex);
  logic::RunState state = State();
  if (!g_file.readable) {
    REXLOG_WARN("Run: {} fell, but the run file can't be read right now", name);
    return false;
  }
  if (logic::ListHas(state.fallen, name)) return false;
  state.fallen = logic::ListAdd(state.fallen, name);
  Write(state);
  REXLOG_INFO("Run: {} has fallen ({} fallen in this run)", name, logic::SplitList(state.fallen).size());
  return true;
}

std::string ReviveLast() {
  std::lock_guard lock(g_mutex);
  logic::RunState state = State();
  if (!g_file.readable) return {};
  std::string name;
  state.fallen = logic::ListRemoveLast(state.fallen, &name);
  if (name.empty()) return {};
  Write(state);
  REXLOG_INFO("Run: {} revived ({} fallen in this run)", name, logic::SplitList(state.fallen).size());
  return name;
}

std::string LastFallen() {
  std::lock_guard lock(g_mutex);
  const std::vector<std::string> fallen = logic::SplitList(State().fallen);
  return fallen.empty() ? std::string() : fallen.back();
}

size_t FallenCount() {
  std::lock_guard lock(g_mutex);
  return logic::SplitList(State().fallen).size();
}

void NewRun() {
  std::lock_guard lock(g_mutex);
  g_pending_credits.store(0);
  {
    std::lock_guard challenge_lock(g_challenge_mutex);
    g_level_challenge.clear();
  }
  Write({});
  REXLOG_INFO("Run: a new run for all six games, only the starters and nobody fallen ({})",
              ThisGame().empty() ? "every game's" : ThisGame());
}

void RunsPerSave() { g_per_save.store(true); }

void PlayingSave(const std::filesystem::path& folder) {
  if (folder.empty()) return;
  {
    std::lock_guard lock(g_save_mutex);
    if (g_save_folder == folder) return;
    g_save_folder = folder;
  }
  {
    std::lock_guard lock(g_mutex);
    g_file.checked = {};  // read the new save's run at the next look
  }
  {
    std::lock_guard lock(g_challenge_mutex);
    g_level_challenge.clear();
  }
  g_pending_credits.store(0);
  std::error_code ec;
  const std::u8string utf8 = folder.u8string();
  REXLOG_INFO("Run: playing the save in {} ({})", std::string(utf8.begin(), utf8.end()),
              std::filesystem::exists(folder / "challenge_run.txt", ec) ? "its run goes on" : "a new run");
}

bool SaveLoaded() { return !WaitingForSave(); }

uint32_t ChosenChallenge() {
  std::lock_guard lock(g_mutex);
  return portal::skylocke::ClampChallenge(State().challenge);
}

void ChooseChallenge(uint32_t challenge) {
  challenge = portal::skylocke::ClampChallenge(challenge);
  std::lock_guard lock(g_mutex);
  if (!g_file.readable) return;
  logic::RunState state = SkyLockeState();
  if (state.challenge == challenge) return;
  state.challenge = challenge;
  Write(state);
  REXLOG_INFO("SkyLocke: challenge {} chosen for the next levels", challenge);
}

std::optional<uint32_t> LevelChallenge() {
  if (!SkyLockeOn() || !InPlay()) return std::nullopt;
  const std::string level = dev::CurrentLevel();
  std::lock_guard lock(g_challenge_mutex);
  auto it = g_level_challenge.find(level);
  return it == g_level_challenge.end() ? std::nullopt : std::optional<uint32_t>(it->second);
}

uint32_t DamagePercentNow() {
  // The game thread, every frame: the run file is only read when the level changes.
  static std::string followed;  // the level the challenge was taken for
  static uint32_t percent = 100;
  if (!SkyLockeOn()) return 100;
  const std::string level = dev::CurrentLevel();
  if (level != followed) {
    followed = level;
    percent = 100;
    if (!logic::IsHubLevel(level)) {
      uint32_t challenge = 0;
      {
        std::lock_guard lock(g_mutex);
        challenge = portal::skylocke::ClampChallenge(State().challenge);
      }
      std::lock_guard lock(g_challenge_mutex);
      // Each time a level starts it takes the challenge chosen then; a change in the middle waits.
      g_level_challenge.insert_or_assign(level, challenge);
      percent = portal::skylocke::kChallenges[challenge].damage_percent;
      REXLOG_INFO("SkyLocke: {} starts at challenge {} ({} % damage taken)", level, challenge, percent);
    }
  }
  return percent;
}

size_t FoundCount() {
  std::lock_guard lock(g_mutex);
  return logic::SplitList(State().open).size();
}

}  // namespace skylanders::run
