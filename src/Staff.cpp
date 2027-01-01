#include "Staff.hpp"
#include "ItemCatalog.hpp"
#include "LabTrace.hpp"
#include "OriginalConstants.hpp"
#include "Guests.hpp"
#include "Shows.hpp"
#include "PlacedObjects.hpp"
#include "RenameCheats.hpp"

#include <algorithm>
#include <limits>
#include <cctype>
#include <cmath>
#include <queue>

#include "IniReader.hpp"
#include "Pathfinder.hpp"
#include "Features.hpp"
#include "Animals.hpp"
#include "Sound.hpp"
#include "ResourceManager.hpp"
#include "Utils.hpp"
#include "WorldMap.hpp"
#include "WorldRenderer.hpp"

// (a staff member's job, for the Lab's steps: Staff::Job in order)
static const char *const kJobNames[] = {"nothing", "fix a fence", "service a filter", "sweep litter", "visit an exhibit", "catch an animal", "give a tour", "empty a bin", "bag dung", "run from an animal"};

namespace {
constexpr float kIdleSeconds = 2.0f;   // fPlayTime(idle,2)
// From a job's end to the next thing it does: the job off, the task off, the
// chooser, an update each. measured: 2026-12-23 (the Lab's Play original):
// 0.1-0.3 s for keepers, marine specialists and a maintenance worker
constexpr float kNextTask = 3 * static_cast<float>(Original::updateMs) / 1000.0f;
// ours: a visit's phase (Member::phase) while it goes as near as it can get
constexpr int kAsNearAsItCan = 40;
constexpr int kWanderRadius = 5;       // tiles, for a walk about
// Lang strings: what they're doing. The maintenance worker's by its job
// (zoo.exe ZTMaintenanceWorker::statusText 0x4725ea, +0x174: 7-12 10500-10505,
// 16-17 10509-10510, 26-27 10515-10516; none, on task 1, 10506); the tour
// guide's (ZTTourGuide::statusText 0x61b756: task 0x76 10400 with the
// habitat's name, speaking - task 0x77 or its bSpeak set, 0x61b964 - 10401,
// else 10402)
constexpr int kMonitoring = 10304, kGuideMonitoring = 10402, kMaintMonitoring = 10506;
constexpr float kStatusMs = 1000.0f; // [AI] mStatusPeriod: a unit's status tick (as Guests')
constexpr int kGoingToExhibit = 10400, kSpeaking = 10401; // a tour guide's
constexpr int kGoingToCan = 10502, kEmptyingCan = 10503;
constexpr int kGoingToCleanUp = 10504, kCleaningUp = 10505; // (dung outside exhibits)
constexpr int kGoingToFix = 10509, kFixing = 10510;
constexpr int kGoingToFilter = 10515, kServicing = 10516;
constexpr int kWaitingAtBase = 10316;
constexpr int kPlacingFood = 10300, kRaking = 10302, kGoingTo = 10303,
              kExiting = 10306, kCleaningTank = 10327;
constexpr int kGoingToSweep = 10500, kSweeping = 10501;
// The helicopter's updates from one task's end to the next one's flight
// (measured: 0.2 to 0.5 s, the Lab's Play original 12-23)
constexpr int kHeliNextTaskUpdates = 5;
constexpr float kMurkyPurity = 60.0f; // tanks.cfg murkyWaterPurity: cleaned below it

// ours: an .ani path without its extension
std::string stripAni(std::string p) {
  p = Utils::string_to_lower(p);
  size_t dot = p.rfind(".ani");
  return dot == std::string::npos ? p : p.substr(0, dot);
}
} // namespace

// ----------------------------------------------------------------------------
// Types
// ----------------------------------------------------------------------------
// ours: reads each staff type's .ai (its cKeys, animations, sounds, the DRT
// base's slot) into our tables, its Kind standing for the type's class -
// the original makes each type's object through that class's create (class
// slot 0x5c: ZTStaffType 0x6112d9, ZTKeeperType 0x457b4e, ZTMaintType
// 0x4c5ead, ZTTourGuideType 0x59b550, ZTHelicopterType 0x4e5725, whose class
// name 0x4aa6a8 and isKindOfName 0x4aa866 tell it apart)
void Staff::loadTypes(ResourceManager *rm) {
  this->rm = rm;
  this->viewing.setResources(rm);
  if (!this->typeList.empty() || !rm)
    return;
  // (ztunit.ai: every unit's - zoo.exe reads it into 0x6394f4 at 0x4603a6)
  if (IniReader *unit = rm->getIniReader("ztunit.ai")) {
    this->predatorRadius = unit->getInt("characteristics/integers", "cpredatorradius", this->predatorRadius);
    delete unit;
  }
  this->selectArrow.load(rm);
  ItemCatalog &catalog = ItemCatalog::get();
  catalog.load(rm);
  for (const CatalogItem &item : catalog.all()) {
      if (item.registrySection != "staff") continue;
      IniReader *ai = rm->getIniReader(item.file);
      if (!ai)
        continue;
      Type t;
      t.file = Utils::string_to_lower(item.file);
      size_t slash = t.file.find_last_of('/'), dot = t.file.find_last_of('.');
      t.key = t.file.substr(slash + 1, dot - slash - 1);
      std::string type = Utils::string_to_lower(ai->get("global", "type", t.key));
      t.kind = type == "maint"        ? Kind::Maint
               : type == "tour"       ? Kind::Guide
               : type == "scient"     ? Kind::Scientist
               : type == "trainer"    ? Kind::Trainer
               : type == "helicopter" ? Kind::Helicopter
                                      : Kind::Keeper;
      std::string ints = t.kind == Kind::Helicopter ? "characteristics/integers"
                                                    : "m/characteristics/integers";
      t.nameId = ai->getInt(ints, "cnameid", 0);
      t.salary = ai->getInt(ints, "cpurchasecost", ai->getInt(ints, "cmonthlycost", 0));
      t.wage = ai->getInt(ints, "cmonthlycost", ai->getInt(ints, "cpurchasecost", 0));
      t.dutiesText = ai->getInt(ints, "cdutiestextid", 0);
      t.slowRate = ai->getInt(ints, "cslowrate", 33);
      t.iconZoom = ai->getInt(ints, "ciconzoom", 0);
      t.fastRate = ai->getInt(ints, "cfastrate", 66);
      // (zoo.exe 0x435c42: whole 64ths of a tile an update - #152)
      t.speed = Original::unitTilesPerSecond(t.slowRate);
      // (ZTMaintType::loadConfig 0x4c3d44: cCleanTrashRadius, cFixFenceModifier
      // and cClearInvalidListInterval - no shipped maint.ai sets the first two;
      // training raises them)
      if (t.kind == Kind::Maint) {
        t.clearInvalidMs = ai->getInt(ints, "cclearinvalidlistinterval", t.clearInvalidMs);
        t.cleanTrashRadius = ai->getInt(ints, "ccleantrashradius", t.cleanTrashRadius);
        t.fixFenceModifier = ai->getInt(ints, "cfixfencemodifier", t.fixFenceModifier);
      }
      // (ZTKeeperType::loadConfig 0x4c34ae: cCleanTankPct +0x204 and
      // cCleanTankThreshold +0x208, over setDefaults 0x4c32bd's 10 and 100 -
      // no shipped file sets them)
      t.cleanTankPct = ai->getInt(ints, "ccleantankpct", t.cleanTankPct);
      t.cleanTankThreshold = ai->getInt(ints, "ccleantankthreshold", t.cleanTankThreshold);
      for (const std::string &d : ai->getList(ints, "cdirt"))
        t.dirt.push_back(std::atoi(d.c_str()));
      t.chaseCheck = std::max(1, ai->getInt(ints, "cchasecheck", t.chaseCheck));
      t.underwater = ai->getInt(ints, "cunderwater", 0) != 0;
      for (const std::string &line : ai->getList("behaviorset\\brunfrompredator", "f")) {
        std::string fn = Utils::string_to_lower(line);
        fn.erase(std::remove_if(fn.begin(), fn.end(), [](unsigned char ch) { return std::isspace(ch); }), fn.end());
        if (fn.rfind("fmove(", 0) == 0) {
          std::vector<std::string> args;
          std::string a;
          for (char ch : fn.substr(6))
            if (ch == ',' || ch == ')') { args.push_back(a); a.clear(); } else a += ch;
          if (args.size() >= 4) {
            if (!args[2].empty()) t.fleeAnim = args[2];
            if (std::atoi(args[3].c_str()) > 0) t.fleeRate = std::atoi(args[3].c_str());
          }
        }
      }
      if (t.kind == Kind::Guide) {
        // (ZTTourGuideType::loadConfig 0x4c406f: these six keys; over
        // setDefaults 0x4c3ee2's cInformGuestTime 5 and cTourGuideBonus 5)
        t.tourBonus = ai->getInt(ints, "ctourguidebonus", 5);
        t.followChance = ai->getInt(ints, "cfollowchance", 60);
        t.maxGroup = ai->getInt(ints, "cmaxgroupsize", 15);
        t.crowdCheck = std::max(1, ai->getInt(ints, "ccrowdcheck", 5));
        t.crowdRadius = ai->getInt(ints, "ccrowdradius", 1);
        t.informTime = ai->getInt(ints, "cinformguesttime", 5);
      }
      // Its animations: "walk = walk" (staff/<type>/<sub>/walk/walk) or a
      // whole path
      for (int sex = 0; sex < 2; sex++) {
        const char *sub = sex == 0 ? "m" : "f";
        std::string section = t.kind == Kind::Helicopter ? "animations"
                                                         : std::string(sub) + "/animations";
        for (const auto &a : ai->getSection(section)) {
          std::string v = Utils::string_to_lower(a.second);
          if (v.empty())
            continue;
          std::string path = v.find('/') != std::string::npos
                                 ? stripAni(v)
                                 : "staff/" + type + "/" + sub + "/" + v + "/" + v;
          t.anims[sex][Utils::string_to_lower(a.first)] = path;
        }
        std::string strs = std::string(sub) + "/characteristics/strings";
        t.listImage[sex] = Utils::string_to_lower(ai->get(strs, "clistimagename"));
        t.infoImage[sex] = Utils::string_to_lower(ai->get(strs, "cinfoimagename"));
      }
      if (t.listImage[1].empty())
        t.listImage[1] = t.listImage[0];
      // Men and women: whichever has its walking art (the subtype lists,
      // bare "m" / "f" lines, aren't key = value)
      for (int sex = 0; sex < 2; sex++) {
        auto w = t.anims[sex].find(t.kind == Kind::Helicopter ? "idle" : "walk");
        t.sexes[sex] = w != t.anims[sex].end() && rm->hasResource(w->second + ".ani");
      }
      if ((!t.sexes[0] && !t.sexes[1]) || t.kind == Kind::Helicopter) {
        t.sexes[0] = true;
        t.sexes[1] = false;
      }
      // Colour replacement: hair and skin palettes swapped in
      t.fullPal = Utils::string_to_lower(ai->get("cr_color", "fullpal"));
      t.hair = ai->getList("cr_hair", "pal");
      for (const auto &kv : ai->getSection("sounds")) {
        std::string v = kv.second;
        size_t semi = v.find(';');
        t.sounds[Utils::string_to_lower(kv.first)] = {
            Utils::string_to_lower(v.substr(0, semi)),
            semi == std::string::npos ? 0 : std::atoi(v.substr(semi + 1).c_str())};
      }
      t.skin = ai->getList("cr_skin", "pal");
      // Its behaviour sets: the work animations it plays (fPlay,
      // fPlayWithSound, fPlayReverse; fFaceTowardTarget is ours' face());
      // a set with any other step isn't taken, ours plays its own then
      for (const std::string &section : ai->getSections()) {
        if (section.rfind("behaviorset\\", 0) != 0)
          continue;
        std::vector<Type::Step> steps;
        bool known = true;
        for (const std::string &line : ai->getList(section, "f")) {
          std::string fn = Utils::string_to_lower(line);
          fn.erase(std::remove_if(fn.begin(), fn.end(), [](unsigned char c) { return std::isspace(c); }), fn.end());
          const size_t open = fn.find('('), close = fn.find(')');
          if (open == std::string::npos || close == std::string::npos || close < open) {
            known = false;
            break;
          }
          const std::string name = fn.substr(0, open), args = fn.substr(open + 1, close - open - 1);
          const size_t comma = args.find(',');
          Type::Step step;
          step.anim = args.substr(0, comma);
          if (name == "ffacetowardtarget")
            continue;
          if (name == "fplaywithsound" && comma != std::string::npos)
            step.sound = args.substr(comma + 1);
          else if (name == "fplayreverse")
            step.reverse = true;
          else if (name != "fplay") {
            known = false;
            break;
          }
          steps.push_back(step);
        }
        if (known && !steps.empty())
          t.sets[section.substr(section.find('\\') + 1)] = steps;
      }
      // cWeaponRange (keeper.ai, scient.ai, trainer.ai, helicopt.ai: 5) -
      // the keeper type's +0x1ec, zoo.exe 0x50cffd
      t.weaponRange = ai->getInt(ints, "cweaponrange", static_cast<int>(t.weaponRange));
      if (t.kind == Kind::Helicopter) {
        t.weaponRange = ai->getInt(ints, "cweaponrange", 5);
        // cMinHeight / cMaxHeight (its type's +0x114 / +0x118, ZTHelicopter
        // slots 0x1d0 / 0x1d4: 0x48c2cc, 0x48c2f7) - the height it keeps
        // over the ground in level flight (playAscendDescend 0x48c0c6)
        t.minHeight = ai->getInt(ints, "cminheight", t.minHeight);
        t.maxHeight = ai->getInt(ints, "cmaxheight", t.maxHeight);
        // The rates of its flights: each set's fFly(<anim>, <rate>) (fFly
        // 0x499886 -> 0x499815, the rate through class slot 0x1c0 to
        // moveAccumulate 0x435c42, as a walker's)
        auto flyRate = [&](const char *set, int fallback) {
          for (const std::string &f : ai->getList(std::string("behaviorset\\") + set, "f")) {
            const std::string fn = Utils::string_to_lower(f);
            const size_t open = fn.find("ffly("), comma = fn.find(',', open), close = fn.find(')', comma);
            if (open != std::string::npos && comma != std::string::npos && close != std::string::npos)
              return std::atoi(fn.substr(comma + 1, close - comma - 1).c_str());
          }
          return fallback;
        };
        t.ascendRate = flyRate("bascend", t.ascendRate);
        t.descendRate = flyRate("bdescend", t.descendRate);
        t.flyRate = flyRate("bfly", t.flyRate);
        t.chaseRate = flyRate("bchaseanimal", t.chaseRate);
        // (ZTHelicopterType::loadConfig 0x4c42ff: cLoopSoundName +500 and
        // cLoopSoundAtten +0x1f8, helicopt.ai's 1200)
        t.rotorSound = Utils::string_to_lower(ai->get("characteristics/strings", "cloopsoundname"));
        t.rotorAtten = ai->getInt(ints, "cloopsoundatten", 0);
        auto shots = ai->getList("sounds", "fire_weapon");
        t.fireSound = shots.empty() ? "staff/heligun1.wav" : Utils::string_to_lower(shots.front());
        t.listImage[0] = Utils::string_to_lower(ai->get("characteristics/strings", "clistimagename"));
        t.infoImage[0] = Utils::string_to_lower(ai->get("characteristics/strings", "cinfoimagename"));
      }
      delete ai;
      if (t.kind == Kind::Helicopter) {
        t.baseFile = "scenery/building/helibase.ai";
        if (IniReader *b = rm->getIniReader(t.baseFile)) {
          t.footX = std::max(1, (b->getInt("characteristics/integers", "cfootprintx", 10) + 1) / 2);
          t.footY = std::max(1, (b->getInt("characteristics/integers", "cfootprinty", 8) + 1) / 2);
          const auto slot = b->getList("slot0", "slotpos");
          // Same facing-0 slot transform as Guests::doorTiles: across=-X, forward=-Y.
          if (slot.size() >= 2) { t.padX = -std::stof(slot[0]) / 64; t.padY = -std::stof(slot[1]) / 64; }
          t.padZ = b->getInt("slot0", "slotposz", 80) / 16.0f;
          // (its exitpos / exitposz: the slot's +0x24, ZTBuildingType::
          // loadConfig 0x4c0b4d, read by 0x4a7007 for take-off and the way
          // home - Task69 0x48d3ed, Task67 0x5a45f0)
          const auto exit = b->getList("slot0", "exitpos");
          if (exit.size() >= 2) { t.exitX = -std::stof(exit[0]) / 64; t.exitY = -std::stof(exit[1]) / 64; }
          t.exitZ = b->getInt("slot0", "exitposz", 160) / 16.0f;
          t.padFacing = b->getInt("slot0", "facing", 7);
          delete b;
        }
        if (rm->hasResource("objects/helibase/idle/idle.ani"))
          t.base = rm->getAnimation("objects/helibase/idle/idle");
        if (rm->hasResource("objects/helibase/used/used.ani"))
          t.baseUsed = rm->getAnimation("objects/helibase/used/used");
      }
      this->typeList.push_back(t);
  }
  SDL_Log("[Staff] %zu staff types", this->typeList.size());
}

// ours: a type by its .ai file
int Staff::typeOfFile(const std::string &file) const {
  std::string f = Utils::string_to_lower(file);
  for (size_t i = 0; i < this->typeList.size(); i++)
    if (this->typeList[i].file == f || (!this->typeList[i].baseFile.empty() &&
                                        this->typeList[i].baseFile == f))
      return static_cast<int>(i);
  return -1;
}

// ours: everyone gone (a new zoo)
void Staff::clear() {
  for (auto &m : this->list) { releaseCatch(m); Sound::get().stop(m.rotorChannel); }
  this->list.clear();
  this->counts.clear();
  // (a zoo loaded afresh: no exhibit visited yet - the last zoo's visits
  // kept a reloaded tank "not due" for the service interval)
  this->lastVisit.clear();
  this->notices.clear();
  this->selected = this->hovered = this->carried = -1;
  // The work list emptied (maintWorkListClear 0x5b11a2, from a load or a
  // new zoo: 0x501303, 0x4c6a77); the zoo's work is posted again at the next
  // look (Staff::noticeWork, as worldAfterLoad's reposts)
  this->work.clear();
  this->postedItems.clear();
  this->binsFull.clear();
  this->fencePosted.clear();
  this->filterPosted.clear();
}

// zoo.exe maintWorkListBuild 0x434e30: an entry {job, tile, no holder,
// flag} for a message to maintenance; flagged ones to the list's front
// (0x4e81d2), the rest to its back
void Staff::postWork(Job job, int x, int y, int item, Fences::Edge edge, bool flagged) {
  WorkEntry w;
  w.id = this->nextWorkId++;
  w.job = job;
  w.x = x;
  w.y = y;
  w.item = item;
  w.edge = edge;
  w.flagged = flagged;
  if (flagged)
    this->work.insert(this->work.begin(), w);
  else
    this->work.push_back(w);
}

Staff::WorkEntry *Staff::workEntry(int id) {
  for (WorkEntry &w : this->work)
    if (w.id == id)
      return &w;
  return nullptr;
}

// zoo.exe ZTMaintenanceWorker::maintTakeEntry 0x4a97c0: the entry it held
// (+0x2c0), if any, taken off the list and freed - done or not - then this
// one held (Task78 0x4a1e8d: the entry's +8 set to it)
void Staff::takeEntry(Member &m, int id) {
  if (m.workEntry >= 0 && m.workEntry != id) {
    const int old = m.workEntry;
    this->work.erase(std::remove_if(this->work.begin(), this->work.end(),
                                    [&](const WorkEntry &w) { return w.id == old; }),
                     this->work.end());
  }
  m.workEntry = id;
  if (WorkEntry *w = this->workEntry(id))
    w->holder = m.id;
}

// zoo.exe 0x4a97e5 (maintTakeEntry(0)): the job done, its entry freed
void Staff::finishEntry(Member &m) {
  if (m.workEntry < 0)
    return;
  const int old = m.workEntry;
  this->work.erase(std::remove_if(this->work.begin(), this->work.end(),
                                  [&](const WorkEntry &w) { return w.id == old; }),
                   this->work.end());
  m.workEntry = -1;
}

// ours: the filter whose footprint's top-left tile this is (an entry keeps
// its tile, as the original's +4)
int Staff::filterAt(const Fences &fences, int x, int y) const {
  const auto &fl = fences.filters();
  for (size_t i = 0; i < fl.size(); i++)
    if (fl[i].x == x && fl[i].y == y)
      return static_cast<int>(i);
  return -1;
}

// Nothing to do there any more (the checks of the jobs that free it: the
// dung gone, Job11 0x4a3f13; the can emptied, Job10 0x481981; the fence
// mended or gone, Job16 0x59a497)
// (ours: litter gone and a filter serviced or gone the same way)
bool Staff::workGone(const WorkEntry &e, const Fences &fences) const {
  switch (e.job) {
  case Job::Litter:
  case Job::Dung:
    return !this->items || !this->items->item(e.item);
  case Job::Trash: {
    if (!this->objects)
      return true;
    for (const PlacedObjects::Object &o : this->objects->objects())
      if (o.id == e.item)
        return !(o.trashCan && o.fill > 12);
    return true;
  }
  case Job::Fence:
    return !fences.worn(e.edge);
  case Job::Filter: {
    const int i = filterAt(fences, e.x, e.y);
    if (i < 0)
      return true;
    const Fences::Filter &f = fences.filters()[i];
    return f.health > fences.filterType(f.file).decayedHealth;
  }
  default:
    return true;
  }
}

// What's been posted to maintenance since the last look, onto the work list
// (0x434e30), each once, as it appears:
// - litter (10031): a guest's dropped (guestDropLitter 0x52da40) or a full
//   can's overflow (0x50c212);
// - dung on the zoo's grounds (10032, animalDropDung 0x4a8f89);
// - a trash can whose fill reaches 13 (10030: a guest's trash in, 0x59d758,
//   posts on +0x19c == 0xd - once, until it's emptied and fills again);
// - a fence piece worn down to its cDecayedLife (10033, ZTFence::update
//   0x434b1d; 10034, flagged, for an electrified one, its current gone:
//   fenceIsLiveElectric 0x4a44a0) and broken (10034, flagged: fenceBreak
//   0x4858a4) - one entry each time, on the one tile 0x49e3e2(0) picks
//   (fenceWorkTile); one broken without wearing first posts only the
//   flagged one. measured: 2026-11-18, the original's list (0x638fa4) over
//   a chain-link paddock - a side piece worn: one entry, the grounds-side
//   tile across, not flagged; then broken: a second, the same tile,
//   flagged, at the front; a top piece worn: one entry, its own tile (the
//   grounds side). (The 2026-11-11 reading of two tiles a piece apart was
//   wrong);
// - a filter decayed to cDecayedHealth (10035) and broken, its health 0
//   (10036, flagged) (filterDecayTick 0x615c29).
// After clear() (a load, a new zoo) all of the zoo's work is posted afresh
// (worldAfterLoad 0x4534e6 -> 0x593f2f: each object's slot 0x70 - litter
// and dung 0x593f72, cans over 12 0x593fd3, worn fences 0x594060, filters
// 0x5afba6)
// (ours: what's new is noticed at the next look or tick rather than posted
// where it happens; on one tick, fences, filters, cans, dung, then litter)
void Staff::noticeWork(const WorldMap &map, const Fences &fences) {
  // Fences: worn (1), broken (2)
  for (auto it = this->fencePosted.begin(); it != this->fencePosted.end();)
    it = fences.worn(it->first) ? std::next(it) : this->fencePosted.erase(it);
  for (const auto &kv : fences.pieces()) {
    const Fences::Edge &e = kv.first;
    if (!fences.worn(e))
      continue;
    const int state = fences.broken(e) ? 2 : 1;
    int &before = this->fencePosted[e];
    if (state <= before)
      continue;
    const auto [tx, ty] = fenceWorkTile(e, kv.second, map, fences);
    const bool electric = kv.second.type >= 0 && kv.second.type < static_cast<int>(fences.types().size()) &&
                          fences.types()[static_cast<size_t>(kv.second.type)].electrified;
    postWork(Job::Fence, tx, ty, -1, e, state == 2 || electric);
    before = state;
  }
  // Filters: decayed (10035), broken (10036, flagged)
  {
    std::map<std::pair<int, int>, int> now;
    for (const Fences::Filter &f : fences.filters()) {
      const Fences::FilterType &k = fences.filterType(f.file);
      const int state = f.health <= 0 ? 2 : f.health <= k.decayedHealth ? 1 : 0;
      const std::pair<int, int> at{f.x, f.y};
      auto was = this->filterPosted.find(at);
      const int before = was == this->filterPosted.end() ? 0 : was->second;
      if (state == 1 && before == 0)
        postWork(Job::Filter, f.x, f.y, -1, {false, -1, -1}, false);
      else if (state == 2 && before < 2)
        postWork(Job::Filter, f.x, f.y, -1, {false, -1, -1}, true);
      now[at] = state;
    }
    this->filterPosted.swap(now);
  }
  // Trash cans: reaching 13
  if (this->objects) {
    std::set<int> full;
    for (const PlacedObjects::Object &o : this->objects->objects())
      if (o.trashCan && o.fill > 12) {
        full.insert(o.id);
        if (!this->binsFull.count(o.id))
          postWork(Job::Trash, static_cast<int>(std::floor(o.x)), static_cast<int>(std::floor(o.y)), o.id,
                   {false, -1, -1}, false);
      }
    this->binsFull.swap(full);
  }
  // Dung on the grounds, then litter
  if (this->items) {
    std::set<int> seen;
    for (const ZooItems::Item &it : this->items->items()) {
      if (it.kind == ZooItems::Kind::Food)
        continue;
      seen.insert(it.id);
      if (this->postedItems.count(it.id))
        continue;
      if (it.kind == ZooItems::Kind::Dung && it.exhibit < 0)
        postWork(Job::Dung, static_cast<int>(std::floor(it.x)), static_cast<int>(std::floor(it.y)), it.id,
                 {false, -1, -1}, false);
    }
    for (const ZooItems::Item &it : this->items->items())
      if (it.kind == ZooItems::Kind::Litter && it.exhibit < 0 && !this->postedItems.count(it.id))
        postWork(Job::Litter, static_cast<int>(std::floor(it.x)), static_cast<int>(std::floor(it.y)), it.id,
                 {false, -1, -1}, false);
    this->postedItems.swap(seen);
  }
}

// ours (checks): the list emptied and the zoo's work posted again, as a
// load does (0x5b11a2, then worldAfterLoad's reposts; workListDropOffGround
// 0x5941f2 then drops what lies off the zoo's land or in tank water - ours
// posts none of that. workSweep 0x5942af also empties each maintenance
// worker's two lists every 25 s, which cClearInvalidListInterval's 10 s
// has done already)
void Staff::rebuildWorkList(const WorldMap &map, const Fences &fences) {
  for (Member &m : this->list)
    m.workEntry = -1;
  this->work.clear();
  this->postedItems.clear();
  this->binsFull.clear();
  this->fencePosted.clear();
  this->filterPosted.clear();
  noticeWork(map, fences);
}

// zoo.exe 0x49e3e2(0) (for the posts of ZTFence::update 0x434b1d,
// fenceBreak 0x4858a4 and the fence's afterLoad 0x594060): of the piece's
// own tile (its unit's, unitTile) and the one across (0x40fa92 by its side,
// +0x12c), the one on the zoo's grounds (its habitat's +0x2c) that can be
// stood on - one of its four quarters (+4..+0x10) empty or what's there
// walked through (slot 0xb4) - own tile first; else whichever can be stood
// on, own first; else its own. measured: 2026-11-18 (see noticeWork).
// ours: walkable(), with the tile's own exhibit open, for the quarters
// test; our grounds are inside the zoo and in no exhibit
std::pair<int, int> Staff::fenceWorkTile(const Fences::Edge &e, const Fences::Piece &p, const WorldMap &map,
                                         const Fences &fences) const {
  const int ox = p.ownerX, oy = p.ownerY;
  int ax = ox, ay = oy;
  if (e.alongX)
    ay = oy == e.y ? e.y - 1 : e.y;
  else
    ax = ox == e.x ? e.x - 1 : e.x;
  auto stands = [&](int x, int y) { return walkable(x, y, map, fences, fences.exhibitAt(x, y)); };
  auto grounds = [&](int x, int y) { return fences.insideZoo(x, y) && fences.exhibitAt(x, y) < 0; };
  if (grounds(ox, oy) && stands(ox, oy))
    return {ox, oy};
  if (grounds(ax, ay) && stands(ax, ay))
    return {ax, ay};
  if (stands(ox, oy))
    return {ox, oy};
  if (stands(ax, ay))
    return {ax, ay};
  return {ox, oy};
}

// zoo.exe maintPickTrashCan 0x61b146 (Job9_GoToTrashCan's whileGoing
// 0x4271a1, when the worker has no destination, unit +0x234 0): of the
// zoo's trash cans (buildings that satisfy "trash", 0x41239d) on a tile
// with +0x83 & 0x40 (0x40fb8d(1)) and over 12 full (+0x19c > 0xc), the
// lowest of the squared tile distance (tileDistanceSq 0x4118b1) + rand %
// 60 (0x40f103) - its fill, the first of equals, its tile not on the
// worker's invalid list (0x4a2768). ours: the tile flag taken as the zoo's
// grounds (what +0x83 & 0x40 means isn't named)
int Staff::pickTrashCan(const Member &m, const WorldMap &map, const Fences &fences) {
  if (!this->objects)
    return -1;
  (void)map;
  const int mx = static_cast<int>(std::floor(m.x)), my = static_cast<int>(std::floor(m.y));
  int best = -1;
  long long bestScore = 0x7fffffff;
  std::uniform_int_distribution<int> roll(0, 0x7fff);
  for (const PlacedObjects::Object &o : this->objects->objects()) {
    if (!o.trashCan)
      continue;
    const int cx = static_cast<int>(std::floor(o.x)), cy = static_cast<int>(std::floor(o.y));
    if (!fences.insideZoo(cx, cy) || fences.exhibitAt(cx, cy) >= 0 || o.fill <= 12)
      continue;
    const long long dist = static_cast<long long>(mx - cx) * (mx - cx) + static_cast<long long>(my - cy) * (my - cy);
    const long long score = dist + roll(this->rng) % 60 - o.fill;
    if (score < bestScore &&
        std::find(m.invalid.begin(), m.invalid.end(), std::make_pair(cx, cy)) == m.invalid.end()) {
      bestScore = score;
      best = o.id;
    }
  }
  return best;
}

// The job a maintenance worker saves (ours v24; zoo.exe saves every unit's
// task and job: UnitBase::load 0x4547cc -> 0x454aaf reads the task state -
// the task +0x170, the job +0x174, their target and destination, the task
// and job objects themselves - and its route (+0x154); ZTUnit::load
// 0x454488 its destination, +0x238 -> +0x234). measured: 2026-11-18, the
// original saved with one worker going to sweep (job 7) and one sweeping
// (job 8): loaded, both still on task 0x78 with their destinations, the
// first went on and swept that litter; neither held a work list entry
// (+0x2c0 0: a load rebuilds the list, 0x5b11a2). ours: only a maintenance
// worker's work (litter, dung, a can, a fence, a filter); work it was doing
// starts again from the beginning of its set
Staff::SavedJob Staff::savedJob(const Member &m, const Type &t) {
  SavedJob s;
  const bool work = m.job == Job::Litter || m.job == Job::Dung || m.job == Job::Trash || m.job == Job::Fence ||
                    m.job == Job::Filter;
  if (t.kind != Kind::Maint || !work)
    return s;
  s.job = static_cast<int>(m.job);
  s.item = m.jobItem;
  s.filter = m.jobFilter;
  s.edge = m.jobEdge;
  s.dutyId = m.dutyId;
  s.goalX = m.goalX;
  s.goalY = m.goalY;
  s.working = m.playsLeft > 0;
  if (!s.working && m.pathAt < m.path.size()) {
    s.path = m.path;
    s.pathLayers = m.pathLayers;
    s.pathAt = static_cast<uint32_t>(m.pathAt);
    s.layer = m.layer;
  }
  return s;
}

void Staff::restoreJob(Member &m, const SavedJob &s) {
  if (s.job <= 0 || s.job > static_cast<int>(Job::Flee))
    return;
  const Job job = static_cast<Job>(s.job);
  if (job != Job::Litter && job != Job::Dung && job != Job::Trash && job != Job::Fence && job != Job::Filter)
    return;
  m.job = job;
  m.jobItem = s.item;
  m.jobFilter = s.filter;
  m.jobEdge = s.edge;
  m.dutyId = s.dutyId;
  m.goalX = s.goalX;
  m.goalY = s.goalY;
  m.workEntry = -1;
  if (s.working) {
    // (at its work: there again next tick, the work's set from its start)
    m.path = {{m.x, m.y}};
    m.byTiles = false;
    m.pathLayers.clear();
    m.pathAt = 0;
  } else if (s.pathAt < s.path.size()) {
    m.path = s.path;
    m.byTiles = !Features::smoothRoutes && s.pathLayers.empty();
    m.pathLayers = s.pathLayers;
    m.pathAt = s.pathAt;
    m.layer = s.layer;
  }
}

// What a load puts back round a member's saved work (v26). The original
// reads every unit's task and job objects back (UnitBase::load 0x4547cc ->
// 0x454aaf) and each class its own fields: ZTStaff::load 0x455433 its
// look-for-a-hunter countdown (+0x28c), ZTTourGuide::load 0x59b3a1 its
// followers (+0x294), ZTHelicopter::load 0x46b1dd its +0x294..+0x29c.
// ours: the escaped animal it was after is claimed by it again (Animals
// doesn't save claimedBy), gone and the job's off; the helicopter in the
// air has its rotor loop on again (heliSetFlying 0x506990(1))
void Staff::resumeWork(Member &m) {
  if (m.job == Job::Catch) {
    Animals::Member *a = this->animals ? this->animals->member(m.jobAnimal) : nullptr;
    if (a)
      a->claimedBy = m.id;
    else
      releaseCatch(m);
  }
  const Type &t = this->typeList[m.type];
  const bool flying = m.heliStage != HeliStage::Parked && m.heliStage != HeliStage::SpinUp;
  if (t.kind == Kind::Helicopter && flying && !t.rotorSound.empty())
    startRotor(m, t);
}

// A tour guide's followers after a load (zoo.exe ZTTourGuide::load 0x59b3a1
// reads its list of them, +0x294; each guest its guide, ZTGuest +0x2e4).
// ours: guests' own walks aren't saved, so each still here is sent to the
// guide's spot again as joinTour sends one (Guests::resumeTour)
void Staff::resumeTour(const Member &m, const std::vector<std::pair<int, bool>> &followers) {
  Member *g = this->member(m.id);
  if (!g || !this->guests)
    return;
  g->followers.clear();
  for (const auto &[guest, heard] : followers)
    if (this->guests->resumeTour(guest, m.id, m.visit, m.goalX, m.goalY, heard))
      g->followers.push_back(guest);
}

// ours: one by its id
Staff::Member *Staff::member(int id) {
  for (Member &m : this->list)
    if (m.id == id)
      return &m;
  return nullptr;
}

const Staff::Member *Staff::member(int id) const {
  return const_cast<Staff *>(this)->member(id);
}

int Staff::monthlyWages() const {
  int total = 0;
  for (const Member &m : this->list)
    total += this->typeList[m.type].wage;
  return total;
}

// ----------------------------------------------------------------------------
// Art: each member's animations in its own colours
// ----------------------------------------------------------------------------
// In a tank (trainer.ai): under the water walking is its swim (bWalksub
// subswim) and standing subidle; at the surface surfswim (bWalksurf) and
// surfidle. (zoo.exe unitStartMoveSet 0x4a8cfb, which every Job's go-to
// tick calls: "bFly" for a flyer (+0x1bc 1), else "bRun" when its argument
// is set - only Job16 and Job26 pass one, unmeasured - else "bWalk"; ours
// takes the walk from the type's own animation names, so one move set
// reads as the other)
std::string Staff::inWater(const Member &m, const std::string &name) const {
  if (m.water == 3) {
    if (name == "walk" || name == "run")
      return "subswim";
    if (name == "idle" || name == "stand")
      return "subidle";
  } else if (m.water == 2) {
    if (name == "walk" || name == "run")
      return "surfswim";
    if (name == "idle" || name == "stand")
      return "surfidle";
  }
  return name;
}

// ours: the art an animation draws with, its colours swapped in (cached)
Animation *Staff::art(const Member &m, const std::string &asked, bool asIs) const {
  const std::string name = asIs ? asked : inWater(m, asked);
  const Type &t = this->typeList[m.type];
  int sex = m.female && t.sexes[1] ? 1 : 0;
  auto it = t.anims[sex].find(name);
  if (it == t.anims[sex].end()) {
    it = t.anims[sex].find("idle");
    if (it == t.anims[sex].end())
      return nullptr;
  }
  const std::string &path = it->second;
  bool recolor = !t.fullPal.empty() && !t.hair.empty() && !t.skin.empty();
  std::string key = path + (recolor ? "#" + std::to_string(m.hair) + "_" + std::to_string(m.skin) : "");
  auto c = this->artCache.find(key);
  if (c != this->artCache.end())
    return c->second;
  Animation *a = nullptr;
  if (this->rm && this->rm->hasResource(path + ".ani")) {
    if (recolor) {
      // The full palette with this member's hair (entries 224-239) and skin
      // (240-255) from their 16-colour palettes (whose entry 0 is unused)
      PalletManager *pm = this->rm->getPalletManager();
      std::string full = t.fullPal, hair = t.hair[m.hair % t.hair.size()],
                  skin = t.skin[m.skin % t.skin.size()];
      Pallet *base = pm->getPallet(full);
      Pallet *hp = pm->getPallet(hair);
      Pallet *sp = pm->getPallet(skin);
      if (base) {
        Pallet variant = *base;
        for (int i = 0; i < 16; i++) {
          if (hp && hp->color_count > static_cast<uint32_t>(i + 1))
            variant.colors[224 + i] = hp->colors[i + 1];
          if (sp && sp->color_count > static_cast<uint32_t>(i + 1))
            variant.colors[240 + i] = sp->colors[i + 1];
        }
        std::string name = full + "#" + std::to_string(m.hair) + "_" + std::to_string(m.skin);
        pm->addPallet(name, variant);
        PalletManager::setOverride(full, name);
      }
      a = this->rm->getAnimation(path);
      PalletManager::clearOverrides();
    } else {
      a = this->rm->getAnimation(path);
    }
  }
  this->artCache[key] = a;
  return a;
}

// ours: the art shown at the cursor while hiring
Animation *Staff::preview(int type) const {
  if (type < 0 || type >= static_cast<int>(this->typeList.size()))
    return nullptr;
  Member m;
  m.type = type;
  return this->art(m, "idle");
}

// ours: how long one play of an animation takes
float Staff::animSeconds(const Member &m, const std::string &anim) const {
  Animation *a = this->art(m, anim);
  if (!a)
    return 1.0f;
  float ms = a->frameTimeMs() ? static_cast<float>(a->frameTimeMs()) : 100.0f;
  return std::max(1, a->frameCount()) * ms / 1000.0f;
}

// ----------------------------------------------------------------------------
// Ground: where staff can walk
// ----------------------------------------------------------------------------
// ours: the ground's height under a point
float Staff::groundAt(const WorldMap &map, float x, float y) const {
  const MapTile *t = map.getTile(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
  if (!t)
    return 0;
  float fx = x - std::floor(x), fy = y - std::floor(y);
  float top = t->cornerHeight[CORNER_X0Y0] * (1 - fx) + t->cornerHeight[CORNER_X1Y0] * fx;
  float bottom = t->cornerHeight[CORNER_X0Y1] * (1 - fx) + t->cornerHeight[CORNER_X1Y1] * fx;
  return top * (1 - fy) + bottom * fy;
}

// Zoo ground: inside the main wall, not water, not in an exhibit, not
// under a building or a tank filter
bool Staff::walkable(int x, int y, const WorldMap &map, const Fences &fences, int access) const {
  int ex = fences.exhibitAt(x, y);
  // A visiting marine specialist swims above floor scenery. It must not
  // be trapped beside the ladder by the plants it is meant to tend.
  // (an object's footprint on part of the tile only: one of its four
  // quarter cells free is enough to enter it - zoo.exe staffMayEnterTile
  // 0x423bc6 -> tileCellsAllowUnit 0x4404d9, ZTKeeper's tile cost
  // 0x423b28. measured: the Lab's Play original, a keeper went to an
  // exhibit whose gate opened onto a tile half under a gift shop, where
  // ours said its entrance was blocked, 11-22)
  const int quartersTaken = this->index ? this->index->quarterMask(x, y) : 0;
  const bool partlyCovered = quartersTaken != 0 && quartersTaken != 0xF &&
                             this->index && (this->index->at(x, y) == WorldIndex::What::Object ||
                                              this->index->at(x, y) == WorldIndex::What::Building);
  if(this->index && this->index->blocked(x,y) && !partlyCovered) {
    const auto *pool=fences.exhibit(ex);
    if(!(ex==access && pool && pool->tank && pool->water>0 &&
         this->index->at(x,y)==WorldIndex::What::Object))return false;
  }
  if (ex >= 0) {
    // In an exhibit only on a visit to it (a tank: all of it, swimming)
    if (ex != access)
      return false;
    if (const Fences::Exhibit *e = fences.exhibit(ex))
      if (e->tank)
        return true;
    const MapTile *t = map.getTile(x, y);
    return t && t->terrainType != 9 && t->terrainType != 10;
  }
  if (fences.tileFit(x, y, map) != Fences::Fit::Ok)
    return false;
  for (const Fences::Filter &f : fences.filters()) {
    const Fences::FilterType &k = fences.filterType(f.file);
    if (x >= f.x && x < f.x + k.footprintX && y >= f.y && y < f.y + k.footprintY)
      return false;
  }
  // DRT bases
  for (const Member &m : this->list) {
    const Type &t = this->typeList[m.type];
    if (t.kind != Kind::Helicopter || m.id == this->carried)
      continue;
    const auto [fw, fh] = baseFoot(m.type, m.baseFacing);
    int x0 = static_cast<int>(std::floor(m.x - fw / 2.0f));
    int y0 = static_cast<int>(std::floor(m.y - fh / 2.0f));
    if (x >= x0 && x < x0 + fw && y >= y0 && y < y0 + fh)
      return false;
  }
  return true;
}

// From a tile to its neighbour: no fence on the edge between. Any height step
// is crossed (zoo.exe: the staff classes' edge test, class slot 0x15c, is
// 0x41215f, which returns 1 - ZTKeeper, ZTMaintenanceWorker, ZTTourGuide,
// ZTHelicopter, ZTStaff - where guests' 0x414728 reads the tile's cliff bits.
// measured 2026-12-20 in the Lab's Play original, Dinosaur Digs tutorial: a
// scientist on the plaza's one-step raised square walked down it to the gate)
bool Staff::canStep(int x, int y, int nx, int ny, const WorldMap &map, const Fences &fences,
                    int access) const {
  Fences::Edge e = nx != x ? Fences::Edge{false, std::max(x, nx), y}
                           : Fences::Edge{true, x, std::max(y, ny)};
  // Fences stop them; an exhibit's gate lets in its keeper on a visit. Not a
  // fence that holds nothing in (zoo.exe 0x440524, ZTKeeper / ZTHelicopter class
  // slot 0x158: a piece whose type has no [HabitatFence] - ZTFenceType +0x191,
  // set by 0x4bbd89 - the white picket, hedges, ropes, the low theme walls - is
  // crossed, the cost bit 8 of 0x41465a; a habitat fence is crossed only broken
  // or at a gate). ours: a broken piece is gone, a gate keeps its own rule
  if (const Fences::Piece *p = fences.at(e))
    if (!(p->gate && access >= 0 && fences.exhibitOf(e) == access) && (p->tank >= 0 || this->viewing.habitatFence(fences, p->type)))
      return false;
  return map.getTile(x, y) && map.getTile(nx, ny);
}

Fences::Fit Staff::canPlace(float x, float y, const WorldMap &map, const Fences &fences) const {
  int tx = static_cast<int>(std::floor(x)), ty = static_cast<int>(std::floor(y));
  if (!walkable(tx, ty, map, fences))
    return Fences::Fit::Outside;
  return Fences::Fit::Ok;
}

std::pair<float, float> Staff::placementPoint(int type, float x, float y, int facing) const {
  if (type >= 0 && type < static_cast<int>(typeList.size()) && typeList[type].kind == Kind::Helicopter) {
    const auto [fw, fh] = baseFoot(type, facing);
    return {std::floor(x - fw * 0.5f) + fw * 0.5f,
            std::floor(y - fh * 0.5f) + fh * 0.5f};
  }
  return {x, y};
}

// zoo.exe 0x4e58f9 (personel_Staff_click's DRT pick): the base turns as a
// building does - a quarter turn (east, west) swaps its footprint's sides
// (as PlacedObjects' strips and fits)
std::pair<int, int> Staff::baseFoot(int type, int facing) const {
  if (type < 0 || type >= static_cast<int>(typeList.size()))
    return {1, 1};
  const auto &t = typeList[type];
  if ((facing & 6) == 2 || (facing & 6) == 6)
    return {t.footY, t.footX};
  return {t.footX, t.footY};
}

// ours: a point from the base's middle, given unturned (facing 0), turned
// clockwise with the base by its facing's quarters
std::pair<float, float> Staff::baseTurn(int facing, float dx, float dy) {
  switch (facing & 6) {
  case 2: return {-dy, dx};
  case 4: return {-dx, -dy};
  case 6: return {dy, -dx};
  default: return {dx, dy};
  }
}

int Staff::padFacingOf(const Member &m) const {
  return (this->typeList[m.type].padFacing + (m.baseFacing & 6)) & 7;
}

Fences::Fit Staff::canPlaceType(int type, float x, float y, const WorldMap &map,
                                const Fences &fences, int facing) const {
  if (type >= 0 && type < static_cast<int>(this->typeList.size()) &&
      this->typeList[type].kind == Kind::Helicopter) {
    // Preview, collision and placed anchor all use the same grid-aligned point.
    const auto point = placementPoint(type, x, y, facing); x = point.first; y = point.second;
    const auto [fw, fh] = baseFoot(type, facing);
    int x0 = static_cast<int>(std::floor(x - fw / 2.0f));
    int y0 = static_cast<int>(std::floor(y - fh / 2.0f));
    const MapTile *first = map.getTile(x0, y0);
    if (!first) return Fences::Fit::Outside;
    const int height = first->cornerHeight[0];
    for (int ty = y0; ty < y0 + fh; ty++)
      for (int tx = x0; tx < x0 + fw; tx++) {
        if (!walkable(tx, ty, map, fences)) return Fences::Fit::Outside;
        if (map.isPath(tx, ty)) return Fences::Fit::InTheWay;
        const auto *tile = map.getTile(tx, ty);
        for (int corner = 0; corner < 4; corner++) if (tile->cornerHeight[corner] != height) return Fences::Fit::Outside;
      }
    for (const Member &m : this->list)
      if (m.id != this->carried && m.x >= x0 && m.x < x0 + fw && m.y >= y0 && m.y < y0 + fh)
        return Fences::Fit::InTheWay;
    return Fences::Fit::Ok;
  }
  // A zookeeper may be put down inside a land exhibit (read live 2026-11-21 in the original: the
  // Hire Staff cursor green over a paddock's grass, the keeper placed on a paddock tile, its habitat's
  // +0x2c 0 - the tile test 0x4146d4 asks for zoo land and no water, not for ground outside exhibits).
  // A scientist too: measured 2026-11-24 in the original's Dinosaur Digs tutorial, the cursor green
  // inside the new allosaurus exhibit and the scientist placed there. The marine specialist is of
  // the same class, and it may go in a tank too: the tile test refuses a tank's tile (+0x85, 0x20)
  // only for a type without cUnderwater (slot 0x16c). measured 12-27, the Lab's Play original: a
  // specialist picked up and put down in a dolphin tank swims there
  if (type >= 0 && type < static_cast<int>(this->typeList.size()) &&
      (this->typeList[type].kind == Kind::Keeper || this->typeList[type].kind == Kind::Scientist ||
       this->typeList[type].kind == Kind::Trainer)) {
    const int ex = fences.exhibitAt(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
    if (const Fences::Exhibit *e = ex >= 0 ? fences.exhibit(ex) : nullptr)
      if (!e->tank || this->typeList[type].underwater)
        return this->canPlaceMember(x, y, map, fences, ex);
  }
  return this->canPlaceMember(x, y, map, fences);
}

Fences::Fit Staff::canPlaceMember(float x, float y, const WorldMap &map,
                                  const Fences &fences, int access) const {
  int tx = static_cast<int>(std::floor(x)), ty = static_cast<int>(std::floor(y));
  if (!walkable(tx, ty, map, fences, access))
    return Fences::Fit::Outside;
  // Not on top of another (zoo.exe 0x427360: something in the way, 10555)
  for (const Member &m : this->list)
    if (std::fabs(m.x - x) < 0.35f && std::fabs(m.y - y) < 0.35f)
      return Fences::Fit::InTheWay;
  return Fences::Fit::Ok;
}

// The exhibit its route may use: the one it's let into, else the one it stands
// in (it may always walk out, through its gate), else, going to an exhibit
// whose gate opens into another, that other one. zoo.exe: staff cross any gate
// (type letter 'g', 0x4238ec) and ZTKeeper's tile cost (0x423b28) asks nothing
// of whose ground a tile is; ours lets them in only on their way
int Staff::accessFor(const Member &m, int gx, int gy, const Fences &fences) const {
  if (m.access >= 0)
    return m.access;
  const int at = fences.exhibitAt(static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y)));
  if (at >= 0 || m.dutyId != kGoingTo)
    return at;
  const int to = fences.exhibitAt(gx, gy);
  const Fences::Exhibit *e = to >= 0 ? fences.exhibit(to) : nullptr;
  return e && !e->tank ? to : -1;
}

// A* over the tiles (8 ways, no corner cutting) that keeps to paths:
// open ground costs kOffPath times a path tile, so a route takes the path
// network to the point nearest its goal and leaves it only for the last
// stretch. Straightened only within a run of path or a run of open ground
// (never cutting a corner off a path).
constexpr float kOffPath = 6.0f;
bool Staff::findPath(Member &m, int gx, int gy, const WorldMap &map, const Fences &fences,
                     float endX, float endY, Reach reach) {
  if (Features::elevatedPaths && this->walkways && !this->walkways->all().empty())
    return findLayeredPath(m, gx, gy, map, fences, endX, endY);
  m.pathLayers.clear();
  m.layer = 0;
  // Inside an exhibit it may always walk out of it (through its gate)
  const int access = accessFor(m, gx, gy, fences);
  // (staffpaths off, a tour guide's tile cost, ZTTourGuide class slot 0x164, zoo.exe 0x58cfd6: a
  // path tile 1; other ground blocked while it stands on a path, else Original::guideOffPathCost.
  // measured: 2026-12-23, a guide by a zebra pen with its gate on grass: every stroll of 6 and its
  // trip along the pen stayed on the path)
  const bool guide = !Features::staffPaths && this->typeList[m.type].kind == Kind::Guide;
  const bool keepsToPath = guide && map.isPath(static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y)));
  auto pass = [&](int x, int y) {
    return (!keepsToPath || map.isPath(x, y)) && walkable(x, y, map, fences, access);
  };
  auto step = [&](int x, int y, int nx, int ny) {
    return canStep(x, y, nx, ny, map, fences, access);
  };
  // (staffpaths off: every tile alike, as the original)
  auto onPathTile = [&](int x, int y) { return !Features::staffPaths || map.isPath(x, y); };
  // (staffpaths off, the original's tile cost - ZTKeeper 0x423b28, ZTMaintenanceWorker 0x439c80, class
  // slot 0x164: a path tile 1, other ground 2 (1 for a temporary router, +0x2a8); on, the addition's
  // kOffPath times a path tile)
  auto cost = [&](int x, int y) {
    if (reach == Reach::NearestAnyGround)
      return 1.0f; // (+0x2a8 set: a temporary router)
    if (Features::staffPaths)
      return onPathTile(x, y) ? 1.0f : kOffPath;
    if (guide && !map.isPath(x, y))
      return static_cast<float>(keepsToPath ? Original::impassableStepCost : Original::guideOffPathCost);
    return map.isPath(x, y) ? 1.0f : 2.0f;
  };
  int sx = static_cast<int>(std::floor(m.x)), sy = static_cast<int>(std::floor(m.y));
  std::vector<std::pair<int, int>> tiles;
  // (smoothroutes off: the original's route, zoo.exe 0x414d3f)
  m.byTiles = !Features::smoothRoutes;
  Pathfinder::Unit unit;
  unit.entry = [&](int x, int y) {
    return x == sx && y == sy ? 1 : pass(x, y) || (x == gx && y == gy) ? static_cast<int>(cost(x, y)) : 20;
  };
  unit.step = step;
  unit.path = [&](int x, int y) { return map.isPath(x, y); };
  if (m.walkingAbout)
    unit.facing = Pathfinder::wayOf(static_cast<int>(std::lround(m.fx)), static_cast<int>(std::lround(m.fy)));
  // (as near as it can get: the original's search with either way of walking)
  bool found = false, isShort = false;
  if (reach != Reach::Goal) {
    found = Pathfinder::findAsOriginal(map.getWidth(), map.getHeight(), sx, sy, gx, gy, unit, tiles, 40000, nullptr, &isShort);
    if (found && isShort) {
      gx = tiles.back().first;
      gy = tiles.back().second;
      endX = gx + 0.5f;
      endY = gy + 0.5f;
    }
  } else {
    found = m.byTiles ? Pathfinder::findAsOriginal(map.getWidth(), map.getHeight(), sx, sy, gx, gy, unit, tiles)
                      : (!keepsToPath || map.isPath(gx, gy)) && // (its goal tile isn't asked of pass)
                            Pathfinder::find(map.getWidth(), map.getHeight(), sx, sy, gx, gy, pass, step, tiles, 40000, cost);
  }
  if (!found) {
    if (this->logRoutes)
      SDL_Log("[Path] %s: %d,%d -> %d,%d  NO ROUTE  (%s) access %d, open %d%d%d%d, step %d%d%d%d", m.name.c_str(), sx, sy,
              gx, gy, dutyText(m).c_str(), access, pass(sx - 1, sy), pass(sx + 1, sy), pass(sx, sy - 1), pass(sx, sy + 1),
              step(sx, sy, sx - 1, sy), step(sx, sy, sx + 1, sy), step(sx, sy, sx, sy - 1), step(sx, sy, sx, sy + 1));
    return false;
  }
  // Waypoints at tile middles (a little loose off the paths), in runs of
  // path / open ground, each run straightened on its own kind of tile
  std::uniform_real_distribution<float> jitter(0.4f, 0.6f);
  std::vector<std::pair<float, float>> path;
  std::vector<std::pair<float, float>> run{{m.x, m.y}};
  bool runOnPath = onPathTile(sx, sy);
  auto flush = [&] {
    bool onPath = runOnPath;
    auto same = [&](int x, int y) { return pass(x, y) && onPathTile(x, y) == onPath; };
    if (Features::smoothRoutes)
      Pathfinder::smooth(run, same, step);
    for (size_t k = 1; k < run.size(); k++)
      path.push_back(run[k]);
  };
  for (size_t i = 1; i < tiles.size(); i++) {
    auto [x, y] = tiles[i];
    bool onPath = onPathTile(x, y);
    std::pair<float, float> p = i + 1 == tiles.size()
                                    ? std::make_pair(endX, endY)
                                    : onPath ? std::make_pair(x + 0.5f, y + 0.5f)
                                             : std::make_pair(x + jitter(this->rng), y + jitter(this->rng));
    if (onPath != runOnPath) {
      flush();
      run = {run.back()};
      runOnPath = onPath;
    }
    run.push_back(p);
  }
  flush();
  if (path.empty())
    path.push_back({endX, endY}); // (already on the goal tile)
  if (m.byTiles) {
    path.clear();
    for (auto [x, y] : tiles)
      path.push_back({x + 0.5f, y + 0.5f});
  }
  m.path = path;
  m.pathAt = 0;
  m.routeTiles = tiles;
  m.goalX = gx;
  m.goalY = gy;
  if (this->logRoutes) {
    int onPath = 0;
    for (auto [x, y] : tiles)
      onPath += map.isPath(x, y) ? 1 : 0;
    SDL_Log("[Path] %s: %d,%d -> %d,%d  %zu tiles (%d on paths), %zu legs  (%s)", m.name.c_str(), sx,
            sy, gx, gy, tiles.size(), onPath, m.path.size(), dutyText(m).c_str());
  }
  return true;
}

bool Staff::testRoute(int sx, int sy, int gx, int gy, const WorldMap &map, const Fences &fences,
                      std::vector<std::pair<int, int>> &out) const {
  int access = fences.exhibitAt(sx, sy);
  auto pass = [&](int x, int y) { return walkable(x, y, map, fences, access); };
  auto step = [&](int x, int y, int nx, int ny) { return canStep(x, y, nx, ny, map, fences, access); };
  auto cost = [&](int x, int y) { return !Features::staffPaths || map.isPath(x, y) ? 1.0f : kOffPath; };
  return Pathfinder::find(map.getWidth(), map.getHeight(), sx, sy, gx, gy, pass, step, out, 40000, cost);
}

// ours: the ZT1 Lab plays one of its animations
void Staff::labPlay(int id, const std::string &anim, int times) {
  if (Member *m = this->member(id)) {
    m->path.clear();
    m->pathAt = 0;
    play(*m, anim, std::max(1, times));
  }
}

// ours: the ZT1 Lab lists its animations
std::vector<std::string> Staff::labAnims(int id) const {
  std::vector<std::string> out;
  if (const Member *m = this->member(id))
    for (const auto &kv : this->typeList[m->type].anims[m->female ? 1 : 0])
      out.push_back(kv.first);
  return out;
}

// ours: the height it stands at (a deck, the ground)
float Staff::heightOf(const Member &m, const WorldMap &map) const {
  if (m.layer == 1 && this->walkways) {
    int tx = static_cast<int>(std::floor(m.x)), ty = static_cast<int>(std::floor(m.y));
    if (this->walkways->at(tx, ty))
      return this->walkways->heightAt(tx, ty, m.x - tx, m.y - ty);
  }
  // (in a tank, or climbing: over the ground, the tank's floor)
  return groundAt(map, m.x, m.y) + m.z;
}

// With walkways about: A* over two layers, the ground and the decks above
// it. Onto a deck where a stair's foot meets the ground at the same
// heights; deck to deck where their edges join; a deck crosses a fence
// only well above it. Decks count as path.
bool Staff::findLayeredPath(Member &m, int gx, int gy, const WorldMap &map, const Fences &fences,
                            float endX, float endY) {
  const int W = map.getWidth(), H = map.getHeight(), N = W * H;
  const int access = accessFor(m, gx, gy, fences);
  auto pass = [&](int x, int y) { return walkable(x, y, map, fences, access); };
  auto stepOk = [&](int x, int y, int nx, int ny) {
    return canStep(x, y, nx, ny, map, fences, access);
  };
  auto onPathTile = [&](int x, int y) { return !Features::staffPaths || map.isPath(x, y); };
  const Walkways &ww = *this->walkways;
  auto groundEdge = [&](int x, int y, int dir, int &a, int &b) {
    const MapTile *t = map.getTile(x, y);
    if (!t)
      return false;
    int c0, c1;
    Walkways::edgeCorners(dir, c0, c1);
    a = t->cornerHeight[c0];
    b = t->cornerHeight[c1];
    return true;
  };
  auto next = [&](int node, std::vector<std::pair<int, float>> &out) {
    int layer = node / N, idx = node % N, x = idx % W, y = idx / W;
    if (layer == 0) {
      // Ground: as ever, eight ways
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          if (!dx && !dy)
            continue;
          int nx = x + dx, ny = y + dy;
          if (nx < 0 || ny < 0 || nx >= W || ny >= H)
            continue;
          bool goal = nx == gx && ny == gy;
          if (!goal && !pass(nx, ny))
            continue;
          float c = 1.0f;
          if (dx && dy) {
            if (!pass(nx, y) || !pass(x, ny) || !stepOk(x, y, nx, y) || !stepOk(nx, y, nx, ny) ||
                !stepOk(x, y, x, ny) || !stepOk(x, ny, nx, ny))
              continue;
            c = 1.41421356f;
          } else if (!stepOk(x, y, nx, ny)) {
            continue;
          }
          out.push_back({ny * W + nx, c * (onPathTile(nx, ny) ? 1.0f : kOffPath)});
        }
      // Up a stair whose foot meets this tile
      for (int dir = 0; dir < 4; dir++) {
        int dx, dy;
        Walkways::step(dir, dx, dy);
        int nx = x + dx, ny = y + dy, a, b, p, q;
        if (!ww.edgeHeights(nx, ny, (dir + 2) & 3, a, b) || !groundEdge(x, y, dir, p, q))
          continue;
        if (a == p && b == q && !fences.at(dir & 1 ? Fences::Edge{false, std::max(x, nx), y}
                                                    : Fences::Edge{true, x, std::max(y, ny)}))
          out.push_back({N + ny * W + nx, 1.0f});
      }
    } else {
      // On a deck: along joined decks, or off a stair's foot
      for (int dir = 0; dir < 4; dir++) {
        int dx, dy;
        Walkways::step(dir, dx, dy);
        int nx = x + dx, ny = y + dy;
        if (nx < 0 || ny < 0 || nx >= W || ny >= H)
          continue;
        Fences::Edge e = dir & 1 ? Fences::Edge{false, std::max(x, nx), y}
                                 : Fences::Edge{true, x, std::max(y, ny)};
        int a, b;
        ww.edgeHeights(x, y, dir, a, b);
        if (ww.joins(x, y, dir)) {
          // Over a fence only well above it
          int p, q;
          groundEdge(x, y, dir, p, q);
          if (!fences.at(e) || std::min(a, b) - std::max(p, q) >= 3)
            out.push_back({N + ny * W + nx, 1.0f});
          continue;
        }
        int p, q;
        if (!ww.at(nx, ny) && groundEdge(nx, ny, (dir + 2) & 3, p, q) && a == p && b == q &&
            !fences.at(e) && (pass(nx, ny) || (nx == gx && ny == gy)))
          out.push_back({ny * W + nx, onPathTile(nx, ny) ? 1.0f : kOffPath});
      }
    }
  };
  auto guess = [&](int node) {
    int idx = node % N, x = idx % W, y = idx / W;
    float dx = static_cast<float>(std::abs(x - gx)), dy = static_cast<float>(std::abs(y - gy));
    return std::max(dx, dy) + 0.41421356f * std::min(dx, dy);
  };
  int sx = static_cast<int>(std::floor(m.x)), sy = static_cast<int>(std::floor(m.y));
  if (sx < 0 || sy < 0 || sx >= W || sy >= H)
    return false;
  bool startOnDeck = m.layer == 1 && ww.at(sx, sy);
  int start = (startOnDeck ? N : 0) + sy * W + sx, goal = gy * W + gx;
  std::vector<int> nodes;
  if (!Pathfinder::findGraph(2 * N, start, goal, next, guess, nodes)) {
    if (this->logRoutes)
      SDL_Log("[Path] %s: %d,%d -> %d,%d  NO ROUTE  (%s)", m.name.c_str(), sx, sy, gx, gy,
              dutyText(m).c_str());
    return false;
  }
  // Waypoints at the tile middles, each with its layer; ground runs
  // straightened as before, deck runs left as laid
  m.path.clear();
  m.pathLayers.clear();
  m.routeTiles.clear();
  m.byTiles = false;
  std::uniform_real_distribution<float> jitter(0.4f, 0.6f);
  int decks = 0;
  for (size_t i = 0; i < nodes.size(); i++) {
    int layer = nodes[i] / N, idx = nodes[i] % N, x = idx % W, y = idx / W;
    m.routeTiles.push_back({x, y});
    decks += layer;
    if (i == 0)
      continue;
    bool last = i + 1 == nodes.size();
    float px = last ? endX : (layer || map.isPath(x, y) ? x + 0.5f : x + jitter(this->rng));
    float py = last ? endY : (layer || map.isPath(x, y) ? y + 0.5f : y + jitter(this->rng));
    m.path.push_back({px, py});
    m.pathLayers.push_back(layer);
  }
  if (m.path.empty()) {
    m.path.push_back({endX, endY});
    m.pathLayers.push_back(0);
  }
  m.pathAt = 0;
  m.goalX = gx;
  m.goalY = gy;
  if (this->logRoutes)
    SDL_Log("[Path] %s: %d,%d -> %d,%d  %zu tiles (%d on walkways), %zu points  (%s)", m.name.c_str(),
            sx, sy, gx, gy, nodes.size(), decks, m.path.size(), dutyText(m).c_str());
  return true;
}

// ours: everyone into the world index each frame
void Staff::addToIndex(WorldIndex &index) const {
  for (const Member &m : this->list) {
    const Type &t = this->typeList[m.type];
    if (m.id == this->carried) continue;
    if (t.kind == Kind::Helicopter) {
      // Its base stands in the way
      const auto [fw, fh] = baseFoot(m.type, m.baseFacing);
      int x0 = static_cast<int>(std::floor(m.x - fw / 2.0f));
      int y0 = static_cast<int>(std::floor(m.y - fh / 2.0f));
      index.addBlock(x0, y0, fw, fh, WorldIndex::What::Base);
      continue;
    }
    index.addMover(WorldIndex::Kind::Staff, m.id, m.x, m.y);
  }
}

// zoo.exe 0x43d948 (unitWalkAbout; slot 0x310 0x49dafe calls it when the
// chooser finds nothing to do, after task 1): a tile on a ring round the
// tile it stands on, half widths rand % mRandomXStaff + 1 + BaseX across and
// rand % mRandomYStaff + 1 + BaseY down (2..10, OriginalConstants), one
// passable for it (class slot 0x168: ZTStaff 0x423ac2 - nothing standing on
// the tile is zoo ground (0x4146d4 -> 0x40fb8d: +0x83 & 0x40), no water; a
// tour guide's 0x61b639, on a path, keeps to paths - and so do the others,
// (each class's own tile test, class slot 0x168: the keeper's 0x423bc6 with 0x4404d9,
// the tour guide's edge test 0x58cf4e; tile cost, class slot 0x194: the keeper's 0x423b28, the
// maintenance worker's 0x439c80, the tour guide's 0x58cfd6 - not compared),
// measured, below) picked at random and routed to; no route, its four
// neighbours from a random one on, not wrapping round (tileNeighbours4
// 0x4171a1), the first passable within the step-cost limit (0x41456c); none,
// it stays where it is.
// ours: passable is walkable() with the exhibit it stands in as its access,
// so a keeper whose duties are done walks about in it or out through its
// gate; the neighbours' order and canStep stand for 0x4171a1's and the step
// cost
bool Staff::walkAbout(Member &m, const WorldMap &map, const Fences &fences) {
  struct About {
    bool &on;
    explicit About(bool &b) : on(b) { on = true; }
    ~About() { on = false; }
  } about(m.walkingAbout); // (zoo.exe 0x43d948 sets +0x20f while it picks)
  const int W = map.getWidth(), H = map.getHeight();
  const int sx = static_cast<int>(std::floor(m.x)), sy = static_cast<int>(std::floor(m.y));
  const int here = fences.exhibitAt(sx, sy);
  const Fences::Exhibit *in = fences.exhibit(here);
  m.access = in && !in->tank ? here : -1;
  auto rnd = [&](int n) { return std::uniform_int_distribution<int>(0, n - 1)(this->rng); };
  const int rx = rnd(Original::aiWalkRandomStaff) + 1 + Original::aiWalkBase;
  const int ry = rnd(Original::aiWalkRandomStaff) + 1 + Original::aiWalkBase;
  // First its own pick (ZTStaff's class slot 0x1f4, staffWalkAboutPick
  // 0x423a7e, every staff class), routed to unless it's its own tile; only
  // none, or none routed, the ring below with slot 0x168 - 0x423ac2's test
  // passes grass, only a tour guide's 0x61b639 keeps to the paths from a
  // path.
  // - Standing in a habitat (habitatAt, slot 0x248, its +0x2c clear):
  //   habitatFromHere 0x49ebce - the tile past its gate (0x411285), then
  //   habitatNeighbourTile 0x49e9c2: one of the 8 tiles round it at random
  //   (itself only with none of them: 0x49e9b5, 0x49ebc8), on the same side
  //   of the fence (the habitat grid's) and one the unit's step cost (slot
  //   0x164) doesn't refuse. No gate: no pick.
  // - On zoo ground: slot 0x328's habitat (walkAboutExhibit) and the tile
  //   past its gate (0x411285); none, no gate, or its own tile: a path tile
  //   on a ring round it (ZTUnit's 0x428cc9: its own roll of the half
  //   widths, the ring's path tiles passable for it, one at random).
  // (measured: 2026-11-17, #243 - every staff member's walk about that
  // started on a path ended on one, 38 of 38, in zoos with paths about: the
  // path ring's pick; one from grass ended on grass.) (measured: 2026-11-18,
  // #288 - two paddocks, 5 minutes: keepers done in one walked to the 3 x 3
  // round the tile past its gate, outside; on zoo ground a keeper assigned
  // to both and one assigned none went to the tile past either gate at
  // random, and from that tile to a path tile on a ring; a guide assigned
  // to one the same with its gate.)
  // ours: the step cost's refusal is walkable() with its access
  int gx = -1, gy = -1;
  bool picked = false;
  {
    if (in) {
      int ox, oy;
      if (fences.pastGateTile(here, ox, oy)) {
        const int side = fences.exhibitAt(ox, oy);
        std::vector<std::pair<int, int>> round;
        for (int dx = -1; dx <= 1; dx++)
          for (int dy = -1; dy <= 1; dy++) {
            const int x = ox + dx, y = oy + dy;
            if ((dx || dy) && x >= 0 && y >= 0 && x < W && y < H && fences.exhibitAt(x, y) == side &&
                walkable(x, y, map, fences, m.access))
              round.push_back({x, y});
          }
        if (round.empty())
          round.push_back({ox, oy});
        std::tie(gx, gy) = round[static_cast<size_t>(rnd(static_cast<int>(round.size())))];
        picked = true;
        if (this->logRoutes)
          SDL_Log("[Path] %s: a stroll from %d,%d inside %s: past its gate %d,%d (exhibit %d, walkable %d, fit %d, thing %d), %zu tiles",
                  m.name.c_str(), sx, sy, in->name.c_str(), ox, oy, side, walkable(ox, oy, map, fences, m.access) ? 1 : 0,
                  static_cast<int>(fences.tileFit(ox, oy, map)),
                  this->index ? static_cast<int>(this->index->at(ox, oy)) : -1, round.size());
        ZT_STEP("0x49ebce", "Walk about from inside a habitat: a tile by its gate, outside",
                {"gate x", ox}, {"gate y", oy}, {"tiles", static_cast<int>(round.size())});
      }
    } else {
      const int hab = walkAboutExhibit(m, fences);
      int ox, oy;
      if (hab >= 0 && fences.pastGateTile(hab, ox, oy) && !(ox == sx && oy == sy)) {
        gx = ox;
        gy = oy;
        picked = true;
      }
      ZT_STEP("0x423a7e", "Walk about: first the tile past one of its habitats' gates",
              {"habitat", hab >= 0 && fences.exhibit(hab) ? fences.exhibit(hab)->name : std::string("none")},
              {"picked", picked ? "yes" : "no"});
      if (!picked) {
        const int px = rnd(Original::aiWalkRandomStaff) + 1 + Original::aiWalkBase;
        const int py = rnd(Original::aiWalkRandomStaff) + 1 + Original::aiWalkBase;
        std::vector<std::pair<int, int>> paths;
        for (int dx = -px; dx <= px; dx++)
          for (int dy = -py; dy <= py; dy++) {
            const int x = sx + dx, y = sy + dy;
            if ((dx == px || dx == -px || dy == py || dy == -py) && x >= 0 && y >= 0 && x < W && y < H &&
                map.isPath(x, y) && walkable(x, y, map, fences, m.access))
              paths.push_back({x, y});
          }
        ZT_STEP("0x428cc9", "Walk about: first a path tile on a ring round it", {"half width", px},
                {"half height", py}, {"tiles", static_cast<int>(paths.size())});
        if (!paths.empty()) {
          std::tie(gx, gy) = paths[static_cast<size_t>(rnd(static_cast<int>(paths.size())))];
          picked = true;
        } else if (sx + px < W && sy + py < H &&
                   !(map.isPath(sx, sy) && this->typeList[m.type].kind == Kind::Guide)) {
          // No path tile on it: 0x428cc9 gives back the last tile it looked
          // at, the ring's far corner (as Guests::walkAbout). Not a tour
          // guide on a path: its tile cost (0x58cfd6) blocks the grass there
          gx = sx + px;
          gy = sy + py;
          picked = true;
        }
      }
    }
    // (this one as near as it can get - 0x43db4d's search is asked for that,
    // the ring's and the neighbours' aren't. measured: 2026-12-23, a keeper
    // shut in the scenario 41 zoo's T. rex pen strolls to and fro inside its
    // gate. The search says no all the same with only the nearest laid - +0x88
    // still set, 0x414f60 - so on zoo ground the ring and the neighbours come
    // first and the nearest stays only with none of them: a guide on a path,
    // its gate on grass, strolls to a path tile, 7 of 7 measured. In a pen
    // the ring has no tile to give, 0x423ac2 passing only zoo ground)
    picked = picked && !(gx == sx && gy == sy);
    if (picked && findPath(m, gx, gy, map, fences, gx + 0.5f, gy + 0.5f, in ? Reach::Nearest : Reach::Goal))
      return true;
  }
  const bool pathOnly = map.isPath(sx, sy) && this->typeList[m.type].kind == Kind::Guide;
  auto passable = [&](int x, int y) {
    return x >= 0 && y >= 0 && x < W && y < H && walkable(x, y, map, fences, m.access) &&
           (!pathOnly || map.isPath(x, y));
  };
  std::vector<std::pair<int, int>> ring;
  for (int dx = -rx; dx <= rx; dx++)
    for (int dy = -ry; dy <= ry; dy++)
      if ((dx == rx || dx == -rx || dy == ry || dy == -ry) && passable(sx + dx, sy + dy))
        ring.push_back({sx + dx, sy + dy});
  ZT_STEP("0x43d948", "Walk about: a tile on a ring round it, at random", {"half width", rx},
          {"half height", ry}, {"tiles", static_cast<int>(ring.size())});
  if (!ring.empty()) {
    auto [gx, gy] = ring[static_cast<size_t>(rnd(static_cast<int>(ring.size())))];
    if (findPath(m, gx, gy, map, fences, gx + 0.5f, gy + 0.5f))
      return true;
  }
  const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  for (int i = rnd(4); i < 4; i++) {
    const int nx = sx + d[i][0], ny = sy + d[i][1];
    if (passable(nx, ny) && canStep(sx, sy, nx, ny, map, fences, m.access) &&
        findPath(m, nx, ny, map, fences, nx + 0.5f, ny + 0.5f))
      return true;
  }
  return picked && !in && findPath(m, gx, gy, map, fences, gx + 0.5f, gy + 0.5f, Reach::Nearest);
}

// A walk about's habitat from zoo ground: the staff class's slot 0x328.
// - The ZTKeeper class (zookeeper, scientist, marine specialist; 0x49db62):
//   with +0x2a0 clear, one of its assigned habitats (+0x260) at random; none
//   assigned, one at random of the habitat manager's (+0x1c) it may serve
//   (staffCanAssignToExhibit 0x423e01(keeper, 0, 1) giving 0, mayServe).
// - A tour guide (0x58af73): with +0x298 clear, one of its assigned (+0x260)
//   at random; none, one with animals (habitatsWithAnimals 0x440d9a).
// - A maintenance worker (0x4a95c9): none. (The helicopter's, ZTStaff's
//   0x61101d, any habitat at random: ours flies its own way, no walk about.)
// ours: +0x2a0 and +0x298 aren't kept (measured clear in task 1); the
// habitats are the named exhibits
int Staff::walkAboutExhibit(const Member &m, const Fences &fences) {
  const Kind k = this->typeList[m.type].kind;
  std::vector<int> list;
  if (k == Kind::Keeper || k == Kind::Scientist || k == Kind::Trainer) {
    for (int id : m.exhibits)
      if (fences.exhibit(id))
        list.push_back(id);
    if (list.empty())
      for (const Fences::Exhibit &e : fences.exhibits())
        if (e.named && !e.pocket && mayServe(m, e) == 0)
          list.push_back(e.id);
  } else if (k == Kind::Guide) {
    for (int id : m.exhibits)
      if (fences.exhibit(id))
        list.push_back(id);
    if (list.empty())
      for (const Fences::Exhibit &e : fences.exhibits())
        if (e.named && !e.pocket && e.animals > 0)
          list.push_back(e.id);
  }
  if (list.empty())
    return -1;
  return list[std::uniform_int_distribution<size_t>(0, list.size() - 1)(this->rng)];
}

// zoo.exe 0x423e01 (staffCanAssignToExhibit), as the keeper's walk about
// pick 0x49db62 asks it, (keeper, 0, 1); 0 for any unit not of the ZTKeeper
// class. 1: the habitat's tile list (+0x40) under 2. 2: a tank and not a
// marine specialist, or land and one (habitat slot 0x20 against the staff
// slot 0x16c). Else 0 with an animal there it looks after (+0x6c,
// staffCaresForAnimal 0x423f00), dirt on its tiles it cleans (slot 0x324),
// a tank's purity (+0x1a8) under its cCleanTankThreshold (+0x208), or a
// show tank and a marine specialist (type 9552); else 2.
// ours: a show tank's linked performers (0x498958's list) aren't asked
// apart; the show tank's own rule covers the marine specialist
int Staff::mayServe(const Member &m, const Fences::Exhibit &ex) const {
  const Type &t = this->typeList[m.type];
  if (!(t.kind == Kind::Keeper || t.kind == Kind::Scientist || t.kind == Kind::Trainer))
    return 0;
  if (ex.tiles.size() < 2)
    return 1;
  if (ex.tank != (t.kind == Kind::Trainer))
    return 2;
  if (this->animals)
    for (const Animals::Member &a : this->animals->members())
      if (a.exhibit == ex.id && !a.boxed && caresFor(m, a.type))
        return 0;
  if (!dungFor(m, ex.id).empty())
    return 0;
  if (ex.tank && ex.purity < static_cast<float>(t.cleanTankThreshold))
    return 0;
  if (ex.tank && ex.show && t.kind == Kind::Trainer)
    return 0;
  return 2;
}

// measured: 2026-11-17 (#243, the Lab's Play original, the unit read 20
// times a second): staff with nothing to do don't stand between walks on a
// timer of their own. The keeper's chooser (zoo.exe 0x423d04) runs every
// frame of the unit's update (0x43494e calls class slot 0x38 each frame
// unless the drop pause +0x14c runs) and acts as soon as a walk ends, so
// work is looked for on arrival; there's no every-few-seconds check (the
// type's cWorkCheck goes into +0x288 at hire, 0x457a83, and nothing counts
// it). Nothing to do: a keeper in a zoo with habitats (keeperGoToHabitat
// 0x49d539, task 0x65, whose pick finds none: 0x49dafe) stands one play of
// its idle animation before the next walk about - 4.14-4.22 s each of 8
// times, the zookeeper's stand being 33 frames at 125 ms (fKeeperRoutine
// 0x4a8763 -> 0x421eb7 queues that play); with no habitats at all (0x49d524
// counts none: the zoo's own ground isn't one, read live) it's task 1
// "Can't find a habitat" and it walks on at once (0.1-0.2 s, 14 walks), as
// a maintenance worker does (0.1-0.2 s, 15 walks). (The routine plays
// nothing at a keeper's duties, task 0x6e - 0x49ee0f - or going for an
// escaped animal, 0x6f - 0x50de9f -, nor a guide's at a viewing area,
// 0x58abff: those only set a developer's status text, as the debug overlays,
// class slot 0x64, 0x610f8f and 0x61b61d, show; no counterpart)
// The set it plays is ZTStaff::startBehaviour 0x416781 (class slot 0x48):
// ZTUnit's 0x43ca83 with no land list, so its type's [AmbientAnims]
// (0x43cb33, the first range holding its happiness, only with no set
// running) - or [AmbientAnimsUnderwater] / [AmbientAnimsSurface] /
// [AmbientAnimsWater] by its water state; every staff type's lists are
// -100..100 bZooRoutine, the routine above. A maintenance worker's
// bZooRoutine is fMaintRoutine 0x4a945f -> 0x4a941a: one of the maint class
// (isKindOf, type slots 0x18 / 0x1c) plays its current animation once
// (0x42201e -> unitPlayCurrentAnim 0x421eb7, the line's flag from unit
// +0xf9) - the walk about's end, measured above as walking on at once.
// Tour guides (measured 2026-11-17, Lab Play original, two guides by a
// zebra paddock with no trip to take - B:/zt1-shots/r10-staffshows/
// poll-guide*.txt): each walk about (task 1) ends in one play of its idle
// animation, 'stand' (2.63-2.81 s, 21 frames x 125 ms; the other guide's
// 4.0 s), then the next walk: its bZooRoutine is fGuideRoutine 0x58a998 ->
// 0x58a929, which, off a talk (task 0x77), plays the current animation
// once (unitPlayCurrentAnim 0x421eb7). A trip's legs (task 0x76) pause
// 0.2 s. (Not measured in a zoo with no exhibits: the routine doesn't
// look at habitats, so it stands there too.)
bool Staff::idleOriginal(const Member &m) const {
  if (Features::staffPaths)
    return false;
  const Kind k = this->typeList[m.type].kind;
  return k == Kind::Keeper || k == Kind::Scientist || k == Kind::Trainer || k == Kind::Maint || k == Kind::Guide;
}
void Staff::idleStep(Member &m, const WorldMap &map, Fences &fences) {
  const Kind k = this->typeList[m.type].kind;
  if (m.walksLeft > 0) {
    // (the stand's over: off on the walk about)
    m.walksLeft = 0;
    wander(m, map, fences);
    return;
  }
  if (m.workCheck <= 0) {
    const bool found = findWork(m, map, fences);
    ZT_STEP("0x423d04", "The chooser, on arrival: work?",
            {"found", found ? kJobNames[std::clamp(static_cast<int>(m.job), 0, 9)] : "nothing"},
            {"duty", this->rm ? dutyText(m) : std::string()});
    if (found)
      return;
  }
  bool habitats = false;
  for (const Fences::Exhibit &e : fences.exhibits())
    habitats = habitats || !e.pocket;
  // (straight from a job: its last play stands for the idle one)
  if (((k == Kind::Keeper || k == Kind::Scientist || k == Kind::Trainer) && habitats && m.lastPlay <= 0) || k == Kind::Guide) {
    m.idleLeft = std::max(0.1f, animSeconds(m, "idle"));
    m.walksLeft = 1;
    m.anim = "idle";
    m.animTime = 0;
    ZT_STEP("0x4a8763", "Nothing to do: one play of its idle animation", {"seconds", m.idleLeft});
    return;
  }
  wander(m, map, fences);
}

// fWalk, kept to the paths: on a path, off along it to another bit of
// path a few tiles away; off one, to the nearest path; no path near, it
// stands where it is (nobody roams open ground with nothing there).
// staffpaths off: the original's walk about (0x43d948), as task 1's tick
// runs it (zoo.exe Task1::tick 0x436244: in task 1, not arrived, no target
// and no job - class slot 0x1e0, ZTUnit's walkOnWhenRouteDone 0x43dd1d:
// the route list +0x154 emptied, unitWalkAbout, made: 0x422127(0, 1)).
// None made, the destination still unset: task 1 again (slot 0x1d8(1, 1),
// slot 0x184 0x43eb52 allowing it off a building's task 0x66-0x6a), tried
// again the next update - ours: it stands an update (Original::updateMs)
// and walks about again (walksLeft), the chooser not asked meanwhile
void Staff::wander(Member &m, const WorldMap &map, const Fences &fences) {
  if (!Features::staffPaths) {
    const bool walk = walkAbout(m, map, fences);
    ZT_STEP("0x43dd1d", "Task 1: a walk about (walkOnWhenRouteDone)", {"walk about", walk ? "yes" : "none yet"});
    if (!walk) {
      m.idleLeft = static_cast<float>(Original::updateMs) / 1000.0f;
      m.walksLeft = 1;
    }
    return;
  }
  const int W = map.getWidth(), H = map.getHeight();
  int sx = static_cast<int>(std::floor(m.x)), sy = static_cast<int>(std::floor(m.y));
  // (staffpaths off: all ground counts as path, so they wander it freely)
  auto pathLike = [&](int x, int y) { return !Features::staffPaths || map.isPath(x, y); };
  bool onPath = pathLike(sx, sy);
  // (standing in a land exhibit, come out of one inside it: out by its gate)
  const Fences::Exhibit *in = fences.exhibit(fences.exhibitAt(sx, sy));
  const int access = m.access >= 0 || !in || in->tank ? m.access : in->id;
  std::vector<std::pair<int, int>> reach;
  std::vector<char> seen(static_cast<size_t>(W) * H, 0);
  std::queue<std::pair<int, int>> q;
  q.push({sx, sy});
  if (sx >= 0 && sy >= 0 && sx < W && sy < H)
    seen[sy * W + sx] = 1;
  const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  const int radius = !Features::staffPaths ? kWanderRadius : onPath ? kWanderRadius + 3 : 15;
  while (!q.empty()) {
    auto [x, y] = q.front();
    q.pop();
    if (onPath && std::abs(x - sx) + std::abs(y - sy) >= 2)
      reach.push_back({x, y});
    if (!onPath && pathLike(x, y)) {
      reach = {{x, y}}; // the nearest path
      break;
    }
    for (auto &dd : d) {
      int nx = x + dd[0], ny = y + dd[1];
      if (nx < 0 || ny < 0 || nx >= W || ny >= H || seen[ny * W + nx])
        continue;
      if (std::abs(nx - sx) > radius || std::abs(ny - sy) > radius)
        continue;
      if (onPath && !pathLike(nx, ny))
        continue;
      if (!walkable(nx, ny, map, fences, access) || !canStep(x, y, nx, ny, map, fences, access))
        continue;
      seen[ny * W + nx] = 1;
      q.push({nx, ny});
    }
  }
  // (no path near: as with the addition off, a tile by its gate)
  if (reach.empty() && in && !in->tank && walkAbout(m, map, fences))
    return;
  if (reach.empty()) {
    m.idleLeft = kIdleSeconds * 2;
    m.walksLeft = 0;
    return;
  }
  auto [gx, gy] = reach[std::uniform_int_distribution<size_t>(0, reach.size() - 1)(this->rng)];
  findPath(m, gx, gy, map, fences, gx + 0.5f, gy + 0.5f);
}

// The sound its work plays (fPlayWithSound in its behaviour sets: sweep,
// fix, feed_herb, feed_carn, rake), once a go, heard from where it is
void Staff::workSound(const Member &m, const std::string &anim) const {
  static const std::map<std::string, std::string> keyOf = {
      {"sweep", "sweep"}, {"fix", "fix"}, {"feedh", "feed_herb"}, {"feedc", "feed_carn"},
      {"clean", "rake"}, {"bag", "sweep"}, {"heal", "heal_animal"}, {"empty", "empty_trash"},
      // (marine specialists in a tank: bFeedTank, bClean, bSubheal)
      {"subfeed", "feed_carn"}, {"subclean", "subpoo"}, {"subheal", "heal_animal"}};
  auto k = keyOf.find(anim);
  if (k == keyOf.end())
    return;
  const Type &t = this->typeList[m.type];
  auto s = t.sounds.find(k->second);
  float dx = 0, dy = 0;
  if (s != t.sounds.end() && this->viewOffset && this->viewOffset(m.x, m.y, dx, dy))
    Sound::get().playAt(s->second.first, dx, dy, s->second.second);
}

// A [Sounds] key's sound, heard from where it is (fPlayWithSound)
void Staff::soundAt(const Member &m, const std::string &key) const {
  const Type &t = this->typeList[m.type];
  auto s = t.sounds.find(key);
  float dx = 0, dy = 0;
  if (s != t.sounds.end() && this->viewOffset && this->viewOffset(m.x, m.y, dx, dy))
    Sound::get().playAt(s->second.first, dx, dy, s->second.second);
}

// ours: a work animation queued so many times
void Staff::play(Member &m, const std::string &anim, int times) {
  workSound(m, anim);
  m.anim = anim;
  m.animTime = 0;
  m.playsLeft = times;
  m.steps.clear();
  m.reverse = false;
  m.path.clear();
}

// A work's behaviour set from its type's .ai, step by step (bHeal, bClean,
// bBagDino...: zoo.exe's jobs start them by name - Job2 0x5084b3, Job4
// 0x47002e, Job12 0x50e211); a type without it plays ours' anim so many
// times
void Staff::playSet(Member &m, const std::string &set, const std::string &anim, int times) {
  const Type &t = this->typeList[m.type];
  auto it = t.sets.find(set);
  if (it == t.sets.end()) {
    play(m, anim, times);
    return;
  }
  m.steps = it->second;
  m.playsLeft = static_cast<int>(m.steps.size());
  m.animTime = 0;
  m.path.clear();
  startStep(m);
}

// The set's next step: its animation (backwards for fPlayReverse), its sound
void Staff::startStep(Member &m) {
  if (m.playsLeft <= 0 || static_cast<size_t>(m.playsLeft) > m.steps.size())
    return;
  const Type::Step &step = m.steps[m.steps.size() - static_cast<size_t>(m.playsLeft)];
  m.anim = step.anim;
  m.reverse = step.reverse;
  if (!step.sound.empty())
    soundAt(m, step.sound);
}

void Staff::climb(Member &m, float x, float y, float z, bool down, bool inside, int water, const WorldMap &map) {
  m.climbFrom[0] = m.x;
  m.climbFrom[1] = m.y;
  m.climbFrom[2] = groundAt(map, m.x, m.y) + m.z;
  m.climbTo[0] = x;
  m.climbTo[1] = y;
  m.climbTo[2] = groundAt(map, x, y) + z;
  m.climbTime = 0;
  m.climbing = true;
  m.climbDown = down;
  m.climbInside = inside;
  m.climbWater = water;
  m.water = 1;
  m.anim = "climb";
  m.animTime = 0;
  m.playsLeft = 0;
  m.path.clear();
  m.pathAt = 0;
  if (std::hypot(x - m.x, y - m.y) > 0.01f)
    // A descending climber backs down: keep facing the rungs, rather
    // than turning away from the wall with the direction of travel.
    face(m, down ? 2 * m.x - x : x, down ? 2 * m.y - y : y);
}

// fMaintRoutine: a worn fence or a run-down tank filter it's assigned to,
// the nearest it can reach
bool Staff::findWork(Member &m, const WorldMap &map, Fences &fences) {
  ZT_FN("", "Finding work");
  const Type &t = this->typeList[m.type];
  // zoo.exe 0x50cd14: keepers catch zoo animals; scientists contain
  // dinosaurs only after the helicopter has tranquilized them.
  if ((t.kind == Kind::Keeper || t.kind == Kind::Scientist) && catchWork(m, map, fences))
    return true;
  if (t.kind == Kind::Keeper || t.kind == Kind::Scientist || t.kind == Kind::Trainer)
    return keeperWork(m, map, fences);
  if (t.kind == Kind::Guide)
    return tourWork(m, map, fences);
  if (t.kind != Kind::Maint)
    return false;
  // The zoo's work list (zoo.exe 0x638fa0, kept by Staff::noticeWork from
  // what was posted to maintenance, 0x434e30): 10030 a bin over 12 full
  // (job 9), 10031 litter (7), 10032 dung on the grounds (0xb), 10033 /
  // 10034 a worn fence's tile (0x10), 10035 a filter decayed past
  // cFilterDecayedHealth / 10036 one broken, its health 0 (0x1a). 10034 and
  // 10036 are flagged (+0xc) and at the list's front, the rest at its back.
  // Task78_MaintFindWork (0x439cd0, the loop at 0x4a1c8d) takes, among the
  // entries whose duty is ticked (9 trash, 7/0xb sweep, 0x10 fences, 0x1a
  // filters), the nearest by squared tile distance from the worker's tile to
  // the entry's (0x4a1d98), the first in the list's order on a tie; once the
  // best is flagged the look stops at the first unflagged one, so urgent
  // work comes before all other. An entry a worker holds (+8) is taken only
  // by one strictly nearer to it than its holder (0x4a1ee2) - so never by its
  // own holder - and the holder drops its job (0x49e56b: slot 0x174)
  noticeWork(map, fences);
  struct Entry {
    bool flagged;
    Job job;
    Fences::Edge edge;
    int item;   // the filter (its index now), bin, litter or dung
    int ex, ey; // the entry's tile
    long long dist;
    Member *holder;
    int entry; // the work list entry's id
  };
  const int mx = static_cast<int>(std::floor(m.x)), my = static_cast<int>(std::floor(m.y));
  auto tileDist = [](int ax, int ay, int bx, int by) {
    return static_cast<long long>(ax - bx) * (ax - bx) + static_cast<long long>(ay - by) * (ay - by);
  };
  // (an entry whose tile it found no way to before is passed over until the
  // list is cleared: 0x4a1d4c, the worker's +0x27c)
  // (staffInvalidHas 0x4167a9: a find over +0x27c..+0x280)
  auto invalid = [&](int ex, int ey) {
    return std::find(m.invalid.begin(), m.invalid.end(), std::make_pair(ex, ey)) != m.invalid.end();
  };
  // Work that's gone (litter swept with its neighbour's, a can emptied, a
  // fence mended): its job frees the entry when it finds nothing there
  // (Job16_GoToFence 0x59a497, Job11_GoToZoodoo 0x4a3f13, Job10's begin
  // 0x481981 -> 0x4a97e5)
  // (ours: freed as the look comes to it, where the original takes it and
  // its job frees it on the next tick)
  for (size_t i = 0; i < this->work.size();) {
    if (!workGone(this->work[i], fences)) {
      i++;
      continue;
    }
    if (Member *h = this->member(this->work[i].holder))
      if (h->workEntry == this->work[i].id)
        h->workEntry = -1;
    this->work.erase(this->work.begin() + static_cast<std::ptrdiff_t>(i));
  }
  std::vector<Entry> entries;
  for (const WorkEntry &w : this->work) {
    const int duty = w.job == Job::Trash ? 0 : w.job == Job::Fence ? 2 : w.job == Job::Filter ? 3 : 1;
    if (!m.duties[duty] || invalid(w.x, w.y))
      continue;
    Member *h = w.holder >= 0 ? this->member(w.holder) : nullptr;
    const long long dist = tileDist(mx, my, w.x, w.y);
    if (h) {
      // (ours: a holder already at its work isn't taken from - its distance
      // is the least there can be)
      if (h->job == w.job && h->pathAt >= h->path.size())
        continue;
      const int hx = static_cast<int>(std::floor(h->x)), hy = static_cast<int>(std::floor(h->y));
      if (!(dist < tileDist(hx, hy, w.x, w.y)))
        continue;
    }
    const int item = w.job == Job::Filter ? filterAt(fences, w.x, w.y) : w.item;
    entries.push_back({w.flagged, w.job, w.edge, item, w.x, w.y, dist, h, w.id});
  }
  // Flagged first (the list's front), then nearest
  // (loaded at a job: its job and the job's place come back with its task
  // state, 0x454aaf, and task 0x78 looks for none with one, 0x439cd0)
  auto saved = [&](const Entry &e) { return e.ex == m.savedWorkX && e.ey == m.savedWorkY; };
  std::stable_sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
    if (saved(a) != saved(b)) return saved(a);
    if (a.flagged != b.flagged) return a.flagged;
    return a.dist < b.dist;
  });
  if (!entries.empty() && m.savedWorkX >= 0) {
    if (saved(entries.front()))
      ZT_STEP("0x454aaf", "Loaded at a job: on with it", {"x", m.savedWorkX}, {"y", m.savedWorkY});
    m.savedWorkX = m.savedWorkY = -1;
  }
  ZT_STEP("0x439cd0", "Maintenance: the work list, urgent first, then the nearest (squared tiles)",
          {"jobs", static_cast<int>(entries.size())},
          {"nearest", entries.empty() ? "none" : kJobNames[std::clamp(static_cast<int>(entries.front().job), 0, 9)]},
          {"urgent", entries.empty() ? 0 : entries.front().flagged ? 1 : 0},
          {"distance", entries.empty() ? 0.0f : std::sqrt(static_cast<float>(entries.front().dist))});
  auto takeOver = [&](const Entry &s) {
    Member *h = s.holder;
    if (h) {
      ZT_STEP("0x4a1ee2", "Nearer than the worker that had it: taken over, the other drops its job");
      // (0x49e56b: the holder's +0x2c0 and the entry's +8 cleared, slot 0x174)
      if (h->workEntry == s.entry)
        h->workEntry = -1;
      if (WorkEntry *w = this->workEntry(s.entry))
        w->holder = -1;
      h->job = Job::None;
      h->path.clear();
      h->pathAt = 0;
      h->jobItem = h->jobFilter = -1;
      h->jobEdge = {false, -1, -1};
      h->anim = "idle";
      h->animTime = 0;
      h->idleLeft = 0;
      h->workCheck = 0;
      h->dutyId = kMaintMonitoring;
      h->dutyArg.clear();
    }
    takeEntry(m, s.entry);
  };
  // No way to it: its tile goes on the worker's list (the jobs' route
  // failures: 0x4a20e1, 0x4a289f, 0x595af4, 0x5ec29f, 0x61b0e6 -> 0x4a97ed),
  // the entry let go and left on the list (0x5ec2cf: +8 and +0x2c0 cleared)
  // (ours: the next entry is tried in the same look, where the original
  // takes it on its next tick)
  auto noWay = [&](const Entry &s) {
    if (!invalid(s.ex, s.ey))
      m.invalid.push_back({s.ex, s.ey});
  };
  for (const Entry &s : entries) {
    // (litter: Job7_GoToTrashPile's whileGoing 0x52cfa0 - a route to its
    // tile, 0x422238; none, the tile onto its list, 0x4a97ed, and the job's
    // off: +0x2a4, the entry let go)
    if (s.job == Job::Litter || s.job == Job::Dung) {
      const ZooItems::Item *it = this->items->item(s.item);
      if (it && findPath(m, s.ex, s.ey, map, fences, it->x, it->y)) {
        takeOver(s);
        m.job = s.job;
        m.jobItem = s.item;
        m.dutyId = s.job == Job::Dung ? kGoingToCleanUp : kGoingToSweep;
        return true;
      }
      noWay(s);
      continue;
    }
    if (s.job == Job::Trash) {
      // zoo.exe 0x4271a1 (Job9_GoToTrashCan's whileGoing): a route to the
      // can's own tile; none, and that tile goes on the list and one of its
      // four neighbours (tileNeighbours4 0x4171a1), picked at random, is
      // tried; no way there either, and it goes on the list too and the
      // job's off
      auto reach = [&](int tx, int ty) {
        return walkable(tx, ty, map, fences) && findPath(m, tx, ty, map, fences, tx + 0.5f, ty + 0.5f);
      };
      bool there = reach(s.ex, s.ey);
      if (!there) {
        noWay(s);
        const int d[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
        const auto &dd = d[std::uniform_int_distribution<int>(0, 3)(this->rng)];
        const int nx = s.ex + dd[0], ny = s.ey + dd[1];
        there = reach(nx, ny);
        if (!there && !invalid(nx, ny)) {
          ZT_STEP("0x4271a1", "Couldn't reach the trash can's tile or the neighbour tried: both on its list",
                  {"x", nx}, {"y", ny});
          m.invalid.push_back({nx, ny});
        }
      }
      if (there) {
        takeOver(s);
        m.job = Job::Trash;
        m.jobItem = s.item;
        m.dutyId = kGoingToCan;
        return true;
      }
      continue;
    }
    if (s.job == Job::Filter) {
      if (s.item < 0 || s.item >= static_cast<int>(fences.filters().size()))
        continue;
      // A tile beside its footprint, the nearest first
      const Fences::Filter &f = fences.filters()[s.item];
      const Fences::FilterType &k = fences.filterType(f.file);
      std::vector<std::pair<long long, std::pair<int, int>>> sides;
      for (int ty = f.y - 1; ty <= f.y + k.footprintY; ty++)
        for (int tx = f.x - 1; tx <= f.x + k.footprintX; tx++) {
          bool edge = tx == f.x - 1 || ty == f.y - 1 || tx == f.x + k.footprintX || ty == f.y + k.footprintY;
          bool corner = (tx == f.x - 1 || tx == f.x + k.footprintX) && (ty == f.y - 1 || ty == f.y + k.footprintY);
          if (edge && !corner && walkable(tx, ty, map, fences))
            sides.push_back({tileDist(mx, my, tx, ty), {tx, ty}});
        }
      std::stable_sort(sides.begin(), sides.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
      for (const auto &sd : sides) {
        auto [tx, ty] = sd.second;
        if (findPath(m, tx, ty, map, fences, tx + 0.5f, ty + 0.5f)) {
          takeOver(s);
          m.job = Job::Filter;
          m.jobFilter = s.item;
          m.jobEdge = {false, -1, -1};
          m.dutyId = kGoingToFilter;
          return true;
        }
      }
      noWay(s);
      continue;
    }
    // A fence: stand at the tile's side nearest the piece
    float ex = s.ex + 0.5f, ey = s.ey + 0.5f;
    float fx = s.edge.alongX ? s.edge.x + 0.5f : static_cast<float>(s.edge.x);
    float fy = s.edge.alongX ? static_cast<float>(s.edge.y) : s.edge.y + 0.5f;
    ex += (fx - ex) * 0.5f;
    ey += (fy - ey) * 0.5f;
    if (findPath(m, s.ex, s.ey, map, fences, ex, ey)) {
      if (s.flagged)
        ZT_STEP("0x439cd0", "A worn fence's own side: before any other work", {"distance", std::sqrt(static_cast<float>(s.dist))});
      takeOver(s);
      m.job = Job::Fence;
      m.jobEdge = s.edge;
      m.jobFilter = -1;
      m.dutyId = kGoingToFix;
      return true;
    }
    noWay(s);
  }
  return false;
}

// ----------------------------------------------------------------------------
// Keepers, scientists, marine specialists (fKeeperRoutine): their assigned
// exhibits in turn. An exhibit needs a visit when its food is running low
// or there's dung to rake (a tank: food, or its water is dirty). Keepers
// walk to its gate ("Going to Exhibit 1"), in ("Entering Exhibit 1"), put
// food down ("Placing food", feedh or feedc three times), rake each pile
// ("Raking up poo", clean four times) and come out ("Exiting exhibit").
// Marine specialists work from the gate's platform: food in, then the
// water cleaned (cCleanTankPct a go, "Cleaning the tank").
// ----------------------------------------------------------------------------
// ours: turns it toward a point
void Staff::face(Member &m, float x, float y) {
  float d = std::hypot(x - m.x, y - m.y);
  if (d > 0.001f) {
    m.fx = (x - m.x) / d;
    m.fy = (y - m.y) / d;
  }
}

std::string Staff::foodFor(int exhibit, const Fences &fences, bool &carnivore) const {
  const Fences::Exhibit *ex = fences.exhibit(exhibit);
  // (carnivore: the keeper's food type +0x2a4 is 1, carnchow - zoo.exe
  // 0x5084b3 plays bFeedCarn only then; the same index makes the food it
  // puts down, 0x48f7ca -> 0x5080ee's table 0x64e6ec, so dinocarn and chum
  // go down with bFeedHerb)
  carnivore = ex && ex->testCarnivore && !ex->testDino && !ex->tank;
  if (!ex)
    return "herbchow";
  // Real animals: the first one's keeper food (food.cfg's order)
  if (this->animals)
    for (const Animals::Member &a : this->animals->members())
      if (a.exhibit == exhibit) {
        // (food.cfg, then Dinosaur Digs' food01.cfg and Marine Mania's
        // food02.cfg after it: cKeeperFoodType counts on through them)
        const std::string food = this->animals->keeperFoodOf(a.type);
        carnivore = food == "carnchow";
        return food;
      }
  return ex->tank ? "fish" : ex->testDino ? (ex->testCarnivore ? "dinocarn" : "dinogras")
                                          : (ex->testCarnivore ? "carnchow" : "herbchow");
}

// zoo.exe 0x423f00: not an egg left by its mother (+0x395 with +0x3a6), and
// the animal type's keeper (cKeeper, +0x2f0: 9500 a zookeeper, 9551 a
// scientist, 9552 a marine specialist) is this staff member's type (its
// slot 0x20)
bool Staff::caresFor(const Member &m, int animalType) const {
  if (!this->animals || animalType < 0 || animalType >= static_cast<int>(this->animals->types().size()))
    return false;
  const int keeper = this->animals->types()[animalType].keeper;
  const Kind kind = this->typeList[m.type].kind;
  return keeper == 9551 ? kind == Kind::Scientist : keeper == 9552 ? kind == Kind::Trainer : kind == Kind::Keeper;
}

// The animal to feed (zoo.exe 0x49f01a, from keeperFoodDuty 0x49efa6): of
// the habitat's animals in turn (+0x6c..+0x70), those it looks after
// (0x423f00; ours: not crated), not on its +0x270 list (no way to them),
// with none of their own keeper food there (0x4a85da with the type's
// cKeeperFoodType +0x3c8, under 1), not eggs (+0x395) and in this habitat
// (0x4161da) - the first of them hungry (+0x2b0 at its cHungerThreshold,
// type +0x20c) at once, else one of them at random
int Staff::animalToFeed(const Member &m, int exhibit) {
  if (!this->animals || !this->items)
    return -1;
  std::vector<int> fits;
  for (const Animals::Member &a : this->animals->members()) {
    if (a.exhibit != exhibit || a.boxed || a.egg || !caresFor(m, a.type) ||
        std::find(m.unreachable.begin(), m.unreachable.end(), a.id) != m.unreachable.end() ||
        this->items->foodIn(exhibit, this->animals->keeperFoodOf(a.type)) > 0)
      continue;
    if (a.hunger >= this->animals->types()[a.type].hungerThreshold)
      return a.id;
    fits.push_back(a.id);
  }
  if (fits.empty())
    return -1;
  return fits[std::uniform_int_distribution<size_t>(0, fits.size() - 1)(this->rng)];
}

// zoo.exe ZTKeeper slot 0x324 (0x42404e): the dirt object's type id (its
// slot 0x20, cNameID) on the keeper type's +0x20c list, cDirt
bool Staff::cleans(const Member &m, const ZooItems::Item &dung) const {
  if (dung.kind != ZooItems::Kind::Dung || m.type < 0 || m.type >= static_cast<int>(this->typeList.size()) || !this->items)
    return false;
  const std::vector<int> &dirt = this->typeList[m.type].dirt;
  return std::find(dirt.begin(), dirt.end(), this->items->dirtType(dung)) != dirt.end();
}

std::vector<int> Staff::dungFor(const Member &m, int exhibit) const {
  std::vector<int> out;
  if (!this->items)
    return out;
  for (int id : this->items->ofKind(ZooItems::Kind::Dung, exhibit))
    if (const ZooItems::Item *it = this->items->item(id))
      if (cleans(m, *it))
        out.push_back(id);
  return out;
}

// ours: a show started at once (Shows::claimSpecialist) takes a specialist that's between two
// tanks' duties: on its way to a tank (job Visit, in no tank, not in the water)
bool Staff::betweenDuties(const Member &m) const {
  return m.job == Job::Visit && m.tank < 0 && !m.water && !m.climbing;
}

bool Staff::needsVisit(const Member &m, int exhibit, const Fences &fences) const {
  const Fences::Exhibit *ex = fences.exhibit(exhibit);
  if (!ex || !this->items)
    return false;
  // (its show wants a specialist: 0x41680c at 0x49d3a6)
  if (ex->show && this->shows && this->typeList[m.type].kind == Kind::Trainer && this->shows->wantsSpecialist(exhibit))
    return true;
  // measured: 2026-11-18 (#297, the Lab's Play original, an unassigned marine
  // specialist): a tank with no animal in it, its water dirty (purity 20), was
  // the first it went to - a tank's murky water is work with nobody in it
  // (dirt it cleans is too, on land as well: the tiles looked at whatever's
  // there, 0x49d2e4)
  if (ex->animalCount() <= 0)
    return !dungFor(m, exhibit).empty() || (ex->tank && ex->water > 0 && ex->purity < kMurkyPurity);
  // Real animals (zoo.exe 0x49d202): one to heal (health 85% or less), one
  // hungry with no food, any poo, or not visited for a while - never
  // visited, or longer ago than the service interval (habitatMgr +100
  // against the habitat's +0xec stamp), food there or not: a marine
  // specialist went into a tank with food in it only when an animal starved
  if (ex->animals > 0 && this->animals) {
    // (of the animals it looks after alone, staffCaresForAnimal at 0x49d2c1 -
    // and due only with one of those there, 0x49d3b3: a marine specialist kept
    // going back to a tank of hurt sea lions, a zookeeper's, never healing
    // them, and missed its shows)
    bool heal = false, starving = false, mine = false;
    float food = this->items->foodIn(exhibit);
    // (hungry with none of its own food: animalHungryNoFood 0x49d3e1 ->
    // habitatKeeperFoodCheck 0x4a8624, its keeper food +0x3c8 alone)
    for (const Animals::Member &a : this->animals->members())
      if (a.exhibit == exhibit && !a.boxed && caresFor(m, a.type)) {
        mine = true;
        heal = heal || this->animals->needsHealing(a);
        starving = starving || (!a.egg && a.hunger >= this->animals->types()[a.type].hungerThreshold &&
                                this->items->foodIn(exhibit, this->animals->keeperFoodOf(a.type)) <= 0);
      }
    if(ex->show)starving=false;
    bool poo = !dungFor(m, exhibit).empty(); // (0x49d375: slot 0x324, its cDirt)
    auto last = this->lastVisit.find(exhibit);
    bool due = mine && (last == this->lastVisit.end() || this->clock - last->second > kRevisitSeconds);
    // (a tank: its water murky too - under tanks.cfg murkyWaterPurity 60,
    // zoo.exe 0x49f22b)
    bool murky = ex->tank && ex->water > 0 && ex->purity < kMurkyPurity;
    ZT_STEP("0x49d202", "Does it need a visit? (one to heal, one starving, dung, murky water, or due)",
            {"exhibit", exhibit}, {"to heal", heal ? 1 : 0}, {"starving", starving ? 1 : 0}, {"dung", poo ? 1 : 0},
            {"murky", murky ? 1 : 0}, {"due", due ? 1 : 0}, {"food there", food},
            {"visit", heal || starving || poo || due || murky ? "yes" : "no"});
    return heal || starving || poo || due || murky;
  }
  float low = ex->animalCount() * ZooItems::kFoodPerAnimal * 0.5f;
  bool hungry = !ex->show && this->items->foodIn(exhibit) < low;
  if (ex->tank)
    return hungry || (ex->water > 0 && ex->purity < kMurkyPurity);
  (void)m;
  return hungry || !dungFor(m, exhibit).empty();
}

// zoo.exe 0x444827 (animalRateExhibit, when the habitat's +0x2d says to
// recount; read through 0x4a89cb / 0x42f5c9): +0xf0 counts the ZTKeeper-class
// units on the habitat's tiles whose task is 0x6e (their duties there), +0x132
// is set when there's any. +0xf4 counts the staff headed for it: one up as
// Task65_KeeperGoToHabitat's whileGoing (0x423f57) sets off for it, one down
// (staffNotifyHabitat 0x4a879f, through ZTKeeper slot 0x2d8 0x4167db) when
// the keeper's destination changes - its next pick - so a keeper at its duties
// there is counted in both.
// ours: our visit's phases stand for the tasks - 0 (and a tank's 30, climbing
// in, task 0x7e) on the way, the work inside task 0x6e; once ours walks or
// climbs out (6, 24, 26, 27, 29) the original's keeper has picked its next
// habitat already, so it's counted in neither. Inside is the original's
// inAssignedHabitat (0x49f6b7): the habitat at its destination's tile is the
// one at its own
void Staff::keepersAt(int exhibit, int self, const Fences &fences, int &inDuties, int &headed) const {
  inDuties = headed = 0;
  const Fences::Exhibit *ex = fences.exhibit(exhibit);
  for (const Member &o : this->list) {
    const Kind k = this->typeList[o.type].kind;
    if (o.id != self && o.showTank == exhibit) { // (conducting its show: task 0x6e, job 0x13)
      headed++;
      inDuties += o.tank == exhibit ? 1 : 0;
      continue;
    }
    if (o.id == self || o.job != Job::Visit || o.visit != exhibit ||
        !(k == Kind::Keeper || k == Kind::Scientist || k == Kind::Trainer))
      continue;
    if (o.phase == kAsNearAsItCan || o.phase == 6 || o.phase == 24 || o.phase == 26 || o.phase == 27 || o.phase == 29)
      continue;
    headed++;
    const bool inside = ex && ex->tank ? o.tank == exhibit && o.phase != 0 && o.phase != 30
                                       : o.phase != 0 && fences.exhibitAt(static_cast<int>(std::floor(o.x)),
                                                                          static_cast<int>(std::floor(o.y))) == exhibit;
    inDuties += inside ? 1 : 0;
  }
}

bool Staff::keeperWork(Member &m, const WorldMap &map, Fences &fences, int finished) {
  // Exhibits gone (a fence taken out) leave the schedule
  m.exhibits.erase(std::remove_if(m.exhibits.begin(), m.exhibits.end(),
                                  [&](int ex) { return !fences.exhibit(ex); }),
                   m.exhibits.end());
  // Its own exhibits; unassigned, every exhibit it can look after (as the
  // original: "Going to Exhibit 2" with no assignment)
  std::vector<int> list = m.exhibits;
  if (list.empty()) {
    const Type &t = this->typeList[m.type];
    for (const Fences::Exhibit &e : fences.exhibits()) {
      // measured: 2026-11-18 (#297, the Lab's Play original, an unassigned marine
      // specialist, two joined tanks): it went to the show tank with no animal in
      // it, its water dirty, before the home tank with the orcas - every habitat
      // is a candidate, those with nothing for it dropped by needsVisit (0x49d202)
      if (!e.named)
        continue;
      // (scientists the dinosaurs, keepers the zoo animals: their
      // assignment messages 10324 and 10320)
      bool fits = t.kind == Kind::Trainer ? e.tank : t.kind == Kind::Scientist ? e.forScientist() : e.forKeeper();
      if (fits)
        list.push_back(e.id);
    }
  }
  // ours: one assigned to a home tank alone still conducts the show tank it
  // opens into (not compared: the original's pick has its own list only)
  if (this->shows && !m.exhibits.empty() && this->typeList[m.type].kind == Kind::Trainer)
    for (const Fences::Exhibit &e : fences.exhibits())
      if (e.tank && e.show && this->shows->wantsSpecialist(e.id) &&
          std::find(list.begin(), list.end(), e.id) == list.end()) {
        const auto homes = this->shows->links(e.id);
        if (std::any_of(homes.begin(), homes.end(), [&](const auto &p) {
              return std::find(m.exhibits.begin(), m.exhibits.end(), p.second) != m.exhibits.end();
            }))
          list.push_back(e.id);
      }
  // Most in need first - no distance (zoo.exe 0x49d7c7, Task 0x65's target,
  // sorted by the comparison at 0x49da35): the animals to heal (habitat
  // +0xa0, likely), then the hungry ones with no food (0x49d9e2 counting
  // 0x49d3e1: hunger at the type's threshold, no food), then the dung there
  // (0x4a8940), then the longest since a keeper's visit (zooTime +0xec
  // against the habitat's +0xec); assigned ones sorted the same way
  {
    struct Need {
      int heal = 0, hungry = 0, dung = 0;
      double since = 1e300;
    };
    std::map<int, Need> need;
    for (int id : list) {
      Need n;
      if (this->animals)
        for (const Animals::Member &a : this->animals->members())
          if (a.exhibit == id && !a.boxed) {
            const float food = this->items ? this->items->foodIn(id, this->animals->keeperFoodOf(a.type)) : 0.0f;
            n.heal += this->animals->needsHealing(a) ? 1 : 0;
            n.hungry += a.hunger >= this->animals->types()[a.type].hungerThreshold && food <= 0 ? 1 : 0;
          }
      if (this->items)
        n.dung = static_cast<int>(dungFor(m, id).size()); // (0x4a8940: slot 0x324, its cDirt)
      auto last = this->lastVisit.find(id);
      if (last != this->lastVisit.end())
        n.since = this->clock - last->second;
      need[id] = n;
    }
    std::stable_sort(list.begin(), list.end(), [&](int a, int b) {
      const Need &x = need[a], &y = need[b];
      if (x.heal != y.heal) return x.heal > y.heal;
      if (x.hungry != y.hungry) return x.hungry > y.hungry;
      if (x.dung != y.dung) return x.dung > y.dung;
      return x.since > y.since;
    });
  }
  // Two looks (zoo.exe 0x49d7c7), neither taking the habitat it stands in
  // (slot 0x24c): first one with work, no keeper at its duties there
  // (0x4a89cb: +0x132) and none headed for it (+0xf4 0); then one with work
  // where those at their duties plus those headed for it (+0xf0 + +0xf4 -
  // one at work there counted in both) are under 2, a keeper last there over
  // 1000 ticks ago (zooTime +0xec against the habitat's +0xec; a tick a
  // second here, as kRevisitSeconds)
  const int standingIn = m.tank >= 0 ? m.tank
                                     : fences.exhibitAt(static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y)));
  for (int pass = 0; pass < 2; pass++)
  for (int ex : list) {
    // (zoo.exe habitatNextNeedingVisit 0x49e8fa: the habitat just finished is marked visited and
    // is never the one handed on - `finished`, the hop's; the unit stands outside it by then)
    if (ex == standingIn || ex == finished || !needsVisit(m, ex, fences))
      continue;
    int inDuties = 0, headed = 0;
    keepersAt(ex, m.id, fences, inDuties, headed);
    ZT_STEP("0x49d7c7", "Keepers there: at their duties (+0xf0) and headed for it (+0xf4)", {"pass", pass + 1},
            {"exhibit", fences.exhibit(ex)->name}, {"at duties", inDuties}, {"headed", headed});
    if (pass == 0 ? inDuties > 0 || headed > 0 : inDuties + headed >= 2)
      continue;
    if (pass == 1) {
      auto last = this->lastVisit.find(ex);
      if (last != this->lastVisit.end() && this->clock - last->second <= 1000.0)
        continue;
    }
    // This is the one picked (0x49d7c7). Its gate: the tile outside it and
    // the one in. No way to it, and Task65 (0x423f57 -> 0x58c060) says so
    // and ends the look - the next exhibit waits for the next one
    bool blocked = false;
    std::vector<std::pair<int, int>> inside; // (0x4a8a23: round the tile in its gate)
    for (const auto &kv : fences.pieces()) {
      if (!kv.second.gate || fences.exhibitOf(kv.first) != ex)
        continue;
      const Fences::Edge &e = kv.first;
      int ax = e.alongX ? e.x : e.x - 1, ay = e.alongX ? e.y - 1 : e.y;
      int bx = e.x, by = e.y;
      bool aIn = fences.exhibitAt(ax, ay) == ex;
      int ox = aIn ? bx : ax, oy = aIn ? by : ay, ix = aIn ? ax : bx, iy = aIn ? ay : by;
      // (something standing on either side of the gate: 0x4e8537's 3, or a
      // tile staff can't step on, its 4. The inside one for land only: a
      // tank's keeper goes to the tile outside, 0x49e19f. measured:
      // 2026-12-27, the Lab's Play original, a shelter right behind a tiger
      // pen's gate: "The entrance to Exhibit 6 is blocked...", its tigers
      // unfed, where ours went in and had trouble getting to the dung)
      // (the one outside in another exhibit, whose ground it crosses: accessFor)
      if (!walkable(ox, oy, map, fences, fences.exhibitAt(ox, oy)) || (!fences.exhibit(ex)->tank && !walkable(ix, iy, map, fences, ex))) {
        blocked = true;
        continue;
      }
      m.outX = ox + 0.5f;
      m.outY = oy + 0.5f;
      m.inX = ix + 0.5f;
      m.inY = iy + 0.5f;
      m.access = -1;
      m.dutyId = kGoingTo;
      m.dutyArg = fences.exhibit(ex)->name;
      if (!findPath(m, ox, oy, map, fences, m.outX, m.outY)) {
        m.dutyId = kMonitoring;
        m.dutyArg.clear();
        for (int dx = -1; dx <= 1; dx++)
          for (int dy = -1; dy <= 1; dy++)
            if ((dx || dy) && fences.exhibitAt(ix + dx, iy + dy) == ex && walkable(ix + dx, iy + dy, map, fences, ex))
              inside.push_back({ix + dx, iy + dy});
        if (inside.empty())
          inside.push_back({ix, iy});
        continue;
      }
      m.job = Job::Visit;
      m.visit = ex;
      m.phase = 0;
      // (its duties there begin: the +0x270 and +0x27c lists emptied,
      // zoo.exe 0x49f3ca)
      m.invalid.clear();
      m.unreachable.clear();
      ZT_STEP("", "Off to visit the exhibit, by its gate", {"exhibit", fences.exhibit(ex)->name}, {"gate x", ox}, {"gate y", oy});
      return true;
    }
    // No way: it goes as near as it can get to a tile inside the gate, every
    // ground alike to it (0x58bf5e: +0x2a8 set, the search asked again for
    // the nearest), having said so as it sets off - for a tank it doesn't
    // (0x58c03e). The gate blocked, it says that and stays (0x4e85e8 gives
    // back 0). Not counted as headed there (+0xf4). measured: 2026-12-23,
    // a keeper shut in the scenario 41 zoo's T. rex pen: along the pen to the
    // side nearest the other pens each time, then its strolls
    const bool tank = fences.exhibit(ex)->tank;
    if (blocked || inside.empty() || !tank)
      pathTrouble(m, fences.exhibit(ex)->name, blocked);
    if (!blocked && !inside.empty()) {
      const auto [gx, gy] = inside[std::uniform_int_distribution<size_t>(0, inside.size() - 1)(this->rng)];
      m.access = -1;
      m.dutyId = kGoingTo;
      m.dutyArg = fences.exhibit(ex)->name;
      if (findPath(m, gx, gy, map, fences, gx + 0.5f, gy + 0.5f, Reach::NearestAnyGround)) {
        m.job = Job::Visit;
        m.visit = ex;
        m.phase = kAsNearAsItCan;
        return true;
      }
    }
    m.dutyId = kMonitoring;
    m.dutyArg.clear();
    return false;
  }
  return false;
}

// zoo.exe 0x4e85e8 (staffPathTrouble, its text built at 0x4e877d, from Task65_KeeperGoToHabitat
// 0x423f57 when the keeper has no way to the habitat's gate): the gate
// tested (0x4e8537) - fenced on both sides (1), something on either of its
// tiles (3) or past the staff's route distance (4) - "The entrance to %s is
// blocked and is not accessible to zoo staff." (11001); else "%s is having
// trouble getting to %s." (11004), the keeper's name and the habitat's;
// either posted with priority 2 (0x49cec0)
// (ours: only 3 is told apart - 1 and 4 need the original's route distance
// fields, issue #145 - so a gate with no route to it says 11004)
void Staff::pathTrouble(const Member &m, const std::string &exhibit, bool blocked) {
  ZT_STEP("0x4e85e8", "No way to the exhibit's gate: the keeper says so", {"exhibit", exhibit},
          {"message", blocked ? 11001 : 11004});
  if (!this->rm)
    return;
  std::string s = this->rm->getString(blocked ? 11001 : 11004);
  std::vector<const std::string *> args;
  if (!blocked)
    args.push_back(&m.name);
  args.push_back(&exhibit);
  size_t from = 0;
  for (const std::string *arg : args)
    if (size_t at = s.find("%s", from); at != std::string::npos) {
      s.replace(at, 2, *arg);
      from = at + arg->size();
    }
  SDL_Log("[Staff] %s", s.c_str());
  this->notices.push_back({s, 2, m.id});
}

// zoo.exe exhibitAccessCheck 0x44e4eb (run after OK on a new exhibit's
// name - the check queued at gameMgr +0x34, 0x435a0d - and not while
// loading): a temporary router, a zookeeper (9500) or for a tank a marine
// specialist (9552) with +0x2a8 set, walks the exhibit's boundary pairs
// from the one whose piece shut it off (Fences::accessWalk, the walk and
// where it puts the gate), each tested by gateCrossCheck 0x46676a
// (gateCross) and routed from the zoo's entrance (gateRoute). Its code: 1
// and 3 post 11001, 4 and 6 post 11000 (the table at 0x467048), with
// 0x49cec0 and 5; 0, 5 and 7 nothing. measured: a gate opening onto grass
// ringed by rocks says "... is inaccessible to zoo staff." in the original
// (2026-11-16, #145); a pen whose gate opens into another exhibit says
// nothing (round 4)
int Staff::exhibitAccess(int exhibit, const WorldMap &map, const Fences &fences) {
  const Fences::Exhibit *ex = fences.exhibit(exhibit);
  int ex0 = -1, ey0 = -1;
  // (ours: no zoo entrance known yet - nothing to route from, nothing said)
  if (!ex || !this->rm || !this->guests || !this->guests->entrance(ex0, ey0))
    return 0;
  const Fences::Access acc = fences.accessWalk(
      exhibit, map,
      [&](int id, int ix, int iy, int ox, int oy, int &cost) { return gateCross(id, ix, iy, ox, oy, map, fences, cost); },
      [&](int id, int ox, int oy) { return gateRoute(id, ox, oy, map, fences); });
  const int code = acc.code;
  ZT_STEP("0x44e4eb", "A new exhibit's staff access check", {"exhibit", ex->name}, {"code", code},
          {"gate x", acc.gate ? acc.edge.x : -1}, {"gate y", acc.gate ? acc.edge.y : -1});
  SDL_Log("[Staff] access check of %s: code %d", ex->name.c_str(), code);
  const int msg = code == 1 || code == 3 ? 11001 : code == 4 || code == 6 ? 11000 : 0;
  if (!msg)
    return 0;
  std::string s = this->rm->getString(msg);
  if (size_t at = s.find("%s"); at != std::string::npos)
    s.replace(at, 2, ex->name);
  SDL_Log("[Staff] %s", s.c_str());
  this->notices.push_back({s, 5, -1});
  return msg;
}

// zoo.exe gateCrossCheck 0x46676a, one boundary pair (inside, outside): a
// fence record on both tiles' sides of the edge (ours: a wall two tanks
// share), 1; the zoo wall (fence type +0x190), 4; the router's step across
// with the fence lifted (staffStepCost 0x41456c both ways, the larger) at
// impassableStepCost - 1 or more, 4; either tile holding something (its +0x10
// cell; a tank's inside tile, any of its cells), 3; else crossable, 0.
// ours: the step impassable where our staff can't step (water for a land
// exhibit, off the map; any height step is crossed, as canStep), something on a tile is the world
// index's blocked tiles, tank filters and DRT bases; each crossable step
// costs the same (the original's per-terrain costs not read), so the first
// crossable pair is the fallback
int Staff::gateCross(int exhibit, int ix, int iy, int ox, int oy, const WorldMap &map, const Fences &fences,
                     int &cost) const {
  cost = Original::impassableStepCost;
  const Fences::Exhibit *ex = fences.exhibit(exhibit);
  const bool tank = ex && ex->tank;
  const Fences::Edge e = ox != ix ? Fences::Edge{false, std::max(ix, ox), iy} : Fences::Edge{true, ix, std::max(iy, oy)};
  const Fences::Piece *p = fences.at(e);
  if (p && p->tank >= 0 && p->tank2 >= 0)
    return 1;
  if (p && p->type >= 0 && p->type < static_cast<int>(fences.types().size()) && fences.types()[p->type].zooWall)
    return 4;
  const MapTile *a = map.getTile(ix, iy), *b = map.getTile(ox, oy);
  if (!a || !b)
    return 4;
  auto water = [](const MapTile *t) { return t->terrainType == 9 || t->terrainType == 10; };
  if (water(b) || (!tank && water(a)))
    return 4;
  cost = 1;
  auto occupied = [&](int x, int y) {
    if (this->index && this->index->blocked(x, y))
      return true;
    for (const Fences::Filter &f : fences.filters()) {
      const Fences::FilterType &k = fences.filterType(f.file);
      if (x >= f.x && x < f.x + k.footprintX && y >= f.y && y < f.y + k.footprintY)
        return true;
    }
    for (const Member &m : this->list) {
      const Type &t = this->typeList[m.type];
      if (t.kind != Kind::Helicopter || m.id == this->carried)
        continue;
      const int x0 = static_cast<int>(std::floor(m.x - t.footX / 2.0f));
      const int y0 = static_cast<int>(std::floor(m.y - t.footY / 2.0f));
      if (x >= x0 && x < x0 + t.footX && y >= y0 && y < y0 + t.footY)
        return true;
    }
    return false;
  };
  if (occupied(ix, iy) || occupied(ox, oy))
    return 3;
  return 0;
}

// The access check's route (zoo.exe 0x44e4eb: the pathfinder, [0x638098]
// +0x10 slot 0, with the router unit from the zoo's entrance 0x410d04 to the
// pair's outside tile)
bool Staff::gateRoute(int exhibit, int ox, int oy, const WorldMap &map, const Fences &fences) {
  const Fences::Exhibit *ex = fences.exhibit(exhibit);
  int ex0 = -1, ey0 = -1;
  if (!ex)
    return false;
  // (ours: no zoo entrance known yet - any outside tile staff can stand on)
  if (!this->guests || !this->guests->entrance(ex0, ey0))
    return walkable(ox, oy, map, fences);
  int routerType = -1;
  for (size_t i = 0; i < this->typeList.size(); i++)
    if (this->typeList[i].kind == (ex->tank ? Kind::Trainer : Kind::Keeper)) {
      routerType = static_cast<int>(i);
      break;
    }
  if (routerType < 0)
    return false;
  // (ours: an entrance tile staff can't stand on - the route starts beside
  // it, inside the wall)
  if (!walkable(ex0, ey0, map, fences)) {
    bool found = false;
    for (int r = 1; r <= 2 && !found; r++)
      for (int dy = -r; dy <= r && !found; dy++)
        for (int dx = -r; dx <= r && !found; dx++)
          if (fences.insideZoo(ex0 + dx, ey0 + dy) && fences.exhibitAt(ex0 + dx, ey0 + dy) < 0 &&
              walkable(ex0 + dx, ey0 + dy, map, fences)) {
            ex0 += dx;
            ey0 += dy;
            found = true;
          }
  }
  if (!walkable(ox, oy, map, fences))
    return false;
  Member router;
  router.type = routerType;
  router.x = ex0 + 0.5f;
  router.y = ey0 + 0.5f;
  return findPath(router, ox, oy, map, fences, ox + 0.5f, oy + 0.5f);
}

// The next step of a visit, when the last walk or animation is done
void Staff::visitStep(Member &m, const WorldMap &map, Fences &fences) {
  ZT_FN("", "A keeper's visit: the next part");
  const Type &t = this->typeList[m.type];
  Fences::Exhibit *ex = fences.exhibit(m.visit);
  const bool wasTank = ex && ex->tank;
  const int finishedVisit = m.visit;
  const bool keeperClass = t.kind == Kind::Keeper || t.kind == Kind::Scientist || t.kind == Kind::Trainer;
  auto done = [&] {
    // (a visit cut short in a tank: out on the bank by its gate)
    if (m.tank >= 0 || m.water != 0) {
      m.x = m.outX;
      m.y = m.outY;
      m.tank = -1;
      m.water = 0;
      m.z = 0;
      m.climbing = m.sweeping = false;
    }
    m.job = Job::None;
    m.visit = -1;
    m.access = -1;
    m.anim = "idle";
    m.idleLeft = kNextTask;
    m.dutyId = kMonitoring;
    m.dutyArg.clear();
    // (its duties in the habitat over: both lists emptied, zoo.exe 0x49ebe7)
    // measured: 2026-11-18 (#297, #306, the Lab's Play original, a show tank
    // joined to a home tank, one unassigned specialist): Task6e's checkArrived
    // 0x423fe0 ends the duties when the unit's habitat is the zoo's own ground
    // (+0x2c is 1 there, 0 on both tanks) or the task's finished flag (+0x18,
    // set by whileGoing 0x42400a with no duty left) - the keeper out of the
    // exhibit, as here. After a tank the specialist went on over land to the
    // other tank 1.5 s later, on task 0x65 with no task 1 between
    // (habitatNextNeedingVisit 0x49e8fa; it didn't swim through the portal)
    m.invalid.clear();
    m.unreachable.clear();
    // A tank's duties over, on directly to the next habitat that needs a
    // visit (zoo.exe Task6e's atTarget 0x49ebe7 -> habitatNextNeedingVisit
    // 0x49e8fa; only from a tank, its slot 0x20 giving 1). measured:
    // 2026-11-18 (#297, the Lab's Play original, two tanks, one specialist):
    // 1.5 s after it left the first tank it was on task 0x65 for the other,
    // with no task 1 (monitoring) between, walking over land to its gate. ours:
    // the keeper's own pick (keeperWork, 0x49d7c7) stands in for the hop's
    // joined-habitat walk, so its pass rules apply (not measured: the
    // original stalls with two specialists at work)
    if (wasTank && keeperClass && !m.sawThreat)
      keeperWork(m, map, fences, finishedVisit);
  };
  if (!ex || !this->items) {
    done();
    return;
  }
  if (m.phase == kAsNearAsItCan) { // (it couldn't get there: that's as far as it goes)
    m.job = Job::None;
    m.visit = m.access = -1;
    m.anim = "idle";
    m.idleLeft = kNextTask;
    m.dutyId = kMonitoring;
    m.dutyArg.clear();
    return;
  }
  // A platform can move when another tank covers its bank, or by the gate tool.
  // End an active dive safely at the new bank; the next duty plans a fresh entry.
  if(ex->tank && m.tank==m.visit) {
    for(const auto &[edge,piece]:fences.pieces()) {
      if(!piece.gate || fences.exhibitOf(edge)!=m.visit)continue;
      const int ax=edge.alongX?edge.x:edge.x-1,ay=edge.alongX?edge.y-1:edge.y;
      const bool aIn=fences.exhibitAt(ax,ay)==m.visit;
      const float ix=(aIn?ax:edge.x)+0.5f,iy=(aIn?ay:edge.y)+0.5f;
      const float ox=(aIn?edge.x:ax)+0.5f,oy=(aIn?edge.y:ay)+0.5f;
      if(fences.exhibitAt(aIn?edge.x:ax,aIn?edge.y:ay)>=0)continue; // (a portal into another tank, not its platform)
      // (ours: the same platform is the same edge - a gate moved round its
      // corner keeps the tank tile, 0x487f34's convex turn)
      if(std::hypot(m.inX-ix,m.inY-iy)<0.01f && std::hypot(m.outX-ox,m.outY-oy)<0.01f)break;
      m.inX=ix;m.inY=iy;
      m.outX=ox;m.outY=oy;
      m.path.clear();m.pathAt=0;m.playsLeft=0;
      done();return;
    }
  }
  // Food down (zoo.exe keeperFoodDuty 0x49efa6, each time its duties come
  // round, before healing and raking - Task 0x6e 0x42400a): an animal to
  // feed (0x49f01a), its keeper food (unit +0x2a4), and keeperDropFood
  // (0x507ff8): what the animals on that food need (cNeededFood, type
  // +0x220, each) less what's there of it (0x4a85da), over 0
  bool hungry;
  bool carnivore = false;
  std::string food;
  if (ex->animals > 0 && this->animals) {
    if (m.phase == 1 || m.phase == 20) { // (just inside, or at a tank's surface)
      m.feedAnimal = ex->show ? -1 : animalToFeed(m, m.visit);
      m.dropFood.clear();
      if (const Animals::Member *a = this->animals->member(m.feedAnimal))
        m.dropFood = this->animals->keeperFoodOf(a->type);
    }
    food = m.dropFood.empty() ? foodFor(m.visit, fences, carnivore) : m.dropFood;
    carnivore = food == "carnchow";
    float need = 0;
    for (const Animals::Member &a : this->animals->members())
      if (a.exhibit == m.visit && !a.boxed && this->animals->keeperFoodOf(a.type) == food)
        need += static_cast<float>(this->animals->types()[a.type].neededFood);
    hungry = m.feedAnimal >= 0 && need - this->items->foodIn(m.visit, food) > 0;
  } else {
    food = foodFor(m.visit, fences, carnivore);
    hungry = this->items->foodIn(m.visit) < ex->animalCount() * ZooItems::kFoodPerAnimal * 0.5f;
  }
  if(ex->show)hungry=false; // Performers receive show rewards; ordinary food piles belong in home tanks.
  ZT_STEP("0x507ff8", "Food down? (what its animals need, cNeededFood each, against what's there)",
          {"phase", m.phase}, {"needs food", hungry ? "yes" : "no"}, {"food there", this->items->foodIn(m.visit)}, {"chow", food});
  // What a pile costs (its cPurchaseCost), paid as it goes down
  auto buy = [&] {
    auto it = this->chowPrice.find(food);
    if (it == this->chowPrice.end()) {
      int price = 0;
      if (this->rm)
        if (IniReader *ai = this->rm->getIniReader(ZooItems::foodFile(food))) {
          price = ai->getInt("characteristics/integers", "cpurchasecost", 0);
          delete ai;
        }
      it = this->chowPrice.emplace(food, price).first;
    }
    double price = this->foodPrice ? this->foodPrice(food, it->second) : it->second;
    this->upkeep += price;
    ex->upkeepNow += price;
    ex->upkeepTotal += price;
  };
  // A tank (marine specialists): over the wall at its gate onto the water,
  // under it for the work, up and out again - as the original was seen
  // doing it: Task 0x7e Job20_ClimbUp (0x49ae22), Task 0x6e's duties
  // (0x42400a: Job29_ClimbDownB first when at the surface, 0x49f141), the
  // tank's sweep (Job24_GoCleanTank, Job25_CleanTank), then Task 0x7f
  // Job23_GoToPlatformExitTank, Job28_ClimbUpB, Job21_ClimbDown
  const bool tank = ex->tank;
  const float depth = tank && this->tankDepth ? this->tankDepth(m.visit) : 0.0f;
  const bool murky = tank && ex->water > 0 && ex->purity < kMurkyPurity;
  // A tile of the tank at random (where a sweep goes)
  auto anyTankTile = [&](float &tx, float &ty) {
    if (ex->tiles.empty())
      return false;
    auto it = ex->tiles.begin();
    std::advance(it, std::uniform_int_distribution<size_t>(0, ex->tiles.size() - 1)(this->rng));
    auto [x, y] = *it;
    tx = x + 0.5f;
    ty = y + 0.5f;
    return true;
  };
  // (its show wants it: before any other duty, 0x49eee6)
  if (tank && ex->show && this->shows && t.kind == Kind::Trainer &&
      (m.phase == 0 || m.phase == 20 || m.phase == 24 || m.phase == 27) && this->shows->takeSpecialist(m, m.visit)) {
    if (this->animals)
      this->animals->keeperArrives(m.showTank);
    return;
  }
  if (tank)
    switch (m.phase) {
    case 0: { // outside the gate: up the wall to its rim (Job20_ClimbUp
      // 0x49ae22: put at the wall's edge - tankClimbTop 0x499e80 - then up
      // it to the rim, 0x499f95: the walls' height, tankEntryPoint's z;
      // bClimbUp: fFly(climb, 33))
      m.access = m.visit;
      m.tank = m.visit;
      // (still "Going to %s": task 0x7e - ZTKeeper::statusText 0x471399
      // gives 10303 for tasks 0x65 and 0x7e; zoo.exe never shows 10307)
      m.dutyId = kGoingTo;
      m.dutyArg = ex->name;
      if (this->animals)
        this->animals->keeperArrives(m.visit);
      const float ex0 = (m.inX + m.outX) * 0.5f, ey0 = (m.inY + m.outY) * 0.5f;
      const float ground = groundAt(map, m.outX, m.outY);
      m.x = ex0 + (m.outX - ex0) * 0.2f;
      m.y = ey0 + (m.outY - ey0) * 0.2f;
      m.z = ground - groundAt(map, m.x, m.y);
      ZT_STEP("0x49ae22", "Climbs up the tank's wall to its rim (Job20_ClimbUp, bClimbUp)",
              {"tank", ex->name}, {"rim", ex->wallTop()}, {"ground", ground}, {"water depth", depth});
      m.phase = 30;
      climb(m, ex0, ey0, ex->wallTop() - groundAt(map, ex0, ey0), false, false, 1, map);
      return;
    }
    case 30: { // at the rim: down the inside onto the water (Job21_ClimbDown,
      // 0x49a944: from the rim to tankClimbTop - the water's surface;
      // bClimbDown: fFlyReverse(climb, 33))
      const float ex0 = (m.inX + m.outX) * 0.5f, ey0 = (m.inY + m.outY) * 0.5f;
      const float sx = ex0 + (m.inX - ex0) * 0.2f, sy = ey0 + (m.inY - ey0) * 0.2f;
      ZT_STEP("0x49a944", "Climbs down the inside onto the water (Job21_ClimbDown, bClimbDown)",
              {"tank", ex->name}, {"surface", ex->floorHeight + depth});
      m.phase = 20;
      climb(m, sx, sy, ex->floorHeight + depth - groundAt(map, sx, sy), true, true, 2, map);
      return;
    }
    case 20: { // at the surface: under the water for the work, if there's any
      bool heal = false;
      if (this->animals)
        for (const Animals::Member &a : this->animals->members())
          heal = heal || (a.exhibit == m.visit && !a.boxed && this->animals->needsHealing(a) && caresFor(m, a.type)); // (0x49f165)
      bool dung = !dungFor(m, m.visit).empty();
      ZT_STEP("0x42400a", "At the surface: work under the water? (heal, food, dung, murky water)",
              {"to heal", heal ? 1 : 0}, {"needs food", hungry ? 1 : 0}, {"dung", dung ? 1 : 0},
              {"purity", ex->purity}, {"murky", murky ? 1 : 0});
      if (heal || hungry || dung || murky) {
        // (bClimbDown: fFlyReverse(climb, 33), Job29_ClimbDownB)
        m.phase = 1;
        climb(m, m.x, m.y, 0.0f, true, true, 3, map);
        return;
      }
      // (nothing under it: back up the wall from the surface and out - from
      // where it was put down, over to the platform first)
      m.phase = std::hypot(m.x - m.inX, m.y - m.inY) > 1.0f ? 24 : 27;
      visitStep(m, map, fences);
      return;
    }
    case 22: { // the water murky: off to sweep it (Job24_GoCleanTank)
      float tx, ty;
      m.dutyId = kCleaningTank;
      m.dutyArg.clear();
      if (anyTankTile(tx, ty) &&
          findPath(m, static_cast<int>(std::floor(tx)), static_cast<int>(std::floor(ty)), map, fences, tx, ty)) {
        m.phase = 23;
        return;
      }
      m.phase = 24;
      visitStep(m, map, fences);
      return;
    }
    case 23: { // a sweep across it (Job25_CleanTank, bCleanTankSub: moving
      // with subclean). zoo.exe 0x5961e4 picks bCleanTankSurf when the
      // specialist's water state +0x258 is 3, bCleanTankSub when 4 (fPlaySetTank
      // 0x5b2be5's surface and under the water: ours' m.water 2 and 3); it's
      // under the water by now (case 20 took it down), so always the Sub
      float tx, ty;
      if (anyTankTile(tx, ty) &&
          findPath(m, static_cast<int>(std::floor(tx)), static_cast<int>(std::floor(ty)), map, fences, tx, ty)) {
        m.sweeping = true;
        m.phase = 25;
        return;
      }
      m.phase = 25;
      visitStep(m, map, fences);
      return;
    }
    case 25: // swept: cCleanTankPct cleaner (zoo.exe 0x47f61f -> 0x49bd60: the
      // water's purity +0x1a8 up by the type's +0x204), again while it's under
      // cCleanTankThreshold (Job25_CleanTank's atTarget 0x47f64a: +0x208)
      m.sweeping = false;
      ex->purity = std::min(100.0f, ex->purity + static_cast<float>(t.cleanTankPct));
      ZT_STEP("0x47f64a", "A sweep of the tank (cCleanTankPct cleaner)", {"purity", ex->purity},
              {"cCleanTankPct", t.cleanTankPct}, {"cCleanTankThreshold", t.cleanTankThreshold});
      m.phase = ex->purity < static_cast<float>(t.cleanTankThreshold) ? 23 : 24;
      visitStep(m, map, fences);
      return;
    case 24: // done: back under the platform (Job23_GoToPlatformExitTank)
      // (a sweep or the way to one given up: zoo.exe 0x5ec593 "Stopped
      // cleaning the tank", 0x5ec663 "Stopped going to clean the tank" - the
      // tasks' stop handlers only set the unit's debug text, 0x404fcf)
      m.dutyId = kExiting;
      m.dutyArg.clear();
      m.phase = 27;
      if (findPath(m, static_cast<int>(std::floor(m.inX)), static_cast<int>(std::floor(m.inY)), map, fences,
                   m.inX, m.inY))
        return;
      [[fallthrough]];
    case 27: { // up the inside of the wall to its rim (Job28_ClimbUpB:
      // bClimbUp). The original keeps a unit on the gate or past-gate tile
      // between two heights, habitatPastGatePoint 0x49b1cc's and
      // habitatGateEntryPoint 0x49b231's (the tank's entry point z),
      // clamped by the unit water state 0x410857 each update; ours climbs
      // between the same two (the ground and the wall's rim) by its own
      // interpolation, so nothing pushes it out of them (ours:, not
      // compared number for number)
      const float ex0 = (m.inX + m.outX) * 0.5f, ey0 = (m.inY + m.outY) * 0.5f;
      // (smoothroutes off, its swim ends at its tile's edge: put at the
      // wall, as Job20_ClimbUp's 0x49ae22 above)
      if (!Features::smoothRoutes) {
        m.x = ex0 + (m.inX - ex0) * 0.2f;
        m.y = ey0 + (m.inY - ey0) * 0.2f;
      }
      m.phase = 26;
      climb(m, ex0, ey0, ex->wallTop() - groundAt(map, ex0, ey0), false, true, 1, map);
      return;
    }
    case 26: { // from the rim down the outside to the ground (Job21_ClimbDown:
      // tankClimbTop toward the tile outside, its ground; bClimbDown)
      const float ex0 = (m.inX + m.outX) * 0.5f, ey0 = (m.inY + m.outY) * 0.5f;
      const float sx = ex0 + (m.outX - ex0) * 0.2f, sy = ey0 + (m.outY - ey0) * 0.2f;
      m.dutyId = kExiting;
      m.phase = 29;
      climb(m, sx, sy, groundAt(map, m.outX, m.outY) - groundAt(map, sx, sy), true, false, 0, map);
      return;
    }
    case 29: // out
      m.tank = -1;
      m.water = 0;
      m.z = 0;
      this->lastVisit[m.visit] = this->clock;
      done();
      return;
    default:
      break; // (food, healing, dung: as a keeper's, under the water)
    }
  switch (m.phase) {
  case 0: { // outside the gate: in through it
    // zoo.exe 0x49f644 (Task65_KeeperGoToHabitat's atTarget): not a tank,
    // a keeper at its duties there (0x4a89cb: +0x132) and more than one
    // (+0xf0 over 1) - "Aborted going to habitat", the job ended (slot 0x174)
    // ours: looked at by the gate, where the original's keeper is just
    // inside it. (The keeper's own check, slot 0x4e76bb: in a habitat with a
    // keeper at work and +0xf0 under 2 it takes task 0x6e - not compared)
    int inDuties = 0, headed = 0;
    keepersAt(m.visit, m.id, fences, inDuties, headed);
    if (inDuties > 1) {
      ZT_STEP("0x49f644", "Aborted going to habitat: more than one keeper at their duties there",
              {"exhibit", ex->name}, {"at duties", inDuties});
      done();
      return;
    }
  }
    m.access = m.visit;
    m.phase = 1;
    // (still "Going to %s" till it's inside: Task 0x65 runs to a tile in
    // the habitat - 0x4a8a23 - and ZTKeeper::statusText 0x471399 gives 10303
    // for it; 10307 "Entering %s" is in no push in zoo.exe)
    m.dutyId = kGoingTo;
    m.dutyArg = ex->name;
    if (this->animals)
      this->animals->keeperArrives(m.visit);
    {
      // Task 0x65's tile (0x4a8a23, habitatNeighbourTile 0x49e9c2): one of the 8 round the tile in the
      // gate at random, in the habitat, that its step cost doesn't refuse; none, the gate's own. measured:
      // 2026-12-23, the original's code run on a copy of the game's memory, 4 pens, never the gate's own
      const int ix = static_cast<int>(std::floor(m.inX)), iy = static_cast<int>(std::floor(m.inY));
      std::vector<std::pair<int, int>> round;
      for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++)
          if ((dx || dy) && fences.exhibitAt(ix + dx, iy + dy) == m.visit && walkable(ix + dx, iy + dy, map, fences, m.visit))
            round.push_back({ix + dx, iy + dy});
      if (!round.empty()) {
        const auto [x, y] = round[std::uniform_int_distribution<size_t>(0, round.size() - 1)(this->rng)];
        if (findPath(m, x, y, map, fences, x + 0.5f, y + 0.5f))
          return;
      }
    }
    if (!findPath(m, static_cast<int>(m.inX), static_cast<int>(m.inY), map, fences, m.inX, m.inY))
      done();
    return;
  case 1: // just inside: food, if it's low - to a free tile within 3 of
    // it, at random (zoo.exe 0x4e7a7d): nothing on it, no staff on it (tile
    // +0x85 & 4), not the gate's own tile, not one on its list of tiles it
    // found no way to (+0x27c), and one the animal it's for has a way to
    // (0x4e7dde. ours: that search isn't given up after 100 tiles); with
    // none, the nearest free one an animal there has a way to, its own tile
    // and the listed ones too (0x48ac91); else any free one (0x4e73aa, a
    // tank's always). The keeper stops a tile short of it - the route's last
    // tile is taken off (0x42bb16) - and the food goes down on it. measured:
    // 2026-12-23, that code run on a copy of the game's memory, 200 picks
    // even over the tiles; live, 12 feedings, the food on the next tile.
    // Job1_GoDropFood (0x4993b9) takes that one spot:
    // no way to it, and the tile goes on the list ("Couldn't reach place to
    // put food") and the food job ends; once the list holds 20 tiles it's
    // emptied, the animal goes on its +0x270 list and the keeper says it
    // can't get there (11004, priority 2); both lists are emptied as its
    // duties in a habitat begin and end. Job1's atTarget (0x508396) then
    // starts Job2_PutDownFood (0x508448) at the spot.
    if (hungry) {
      int kx = static_cast<int>(std::floor(m.x)), ky = static_cast<int>(std::floor(m.y));
      int gx = static_cast<int>(std::floor(m.inX)), gy = static_cast<int>(std::floor(m.inY));
      std::vector<std::pair<int, int>> near, all;
      // (the animal being fed; ours: the first there with none told)
      int eats = m.feedAnimal;
      if (this->animals && !this->animals->member(eats))
        for (const Animals::Member &a : this->animals->members())
          if (a.exhibit == m.visit && !a.boxed) {
            eats = a.id;
            break;
          }
      auto animalGetsTo = [&](int x, int y) {
        std::vector<std::pair<int, int>> way;
        return !this->animals || !this->animals->member(eats) || this->animals->testRoute(eats, x, y, map, fences, way);
      };
      for (auto [x, y] : ex->tiles) {
        if (!walkable(x, y, map, fences, m.visit))
          continue;
        bool taken = false;
        for (int id : this->items->ofKind(ZooItems::Kind::Food, m.visit))
          if (const ZooItems::Item *it = this->items->item(id))
            taken = taken || (static_cast<int>(std::floor(it->x)) == x && static_cast<int>(std::floor(it->y)) == y);
        for (int id : this->items->ofKind(ZooItems::Kind::Dung, m.visit))
          if (const ZooItems::Item *it = this->items->item(id))
            taken = taken || (static_cast<int>(std::floor(it->x)) == x && static_cast<int>(std::floor(it->y)) == y);
        if (taken)
          continue;
        all.push_back({x, y});
        const bool staffOn = std::any_of(this->list.begin(), this->list.end(), [&, x = x, y = y](const Member &s) {
          return static_cast<int>(std::floor(s.x)) == x && static_cast<int>(std::floor(s.y)) == y;
        });
        if (!tank && !staffOn && !(x == gx && y == gy) && (x - kx) * (x - kx) + (y - ky) * (y - ky) < 10 &&
            std::find(m.invalid.begin(), m.invalid.end(), std::make_pair(x, y)) == m.invalid.end() && animalGetsTo(x, y))
          near.push_back({x, y});
      }
      std::shuffle(near.begin(), near.end(), this->rng);
      std::shuffle(all.begin(), all.end(), this->rng);
      if (near.empty() && !all.empty()) {
        near.push_back(all.front());
        int best = std::numeric_limits<int>::max();
        for (auto [x, y] : all) {
          const int far = (x - kx) * (x - kx) + (y - ky) * (y - ky);
          if (!tank && far < best && animalGetsTo(x, y)) {
            best = far;
            near.front() = {x, y};
          }
        }
      }
      if (!near.empty()) {
        auto [x, y] = near.front();
        m.routeTiles.clear();
        if (findPath(m, x, y, map, fences, x + 0.5f, y + 0.5f)) {
          m.dropX = x + 0.5f;
          m.dropY = y + 0.5f;
          m.phase = 9;
          m.dutyId = kPlacingFood;
          m.dutyArg.clear();
          // (a tile short of it: 0x42bb16)
          if (m.routeTiles.size() > 2) {
            const auto [bx, by] = m.routeTiles[m.routeTiles.size() - 2];
            findPath(m, bx, by, map, fences, bx + 0.5f, by + 0.5f);
          } else if (m.routeTiles.size() == 2) {
            m.path.clear();
            m.pathAt = 0;
            visitStep(m, map, fences);
          }
          return;
        }
        ZT_STEP("0x4993b9", "Couldn't reach place to put food: the tile on its list", {"x", x}, {"y", y},
                {"tiles on the list", static_cast<int>(m.invalid.size()) + 1});
        m.invalid.push_back({x, y});
        if (m.invalid.size() >= 20) {
          m.invalid.clear();
          // (the job's own animal, the one being fed - 0x49efa6's out)
          if (this->animals)
            for (const Animals::Member &a : this->animals->members())
              if (a.exhibit == m.visit && !a.boxed && (m.feedAnimal < 0 || a.id == m.feedAnimal)) {
                m.unreachable.push_back(a.id); // (staffAddUnreachable 0x6110b6)
                pathTrouble(m, a.name, false);
                break;
              }
        }
      }
    }
    m.phase = 3;
    visitStep(m, map, fences);
    return;
  case 9: // at the spot: the food down (bFeedHerb, or bFeedCarn for
    // carnchow alone; a tank's bFeedTank, subfeed three times - zoo.exe
    // 0x5084b3)
    m.phase = 2;
    if (tank)
      playSet(m, "bfeedtank", "subfeed", 3);
    else
      playSet(m, carnivore ? "bfeedcarn" : "bfeedherb", carnivore ? "feedc" : "feedh", 3);
    return;
  case 2: // food down where it stands
    if(!ex->show) {
      this->items->addFood(m.visit, m.dropX, m.dropY, ex->animalCount(), food);
      buy();
    }
    ZT_STEP("0x4e7a7d", "Puts the food down", {"chow", food}, {"x", m.dropX}, {"y", m.dropY},
            {"food there now", this->items->foodIn(m.visit)});
    // (its duties come round again, the food duty first: another species
    // with none of its own food is fed next - Task 0x6e 0x42400a; ours:
    // the lab's stand-in animals had theirs)
    m.phase = ex->animals > 0 && this->animals ? 1 : 3;
    visitStep(m, map, fences);
    return;
  case 7: { // healed (bHeal): health full; its price's 20% charged
    if (this->animals)
      if (const Animals::Member *a = this->animals->member(m.jobAnimal)) {
        double vet = this->animals->types()[a->type].cost * 0.2;
        this->upkeep += vet;
        ex->upkeepNow += vet;
        ex->upkeepTotal += vet;
        // Once a scientist has been named "Dr. Frankenstein" (0x64e83a), 1
        // heal in 10 (Job4_HealAnimal::atTarget 0x4702e8: rand() % 10)
        // makes it another kind: one of the egg-layers' types (cLaysEggs,
        // +0x404) of its subtype (world slot 0x14: "animals" of its +0xa4)
        // that isn't its own (cNameID), at random; slot 0x7c (0x602929) its
        // type and art, its exhibit to be rated again (+0x31) - then healed
        // as that one
        if (RenameCheats::flags().frankenstein &&
            std::uniform_int_distribution<int>(0, 0x7fff)(this->rng) % Original::Cheat::frankensteinOneIn == 0)
          this->animals->becomeAnotherKind(a->id);
        this->animals->heal(a->id);
        ZT_STEP("", "Heals an animal (20% of its price)", {"animal", a->name}, {"vet bill", vet});
      }
    m.jobAnimal = -1;
    m.phase = 3;
    visitStep(m, map, fences);
    return;
  }
  case 8: { // beside the one to heal
    const Animals::Member *a = this->animals ? this->animals->member(m.jobAnimal) : nullptr;
    if (a)
      face(m, a->x, a->y);
    m.phase = 7;
    // ("Healing animal", or "Visiting eggs" for an egg: the keeper's status
    // line, ZTKeeper::statusText 0x471399, jobs 3 and 4)
    m.dutyId = a && a->egg ? 10321 : 10301;
    // (a tank's: bHeal's fPlaySetTank(bSurfheal, bSubheal), under the
    // water; an egg, bHealEgg - the scientist's healegg, then backwards:
    // Job4_HealAnimal's begin, zoo.exe 0x47002e, by the animal's +0x395)
    if (tank)
      playSet(m, "bsubheal", "subheal", 2);
    else
      playSet(m, a && a->egg ? "bhealegg" : "bheal", "heal", 1);
    return;
  }
  case 3: { // one to heal first, then dung to rake: the nearest pile
    // Job3_GoHealAnimal (0x508b3c): the animal is 0x4705b9's - of the
    // habitat's animals needing it (0x423f00), the nearest by squared tile
    // distance from the keeper, the first on a tie, leaving out those on its
    // +0x270 list. No way to it: onto that list ("Couldn't reach animal to
    // heal"), the job ends and the keeper says so (11004, priority 2, the
    // keeper's name and the animal's). The list is emptied as its duties in
    // a habitat begin (0x49f3ca) and end (0x49ebe7). Job3's atTarget
    // (0x470010) starts Job4_HealAnimal (0x470121).
    // The job only when habitatAnimalsToHealCount 0x49f165 (from 0x42400a)
    // counts one: of the habitat's animals, those it cares for (0x423f00),
    // not on its +0x270 list, sickly (animalIsSickly 0x4a88cf), on a tile
    // no staff member stands on (tile +0x85 & 4: set where a staff member
    // is, its slot 0x2d8 0x416692) and not on water (+0x83 & 3). The pick
    // 0x4705b9 leaves out the same but for water (ours: not crated)
    if (this->animals) {
      auto staffOn = [&](const Animals::Member &a) {
        const int ax = static_cast<int>(std::floor(a.x)), ay = static_cast<int>(std::floor(a.y));
        for (const Member &s : this->list)
          if (static_cast<int>(std::floor(s.x)) == ax && static_cast<int>(std::floor(s.y)) == ay)
            return true;
        return false;
      };
      auto toHeal = [&](const Animals::Member &a) {
        return a.exhibit == m.visit && !a.boxed && this->animals->needsHealing(a) && caresFor(m, a.type) &&
               std::find(m.unreachable.begin(), m.unreachable.end(), a.id) == m.unreachable.end() && !staffOn(a);
      };
      int count = 0;
      for (const Animals::Member &a : this->animals->members())
        count += toHeal(a) && !Animals::isWater(map, static_cast<int>(std::floor(a.x)), static_cast<int>(std::floor(a.y)));
      const Animals::Member *nearest = nullptr;
      long long best = 0;
      const int kx = static_cast<int>(std::floor(m.x)), ky = static_cast<int>(std::floor(m.y));
      for (const Animals::Member &a : this->animals->members()) {
        if (count == 0 || !toHeal(a))
          continue;
        const long long dx = static_cast<int>(std::floor(a.x)) - kx, dy = static_cast<int>(std::floor(a.y)) - ky;
        if (!nearest || dx * dx + dy * dy < best) {
          nearest = &a;
          best = dx * dx + dy * dy;
        }
      }
      if (nearest) {
        m.jobAnimal = nearest->id;
        m.phase = 8;
        m.dutyId = nearest->egg ? 10321 : 10301; // (0x471399)
        if (findPath(m, static_cast<int>(std::floor(nearest->x)), static_cast<int>(std::floor(nearest->y)), map,
                     fences, nearest->x + 0.3f, nearest->y + 0.3f))
          return;
        ZT_STEP("0x508b3c", "Couldn't reach animal to heal: on its list, and it says so", {"animal", nearest->name});
        m.unreachable.push_back(nearest->id); // (staffAddUnreachable 0x6110b6)
        m.jobAnimal = -1;
        pathTrouble(m, nearest->name, false);
        m.phase = 3;
        visitStep(m, map, fences);
        return;
      }
    }
    m.jobItem = -1;
    float best = 1e9f;
    // (keeperPickDung 0x4a2ab8: only the dirt its cDirt lists, slot 0x324)
    for (int id : dungFor(m, m.visit)) {
      const ZooItems::Item *it = this->items->item(id);
      // (not one on a tile it found no way to: 0x4a2ab8 reads +0x27c)
      if (std::find(m.invalid.begin(), m.invalid.end(),
                    std::make_pair(static_cast<int>(std::floor(it->x)), static_cast<int>(std::floor(it->y)))) !=
          m.invalid.end())
        continue;
      float d = std::hypot(it->x - m.x, it->y - m.y);
      if (d < best) {
        best = d;
        m.jobItem = id;
      }
    }
    // Job5_GoCleanDirt (0x412629): no way to the pile, and its tile goes on
    // the keeper's list of tiles it found no way to (+0x27c: "Couldn't reach
    // dirt to clean"), the job ends and the keeper says so (11004, priority
    // 2, its name and the pile's own, +0x108 of each, 0x5ec91e. measured:
    // 2026-12-23, "Zookeeper 1 is having trouble getting to Large Poo.");
    // the pile stays. Job5's atTarget
    // (0x426adb) starts Job6_CleanDirt (0x42f860)
    if (m.jobItem >= 0) {
      const ZooItems::Item *it = this->items->item(m.jobItem);
      m.phase = 4;
      m.dutyId = kRaking;
      if (findPath(m, static_cast<int>(std::floor(it->x)), static_cast<int>(std::floor(it->y)), map,
                   fences, it->x + 0.2f, it->y + 0.2f))
        return;
      ZT_STEP("0x412629", "Couldn't reach dirt to clean: the tile on its list, the pile stays", {"pile", m.jobItem});
      m.invalid.push_back({static_cast<int>(std::floor(it->x)), static_cast<int>(std::floor(it->y))});
      m.jobItem = -1;
      pathTrouble(m, this->rm ? this->rm->getString(static_cast<uint32_t>(this->items->dirtType(*it))) : ex->name, false);
      m.phase = 3;
      visitStep(m, map, fences);
      return;
    }
    // A tank: its water swept if it's murky, then out by the platform
    if (tank) {
      m.phase = murky ? 22 : 24;
      visitStep(m, map, fences);
      return;
    }
    // Out again. measured: 2026-11-16 (#216), the original's zookeeper,
    // its duties in a paddock done, is in task 1 at once where it stands
    // (no exit task for a land habitat: Task 0x6e ends, the chooser 0x423d04
    // finds nothing to go to, slot 0x310 0x49dafe gives task 1), "Monitoring
    // zoo" (ZTKeeper::statusText 0x471399: 10304 for task 1 - 10306 only for
    // a tank's task 0x7f), and its walk about (0x43d948, a tile in a ring
    // round it) had it outside the paddock 10 s later.
    // Its duties over, the habitat is stamped visited (+0xec, 0x49e95f from
    // Task 0x6e's 0x49ebe7), an empty visit too. With no work's last play to
    // see out, one play of its idle animation first, as after any walk
    // (idleOriginal). measured: 2026-12-23, four keepers: an empty visit, a
    // stand of 2.7 to 5.4 s, then the walk; the next visit much later
    if (!Features::staffPaths) {
      this->lastVisit[m.visit] = this->clock;
      done();
      if (m.lastPlay > 0) {
        walkAbout(m, map, fences);
      } else {
        m.idleLeft = std::max(0.1f, animSeconds(m, "idle"));
        m.walksLeft = 1;
      }
      return;
    }
    // addition (staffpaths): out by the gate, to keep to the paths
    m.phase = 6;
    m.dutyId = kMonitoring;
    m.dutyArg.clear();
    if (!findPath(m, static_cast<int>(m.outX), static_cast<int>(m.outY), map, fences, m.outX,
                  m.outY))
      done();
    return;
  }
  case 4: // at the pile: rake it (bClean: a keeper's clean four times, a
    // scientist's clean twice with the vac, then idle). zoo.exe 0x42f8cb
    // (Job6_CleanDirt's atTarget): the dirt there, if it cleans it (slot
    // 0x324), faced (faceToward 0x426d4d) and bClean; none there (raked by
    // another), the job ends (slot 0x2d8)
    if (const ZooItems::Item *it = this->items->item(m.jobItem)) {
      face(m, it->x, it->y);
    } else {
      m.jobItem = -1;
      m.phase = 3;
      visitStep(m, map, fences);
      return;
    }
    m.phase = 5;
    // (a marine specialist's bClean: subpoo twice, then idle)
    if (tank)
      playSet(m, "bclean", "subpoo", 2);
    else
      playSet(m, "bclean", "clean", 4);
    return;
  case 5: // raked
    ZT_STEP("", "Rakes up a dung pile", {"pile", m.jobItem});
    if (const ZooItems::Item *it = this->items->item(m.jobItem))
      this->dungRecycled(it->x, it->y);
    this->items->remove(m.jobItem);
    m.jobItem = -1;
    m.phase = 3;
    visitStep(m, map, fences);
    return;
  default: // out
    this->lastVisit[m.visit] = this->clock;
    done();
    return;
  }
}

// ----------------------------------------------------------------------------
// Tour guides. The trip (zoo.exe 0x58ce7e, the guide's task chooser: task
// 0x76 via 0x58ae04 when the zoo has habitats; the target picked on the
// task's first tick, 0x58cf31 -> 0x58b0a3): a habitat at random - one of
// its assigned ones, else any (slot 0x328, 0x58af73) - none with animals,
// the trip's given up (0x58ae2c: entries with +0x54 > 0) and another picked
// next time; then one of its viewing areas at random (0x58cf31: rand %
// count). On the way, every cCrowdCheck ticks (tick 0x58ceb9), guests within
// cCrowdRadius may follow (0x58d349: cFollowChance, raised 15 by each man
// near a woman guide and 10 by each woman near a man as the guests are
// looked at - never put back within one look; cMaxGroupSize at most); there
// with a group, the talk (task 0x77: speak, looped to cover cInformGuestTime)
// and its followers' happiness up cTourGuideBonus; with none, the trip ends
// (0x58ad88)
// ----------------------------------------------------------------------------
bool Staff::tourWork(Member &m, const WorldMap &map, Fences &fences) {
  if (!this->guests)
    return false;
  ZT_FN("0x58ce7e", "A tour guide picks a trip");
  std::vector<int> choices;
  if (!m.exhibits.empty()) {
    choices = m.exhibits;
  } else {
    // Unassigned: every habitat with animals, tanks too (0x58af73 ->
    // 0x440d9a: the habitat list's entries whose +0x94 - its animal count,
    // zeroed and counted up animal by animal in the rating 0x444827 - isn't
    // 0)
    for (const Fences::Exhibit &ex : fences.exhibits())
      if (ex.named && ex.animals > 0)
        choices.push_back(ex.id);
  }
  if (choices.empty())
    return false;
  int pick = choices[std::uniform_int_distribution<size_t>(0, choices.size() - 1)(this->rng)];
  // (one without animals: no trip this time - zoo.exe 0x58ae2c, 0x58b0a3)
  const Fences::Exhibit *picked = fences.exhibit(pick);
  if (!picked || picked->animals <= 0)
    return false;
  // Its viewing areas with guests at them (0x58ae2c: +0x54 over 0) that see
  // some of it (0x43aac6); none, no trip. Then, 50/50 (0x58b0a3), one of them
  // at random (0x428741) or the one whose viewing tile, one picked at random
  // in each, is nearest the guide (0x58b46e: squared tiles, the first on a
  // tie; the exhibit it talks about at a tile, 0x61b68a, is not compared)
  this->viewing.refresh(map, fences);
  this->viewing.countGuests(*this->guests);
  const auto &areas = this->viewing.areas();
  std::vector<int> looked;
  for (int a : this->viewing.of(pick))
    if (areas[a].guests > 0 && !areas[a].seen.empty() && !areas[a].viewing.empty())
      looked.push_back(a);
  ZT_STEP("0x58ae2c", "Its viewing areas with guests at them", {"areas", static_cast<int>(this->viewing.of(pick).size())},
          {"with guests", static_cast<int>(looked.size())});
  if (looked.empty())
    return false;
  int area = -1;
  if (std::uniform_int_distribution<int>(0, 1)(this->rng) == 0) {
    area = looked[std::uniform_int_distribution<size_t>(0, looked.size() - 1)(this->rng)];
    ZT_STEP("0x428741", "One of them at random");
  } else {
    const int gx = static_cast<int>(std::floor(m.x)), gy = static_cast<int>(std::floor(m.y));
    long long best = 0;
    for (int a : looked) {
      const auto &v = areas[a].viewing;
      const auto t = v[std::uniform_int_distribution<size_t>(0, v.size() - 1)(this->rng)];
      const long long d = static_cast<long long>(t.first - gx) * (t.first - gx) +
                          static_cast<long long>(t.second - gy) * (t.second - gy);
      if (area < 0 || d < best) {
        area = a;
        best = d;
      }
    }
    ZT_STEP("0x58b46e", "The nearest of them", {"squared tiles", static_cast<float>(best)});
  }
  // (a tile of it at random - zoo.exe 0x58cf31: rand % count)
  const auto &tiles = areas[area].viewing;
  std::pair<int, int> spot = tiles[std::uniform_int_distribution<size_t>(0, tiles.size() - 1)(this->rng)];
  if (!findPath(m, spot.first, spot.second, map, fences, spot.first + 0.5f, spot.second + 0.5f))
    return false;
  // A new trip: the last group goes, a new one gathers (zoo.exe 0x58cf00,
  // Task76_GuideToViewingArea::checkArrived: on the trip's first check, +0x2a0
  // clear, the last group is let go - 0x58b362 at 100 - and the new one
  // gathered, 0x58d349, +0x2a0 set; ours: at once, as the trip is made, and
  // +0x2a0 isn't kept. measured: 2026-11-18, the tour zoo's two guides in the
  // running original: +0x20c (not halted - fHalt 0x601da3 clears it, the
  // step 0x436794 sets it) is 1 along the walk of task 0x76, +0x2a0 1 from its
  // start, so the walk gathers as ours does; in the talk (0x77) +0x20c is 0
  // and it gathers all the same, 0x58d043)
  this->guests->releaseTour(m.id);
  m.followers.clear();
  m.job = Job::Tour;
  m.visit = pick;
  m.goalX = spot.first;
  m.goalY = spot.second;
  m.speaking = false;
  m.dutyId = kGoingToExhibit;
  const Fences::Exhibit *ex = fences.exhibit(pick);
  m.dutyArg = ex ? ex->name : "";
  this->gatherFollowers(m);
  return true;
}

void Staff::gatherFollowers(Member &m) {
  const Type &t = this->typeList[m.type];
  if (!this->guests) return;
  m.followers.erase(std::remove_if(m.followers.begin(), m.followers.end(), [&](int id) {
    const auto *g = this->guests->guest(id);
    return !g || g->guide != m.id || g->leaving || g->building >= 0 ||
           g->state == Guests::State::Fleeing || g->state == Guests::State::Caught;
  }), m.followers.end());
  if (static_cast<int>(m.followers.size()) >= t.maxGroup) return;
  int gx = static_cast<int>(std::floor(m.x)), gy = static_cast<int>(std::floor(m.y));
  // (zoo.exe 0x58d349: the chance is raised by each guest that matches and
  // kept for the rest of the look - one chance for the whole scan)
  // The tiles within cCrowdRadius in the original's order: x from the
  // guide's minus the radius up, and down each column y (0x58d349's two
  // loops). (A second way in there - a guest not on a tour, +0x337 0, whose
  // +0x2e4 is this guide - never comes up: the guest's clearGoal 0x422763
  // and its setup 0x4f65e5 clear both together; read 2026-11-15)
  int chance = t.followChance;
  std::vector<const Guests::Guest *> near;
  for (const Guests::Guest &g : this->guests->guests()) {
    int x = static_cast<int>(std::floor(g.x)), y = static_cast<int>(std::floor(g.y));
    if (std::abs(x - gx) <= t.crowdRadius && std::abs(y - gy) <= t.crowdRadius)
      near.push_back(&g);
  }
  std::stable_sort(near.begin(), near.end(), [](const Guests::Guest *a, const Guests::Guest *b) {
    int ax = static_cast<int>(std::floor(a->x)), bx = static_cast<int>(std::floor(b->x));
    if (ax != bx) return ax < bx;
    return static_cast<int>(std::floor(a->y)) < static_cast<int>(std::floor(b->y));
  });
  for (const Guests::Guest *gp : near) {
    const Guests::Guest &g = *gp;
    if (static_cast<int>(m.followers.size()) >= t.maxGroup)
      break;
    bool woman = this->guests->types()[g.type].female;
    chance += (m.female && !woman ? 15 : 0) + (!m.female && woman ? 10 : 0);
    if (std::uniform_int_distribution<int>(0, 99)(this->rng) >= chance)
      continue;
    // (one of its own goes through again, 0x58daa4; its id isn't added
    // twice, 0x58d918)
    if (this->guests->joinTour(g.id, m.id, m.visit, m.goalX, m.goalY) &&
        std::find(m.followers.begin(), m.followers.end(), g.id) == m.followers.end())
      m.followers.push_back(g.id);
  }
}

// Dung taken away: paid for (Recycling) if there's a compost anywhere, and
// the nearest compost's takings (its Building Information) up its price
// zoo.exe 0x4a2c98 (Recycling: cZooDooRecyclingAmount a pile with a compost)
void Staff::dungRecycled(float x, float y) {
  if (!this->objects)
    return;
  PlacedObjects::Object *nearest = nullptr;
  float best = 1e30f;
  for (PlacedObjects::Object &o : this->objects->all()) {
    if (o.typeName != "compost")
      continue;
    float d = std::fabs(o.x - x) + std::fabs(o.y - y);
    if (d < best) {
      best = d;
      nearest = &o;
    }
  }
  if (!nearest)
    return;
  nearest->income += std::max(0.0f, nearest->price);
  nearest->visitorsNow++;
  nearest->visitorsTotal++;
  this->recycling += Original::economy().zooDooRecycling; // economy.cfg cZooDooRecyclingAmount
}

bool Staff::guideSpeaking(int id) const {
  for (const Member &m : this->list)
    if (m.id == id)
      return m.job == Job::Tour && m.speaking;
  return false;
}

int Staff::guideBonusAt(const std::vector<std::pair<int, int>> &tiles) const {
  for (const Member &m : this->list) {
    const Type &t = this->typeList[m.type];
    if (t.kind != Kind::Guide || m.id == this->carried)
      continue;
    std::pair<int, int> at = {static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y))};
    if (std::find(tiles.begin(), tiles.end(), at) != tiles.end())
      return t.tourBonus;
  }
  return 0;
}

int Staff::assign(int id, int exhibit, const Fences &fences) {
  Member *m = this->member(id);
  const Fences::Exhibit *ex = fences.exhibit(exhibit);
  if (!m || !ex)
    return 0;
  Kind k = this->typeList[m->type].kind;
  if (k == Kind::Trainer) {
    if (!ex->tank)
      return 10328; // "Marine specialists can only be assigned to tank exhibits with marine animals."
  } else if (k == Kind::Scientist) {
    if (ex->animalCount() > 0 && !ex->forScientist())
      return 10324; // "Scientists can only be assigned to land exhibits with dinosaurs."
  } else if (k == Kind::Keeper) {
    if (ex->animalCount() > 0 && !ex->forKeeper())
      return 10320; // "Zookeepers can only be assigned to land exhibits with zoo animals."
  } else if (k == Kind::Guide) {
    // (no checks for tour guides: zoo.exe 0x423e01)
    if (std::find(m->exhibits.begin(), m->exhibits.end(), exhibit) == m->exhibits.end())
      m->exhibits.push_back(exhibit);
    m->workCheck = 0;
    return 0;
  } else {
    return 0;
  }
  bool linkedPerformers=false;
  if(k==Kind::Trainer && ex->show)for(const auto &[edge,piece]:fences.pieces()) {
    int show=-1,home=-1;
    if(fences.showPortal(edge,show,home) && show==exhibit)
      if(const auto *linked=fences.exhibit(home);linked && linked->animalCount()>0){linkedPerformers=true;break;}
  }
  if (ex->animalCount() <= 0 && !linkedPerformers)
    return 10329; // Empty tanks remain invalid unless this show has linked performers.
  if (std::find(m->exhibits.begin(), m->exhibits.end(), exhibit) == m->exhibits.end())
    m->exhibits.push_back(exhibit);
  m->workCheck = 0;
  return 0;
}

// ours: the dev console sends one to a tile
bool Staff::walkTo(int id, int x, int y, const WorldMap &map, const Fences &fences) {
  Member *m = this->member(id);
  if (!m || !findPath(*m, x, y, map, fences, x + 0.5f, y + 0.5f))
    return false; // (no way there: left at what it was doing)
  m->job = Job::None;
  m->playsLeft = 0;
  m->walksLeft = 0;
  m->workCheck = 30.0f; // (not straight off to other work)
  return true;
}

// ----------------------------------------------------------------------------
// Escaped animals (zoo.exe 0x50d05f, 0x50da26, 0x50d345): the nearest
// unclaimed one, run to within 5 tiles (cWeaponRange), dart it ("Tranquilizing
// %s", gun.wav), run to it and crate it where it lies ("Containing %s"); the
// crate waits for the player to put it in an exhibit
// ----------------------------------------------------------------------------
bool Staff::catchWork(Member &m, const WorldMap &map, const Fences &fences) {
  if (!this->animals)
    return false;
  ZT_FN("0x50d05f", "An escaped animal to catch?");
  const Animals::Member *target = nullptr;
  float best = 1e9f;
  for (const Animals::Member &a : this->animals->members()) {
    if (!a.escaped || a.boxed || a.dying || a.id == this->animals->carried)
      continue;
    const bool dinosaur = this->animals->types()[a.type].dinosaur;
    const Kind kind = this->typeList[m.type].kind;
    if (dinosaur ? (kind != Kind::Scientist || !a.tranquilised) : kind != Kind::Keeper) continue;
    if (a.claimedBy >= 0 && a.claimedBy != m.id && this->member(a.claimedBy))
      continue;
    const MapTile *t = map.getTile(static_cast<int>(a.x), static_cast<int>(a.y));
    if (t && (t->terrainType == 9 || t->terrainType == 10))
      continue;
    float d = std::fabs(a.x - m.x) + std::fabs(a.y - m.y);
    if (d < best) {
      best = d;
      target = &a;
    }
  }
  if (!target)
    return false;
  ZT_STEP("0x50d05f", "After the nearest escaped animal", {"animal", target->name}, {"distance", best},
          {"tranquilised", target->tranquilised ? 1 : 0});
  if (Animals::Member *a = this->animals->member(target->id))
    a->claimedBy = m.id;
  m.job = Job::Catch;
  m.jobAnimal = target->id;
  m.phase = target->tranquilised ? 1 : 0;
  m.dutyId = m.phase ? 10309 : 10308;
  m.dutyArg = target->name;
  m.repath = 0;
  m.walksLeft = 0;
  catchStep(m, 0, map, fences);
  return true;
}

void Staff::catchStep(Member &m, float seconds, const WorldMap &map, const Fences &fences) {
  Animals::Member *a = this->animals ? this->animals->member(m.jobAnimal) : nullptr;
  const bool dinosaur = a && this->animals->types()[a->type].dinosaur;
  const bool permitted = dinosaur ? this->typeList[m.type].kind == Kind::Scientist && a->tranquilised
                                  : this->typeList[m.type].kind == Kind::Keeper;
  if (!a || a->boxed || a->dying || !permitted || (!a->escaped && !a->tranquilised)) {
    if (a && a->claimedBy == m.id)
      a->claimedBy = -1;
    m.job = Job::None;
    m.path.clear();
    m.anim = "idle";
    m.idleLeft = kNextTask;
    m.dutyId = kMonitoring;
    return;
  }
  // In range (zoo.exe 0x50cf5b): the squared distance between their tiles
  // at most the range squared - Job13_Tranquilize's checkArrived (0x50cffd)
  // with the keeper type's cWeaponRange (+0x1ec), Job15_BoxAnimal's
  // (0x50d2d8) with 1, back to Job13 if it's woken (+0x393)
  const long long tdx = static_cast<int>(std::floor(a->x)) - static_cast<int>(std::floor(m.x)),
                  tdy = static_cast<int>(std::floor(a->y)) - static_cast<int>(std::floor(m.y));
  const long long d2 = tdx * tdx + tdy * tdy;
  const long long range = static_cast<long long>(this->typeList[m.type].weaponRange);
  if (m.phase == 1 && !a->tranquilised)
    m.phase = 0;
  if (m.phase == 0 && d2 <= range * range) {
    // In range: stop, face it, fire
    ZT_STEP("0x50cffd", "In range (cWeaponRange): fires a dart", {"animal", a->name},
            {"tile distance", std::sqrt(static_cast<float>(d2))}, {"cWeaponRange", static_cast<int>(range)});
    face(m, a->x, a->y);
    m.dutyId = 10308;
    // (bFireWeapon: fire, with its fire_weapon sound)
    playSet(m, "bfireweapon", "fire", 1);
    Sound::get().play("staff/gun", 1000);
    return;
  }
  if (m.phase == 1 && d2 <= 1) {
    // (Job15_BoxAnimal's atTarget 0x50df5d: the target an animal, 0x505941 puts
    // it in its crate - ZTAnimal +0x394 - and "Boxed Animal" is its status text)
    ZT_STEP("0x50d345", "Crates it where it lies", {"animal", a->name});
    this->animals->box(a->id);
    m.job = Job::None;
    m.path.clear();
    m.anim = "idle";
    m.idleLeft = kNextTask;
    m.dutyId = kMonitoring;
    return;
  }
  // Running after it (a fresh route now and then, as it moves)
  m.repath -= seconds;
  if (m.repath <= 0 || m.pathAt >= m.path.size()) {
    m.repath = 1.0f;
    int gx = static_cast<int>(std::floor(a->x)), gy = static_cast<int>(std::floor(a->y));
    if (!findPath(m, gx, gy, map, fences, a->x, a->y)) {
      // No way to it: it stands there, still on the job, and tries again
      // (Job13's whileGoing 0x50d45d and Job15's 0x50dc78 just give back;
      // measured: 2026-12-23, a loose zebra ringed by rocks: task 0x6f, job
      // 0xd for as long as it was watched, a sick zebra in its pen left)
      ZT_STEP("0x50d45d", "No way to the animal: it stands, and tries again", {"animal", a->name});
      m.path.clear();
      m.pathAt = 0;
      m.anim = "idle";
    }
  }
}

// ours: its status line from the lang string it's set (dutyId, %s); none
// set (0), the empty string - as the base ZTStaff::statusText 0x61122f and
// the classes' own for what they don't name (0x638084)
std::string Staff::dutyText(const Member &m) const {
  std::string s = this->rm && m.dutyId ? this->rm->getString(m.dutyId) : "";
  size_t at = s.find("%s");
  if (at != std::string::npos)
    s.replace(at, 2, m.dutyArg);
  return s;
}

// ----------------------------------------------------------------------------
// Hiring
// ----------------------------------------------------------------------------
// (zoo.exe ZTUnitType::create 0x6151b3, class slot 0x5c: a new unit of its
// class, then ZTUnit::setup 0x4f5c58, slot 0x10c - its base's, three of
// its fields cleared. ours: a Member, set up here)
int Staff::hire(int type, float x, float y, const WorldMap &map, const Fences &fences, int facing) {
  if (type < 0 || type >= static_cast<int>(this->typeList.size()))
    return -1;
  if (canPlaceType(type, x, y, map, fences, facing) != Fences::Fit::Ok)
    return -1;
  const Type &t = this->typeList[type];
  const auto point = placementPoint(type, x, y, facing); x = point.first; y = point.second;
  Member m;
  m.id = this->nextId++;
  m.type = type;
  if (t.kind == Kind::Helicopter)
    m.baseFacing = facing & 7;
  // A tour guide's crowd-check count, drawn once at setup (zoo.exe 0x59b2cf, ZTTourGuide's
  // setup: +0x29c = rand % cCrowdCheck) and run down every tick from then on (0x58ceb9)
  if (t.kind == Kind::Guide)
    m.crowdClock = static_cast<float>(std::uniform_int_distribution<int>(0, t.crowdCheck - 1)(this->rng));
  m.female = t.sexes[1] && (!t.sexes[0] || std::uniform_int_distribution<int>(0, 1)(this->rng) == 1);
  if (!t.hair.empty())
    m.hair = std::uniform_int_distribution<int>(0, static_cast<int>(t.hair.size()) - 1)(this->rng);
  if (!t.skin.empty())
    m.skin = std::uniform_int_distribution<int>(0, static_cast<int>(t.skin.size()) - 1)(this->rng);
  int n = ++this->counts[type];
  const CatalogItem *item = ItemCatalog::get().find(t.file);
  m.name = (item ? item->name : this->rm ? this->rm->getString(t.nameId) : t.key) + " " + std::to_string(n);
  // (the default name set through setName 0x449515 - defaultName 0x4e1b58
  // at 0x4e1d54 - so through the rename cheats 0x44940b: no cheat's name
  // ends in a number, so only the name table can match; not while a zoo is
  // read in, RenameCheats::loading)
  RenameCheats::applyNameTable(m.name, t.key, m.female ? "f" : "m", nullptr, 0);
  m.x = x;
  m.y = y;
  m.fx = 0;
  m.fy = 1;
  m.idleLeft = 1.0f;
  m.walksLeft = 0;
  // (ZTStaff::setup 0x457a83: its look for a hunter first comes after
  // rand() % cChaseCheck status ticks, +0x28c; a keeper's own, ZTKeeper::
  // setup 0x457b70, runs it then zeroes its own fields +0x294..+0x2a4 - ours
  // starts from an empty Member)
  m.chaseCount = std::uniform_int_distribution<int>(0, std::max(1, t.chaseCheck) - 1)(this->rng);
  m.dutyId = t.kind == Kind::Helicopter ? kWaitingAtBase
             : t.kind == Kind::Guide    ? kGuideMonitoring
             : t.kind == Kind::Maint    ? kMaintMonitoring
                                        : kMonitoring;
  // Maintenance workers start on all their duties; keepers on none
  this->list.push_back(m);
  return m.id;
}

// A staff member just put down (zoo.exe placeObject 0x4d9088 -> class slot 0xc8: ZTStaff's 0x4e766a empties
// its lists of tiles with no way; a keeper's 0x4e76bb, with the habitat it stands in an exhibit - +0x2c clear -
// and no keeper at its duties there (+0x132) or fewer than two (+0xf0), takes Task6e_DutiesInHabitat at
// priority 0: the keeper begins its duties there). ours: the visit begun just inside the exhibit, by its gate
// A keeper saved on its way to a habitat walks on to it (zoo.exe UnitBase
// load 0x4547cc, its task state 0x454aaf: task 0x65, a keeper going to a
// habitat, and the tile it is walking to, by the habitat's gate). measured:
// 2026-12-20, the Lab's Play original, Tutorial 3 - Zookeeper 1, saved in
// Exhibit 1 on task 0x65 to 43,38, walked to Exhibit 3 and Zookeeper 2 (to
// 26,39) to Exhibit 2, keeping their task 0x65 all the way; ours, picking
// afresh, sent the second to Exhibit 1 and bought the first food days late
bool Staff::resumeVisit(Member &m, int tx, int ty, const WorldMap &map, Fences &fences) {
  if (m.type < 0 || m.type >= static_cast<int>(this->typeList.size()))
    return false;
  const Kind kind = this->typeList[m.type].kind;
  if (kind != Kind::Keeper && kind != Kind::Scientist && kind != Kind::Trainer)
    return false;
  for (const auto &kv : fences.pieces()) {
    if (!kv.second.gate)
      continue;
    const int ex = fences.exhibitOf(kv.first);
    const Fences::Exhibit *e = ex >= 0 ? fences.exhibit(ex) : nullptr;
    if (!e)
      continue;
    const Fences::Edge &g = kv.first;
    const int ax = g.alongX ? g.x : g.x - 1, ay = g.alongX ? g.y - 1 : g.y;
    const bool aIn = fences.exhibitAt(ax, ay) == ex;
    const int ox = aIn ? g.x : ax, oy = aIn ? g.y : ay, ix = aIn ? ax : g.x, iy = aIn ? ay : g.y;
    if (!((tx == ox && ty == oy) || (tx == ix && ty == iy)))
      continue;
    m.outX = ox + 0.5f;
    m.outY = oy + 0.5f;
    m.inX = ix + 0.5f;
    m.inY = iy + 0.5f;
    m.access = -1;
    m.dutyId = kGoingTo;
    m.dutyArg = e->name;
    if (!findPath(m, ox, oy, map, fences, m.outX, m.outY)) {
      m.dutyId = kMonitoring;
      m.dutyArg.clear();
      return false;
    }
    m.job = Job::Visit;
    m.visit = ex;
    m.phase = 0;
    m.invalid.clear();
    m.unreachable.clear();
    ZT_STEP("0x454aaf", "Loaded on its way to an exhibit: it walks on there", {"exhibit", e->name});
    return true;
  }
  return false;
}

bool Staff::dives(int type) const {
  return type >= 0 && type < static_cast<int>(this->typeList.size()) &&
         this->typeList[type].kind == Kind::Trainer && this->typeList[type].underwater;
}

void Staff::hold(int id, const WorldMap &map, const Fences &fences) {
  Member *m = member(id);
  if (!m || !dives(m->type) || !this->tankDepth)
    return;
  const int ex = fences.exhibitAt(static_cast<int>(std::floor(m->x)), static_cast<int>(std::floor(m->y)));
  const Fences::Exhibit *e = ex >= 0 ? fences.exhibit(ex) : nullptr;
  if (!e || !e->tank || e->water <= 0)
    return;
  m->tank = ex;
  m->water = 2;
  m->z = e->floorHeight + this->tankDepth(ex) - groundAt(map, m->x, m->y);
}

void Staff::placed(int id, const WorldMap &map, Fences &fences) {
  Member *m = member(id);
  if (!m || m->type < 0 || m->type >= static_cast<int>(this->typeList.size()))
    return;
  m->invalid.clear();
  m->invalidClear = 0;
  // (the zookeeper, the scientist and the marine specialist are all one
  // class in the original, ZTKeeper - its slot 0xc8 runs for each)
  const Kind kind = this->typeList[m->type].kind;
  if (kind != Kind::Keeper && kind != Kind::Scientist && kind != Kind::Trainer)
    return;
  const int ex = fences.exhibitAt(static_cast<int>(std::floor(m->x)), static_cast<int>(std::floor(m->y)));
  const Fences::Exhibit *e = ex >= 0 ? fences.exhibit(ex) : nullptr;
  if (!e)
    return;
  bool duties = mayServe(*m, *e) == 0;
  if (duties) {
    int inDuties = 0, headed = 0;
    keepersAt(ex, m->id, fences, inDuties, headed);
    duties = inDuties == 0;
  }
  // (in a tank with nothing to do there it swims to the platform and out)
  if (!duties && !e->tank)
    return;
  for (const auto &kv : fences.pieces()) {
    if (!kv.second.gate || fences.exhibitOf(kv.first) != ex)
      continue;
    const Fences::Edge &g = kv.first;
    const int ax = g.alongX ? g.x : g.x - 1, ay = g.alongX ? g.y - 1 : g.y;
    const bool aIn = fences.exhibitAt(ax, ay) == ex;
    const int ox = aIn ? g.x : ax, oy = aIn ? g.y : ay, ix = aIn ? ax : g.x, iy = aIn ? ay : g.y;
    m->outX = ox + 0.5f;
    m->outY = oy + 0.5f;
    m->inX = ix + 0.5f;
    m->inY = iy + 0.5f;
    m->job = Job::Visit;
    m->visit = ex;
    m->access = ex;
    m->phase = !e->tank ? 1 : duties ? 20 : 24;
    // (at the water's surface where it was put. measured 12-27, the Lab's
    // Play original: a specialist put down in a tank, paused, swims at its
    // surface, its shadow on the floor under it; then along it to the platform)
    if (e->tank) {
      m->tank = ex;
      hold(id, map, fences);
    }
    m->path.clear();
    m->pathAt = 0;
    m->unreachable.clear();
    m->dutyId = kGoingTo;
    m->dutyArg = e->name;
    ZT_STEP("0x4e76bb", "Put down inside an exhibit: its duties there begin", {"exhibit", e->name});
    if (this->animals)
      this->animals->keeperArrives(ex);
    // (and they begin now, as if it had just walked in: no walk ends to
    // start them, and the look for work every 3 s would send it elsewhere
    // first - measured 11-23, the Lab's Play original, Tutorial 2: the
    // zookeeper put down beside the Bengal tiger just adopted puts its meat
    // down by it at once; ours walked off to the camels' exhibit unfed)
    visitStep(*m, map, fences);
    return;
  }
}

// zoo.exe keeperRemoved 0x458759 (ZTKeeper slot 0x78, not a shutdown):
// the show the specialist works (+0x254, the show tank's habitat id,
// 0x41ebfd) loses it (0x5a9c96) and stops (showStopEvent 0x612d20); then
// the habitat's told (staffNotifyHabitat 0x4a879f) and the base removal
// 0x4586f6 (its body, 0x4586b9)
void Staff::fire(int id) {
  if (auto *m = member(id)) { releaseCatch(*m); Sound::get().stop(m->rotorChannel); }
  // A maintenance worker taken away lets its work list entry go, left on
  // the list for another (zoo.exe 0x502078, ZTMaintenanceWorker slot 0x78:
  // not a shutdown - its +0x2c0 and the entry's +8 cleared)
  for (WorkEntry &w : this->work)
    if (w.holder == id)
      w.holder = -1;
  if (this->shows)
    this->shows->specialistRemoved(id);
  if (this->guests)
    this->guests->releaseTour(id);
  this->list.erase(std::remove_if(this->list.begin(), this->list.end(),
                                  [&](const Member &m) { return m.id == id; }),
                   this->list.end());
  if (this->selected == id)
    this->selected = -1;
  if (this->carried == id)
    this->carried = -1;
}

// ours: put down again after Move Staff Member, its work dropped
void Staff::moveTo(int id, float x, float y) {
  if (Member *m = this->member(id)) {
    releaseCatch(*m);
    Sound::get().stop(m->rotorChannel); m->rotorChannel = -1;
    m->heliStage = HeliStage::Parked;
    const auto point = placementPoint(m->type, x, y, m->baseFacing);
    m->x = point.first;
    m->y = point.second;
    m->path.clear();
    m->job = Job::None;
    // (no duty till it takes its next. measured 12-27, the Lab, both games:
    // a zookeeper put down while paused, Current Duty empty)
    m->dutyId = 0;
    m->dutyArg.clear();
    m->visit = m->access = -1;
    m->playsLeft = 0;
    m->layer = 0;
    m->pathLayers.clear();
    m->anim = "idle";
    m->idleLeft = kIdleSeconds;
    m->tank = -1;
    m->water = 0;
    m->z = 0;
    m->climbing = m->sweeping = false;
    // (put down: its lists of tiles it found no way to emptied - zoo.exe class slot 0xc8, ZTStaff's
    // 0x4e766a, run by ZTKeeper's 0x4e76bb as it is placed; that one also starts Task6e_DutiesInHabitat
    // for a keeper put down inside an exhibit - ours doesn't place staff inside exhibits: #324)
    m->invalid.clear();
    m->invalidClear = 0;
  }
}

// zoo.exe animalFindPredator 0x4369b9 (a staff member's slot 0x2fc) with
// its prey test, slot 0x304 0x4391a2: an animal (not an egg, +0x395) of a
// grown subtype (m or f - a young one only with cBabiesAttack, type
// +0x3d4) whose cPrey lists the staff type's id (0x41391d: 9500 a
// zookeeper, 9501 a maintenance worker, 9551 a scientist, 9552 a marine
// specialist), not darted asleep (+0x393), and only while the staff member
// stands on the zoo's ground (0x42670b: its habitat's +0x2c) - so in an
// exhibit it sees none. The one it's already running from (+0x22c) while
// within cPredatorRadius tiles either way; else the nearest loose one (the
// list at 0x638fb0), its tiles' squared distance under cPredatorRadius
// squared. (ours also leaves out crated ones, as the guests' look)
int Staff::findThreat(const Member &m, const Fences &fences) const {
  if (!this->animals || m.type < 0 || m.type >= static_cast<int>(this->typeList.size()))
    return -1;
  const int sx = static_cast<int>(std::floor(m.x)), sy = static_cast<int>(std::floor(m.y));
  if (fences.exhibitAt(sx, sy) >= 0)
    return -1;
  const int id = this->typeList[m.type].nameId;
  auto hunts = [&](const Animals::Member &a) {
    if (a.type < 0 || a.type >= static_cast<int>(this->animals->types().size()) || a.boxed || a.egg ||
        a.tranquilised)
      return false;
    const Animals::Type &at = this->animals->types()[a.type];
    if (a.baby && !at.babiesAttack)
      return false;
    return at.preyIds[a.baby ? 2 : a.female ? 1 : 0].count(id) > 0;
  };
  const int r = this->predatorRadius;
  if (m.predator >= 0)
    if (const Animals::Member *a = this->animals->member(m.predator))
      if (hunts(*a) && std::abs(static_cast<int>(std::floor(a->x)) - sx) <= r &&
          std::abs(static_cast<int>(std::floor(a->y)) - sy) <= r)
        return a->id;
  int best = -1, bestD = r * r;
  for (const Animals::Member &a : this->animals->members()) {
    if (!a.escaped || !hunts(a))
      continue;
    const int dx = static_cast<int>(std::floor(a.x)) - sx, dy = static_cast<int>(std::floor(a.y)) - sy;
    if (dx * dx + dy * dy < bestD) {
      bestD = dx * dx + dy * dy;
      best = a.id;
    }
  }
  return best;
}

int Staff::nearestPrey(const std::set<int> &names, float x, float y, float radius, const Fences &fences) const {
  int best = -1;
  float bestD = 1e30f;
  for (const Member &m : this->list) {
    if (m.type < 0 || m.type >= static_cast<int>(this->typeList.size()) || m.id == this->carried || m.tank >= 0 ||
        m.water != 0 || !names.count(this->typeList[m.type].nameId) ||
        fences.exhibitAt(static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y))) >= 0)
      continue;
    const float dx = m.x - x, dy = m.y - y;
    if (std::fabs(dx) > radius || std::fabs(dy) > radius || dx * dx + dy * dy >= bestD)
      continue;
    bestD = dx * dx + dy * dy;
    best = m.id;
  }
  return best;
}

// Task 0x75 (Task75_AvoidPredator, "Avoiding Predator"): the keeper's and
// the maintenance worker's chooseTask (0x423d04, 0x439c33) take it first,
// priority 3, while +0x24c is set, so what it was doing is dropped. Its
// whileGoing (0x4a557f) gets a target from slot 0x30c (animalFleeTarget
// 0x4a639e: of the tiles cPredatorRadius + 2 out, in Animals::fleeRing's
// order, the first it can get to; nearer in if none, and at last a walk
// about) and runs there by bRunFromPredator. There
// (atTarget 0x431834 does nothing for staff) the task's over; still having
// seen it, the chooser runs again.
// The tour guide's chooser (0x58ce7e) does the same, but first lets its
// whole group go (0x58b362 at 100, from a guide set off 0x58952b - and its goal
// cleared with them, 0x61b9a8: every guest following it, +0x2e4, leaves
// the tour) and ends its trip (+0x2a0).
// The status line on task 0x75: setting a task zeroes the job (taskStateSet
// 0x41322b -> 0x413304: state +0x18, the unit's +0x174), and with job 0 on
// a task they don't name the keeper's statusText (0x471399) and the
// maintenance worker's (0x4725ea) give the empty string (0x638084); the
// guide's (0x61b756), not on 0x76/0x77 and not speaking (0x61b964), 10402
bool Staff::flee(Member &m, const WorldMap &map, Fences &fences) {
  const Animals::Member *threat = this->animals ? this->animals->member(m.predator) : nullptr;
  if (!threat)
    return false;
  const Kind kind = this->typeList[m.type].kind;
  m.dutyId = kind == Kind::Guide ? kGuideMonitoring : 0;
  m.dutyArg.clear();
  if (kind == Kind::Guide && this->guests) {
    this->guests->releaseTour(m.id);
    m.followers.clear();
    m.speaking = false;
    m.visit = -1;
  }
  // (what it was doing, dropped)
  if (m.job == Job::Catch)
    releaseCatch(m);
  if (m.job == Job::Visit) {
    m.visit = -1;
    m.access = -1;
    m.phase = 0;
    m.dropFood.clear();
    m.feedAnimal = -1;
    m.invalid.clear();
    m.unreachable.clear();
  }
  if (m.job == Job::Tour && this->guests) {
    this->guests->releaseTour(m.id);
    m.followers.clear();
    m.speaking = false;
  }
  m.job = Job::None;
  m.jobItem = -1;
  m.playsLeft = 0;
  m.steps.clear();
  m.reverse = false;
  m.path.clear();
  m.pathAt = 0;
  const int ax = static_cast<int>(std::floor(threat->x)), ay = static_cast<int>(std::floor(threat->y));
  const int mx = static_cast<int>(std::floor(m.x)), my = static_cast<int>(std::floor(m.y));
  for (int r = this->predatorRadius + 2; r >= 1; r--)
    for (auto [x, y] : Animals::fleeRing(mx, my, ax, ay, r)) {
      if (fences.exhibitAt(x, y) >= 0 || !walkable(x, y, map, fences, -1))
        continue;
      if (findPath(m, x, y, map, fences, x + 0.5f, y + 0.5f)) {
        m.job = Job::Flee;
        m.idleLeft = 0;
        ZT_STEP("0x4a557f", "Runs from an animal that would hunt it (task 0x75, bRunFromPredator)",
                {"animal", threat->name}, {"to x", x}, {"to y", y});
        return true;
      }
    }
  // (none it can get to: a walk about, 0x4a65ab -> 0x43d948)
  if (walkAbout(m, map, fences)) {
    m.job = Job::Flee;
    m.idleLeft = 0;
    return true;
  }
  m.anim = "idle";
  m.idleLeft = kNextTask;
  return false;
}

// ours: lets go of the animal it was after (the helicopter's own: let go of what
// it holds 0x4a0894, 0x482cf1 on a stop, the animal's taken-by-it flag cleared
// 0x50d3e0; its setup 0x4e5656, the target building 0x482d12, the rate cap
// 0x5067be, the landing spot 0x613072, the move 0x61a117 - skimmed, not compared)
void Staff::releaseCatch(Member &m) {
  if (auto *a = animals ? animals->member(m.jobAnimal) : nullptr)
    if (a->claimedBy == m.id) a->claimedBy = -1;
  m.jobAnimal = -1;
  if (m.job == Job::Catch) m.job = Job::None;
}

// The helicopter's tasks (zoo.exe ZTHelicopter::chooseTask 0x506807 and the
// task classes it makes), in the order the original runs them:
//   0x6a waiting at base: each tick its pick (slot 0x32c, 0x423dae) - one
//     found, take-off (Task6a_HeliWaitAtBase 0x50687c, 0x48d3e1);
//   0x69 take-off: its destination the base's exitpos (0x4a705e), bSpinup
//     played through, then the rotor loop on (0x506990(1)) and bAscend - a
//     straight line to it; there, the base lets it go and it's on to 0x6f at
//     its animal (Task69_HeliTakeoff 0x48d3ed, 0x48c081, 0x48c045, 0x48c4d1);
//   0x6f tranquilizing (Task6f 0x50d5dc, 0x50cf14, 0x50d434) through Job13
//     (0x50d05f, 0x50cffd, 0x50db25) and Job14 (0x50da26, 0x50dd6e): to the
//     animal's tile with bChaseAnimal; within cWeaponRange whole tiles
//     (staffInRange 0x50cf5b) bFireWeapon, played through, then the dart;
//     the animal gone or not one it may go after (0x50cd14) ends it, and
//     chooseTask picks again - another animal, or home (0x67);
//   0x67 back to base: bFly to the exitpos; any animal found on the way,
//     0x6f at it; on the exitpos's tile, landing (Task67 0x5a45f0, 0x5a4577,
//     0x5a4556, 0x5a47e7);
//   0x68 landing: bDescend in a straight line to its slotpos (0x5ad347),
//     bSpindown played through, the rotor loop off (0x506990(0)), waiting
//     (Task68 0x5a491d, 0x5a479a, 0x5a47f3).
// Its moves are a walker's (moveAccumulate 0x435c42: max(1, rate x 67 / 1000)
// steps an update, 64 to a tile, 16 to a height level) at its sets' fFly
// rates. The base never moves with the aircraft.
// The rotor loop on (zoo.exe heliSetFlying 0x506990(1) -> heliStartLoopSound 0x48d645): cLoopSoundName looped
// from 3000 (30 dB) of extra attenuation, the count at 4000 - unless the loop is playing already (+0x2a0),
// when only the direction turns back to flying
void Staff::startRotor(Member &m, const Type &t) {
  if (m.rotorChannel < 0) {
    m.rotorChannel = Sound::get().loop(t.rotorSound, t.rotorAtten + 3000);
    m.rotorSpin = 4000;
  }
  m.rotorFlying = true;
  m.rotorRamp = m.rotorChannel >= 0;
}

// (the helicopter's update 0x5067d5 runs the rotor spin 0x5067f0 - in update; its set chooser 0x506894, its set-down at the base's slot 0x5066ff)
void Staff::helicopterStep(Member &m, float seconds, const WorldMap &map, const Fences &fences) {
  const Type &t = typeList[m.type];
  if (m.heliStage == HeliStage::Parked) {
    const auto anchor = placementPoint(m.type, m.x, m.y, m.baseFacing); m.x = anchor.first; m.y = anchor.second;
  }
  const auto pad = baseTurn(m.baseFacing, t.padX, t.padY), out = baseTurn(m.baseFacing, t.exitX, t.exitY);
  const float padX = m.x + pad.first, padY = m.y + pad.second;
  const float ground = groundAt(map, m.x, m.y), padZ = ground + t.padZ;
  const float exitX = m.x + out.first, exitY = m.y + out.second, exitZ = ground + t.exitZ;
  // (its status line, ZTHelicopter::statusText 0x48c9ef, by its task:
  // takeoff 0x69 - bSpinup, bAscend - 10318; tranquilizing 0x6f 10308 with
  // the animal's name (+0x290); returning 0x67 10319; landing 0x68 -
  // bDescend, bSpindown - 10317; waiting at base 0x6a 10316)
  auto stage = [&](HeliStage s, const char *anim, int duty) {
    m.heliStage = s; m.anim = anim; m.animTime = 0; m.dutyId = duty;
  };
  // zoo.exe 0x50cd14 for the helicopter (type 9550): a loose dinosaur not
  // darted (+0x393), not on a water tile (tile +0x83 & 3)
  auto valid = [&](const Animals::Member *a) {
    if (!(a && a->type >= 0 && a->type < static_cast<int>(animals->types().size()) &&
          animals->types()[a->type].dinosaur && a->escaped && !a->boxed &&
          !a->tranquilised && !a->dying && !a->egg && a->id != animals->carried))
      return false;
    const MapTile *tile = map.getTile(static_cast<int>(std::floor(a->x)), static_cast<int>(std::floor(a->y)));
    return !(tile && (tile->terrainType == 9 || tile->terrainType == 10));
  };
  auto padFacing = [&] {
    const float angle = padFacingOf(m) * 3.14159265f / 4;
    m.fx = std::sin(angle); m.fy = -std::cos(angle);
  };
  // zoo.exe 0x423dae (slot 0x32c, the helicopter's as the keeper's): of
  // the loose animals (0x638fb0) not claimed by a unit still there
  // (+0x374), those it may go after (0x50cd14), the nearest by whole tiles
  // |dx| + |dy| from its own tile, the first on a tie
  auto pick = [&]() -> Animals::Member * {
    if (!animals) return nullptr;
    Animals::Member *nearest = nullptr;
    int best = 0x7fffffff;
    const int hx = static_cast<int>(std::floor(m.heliX)), hy = static_cast<int>(std::floor(m.heliY));
    for (const auto &candidate : animals->members()) {
      if (!valid(&candidate)) continue;
      if (candidate.claimedBy >= 0 && candidate.claimedBy != m.id && member(candidate.claimedBy)) continue;
      const int ax = static_cast<int>(std::floor(candidate.x)), ay = static_cast<int>(std::floor(candidate.y));
      const int distance = std::abs(ax - hx) + std::abs(ay - hy);
      if (distance < best) { best = distance; nearest = animals->member(candidate.id); }
    }
    return nearest;
  };
  auto claim = [&](Animals::Member *a) {
    if (m.jobAnimal != a->id) releaseCatch(m);
    a->claimedBy = m.id; m.job = Job::Catch; m.jobAnimal = a->id; m.dutyArg = a->name;
  };
  // Task6f's start (0x50d5dc): Job13 at its animal, the route made fresh
  auto tranquilize = [&](Animals::Member *a) {
    claim(a); m.heliToX = m.heliToY = -1;
    stage(HeliStage::Chase, "fly", 10308);
  };
  // Task67's start (0x5a45f0): bFly to the base's exitpos
  auto goHome = [&] {
    releaseCatch(m); m.dutyArg.clear();
    stage(HeliStage::Return, "fly", 10319);
  };
  // chooseTask 0x506807 with no task (its body 0x506855): an animal - 0x6f
  // (priority 3), else 0x67 (priority 0). (With no base it takes itself
  // away, 0x4fa78e(1); ours is one with its base)
  auto chooseTask = [&] {
    if (Animals::Member *a = pick()) tranquilize(a);
    else goHome();
  };
  // the steps it moves this tick at a rate (moveAccumulate 0x435c42)
  auto steps = [&](int rate) {
    return seconds * Original::unitTilesPerSecond(rate) * Original::unitStepsPerTile;
  };
  // 0x499be7 (bAscend, bDescend): a straight line to the point, x and y in
  // 64ths of a tile and z in 16ths of a level alike
  auto flyLine = [&](float x, float y, float z, int rate) {
    const float dx = (x - m.heliX) * 64, dy = (y - m.heliY) * 64, dz = (z - m.heliZ) * 16;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz), step = steps(rate);
    if (distance <= step) { m.heliX = x; m.heliY = y; m.heliZ = z; return true; }
    m.heliX += dx / distance * step / 64; m.heliY += dy / distance * step / 64; m.heliZ += dz / distance * step / 16;
    return false;
  };
  // playAscendDescend 0x48c0c6 (bFly, bChaseAnimal): across to the point,
  // then its height over the ground there (over a tank's water, over the
  // water) kept from cMinHeight to cMaxHeight - under the ground a whole
  // step up, else at most half a step towards it. It faces the point
  // (heliSetDestination 0x48bf41 sets the facing from where it is towards
  // the destination; on the straight flight, the same each step)
  auto flyLevel = [&](float x, float y, int rate) {
    const float dx = (x - m.heliX) * 64, dy = (y - m.heliY) * 64;
    const float distance = std::sqrt(dx * dx + dy * dy), step = steps(rate);
    if (distance > 0.001f) { m.fx = dx / distance; m.fy = dy / distance; }
    if (distance <= step) { m.heliX = x; m.heliY = y; }
    else { m.heliX += dx / distance * step / 64; m.heliY += dy / distance * step / 64; }
    float surface = groundAt(map, m.heliX, m.heliY);
    const int ex = fences.exhibitAt(static_cast<int>(std::floor(m.heliX)), static_cast<int>(std::floor(m.heliY)));
    if (const Fences::Exhibit *e = ex >= 0 ? fences.exhibit(ex) : nullptr)
      if (e->tank && tankDepth) surface += tankDepth(ex);
    const float height = (m.heliZ - surface) * 16, half = step / 2;
    if (height < 0) m.heliZ += step / 16;
    else if (height < t.minHeight) m.heliZ += std::min(t.minHeight - height, half) / 16;
    else if (height > t.maxHeight) m.heliZ -= std::min(height - t.maxHeight, half) / 16;
    return distance <= step;
  };
  auto tileOf = [](float v) { return static_cast<int>(std::floor(v)); };
  auto *target = animals ? animals->member(m.jobAnimal) : nullptr;
  switch (m.heliStage) {
  case HeliStage::Parked: { // 0x6a: waiting at base
    // (its idle set, heliIdleSet 0x506900 - ZTHelicopter slot 0x48 - with
    // nothing playing or queued: bIdleGround, fPlay(idle), on the ground
    // (+0x298 0, heliSetFlying 0x506990(0)); in the air bIdleAir, fPlay(level).
    // ours: in the air it's always in one of its flight sets, chooseTask
    // picking the next at once)
    m.heliX = padX; m.heliY = padY; m.heliZ = padZ; padFacing();
    m.anim = "idle"; m.dutyId = kWaitingAtBase;
    Animals::Member *a = pick();
    if (!a) return;
    claim(a);
    stage(HeliStage::SpinUp, "warmup", 10318);
    SDL_Log("[DRT] %s dispatched for %s", m.name.c_str(), m.dutyArg.c_str());
    return;
  }
  case HeliStage::SpinUp: // 0x69: bSpinup played through, the loop on
    // (heliSetFlying 0x506990(1) -> zoo.exe 0x48d645: cLoopSoundName looped,
    // unless it's playing already, +0x2a0)
    if (m.animTime >= animSeconds(m, "warmup")) {
      if (!t.rotorSound.empty()) startRotor(m, t);
      stage(HeliStage::Ascend, "level", 10318);
    }
    break;
  case HeliStage::Ascend: // 0x69: bAscend to the exitpos; then 0x6f
    if (flyLine(exitX, exitY, exitZ, t.ascendRate)) {
      if (valid(target)) tranquilize(target);
      else chooseTask();
    }
    break;
  case HeliStage::Chase: { // 0x6f, Job13
    if (!valid(target)) { chooseTask(); break; }
    const long long tdx = tileOf(target->x) - tileOf(m.heliX), tdy = tileOf(target->y) - tileOf(m.heliY);
    const long long range = static_cast<long long>(t.weaponRange);
    if (tdx * tdx + tdy * tdy <= range * range) {
      // Job13's atTarget 0x50db25: faces it, bFireWeapon (fPlayWithSound
      // fire, fire_weapon, then fPlay level)
      const float d = std::max(0.001f, std::hypot(target->x - m.heliX, target->y - m.heliY));
      m.fx = (target->x - m.heliX) / d; m.fy = (target->y - m.heliY) / d;
      stage(HeliStage::Fire, "fire", 10308);
      Sound::get().play(t.fireSound, 1000);
      break;
    }
    // (no route: to the animal's tile; there, a fresh one - 0x50d05f,
    // 0x50cffd's slot 0x4c)
    if (m.heliToX < 0) { m.heliToX = tileOf(target->x) + 0.5f; m.heliToY = tileOf(target->y) + 0.5f; }
    flyLevel(m.heliToX, m.heliToY, t.chaseRate);
    if (tileOf(m.heliX) == tileOf(m.heliToX) && tileOf(m.heliY) == tileOf(m.heliToY)) m.heliToX = m.heliToY = -1;
    break;
  }
  case HeliStage::Fire: // 0x6f, Job14: bFireWeapon, then the dart
    // Its set's name goes as the last line, fPlay(level), is taken, and Job14
    // is there (checkArrived 0x50da26): the dart as the shot's play ends, not
    // a level play later. Its task over, the next one's chase some updates
    // on. measured: the Lab's Play original 12-23, 3 shots: the set over 2.1,
    // 2.2 and 2.2 s after it started, the next chase 2.6, 2.4 and 2.4
    if (m.anim == "level") {
      if (m.animTime >= kHeliNextTaskUpdates * Original::updateMs / 1000.0f)
        chooseTask();
    } else if (m.animTime >= animSeconds(m, "fire")) {
      m.anim = "level";
      m.animTime = 0;
      // (Job14_RetrieveAnimal::atTarget 0x50dd6e: darted, in range or not;
      // an animal: its base's recoveries one up first, the helicopter's
      // slot 0x320, 0x48c434 - the DRT panel's 1409)
      if (valid(target)) {
        ++m.recoveries;
        animals->tranquilise(target->id);
        SDL_Log("[DRT] %s tranquilized %s; ready for scientist containment", m.name.c_str(), target->name.c_str());
      }
      releaseCatch(m);
    }
    break;
  case HeliStage::Return: // 0x67: home, or an animal found on the way
    if (Animals::Member *a = pick()) { tranquilize(a); break; }
    flyLevel(exitX, exitY, t.flyRate);
    if (tileOf(m.heliX) == tileOf(exitX) && tileOf(m.heliY) == tileOf(exitY))
      stage(HeliStage::Descend, "level", 10317);
    break;
  case HeliStage::Descend: // 0x68: bDescend to its slotpos, then bSpindown
    if (flyLine(padX, padY, padZ, t.descendRate)) { padFacing(); stage(HeliStage::SpinDown, "warmup", 10317); }
    break;
  case HeliStage::SpinDown:
    if (m.animTime >= animSeconds(m, "warmup")) {
      m.rotorFlying = false; m.rotorRamp = true; // (the loop fades out over 4 seconds, then stops: heliSetFlying 0x506990(0))
      stage(HeliStage::Parked, "idle", kWaitingAtBase);
      m.dutyArg.clear();
      SDL_Log("[DRT] %s landed at its unchanged base", m.name.c_str());
    }
    break;
  }
}

// ----------------------------------------------------------------------------
// Each one's day: walk about, stand a while, go to work when there is some
// ----------------------------------------------------------------------------

// How fast a walker goes (zoo.exe moveAccumulate 0x435c42 at the rate its
// move set, class slot 0x1c0): fleeing its flee rate (cFastRate if none),
// running after an animal cFastRate, else cSlowRate. A dinosaur scientist,
// once one has been named "Dr. Scholl": every rate twice over (ZTKeeper's
// setMoveSpeed 0x41678b, with 0x63c2e4 set and its type 0x254f); Dr.
// Scholl himself that again till his walk ends (moveBoost)
float Staff::tilesPerSecond(const Member &m, bool fleeing, bool running) const {
  const Type &t = this->typeList[m.type];
  const int boost = (RenameCheats::flags().scholl && t.nameId == Original::Cheat::scientistNameId
                         ? Original::Cheat::schollRateFactor
                         : 1) *
                    m.moveBoost;
  return fleeing   ? Original::unitTilesPerSecond((t.fleeRate > 0 ? t.fleeRate : t.fastRate) * boost)
         : running ? Original::unitTilesPerSecond(t.fastRate * boost)
         : boost == 1 ? t.speed
                      : Original::unitTilesPerSecond(t.slowRate * boost);
}

void Staff::update(float seconds, const WorldMap &map, Fences &fences) {
  this->clock += seconds;
  noticeWork(map, fences);
  for (Member &m : this->list) {
    ZT_WHO("staff", m.id);
    const Type &t = this->typeList[m.type];
    // The rotor loop's fade (ZTHelicopter's update 0x5067d5 -> 0x5067f0): its count down while it
    // flies, up when it doesn't, held to 0..4000 ms; the loop's extra attenuation the count x 0.00025
    // x 3000 hundredths of a decibel (read live 2026-11-21: 3000 at 4000, +0x14 1200 the type's);
    // at 0 flying the fade is done; at 4000 not flying the loop stops
    if (t.kind == Kind::Helicopter && m.rotorChannel >= 0 && m.rotorRamp) {
      m.rotorSpin = std::clamp(m.rotorSpin + (m.rotorFlying ? -1.0f : 1.0f) * seconds * 1000.0f, 0.0f, 4000.0f);
      Sound::get().level(m.rotorChannel, t.rotorAtten + static_cast<int>(m.rotorSpin * 0.00025f * 3000.0f));
      if (m.rotorFlying && m.rotorSpin <= 0.0f)
        m.rotorRamp = false;
      else if (!m.rotorFlying && m.rotorSpin >= 4000.0f) {
        Sound::get().stop(m.rotorChannel);
        m.rotorChannel = -1;
        m.rotorRamp = false;
      }
    }
    // A tour guide's crowd-check count (ZTTourGuide::tick 0x58ceb9: +0x29c down one a
    // tick whatever it is doing, at 0 reset to cCrowdCheck - 1 - a look for followers
    // while it leads or speaks)
    bool crowdLook = false;
    if (t.kind == Kind::Guide) {
      m.crowdClock -= seconds;
      if (m.crowdClock <= 0) {
        m.crowdClock += static_cast<float>(t.crowdCheck);
        crowdLook = true;
      }
    }
    // Exhibits that are gone (opened up, bulldozed) come off its list. A
    // keeper's (zookeeper, scientist, marine specialist - the ZTKeeper class)
    // also come off once they're down to under 2 tiles: ZTKeeper::tick
    // 0x423d84 first runs 0x423d95, which asks each habitat on its list
    // (+0x260) staffCanAssignToExhibit 0x423e01(keeper, 0, 1) and on 1 takes
    // it off (0x50c884); 1 is the habitat's tile list (+0x40) counted under 2
    // (0x423e97). (2 - the wrong kind of exhibit, nothing there it looks
    // after - doesn't drop it)
    const bool keeperClass = t.kind == Kind::Keeper || t.kind == Kind::Scientist || t.kind == Kind::Trainer;
    m.exhibits.erase(std::remove_if(m.exhibits.begin(), m.exhibits.end(),
                                    [&](int ex) {
                                      const Fences::Exhibit *e = fences.exhibit(ex);
                                      return e == nullptr || (keeperClass && e->tiles.size() < 2);
                                    }),
                     m.exhibits.end());
    // Task65_KeeperGoToHabitat::checkArrived (zoo.exe 0x423f75), each tick
    // while the keeper hasn't reached the habitat's gate: the habitat asked
    // staffCanAssignToExhibit 0x423e01(keeper, 0, 1) again, and any answer but
    // 0 - under 2 tiles, the wrong kind, or nothing there it looks after any
    // more (the animals taken out, the dirt cleaned) - ends the job (unit slot
    // 0x174, 0x49e55b): it stands, and its chooser looks again. Not once it is
    // at the gate (Job::Visit's phase 0 with its access set)
    if (keeperClass && m.job == Job::Visit && (m.phase == 0 || m.phase == kAsNearAsItCan) && m.access < 0 && !m.climbing) {
      const Fences::Exhibit *e = fences.exhibit(m.visit);
      if (e && mayServe(m, *e) != 0) {
        ZT_STEP("0x423f75", "Going to the habitat: nothing there needs it now, the job ends",
                {"exhibit", e->name}, {"answer", mayServe(m, *e)});
        m.job = Job::None;
        m.visit = -1;
        m.path.clear();
        m.pathAt = 0;
        m.anim = "idle";
        m.animTime = 0;
        m.idleLeft = kNextTask;
        m.dutyId = kMonitoring;
        m.dutyArg.clear();
        m.invalid.clear();
        m.unreachable.clear();
        continue;
      }
    }
    m.animTime += seconds;
    m.baseAnimTime += seconds;
    m.workCheck -= seconds;
    // zoo.exe 0x439c06 (ZTMaintenanceWorker's update): every
    // cClearInvalidListInterval ms its list of work it couldn't get to is
    // emptied
    if (t.kind == Kind::Maint) {
      m.invalidClear -= seconds;
      if (m.invalidClear <= 0) {
        m.invalid.clear();
        m.invalidClear = t.clearInvalidMs / 1000.0f;
      }
    }
    if (m.id == this->carried) {
      if (t.kind == Kind::Helicopter) {
        releaseCatch(m); Sound::get().stop(m.rotorChannel); m.rotorChannel = -1;
        m.heliStage = HeliStage::Parked; m.anim = "idle";
      }
      continue;
    }
    if (m.showTank >= 0)
      continue; // Shows advances the normal route and trainer cues.
    if (t.kind == Kind::Helicopter) {
      helicopterStep(m, seconds, map, fences);
      continue;
    }
    // Climbing (in or out of a tank, down under its water or up): along a
    // line over one play of the climb animation
    if (m.climbing) {
      m.climbTime += seconds;
      float len = std::max(0.1f, animSeconds(m, "climb"));
      float k = std::min(1.0f, m.climbTime / len);
      m.x = m.climbFrom[0] + (m.climbTo[0] - m.climbFrom[0]) * k;
      m.y = m.climbFrom[1] + (m.climbTo[1] - m.climbFrom[1]) * k;
      m.z = m.climbFrom[2] + (m.climbTo[2] - m.climbFrom[2]) * k - groundAt(map, m.x, m.y);
      if (k >= 1.0f) {
        m.climbing = false;
        m.water = m.climbWater;
        m.z = m.water == 0 ? 0.0f : std::max(0.0f, m.z);
        m.anim = "idle";
        m.animTime = 0;
        if (m.job == Job::Visit)
          visitStep(m, map, fences);
      }
      continue;
    }
    // An animal that would hunt it (zoo.exe ZTStaff::tick 0x440602, each
    // status tick, as a guest's: [AI] mStatusPeriod 1000 ms): every
    // cChaseCheck ticks, unless it's running from one already (task 0x75),
    // it looks (slot 0x2fc) - "Saw escaped animal", +0x24c - and the
    // keeper's and maintenance worker's choosers take task 0x75 before
    // anything else (0x423d04, 0x439c33). Tour guides too: ZTTourGuide::tick
    // 0x58ceb9 gathers its followers every few ticks and always goes on to
    // this staff tick, on a tour or not, and its chooser 0x58ce7e takes task
    // 0x75 the same way (the helicopter isn't hunted)
    if ((t.kind == Kind::Keeper || t.kind == Kind::Scientist || t.kind == Kind::Trainer || t.kind == Kind::Maint ||
         t.kind == Kind::Guide) &&
        m.tank < 0 && m.water == 0) {
      m.statusMs += seconds * 1000.0f;
      bool looked = false;
      while (m.statusMs >= kStatusMs) {
        m.statusMs -= kStatusMs;
        if (--m.chaseCount < 0) {
          m.chaseCount = t.chaseCheck - 1;
          if (m.job != Job::Flee) {
            m.predator = findThreat(m, fences);
            m.sawThreat = m.predator >= 0;
            looked = true;
          }
        }
      }
      if (looked && m.sawThreat) {
        ZT_STEP("0x440602", "Saw escaped animal", {"animal", this->animals && this->animals->member(m.predator)
                                                               ? this->animals->member(m.predator)->name : std::string()});
        flee(m, map, fences);
        if (m.job == Job::Flee)
          continue;
      }
    }
    // Playing a work animation. A job is over as its set's last play begins,
    // not as it ends: each job's checkArrived (0x49959d food, 0x46ff99 heal,
    // 0x4269de dung, 0x52d018 sweep, 0x50d958 bag, ...) asks whether the
    // unit's set (+0x54) still is the job's, and the set's name goes as its
    // last line is taken (the runner 0x435e57). That play is still seen to
    // its end if the next thing is a walk, but for one to an exhibit (task
    // 0x65), which sets off at once, or another set, which cuts it.
    // measured: 2026-12-23 (the Lab's Play original, task, job and set read 20
    // times a second): food, three plays of 2-2.1 s - over in 4.2-4.4 s; in a
    // tank, three of 4.1 - 8.4; raking, four of 1.8 - 5.7; healing, one of
    // 9.25 - 0.2; a fence, two of 0.6 - 0.7. Walks about began 2.1 s (food),
    // 2.4 (raking) and 9.3 s (healing) later, a walk to an exhibit 0.2-0.3 s; a
    // dart, one of about 4.3: over, and the animal darted, in 0.1 s, and the
    // run to it (bRetrieveAnimal, fRun) begun as that play ended - so to a
    // loose animal too (bChaseAnimal, the same fRun; not measured)
    if (m.playsLeft > 0) {
      m.lastPlay = 0;
      float len = animSeconds(m, m.anim);
      const bool over = m.playsLeft == 1;
      if (m.animTime >= len || over) {
        if (over) {
          m.lastPlay = std::max(0.0f, len - m.animTime);
          m.lastAnim = m.anim;
          m.lastReverse = m.reverse;
        }
        m.animTime = std::max(0.0f, m.animTime - len);
        if (m.playsLeft > 1 && m.steps.empty())
          workSound(m, m.anim);
        if (--m.playsLeft > 0 && !m.steps.empty())
          startStep(m);
        if (m.playsLeft == 0) {
          m.steps.clear();
          m.reverse = false;
          // The work's done
          if (m.job == Job::Visit) {
            visitStep(m, map, fences);
            continue;
          }
          if (m.job == Job::Catch) {
            // The dart's in: asleep; now to crate it
            if (this->animals)
              this->animals->tranquilise(m.jobAnimal);
            m.phase = 1;
            m.dutyId = 10309;
            m.anim = "idle";
            catchStep(m, 0, map, fences);
            continue;
          }
          ZT_STEP("", "The work's done", {"job", kJobNames[std::clamp(static_cast<int>(m.job), 0, 9)]});
          if (m.job == Job::Fence) {
            // zoo.exe 0x59a51d (Job17_FixFence's atTarget 0x59a596): the
            // piece mended; with the type's cFixFenceModifier over 0 (the
            // maintenance training), the pieces either side of it along the
            // fence too (the tiles two directions round, 0x432236)
            fences.repair(m.jobEdge);
            if (t.fixFenceModifier > 0) {
              const Fences::Edge &e = m.jobEdge;
              for (int d : {-1, 1})
                fences.repair(e.alongX ? Fences::Edge{true, e.x + d, e.y} : Fences::Edge{false, e.x, e.y + d});
              ZT_STEP("0x59a51d", "Trained (cFixFenceModifier): the pieces either side mended too",
                      {"cFixFenceModifier", t.fixFenceModifier});
            }
          }
          else if (m.job == Job::Filter)
            fences.serviceFilter(m.jobFilter);
          else if (m.job == Job::Litter && this->items) {
            // The litter on its tile and the four beside it (all eight round
            // it with cCleanTrashRadius: zoo.exe 0x52d76a)
            if (const ZooItems::Item *it = this->items->item(m.jobItem)) {
              int lx = static_cast<int>(std::floor(it->x)), ly = static_cast<int>(std::floor(it->y));
              bool all = t.cleanTrashRadius > 0;
              for (int id : this->items->ofKind(ZooItems::Kind::Litter, -1)) {
                const ZooItems::Item *o = this->items->item(id);
                int dx = std::abs(static_cast<int>(std::floor(o->x)) - lx), dy = std::abs(static_cast<int>(std::floor(o->y)) - ly);
                if (id != m.jobItem && dx <= 1 && dy <= 1 && (all || dx + dy <= 1))
                  this->items->remove(id);
              }
            }
            this->items->remove(m.jobItem);
          }
          else if (m.job == Job::Dung && this->items) {
            if (const ZooItems::Item *it = this->items->item(m.jobItem))
              this->dungRecycled(it->x, it->y);
            this->items->remove(m.jobItem);
          } else if (m.job == Job::Trash && this->objects) {
            if (PlacedObjects::Object *can = this->objects->byId(m.jobItem)) {
              int cx = static_cast<int>(std::floor(can->x)), cy = static_cast<int>(std::floor(can->y));
              for (PlacedObjects::Object &o : this->objects->all())
                if (o.trashCan && static_cast<int>(std::floor(o.x)) == cx &&
                    static_cast<int>(std::floor(o.y)) == cy)
                  o.fill = 0;
            }
          }
          // Its work list entry freed (0x4a97e5, from Job8_Sweep 0x52d8fb,
          // Job10 0x59be4e, Job12 0x50e47f, Job17 0x59a626, Job27 0x595da7)
          if (t.kind == Kind::Maint)
            finishEntry(m);
          m.job = Job::None;
          m.anim = "idle";
          m.idleLeft = kNextTask;
          m.dutyId = t.kind == Kind::Maint ? kMaintMonitoring : kMonitoring;
        }
        // (the last play goes on this frame too)
        if (over && m.playsLeft == 0 && m.lastPlay > 0 && m.anim == "idle") {
          m.anim = m.lastAnim;
          m.reverse = m.lastReverse;
          m.animTime = std::max(0.0f, animSeconds(m, m.lastAnim) - m.lastPlay);
        }
      }
      continue;
    }
    // (the last play of the job before, seen to its end - as above)
    if (m.lastPlay > 0) {
      m.lastPlay -= seconds;
      if ((m.job == Job::Visit && (m.phase == 0 || m.phase == kAsNearAsItCan) && m.access < 0) || m.job == Job::Flee)
        m.lastPlay = 0;
      if (m.lastPlay > 0 && (m.pathAt < m.path.size() || m.job == Job::Catch)) {
        m.anim = m.lastAnim;
        m.reverse = m.lastReverse;
        m.animTime = std::max(0.0f, animSeconds(m, m.lastAnim) - m.lastPlay);
        continue;
      }
      if (m.lastPlay > 0 && m.idleLeft > seconds && m.path.empty()) {
        m.anim = m.lastAnim;
        m.reverse = m.lastReverse;
        m.animTime = std::max(0.0f, animSeconds(m, m.lastAnim) - m.lastPlay);
        m.idleLeft -= seconds;
        continue;
      }
    }
    // A tour guide: a look for followers every cCrowdCheck ticks (on the way
    // and while talking); the talk (speak, looped - see where it starts)
    if (m.job == Job::Tour) {
      if (crowdLook && (m.pathAt < m.path.size() || m.speaking))
        this->gatherFollowers(m);
      if (m.speaking) {
        m.speakLeft -= seconds;
        const char *talk = "speak";
        if (m.anim != talk) {
          m.anim = talk;
          m.animTime = 0;
        }
        if (m.speakLeft <= 0) {
          m.speaking = false;
          if (this->guests) this->guests->releaseTour(m.id);
          m.followers.clear();
          m.job = Job::None;
          m.anim = "idle";
          m.idleLeft = kNextTask;
          m.dutyId = kGuideMonitoring;
          m.dutyArg.clear();
          m.workCheck = 0;
        }
        continue;
      }
    }
    // After an escaped animal: running, checking how near it is
    if (m.job == Job::Catch) {
      catchStep(m, seconds, map, fences);
      if (m.job != Job::Catch || m.playsLeft > 0 || m.path.empty())
        continue;
    }
    // A can job with no destination (unit +0x234 0: loaded without one): it
    // picks a can itself (Job9_GoToTrashCan's whileGoing 0x4271a1 ->
    // maintPickTrashCan 0x61b146) and a route to its tile (0x422238); no
    // way, that tile on its invalid list (0x4a97ed) and one of its four
    // neighbours tried at random (0x4171a1), that one too; no can or no way,
    // the job's off (0x4801dd: no destination, +0x2a4 set, the job ended,
    // its entry let go)
    if (t.kind == Kind::Maint && m.job == Job::Trash && m.path.empty() && m.playsLeft == 0) {
      const int can = pickTrashCan(m, map, fences);
      const PlacedObjects::Object *o = can >= 0 && this->objects ? this->objects->byId(can) : nullptr;
      bool going = false;
      if (o) {
        const int cx = static_cast<int>(std::floor(o->x)), cy = static_cast<int>(std::floor(o->y));
        auto reach = [&](int tx, int ty) {
          return walkable(tx, ty, map, fences) && findPath(m, tx, ty, map, fences, tx + 0.5f, ty + 0.5f);
        };
        going = reach(cx, cy);
        if (!going) {
          m.invalid.push_back({cx, cy});
          const int d[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
          const auto &dd = d[std::uniform_int_distribution<int>(0, 3)(this->rng)];
          going = reach(cx + dd[0], cy + dd[1]);
          if (!going)
            m.invalid.push_back({cx + dd[0], cy + dd[1]});
        }
      }
      ZT_STEP("0x4271a1", going ? "A can job with no destination: it picks a can itself (0x61b146)"
                                : "A can job with no destination and no can to go to: the job's off",
              {"can", can});
      if (going) {
        m.jobItem = can;
        m.dutyId = kGoingToCan;
      } else {
        if (WorkEntry *w = m.workEntry >= 0 ? this->workEntry(m.workEntry) : nullptr)
          w->holder = -1;
        m.workEntry = -1;
        m.job = Job::None;
        m.jobItem = -1;
        m.anim = "idle";
        m.idleLeft = kNextTask;
        m.dutyId = kMaintMonitoring;
        m.workCheck = 0;
      }
      continue;
    }
    // Walking a path. Litter gone before it gets there (another worker swept
    // it): "Done with trash piles", the job ends (Job7_GoToTrashPile's
    // checkArrived, zoo.exe 0x52cef4, each tick: no trash left at its
    // target - 0x4a2408 "objectsothertrash"); dung the same way
    // (keeperDoneZoodoo 0x4a25df: no "objectsotherpoo" there, the job ends)
    if (m.pathAt < m.path.size() && (m.job == Job::Litter || m.job == Job::Dung) && this->items &&
        !this->items->item(m.jobItem)) {
      ZT_STEP(m.job == Job::Litter ? "0x52cef4" : "0x4a25df",
              m.job == Job::Litter ? "Done with trash piles: the litter's gone before it got there"
                                   : "The dung's gone before it got there: the job ends");
      m.path.clear();
      m.pathAt = 0;
      m.job = Job::None;
      m.jobItem = -1;
      m.anim = "idle";
      m.idleLeft = kNextTask;
      m.dutyId = kMaintMonitoring;
      m.workCheck = 0;
      continue;
    }
    if (m.pathAt < m.path.size()) {
      auto [tx, ty] = m.path[m.pathAt];
      float dx = tx - m.x, dy = ty - m.y, dist = std::hypot(dx, dy);
      // (running after an animal: cFastRate, by the same steps as
      // walking - zoo.exe 0x435c42)
      bool running = m.job == Job::Catch;
      // (a maintenance worker to urgent work, a flagged entry - a broken or
      // electrified fence, a broken filter: Job16_GoToFence 0x4a2170 and
      // Job26_GoToFilter 0x595bdb hand its +0xc to unitStartMoveSet 0x4a8cfb,
      // bRun with it set. measured: 2026-12-23, four fences broken, bRun to
      // each)
      if (m.job == Job::Fence || m.job == Job::Filter)
        if (const WorkEntry *w = m.workEntry >= 0 ? this->workEntry(m.workEntry) : nullptr)
          running = w->flagged;
      // (running from an animal: its bRunFromPredator's anim and rate)
      const bool fleeing = m.job == Job::Flee;
      float step = tilesPerSecond(m, fleeing, running) * seconds;
      const char *moving = fleeing ? t.fleeAnim.c_str() : running ? "run" : m.sweeping ? "subclean" : "walk";
      if (m.anim != moving) {
        m.anim = moving;
        m.animTime = 0;
      }
      if (!m.byTiles && dist > 0.0001f) {
        m.fx = dx / dist;
        m.fy = dy / dist;
      }
      if (m.pathAt < m.pathLayers.size())
        m.layer = m.pathLayers[m.pathAt];
      if (m.byTiles) {
        Pathfinder::walkTiles({m.x, m.y, m.fx, m.fy, m.lastWay, m.pathAt}, m.path, m.path.size(), step, 20, false);
      } else if (dist <= step) {
        m.x = tx;
        m.y = ty;
        m.pathAt++;
      } else {
        float nx = m.x + dx / dist * step, ny = m.y + dy / dist * step;
        // Stepping round anyone close in front (sideways, if there's room)
        if (this->index)
          for (const WorldIndex::Mover &o : this->index->near(m.x, m.y, 0.6f)) {
            if (o.id == m.id || o.kind != WorldIndex::Kind::Staff)
              continue;
            float ox = o.x - m.x, oy = o.y - m.y, od = std::hypot(ox, oy);
            if (od < 0.001f || (ox * dx + oy * dy) / (od * dist) < 0.3f)
              continue;
            // Their side of the line: go the other way
            float side = (dx * oy - dy * ox) > 0 ? -1.0f : 1.0f;
            float px = -dy / dist * side, py = dx / dist * side;
            float push = step * (0.6f - od) / 0.6f;
            float sx2 = nx + px * push, sy2 = ny + py * push;
            if (walkable(static_cast<int>(std::floor(sx2)), static_cast<int>(std::floor(sy2)), map,
                         fences, m.access)) {
              nx = sx2;
              ny = sy2;
            }
          }
        m.x = nx;
        m.y = ny;
      }
      if (m.pathAt >= m.path.size()) {
        m.path.clear();
        m.pathAt = 0;
        m.moveBoost = 1;
        if (m.job == Job::Flee) {
          // There: the task's over; still having seen it (+0x24c, till a
          // look finds none), off again
          m.job = Job::None;
          m.anim = "idle";
          m.idleLeft = kNextTask;
          // (else the chooser's task 1, the zoo routine: "Monitoring zoo")
          m.dutyId = t.kind == Kind::Guide ? kGuideMonitoring : t.kind == Kind::Maint ? kMaintMonitoring : kMonitoring;
          if (m.sawThreat)
            flee(m, map, fences);
        } else if (m.job == Job::Visit) {
          visitStep(m, map, fences);
        } else if (m.job == Job::Tour) {
          // There: with a group, the talk; without, the trip's over. The
          // original's arrival test for the walk is the unit's tile on its
          // target's (Task76 checkArrived 0x58cf00, ours: its path's end);
          // the talk is task 0x77 - begin 0x58ac9c starts the bSpeak set
          // (0x4a7e94 asks the unit to play it; the unit's tile is its target),
          // its atTarget 0x58d068 is the base's (slot 0x5c), and checkArrived
          // 0x58a85e ends it when the unit's set is no longer bSpeak (ours:
          // speakLeft, the set's measured length)
          if (m.followers.empty()) {
            m.job = Job::None;
            m.anim = "idle";
            m.idleLeft = kNextTask;
            m.dutyId = kGuideMonitoring;
            m.dutyArg.clear();
          } else {
            ZT_STEP("0x58ce7e", "There with a group: the talk (cTourGuideBonus)", {"followers", static_cast<int>(m.followers.size())},
                    {"cTourGuideBonus", t.tourBonus}, {"cInformGuestTime", t.informTime});
            m.speaking = true;
            // The talk, bSpeak (tour.ai: fPlaySet(bSpeak1), fPlaySet(bSpeak2),
            // each fPlayTime(speak / speak2, cInformGuestTime)): fPlayTime
            // queues whole plays of its animation until cInformGuestTime * 1000
            // ms is covered (zoo.exe 0x424e7f -> 0x424ee7); measured:
            // 2026-11-15, the original's guides stay in bSpeak (task 0x77)
            // 6.8-6.9 s a talk, 20 talks timed - speak (40 frames at 83 ms)
            // played twice, 6.64 s; speak2 never comes (speak + speak2 would be
            // 7.57 s at the least)
            {
              const float once = std::max(0.1f, animSeconds(m, "speak"));
              m.speakLeft = once * std::max(1.0f, std::ceil(t.informTime / once));
            }
            m.dutyId = kSpeaking;
            m.dutyArg.clear();
            // (facing the exhibit)
            if (const Fences::Exhibit *ex = fences.exhibit(m.visit)) {
              float cx = 0, cy = 0;
              for (auto [x, y] : ex->tiles) {
                cx += x + 0.5f;
                cy += y + 0.5f;
              }
              cx /= ex->tiles.size();
              cy /= ex->tiles.size();
              float d = std::hypot(cx - m.x, cy - m.y);
              if (d > 0.001f) {
                m.fx = (cx - m.x) / d;
                m.fy = (cy - m.y) / d;
              }
            }
            if (this->guests)
              this->guests->tourTalk(m.id, t.tourBonus);
          }
        } else if (m.job == Job::Dung) {
          // bBag: sweep twice, bagging it; a dinosaur's dung (dinopoo),
          // bBagDino: the vac twice, then idle (Job12_BagZoodoo's begin,
          // zoo.exe 0x50e211, by the pile's type against dinoPooType
          // 0x41044c)
          m.dutyId = kCleaningUp;
          const ZooItems::Item *pile = this->items ? this->items->item(m.jobItem) : nullptr;
          playSet(m, pile && ZooItems::dinoDung(*pile) ? "bbagdino" : "bbag", "sweep", 2);
        } else if (m.job == Job::Trash) {
          if (this->objects)
            if (PlacedObjects::Object *can = this->objects->byId(m.jobItem)) {
              float d = std::hypot(can->x - m.x, can->y - m.y);
              if (d > 0.001f) {
                m.fx = (can->x - m.x) / d;
                m.fy = (can->y - m.y) / d;
              }
            }
          m.dutyId = kEmptyingCan;
          playSet(m, "bempty", "empty", 2);
        } else if (m.job == Job::Litter) {
          // bSweep: sweep twice
          m.dutyId = kSweeping;
          playSet(m, "bsweep", "sweep", 2);
        } else if (m.job == Job::Fence || m.job == Job::Filter) {
          // Face the work, then fix it (bFix: fix twice)
          float wx, wy;
          if (m.job == Job::Fence) {
            wx = m.jobEdge.alongX ? m.jobEdge.x + 0.5f : static_cast<float>(m.jobEdge.x);
            wy = m.jobEdge.alongX ? static_cast<float>(m.jobEdge.y) : m.jobEdge.y + 0.5f;
          } else {
            const Fences::Filter *f = fences.filter(m.jobFilter);
            wx = f ? f->x + fences.filterType(f->file).footprintX * 0.5f : m.x;
            wy = f ? f->y + fences.filterType(f->file).footprintY * 0.5f : m.y;
          }
          float d = std::hypot(wx - m.x, wy - m.y);
          if (d > 0.001f) {
            m.fx = (wx - m.x) / d;
            m.fy = (wy - m.y) / d;
          }
          m.dutyId = m.job == Job::Fence ? kFixing : kServicing;
          playSet(m, "bfix", "fix", 2);
        } else {
          m.anim = "idle";
          m.animTime = 0;
          if (idleOriginal(m) && m.job == Job::None) {
            // (the original's rhythm, after a walk: see idleOriginal)
            m.idleLeft = 0;
            m.walksLeft = 0;
          } else if (m.walksLeft <= 0)
            m.idleLeft = kIdleSeconds;
          // ours: a walk about (walkAbout) over, only the exhibit it ends in
          // stays open to it, so it can walk out of that one again
          if (m.job == Job::None && m.access >= 0) {
            const int at = fences.exhibitAt(static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y)));
            const Fences::Exhibit *e = fences.exhibit(at);
            m.access = e && !e->tank ? at : -1;
          }
        }
      }
      continue;
    }
    // Standing
    if (m.idleLeft > 0) {
      m.idleLeft -= seconds;
      if (m.anim != "idle") {
        m.anim = "idle";
        m.animTime = 0;
      }
      continue;
    }
    if (idleOriginal(m)) {
      idleStep(m, map, fences);
      continue;
    }
    // Time to look for work (every few seconds), else walk about
    if (m.workCheck <= 0) {
      m.workCheck = 3.0f;
      bool found = findWork(m, map, fences);
      ZT_STEP("", "Looks for work (every 3 s)", {"found", found ? kJobNames[std::clamp(static_cast<int>(m.job), 0, 9)] : "nothing: wanders"},
              {"duty", this->rm ? dutyText(m) : std::string()});
      if (found)
        continue;
    }
    if (m.walksLeft <= 0)
      m.walksLeft = t.kind == Kind::Keeper || t.kind == Kind::Scientist ? 5 : 3;
    m.walksLeft--;
    wander(m, map, fences);
  }
}

// ----------------------------------------------------------------------------
// Drawing
// ----------------------------------------------------------------------------
// ours: the view direction it faces on screen
CompassDirection Staff::facing(const WorldRenderer &view, const Member &m) const {
  float x0, y0, x1, y1, d;
  view.worldToScreenF(m.x, m.y, 0, x0, y0, d);
  view.worldToScreenF(m.x + m.fx, m.y + m.fy, 0, x1, y1, d);
  float angle = std::atan2(x1 - x0, -(y1 - y0));
  int octant = static_cast<int>(std::lround(angle / (3.14159265f / 4.0f)));
  octant = (octant % 8 + 8) % 8;
  static const CompassDirection dirs[8] = {
      CompassDirection::N, CompassDirection::NE, CompassDirection::E, CompassDirection::SE,
      CompassDirection::S, CompassDirection::SW, CompassDirection::W, CompassDirection::NW};
  return dirs[octant];
}

// ours: the DRT base's art (used while its helicopter's out)
Animation *Staff::baseArt(const Member &m) const {
  const auto &t = this->typeList[m.type];
  const bool onPad = m.heliStage == HeliStage::Parked || m.heliStage == HeliStage::SpinUp || m.heliStage == HeliStage::SpinDown;
  return onPad && t.baseUsed ? t.baseUsed : t.base;
}

// ours: drawing and optional lighting share native playback, including the
// reversed spin-down and one-shot spin-up/tranquillizer sequences.
int Staff::baseFrame(const Member &m,Animation *a)const {
  if(!a)a=baseArt(m);return a?int(std::fmod(m.baseAnimTime*1000/std::max(1u,a->frameTimeMs()),std::max(1,a->frameCount()))):0;
}
// ours: the helicopter's frame
int Staff::helicopterFrame(const Member &m,Animation *a)const {
  if(!a)return 0;int f=int(m.animTime*1000/std::max(1u,a->frameTimeMs()));
  if(m.heliStage==HeliStage::SpinUp || m.heliStage==HeliStage::SpinDown || (m.heliStage==HeliStage::Fire&&m.anim=="fire"))f=std::min(f,std::max(0,a->frameCount()-1));
  if(m.heliStage==HeliStage::SpinDown)f=std::max(0,a->frameCount()-1-f);return f;
}
void Staff::collect(const WorldRenderer &view, const WorldMap &map,
                    std::vector<Fences::Drawable> &all,
                    std::vector<Fences::Drawable> *raised) const {
  std::vector<Fences::Drawable> &out = all;
  for (const Member &m : this->list) {
    const Type &t = this->typeList[m.type];
    // In a tank's water: drawn with the tank (drawInTank), not here
    // A standing show specialist is collected with the platform itself.
    if(m.showTank>=0 && m.phase==2 && !m.climbing)continue;
    // (one held where it can't go is drawn over everything: Fences::heldOver -
    // cFootprintX/Y 1 in every staff .ai, 2 the helicopter's own)
    const bool over = m.id == this->carried && t.kind != Kind::Helicopter && Fences::heldOver(this->carriedFit, 1, 1);
    bool withTank = !over && m.tank >= 0 && (m.water >= 2 || (m.climbing && m.climbInside));
    if (this->onlyTank != -2 ? (!withTank || m.tank != this->onlyTank) : withTank)
      continue;
    if (t.kind == Kind::Helicopter) {
      const float g = groundAt(map, m.x, m.y);
      float bx, by, bdepth;
      view.worldToScreenF(m.x, m.y, g, bx, by, bdepth);
      const bool red = std::find(this->inTheWay.begin(), this->inTheWay.end(), m.id) != this->inTheWay.end();
      const bool lit = red || m.id == this->hovered;
      const SDL_Color tint = red ? Animation::kRefused : Animation::kPointedAt;
      // (its facing as a world direction, then the screen side it shows -
      // as PlacedObjects; 0, north, as before it could turn)
      const float baseAngle = m.baseFacing * 3.14159265f / 4.0f;
      const auto baseSide = view.screenSide(std::sin(baseAngle), -std::cos(baseAngle));
      const auto [baseW, baseH] = baseFoot(m.type, m.baseFacing);
      float baseFrontDepth = bdepth;
      Animation *base = baseArt(m);
      if (base) {
        // Exactly as a large building: each screen strip sorts at the front
        // of its fixed world footprint, rather than floating over its neighbours.
        float xs[4], ds[4], ignored;
        const float hx = baseW * 0.5f, hy = baseH * 0.5f;
        const float px[4] = {m.x-hx,m.x+hx,m.x+hx,m.x-hx};
        const float py[4] = {m.y-hy,m.y-hy,m.y+hy,m.y+hy};
        int left=0,right=0,front=0;
        for(int k=0;k<4;k++) {
          view.worldToScreenF(px[k],py[k],g,xs[k],ignored,ds[k]);
          if(xs[k]<xs[left])left=k;if(xs[k]>xs[right])right=k;if(ds[k]>ds[front])front=k;
        }
        baseFrontDepth = ds[front];
        auto edgeDepth=[&](float x) {
          const int end=x<=xs[front]?left:right;
          const float width=xs[front]-xs[end];
          return std::abs(width)>0.001f?ds[end]+(x-xs[end])/width*(ds[front]-ds[end]):ds[front];
        };
        const float step=std::max(4.0f,view.getTileWidth()/4.0f);
        const int count=std::max(1,static_cast<int>(std::ceil((xs[right]-xs[left])/step)));
        for(int k=0;k<count;k++) {
          const float a=xs[left]+k*step,b=std::min(xs[right],a+step);
          Fences::Drawable strip{edgeDepth((a+b)*0.5f)-0.02f,bx,by,base,baseSide,tint,lit};
          strip.frame=baseFrame(m);strip.clip=true;strip.clipX0=k?a:-1e9f;strip.clipX1=k==count-1?1e9f:b;
          out.push_back(strip);
        }
      }
      if (Animation *heli = this->art(m, m.anim)) {
        const bool parked = m.heliStage == HeliStage::Parked;
        const auto pad = baseTurn(m.baseFacing, t.padX, t.padY);
        const float x = parked ? m.x+pad.first : m.heliX;
        const float y = parked ? m.y+pad.second : m.heliY;
        const float z = parked ? g+t.padZ : m.heliZ;
        float hx, hy, hdepth;
        view.worldToScreenF(x, y, z, hx, hy, hdepth);
        const float padAngle = padFacingOf(m)*3.14159265f/4;
        auto side = parked ? view.screenSide(std::sin(padAngle),-std::cos(padAngle)) : facing(view,m);
        // An aircraft on/above its roof must sort over every base strip.
        if (std::abs(x-m.x) <= baseW*0.5f && std::abs(y-m.y) <= baseH*0.5f && z >= g+t.padZ-0.01f)
          hdepth = std::max(hdepth, baseFrontDepth);
        Fences::Drawable d{hdepth+0.02f,hx,hy,heli,side,tint,lit};
        int frame=helicopterFrame(m,heli);
        d.frame=frame;out.push_back(d);
        // (over the base, the building picked, by its own footprint: zoo.exe
        // drawSelectArrow 0x4ed85d. measured 2026-12-31, the Lab's Play
        // original: the large arrow, over the base with its helicopter away)
        if(m.id==selected && selectArrow) {
          float ax=bx,ay=by;Animation *arrow=selectArrow.over(base?base:heli,base?baseSide:side,base?baseFrame(m):frame,
                                                              {t.footX*2,t.footY*2},ax,ay);
          out.push_back({hdepth+0.03f,ax,ay,arrow,CompassDirection::N,tint,false});
        }
      }
      continue;
    }
    Animation *a = this->art(m, m.anim);
    if (!a)
      continue;
    float ms = a->frameTimeMs() ? static_cast<float>(a->frameTimeMs()) : 100.0f;
    int frame = static_cast<int>(m.animTime * 1000.0f / ms);
    // (a climb plays once; climbing down, backwards - fFlyReverse 0x49a147:
    // fFly 0x499886 with its reverse flag 1)
    if (m.climbing) {
      int count = std::max(1, a->frameCount());
      frame = std::min(frame, count - 1);
      if (m.climbDown)
        frame = count - 1 - frame;
    } else if (m.reverse && (m.playsLeft > 0 || m.lastPlay > 0)) {
      // (fPlayReverse: the animation backwards)
      int count = std::max(1, a->frameCount());
      frame = count - 1 - std::min(frame, count - 1);
    }
    // At a tank's surface: the part under the water ("under" and its art's
    // name: undersurfidle, undersurfswim, undersurfpoo) drawn under it, the
    // rest on the surface pass; without one, all of it under
    if (this->onlyTank != -2 && m.id == this->carried) {
      if (!this->onlySurface) // (held over the water: all of it above)
        continue;
    } else if (this->onlyTank != -2) {
      Animation *under = nullptr;
      if (m.water == 2 && !m.climbing) {
        int sex = m.female && t.sexes[1] ? 1 : 0;
        auto it = t.anims[sex].find(inWater(m, m.anim));
        if (it != t.anims[sex].end()) {
          std::string key = "under" + it->second.substr(it->second.find_last_of("/\\") + 1);
          if (t.anims[sex].count(key))
            under = this->art(m, key);
        }
      }
      // (climbing the inside of the wall: over the water while above it -
      // down from the rim, up to it - under it below)
      bool above = false;
      if (m.climbing && this->tankDepth) {
        const float surface = groundAt(map, m.inX, m.inY) + this->tankDepth(m.tank);
        above = heightOf(m, map) > surface + 0.05f;
      }
      if (m.climbing) {
        if (above != this->onlySurface)
          continue;
      } else {
        if (this->onlySurface && !under)
          continue;
        if (under && !this->onlySurface)
          a = under;
      }
    }
    float sx, sy, depth, gsx, gsy;
    float z = heightOf(m, map);
    view.worldToScreenF(m.x, m.y, z, sx, sy, depth);
    // On a deck: just after the deck it stands on (sorted by its tile's
    // front corner)
    if (m.layer == 1) {
      int tx = static_cast<int>(std::floor(m.x)), ty = static_cast<int>(std::floor(m.y));
      view.worldToScreenF(tx + 0.5f, ty + 0.5f, 0.0f, gsx, gsy, depth);
      depth += 0.62f;
    }
    bool lit = m.id == this->hovered;
    Fences::Drawable d{depth, sx, sy, a, facing(view, m), Animation::kPointedAt, lit};
    if (std::find(this->inTheWay.begin(), this->inTheWay.end(), m.id) != this->inTheWay.end())
      d.tint = Animation::kRefused, d.tinted = true;
    // Held (Pick Up): green where it can go, as an animal's or a guest's
    // likeness. measured 12-27, the Lab's Play original: a zookeeper
    if (m.id == this->carried) {
      d.tint = this->carriedFit ? Animation::kFits : Animation::kRefused;
      d.tinted = true;
      // (standing, whatever it was at: zoo.exe infoPickUp 0x46ab75 at 0x46ae40)
      if (Animation *stand = this->art(m, "idle", true))
        d.art = stand;
      frame = d.art->frameAfter(this->heldMs);
      d.over = over;
    }
    d.frame = frame;
    d.onGround = this->onlyTank == -2 && m.layer != 1 && !m.climbing && m.id != this->carried;
    d.gx = m.x, d.gy = m.y, d.gz = groundAt(map, m.x, m.y);
    if (m.layer == 1 && raised && !over)
      raised->push_back(d);
    else
      out.push_back(d);
    // The selected one: the arrow over its head (none over one held: Pick Up
    // lets the selection go first, zoo.exe infoPickUp 0x46ab75 -> 0x4b2322(0, 1))
    if (m.id == this->selected && m.id != this->carried && this->selectArrow) {
      // (keeper.ai, maint.ai, tour.ai, scient.ai, trainer.ai: cFootprintX/Y 1)
      float ax = sx, ay = sy;
      Animation *arrow = this->selectArrow.over(a, d.side, frame, {1, 1}, ax, ay);
      out.push_back({depth + 0.0001f, ax, ay, arrow, CompassDirection::N, SDL_Color{255, 255, 255, 255}, false});
    }
  }
  // The one being hired: its likeness at the cursor, green where it can go
  const bool over = this->previewType >= 0 &&
                    Fences::heldOver(this->previewFit == Fences::Fit::Ok,
                                     this->typeList[this->previewType].kind == Kind::Helicopter ? this->typeList[this->previewType].footX * 2 : 1,
                                     this->typeList[this->previewType].kind == Kind::Helicopter ? this->typeList[this->previewType].footY * 2 : 1);
  if (this->previewType >= 0 && (this->previewTank < 0 || over ? this->onlyTank == -2
                                                       : this->onlyTank == this->previewTank && this->onlySurface)) {
    const Type &pt = this->typeList[this->previewType];
    Animation *ghost = pt.kind == Kind::Helicopter && pt.base ? pt.base : this->preview(this->previewType);
    if (Animation *a = ghost) {
      float sx, sy, depth;
      const float z = this->previewTank >= 0 && this->tankDepth ? this->tankDepth(this->previewTank) : 0.0f;
      view.worldToScreenF(this->previewX, this->previewY,
                          groundAt(map, this->previewX, this->previewY) + z, sx, sy, depth);
      SDL_Color tint = this->previewFit == Fences::Fit::Ok && !this->previewPoor ? Animation::kFits
                                                           : Animation::kRefused;
      const float angle = this->previewFacing * 3.14159265f / 4.0f;
      const auto side = pt.kind == Kind::Helicopter ? view.screenSide(std::sin(angle), -std::cos(angle)) : CompassDirection::SE;
      out.push_back({depth, sx, sy, a, side, tint, true, a->frameAfter(this->heldMs)});
      out.back().over = over;
    }
  }
}

void Staff::drawInTank(SDL_Renderer *renderer, const WorldRenderer &view, const WorldMap &map, int tank,
                       bool surface) {
  std::vector<Fences::Drawable> out;
  this->onlyTank = tank;
  this->onlySurface = surface;
  this->collect(view, map, out);
  this->onlyTank = -2;
  this->onlySurface = false;
  std::stable_sort(out.begin(), out.end(),
                   [](const Fences::Drawable &a, const Fences::Drawable &b) { return a.depth < b.depth; });
  for (Fences::Drawable &d : out)
    if (d.art)
      d.art->drawAnchored(renderer, d.sx, d.sy, d.side, d.tinted ? &d.tint : nullptr, d.frame);
}

// ours: which one is drawn at a screen point
int Staff::pick(float px, float py, const WorldRenderer &view, const WorldMap &map) const {
  int found = -1;
  float best = 1e9f;
  for (const Member &m : this->list) {
    float sx, sy, depth;
    view.worldToScreenF(m.x, m.y, heightOf(m, map), sx, sy, depth);
    // A figure about 12 wide and 30 tall standing at its anchor; a DRT
    // base its pad
    bool heli = this->typeList[m.type].kind == Kind::Helicopter;
    if (heli) {
      const auto &t = this->typeList[m.type];
      float left, top, right, bottom;
      bool hit = t.base && t.base->anchoredBounds(sx, sy, view.screenSide(0,-1), left, top, right, bottom) &&
                 px>=left && px<=right && py>=top && py<=bottom;
      if (m.heliStage != HeliStage::Parked) {
        float hx, hy, hd; view.worldToScreenF(m.heliX,m.heliY,m.heliZ,hx,hy,hd);
        Animation *a = art(m,m.anim);
        const bool aircraftHit = a && a->anchoredBounds(hx,hy,facing(view,m),left,top,right,bottom) &&
                                 px>=left && px<=right && py>=top && py<=bottom;
        if (aircraftHit) { hit=true; sx=hx; sy=hy; }
      }
      if (hit) { float d=std::abs(px-sx)+std::abs(py-sy); if(d<best){best=d;found=m.id;} }
      continue;
    }
    float hw = heli ? 90.0f : 9.0f, top = heli ? 90.0f : 32.0f, bottom = heli ? 40.0f : 4.0f;
    if (px < sx - hw || px > sx + hw || py < sy - top || py > sy + bottom)
      continue;
    float d = std::fabs(px - sx) + std::fabs(py - (sy - 14));
    if (d < best) {
      best = d;
      found = m.id;
    }
  }
  return found;
}
