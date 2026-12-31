#ifndef ZOOREADER_HPP
#define ZOOREADER_HPP

#include "MemoryManager.hpp"
#include <SDL3/SDL.h>
#include <cstdint>
#include <array>
#include <utility>
#include <string>
#include <vector>

class ZooReader {
  friend class SaveGame;
public:
  // One 10-byte tile record (see ZooReader.cpp for the full layout)
  struct ZooTile {
    int32_t height;     // Bytes 0-3: height of vertex (x, y) (signed)
    uint8_t cornerBits; // Byte 4: slope code, 2-bit raise per corner
    uint8_t terrain;    // Byte 5: terrain type (terrain/tiletex*.cfg "type")
    uint8_t edgeBits;   // Byte 6: cliff flags, 2 bits per edge
  };

  ZooReader();
  ~ZooReader();

  bool load(const AssetBuffer &buffer);

  int getMapWidth() const { return mapWidth; }
  int getMapHeight() const { return mapHeight; }

  uint32_t getVersion() const { return version; }

  // Tile the original game's camera starts on (header, after the size)
  int getStartCameraX() const { return startCameraX; }
  int getStartCameraY() const { return startCameraY; }

  const ZooTile *getTile(int x, int y) const {
    if (x < 0 || x >= mapWidth || y < 0 || y >= mapHeight)
      return nullptr;
    if (tiles.empty())
      return nullptr;
    return &tiles[y * mapWidth + x];
  }

  // One placed object (path, fence, foliage, building, guest, ...). Every
  // object in the file uses the same record:
  //   string class, string sub-class, string type   (u32 length + chars)
  //   u32 payload size, then the payload:
  //     u32 (0), u32 x, u32 y, i32 z, u32 (varies), u32 id,
  //     string display name, then type-specific data
  // x and y are in 64ths of a tile (tile centre = n*64 + 32); z is height
  // in 16ths of a height unit. Verified on all 90 shipped maps.
  struct ZooObject {
    std::string className; // e.g. "paths", "fences", "objects"
    std::string subClass;  // e.g. "paths", "zoowall", "foliage"
    std::string typeName;  // e.g. "path" -> paths/path.ai
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;
    uint32_t id = 0;
    std::string name;      // e.g. "Concrete Path"
    std::vector<uint8_t> payload;

    // Read exactly by the original's loaders (decoded: the whole body read
    // to its stored size - see ZooReader.cpp); else only the fields above,
    // from their fixed places
    bool decoded = false;
    // Validated byte boundaries inside payload; used by the original writer.
    size_t commonAt = 0, commonEnd = 0, ownEnd = 0;
    size_t unitAt = 0; // (where ZTUnit::load 0x454488's part starts; 0 none)
    std::vector<uint8_t> suffixOverride; // current building state, when exporting
    uint32_t direction = 0;          // 0-7 (loadUnitCommon +0x12c)
    int32_t filterHealth = -1;       // ZTTankFilter +0x15c; -1 when not a filter
    std::array<uint32_t, 3> filterCosts{}; // last/current/lifetime, +0x168..170
    uint64_t filterBuilt = 0, filterServiced = 0; // +0x178, +0x180 (FILETIMEs)
    uint32_t filterPeriod = 1;                     // +0x188: months in operation
    int32_t food = 0;                // scenery's food counter (food, poo)
    // An ambient flyer's speed and the part of a step it has gone (zoo.exe
    // ZTAmbientAnimal::save 0x47a7fd: +0x154 cSpeed, +0x158 the ms x speed
    // left over, under 1000)
    int32_t ambientSpeed = 0, ambientStep = 0;
    // A rubble piece's group: the ids of every piece the same thing left,
    // and that thing's type (its cNameID) - ZTRubble::save 0x6159c0: its
    // scenery part, then the list (count, ids), then +0x15c
    std::vector<uint32_t> rubbleIds;
    int32_t rubbleOf = 0;
    std::vector<uint8_t> colours;    // colour choices, from version 67
    bool hasCondition = false;       // fences and tank walls, from 55
    uint32_t strength = 0, life = 0; // (life under 1: broken)
    bool portal = false;             // a tank wall that's a show portal
    int movementMode = 0;            // units: 3 inside a tank
    bool holdsTiles = false;         // units: +0x211 (62 on): a crate that holds its tiles' quarters
    // A unit's task when saved (UnitBase::load 0x4547cc, its task state
    // 0x454aaf: +0x14), its job (+0x18: a staff member's, unitMakeJob
    // 0x413a23), its target's id (+0x1c) and the two places that state
    // keeps. All its work: the tasks' and jobs' own load (0x454e84) and
    // save (0x410cb0) keep nothing more
    int32_t task = 0, job = 0;
    uint32_t taskTarget = 0;
    uint32_t taskStart = 0, taskLength = 0; // (AI clock ticks: +0x44, +0x48)
    std::string behaviour; // units: the set it was playing (0x454d93), and its byte
    uint8_t behaviourByte = 0;
    std::array<int32_t, 3> taskTile{}, taskDest{};
    struct Animal {
      int32_t happiness = 0, hunger = 0, health = 0, energy = 0;
      bool female = false;
      // +0x378: 1 from ZTAnimal::setup 0x453e59 (animalCheckKeepers 0x438d31
      // posts "Not enough keepers" while it's under the type's +0x28c, 1)
      int32_t keepers = 1;
      int32_t dung = 0;
      std::array<int32_t, 10> checks{}; // hunger, health, energy, other, keeper, captivity, habitat, bored, social, reproduction
      // +0x360 the breath held, +0x364 its check's countdown (version 87 on;
      // a countdown under 0 never comes round again - zoo.exe 0x4389f7)
      int32_t breath = 0, breathCheck = 0;
      bool hasBreath = false;
      int32_t chaseCheck = 0, grow = 0, ready = 0, life = 0, hatchIn = 0, rampageTicks = 0;
      bool hasLife = false, sick = false, sleeping = false;
      uint64_t lastAte = 0, lastSlept = 0;
      bool keeperVisited = false, dying = false, mourning = false, crated = false, thirsty = false,
           rampaging = false, egg = false, escaped = false;
    };
    bool hasAnimal = false;
    Animal animal;
    // ZTGuest::load 0x455fa2: the five status values precede its private
    // counters and inventory. The common record retains identity and colours.
    struct Guest {
      int32_t happiness = 50, hunger = 0, thirst = 0, energy = 0, bathroom = 0;
      std::array<int32_t, 10> checks{}; // hunger, thirst, bathroom, leave, souvenir, energy, trash, like, view, surroundings
      int32_t chaseCheck = 0, favourite = 0;
      uint64_t arrived = 0;
      std::array<uint32_t, 5> items{};
      std::vector<uint32_t> seen; // last five viewed species name ids, not unit ids
      std::vector<std::pair<int32_t,int32_t>> visited; // recent visited grid coordinates (+0x260)
      uint16_t visitCount = 0; // visits since the list was emptied (+0x334, v42+)
      bool leaving = false, afraid = false, sick = false;
      bool attacked = false; // attacked by a predator (+0x33b)
      uint32_t guide = 0;
    };
    bool hasGuest = false;
    Guest guest;
    struct Staff {
      int32_t work = 0, chase = 0, crowd = 0;
      std::array<bool, 4> duties{{true, true, true, true}};
      std::vector<std::pair<int32_t, int32_t>> exhibits;
      std::vector<uint32_t> followers;
      uint32_t captured = 0;
      // ZTHelicopter::save 0x61a0af: +0x294 its base building's id, +0x298
      // whether it's flying
      uint32_t heliBase = 0;
      bool flying = false;
      // (written waiting at its base: its slot 0 +0x24d, task 0x6a)
      bool parked = false;
    };
    bool hasStaff = false;
    Staff staff;

    int tileX() const { return x >= 0 ? x / 64 : (x - 63) / 64; }
    int tileY() const { return y >= 0 ? y / 64 : (y - 63) / 64; }
  };

  const std::vector<ZooObject> &getObjects() const { return objects; }
  // A DRT base with its helicopter (which names it, +0x294): the two are one
  // of ours' staff (SaveGame::loadOriginal), not a placed building
  bool drtBase(const ZooObject &o) const {
    if (o.typeName == "helibase" && o.id)
      for (const ZooObject &h : objects)
        if (h.className == "helicopter" && h.staff.heliBase == o.id)
          return true;
    return false;
  }

  // ---- The whole file, read in the original's order (exact: every section
  // read to its end - else only the tiles and objects, found by the search)
  bool isExact() const { return exact; }
  // A habitat's record (zoo.exe habitatMgrLoad 0x4c7e6c)
  struct Habitat {
    int x = 0, y = 0;             // its first tile
    std::string name;
    int gateX = -1, gateY = -1;   // its gate's tile (-1: none)
    int gateSide = -1;            // map direction 0, 2, 4, 6 (-1: none)
    uint32_t stats[9] = {};
    bool tank = false, show = false;
    int tankHeight = 0, waterLevel = 0; // steps above the tank's floor
    bool salt = true, filling = true;
    uint32_t tankCounter = 100; // (zoo.exe +0x190: the salinity it's to become; written as salt's)
    int purity = 100;
    std::vector<uint8_t> rawShow; // original show program, without the surrounding habitat
    uint64_t built = 0, viewed = 0;
    uint32_t service = 0;
    int showInterval = 65;
    uint32_t showNext = 0; // the show's next start on the AI clock (+0x6c, 0x4f2947), -1 when never held
    uint16_t showId = 0;
    std::vector<uint32_t> showSpecies;
    // (each species' own books, from version 99: income this month, last,
    // all told +0x28..+0x30, its visitors +0x34..+0x3c - 0x46d779)
    struct ShowAssignment {
      uint32_t species = 0; uint16_t program = 0; float admission = 5.5f;
      float income[3] = {}; int32_t visitors[3] = {};
    };
    std::vector<ShowAssignment> showAssignments;
    // Its show's books (zoo.exe 0x46d779): upkeep this month, last month and
    // all told (+0x88, +0x8c, +0x90, from version 105), income the same
    // (+0x94, +0x98, +0x9c) and attendance (+0x7c, +0x80, +0x84, from 106)
    bool showUpkeepRead = false, showIncomeRead = false;
    float showUpkeep[3] = {}, showIncome[3] = {};
    int32_t showAttendance[3] = {};
  };
  struct ShowTrick { uint16_t id = 0; std::string behavior; std::vector<uint8_t> raw; };
  struct ShowProgram {
    uint16_t id = 0; int nameId = -1, species = 0;
    std::vector<ShowTrick> tricks;
    std::vector<uint8_t> raw;
  };
  const std::vector<ShowProgram> &getShowPrograms() const { return showPrograms; }
  const std::vector<Habitat> &getHabitats() const { return habitats; }
  uint32_t getLanguage() const { return language; }
  int getEntranceX() const { return startCameraX; }
  int getEntranceY() const { return startCameraY; }
  uint32_t getNextUnitId() const { return nextUnitId; }
  // The game manager's (zoo.exe gameMgrLoad 0x5948c6): saved games have
  // these; a map's are its starting ones
  bool hasGame() const { return game; }
  float getCash() const { return cash; }
  float getAdmission() const { return admission; }
  uint32_t getRating() const { return rating; }
  const uint16_t *getDate() const { return date; } // SYSTEMTIME: year, month, weekday, day...
  // The view the zoo was saved with: zoom, rotation, scroll x, scroll y,
  // the terraform brush's size
  const int32_t *getView() const { return view; }
  // The name counters (zoo.exe 0x63e260, classNameCounter 0x4f6cc5: the
  // last number handed out per name key - a class or a type's own key -
  // saved by saveEntities 0x47a4d5), in the file's order
  const std::vector<std::pair<std::string, uint32_t>> &getNameCounters() const { return nameCounters; }
  struct ResearchRecord { int kind = 0, id = 0; uint32_t value = 0; };
  const std::vector<ResearchRecord> &getResearch() const { return research; }
  const std::vector<int> &getAwards() const { return awards; }
  int getMarketing() const { return marketing; }
  const std::vector<std::string> &getUsedNames() const { return usedNames; }
  // The world's clock in seconds (zoo.exe worldLoad 0x452e13 from 67: +0x208
  // the milliseconds over, then +0x204 the whole seconds - the flyers'
  // spawn clock, 0x435921); -1 when the file has none
  double getWorldClock() const { return worldClock; }
  uint32_t getAiTicks() const { return aiTicks; } // (the zoo's AI clock ticks, 0x594450)
  // ZTThoughtMgr records (0x594e63): text id, speaker/subject unit ids,
  // and an optional habitat tile x/y. The last two are not dates.
  struct Thought {
    uint32_t text = 0, owner = 0, subject = 0;
    int32_t habitatX = -1, habitatY = -1;
  };
  const std::vector<Thought> &getThoughts() const { return thoughts; }
  struct Books {
    uint32_t month = 0, year = 0;
    std::vector<std::array<float, 12>> monthly;
    std::vector<std::vector<float>> yearly;
    std::vector<float> total;
  };
  const Books &getBooks() const { return books; }
  // The scenario it was started from and its goals' states (gameMgrLoad)
  const std::string &getScenarioName() const { return scenarioName; }
  const std::vector<int32_t> &getGoalStates() const { return goalStates; }
  // How many entity records decoded to exactly their size, of how many
  int decodedCount() const { return decoded; }
  // Where the exact read stopped, when it did ("" when it didn't)
  const std::string &problem() const { return why; }

  // The validated original archive survives native saves. Offsets are rebuilt
  // by parsing it again, never trusted from an external index.
  const std::vector<uint8_t> &originalBytes() const { return original; }
  bool writeOriginal(std::vector<uint8_t> &out, std::string &error) const;

private:
  struct ArchiveLayout {
    size_t habitatBegin = 0, habitatEnd = 0, showsBegin = 0, showsEnd = 0;
    size_t entitiesEnd = 0, finance = 0, admission = 0, date = 0, cash = 0;
    size_t researchBegin = 0, researchEnd = 0, awardsBegin = 0, awardsEnd = 0;
    size_t eventsBegin = 0, eventsEnd = 0, thoughtsBegin = 0, thoughtsEnd = 0;
    size_t marketing = 0, cheatsBegin = 0, cheatsEnd = 0;
    size_t scenarioBegin = 0, scenarioEnd = 0; // (its size word to its end)
  } archive;
  // The scenario's block (gameMgrLoad 0x5948c6): the script it was started
  // from and each of its goals' states, in the script's order
  std::string scenarioName;
  std::vector<int32_t> goalStates;
  bool writeScenario = false; // (writeOriginal: the block made from these)
  std::vector<uint8_t> original;
  std::vector<ShowProgram> showPrograms;
  uint16_t showProgramCounter = 2000, showInstanceCounter = 1000;
  std::vector<uint8_t> replacementShows;
  bool resetOriginalEvents = false;
  bool exact = false, game = false;
  uint32_t language = 0, nextUnitId = 0, rating = 0;
  // the buy panels' content filter, from 82 (loadZoo 0x453000 hands it to
  // ui_buya_4f06a5 0x453162; saveZooDialog writes 0x638d4c's): 0 All, 1 Zoo
  // Tycoon, 2 Dinosaur Digs, 3 Marine Mania
  uint32_t contentFilter = 0;
  std::vector<Habitat> habitats;
  float cash = 0, admission = 49.0f;
  std::vector<ResearchRecord> research;
  std::vector<std::pair<std::string, uint32_t>> nameCounters;
  std::vector<Thought> thoughts;
  std::vector<int> awards;
  int marketing = 0;
  double worldClock = -1; // (writeOriginal writes it when 0 or more)
  uint32_t aiTicks = 0; // (the zoo's AI clock, in seconds: +0xec of the zoo time, clocksAndEventsLoad 0x594450; a show's next start is counted on it)
  // A guest's path cost as writeOriginal writes it: ztunit.ai's cNonPathCost
  // (SaveGame sets it; 1, the constructor's 0x4f578d, until then)
  int32_t guestPathCost = 1;
  // The rename cheats' names used once only (zoo.exe 0x641860, a set of
  // strings in byte order: cheatsSave 0x47a10c, cheatsLoad 0x594197 - from
  // version 104)
  std::vector<std::string> usedNames;
  Books books;
  uint16_t date[8] = {};
  int32_t view[5] = {};
  int decoded = 0;
  std::string why;
  bool readExact(const uint8_t *data, size_t size);
  int mapWidth = 0;
  int mapHeight = 0;
  uint32_t version = 0;
  int startCameraX = 0;
  int startCameraY = 0;
  size_t tileDataOffset = 0;

  std::vector<ZooTile> tiles;
  std::vector<ZooObject> objects;

  static size_t findTileDataOffset(const uint8_t *data, size_t size,
                                   size_t searchFrom, int w, int h);
  void readObjects(const uint8_t *data, size_t size, size_t offset);
};

#endif // ZOOREADER_HPP
