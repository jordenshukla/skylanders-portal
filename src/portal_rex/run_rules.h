#pragma once
// Rules for a run, off by default (Core of Light #71 and #52). The plain logic is
// portal/run_logic.h (unit-tested); this adds the settings, the current level, the run file and the
// messages.
// - Soul Gem run (run_soul_gems), as the owner described it (2026-11-13) and the idea's author
//   settled on #71: the game's starters at first; a Soul Gem found frees its Skylander; the
//   Skylanders the game has no Soul Gem for come with the levels finished for the first time,
//   spread over the story (all free by the last story level) and picked at random; a level played
//   again brings nothing. One run for all six games: soul_gem_run.txt in the figures folder they
//   share keeps who is free and which levels are done, so the Skylanders freed in one game stay
//   free in the next. Traps, vehicles and items aren't locked, nor the sidekicks where they are
//   companions (before Trap Team); from Trap Team on the Minis are (2026-12-02). A Soul Gem found
//   in a hub doesn't count (the gems are in levels; a hub could show a Soul Gem's movie for other
//   reasons).
// - Team size (run_team_size, 0 = off, 1 to 6): in a level, each player puts on at most that many
//   different Skylanders (a placement is one member, a swapper's two halves too); the teams start
//   empty when the level changes (dev/where.h), and the hubs don't count.
// Not yet: real toys on a real portal (they reach the game without the menu), a pool per player in
// co-op. UI thread, but SetStoryLevels.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <rex/cvar.h>

#include "portal/figure_catalog.h"
#include "portal/figure_stats.h"
#include "portal/skylocke_logic.h"

REXCVAR_DECLARE(bool, run_soul_gems);
REXCVAR_DECLARE(int32_t, run_team_size);
REXCVAR_DECLARE(bool, run_nuzlocke);
REXCVAR_DECLARE(bool, run_skylocke);

namespace skylanders::run {

// This game's story levels as dev/where.h names them (from the game's own level table), set once
// before the game runs: a first finish spreads the locked Skylanders over the ones not done yet.
// Without them, a first finish frees one.
void SetStoryLevels(std::vector<std::string> levels);

// Whether a figure is locked in this Soul Gem run (a Skylander that is neither a starter nor freed
// yet). Items, companions and figures the catalog can't name a character for are never locked.
// Cheap enough for every card in every frame (the run file is looked at once a second at most).
bool Locked(const portal::SkylanderInfo& sky);

// Locked, with the player's message (English or German as the menu).
bool LockedMessage(const portal::SkylanderInfo& sky, bool german, std::string& why);

// Imaginators' creation crystals in a Soul Gem run (Core of Light #71, run_logic.h CrystalLocked): an
// Imaginator can be played once a Sensei of its battle class is free. The game says which Senseis
// teach a crystal's class (FigureStats::creation_class, the game's own number) and the class's
// name; nothing (or no Senseis) while its files aren't read, and then no crystal is locked. Any
// thread; the provider must not block.
struct CrystalClass {
  std::vector<uint16_t> senseis;  // toy ids
  std::string name_en;
  std::string name_de;
};
using CrystalClassProvider = std::function<std::optional<CrystalClass>(uint8_t creation_class)>;
void SetCrystalClassProvider(CrystalClassProvider provider);

// Whether a creation crystal's Imaginator is locked in this run; `stats` from the crystal's file
// (null: not known, free). Other figures: false.
bool CrystalLocked(const portal::SkylanderInfo& sky, const portal::FigureStats* stats);

// CrystalLocked, with the player's message.
bool CrystalLockedMessage(const portal::SkylanderInfo& sky, const portal::FigureStats* stats, bool german,
                          std::string& why);

// Whether the player is in a level now (not a hub, not before the first level).
bool InPlay();

// Whether a Skylander out of health stays off the portal until the level ends: with a team size per
// level, and in a Soul Gem run (the owner's yes, 2026-11-13, after the idea's video on #71: a
// knocked-out Skylander rests until it can be summoned again).
bool KeepsTiredOut();

// Whether `user`'s team for this level is full for a placement led by `lead` (its first figure);
// `why` gets the message.
bool TeamRefuses(uint32_t user, const portal::SkylanderInfo& lead, bool german, std::string& why);

// A placement led by `lead` went on for `user`: one member of this level's team.
void Placed(uint32_t user, const portal::SkylanderInfo& lead);

// A Skylander's Soul Gem was found (its catalog or game name): true if that frees it now (not a
// starter, not free yet, not in a hub unless the find came from the save). Writes the run file.
bool SoulGemFound(std::string_view skylander, bool from_save = false);

// A level was finished (the game's own signal): the Skylanders its first finish in this run frees,
// picked at random; empty for a hub, a level finished before, or when none is left. In SkyLocke a
// first finish pays the level's credits: `credits` gets them (0: none) and `challenge` the challenge
// they were paid at. Writes the run file.
std::vector<std::string> LevelFinished(std::string_view level, uint32_t* credits = nullptr,
                                       uint32_t* challenge = nullptr);

// Nuzlocke (run_nuzlocke): a Skylander out of health has fallen for the rest of the run, in all six
// games (the run file's fallen list). Locked() and LockedMessage() take a fallen one too, so the
// portal menu keeps it off and dims its card. Keyed by character, so every version of a fallen
// Skylander (Legendary, Series 2, ...) has fallen with it.

// Whether `sky` has fallen in this run (false while run_nuzlocke is off). Cheap enough for every card.
bool Fallen(const portal::SkylanderInfo& sky);

// `sky` ran out of health: true if that made it fall now (Nuzlocke on, a run character, not fallen
// yet). Writes the run file.
bool SkylanderFell(const portal::SkylanderInfo& sky);

// Undoes the last death (a knockout that shouldn't have counted): the name brought back, "" if none.
// Writes the run file.
std::string ReviveLast();

// The last Skylander that fell ("" if none), and how many have.
std::string LastFallen();
size_t FallenCount();

// Whether fallen Skylanders stay off: the Nuzlocke, or SkyLocke (which is one with shops).
bool PermadeathOn();

// SkyLocke (run_skylocke, portal/skylocke_logic.h has the rules): only owned Skylanders are
// played, bought with the credits first level finishes bring. Locked() takes one not owned too.

// Whether SkyLocke is on.
bool SkyLockeOn();

// Credits into the shared wallet (no longer the coins picked up: a level finish pays, LevelFinished).
// Any thread, cheap: kept in memory and written with the next purchase, level finish or FlushCredits.
void AddCredits(uint32_t amount);
// Writes the credits picked up since the last write. UI thread.
void FlushCredits();
// The wallet, with what wasn't written yet.
uint32_t Credits();

// A shop's offers now (the starter offers only while nothing is owned yet), with their price.
struct Offer {
  std::string name;
  portal::Element element = portal::Element::kNone;
  uint32_t price = 0;
  int tier = 2;  // 1 (cheap) to 3 (strong), portal/skylocke_logic.h Tier
};
std::vector<Offer> ShopOffers(portal::skylocke::Shop shop);

// The Skylanders owned in this run, in the order they were bought or won (fallen ones too).
std::vector<std::string> OwnedNames();

enum class BuyResult { kBought, kNotEnough, kGone };
// Buys `name` from `shop` (the starter for free, once): the credits go, the Skylander is owned.
// Writes the run file.
BuyResult Buy(portal::skylocke::Shop shop, std::string_view name);

// A claw try: true if the credits were there (and are gone now).
bool PayClaw();
// The claw stopped at `position`: the Skylander won ("" for a miss or none left). Writes the run file.
std::string ClawStopped(float position);
// The shops' round: how fast the claw swings.
uint32_t Round();

// Whether a SkyLocke run is over: nobody owned is standing and the credits buy nothing.
bool RunIsOver();

// The challenge (portal/skylocke_logic.h kChallenges, 0 = Normal) chosen for the levels to come, and
// choosing it (writes the run file). A level takes the one chosen when it starts.
uint32_t ChosenChallenge();
void ChooseChallenge(uint32_t challenge);
// The challenge the level being played started at; nothing in a hub, outside SkyLocke, or before the
// game thread saw the level start.
std::optional<uint32_t> LevelChallenge();
// The damage the players' Skylanders take now, in percent of the game's (100 outside SkyLocke and
// in the hubs). For the game thread, every frame: takes the challenge when a level starts.
uint32_t DamagePercentNow();

// A run per game save instead of one for all six games (Spyro's Adventure, the owner's wish,
// 2026-12-07): the run file is challenge_run.txt in the folder of the save being played, so each
// save has its own run, a new game a new one. Until the game opens a save there's no run: nothing is
// sold, and nothing is written. Set once, before the game runs.
void RunsPerSave();
// The game opened the save in `folder` (its own folder on disk): the run from now on is that save's.
// Any thread.
void PlayingSave(const std::filesystem::path& folder);
// Whether there is a run to play: always, but with RunsPerSave until the game opened a save.
bool SaveLoaded();

// Starts the run over, for all six games: only the starters, nobody fallen, nothing owned, an empty
// wallet and new shops. Writes the run file.
void NewRun();

// The Skylanders freed in this run so far (starters not counted).
size_t FoundCount();

}  // namespace skylanders::run
