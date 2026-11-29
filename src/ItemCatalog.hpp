#ifndef ITEM_CATALOG_HPP
#define ITEM_CATALOG_HPP

#include <map>
#include <set>
#include <string>
#include <vector>

class ResourceManager;

// ============================================================================
// ITEM CATALOG
// ============================================================================
// Everything the player can buy. Like the original:
//
// - The entity registry: the config files (animals.cfg, animal01.cfg ...
//   bldg*.cfg, fences*.cfg, paths*.cfg, scenery*.cfg, staff*.cfg, ...) list
//   every entity's .ai file. Base game, expansions and update packs each
//   add their own files; together they are one list (e.g. all 118 animals),
//   read in file name order (bldg.cfg, bldg06.cfg, ...), each section's
//   entries by key (as the original reads them: alphabetically). Downloaded
//   content (.uca/.ucb/.ucs files, e.g. the yeti) is added too and is always
//   available.
// - An item's [Member] lines are the categories it is listed under, which
//   are what the buy panels' tabs ask for (stringData=animals, shelters,
//   toys, structures, scenery, fence, paths, foliage, rocks, staff).
// - Freeform availability: every freeform map runs freeform/unlock.scn
//   (and the expansions' unlock01..unlock20.scn). Their DEFAULT_ITEMS goal
//   lists what a new zoo can buy; later goals unlock more after so many
//   months. Items are named by their cNameID.
// - Order: the registry's, stable-sorted (measured against every tab of
//   the original's buy panels) by habitat, continent, family, genus, then
//   price - which for buildings and scenery is just price; except staff,
//   by how often they work (others, like the DRT base, last), and fences:
//   habitat fences first, tallest then cheapest, then the zoo fences.
// ============================================================================
struct CatalogItem {
  std::string file;  // e.g. animals/elephant.ai
  std::string type;  // [Global] Type, e.g. elephant
  int registryIndex = 0;
  std::string registrySection; // e.g. animals, building, fences, tankwall
  // its name in the registry, which saved zoos use (usually the file's own
  // name; fences/tankwall.ai is tankwal1 there)
  std::string registryKey;
  std::set<std::string> members;
  std::string icon;  // animation shown in the buy panels (the male's)
  // [Icon]'s icons, one per facing (objects: SE, SW, NW, NE), which the buy
  // panels' rotate buttons step through; icons[0] == icon
  std::vector<std::string> icons;
  int nameId = 0;    // cNameID (lang DLL string, and the unlock lists' id)
  std::string name;
  int cost = 0;      // cPurchaseCost
  int habitatId = 0;  // cHabitat
  int locationId = 0; // cLocation (continent)
  int eraId = 0;      // cEra (a dinosaur-era name: 'Jurassic')
  int family = 0;     // cFamily
  int genus = 0;      // cGenus
  int workCheck = -1; // cWorkCheck (staff; -1 = none)
  int height = 0;     // cHeight (fences)
  bool showFence = false; // cIsShowFence
  // ([HabitatFence] / [TankFence] sections: fence type +0x192 / +0x192 and
  // +0x193, the ZTFenceType loader 0x4bb6f6)
  bool habitatFence = false, tankFence = false;
  int capacity = 0;   // cCapacity (shelters)
  std::string prefIcon; // cPrefIcon: what the animal likes (an object icon)
  int dutiesTextId = 0; // cDutiesTextID (staff: what they do)
  int unlockMonth = -1; // freeform: 0 = from the start, n = after n months
  // Its pack, for the content filter: 1 Dinosaur Digs ([Member] dinosaur),
  // 2 Marine Mania ([Member] aqua), else 0 Zoo Tycoon. (Not cExpansionID:
  // the original files the Loch Ness Monster, the dinosaur fences and
  // buildings, which have none, under Dinosaur Digs.)
  int expansion = 0;
  // From a switched-on mod (Features::modFilter: the content filter's Mods)
  bool fromMod = false;
  // Downloaded content (a .uca/.ucb/.ucs file: the Yeti): always there, and
  // out of the goals' reach - not one of the world's types (+0x98) that a
  // trigger's availability (0x5a0fc2, 0x5a1139) walks
  bool downloaded = false;
};

class ItemCatalog {
public:
  static ItemCatalog &get();

  // Reads the registry and the entity files once (later calls do nothing)
  void load(ResourceManager *resource_manager, bool force = false);

  // The items listed under a category, in the original's order.
  // availableOnly: only what a new freeform zoo can buy.
  std::vector<const CatalogItem *> inCategory(const std::string &category,
                                              bool availableOnly = true) const;

  const CatalogItem *find(const std::string &file) const;
  // Whether a registry (the .cfg files' sections) lists the type - the
  // map-only ones with no [Member] too (the fountain, the duck pond, the
  // waterfall), which no buy panel shows but the game still has
  bool registered(const std::string &file) const { return this->registry.count(file) != 0; }
  // The months played, from 0 (rule 7/2, zoo.exe 0x41d665: the game
  // manager's month + year * 12, measured 1 in February of year 1): an
  // unlock goal of "value 6" (rule >= 6) is met from July - the Tank Filter
  void setMonth(int month) { this->month = month; }
  int getMonth() const { return this->month; }
  // What a goal's trigger made available or not (an entity type's flag,
  // set by goalFire 0x4fc783's 4 (0x5a0fc2) and 7 (0x5a1139)): over the
  // month rule; cleared when a game starts. true when it changed anything
  bool setAvailable(const CatalogItem &item, bool available);
  void clearAvailable() { this->forced.clear(); }
  // What the goals made available or not, by file: kept with a saved zoo
  // (the original keeps the types' flags in it) and put back
  const std::map<std::string, bool> &forcedState() const { return this->forced; }
  void restoreForced(const std::map<std::string, bool> &state) { this->forced = state; }
  bool isAvailable(const CatalogItem &item) const;
  // The game's kind: a scenario (a type's own flag starts on - only its
  // triggers hide one), or freeform; unlockAll: freeform with every item
  // from the start (addition: Features::allUnlocked - the map's hideall
  // and timed unlock goals don't take any away)
  void setMode(bool scenario, bool unlockAll) {
    this->scenario = scenario;
    this->unlockAll = unlockAll;
  }
  // Every item read (available or not)
  const std::vector<CatalogItem> &all() const { return this->items; }
  // By cNameID (what research programs and unlock lists name items by)
  const CatalogItem *findName(int nameId) const;

private:
  std::vector<CatalogItem> items;
  std::set<std::string> registry; // (every registry-listed type file)
  int month = 0;
  bool loaded = false;
  std::map<std::string, bool> forced; // (by file)
  bool scenario = false, unlockAll = false;
};

#endif // ITEM_CATALOG_HPP
