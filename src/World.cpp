#include "World.hpp"
#include "Celebrations.hpp"
#include "SaveGame.hpp"
#include "EngineScripts.hpp"
#include "LabTrace.hpp"
#include "ItemCatalog.hpp"
#include "IniReader.hpp"
#include "Utils.hpp"
#include "Sound.hpp"
#include "Features.hpp"
#include "RenderSettings.hpp"
#include "ArtScaler.hpp"
#include "GpuFsr.hpp"
#include "HdArt.hpp"
#include "ShaderMods.hpp"
#include "MemoryManager.hpp"
#include "MemoryTracker.hpp"
#include "OriginalConstants.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <set>
#include <vector>
#include "SpriteDatabase.hpp"
#include <sstream>

// F9 in Play records complete visible frames, including the normal HUD and present.
namespace FrameProfile {
bool active=false;Uint64 frameStart=0;
std::vector<double> frames;std::map<std::string,double> totals;
int cameraSamples=0,cameraMoves=0,lastCameraX=0,lastCameraY=0,pausedFrames=0,slowLogged=0;
double cameraTravel=0;Uint64 phaseStart=0;std::map<std::string,double> frameCosts;
void record(const char *name,double elapsed){if(active){totals[name]+=elapsed;frameCosts[name]+=elapsed;}}
void phase(const char *name){if(active && frameStart){Uint64 now=SDL_GetPerformanceCounter();record(name,1000.0*(now-phaseStart)/SDL_GetPerformanceFrequency());phaseStart=now;}}
void camera(int x,int y,bool paused) {
  if(!active || !frameStart)return;
  if(cameraSamples && (x!=lastCameraX || y!=lastCameraY)) {
    ++cameraMoves;cameraTravel+=std::hypot(double(x-lastCameraX),double(y-lastCameraY));
  }
  ++cameraSamples;pausedFrames+=paused;lastCameraX=x;lastCameraY=y;
}
double ms(Uint64 start){return 1000.0*(SDL_GetPerformanceCounter()-start)/SDL_GetPerformanceFrequency();}
void start(){active=true;frameStart=0;frames.clear();totals.clear();cameraSamples=cameraMoves=pausedFrames=slowLogged=0;cameraTravel=0;SDL_Log("[FrameProfile] recording 240 visible frames");}
void begin(){phaseStart=frameStart=active?SDL_GetPerformanceCounter():0;if(active)frameCosts.clear();}
struct Scope {
  const char *name;Uint64 start;
  explicit Scope(const char *n):name(n),start(active?SDL_GetPerformanceCounter():0){}
  ~Scope(){if(start && active)record(name,ms(start));}
};
void end(){
  if(!active || !frameStart)return;
  const double elapsed=ms(frameStart);
  // (ZT_FRAME_PROFILE_FRAMES: how many frames, and slow ones logged, for a long look)
  static const int span=std::getenv("ZT_FRAME_PROFILE_FRAMES")?std::max(240,std::atoi(std::getenv("ZT_FRAME_PROFILE_FRAMES"))):240;
  if(elapsed>33.333 && slowLogged++<(span>240?span:8)){std::ostringstream row;row<<"slow="<<elapsed<<"ms";for(const auto &[name,value]:frameCosts)if(value>0.2)row<<" "<<name<<"="<<value<<"ms";SDL_Log("[FrameProfile] %s",row.str().c_str());}
  frames.push_back(elapsed);
  if(frames.size()<size_t(span))return;
  active=false;std::sort(frames.begin(),frames.end());
  double total=0;for(double value:frames)total+=value;
  SDL_Log("[FrameProfile] frames=%zu mean=%.3fms median=%.3fms p95=%.3fms p99=%.3fms observed=%.1ffps",
    frames.size(),total/frames.size(),(frames[frames.size()/2-1]+frames[frames.size()/2])*0.5,frames[frames.size()*95/100],frames[frames.size()*99/100],1000.0*frames.size()/total);
  SDL_Log("[FrameProfile] max=%.3fms over33ms=%zu over50ms=%zu cameraSamples=%d movedFrames=%d cameraTravel=%.1fpx pausedFrames=%d",
    frames.back(),std::count_if(frames.begin(),frames.end(),[](double t){return t>33.333;}),
    std::count_if(frames.begin(),frames.end(),[](double t){return t>50;}),cameraSamples,cameraMoves,cameraTravel,pausedFrames);
  for(const auto &[name,value]:totals)SDL_Log("[FrameProfile] %s mean=%.3fms",name.c_str(),value/frames.size());
}
}

// ============================================================================
// WORLD IMPLEMENTATION - Coordinator
// ============================================================================
// Coordinates all subsystems following original ZT1 architecture
// Each subsystem has clear separation of concerns
// ============================================================================

void beginTankAnimalFrame(bool active);

// Global zoom level (used by InputManager)
float g_ZoomLevel = 1.0f;

int World::keyTimer = 0;
bool World::showDebugInfo = false;

World::World(ResourceManager *resourceManager)
    : resourceManager(resourceManager) {
  ZT_MEMORY_CONTEXT(MemoryOwner::World);

  shows.init(this, resourceManager);

  // Initialize sprite systems
  SpriteDatabase::get().init(resourceManager);
  SpriteDatabase::get().loadDefinitions();

  SpriteManager::get().init(resourceManager);
  Animation::setFrameFreedHook(this, [this](SDL_Surface *s) { this->lighting.forgetSurface(s); });

  SDL_Log("[World] World systems initialized");
}

// (its looping sounds stopped: another zoo loaded from a zoo kept the old
// one's ambience and buildings' loops playing; the original's world
// destructor is worldDtor 0x57cefb)
World::~World() {
  Animation::setFrameFreedHook(this, {});
  Sound::get().stop(this->ambienceChannel);
  for (const auto &[i, c] : this->buildingLoops)
    Sound::get().stop(c);
  for (const auto &[i, c] : this->filterLoops)
    Sound::get().stop(c.first);
}

bool World::loadScenario(const std::string &path) { return loadFreeform(path); }

bool World::loadBlank(int w, int h) {
  if (w < 16 || h < 16 || w > 512 || h > 512)
    return false;
  this->blankW = w;
  this->blankH = h;
  bool ok = this->loadFreeform("");
  this->blankW = this->blankH = 0;
  return ok;
}

// An entrance's piece put on the zoo wall (the Lab's map editor): the wall's
// pieces across its footprint, in the way people walk through it, taken
// away - the gap the game's own maps leave where their entrance stands (the
// Basic Grass map's gate, facing west: no wall along x = 11 at y 41 to 43)
void World::openEntrance(const PlacedObjects::Object &o) {
  auto [fx, fy] = this->footprintOf(PlacedObjects::fileOf(o));
  fx = (fx + 1) / 2;
  fy = (fy + 1) / 2;
  const bool eastWest = (o.facing & 6) == 2 || (o.facing & 6) == 6;
  if (eastWest)
    std::swap(fx, fy);
  int x0 = static_cast<int>(std::floor(o.x - fx / 2.0f)), y0 = static_cast<int>(std::floor(o.y - fy / 2.0f));
  int x1 = x0 + std::max(1, fx), y1 = y0 + std::max(1, fy); // (one past the last)
  std::vector<Fences::Edge> open;
  for (const auto &[e, p] : this->fences.pieces()) {
    if (!this->fences.types()[static_cast<size_t>(p.type)].zooWall)
      continue;
    // (walked through east-west: the wall's north-south pieces, at the
    // footprint's sides and between its tiles; the other way round else)
    if (eastWest ? (!e.alongX && e.x >= x0 && e.x <= x1 && e.y >= y0 && e.y < y1)
                 : (e.alongX && e.y >= y0 && e.y <= y1 && e.x >= x0 && e.x < x1))
      open.push_back(e);
  }
  for (const Fences::Edge &e : open)
    this->fences.remove(e, this->worldMap);
  this->refindInside();
}

void World::refindInside() {
  std::vector<Fences::GateSpot> gates;
  for (const PlacedObjects::Object &o : this->placedObjects.objects())
    if (!o.fence && o.className == "building" && this->fences.isZooGate(o.typeName)) {
      Fences::GateSpot g;
      g.type = o.typeName;
      g.x = o.x;
      g.y = o.y;
      g.facing = static_cast<uint32_t>(o.facing);
      gates.push_back(g);
    }
  this->fences.findInside(gates);
  this->reindex();
}

std::string World::modRequiredReason(const std::string &mod) const {
  if (!resourceManager) return "";
  for (const auto &file : loadedMapResources)
    if (!file.empty() && resourceManager->modOf(file) == mod)
      return "Required by the current map. Leave this zoo before switching this pack off.";
  std::set<std::string> checked;
  auto unique = [&](const std::string &file, const std::string &what) -> std::string {
    if (!checked.insert(file).second) return "";
    if (!file.empty() && resourceManager->modOf(file) == mod && !resourceManager->availableWithout(file, mod))
      return "Required by " + what + " in this zoo. Remove that custom content first.";
    return "";
  };
  std::string reason;
  for (const auto &animal : animals.members()) if (animal.type >= 0 && animal.type < static_cast<int>(animals.types().size()))
    if (!(reason = unique(animals.types()[animal.type].file, animal.name)).empty()) return reason;
  for (const auto &member : staff.members()) if (member.type >= 0 && member.type < static_cast<int>(staff.types().size()))
    if (!(reason = unique(staff.types()[member.type].file, member.name)).empty()) return reason;
  for (const auto &object : placedObjects.objects())
    if (!(reason = unique(PlacedObjects::fileOf(object), "a custom object")).empty()) return reason;
  for (const auto &filter : fences.filters())
    if (!(reason = unique(filter.file, "a custom filter")).empty()) return reason;
  for (const auto &food : items.items()) if (food.kind == ZooItems::Kind::Food)
    if (!(reason = unique(ZooItems::foodFile(food.food), "custom animal food")).empty()) return reason;
  for (const auto &[edge, piece] : fences.pieces()) if (piece.type >= 0 && piece.type < static_cast<int>(fences.types().size()))
    if (!(reason = unique(fences.types()[piece.type].file, "custom fencing")).empty()) return reason;
  std::set<int> paths;
  for (int y = 0; y < worldMap.getHeight(); y++) for (int x = 0; x < worldMap.getWidth(); x++) {
    const int type = worldMap.getPathType(x, y);
    if (type >= 0) paths.insert(type);
  }
  for (int type : paths) if (type < static_cast<int>(worldMap.getPathTypes().size()))
    if (!(reason = unique("paths/" + worldMap.getPathTypes()[type] + ".ai", "a custom path")).empty()) return reason;
  for (const auto &[position, deck] : walkways.all())
    if (!(reason = unique("paths/" + deck.type + ".ai", "a custom walkway")).empty()) return reason;
  return "";
}

bool World::loadFreeform(const std::string &path) {
  SDL_Log("[World] ========================================");
  SDL_Log("[World] Loading map: %s", path.empty() ? "(a blank map)" : path.c_str());
  SDL_Log("[World] ========================================");
  int blankW = this->blankW, blankH = this->blankH;
  // Cached preview artwork belongs to the map's object cache.
  this->objectPreview={};
  this->objectTool.clear();
  this->objectGhost=false;

  // Resolve path: a .scn names its map in [start] savegame=, e.g.
  // freeform/ff01.scn -> maps/default.zoo
  std::string actualPath = path;
  // (a map made in the ZT1 Lab: a design put over the map it names - [start]
  // design=, a mod's; the "custommaps" switch)
  std::string design;
  if (actualPath.find(".scn") != std::string::npos) {
    std::string savegame;
    if (IniReader *scn = resourceManager->getIniReader(path)) {
      savegame = scn->get("start", "savegame");
      if (Features::customMaps) {
        design = scn->get("start", "design");
        // (a map made from nothing in the Lab's map editor: a blank map of
        // its size, "w h", its design over that - no .zoo under it)
        std::string blank = scn->get("start", "blank");
        if (!design.empty() && !blank.empty() && std::sscanf(blank.c_str(), "%d %d", &blankW, &blankH) != 2)
          blankW = blankH = 0;
      }
      delete scn;
    }
    this->startAmbience(path);
    // (its flyers: [ambients] id = cNameID, zoo.exe applyStartSettings
    // 0x58ed1f -> 0x59148e)
    ambientIds.clear();
    if (IniReader *scn = resourceManager->getIniReader(path)) {
      for (const std::string &id : scn->getList("ambients", "id"))
        if (std::atoi(id.c_str()) > 0)
          ambientIds.push_back(std::atoi(id.c_str()));
      delete scn;
    }
    if (!savegame.empty()) {
      actualPath = savegame;
    } else {
      // Fallback: same stem under maps/
      actualPath = actualPath.substr(0, actualPath.find(".scn")) + ".zoo";
      if (actualPath.find("freeform/") != std::string::npos) {
        actualPath.replace(actualPath.find("freeform/"), 9, "maps/");
      }
    }
  }
  SDL_Log("[World] Resolved path: %s", actualPath.c_str());

  // Load map file
  auto readZoo = [&]() -> bool {
  int size = 0;
  void *raw_data = resourceManager->getFileContent(actualPath, &size);
  // (a file of its own, not one of the game's - an original saved zoo picked
  // in Load Game - read from the disk)
  if (!raw_data) {
    if (FILE *fp = std::fopen(actualPath.c_str(), "rb")) {
      std::fseek(fp, 0, SEEK_END);
      long n = std::ftell(fp);
      std::fseek(fp, 0, SEEK_SET);
      if (n > 0 && (raw_data = std::calloc(1, static_cast<size_t>(n) + 1)) != nullptr) {
        if (std::fread(raw_data, 1, static_cast<size_t>(n), fp) == static_cast<size_t>(n)) {
          size = static_cast<int>(n);
        } else {
          std::free(raw_data);
          raw_data = nullptr;
        }
      }
      std::fclose(fp);
    }
  }

  if (!raw_data) {
    SDL_Log("[World] ERROR: Failed to load file!");
    return false;
  }

  SDL_Log("[World] File loaded: %d bytes", size);
  AssetBuffer buffer =
      MemoryManager::get().wrap(raw_data, static_cast<size_t>(size));

  // Parse .zoo file
  if (!zooReader.load(buffer)) {
    SDL_Log("[World] ERROR: ZooReader failed to parse!");
    return false;
  }

  // Load map data into WorldMap
  if (!worldMap.loadFromZooReader(zooReader)) {
    SDL_Log("[World] ERROR: WorldMap failed to load!");
    return false;
  }
  return true;
  };
  if (blankW > 0 && blankH > 0) {
    zooReader = ZooReader();
    worldMap.makeBlank(blankW, blankH, 0);
  } else if (!readZoo()) {
    return false;
  }

  loadedMapResources = {path, actualPath, design};
  // Load entities
  entityManager.loadFromZooReader(zooReader);
  placedObjects.load(zooReader, resourceManager);
  ambient.load(resourceManager);
  ambient.clear();
  // The map's world clock carries on (worldLoad 0x452e13 reads it from the
  // map's .zoo). measured 2026-11-18: a new freeform game on Basic Grass
  // (maps/default.zoo, its clock 100.444 s) had the world at +0x204 110 s
  // a few seconds after Play - kept, not started again at 0 - so its flyers
  // come as soon as the clock passes their cFrequency
  if (zooReader.getWorldClock() >= 0)
    ambient.setWorldClock(zooReader.getWorldClock());
  ambient.setAllowed(actualPath == path ? std::vector<int>{} : ambientIds);
  staff.loadTypes(resourceManager);
  staff.viewingAreas().setObjects(&placedObjects);
  staff.clear();
  items.load(resourceManager);
  items.clear();
  staff.setItems(&items);
  staff.setIndex(&index);
  staff.setWalkways(&walkways);
  animals.loadTypes(resourceManager);
  shows.clear();
  animals.clear();
  animals.setItems(&items);
  animals.setIndex(&index);
  animals.setObjects(&placedObjects);
  staff.setAnimals(&animals);
  guests.load(resourceManager);
  guests.clear();
  // ours: and its entrance found again, on the new map's first update (as a
  // saved zoo's is: SaveGame). Kept, the zoo before's stood: a second map
  // started in a session had guests come in where the first map's gate was
  guests.setEntrance(-1, -1);
  guests.setWorld(&worldMap, &fences, &animals, &index);
  guests.setObjects(&placedObjects, &items);
  // (zoo.exe 0x4f6e3c, a guest made at the gate, ends with 0x4f7ebe: the
  // special days' flyers)
  guests.onArrive = [this]() {
    this->ambient.bearsTogether = this->animals.bearsSeen();
    this->ambient.guestArrived(this->worldMap);
  };
  // (zoo.exe typesSetAvailable 0x591325: every type of that cNameID)
  ambient.setTypeAvailable = [](int nameId, bool on) {
    if (const CatalogItem *item = ItemCatalog::get().findName(nameId))
      ItemCatalog::get().setAvailable(*item, on);
  };
  staff.setGuests(&guests);
  staff.setShows(&shows);
  animals.findPrey = [this](float x, float y, float r) { return this->guests.nearestPrey(x, y, r); };
  animals.preyAt = [this](int g, float &x, float &y) { return this->guests.preyPosition(g, x, y); };
  animals.findStaffPrey = [this](const std::set<int> &names, float x, float y, float r) {
    return this->staff.nearestPrey(names, x, y, r, this->fences);
  };
  animals.staffAt = [this](int id, float &x, float &y, std::string *name) {
    const Staff::Member *m = this->staff.member(id);
    if (!m)
      return false;
    x = m->x;
    y = m->y;
    if (name)
      *name = m->name;
    return true;
  };
  animals.staffEaten = [this](int id) { this->staff.fire(id); };
  animals.caughtPrey = [this](int g, const Animals::Member &by) {
    const Animals::Type &t = this->animals.types()[by.type];
    std::string key = t.file.substr(t.file.find_last_of('/') + 1);
    key = key.substr(0, key.find('.'));
    // (zoo.exe 0x4a6043: an attacker with cResetPreyPosition, type +0x3d8 -
    // the guest's slot 0x78(0), put at the attacker's place, 0x410141(+0x114),
    // slot 0x74, and its way, +0x12c)
    if (t.resetPreyPosition)
      if (Guests::Guest *gg = this->guests.guest(g)) {
        gg->x = by.x;
        gg->y = by.y;
        gg->fx = by.fx;
        gg->fy = by.fy;
      }
    this->guests.caught(g, by.id, key, by.female, by.name, by.baby);
  };
  animals.guestHolds = [this](int g, int a) { return this->guests.heldBy(g, a); };
  guests.hidePredator = [this](int a) { this->animals.hidePredator(a); };
  guests.showPredator = [this](int a, int g) { this->animals.showPredator(a, g); };
  animals.takeGuestAway = [this](int g) { this->guests.takeAway(g); };
  animals.rubbleAt = [this](int tx, int ty, const Animals::Member &) { return this->rubbleTile(tx, ty); };
  // (zoo.exe habitat +0xf0, read by 0x4808ac: the keepers at their duties)
  animals.keepersAtWork = [this](int exhibit) { return this->staff.keepersAtWork(exhibit, this->fences); };
  // ours: the guests a building counts as its users, as Guests counts them
  // (those using it or on their way - its index in the placed objects)
  animals.buildingGuests = [this](int building) {
    const auto &objs = this->placedObjects.objects();
    int n = 0;
    for (size_t i = 0; i < objs.size(); i++)
      if (objs[i].id == building)
        for (const Guests::Guest &g : this->guests.guests())
          n += g.building == static_cast<int>(i) ? 1 : 0;
    return n;
  };
  // An exhibit's viewing areas (zoo.exe habitat +0x34) and the guests on
  // each (0x447957), for the animals' watchers (0x4479fd). ours: brought up
  // to date and counted at most once a second of game time - the animals'
  // status ticks (the original keeps them up to date as things change)
  animals.viewAreas = [this, at = -1.0](int exhibit) mutable {
    ViewingAreas &va = this->staff.viewingAreas();
    if (this->animals.clock() < at || this->animals.clock() - at >= 1.0) {
      at = this->animals.clock();
      va.refresh(this->worldMap, this->fences);
      va.countGuests(this->guests);
    }
    std::vector<Animals::ViewArea> out;
    for (int i : va.of(exhibit)) {
      const ViewingAreas::Area &a = va.areas()[static_cast<size_t>(i)];
      out.push_back({a.viewing, a.seen, a.guests});
    }
    return out;
  };
  // ...and for the guests' picks and crowding (0x428741, 0x425f6a): the
  // same areas, brought up to date at most once a second of game time
  guests.viewAreas = [this, at = -1.0](int exhibit) mutable {
    ViewingAreas &va = this->staff.viewingAreas();
    if (this->guests.clock < at || this->guests.clock - at >= 1.0) {
      at = this->guests.clock;
      va.refresh(this->worldMap, this->fences);
      va.countGuests(this->guests);
    }
    std::vector<Guests::ViewArea> out;
    for (int i : va.of(exhibit)) {
      const ViewingAreas::Area &a = va.areas()[static_cast<size_t>(i)];
      out.push_back({a.viewing, a.seen, a.guests});
    }
    return out;
  };
  // ...and the area in a guest's tile's slot for a way (0x43b8a2), with a
  // tour guide's cTourGuideBonus on its viewing tiles (+0x58, 0x447957)
  guests.areaInSlot = [this, at = -1.0](int x, int y, int way, Guests::ViewArea &out) mutable {
    ViewingAreas &va = this->staff.viewingAreas();
    if (this->guests.clock < at || this->guests.clock - at >= 1.0) {
      at = this->guests.clock;
      va.refresh(this->worldMap, this->fences);
      va.countGuests(this->guests);
    }
    const int i = va.slotArea(x, y, way);
    if (i < 0)
      return false;
    const ViewingAreas::Area &a = va.areas()[static_cast<size_t>(i)];
    out = {a.viewing, a.seen, a.guests, a.exhibit, this->staff.guideBonusAt(a.viewing)};
    return true;
  };
  // zoo.exe 0x459e09 (by 0x4599a0 and 0x459f52): what's on a tank's tiles
  // that can't be under water - not a passing water effect (cIsTransient,
  // type +0x6d) - by its kind's name: a unit (animal, staff, guest) whose
  // kind hasn't cUnderwater 1 (type +0x17e), an egg, or an object whose kind
  // has neither cUnderwater nor cSurface (scenery type +0x130, +0x131).
  // ours: the first found - objects, dung, litter and food, then animals,
  // staff and guests (the original goes through them in memory order)
  fences.fillBlocker = [this](int exhibit) -> std::string {
    const Fences::Exhibit *ex = this->fences.exhibit(exhibit);
    if (!ex)
      return {};
    auto in = [ex](float x, float y) {
      return ex->tiles.count({static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))}) > 0;
    };
    auto nameOf = [this](const std::string &file) {
      int id = 0;
      if (IniReader *ai = this->resourceManager->getIniReader(file)) {
        id = ai->getInt("characteristics/integers", "cnameid", 0);
        delete ai;
      }
      return id ? this->resourceManager->getString(id) : file;
    };
    auto transient = [this](const std::string &file) {
      int v = 0;
      if (IniReader *ai = this->resourceManager->getIniReader(file)) {
        v = ai->getInt("characteristics/integers", "cistransient", 0);
        delete ai;
      }
      return v != 0;
    };
    for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
      if (o.fence || o.className == "fences")
        continue;
      const std::string file = PlacedObjects::fileOf(o);
      auto [fx, fy] = this->footprintOf(file);
      fx = std::max(1, fx);
      fy = std::max(1, fy);
      if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
        std::swap(fx, fy);
      const float hx = fx / 4.0f, hy = fy / 4.0f;
      bool covers = false;
      for (auto [tx, ty] : ex->tiles)
        if (o.x + hx > tx + 0.01f && o.x - hx < tx + 1 - 0.01f && o.y + hy > ty + 0.01f && o.y - hy < ty + 1 - 0.01f) {
          covers = true;
          break;
        }
      const TankFlags &flags = this->tankFlagsOf(file);
      if (covers && !flags.underwater && !flags.surface && !transient(file))
        return nameOf(file);
    }
    for (const ZooItems::Item &it : this->items.items()) {
      const std::string file = it.kind == ZooItems::Kind::Food ? ZooItems::foodFile(it.food)
                               : it.kind == ZooItems::Kind::Dung ? std::string(ZooItems::dinoDung(it) ? "scenery/other/dinopoo.ai" : "scenery/other/poo.ai")
                                                                 : std::string("scenery/other/trash.ai");
      const TankFlags &flags = this->tankFlagsOf(file);
      if (in(it.x, it.y) && !flags.underwater && !flags.surface)
        return nameOf(file);
    }
    for (const Animals::Member &m : this->animals.members()) {
      const Animals::Type &t = this->animals.types()[m.type];
      if (in(m.x, m.y) && (m.egg || !t.underwater))
        return t.displayName;
    }
    for (const Staff::Member &m : this->staff.members())
      if (in(m.x, m.y) && !this->staff.types()[m.type].underwater)
        return nameOf(this->staff.types()[m.type].file);
    for (const Guests::Guest &g : this->guests.guests())
      if (!g.hidden && in(g.x, g.y))
        return this->resourceManager->getString(this->guests.types()[g.type].nameId);
    return {};
  };
  // zoo.exe tankDrainCheck 0x6064ed -> 0x60656e: the first thing in the tank's
  // contents (0x4599a0: its tiles' things, not the passing water effects)
  // that is an animal, or whose type has cOnlyUnderwater (slot 0xc8), stops
  // it being drained (10551). ours: an animal standing on one of its tiles
  // (a crate or one being carried isn't); an amphibious animal in the water
  // counts, though ours files it under the land it's joined to
  fences.drainBlocker = [this](int exhibit) {
    const Fences::Exhibit *ex = this->fences.exhibit(exhibit);
    if (!ex)
      return false;
    for (const Animals::Member &m : this->animals.members())
      if (m.id != this->animals.carried && !m.boxed &&
          ex->tiles.count({static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y))}) > 0)
        return true;
    return false;
  };
  // zoo.exe 0x5af226 over tankContents 0x4599a0 (the tank's tiles' things,
  // not the passing water effects): the deepest one's depth, class slot
  // 0xe8 - an object's or food's cDepth (0x5af392, type +0x68), an
  // animal's cDepth (unitTankDepth 0x5af19b), raised to the cHeight (type
  // +0x64) of each object on its tile it can't go through: the object's
  // slot 0xb8 -> its type's slot 0x40 (0x414810): walkableByTall (+0x57) for
  // a cTall unit, else walkable (+0x56) - 0x4147b5; an animal also through
  // what's cRubbleable (+0x59) while it's rampaging (+0x3b0). ours: the
  // unit's +0x1bc == 1 (through anything, 0x4147b5) isn't read
  fences.tankDepth = [this](int exhibit) {
    const Fences::Exhibit *ex = this->fences.exhibit(exhibit);
    int deepest = 0;
    if (!ex)
      return deepest;
    auto in = [ex](float x, float y) {
      return ex->tiles.count({static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))}) > 0;
    };
    for (const PlacedObjects::Object &o : this->placedObjects.objects())
      if (!o.fence && o.className != "fences" && in(o.x, o.y))
        deepest = std::max(deepest, this->tankFlagsOf(PlacedObjects::fileOf(o)).depth);
    for (const ZooItems::Item &it : this->items.items())
      if (it.kind == ZooItems::Kind::Food && in(it.x, it.y))
        deepest = std::max(deepest, this->tankFlagsOf(ZooItems::foodFile(it.food)).depth);
    for (const Animals::Member &m : this->animals.members()) {
      if (!in(m.x, m.y))
        continue;
      const Animals::Type &t = this->animals.types()[m.type];
      const bool tall = m.baby ? t.youngTall : t.tall;
      const int tx = static_cast<int>(std::floor(m.x)), ty = static_cast<int>(std::floor(m.y));
      int need = t.needDepth;
      for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
        if (o.fence || o.className == "fences")
          continue;
        const std::string file = PlacedObjects::fileOf(o);
        const TankFlags &flags = this->tankFlagsOf(file);
        if (flags.height <= need || (tall ? flags.walkableByTall : flags.walkable) ||
            (flags.rubbleable && m.rampaging))
          continue;
        // (on its tile: one of the tile's four cells holds it)
        auto [fx, fy] = this->footprintOf(file);
        fx = std::max(1, fx);
        fy = std::max(1, fy);
        if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
          std::swap(fx, fy);
        const float hx = fx / 4.0f, hy = fy / 4.0f;
        if (o.x + hx > tx + 0.01f && o.x - hx < tx + 1 - 0.01f && o.y + hy > ty + 0.01f && o.y - hy < ty + 1 - 0.01f)
          need = flags.height;
      }
      deepest = std::max(deepest, need);
    }
    return deepest;
  };
  staff.setObjects(&placedObjects);
  guests.guideSpeaking = [this](int id) { return this->staff.guideSpeaking(id); };
  guests.guideAt = [this](int id, float &x, float &y) {
    const Staff::Member *m = this->staff.member(id);
    if (m) {
      x = m->x;
      y = m->y;
    }
    return m != nullptr;
  };
  guests.guideBonusOf = [this](int id) {
    for (const Staff::Member &m : this->staff.members())
      if (m.id == id)
        return this->staff.types()[m.type].tourBonus;
    return 30;
  };
  guests.tourBonusAt = [this](int exhibit) { return this->staff.guideBonusAt(this->guests.viewingTiles(exhibit)); };
  terrain.load(resourceManager);
  terrain.setMap(&worldMap, &fences);
  guests.useSoundStart = [this](int building) { this->startUseSound(building); };
  fences.edgeBlocked = [this](const Fences::Edge &e) {
    // (an edge runs a tile along one side: blocked when a footprint covers
    // part of its length on both sides of it)
    for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
      if (o.fence)
        continue;
      auto [fx, fy] = this->footprintOf(PlacedObjects::fileOf(o));
      if (fx <= 0 || fy <= 0)
        continue;
      if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
        std::swap(fx, fy);
      float hx = fx / 4.0f, hy = fy / 4.0f;
      if (e.alongX) {
        if (o.y - hy < e.y - 0.01f && o.y + hy > e.y + 0.01f &&
            std::min(o.x + hx, e.x + 1.0f) - std::max(o.x - hx, static_cast<float>(e.x)) > 0.01f)
          return true;
      } else {
        if (o.x - hx < e.x - 0.01f && o.x + hx > e.x + 0.01f &&
            std::min(o.y + hy, e.y + 1.0f) - std::max(o.y - hy, static_cast<float>(e.y)) > 0.01f)
          return true;
      }
    }
    return false;
  };
  fences.platformBlocked=[this](int x,int y) {
    const auto *tile=this->worldMap.getTile(x,y);
    return !tile || !this->fences.insideZoo(x,y) || tile->terrainType==9 || tile->terrainType==10 || this->index.blocked(x,y);
  };
  fences.nowhereToStand=[this](int x,int y) {
    const auto *tile=this->worldMap.getTile(x,y);
    // (all four quarters taken by things nobody walks through: 0x434bae, 0x43561d)
    return !tile || tile->terrainType==9 || tile->terrainType==10 || this->index.full(x,y);
  };
  // (a new exhibit's gate: where the staff access check's walk settles -
  // zoo.exe 0x44e4eb, with the staff's own tests)
  fences.gateCross=[this](int id,int ix,int iy,int ox,int oy,int &cost) {
    return this->staff.gateCross(id,ix,iy,ox,oy,this->worldMap,this->fences,cost);
  };
  fences.gateRoute=[this](int id,int ox,int oy) {
    return this->staff.gateRoute(id,ox,oy,this->worldMap,this->fences);
  };
  placedObjects.tankAt = [this](float x, float y) {
    int ex = this->fences.exhibitAt(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
    const Fences::Exhibit *e = ex >= 0 ? this->fences.exhibit(ex) : nullptr;
    return e && e->tank ? ex : -1;
  };
  placedObjects.tankHeight = [this](const PlacedObjects::Object &o,float ground) {
    const int id=this->placedObjects.tankAt(o.x,o.y);
    const auto *tank=this->fences.exhibit(id);
    if(tank && (o.underIdle || o.onWater))
      return tank->level > -1e8f ? tank->level : tank->floorHeight+this->fences.waterLevel(*tank);
    return ground;
  };
  animals.tankAt = placedObjects.tankAt;
  animals.personAcross = [this](int tx, int ty, float x, float y, float hx, float hy) {
    // (a guest's and a staff member's box: guests.ai, keeper.ai... cFootprint 1)
    auto across = [&](float px, float py) {
      return static_cast<int>(std::floor(px)) == tx && static_cast<int>(std::floor(py)) == ty &&
             std::fabs(px - x) < hx + 0.25f && std::fabs(py - y) < hy + 0.25f;
    };
    for (const Guests::Guest &g : this->guests.guests())
      if (!g.hidden && g.id != this->guests.carried && across(g.x, g.y))
        return true;
    for (const Staff::Member &m : this->staff.members())
      if (m.id != this->staff.carried && this->staff.types()[m.type].kind != Staff::Kind::Helicopter && across(m.x, m.y))
        return true;
    return false;
  };
  placedObjects.isEntrance = [this](const std::string &t) { return this->fences.isZooGate(t); };
  items.tankAt = placedObjects.tankAt;
  animals.tankDepth = [this](int tank) {
    const Fences::Exhibit *e = this->fences.exhibit(tank);
    return e ? this->fences.waterSubtiles(*e) * 0.5f : 0.0f;
  };
  staff.tankDepth = animals.tankDepth;
  animals.setTankPurity = [this](int tank, float purity) { this->fences.setPurity(tank, purity); };
  animals.tankPurity = [this](int tank) {
    const Fences::Exhibit *e = this->fences.exhibit(tank);
    return e ? e->purity : 100.0f;
  };
  animals.tankLevel = [this](int tank) {
    const Fences::Exhibit *e = this->fences.exhibit(tank);
    return e ? this->fences.waterLevel(*e) : 0;
  };
  terrain.hasBigObject = [this](int x, int y) {
    WorldIndex::What w = this->index.at(x, y);
    return w == WorldIndex::What::Object || w == WorldIndex::What::Building;
  };
  // (a painting drag's points between mouse moves, zoo.exe 0x4dc202: the
  // tile under each, picked as the cursor's own - the view's pixels back to
  // the window's)
  terrain.tileAtPixel = [this](float px, float py, int &tx, int &ty) {
    float wx, wy;
    if (!this->pick(static_cast<int>(std::lround(this->viewRect.x + px * this->viewScale)),
                    static_cast<int>(std::lround(this->viewRect.y + py * this->viewScale)), wx, wy))
      return false;
    tx = static_cast<int>(std::floor(wx));
    ty = static_cast<int>(std::floor(wy));
    return true;
  };
  // zoo.exe 0x4f8f0b's look at a tile: the objects in its four cells - each
  // object whose footprint reaches into it, its path, food, dung and litter
  // (ours: in its cells, as tankContents takes them) - each by its type's
  // cSwims (0x4de3f7, class slot 0xbc -> type slot 0x44) and cOnlySwims
  // (0x489540, slot 0xc0 -> type slot 0x48; the fences on its four edges
  // too); and the units on its list (0x4f8f0b: any whose type isn't
  // cIsTransient - the water effects alone are): animals on their map
  // footprint (0x4137df), staff, guests not in a building
  terrain.onTile = [this](int x, int y) {
    TerrainTool::OnTile on;
    auto look = [&](const std::string &file) {
      const TankFlags &flags = this->tankFlagsOf(file);
      on.allSwim = on.allSwim && flags.swims;
      on.onlySwims = on.onlySwims || flags.onlySwims;
    };
    auto here = [x, y](float fx, float fy) {
      return static_cast<int>(std::floor(fx)) == x && static_cast<int>(std::floor(fy)) == y;
    };
    for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
      if (o.fence || o.className == "fences")
        continue;
      const std::string file = PlacedObjects::fileOf(o);
      auto [fx, fy] = this->footprintOf(file);
      fx = std::max(1, fx);
      fy = std::max(1, fy);
      if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
        std::swap(fx, fy);
      const float hx = fx / 4.0f, hy = fy / 4.0f;
      if (o.x + hx > x + 0.01f && o.x - hx < x + 1 - 0.01f && o.y + hy > y + 0.01f && o.y - hy < y + 1 - 0.01f)
        look(file);
    }
    const int path = this->worldMap.getPathType(x, y);
    if (path >= 0)
      look("paths/" + this->worldMap.getPathTypes()[static_cast<size_t>(path)] + ".ai");
    for (const ZooItems::Item &it : this->items.items())
      if (here(it.x, it.y))
        look(it.kind == ZooItems::Kind::Food ? ZooItems::foodFile(it.food)
             : it.kind == ZooItems::Kind::Dung ? std::string(ZooItems::dinoDung(it) ? "scenery/other/dinopoo.ai" : "scenery/other/poo.ai")
                                               : std::string("scenery/other/trash.ai"));
    for (const Fences::Edge &e : {Fences::Edge{true, x, y}, Fences::Edge{true, x, y + 1}, Fences::Edge{false, x, y},
                                  Fences::Edge{false, x + 1, y}})
      if (const Fences::Piece *pc = this->fences.at(e))
        if (pc->type >= 0 && pc->type < static_cast<int>(this->fences.types().size()) &&
            this->tankFlagsOf(this->fences.types()[static_cast<size_t>(pc->type)].file).onlySwims)
          on.onlySwims = true;
    for (const Animals::Member &m : this->animals.members()) {
      if (m.id == this->animals.carried)
        continue;
      for (auto [tx, ty] : this->animals.mapTiles(m))
        on.unit = on.unit || (tx == x && ty == y);
    }
    for (const Staff::Member &m : this->staff.members())
      on.unit = on.unit || here(m.x, m.y);
    for (const Guests::Guest &g : this->guests.guests())
      on.unit = on.unit || (!g.hidden && here(g.x, g.y));
    return on;
  };
  walkways.clear();
  reindex();
  fences.loadTypes(resourceManager);
  fences.load(zooReader, worldMap);
  fenceTool = -1;
  bulldozer = false;
  dragging = false;

  // Setup camera
  int mapW = worldMap.getWidth();
  int mapH = worldMap.getHeight();

  // Open the map the way the original does: facing the entrance side,
  // centred on the start tile stored in the map header
  Camera &cam = worldRenderer.getCamera();
  cam.zoom = 1.0f;
  // (a map with its view saved - most have - opens on it: zoom, rotation,
  // scroll; else on the start tile)
  const int32_t *vw = zooReader.getView();
  if (blankW > 0)
    worldRenderer.startViewAt(worldMap, mapW / 2, mapH / 2); // (a blank map: its middle)
  else if (!zooReader.hasGame() || !worldRenderer.startViewSaved(worldMap, vw[1], vw[2], vw[3], vw[0]))
    worldRenderer.startViewAt(worldMap, zooReader.getStartCameraX(),
                              zooReader.getStartCameraY());
  // (its zoom kept: update() takes the camera's zoom from g_ZoomLevel each
  // frame - measured 11-28, the Lab's Play original: Holiday Tree Farm's
  // map, saved zoomed out, opens zoomed out; ours had opened it at full size)
  g_ZoomLevel = cam.zoom;

  if (!design.empty()) {
    int n = 0;
    void *d = resourceManager->getFileContent(design, &n);
    std::vector<char> bytes;
    if (d) {
      bytes.assign(static_cast<char *>(d), static_cast<char *>(d) + n);
      std::free(d);
    }
    if (!d || !SaveGame::applyMap(bytes, *this))
      SDL_Log("[World] The map design %s couldn't be put over the map", design.c_str());
    else {
      SDL_Log("[World] The map design %s put over the map", design.c_str());
      // (its own zoo wall and entrance: the inside from those)
      this->refindInside();
    }
  }

  SDL_Log("[World] === WORLD LOADED ===");
  SDL_Log("[World]   Map: %dx%d tiles", mapW, mapH);
  SDL_Log("[World]   Camera: (%d, %d)", cam.x, cam.y);
  SDL_Log("[World]   Format version: %u, heights %d..%d",
          zooReader.getVersion(), worldMap.getMinHeight(),
          worldMap.getMaxHeight());
  SDL_Log("[World] ========================================");
  SDL_Log("[World] Controls:");
  SDL_Log("[World]   Arrow Keys / WASD: Move camera");
  SDL_Log("[World]   [ / ]: Zoom in/out");
  SDL_Log("[World]   Q / E (or the rotate buttons): Rotate view");
  SDL_Log("[World]   Debug views are console commands: flat, tiles, terrainids");
  SDL_Log("[World] ========================================");

  showDebugInfo = true;
  return true;
}

// (zoo.exe ZTAIMgr::aiMgrUpdate 0x4348b7: the AI clock +0xe8 given the ms,
// whole mAITick periods, +0xe4, counted into +0xec; then every entity of the
// world's list, +0x80, its update - slot 0x28 - with the ms. ours: each
// system's update with the seconds)
void World::update(const bool *state, float deltaTime, float inputSeconds) {
  FrameProfile::Scope profile("world update");
  fences.indexTiles();
  // Sync mouse wheel zoom (modified by InputManager) with camera
  Camera &cam = worldRenderer.getCamera();
  cam.zoom = g_ZoomLevel;

  handleCameraInput(state, inputSeconds<0?deltaTime:inputSeconds);
  handleDebugInput(state);
  // Sounds hold while paused; animals don't react
  Sound::get().setPaused(paused);
  animals.paused = paused;
  fences.paused = paused; // (tanks fill and drain at once while paused)
  // Where a point is from the middle of the view, in screen pixels (for
  // sounds on the map)
  if (!staff.viewOffset) {
    staff.viewOffset = [this](float x, float y, float &dx, float &dy) { return this->animals.viewOffset(x, y, dx, dy); };
    ambient.viewOffset = staff.viewOffset;
  }
  if (!animals.viewOffset)
    animals.viewOffset = [this](float x, float y, float &dx, float &dy) {
      const Camera &cam = this->worldRenderer.getCamera();
      float zoom = cam.zoom > 0 ? cam.zoom : 1.0f;
      const MapTile *t = this->worldMap.getTile(static_cast<int>(x), static_cast<int>(y));
      float sx, sy, d;
      this->worldRenderer.worldToScreenF(x, y, t ? static_cast<float>(t->cornerHeight[0]) : 0.0f, sx, sy, d);
      float cx = this->viewRect.w / 2.0f / (zoom * this->viewScale);
      float cy = this->viewRect.h / 2.0f / (zoom * this->viewScale);
      dx = (sx - cx) * zoom;
      dy = (sy - cy) * zoom;
      return true;
    };
  // Objects' dead looks (paused too: the original's are brought up to date
  // as the tiles under them change, not by the clock)
  this->updateDeadLooks();
  // Update entities (simulation)
  if (!paused && (deltaTime>0 || inputSeconds<0)) {
    entityManager.update(deltaTime);
    fences.update(deltaTime);
    ambient.update(deltaTime, worldMap);
    Celebrations::tickFireworks(deltaTime); // (addition: the zoo's birthday fireworks)
    // Where everything is: what stands (now and then), who's about (now)
    reindexIn -= deltaTime;
    if (reindexIn <= 0)
      reindex();
    index.clearMovers();
    staff.addToIndex(index);
    animals.addToIndex(index);
    guests.addToIndex(index);
    clock += deltaTime;
    // A bird call now and then, somewhere about the view (worldsnd.cfg:
    // a 1 in <chance> try a second)
    birdClock += deltaTime;
    while (birdClock >= 1.0f) {
      birdClock -= 1.0f;
      int total = 0;
      for (const BirdCall &b : birdCalls)
        total += b.prob;
      if (birdChance > 0 && total > 0 && std::rand() % birdChance == 0) {
        int roll = std::rand() % total;
        for (const BirdCall &b : birdCalls)
          if ((roll -= b.prob) < 0) {
            float dx = static_cast<float>(std::rand() % 400 - std::rand() % 400);
            float dy = static_cast<float>(std::rand() % 300 - std::rand() % 300);
            Sound::get().playAt(b.file, dx, dy);
            break;
          }
      }
    }
    // Which exhibit each animal is in (one opened up: loose; a fence closed
    // round them: in that). A tank taken apart crates its sea animals first
    for (const auto &tiles : fences.takeLostTanks()) {
      animals.boxSeaAnimals(tiles);
      items.removeOn(tiles);
    }
    animals.rehome(worldMap, fences);
    // Each exhibit's animals, for its keepers
    for (const Fences::Exhibit &ex : fences.exhibits())
      if (Fences::Exhibit *e = fences.exhibit(ex.id)) {
        e->animals = animals.countIn(ex.id);
        e->dinosaurs = animals.dinosaursIn(ex.id);
      }
    {FrameProfile::Scope profile("staff update");staff.update(deltaTime, worldMap, fences);}
    {FrameProfile::Scope profile("shows update");shows.update(deltaTime);}
    // Gates open for staff coming through
    fences.updateGates(deltaTime, [this](const Fences::Edge &e) {
      float mx = e.alongX ? e.x + 0.5f : static_cast<float>(e.x);
      float my = e.alongX ? static_cast<float>(e.y) : e.y + 0.5f;
      int show=-1,home=-1;
      if(this->fences.showPortal(e,show,home)) {
        const auto *performance=this->shows.show(show);
        if(!performance || (performance->phase!=Shows::Phase::Gathering && performance->phase!=Shows::Phase::Returning))return false;
        for(const auto &m:this->animals.members())
          if(m.showTank==show && m.showHome==home && !m.showTrick &&
             std::hypot(m.x-mx,m.y-my)<2.5f)return true;
        return false;
      }
      // ours: only for the keeper visiting this gate's exhibit (the only
      // worker who goes in, Staff::visitStep), near it, whose route now ends
      // at the gate or goes through it - not for anyone walking past it
      // (it opened for every worker within a tile, so for keepers and tour
      // guides passing on the path). The original's own trigger isn't
      // found in zoo.exe yet. Also for a keeper walking about from inside
      // the exhibit (Staff::walkAbout, zoo.exe 0x43d948: its access is the
      // exhibit it stood in)
      const int exhibit = this->fences.exhibitOf(e);
      auto crosses = [&](float ax, float ay, float bx, float by) {
        const float a = e.alongX ? ay - e.y : ax - e.x, b = e.alongX ? by - e.y : bx - e.x;
        if ((a < 0) == (b < 0) || std::fabs(b - a) < 1e-4f)
          return false;
        const float t = a / (a - b), along = e.alongX ? ax + (bx - ax) * t : ay + (by - ay) * t;
        const float start = e.alongX ? static_cast<float>(e.x) : static_cast<float>(e.y);
        return along > start - 0.1f && along < start + 1.1f;
      };
      for (const Staff::Member &m : this->staff.members()) {
        // (or one it crosses on the way to or from an exhibit inside it)
        const bool through = (m.visit >= 0 && this->fences.exhibitAt(static_cast<int>(std::floor(m.outX)), static_cast<int>(std::floor(m.outY))) == exhibit) ||
                             this->fences.exhibitAt(static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y))) == exhibit;
        if (exhibit < 0 || (m.visit != exhibit && m.access != exhibit && !through) || std::hypot(m.x - mx, m.y - my) >= 1.1f)
          continue;
        float px = m.x, py = m.y;
        for (size_t i = m.pathAt; i < m.path.size(); i++) {
          if (crosses(px, py, m.path[i].first, m.path[i].second))
            return true;
          px = m.path[i].first, py = m.path[i].second;
        }
        // (on the way to the tile beside it, to go in or just come out)
        if (std::hypot(px - mx, py - my) < 0.75f)
          return true;
      }
      return false;
    });
    // (zoo.exe's units share ZTUnit's class slots: handleEvents 0x435cf1,
    // slot 0x10, empties a unit's event list each tick - ours has no event
    // list, each system acts at once; setTask 0x43e8d3, slot 0x1d8, is
    // taskStateSet for every unit class - ours: each system's own task
    // state; chooseTask 0x436109, slot 0x38, is the abstract base's alone -
    // every unit class has its own chooser)
    {FrameProfile::Scope profile("animals update");animals.update(deltaTime, clock, worldMap, fences);}
    animals.lifeEvents(worldMap, fences);
    // Fences animals broke getting out
    for (const Fences::Edge &e : animals.takeBreaks())
      fences.breakPiece(e);
    // (the entrance found once the zoo wall is known)
    if (!guests.hasEntrance())
      this->findEntrance();
    {FrameProfile::Scope profile("guests update");guests.update(deltaTime, zooRating, zooAdmission);}
    // Each exhibit's viewing time and donations on its books; an exhibit's
    // clock starts when it's first seen
    for (const auto &[id, b] : guests.takeExhibitBooks())
      if (Fences::Exhibit *ex = fences.exhibit(id)) {
        ex->viewed += b.viewed;
        ex->donationsNow += b.donated;
        ex->donationsTotal += b.donated;
      }
    for (const Fences::Exhibit &ex : fences.exhibits())
      if (!ex.builtKnown())
        if (Fences::Exhibit *e = fences.exhibit(ex.id))
          e->builtAt = guests.clock;
    guests.updateSounds(deltaTime);
    // (zoo.exe habitatUpdate 0x4357c6 -> viewingAreaCrowdSound 0x4358f2: each
    // exhibit viewing area with guests at it tries a crowd voice, from the
    // area's first viewing tile - the voices' shared timer, so one more try a
    // second for each - #315)
    // (ours: the areas made again and their guests counted twice a second -
    // the original counts when a guest steps on or off a viewing tile, 0x447957)
    this->viewingSoundClock += deltaTime;
    if (this->viewingSoundClock >= 0.5f && guests.sounds && !guests.guests().empty()) {
      this->viewingSoundClock = 0;
      this->staff.viewingAreas().refresh(worldMap, fences);
      this->staff.viewingAreas().countGuests(guests);
    }
    if (this->animals.viewOffset && guests.sounds)
      for (const ViewingAreas::Area &a : this->staff.viewingAreas().areas())
        if (a.guests > 0 && !a.viewing.empty())
          guests.crowdVoice(deltaTime, 100, [&](float &dx, float &dy) {
            return this->animals.viewOffset(static_cast<float>(a.viewing.front().first) + 0.5f,
                                            static_cast<float>(a.viewing.front().second) + 0.5f, dx, dy);
          });
    this->updateBuildingSounds(deltaTime);
    items.update(deltaTime, fences);
    placedObjects.tick(deltaTime);
    // The Lab's scripts switched on (Write Code > New script): none, unless
    // the Lab turns one on
    EngineScripts::tick(*this, deltaTime);
  }
  this->followTracked();
}

void World::handleCameraInput(const bool *state, float deltaTime) {
  Camera &cam = worldRenderer.getCamera();

  // Camera movement (scaled by zoom): 300 px a second at zoom 1. ours: the
  // part of a pixel left over each frame is kept for the next - cut off,
  // a frame under 7 ms at zoom 2 moved nothing, so the faster the game ran
  // the slower and jerkier keyboard panning was
  const float scrollSpeed = 300.0f * deltaTime * (1.0f / cam.zoom);
  float dx = 0, dy = 0;
  if (state[SDL_SCANCODE_LEFT] || state[SDL_SCANCODE_A])
    dx += scrollSpeed;
  if (state[SDL_SCANCODE_RIGHT] || state[SDL_SCANCODE_D])
    dx -= scrollSpeed;
  if (state[SDL_SCANCODE_UP] || state[SDL_SCANCODE_W])
    dy += scrollSpeed;
  if (state[SDL_SCANCODE_DOWN] || state[SDL_SCANCODE_S])
    dy -= scrollSpeed;
  // (none held that way: nothing carried, so a tap moves as before)
  this->keyScrollX = dx != 0 ? this->keyScrollX + dx : 0;
  this->keyScrollY = dy != 0 ? this->keyScrollY + dy : 0;
  const int stepX = static_cast<int>(this->keyScrollX), stepY = static_cast<int>(this->keyScrollY);
  cam.x += stepX;
  cam.y += stepY;
  this->keyScrollX -= stepX;
  this->keyScrollY -= stepY;
  // The mouse at the window's edge scrolls the map, as in the original
  // (zoo.exe 0x419eb2): within 3 px of the left or top, 2 of the right or
  // bottom (8 and 7 in a window), corners both ways, 32 screen pixels 30
  // times a second (mouseScrollX/Y, at every zoom), not while a terraform
  // drag is under way; while the window has the mouse and the focus
  // (unless the player switched it off: Game Options > Controls, [user]
  // edgescroll - an addition, on as the original)
  if (this->edgeScroll && kEdgeScrollOn && !this->terrain.isHeld())
    if (SDL_Window *w = SDL_GetMouseFocus())
      if (SDL_GetKeyboardFocus() == w) {
        int ww = 0, wh = 0;
        float fx = 0, fy = 0;
        SDL_GetMouseState(&fx, &fy);
        const int mx = static_cast<int>(std::floor(fx)), my = static_cast<int>(std::floor(fy));
        SDL_GetWindowSize(w, &ww, &wh);
        bool full = (SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN) != 0;
        const int near = full ? 3 : 8, far = full ? 2 : 7;
        float edgeSpeed = kEdgeScrollPixels * 30.0f * deltaTime / cam.zoom;
        int step = static_cast<int>(std::lround(edgeSpeed));
        if (mx <= near)
          cam.x += step;
        else if (mx >= ww - far)
          cam.x -= step;
        if (my <= near)
          cam.y += step;
        else if (my >= wh - far)
          cam.y -= step;
      }

  // Zoom controls (keyboard brackets) - also sync to g_ZoomLevel
  if (state[SDL_SCANCODE_RIGHTBRACKET]) {
    cam.zoom += 0.01f;
    if (cam.zoom > 3.0f)
      cam.zoom = 3.0f;
    g_ZoomLevel = cam.zoom; // Keep in sync
  }
  if (state[SDL_SCANCODE_LEFTBRACKET]) {
    cam.zoom -= 0.01f;
    if (cam.zoom < 0.2f)
      cam.zoom = 0.2f;
    g_ZoomLevel = cam.zoom; // Keep in sync
  }
}

void World::handleDebugInput(const bool *state) {
  // Throttle key input
  keyTimer++;
  if (keyTimer < 10)
    return;

  // (the old debug keys 8 / 9 tile size, E flat view, R rotate and 0
  // terrain ids are console commands now: E and R clashed with the rotate
  // hotkeys and flattened the map when a player turned the view)
  if (false) {
    int w = worldRenderer.getTileWidth();
    int h = worldRenderer.getTileHeight();
    w -= 8;
    h -= 4;
    if (w < 32)
      w = 32;
    if (h < 16)
      h = 16;
    worldRenderer.setTileSize(w, h);
    SDL_Log("[World] Tile size: %dx%d (8=smaller, 9=larger)", w, h);
    keyTimer = 0;
  }

  if (false) {
    int w = worldRenderer.getTileWidth();
    int h = worldRenderer.getTileHeight();
    w += 8;
    h += 4;
    if (w > 256)
      w = 256;
    if (h > 128)
      h = 128;
    worldRenderer.setTileSize(w, h);
    SDL_Log("[World] Tile size: %dx%d (8=smaller, 9=larger)", w, h);
    keyTimer = 0;
  }

  // Elevation (heightfield + cliff walls)
  if (false) {
    worldRenderer.toggleElevation();
    SDL_Log("[World] Elevation: %s",
            worldRenderer.isElevationEnabled() ? "ON" : "OFF");
    keyTimer = 0;
  }

  // Rotate view 90 degrees
  if (false) {
    rotateView(1);
    keyTimer = 0;
  }

  // Grid: Ctrl+G, as in the original
  if (state[SDL_SCANCODE_G] && (SDL_GetModState() & SDL_KMOD_CTRL)) {
    worldRenderer.toggleGrid();
    SDL_Log("[World] Grid: %s", worldRenderer.isGridVisible() ? "ON" : "OFF");
    keyTimer = 0;
  }

  // Terrain Debug Mode
  if (false) {
    worldRenderer.toggleTerrainDebug();
    SDL_Log("[World] Terrain Debug Mode: %s",
            worldRenderer.isTerrainDebugEnabled() ? "ON" : "OFF");
    keyTimer = 0;
  }
}

bool World::shrinkTarget(SDL_Renderer *renderer, int level, int w, int h) {
  ShrinkLayer &l = this->shrinkLayers[level];
  if (l.tex && l.w >= w && l.h >= h && l.w <= w + 64 && l.h <= h + 64) {
    if (l.w == w && l.h == h)
      return true;
  }
  if (l.tex)
    SDL_DestroyTexture(l.tex);
  l.tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
  l.w = w;
  l.h = h;
  if (!l.tex)
    return false;
  RenderSettings::setScaleMode(l.tex, SDL_SCALEMODE_LINEAR);
  return true;
}

// ours: what placedObjects.tankAt answers, from a table made once a frame
// (the lighting's ground passes asked it for every quarter tile on the
// screen, once for the map and again for each tank, every frame)
int World::frameTankAt(float x, float y) const {
  const int tx = static_cast<int>(std::floor(x)), ty = static_cast<int>(std::floor(y));
  const int w = worldMap.getWidth(), h = worldMap.getHeight();
  if (tx < 0 || ty < 0 || tx >= w || ty >= h || frameTanks.size() != size_t(w) * h)
    return placedObjects.tankAt ? placedObjects.tankAt(x, y) : -1;
  return frameTanks[size_t(ty) * w + tx];
}

void World::draw(SDL_Renderer *renderer) {
  FrameProfile::Scope profile("world draw");
  Animation::trimZoomedIn(); // (before anything draws: Animation.hpp)
  const Uint32 now = SDL_GetTicks();
  this->tickHeld(static_cast<int>(now - this->heldTick));
  this->heldTick = now;
  {
    // (as Fences::exhibitAt: the first named exhibit holding the tile; a
    // tank's id if it is one)
    const int w = worldMap.getWidth(), h = worldMap.getHeight();
    frameTanks.assign(size_t(w) * h, -2);
    for (const Fences::Exhibit &ex : fences.exhibits())
      if (ex.named)
        for (auto [x, y] : ex.tiles)
          if (x >= 0 && y >= 0 && x < w && y < h && frameTanks[size_t(y) * w + x] == -2)
            frameTanks[size_t(y) * w + x] = ex.tank ? ex.id : -1;
    for (int &t : frameTanks)
      if (t == -2)
        t = -1;
  }
  beginTankAnimalFrame(true);
  // Clear screen (the bars beside a centred view stay black)
  SDL_SetRenderViewport(renderer, nullptr);
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  SDL_RenderClear(renderer);

  // The map's area: the view set by the game, else the whole window
  Camera &cam = worldRenderer.getCamera();
  int outW = 0, outH = 0;
  SDL_GetCurrentRenderOutputSize(renderer, &outW, &outH);
  SDL_Rect view = this->viewRect.w > 0 && this->viewRect.h > 0
                      ? this->viewRect
                      : SDL_Rect{0, 0, outW, outH};
  outputW = view.w;
  outputH = view.h;
  cam.screenCenterX = view.w / 2;
  cam.screenCenterY = view.h / 2;

  // The camera's zoom times the view's scale, while drawing
  const float userZoom = cam.zoom > 0.0f ? cam.zoom : 1.0f;
  const float zoom = userZoom * this->viewScale;
  worldRenderer.applyPendingView(this->viewScale);
  cam.zoom = zoom;
  FrameProfile::camera(cam.x,cam.y,paused);

  // Zoomed in past 1x, GPU FSR draws the map at 1:1 into a layer and
  // upscales it into the view; without it the map's art is drawn from its
  // upscaled textures.
  // (with an HD art mod on, the map's art is drawn from its HD frames at the
  // zoom - FSR, or Smooth's layer, would draw the original's frames)
  // (a shader mod's art shader too: its frames are made through it, drawn
  // at the zoom)
  const bool hdArt = HdArt::active() || Shaders::artActive();
  const bool gpuFsr = GpuFsr::upscales(zoom) && !hdArt;
  // Zoomed out, the map is drawn at 1:1 into a layer and shrunk into the
  // view smoothly (halving at a time, like mipmaps): shrunk as it's drawn,
  // the art lost most of its pixels and looked rough
  SDL_Texture *savedTarget = SDL_GetRenderTarget(renderer);
  const int fullW = static_cast<int>(std::ceil(view.w / zoom)),
            fullH = static_cast<int>(std::ceil(view.h / zoom));
  // Zoomed in with Smooth picked (Art upscaling, no FSR): drawn the same way
  // and the whole picture smoothed up into the view at once - stretched
  // piece by piece, the soft edges of art laid edge to edge (tank walls,
  // water sides, tiles) left lines between the pieces
  const bool smoothUp =
      !gpuFsr && !hdArt && zoom > 1.001f && RenderSettings::artLook == RenderSettings::ArtLook::Smooth;
  const bool shrink = !gpuFsr && (zoom < 0.999f || smoothUp) && fullW <= 8192 && fullH <= 8192 &&
                      shrinkTarget(renderer, 0, fullW, fullH);
  if (shrink) {
    SDL_SetRenderTarget(renderer, this->shrinkLayers[0].tex);
    SDL_SetRenderViewport(renderer, nullptr);
    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
  } else if (gpuFsr) {
    GpuFsr::beginLayer(renderer, GpuFsr::Layer::World,
                       static_cast<int>(std::ceil(view.w / zoom)),
                       static_cast<int>(std::ceil(view.h / zoom)),
                       SDL_Color{0, 0, 0, 255});
  } else {
    SDL_SetRenderViewport(renderer, &view); // in pixels (scale is 1 here)
    SDL_SetRenderScale(renderer, zoom, zoom);
  }
  RenderSettings::worldZoomedIn =
      !gpuFsr && !shrink && zoom > 1.001f && (ArtScaler::worldFactor() > 1 || hdArt);
  // (zoomed in without FSR, drawn bigger as it goes: the art sharp or
  // smooth as picked - Art upscaling)
  RenderSettings::lastWorldZoom = zoom;
  RenderSettings::lastWorldZoomedIn = RenderSettings::worldZoomedIn;
  const SDL_ScaleMode lookWas = RenderSettings::artScaleMode;
  if (!gpuFsr && !shrink && zoom > 1.001f)
    RenderSettings::artScaleMode = RenderSettings::lookFor(zoom);

  // Render terrain layer
  RenderSettings::relightWorld=Features::dayNightLighting;
  worldRenderer.setFencedSides(fences.fencedSides(worldMap.getWidth(), worldMap.getHeight()));
  {FrameProfile::Scope profile("terrain");worldRenderer.renderTerrain(renderer, worldMap, SpriteDatabase::get());}
  // addition: ground shadows belong below scenery, water and animals.
  // Disabled means no collection, raycasts, allocations or extra draw calls.
  if (Features::dayNightLighting) {
    FrameProfile::Scope profile("lighting shadows");
    {FrameProfile::Scope phase("lighting prepare");lighting.prepare(*this,resourceManager, placedObjects, worldMap, worldRenderer, clock, view.w, view.h,renderer);}
    {FrameProfile::Scope phase("lighting actors");lighting.collectActors(*this);}
    RenderSettings::fluorescence=[this](SDL_Renderer *r,Animation *a,float x,float y,CompassDirection side,int f){lighting.drawFluorescence(r,a,x,y,side,f);};
    {FrameProfile::Scope phase("lighting sun");lighting.updateSun(worldMap,worldRenderer);}
    {FrameProfile::Scope phase("lighting ground");lighting.drawShadows(renderer,worldRenderer,worldMap,[this](float x,float y){return !placedObjects.tankAt || frameTankAt(x,y)<0;});}
  }

  // Tank water, then the map's objects: entrance, fences, rocks, trees
  // (what the bulldozer would take: red where a tank's inside is drawn too)
  fences.redEdges.clear();
  fences.redPart = Fences::RedPart::Both;
  if (bulldozer && bulldozeDrag.dragging) {
    fences.redEdges = dragFences;
  } else if (bulldozer && highlight.x >= 0) {
    fences.redEdges = {highlight};
    fences.redPart = highlightPlatform ? Fences::RedPart::Platform : Fences::RedPart::Wall;
  }
  {FrameProfile::Scope profile("tank water");fences.drawWater(renderer, worldRenderer, worldMap);}
  this->drawToolOverlay(renderer);
  if(!Features::dayNightLighting)ambient.drawShadows(renderer, worldRenderer, worldMap);
  std::vector<Fences::Drawable> fenceArt;
  fences.collectPlatformStaff = [this](int tank,float depth,std::vector<Fences::Drawable> &out) {
    for(const auto &m:staff.members()) {
      if(m.showTank!=tank || m.phase!=2 || m.climbing || m.id==staff.carried)continue;
      Animation *art=staff.art(m,m.anim);if(!art)continue;
      float x,y,d;worldRenderer.worldToScreenF(m.x,m.y,staff.heightOf(m,worldMap),x,y,d);
      Fences::Drawable actor{depth,x,y,art,worldRenderer.screenSide(m.fx,m.fy),
        Animation::kPointedAt,m.id==staff.hovered};
      actor.frame=static_cast<int>(m.animTime*1000/std::max(1u,art->frameTimeMs()));
      out.push_back(actor);
    }
  };
  fences.drawTankContents = [this](SDL_Renderer *r, int tank, bool surface, float level) {
    FrameProfile::Scope profile("tank contents");
    this->placedObjects.drawInTank(r, this->worldRenderer, this->worldMap, tank, surface, level,
                                   [this](const std::string &file) {
                                     const TankFlags &f = this->tankFlagsOf(file);
                                     return f.surface;
                                   });
    if(!surface && Features::dayNightLighting)
      lighting.drawShadows(r,worldRenderer,worldMap,[this,tank](float x,float y){return placedObjects.tankAt && frameTankAt(x,y)==tank;});
    if (!surface)
      this->items.drawInTank(r, this->worldRenderer, this->worldMap, tank);
    // (animals in both: under the water, and a surface move's part above it)
    this->animals.drawInTank(r, this->worldRenderer, this->worldMap, tank, surface);
    if(this->objectGhost && this->objectPreview.art && this->placedObjects.tankAt(this->ghostX,this->ghostY)==tank) {
      const bool floating=this->objectPreview.underIdle || this->tankFlagsOf(this->objectTool).surface;
      // (one with a part under the water: held, only its idle picture, with the
      // world's below - the tank's pass, 0x49439c, draws the under parts, slot
      // 0xec, of what's on the map's tiles alone, and a held thing isn't)
      if(!surface && !floating && !this->heldObjectOver()) {
        const auto *tile=this->worldMap.getTile(static_cast<int>(std::floor(this->ghostX)),static_cast<int>(std::floor(this->ghostY)));
        const float z=tile?static_cast<float>(tile->cornerHeight[0]):0;
        float x,y,d;this->worldRenderer.worldToScreenF(this->ghostX,this->ghostY,z,x,y,d);
        const float angle=this->ghostFacing*3.14159265f/4.0f;
        const SDL_Color tint=this->ghostFit==Fences::Fit::Ok && !this->ghostPoor?Animation::kFits:Animation::kRefused;
        this->objectPreview.art->drawAnchored(r,x,y,this->worldRenderer.screenSide(std::sin(angle),-std::cos(angle)),&tint,0);
      }
    }
    // (marine specialists in its water too)
    this->staff.drawInTank(r, this->worldRenderer, this->worldMap, tank, surface);
  };
  fences.redrawGround = [this](SDL_Renderer *r, const std::vector<std::pair<int, int>> &tiles) {
    this->worldRenderer.renderTerrainTiles(r, this->worldMap, SpriteDatabase::get(), tiles);
    // (the bulldozer's path tile among them: red again, not covered)
    if (std::binary_search(tiles.begin(), tiles.end(), this->bulldozePath) || !this->dragPaths.empty())
      this->drawBulldozePath(r);
  };
  {FrameProfile::Scope profile("fence collect");fences.collect(worldRenderer, worldMap, fenceArt);}
  // (the bulldozer's drag: its fences red)
  if (bulldozer && bulldozeDrag.dragging && !dragFences.empty()) {
    std::vector<Fences::Drawable> only;
    for (const Fences::Edge &e : dragFences)
      fences.preview.push_back({e, false});
    fences.deleting = true;
    fences.collect(worldRenderer, worldMap, only);
    fences.preview.clear();
    fences.deleting = false;
    for (Fences::Drawable &d : only)
      if (d.tinted)
        fenceArt.push_back(d);
  }
  // The bulldozer's piece glows red; the gate tool's green
  if ((bulldozer || gateTool) && highlight.x >= 0) {
    std::vector<Fences::Drawable> only;
    fences.preview = {{highlight, gateTool}};
    fences.deleting = bulldozer;
    int saved = fences.previewType;
    if (const Fences::Piece *p = fences.at(highlight))
      fences.previewType = p->type;
    fences.collect(worldRenderer, worldMap, only);
    fences.preview.clear();
    fences.deleting = false;
    fences.previewType = saved;
    for (Fences::Drawable &d : only)
      if (d.tinted)
        fenceArt.push_back(d);
  }
  items.collect(worldRenderer, worldMap, fenceArt);
  // Walkways in a pass of their own after the ground's objects (sorted
  // among them, something on the ground drew over the decks)
  std::vector<Fences::Drawable> deckArt;
  this->collectWalkways(deckArt);
  staff.collect(worldRenderer, worldMap, fenceArt, &deckArt);
  animals.collect(worldRenderer, worldMap, fenceArt);
  guests.collect(worldRenderer, worldMap, fenceArt);

  // The held object's placement cube (drawn over the world at the end)
  struct {
    bool on = false;
    SDL_FPoint top[4], bottom[4];
    float depth[4];
    SDL_Color line;
    Animation *art = nullptr;
    float sx = 0, sy = 0;
    CompassDirection side = CompassDirection::N;
    SDL_Color tint;
  } cube;
  if (this->objectGhost && !this->objectTool.empty() &&
      (this->placedObjects.tankAt(this->ghostX,this->ghostY)<0 || this->objectPreview.onWater || this->objectPreview.underIdle ||
       this->heldObjectOver()))
    if (Animation *a = this->objectPreview.art) {
      const MapTile *t = worldMap.getTile(static_cast<int>(std::floor(ghostX)), static_cast<int>(std::floor(ghostY)));
      float h = 0;
      if (t) {
        float fx = ghostX - std::floor(ghostX), fy = ghostY - std::floor(ghostY);
        float top = t->cornerHeight[CORNER_X0Y0] * (1 - fx) + t->cornerHeight[CORNER_X1Y0] * fx;
        float bottom = t->cornerHeight[CORNER_X0Y1] * (1 - fx) + t->cornerHeight[CORNER_X1Y1] * fx;
        h = top * (1 - fy) + bottom * fy;
      }
      // (over a tank: a surface thing hangs at the water's level, as it will
      // once bought - on the floor it looked, in the preview, like the thing the
      // player was about to place was going to sink to the bottom)
      const int ghostEx = this->fences.exhibitAt(static_cast<int>(std::floor(ghostX)), static_cast<int>(std::floor(ghostY)));
      if (const Fences::Exhibit *ge = ghostEx >= 0 ? this->fences.exhibit(ghostEx) : nullptr)
        if (ge->tank && (this->objectPreview.onWater || this->objectPreview.underIdle))
          h = ge->level > -1e8f ? ge->level : ge->floorHeight+this->fences.waterLevel(*ge);
      float sx, sy, depth;
      worldRenderer.worldToScreenF(ghostX, ghostY, h, sx, sy, depth);
      float angle = ghostFacing * 3.14159265f / 4.0f;
      SDL_Color tint = ghostFit == Fences::Fit::Ok && !ghostPoor ? Animation::kFits : Animation::kRefused;
      fenceArt.push_back({depth, sx, sy, a, worldRenderer.screenSide(std::sin(angle), -std::cos(angle)), tint, true});
      fenceArt.back().over = this->heldObjectOver();
      // zoo.exe 0x4df7e8: a held thing whose type is cUsesPlacementCube gets a
      // wire box (0x609ae0 / 0x60a2e2 its back, 0x609ee1 / 0x60a5da its front;
      // the objects/3dgrid bottom and mid art, loaded by uiSettingsLoad
      // 0x51f80c): its placement footprint (slot 0x98: cPlacementFootprintX/Y,
      // the orca ball's 1 x 4 tiles - measured 2026-12-20), from cHeight (slot 0xe4) above
      // it down to cDepth (type +0x68) below it, 16 px a unit
      const TankFlags &tf = this->tankFlagsOf(this->objectTool);
      if (tf.cube) {
        auto [fx, fy] = this->footprintOf(this->objectTool);
        if (tf.placeX > 0)
          fx = tf.placeX;
        if (tf.placeY > 0)
          fy = tf.placeY;
        if ((ghostFacing & 6) == 2 || (ghostFacing & 6) == 6)
          std::swap(fx, fy);
        const float hx = fx / 4.0f, hy = fy / 4.0f;
        const float px[4] = {ghostX - hx, ghostX + hx, ghostX + hx, ghostX - hx};
        const float py[4] = {ghostY - hy, ghostY - hy, ghostY + hy, ghostY + hy};
        for (int k = 0; k < 4; k++) {
          float d;
          worldRenderer.worldToScreenF(px[k], py[k], h + tf.height, cube.top[k].x, cube.top[k].y, cube.depth[k]);
          worldRenderer.worldToScreenF(px[k], py[k], h - tf.depth, cube.bottom[k].x, cube.bottom[k].y, d);
        }
        // measured 2026-12-20 (an orca ball held in the original): its lines
        // (127,239,127) where it can go and (239,127,127) where it can't (the
        // view's +0x500 green 0,200,0 and +0x504 red 225,0,0 - 0x4d402c -
        // blended over the art's white)
        cube.line = ghostFit == Fences::Fit::Ok && !ghostPoor ? SDL_Color{127, 239, 127, 255}
                                                              : SDL_Color{239, 127, 127, 255};
        cube.art = a;
        cube.sx = sx;
        cube.sy = sy;
        cube.side = worldRenderer.screenSide(std::sin(angle), -std::cos(angle));
        cube.tint = tint;
        cube.on = true;
      }
    }
  // (one held where it can't go, or a big one: after the world, Fences::heldOver)
  std::vector<Fences::Drawable> heldArt;
  for (auto it = fenceArt.begin(); it != fenceArt.end();)
    if (it->over)
      heldArt.push_back(*it), it = fenceArt.erase(it);
    else
      ++it;
  // (who stands on which side of the fences in their columns)
  {FrameProfile::Scope profile("fence ordering");
    SDL_Rect seen;
    SDL_GetRenderViewport(renderer, &seen);
    this->fences.sideOfFences(fenceArt, worldRenderer, static_cast<float>(seen.w), static_cast<float>(seen.h));
  }
  {FrameProfile::Scope profile("objects draw");placedObjects.draw(renderer, worldRenderer, worldMap, fenceArt, [this](float x, float y) {
    return Features::elevatedPaths &&
           this->walkways.at(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))) != nullptr;
  });}
  // (debug) footprints
  if (this->debugFootprints)
    for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
      if (o.fence || !o.bought)
        continue;
      auto [fx, fy] = this->footprintOf(PlacedObjects::fileOf(o));
      if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
        std::swap(fx, fy);
      float hx = fx / 4.0f, hy = fy / 4.0f;
      const float px[5] = {o.x - hx, o.x + hx, o.x + hx, o.x - hx, o.x - hx};
      const float py[5] = {o.y - hy, o.y - hy, o.y + hy, o.y + hy, o.y - hy};
      SDL_SetRenderDrawColor(renderer, 255, 0, 255, 255);
      float gz = 0;
      if (const MapTile *t = this->worldMap.getTile(static_cast<int>(std::floor(o.x)), static_cast<int>(std::floor(o.y))))
        gz = static_cast<float>(t->cornerHeight[0]);
      for (int k = 0; k < 4; k++) {
        float ax, ay, bx, by, d;
        worldRenderer.worldToScreenF(px[k], py[k], gz, ax, ay, d);
        worldRenderer.worldToScreenF(px[k + 1], py[k + 1], gz, bx, by, d);
        SDL_RenderLine(renderer, ax, ay, bx, by);
      }
    }
  // Staff up on the decks, sorted in with them
  std::stable_sort(deckArt.begin(), deckArt.end(),
                   [](const Fences::Drawable &a, const Fences::Drawable &b) { return a.depth < b.depth; });
  for (Fences::Drawable &d : deckArt) {
    if (d.custom)
      d.custom(renderer);
    else if (d.art)
      d.art->drawAnchored(renderer, d.sx, d.sy, d.side, d.tinted ? &d.tint : nullptr, d.frame);
  }
  // The path tool's walkway under the cursor, lit over its deck
  if (this->deckOverlay.size() == 4) {
    int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    ZT_RenderGeometry(renderer, nullptr, this->deckOverlay.data(), 4, idx, 6);
  }
  this->deckOverlay.clear();
  this->drawBrush(renderer);
  // The path tool's tiles, over everything: under the objects, a tank's
  // ground drawn again in front of it and the fences hid them, and a path
  // being laid there looked refused
  this->drawPathPreview(renderer, nullptr);
  // (debug) over the objects, so blocked tiles under rocks show
  if (this->debugPaths)
    this->drawPathDebug(renderer);

  // Render entities layer (same zoom-centred origin as the terrain)
  // Birds over the map's objects
  ambient.drawFlyers(renderer, worldRenderer, worldMap);

  entityManager.draw(renderer, cam.x, cam.y,
                     static_cast<int>(cam.screenCenterX / zoom),
                     static_cast<int>(cam.screenCenterY / zoom));

  // zoo.exe 0x4df7e8: the held things drawn after the world, each with a
  // placement cube as: the cube's back, the thing, the cube's front - over
  // everything (the tank's walls too)
  if (!cube.on && !heldArt.empty()) {
    std::stable_sort(heldArt.begin(), heldArt.end(),
                     [](const Fences::Drawable &a, const Fences::Drawable &b) { return a.depth < b.depth; });
    for (const Fences::Drawable &d : heldArt)
      if (d.art) {
        // (half a fence piece: its own columns, in whole device pixels, as
        // PlacedObjects::draw)
        float sxScale = 1, syScale = 1;
        SDL_GetRenderScale(renderer, &sxScale, &syScale);
        SDL_Rect oldClip;
        const bool hadClip = SDL_RenderClipEnabled(renderer);
        auto deviceClip = [&](const SDL_Rect *r) {
          SDL_SetRenderScale(renderer, 1.0f, 1.0f);
          SDL_SetRenderClipRect(renderer, r);
          SDL_SetRenderScale(renderer, sxScale, syScale);
        };
        if (d.clip) {
          SDL_SetRenderScale(renderer, 1.0f, 1.0f);
          SDL_GetRenderClipRect(renderer, &oldClip);
          SDL_SetRenderScale(renderer, sxScale, syScale);
          const int x0 = d.clipX0 < -1e8f ? -1000000 : static_cast<int>(std::lround(d.clipX0 * sxScale));
          const int x1 = d.clipX1 > 1e8f ? 1000000 : static_cast<int>(std::lround(d.clipX1 * sxScale));
          SDL_Rect r = {x0, -1000000, x1 - x0, 2000000};
          SDL_Rect both;
          if (r.w <= 0 || (hadClip && !SDL_GetRectIntersection(&r, &oldClip, &both)))
            continue;
          deviceClip(hadClip ? &both : &r);
        }
        d.art->drawAnchored(renderer, d.sx, d.sy, d.side, &d.tint, d.frame);
        if (d.clip)
          deviceClip(hadClip ? &oldClip : nullptr);
      }
  }
  if (cube.on) {
    int back = 0, front = 0;
    for (int k = 1; k < 4; k++) {
      if (cube.depth[k] < cube.depth[back])
        back = k;
      if (cube.depth[k] > cube.depth[front])
        front = k;
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer, cube.line.r, cube.line.g, cube.line.b, 255);
    // (2 px lines, as the art's: bottom's edges 4 px a row, mid's posts 2 px wide)
    auto edges = [&](int k) { // the top and bottom edges at corner k
      for (const SDL_FPoint *f : {cube.top, cube.bottom})
        for (int n : {(k + 1) % 4, (k + 3) % 4})
          for (float dy : {0.0f, 1.0f})
            SDL_RenderLine(renderer, std::round(f[k].x), std::round(f[k].y) + dy, std::round(f[n].x),
                           std::round(f[n].y) + dy);
    };
    auto post = [&](int k) {
      for (float dx : {0.0f, 1.0f})
        SDL_RenderLine(renderer, std::round(cube.top[k].x) + dx, std::round(cube.top[k].y),
                       std::round(cube.bottom[k].x) + dx, std::round(cube.bottom[k].y));
    };
    edges(back);
    for (int k = 0; k < 4; k++)
      if (k != front)
        post(k);
    cube.art->drawAnchored(renderer, cube.sx, cube.sy, cube.side, &cube.tint, -1);
    edges(front);
    post(front);
  }

  if (gpuFsr)
    GpuFsr::endLayer(renderer, GpuFsr::Layer::World, view.w / zoom,
                     view.h / zoom, false, &view);
  if (shrink) {
    int level = 0, w = fullW, h = fullH;
    while (w / 2 >= view.w && h / 2 >= view.h && level + 1 < kShrinkLevels &&
           shrinkTarget(renderer, level + 1, w / 2, h / 2)) {
      SDL_SetRenderTarget(renderer, this->shrinkLayers[level + 1].tex);
      SDL_SetRenderViewport(renderer, nullptr);
      ZT_RenderCopy(renderer, this->shrinkLayers[level].tex, nullptr, nullptr);
      level++;
      w /= 2;
      h /= 2;
    }
    SDL_SetRenderTarget(renderer, savedTarget);
    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    SDL_SetRenderViewport(renderer, nullptr);
    SDL_Rect src = {0, 0, w, h};
    ZT_RenderCopy(renderer, this->shrinkLayers[level].tex, &src, &view);
  }

  // Reset
  SDL_SetRenderScale(renderer, 1.0f, 1.0f);
  SDL_SetRenderViewport(renderer, nullptr);
  // addition: after the world's FSR/shrink resolve, before the HUD. Lighting
  // uses the world viewport rather than tinting the whole window or its UI.
  if (Features::dayNightLighting) {
    FrameProfile::Scope profile("lighting composite");
    lighting.composite(renderer, worldRenderer, worldMap, view);
    lighting.drawEmission(renderer,worldRenderer,view);
  }
  // addition (Features::celebrations): the zoo's birthday fireworks, over the
  // lit world so they glow at night, under the HUD
  Celebrations::drawFireworks(renderer, view);
  RenderSettings::worldZoomedIn = false;
  RenderSettings::relightWorld=false;
  RenderSettings::fluorescence={};
  RenderSettings::artScaleMode = lookWas;
  cam.zoom = userZoom;
  beginTankAnimalFrame(false);
}

// Laying fence: the grid line under each piece of it, green where it can
// go and red where it can't, and (as the original) the tile under the
// cursor outlined
// The path tool's tiles (green / orange / red). only: just those tiles - the
// ground a tank draws again in front of itself covered them (paths near a
// tank looked refused, 4-5 tiles out), so they're drawn again after it
void World::drawPathPreview(SDL_Renderer *renderer, const std::set<std::pair<int, int>> *only) {
  if (this->pathTool.empty())
    return;
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    for (auto &p : this->pathPreview) {
      auto [x, y] = p.first;
      if (only && !only->count({x, y}))
        continue;
      if (this->line.active || this->smartPlan) {
        bool ground = false;
        for (const DeckPreview &d : this->deckPreview)
          if (d.x == x && d.y == y)
            ground = d.ground;
        if (!ground)
          continue;
      }
      const MapTile *t = this->worldMap.getTile(x, y);
      if (!t)
        continue;
      const float cx[4] = {0, 1, 1, 0}, cy[4] = {0, 0, 1, 1};
      const int ci[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X1Y1, CORNER_X0Y1};
      ZT_Vertex v[4];
      // (measured: the tile filled green or orange, nearly solid)
      SDL_Color c = p.second == Fences::Fit::Ok         ? SDL_Color{49, 150, 24, 225}
                    : p.second == Fences::Fit::InTheWay ? SDL_Color{165, 97, 24, 225}
                                                        : SDL_Color{170, 30, 24, 225};
      for (int i = 0; i < 4; i++) {
        float sx, sy, d;
        this->worldRenderer.worldToScreenF(x + cx[i], y + cy[i],
                                           static_cast<float>(t->cornerHeight[ci[i]]), sx, sy, d);
        v[i] = {{sx, sy}, c, {0, 0}};
      }
      int idx[6] = {0, 1, 2, 0, 2, 3};
      ZT_RenderGeometry(renderer, nullptr, v, 4, idx, 6);
    }
}

void World::drawBulldozePath(SDL_Renderer *renderer) {
  std::vector<std::pair<int, int>> tiles = this->dragPaths;
  if (this->bulldozePath.first >= 0)
    tiles.push_back(this->bulldozePath);
  for (const auto &[x, y] : tiles)
  if (this->bulldozer) {
    if (const MapTile *t = this->worldMap.getTile(x, y)) {
      const float cx[4] = {0, 1, 1, 0}, cy[4] = {0, 0, 1, 1};
      const int ci[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X1Y1, CORNER_X0Y1};
      ZT_Vertex v[4];
      for (int i = 0; i < 4; i++) {
        float sx, sy, d;
        this->worldRenderer.worldToScreenF(x + cx[i], y + cy[i],
                                           static_cast<float>(t->cornerHeight[ci[i]]), sx, sy, d);
        v[i] = {{sx, sy}, SDL_Color{230, 40, 20, 150}, {0, 0}};
      }
      int idx[6] = {0, 1, 2, 0, 2, 3};
      SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
      ZT_RenderGeometry(renderer, nullptr, v, 4, idx, 6);
    }
  }
}

void World::drawToolOverlay(SDL_Renderer *renderer) {
  // The bulldozer's drag: its rectangle's tiles outlined green, its paths
  // red (watched in the original, 2026-11-06)
  if (this->bulldozer && this->bulldozeDrag.dragging) {
    this->drawBulldozePath(renderer);
    const int x0 = std::min(this->bulldozeDrag.tx0, this->bulldozeDrag.tx1),
              x1 = std::max(this->bulldozeDrag.tx0, this->bulldozeDrag.tx1),
              y0 = std::min(this->bulldozeDrag.ty0, this->bulldozeDrag.ty1),
              y1 = std::max(this->bulldozeDrag.ty0, this->bulldozeDrag.ty1);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 60, 230, 120, 230);
    const float cx[5] = {0, 1, 1, 0, 0}, cy[5] = {0, 0, 1, 1, 0};
    const int ci[5] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X1Y1, CORNER_X0Y1, CORNER_X0Y0};
    for (int ty = y0; ty <= y1; ty++)
      for (int tx = x0; tx <= x1; tx++)
        if (const MapTile *t = this->worldMap.getTile(tx, ty)) {
          SDL_FPoint pts[5];
          for (int i = 0; i < 5; i++) {
            float sx, sy, d;
            this->worldRenderer.worldToScreenF(tx + cx[i], ty + cy[i], static_cast<float>(t->cornerHeight[ci[i]]), sx, sy, d);
            pts[i] = {sx, sy};
          }
          SDL_RenderLines(renderer, pts, 5);
        }
    return;
  }
  // The bulldozer's path tile: red (measured from the original)
  if (this->bulldozer && this->bulldozePath.first >= 0) {
    this->drawBulldozePath(renderer);
    return;
  }
  const bool filter = this->filterTool && this->fences.previewFilterX >= 0;
  if (!this->pathTool.empty()) {
    // The tiles a path would go on: green, red where it can't
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    // Over a walkway: its deck lit, at its height
    if (!this->pathDragging && !this->line.active && this->hoverDeck.first >= 0)
      if (const Walkways::Deck *dk = this->walkways.at(this->hoverDeck.first, this->hoverDeck.second)) {
        const float cx[4] = {0, 1, 1, 0}, cy[4] = {0, 0, 1, 1};
        const int ci[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X1Y1, CORNER_X0Y1};
        ZT_Vertex v[4];
        for (int i = 0; i < 4; i++) {
          float sx, sy, d;
          this->worldRenderer.worldToScreenF(this->hoverDeck.first + cx[i], this->hoverDeck.second + cy[i],
                                             dk->h[ci[i]] + 0.05f, sx, sy, d);
          v[i] = {{sx, sy}, SDL_Color{49, 150, 24, 200}, {0, 0}};
        }
        int idx[6] = {0, 1, 2, 0, 2, 3};
        this->deckOverlay.assign(v, v + 4);
        (void)idx;
      }
    return; // (its tiles: drawPathPreview, over everything, at the end)
  }
  if (!filter && (this->fenceTool < 0 || this->hoverTileX < 0))
    return;
  auto corner = [&](int vx, int vy) {
    // The ground's height at a grid point: the tiles touching it agree on
    // flat ground; on a cliff, the highest
    int h = INT32_MIN;
    for (int dy = -1; dy <= 0; dy++)
      for (int dx = -1; dx <= 0; dx++)
        if (const MapTile *t = this->worldMap.getTile(vx + dx, vy + dy)) {
          static const int index[4] = {CORNER_X1Y1, CORNER_X0Y1, CORNER_X1Y0, CORNER_X0Y0};
          h = std::max(h, t->cornerHeight[index[(dx + 1) + (dy + 1) * 2]]);
        }
    float sx, sy, depth;
    this->worldRenderer.worldToScreenF(static_cast<float>(vx), static_cast<float>(vy),
                                       static_cast<float>(h == INT32_MIN ? 0 : h), sx, sy,
                                       depth);
    return SDL_FPoint{sx, sy};
  };
  auto line = [&](SDL_FPoint a, SDL_FPoint b) {
    SDL_RenderLine(renderer, a.x, a.y, b.x, b.y);
    SDL_RenderLine(renderer, a.x, a.y + 1, b.x, b.y + 1);
  };
  // Green: it can go; red: not there at all; orange: something's in the way
  auto colour = [&](Fences::Fit f) {
    if (f == Fences::Fit::Ok)
      SDL_SetRenderDrawColor(renderer, 71, 198, 110, 255);
    else if (f == Fences::Fit::Outside)
      SDL_SetRenderDrawColor(renderer, 230, 50, 40, 255);
    else
      SDL_SetRenderDrawColor(renderer, 235, 150, 35, 255);
  };
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  for (const auto &p : filter ? decltype(this->fences.preview){} : this->fences.preview) {
    const Fences::Edge &e = p.first;
    colour(p.second ? Fences::Fit::Ok : this->fences.fit(e, this->worldMap));
    // (over a fence it replaces: entityoverwritecolor, zoo.exe 0x4df7eb)
    if (p.second && this->fences.at(e))
      SDL_SetRenderDrawColor(renderer, 225, 112, 0, 255);
    line(corner(e.x, e.y), corner(e.alongX ? e.x + 1 : e.x, e.alongX ? e.y : e.y + 1));
  }
  if (filter) {
    // The filter's footprint, in its colour
    const Fences::FilterType &k = this->fences.filterType();
    int x = this->fences.previewFilterX, y = this->fences.previewFilterY;
    colour(this->fences.previewFilterFit);
    SDL_FPoint a = corner(x, y), b = corner(x + k.footprintX, y),
               c = corner(x + k.footprintX, y + k.footprintY), d = corner(x, y + k.footprintY);
    line(a, b);
    line(b, c);
    line(c, d);
    line(d, a);
    return;
  }
  if (!this->dragging || !this->dragMoved) {
    int x = this->hoverTileX, y = this->hoverTileY;
    colour(this->hoverTileFit);
    SDL_FPoint a = corner(x, y), b = corner(x + 1, y), c = corner(x + 1, y + 1),
               d = corner(x, y + 1);
    line(a, b);
    line(b, c);
    line(c, d);
    line(d, a);
  }
}

void World::setCameraPosition(int x, int y) {
  Camera &cam = worldRenderer.getCamera();
  cam.x = x;
  cam.y = y;
}

void World::getCameraPosition(int &x, int &y) const {
  const Camera &cam = const_cast<World *>(this)->worldRenderer.getCamera();
  x = cam.x;
  y = cam.y;
}

// ============================================================================
// IN-GAME HUD HOOKS
// ============================================================================

void World::rotateView(int steps) {
  // The spot on the ground under the middle of the view (as drawn, hills
  // and all) stays there after rotating. Off the map's edge, the nearest
  // spot on the map.
  float wx, wy;
  if (!this->pick(this->viewRect.x + this->viewRect.w / 2, this->viewRect.y + this->viewRect.h / 2, wx, wy)) {
    float u, v;
    worldRenderer.getViewCentre(u, v);
    int fu = static_cast<int>(std::floor(u)), fv = static_cast<int>(std::floor(v));
    int x00, y00, x10, y10, x01, y01;
    worldRenderer.viewToWorldVertex(fu, fv, x00, y00);
    worldRenderer.viewToWorldVertex(fu + 1, fv, x10, y10);
    worldRenderer.viewToWorldVertex(fu, fv + 1, x01, y01);
    float a = u - fu, b = v - fv;
    wx = x00 + (x10 - x00) * a + (x01 - x00) * b;
    wy = y00 + (y10 - y00) * a + (y01 - y00) * b;
  }
  wx = std::clamp(wx, 0.5f, this->worldMap.getWidth() - 0.5f);
  wy = std::clamp(wy, 0.5f, this->worldMap.getHeight() - 0.5f);
  worldRenderer.rotateView(steps);
  this->centreOn(wx, wy);
  // ours: (not measured in the original) a thing held is shown again at the
  // cursor, which the turned view has put over other ground - it stayed where
  // it was on the ground, away from the cursor, until the mouse next moved
  if (this->objectGhost && !this->objectTool.empty() && this->lastMouseX >= 0)
    this->mouseMove(this->lastMouseX, this->lastMouseY);
}

void World::zoomStep(int direction) {
  Camera &cam = worldRenderer.getCamera();
  float zoom = direction > 0 ? cam.zoom * 2.0f : cam.zoom * 0.5f;
  // (the HUD's half, normal and double: zoom.exe 0x4b081b, 0x4b0779)
  cam.zoom = std::clamp(zoom, 0.5f, 2.0f);
  g_ZoomLevel = cam.zoom;
}

// Each tile's colour on the small map (zoo.exe 0x4445ca -> 0x48ff22), named in
// ui/miniclr.cfg (a name it hasn't is black, as Waterfall): its terrain's, or
// its tank's (showtank, else by its salt: 0x18c); over it, first found, staff
// of any kind (keeper), an animal, an entrance piece (fgate: tile +0x10's
// type 6002, 6430 or 6483), a fence on the tile's own side (tile +0x14:
// zoowall, else tankwall, else the ground 16 darker with a path, 16 lighter
// and less blue without), a path (16 darker), an exhibit's ground (32
// greener); then 4 lighter for each height unit (tile +0x3c). Guests,
// buildings and scenery aren't shown, though the file has colours for some.
void World::miniMapColours() {
  const int W = worldMap.getWidth(), H = worldMap.getHeight();
  if (this->miniColour.empty())
    if (IniReader *ini = resourceManager->getIniReader("ui/miniclr.cfg")) {
      auto read = [&](const std::string &name) {
        const std::vector<std::string> v = ini->getList(name, "color");
        this->miniColour[name] = v.size() < 3 ? std::array<int, 3>{0, 0, 0}
                                              : std::array<int, 3>{std::atoi(v[0].c_str()), std::atoi(v[1].c_str()),
                                                                   std::atoi(v[2].c_str())};
      };
      for (const char *n : {"fgate", "zoowall", "tankwall", "animal", "keeper", "freshtank", "salttank", "showtank", "ScreenView"})
        read(n);
      for (int t = 0; t < 32; t++)
        if (const std::string n = SpriteDatabase::get().getTerrainName(t); !n.empty())
          read(n);
      delete ini;
    }
  enum { Keeper = 1, AnimalOn = 2, Gate = 4, ZooWall = 8, TankWall = 16, AnyFence = 32 };
  std::vector<uint8_t> on(static_cast<size_t>(W) * H, 0);
  auto mark = [&](int x, int y, int what) {
    if (x >= 0 && y >= 0 && x < W && y < H)
      on[static_cast<size_t>(y) * W + x] |= static_cast<uint8_t>(what);
  };
  for (const Staff::Member &m : this->staff.members())
    if (m.id != this->staff.carried)
      mark(static_cast<int>(std::floor(m.x)), static_cast<int>(std::floor(m.y)), Keeper);
  for (const Animals::Member &m : this->animals.members())
    if (m.id != this->animals.carried)
      for (const auto &[x, y] : this->animals.mapTiles(m))
        mark(x, y, AnimalOn);
  for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
    if (o.fence || !this->fences.isZooGate(o.typeName))
      continue;
    std::pair<int, int> fp = this->placedObjects.footprintOf(o);
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(fp.first, fp.second);
    const float hx = std::max(fp.first, 1) / 4.0f, hy = std::max(fp.second, 1) / 4.0f;
    for (int y = static_cast<int>(std::floor(o.y - hy + 0.01f)); y <= static_cast<int>(std::floor(o.y + hy - 0.01f)); y++)
      for (int x = static_cast<int>(std::floor(o.x - hx + 0.01f)); x <= static_cast<int>(std::floor(o.x + hx - 0.01f)); x++)
        mark(x, y, Gate);
  }
  for (const auto *list : {&this->fences.pieces(), &this->fences.piecesBehind()})
    for (const auto &[e, p] : *list) {
      const auto &t = this->fences.types()[p.type];
      mark(p.ownerX, p.ownerY, AnyFence | (t.zooWall ? ZooWall : 0) | (t.tank ? TankWall : 0));
    }
  using Colour = std::array<int, 3>;
  Colour ground[32];
  for (int t = 0; t < 32; t++)
    ground[t] = this->miniColour[SpriteDatabase::get().getTerrainName(t)];
  const Colour keeper = this->miniColour["keeper"], animal = this->miniColour["animal"], gate = this->miniColour["fgate"],
               zooWall = this->miniColour["zoowall"], tankWall = this->miniColour["tankwall"],
               show = this->miniColour["showtank"], salt = this->miniColour["salttank"], fresh = this->miniColour["freshtank"];
  this->miniTiles.assign(static_cast<size_t>(W) * H, 0);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      const MapTile *tile = worldMap.getTile(x, y);
      const Fences::Exhibit *ex = this->fences.exhibit(this->fences.exhibitAt(x, y));
      Colour col = ex && ex->tank ? (ex->show ? show : ex->salt ? salt : fresh) : ground[tile->terrainType & 31];
      auto shift = [&](int r, int g, int b) {
        const int d[3] = {r, g, b};
        for (int k = 0; k < 3; k++)
          col[k] = std::clamp(col[k] + d[k], 0, 255);
      };
      const int here = on[static_cast<size_t>(y) * W + x];
      const bool path = worldMap.getPathType(x, y) >= 0;
      if (here & Keeper)
        col = keeper;
      else if (here & AnimalOn)
        col = animal;
      else if (here & Gate)
        col = gate;
      else if (here & ZooWall)
        col = zooWall;
      else if (here & TankWall)
        col = tankWall;
      else if (path)
        shift(-16, -16, -16);
      else if (here & AnyFence)
        shift(16, 16, -16);
      else if (ex && !ex->tank)
        shift(-32, 32, -32);
      const int lift = tile->height * 4;
      shift(lift, lift, lift);
      this->miniTiles[static_cast<size_t>(y) * W + x] = 0xff000000u | (col[2] << 16) | (col[1] << 8) | col[0];
    }
}

// Which tile of the turned map is drawn at each place on the small map, and
// where (zoo.exe 0x4d4f0b: half as many tiles across as the box is wide, as
// many down as it's high - 69 x 69 - the first at its left, half way down).
// Counted along the turned map's own sides, x to the right and down, y to the
// right and up on the small map; a turned map is one tile further along each
// side counted backwards (0x44458a takes from the size, not size - 1), so its
// first line there is off the map: black.
static void miniTilePlace(int h, int firstI, int firstJ, int i, int j, int &px, int &py) {
  px = i + j - firstI - firstJ;
  py = (h - 1) / 2 + ((i - j) >> 1) - ((firstI - firstJ) >> 1);
}
bool World::miniTileAt(int i, int j, int &x, int &y) const {
  const int r = worldRenderer.getViewRotation();
  int U, V;
  worldRenderer.getViewSize(U, V);
  return worldRenderer.viewTileToWorld(i - (r == 1 || r == 2 ? 1 : 0), V - 1 - (j - (r == 3 || r == 2 ? 1 : 0)), x, y);
}

// The small map's first tile shown (zoo.exe 0x4aff88): the view's middle in
// its middle, held at the map's sides
void World::miniMapWindow(int w, int h, int &firstI, int &firstJ, int &midI, int &midJ) const {
  const int r = worldRenderer.getViewRotation();
  int U, V;
  worldRenderer.getViewSize(U, V);
  float u, v;
  worldRenderer.getViewCentre(u, v);
  midI = static_cast<int>(std::floor(u)) + (r == 1 || r == 2 ? 1 : 0);
  midJ = V - 1 - static_cast<int>(std::floor(v)) + (r == 3 || r == 2 ? 1 : 0);
  const int across = w / 2, down = h;
  firstJ = std::max(0, std::min(midJ, V - across / 2 - 1) - across / 2);
  firstI = std::max(0, std::min(midI, U - down / 2 - 1) - down / 2);
}

void World::drawMiniMap(SDL_Renderer *renderer, const SDL_Rect &box) {
  if (worldMap.getWidth() == 0 || box.w <= 0 || box.h <= 0)
    return;
  int firstI, firstJ, midI, midJ;
  this->miniMapWindow(box.w, box.h, firstI, firstJ, midI, midJ);
  // What is on screen: the view's size in tiles (its pixels / 64 and 32,
  // halved zoomed in and doubled zoomed out - zoo.exe 0x4aff88), a box in
  // the [ScreenView] colour. ours: never bigger than at the original's
  // furthest zoom out (the mouse wheel goes to a tenth)
  const Camera &cam = worldRenderer.getCamera();
  const float zoom = std::max(cam.zoom > 0 ? cam.zoom : 1.0f, 0.5f);
  const int halfW = static_cast<int>(static_cast<int>(outputW / this->viewScale / 64) / zoom) / 2;
  const int halfH = static_cast<int>(static_cast<int>(outputH / this->viewScale / 32) / zoom) / 2;
  // The colours are worked out again whenever the view moves (zoo.exe
  // 0x4aff88) and on a timer (0x491120, every [UI] minimapUpdate ms). ours:
  // the timer's second - no zoo.ini has minimapUpdate and nothing sets it
  // first, so the original's is whatever was in memory (measured: 19 days)
  const uint64_t now = SDL_GetTicks();
  const std::array<int, 7> shown = {firstI, firstJ, midI, midJ, halfW, halfH, worldRenderer.getViewRotation()};
  const bool stale = shown != this->miniMapShown || this->miniTiles.size() != static_cast<size_t>(worldMap.getWidth()) * worldMap.getHeight() ||
                     miniMapGeneration != worldMap.getGeneration() || now - this->miniMapAt >= 1000;
  if (stale) {
    this->miniMapColours();
    this->miniMapAt = now;
    miniMapGeneration = worldMap.getGeneration();
  }
  if (miniMapTexture && (miniMapW != box.w || miniMapH != box.h)) {
    SDL_DestroyTexture(miniMapTexture);
    miniMapTexture = nullptr;
  }
  if (stale || !miniMapTexture) {
    miniMapW = box.w;
    miniMapH = box.h;
    this->miniMapShown = shown;
    const std::vector<uint32_t> px = this->miniMapPicture(box.w, box.h, halfW, halfH);
    if (!miniMapTexture) {
      miniMapTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, box.w, box.h);
      if (miniMapTexture) {
        SDL_SetTextureBlendMode(miniMapTexture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(miniMapTexture, SDL_SCALEMODE_NEAREST);
      }
    }
    if (miniMapTexture)
      SDL_UpdateTexture(miniMapTexture, nullptr, px.data(), box.w * 4);
  }
  if (miniMapTexture)
    ZT_RenderCopy(renderer, miniMapTexture, nullptr, &box);
}

// The small map's pixels (zoo.exe 0x490c95): a pixel for each tile of the
// window, those on the view's box's lines in its colour. A side of the box
// with no tile of the map along it isn't drawn (0x4aff88).
std::vector<uint32_t> World::miniMapPicture(int w, int h, int halfW, int halfH) {
  std::vector<uint32_t> px(static_cast<size_t>(w) * h, 0);
  int firstI, firstJ, midI, midJ, U, V;
  this->miniMapWindow(w, h, firstI, firstJ, midI, midJ);
  worldRenderer.getViewSize(U, V);
  // (sides in tiles from the map's first: across i + j, down i - j)
  const int mid = midI + midJ, drop = midI - midJ;
  auto across = [&](int s) { return s >= 0 && s <= U + V - 2; };
  auto down = [&](int d) { return d > -V && d < U; };
  int left = mid - 2 * halfW, right = mid + 2 * halfW, top = drop - 2 * halfH, bottom = drop + 2 * halfH;
  const bool hasLeft = across(left), hasRight = across(right), hasTop = down(top), hasBottom = down(bottom);
  const std::array<int, 3> &sv = this->miniColour["ScreenView"];
  const uint32_t line = 0xff000000u | (sv[2] << 16) | (sv[1] << 8) | sv[0];
  top >>= 1, bottom >>= 1;
  for (int a = 0; a < std::min(h, U); a++)
    for (int b = 0; b < std::min(w / 2, V); b++) {
      const int i = firstI + a, j = firstJ + b;
      int x, y, sx, sy;
      miniTilePlace(h, firstI, firstJ, i, j, sx, sy);
      if (sx < 0 || sy < 0 || sx >= w || sy >= h)
        continue;
      uint32_t c = 0xff000000u;
      if (this->miniTileAt(i, j, x, y))
        c = this->miniTiles[static_cast<size_t>(y) * worldMap.getWidth() + x];
      const int s = i + j, d = (i - j) >> 1;
      const bool inDown = (!hasTop || d >= top) && (!hasBottom || d <= bottom);
      const bool inAcross = (!hasLeft || s >= left) && (!hasRight || s <= right);
      if ((((hasLeft && s == left) || (hasRight && s == right)) && inDown) ||
          (((hasTop && d == top) || (hasBottom && d == bottom)) && inAcross))
        c = line;
      px[static_cast<size_t>(sy) * w + sx] = c;
    }
  return px;
}

// A click on the small map: the view's middle to the tile drawn there, none
// off its diamond (zoo.exe 0x59bb5c)
void World::miniMapClick(float fx, float fy) {
  const int w = miniMapW, h = miniMapH;
  int firstI, firstJ, midI, midJ, U, V;
  this->miniMapWindow(w, h, firstI, firstJ, midI, midJ);
  worldRenderer.getViewSize(U, V);
  const int cx = std::min(static_cast<int>(fx * w), w - 1), cy = std::min(static_cast<int>(fy * h), h - 1);
  for (int a = 0; a < std::min(h, U); a++) {
    const int b = cx - a;
    int sx, sy, x, y;
    if (b < 0 || b >= std::min(w / 2, V))
      continue;
    miniTilePlace(h, firstI, firstJ, firstI + a, firstJ + b, sx, sy);
    if (sy != cy)
      continue;
    if (this->miniTileAt(firstI + a, firstJ + b, x, y)) {
      const int r = worldRenderer.getViewRotation();
      worldRenderer.centreViewOn(firstI + a - (r == 1 || r == 2 ? 1 : 0) + 0.5f,
                                 V - 1 - (firstJ + b - (r == 3 || r == 2 ? 1 : 0)) + 0.5f);
    }
    return;
  }
}

// ============================================================================
// FENCE TOOL AND BULLDOZER
// ============================================================================
bool World::pick(int x, int y, float &wx, float &wy) {
  // Window pixels to logical (as drawn: the view rect, then the zoom)
  const Camera &cam = worldRenderer.getCamera();
  float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
  float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
  Camera &c = worldRenderer.getCamera();
  float savedZoom = c.zoom;
  c.zoom = zoom; // the centre is in logical pixels at the drawing zoom
  bool on = worldRenderer.screenToWorld(lx, ly, worldMap, wx, wy);
  c.zoom = savedZoom;
  return on;
}

bool World::pickTankPlacement(int x,int y,const std::function<float(const Fences::Exhibit&)> &height,float &wx,float &wy) {
  bool on=this->pick(x,y,wx,wy);
  Camera &camera=this->worldRenderer.getCamera();const float saved=camera.zoom;
  const float zoom=(saved>0?saved:1.0f)*this->viewScale;
  const float lx=(x-this->viewRect.x)/zoom,ly=(y-this->viewRect.y)/zoom;
  camera.zoom=zoom;float nearest=-1e30f;
  for(const auto &tank:this->fences.exhibits()) {
    if(!tank.tank || tank.water<=0)continue;
    const float h=height(tank);float tx,ty;
    this->worldRenderer.screenToWorldAt(lx,ly,h,tx,ty);
    if(!tank.tiles.count({static_cast<int>(std::floor(tx)),static_cast<int>(std::floor(ty))}))continue;
    float sx,sy,depth;this->worldRenderer.worldToScreenF(tx,ty,h,sx,sy,depth);
    if(depth>nearest){nearest=depth;wx=tx;wy=ty;on=true;}
  }
  camera.zoom=saved;return on;
}

// ours: where a staff member of this type goes at a window point: one that
// dives on the water's surface under the pointer, as a sea animal
bool World::pickStaff(int x, int y, int type, float &wx, float &wy) {
  if (!this->staff.dives(type))
    return this->pick(x, y, wx, wy);
  return this->pickTankPlacement(x, y, [this](const Fences::Exhibit &tank) {
    return tank.level > -1e8f ? tank.level : tank.floorHeight + this->fences.waterLevel(tank);
  }, wx, wy);
}

bool World::vertexToWindow(int vx, int vy, int &x, int &y) {
  const Camera &cam = worldRenderer.getCamera();
  float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
  // The vertex's height: any tile touching it
  int h = 0;
  for (int dy = -1; dy <= 0; dy++)
    for (int dx = -1; dx <= 0; dx++)
      if (const MapTile *t = worldMap.getTile(vx + dx, vy + dy)) {
        int c = (dx == 0 ? 0 : 1) + (dy == 0 ? 0 : 2);
        static const int index[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X0Y1, CORNER_X1Y1};
        h = t->cornerHeight[index[c]];
      }
  Camera &c = worldRenderer.getCamera();
  float savedZoom = c.zoom;
  c.zoom = zoom;
  float sx, sy, depth;
  worldRenderer.worldToScreenF(static_cast<float>(vx), static_cast<float>(vy),
                               static_cast<float>(h), sx, sy, depth);
  c.zoom = savedZoom;
  x = static_cast<int>(std::lround(this->viewRect.x + sx * zoom));
  y = static_cast<int>(std::lround(this->viewRect.y + sy * zoom));
  return true;
}

void World::pointToWindow(float wx, float wy, float h, int &x, int &y) {
  const Camera &cam = worldRenderer.getCamera();
  float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
  Camera &c = worldRenderer.getCamera();
  float savedZoom = c.zoom;
  c.zoom = zoom;
  float sx, sy, depth;
  worldRenderer.worldToScreenF(wx, wy, h, sx, sy, depth);
  c.zoom = savedZoom;
  x = static_cast<int>(std::lround(this->viewRect.x + sx * zoom));
  y = static_cast<int>(std::lround(this->viewRect.y + sy * zoom));
}

bool World::pickFence(int x, int y, Fences::Edge &e, bool wholeFace) {
  const Camera &cam = worldRenderer.getCamera();
  float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
  float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
  Camera &c = worldRenderer.getCamera();
  float savedZoom = c.zoom;
  c.zoom = zoom;
  bool found = this->fences.pieceAt(lx, ly, worldRenderer, worldMap, e, wholeFace);
  c.zoom = savedZoom;
  return found;
}

// The tile edge nearest a point on the ground
bool World::pickFence(int x, int y, float &wx, float &wy) {
  if (!this->pick(x, y, wx, wy))
    return false;
  int ex = this->fences.exhibitAt(static_cast<int>(std::floor(wx)), static_cast<int>(std::floor(wy)));
  const Fences::Exhibit *t = this->fences.exhibit(ex);
  if (!t || !t->tank)
    return true;
  const Camera &cam = worldRenderer.getCamera();
  float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
  float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
  Camera &c = worldRenderer.getCamera();
  float saved = c.zoom;
  c.zoom = zoom;
  float rx, ry;
  worldRenderer.screenToWorldAt(lx, ly, static_cast<float>(t->groundHeight), rx, ry);
  c.zoom = saved;
  if (this->worldMap.getTile(static_cast<int>(std::floor(rx)), static_cast<int>(std::floor(ry)))) {
    wx = rx;
    wy = ry;
  }
  return true;
}

// The side of a tile (zoo.exe's 0 top, 2 right, 4 bottom, 6 left) as an edge
static Fences::Edge sideEdge(int tx, int ty, int side) {
  switch (side) {
  case 0: return {true, tx, ty};
  case 4: return {true, tx, ty + 1};
  case 6: return {false, tx, ty};
  default: return {false, tx + 1, ty};
  }
}

// zoo.exe zooViewMouse 0x4ded90 (0x4e04a9): the side of the tile under the
// cursor by the tile's diagonals, in 64ths: x < y: left if y <= 64 - x,
// else bottom; else top if y <= 64 - x, else right
static int sideUnder(int sx, int sy) {
  if (sx < sy)
    return sy <= 64 - sx ? 6 : 4;
  return sy <= 64 - sx ? 0 : 2;
}

Fences::Edge World::nearestEdge(float wx, float wy) const {
  const int x64 = static_cast<int>(std::lround(wx * 64)), y64 = static_cast<int>(std::lround(wy * 64));
  const int tx = static_cast<int>(std::floor(x64 / 64.0)), ty = static_cast<int>(std::floor(y64 / 64.0));
  return sideEdge(tx, ty, sideUnder(x64 - tx * 64, y64 - ty * 64));
}

void World::setFenceTool(int type) {
  this->fenceTool = type;
  // (no grid for a fence or tank wall in hand - measured 11-25, the Lab's Play
  // original, Marine Mania tutorial: Concrete Edge and Glass held and dragged
  // with no grid drawn; it shows with the terrain tools - Dinosaur Digs
  // tutorial, Modify Terrain)
  this->worldRenderer.setToolGrid(this->terrain.isActive() || !this->pathTool.empty());
  this->fences.previewType = type;
  this->fences.preview.clear();
  this->hoverPrice = -1;
  this->hoverTileX = -1;
  this->dragging = false;
  if (type >= 0)
    this->bulldozer = false;
}

// The path debug overlay: blocked tiles red; each staff member's A* tiles
// lit in its own colour, the straightened route it walks as a line, its
// goal tile outlined
void World::drawPathDebug(SDL_Renderer *renderer) {
  auto corner = [&](float vx, float vy) {
    const MapTile *t = this->worldMap.getTile(static_cast<int>(std::floor(vx)),
                                              static_cast<int>(std::floor(vy)));
    float h = t ? static_cast<float>(t->height) : 0;
    float sx, sy, d;
    this->worldRenderer.worldToScreenF(vx, vy, h, sx, sy, d);
    return SDL_FPoint{sx, sy};
  };
  auto tileQuad = [&](int x, int y, SDL_Color c) {
    SDL_FPoint p[4] = {corner(x + 0.02f, y + 0.02f), corner(x + 0.98f, y + 0.02f),
                       corner(x + 0.98f, y + 0.98f), corner(x + 0.02f, y + 0.98f)};
    ZT_Vertex v[4];
    for (int i = 0; i < 4; i++)
      v[i] = {p[i], c, {0, 0}};
    int idx[6] = {0, 1, 2, 0, 2, 3};
    ZT_RenderGeometry(renderer, nullptr, v, 4, idx, 6);
  };
  auto tileOutline = [&](int x, int y, SDL_Color c) {
    SDL_FPoint p[5] = {corner(x, y), corner(x + 1, y), corner(x + 1, y + 1), corner(x, y + 1),
                       corner(x, y)};
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
    SDL_RenderLines(renderer, p, 5);
  };
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  // What stands in the way
  for (int y = 0; y < this->index.height(); y++)
    for (int x = 0; x < this->index.width(); x++)
      if (this->index.blocked(x, y))
        tileQuad(x, y, SDL_Color{230, 40, 40, 90});
  static const SDL_Color colours[6] = {{60, 220, 255, 110}, {255, 220, 40, 110}, {120, 255, 90, 110},
                                       {255, 120, 220, 110}, {255, 150, 50, 110}, {170, 130, 255, 110}};
  for (const Staff::Member &m : this->staff.members()) {
    if (m.path.empty())
      continue;
    SDL_Color c = colours[m.id % 6];
    for (auto [x, y] : m.routeTiles)
      tileQuad(x, y, c);
    tileOutline(m.goalX, m.goalY, SDL_Color{255, 255, 255, 255});
    // The line it walks: from where it is through what's left
    std::vector<SDL_FPoint> line{corner(m.x, m.y)};
    for (size_t i = m.pathAt; i < m.path.size(); i++)
      line.push_back(corner(m.path[i].first, m.path[i].second));
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, 255);
    SDL_RenderLines(renderer, line.data(), static_cast<int>(line.size()));
    for (SDL_FPoint &p : line)
      p.y += 1;
    SDL_RenderLines(renderer, line.data(), static_cast<int>(line.size()));
  }
}

// ours: the original's world keeps everything in one list (+0x80) and its
// units in an id map, each thing put in or taken out as it comes and goes
// (worldAdd 0x410556, which then runs the thing's class slot 0x74 - a
// building's 0x45158c, a unit's 0x412c70 and 0x412cdc - and worldDelete
// 0x41e09e / worldRemove 0x41e221), found by id (worldFindById 0x41176c,
// worldFindByIdMap 0x411797) or by type key (worldFindTypeByKey 0x410d48);
// ours keeps each kind in its own list and rebuilds this tile index after
// a change
void World::reindex() {
  FrameProfile::Scope profile("index rebuild");
  this->index.rebuild(this->worldMap, this->placedObjects, this->fences, this->resourceManager);
  this->index.clearMovers();
  this->staff.addToIndex(this->index);
  this->reindexIn = 1.0f;
}

void World::setPathTool(const std::string &type, int cost) {
  if (type == this->pathTool)
    return;
  this->pathTool = type;
  this->pathCost = cost;
  if (!raisable(type))
    this->buildHeight = 0;
  this->pathPreview.clear();
  this->pathDragging = false;
  this->smartPlan = false;
  this->line = {};
  this->deckPreview.clear();
  this->hoverPrice = -1;
  this->worldRenderer.setToolGrid(!type.empty() || this->terrain.isActive());
  if (!type.empty())
    this->bulldozer = false;
}

// (a lake tile takes a path: zoo.exe zooViewMouse 0x4ded90's path branch
// and placementCheck 0x4f885e leave it placeable, priced with the dirt, and
// placeObject 0x4d9088 paints it dirt first - layPathTile)
Fences::Fit World::pathFit(int x, int y) const {
  Fences::Fit f = this->fences.tileFit(x, y, this->worldMap, true);
  if (f != Fences::Fit::Ok)
    return f;
  if (this->fences.exhibitAt(x, y) >= 0 || !this->worldMap.pathShapeOk(x, y))
    return Fences::Fit::Outside;
  if (this->index.blocked(x, y))
    return Fences::Fit::InTheWay;
  int have = this->worldMap.getPathType(x, y);
  if (have >= 0 && this->worldMap.getPathTypes()[have] == this->pathTool)
    return Fences::Fit::InTheWay;
  // Under a walkway only with headroom (three units, a walker's height)
  if (Features::elevatedPaths)
    if (const Walkways::Deck *d = this->walkways.at(x, y)) {
      const MapTile *t = this->worldMap.getTile(x, y);
      if (*std::min_element(d->h, d->h + 4) - *std::max_element(t->cornerHeight, t->cornerHeight + 4) < 3)
        return Fences::Fit::InTheWay;
    }
  return Fences::Fit::Ok;
}

// zoo.exe placementCheck 0x4f885e (the path branch, as zooViewMouse
// 0x4ded90's): the path type's price (slot 0xa4), and on a lake tile (+0x83
// & 3) the price of painting it terrain 3 (0x4dc8a4(3): the tiles it can
// paint, each the type's cost) - what placeObject is then charged
int World::pathTilePrice(int x, int y) const {
  int price = this->pathCost;
  if (this->terrain.isWater(x, y))
    price += static_cast<int>(this->terrain.typeCost(Original::pathOnLakeTerrain));
  return price;
}

// zoo.exe placeObject 0x4d9088 for a path: on a lake tile (+0x83 & 3) the
// tile painted terrain 3 first (0x5cdd85: 0x4f8fd8(terrain list + 0x90, 1)),
// recorded for Undo (kind 3, once in the group - undoListHolds 0x458b5f;
// ours: on the path's own step); then the path laid (on a path of another
// kind: that one's type changed, full price - +0x83 & 8). ours: a lake tile
// that can't be painted gets no path
int World::layPathTile(int x, int y, bool undoable) {
  const int price = this->pathTilePrice(x, y);
  UndoStep u{UndoStep::Kind::Path};
  u.x = x;
  u.y = y;
  u.pathType = this->pathTypeAt(x, y);
  u.money = static_cast<float>(price);
  if (this->terrain.isWater(x, y)) {
    const MapTile *t = this->worldMap.getTile(x, y);
    const int was = t ? t->terrainType : -1;
    if (!this->terrain.paintTile(x, y, Original::pathOnLakeTerrain))
      return 0;
    u.terrain = was;
    ZT_STEP("0x5cdd85", "A path on a lake tile: the tile painted dirt first", {"x", x}, {"y", y}, {"was", was},
            {"price", price});
  }
  this->worldMap.setPath(x, y, this->pathTool);
  if (undoable)
    this->recordUndo(u);
  return price;
}

// A path drag's tiles planned as one when the ground alone can't carry it
// (a cliff between two of them, a tile too steep, a walkway on the way):
// a height for each edge it crosses, as low as the ground allows, never
// more than a unit's change a tile and level where it turns; tiles that
// come out on the ground are path, the rest walkway (stairs where it
// climbs). Joining a walkway, it meets that walkway's edge.
void World::planSmartPath() {
  this->smartPlan = false;
  this->deckPreview.clear();
  if (!Features::elevatedPaths || !raisable(this->pathTool) || this->pathPreview.size() < 2)
    return;
  const size_t n = this->pathPreview.size();
  std::vector<std::pair<int, int>> tiles;
  for (auto &p : this->pathPreview)
    tiles.push_back(p.first);
  std::vector<int> dir(n - 1);
  for (size_t i = 0; i + 1 < n; i++) {
    int dx = tiles[i + 1].first - tiles[i].first, dy = tiles[i + 1].second - tiles[i].second;
    if (std::abs(dx) + std::abs(dy) != 1)
      return; // (not a chain of neighbours)
    dir[i] = dx > 0 ? 1 : dx < 0 ? 3 : dy > 0 ? 2 : 0;
  }
  auto groundEdge = [&](int x, int y, int d, int &a, int &b) {
    const MapTile *t = this->worldMap.getTile(x, y);
    int c0, c1;
    Walkways::edgeCorners(d, c0, c1);
    a = t ? t->cornerHeight[c0] : 0;
    b = t ? t->cornerHeight[c1] : 0;
  };
  // Needed at all? A cliff between two tiles, a tile the ground path can't
  // take, a walkway on the way
  bool needed = false;
  for (size_t i = 0; i < n && !needed; i++) {
    auto [x, y] = tiles[i];
    if (this->walkways.at(x, y) || !this->worldMap.pathShapeOk(x, y))
      needed = true;
    if (i + 1 < n) {
      int a, b, p, q;
      groundEdge(x, y, dir[i], a, b);
      groundEdge(tiles[i + 1].first, tiles[i + 1].second, (dir[i] + 2) & 3, p, q);
      if (a != p || b != q)
        needed = true;
    }
  }
  if (!needed)
    return;
  // Edges: E[0] the first tile's back, E[i] between tiles i - 1 and i,
  // E[n] the last tile's front. Lower bounds from the ground either side;
  // a walkway on the way fixes its edges.
  const int back = (dir[0] + 2) & 3;
  std::vector<int> lo(n + 1, INT32_MIN), fixedAt(n + 1, INT32_MIN);
  std::vector<bool> bad(n, false);
  auto entryDir = [&](size_t i) { return i == 0 ? back : (dir[i - 1] + 2) & 3; };
  auto exitDir = [&](size_t i) { return i + 1 < n ? dir[i] : dir[n - 2]; };
  for (size_t i = 0; i < n; i++) {
    auto [x, y] = tiles[i];
    int a, b;
    groundEdge(x, y, entryDir(i), a, b);
    lo[i] = std::max(lo[i], std::max(a, b));
    groundEdge(x, y, exitDir(i), a, b);
    lo[i + 1] = std::max(lo[i + 1], std::max(a, b));
    if (this->walkways.at(x, y)) {
      for (int k = 0; k < 2; k++) {
        int e0, e1;
        this->walkways.edgeHeights(x, y, k == 0 ? entryDir(i) : exitDir(i), e0, e1);
        size_t edge = k == 0 ? i : i + 1;
        if (e0 != e1 || (fixedAt[edge] != INT32_MIN && fixedAt[edge] != e0))
          bad[i] = true;
        fixedAt[edge] = e0;
      }
    }
  }
  std::vector<int> E(n + 1);
  for (size_t i = 0; i <= n; i++)
    E[i] = fixedAt[i] != INT32_MIN ? fixedAt[i] : lo[i];
  // Raised only as far as needed: a unit a tile at most, level at turns
  for (size_t pass = 0; pass < 4 * n + 8; pass++) {
    bool changed = false;
    for (size_t i = 0; i <= n; i++) {
      int want = E[i];
      if (i > 0)
        want = std::max(want, E[i - 1] - 1);
      if (i < n)
        want = std::max(want, E[i + 1] - 1);
      if (want != E[i] && fixedAt[i] == INT32_MIN) {
        E[i] = want;
        changed = true;
      }
    }
    for (size_t i = 1; i + 1 < n; i++)
      if (dir[i - 1] != dir[i] && E[i] != E[i + 1]) {
        int m = std::max(E[i], E[i + 1]);
        if (fixedAt[i] == INT32_MIN)
          E[i] = m;
        if (fixedAt[i + 1] == INT32_MIN)
          E[i + 1] = m;
        changed = true;
      }
    if (!changed)
      break;
  }
  for (size_t i = 0; i < n; i++) {
    auto [x, y] = tiles[i];
    DeckPreview p{x, y, {0, 0, 0, 0}, false, false};
    if (const Walkways::Deck *have = this->walkways.at(x, y)) {
      // A walkway already there: kept as it is
      std::copy(have->h, have->h + 4, p.h);
      p.ok = !bad[i] && std::abs(E[i] - E[i + 1]) <= 1;
      this->deckPreview.push_back(p);
      continue;
    }
    int d = exitDir(i);
    Walkways::shape(d, E[i], E[i + 1], p.h);
    if (std::abs(E[i] - E[i + 1]) > 1)
      bad[i] = true;
    const MapTile *t = this->worldMap.getTile(x, y);
    bool onGround = t != nullptr;
    for (int c = 0; c < 4 && onGround; c++)
      onGround = p.h[c] == t->cornerHeight[c];
    if (onGround) {
      p.ground = true;
      Fences::Fit f = this->pathFit(x, y);
      p.ok = !bad[i] && (f == Fences::Fit::Ok || (f == Fences::Fit::InTheWay && this->worldMap.isPath(x, y)));
    } else {
      bool clear = true;
      for (const PlacedObjects::Object &o : this->placedObjects.objects())
        if (!o.fence && static_cast<int>(std::floor(o.x)) == x && static_cast<int>(std::floor(o.y)) == y)
          clear = false;
      p.ok = !bad[i] && clear && this->walkways.canBuild(x, y, p.h, this->worldMap, this->fences);
    }
    this->deckPreview.push_back(p);
  }
  for (size_t i = 0; i < n; i++)
    this->pathPreview[i].second = this->deckPreview[i].ok ? Fences::Fit::Ok : Fences::Fit::Outside;
  this->smartPlan = true;
}

// A drag lays the tiles the cursor passes over, gaps filled straight
void World::addPathTile(int x, int y) {
  auto add = [&](int tx, int ty) {
    for (auto &p : this->pathPreview)
      if (p.first == std::make_pair(tx, ty))
        return;
    this->pathPreview.push_back({{tx, ty}, pathFit(tx, ty)});
  };
  auto [lx, ly] = this->pathLast;
  if (lx >= 0) {
    while (lx != x || ly != y) {
      if (std::abs(x - lx) >= std::abs(y - ly))
        lx += x > lx ? 1 : -1;
      else
        ly += y > ly ? 1 : -1;
      add(lx, ly);
    }
  } else {
    add(x, y);
  }
  this->pathLast = {x, y};
}

bool World::raisable(const std::string &type) {
  static const char *ok[] = {"path", "stnepath", "brkpath", "asphpath", "bluepath",
                             "yellpath", "asipath", "mexpath", "atlpath", "dkpath"};
  for (const char *k : ok)
    if (type == k)
      return true;
  return false;
}

void World::adjustBuildHeight(int by) {
  if (!Features::elevatedPaths || !raisable(this->pathTool))
    by = -this->buildHeight;
  this->buildHeight = std::clamp(this->buildHeight + by, 0, 12);
  if (this->line.active) {
    this->layDeckPreview();
    int n = 0;
    for (auto &p : this->deckPreview)
      n += p.ok ? (p.ground ? (this->worldMap.isPath(p.x, p.y) ? 0 : 1)
                            : (this->walkways.at(p.x, p.y) ? 0 : 2))
                : 0;
    this->hoverPrice = n * this->pathCost;
  }
}

void World::startLine(int tx, int ty, bool fromDeck) {
  this->line = {};
  this->line.active = true;
  this->line.fromDeck = fromDeck;
  this->line.sx = this->line.ex = tx;
  this->line.sy = this->line.ey = ty;
  this->pathDragging = true;
  this->layDeckPreview();
  const DeckPreview &p = this->deckPreview.front();
  this->hoverPrice = p.ok && p.ground && !this->worldMap.isPath(tx, ty) ? this->pathCost : 0;
}

// The height a walkway leaves its start tile at, going 'dir': the deck's
// edge there, or the ground's
int World::lineStartLevel(int dir) const {
  int a, b;
  if (this->line.fromDeck && this->walkways.edgeHeights(this->line.sx, this->line.sy, dir, a, b))
    return std::max(a, b);
  const MapTile *t = this->worldMap.getTile(this->line.sx, this->line.sy);
  if (!t)
    return 0;
  int c0, c1;
  Walkways::edgeCorners(dir, c0, c1);
  return std::max(t->cornerHeight[c0], t->cornerHeight[c1]);
}

// The end: the tile whose middle (as drawn, at the height the walkway
// would have there: the start's, climbing a unit a tile to the build
// height, or a path or walkway it would come down onto) is nearest the
// cursor. The way there is the path mode's (a bend, or straight).
void World::aimLine(int x, int y) {
  const Camera &cam = worldRenderer.getCamera();
  float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
  float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
  Camera &c = worldRenderer.getCamera();
  float saved = c.zoom;
  c.zoom = zoom;
  const MapTile *st = this->worldMap.getTile(this->line.sx, this->line.sy);
  int target = (st ? *std::min_element(st->cornerHeight, st->cornerHeight + 4) : 0) + this->buildHeight;
  int start = this->lineStartLevel(1);
  float best = 1e30f;
  int bx = this->line.sx, by = this->line.sy;
  const int R = 48;
  for (int ty = this->line.sy - R; ty <= this->line.sy + R; ty++)
    for (int tx = this->line.sx - R; tx <= this->line.sx + R; tx++) {
      const MapTile *t = this->worldMap.getTile(tx, ty);
      if (!t)
        continue;
      int k = std::abs(tx - this->line.sx) + std::abs(ty - this->line.sy);
      // Straight: only along one axis
      if (this->pathMode == FenceMode::Straight && tx != this->line.sx && ty != this->line.sy)
        continue;
      float h;
      if (k == 0 && this->line.fromDeck)
        h = this->walkways.heightAt(tx, ty, 0.5f, 0.5f);
      else if (k > 0 && this->walkways.at(tx, ty))
        h = this->walkways.heightAt(tx, ty, 0.5f, 0.5f);
      else if (k == 0 || this->worldMap.isPath(tx, ty))
        h = (t->cornerHeight[0] + t->cornerHeight[1] + t->cornerHeight[2] + t->cornerHeight[3]) * 0.25f;
      else
        h = static_cast<float>(std::clamp(target, start - k, start + k));
      float sx, sy, d;
      worldRenderer.worldToScreenF(tx + 0.5f, ty + 0.5f, h, sx, sy, d);
      float dist = (sx - lx) * (sx - lx) + (sy - ly) * (sy - ly);
      if (dist < best) {
        best = dist;
        bx = tx;
        by = ty;
      }
    }
  c.zoom = saved;
  this->line.ex = bx;
  this->line.ey = by;
  if (this->line.firstAxis < 0 && (bx != this->line.sx || by != this->line.sy))
    this->line.firstAxis = std::abs(bx - this->line.sx) >= std::abs(by - this->line.sy) ? 0 : 1;
}

std::vector<std::pair<int, int>> World::modeTiles(int sx, int sy, int ex, int ey, int firstAxis) const {
  std::vector<std::pair<int, int>> out = {{sx, sy}};
  int axis = firstAxis >= 0 ? firstAxis : (std::abs(ex - sx) >= std::abs(ey - sy) ? 0 : 1);
  if (this->pathMode == FenceMode::BendOther)
    axis = 1 - axis;
  if (this->pathMode == FenceMode::Straight) {
    // along the longer way only
    axis = std::abs(ex - sx) >= std::abs(ey - sy) ? 0 : 1;
    if (axis == 0)
      ey = sy;
    else
      ex = sx;
  }
  int x = sx, y = sy;
  auto run = [&](int a) {
    while (a == 0 ? x != ex : y != ey) {
      if (a == 0)
        x += ex > x ? 1 : -1;
      else
        y += ey > y ? 1 : -1;
      out.push_back({x, y});
    }
  };
  run(axis);
  run(1 - axis);
  return out;
}

// A ground path drag in the path mode (pathmodes on): from the press's
// tile to the one under the cursor, bent once or straight
void World::layPathDrag(int tx, int ty) {
  auto [px, py] = this->pathPress;
  if (this->pathFirstAxis < 0 && (tx != px || ty != py))
    this->pathFirstAxis = std::abs(tx - px) >= std::abs(ty - py) ? 0 : 1;
  this->pathPreview.clear();
  for (auto [x, y] : this->modeTiles(px, py, tx, ty, this->pathFirstAxis))
    this->pathPreview.push_back({{x, y}, this->pathFit(x, y)});
}

void World::cyclePathMode(int step) {
  int n = (static_cast<int>(this->pathMode) + step + 3) % 3; // (no box for paths)
  this->pathMode = static_cast<FenceMode>(n);
  if (this->line.active) {
    this->layDeckPreview();
  } else if (this->pathDragging && this->pathLast.first >= 0) {
    this->layPathDrag(this->pathLast.first, this->pathLast.second);
    this->planSmartPath();
  }
}

// What a walkway line builds, then its tiles' prices
int World::buildLine(ToolResult &r) {
  int cost = 0;
  // (what it'd all cost: more than the zoo has and none of it's built -
  // zoo.exe 0x4fb08c, 10002)
  int price = 0;
  for (const DeckPreview &p : this->deckPreview)
    if (p.ok)
      price += p.ground ? (canLayPath(p.x, p.y) ? this->pathTilePrice(p.x, p.y) : 0)
                        : (!this->walkways.at(p.x, p.y) ? this->pathCost * 2 : 0);
  if (!this->canAfford(price)) {
    this->deckPreview.clear();
    this->pathPreview.clear();
    Sound::get().play("sounds/noplace");
    r.messageId = kInsufficientFunds;
    return 0;
  }
  if (this->staff.logRoutes)
    for (const DeckPreview &p : this->deckPreview)
      SDL_Log("[Walkway] %d,%d heights %d %d %d %d %s %s", p.x, p.y, p.h[0], p.h[1], p.h[2], p.h[3],
              p.ground ? "ground" : "deck", p.ok ? "ok" : "NO");
  for (const DeckPreview &p : this->deckPreview) {
    if (!p.ok)
      continue;
    if (p.ground) {
      if (canLayPath(p.x, p.y))
        cost += this->layPathTile(p.x, p.y, false);
    } else if (!this->walkways.at(p.x, p.y)) {
      Walkways::Deck d;
      d.type = this->pathTool;
      std::copy(p.h, p.h + 4, d.h);
      this->walkways.set(p.x, p.y, d);
      cost += this->pathCost * 2;
    }
  }
  this->deckPreview.clear();
  this->pathPreview.clear();
  return cost;
}

// A walkway line's tiles, the path mode's way from its start to its end
// (bent once, level at the turn). From its start (the ground there gets a
// path; a deck stays as it is) a unit a tile up or down toward the build
// height, then level. Ending on a ground path or a deck, it comes down (or
// up) to meet it: the stairs at both ends are made for you. Tiles that come
// out at ground level are ground path.
void World::layDeckPreview() {
  this->deckPreview.clear();
  this->pathPreview.clear();
  if (!this->line.active)
    return;
  const int sx = this->line.sx, sy = this->line.sy, ex = this->line.ex, ey = this->line.ey;
  std::vector<std::pair<int, int>> T =
      Features::pathModes ? this->modeTiles(sx, sy, ex, ey, this->line.firstAxis)
                          : std::vector<std::pair<int, int>>{};
  if (!Features::pathModes) {
    // (pathmodes off: straight only, as first made)
    T = {{sx, sy}};
    int dx = ex > sx ? 1 : ex < sx ? -1 : 0, dy = ey > sy ? 1 : ey < sy ? -1 : 0;
    if (dx && dy)
      std::abs(ex - sx) >= std::abs(ey - sy) ? dy = 0 : dx = 0;
    int x = sx, y = sy;
    while ((dx && x != ex) || (dy && y != ey)) {
      x += dx;
      y += dy;
      T.push_back({x, y});
    }
  }
  const int n = static_cast<int>(T.size());
  std::vector<int> D(std::max(1, n - 1), 1); // the way from tile i to i + 1
  for (int i = 0; i + 1 < n; i++) {
    int dx = T[i + 1].first - T[i].first, dy = T[i + 1].second - T[i].second;
    D[i] = dx > 0 ? 1 : dx < 0 ? 3 : dy > 0 ? 2 : 0;
  }
  auto turn = [&](int i) { return i > 0 && i + 1 < n && D[i - 1] != D[i]; };
  const MapTile *st = this->worldMap.getTile(sx, sy);
  if (!st)
    return;
  const int start = this->lineStartLevel(D[0]);
  const int target = *std::min_element(st->cornerHeight, st->cornerHeight + 4) + this->buildHeight;
  // The far end: onto a ground path or a deck there, its edge's height
  bool join = false;
  int endLevel = 0;
  int last = n - 1; // the last tile built as walkway
  if (n >= 2) {
    int a, b;
    const int back = (D[n - 2] + 2) & 3;
    if (this->walkways.edgeHeights(ex, ey, back, a, b)) {
      join = true;
      endLevel = std::max(a, b);
    } else if (this->worldMap.isPath(ex, ey)) {
      const MapTile *t = this->worldMap.getTile(ex, ey);
      int c0, c1;
      Walkways::edgeCorners(back, c0, c1);
      join = true;
      endLevel = std::max(t->cornerHeight[c0], t->cornerHeight[c1]);
    }
    int slopes = 0;
    for (int i = 1; i <= n - 2; i++)
      slopes += turn(i) ? 0 : 1;
    if (join && std::abs(endLevel - start) <= slopes)
      last = n - 2;
    else
      join = false;
  }
  // Edge heights: level[i] is where tile i meets tile i + 1
  std::vector<int> level(n, start);
  for (int i = 1; i <= last; i++) {
    if (turn(i)) {
      level[i] = level[i - 1];
      continue;
    }
    int l = std::clamp(target, level[i - 1] - 1, level[i - 1] + 1);
    if (join) {
      int rem = 0; // slopes still to come before the end
      for (int k = i + 1; k <= last; k++)
        rem += turn(k) ? 0 : 1;
      l = std::clamp(l, endLevel - rem, endLevel + rem);
    }
    level[i] = l;
  }
  // The start tile: as it is (a deck stays; the ground gets a path)
  {
    DeckPreview p{sx, sy, {start, start, start, start}, !this->line.fromDeck, true};
    if (p.ground)
      p.ok = this->pathFit(sx, sy) != Fences::Fit::Outside;
    else
      std::copy(this->walkways.at(sx, sy)->h, this->walkways.at(sx, sy)->h + 4, p.h);
    this->deckPreview.push_back(p);
  }
  for (int i = 1; i <= last; i++) {
    auto [x, y] = T[i];
    DeckPreview p{x, y, {0, 0, 0, 0}, false, false};
    if (turn(i))
      for (int c = 0; c < 4; c++)
        p.h[c] = level[i];
    else
      Walkways::shape(D[i - 1], level[i - 1], level[i], p.h);
    const MapTile *t = this->worldMap.getTile(x, y);
    bool onGround = t != nullptr;
    for (int c = 0; c < 4 && onGround; c++)
      onGround = p.h[c] == t->cornerHeight[c];
    if (onGround) {
      p.ground = true;
      Fences::Fit f = this->pathFit(x, y);
      p.ok = f == Fences::Fit::Ok || (f == Fences::Fit::InTheWay && this->worldMap.isPath(x, y));
    } else if (const Walkways::Deck *have = this->walkways.at(x, y)) {
      // Across a deck already there: only the same one
      p.ok = std::equal(p.h, p.h + 4, have->h);
    } else {
      // (not over a rock or a tree: they'd stand up through it)
      bool clear = true;
      for (const PlacedObjects::Object &o : this->placedObjects.objects())
        if (!o.fence && static_cast<int>(std::floor(o.x)) == x && static_cast<int>(std::floor(o.y)) == y)
          clear = false;
      p.ok = clear && this->walkways.canBuild(x, y, p.h, this->worldMap, this->fences);
    }
    this->deckPreview.push_back(p);
  }
  // The end it joins: as it is
  if (join) {
    DeckPreview p{ex, ey, {0, 0, 0, 0}, this->walkways.at(ex, ey) == nullptr, true};
    if (const Walkways::Deck *d = this->walkways.at(ex, ey))
      std::copy(d->h, d->h + 4, p.h);
    this->deckPreview.push_back(p);
  }
  for (const DeckPreview &p : this->deckPreview)
    this->pathPreview.push_back({{p.x, p.y}, p.ok ? Fences::Fit::Ok : Fences::Fit::Outside});
}

// Walkways as drawables: posts down to the ground, the deck (the path art
// at its height), railings along the open edges
void World::collectWalkways(std::vector<Fences::Drawable> &out) {
  if (!Features::elevatedPaths)
    return;
  auto add = [&](int x, int y, const int h[4], const std::string &type, const SDL_Color *tint) {
    float centre = (h[0] + h[1] + h[2] + h[3]) * 0.25f;
    float sx, sy, depth, gx, gy;
    this->worldRenderer.worldToScreenF(x + 0.5f, y + 0.5f, centre, sx, sy, depth);
    // Sorted by the front of its tile on the ground: after whatever lies
    // under it, before what stands in front
    this->worldRenderer.worldToScreenF(x + 0.5f, y + 0.5f, 0.0f, gx, gy, depth);
    depth += 0.6f;
    int hh[4] = {h[0], h[1], h[2], h[3]};
    SDL_Color tc = tint ? *tint : SDL_Color{255, 255, 255, 255};
    bool tinted = tint != nullptr;
    Fences::Drawable d{depth - 0.001f, sx, sy, nullptr, CompassDirection::N, tc, tinted};
    d.custom = [this, x, y, hh, type, tc, tinted](SDL_Renderer *r) {
      const MapTile *t = this->worldMap.getTile(x, y);
      const float cxs[4] = {0, 1, 1, 0}, cys[4] = {0, 0, 1, 1};
      // RCT-style supports from ZT1's own concrete: a footing and a square
      // pillar under the tile's middle up to the deck's underside, cross
      // beams on tall spans, the deck slab's edge
      SpriteDatabase &db = SpriteDatabase::get();
      Uint8 alpha = tinted ? tc.a : 255;
      float deckMid = (hh[0] + hh[1] + hh[2] + hh[3]) * 0.25f;
      float groundMid = t ? (t->cornerHeight[0] + t->cornerHeight[1] + t->cornerHeight[2] + t->cornerHeight[3]) * 0.25f : 0.0f;
      const float pillar = 0.13f, footing = 0.22f, slab = 0.35f;
      float under = deckMid - slab;
      // Low (stairs off the ground, a deck a unit or two up): built solid
      // under it, as RCT's low paths and stairs
      const int cornerOrder[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X1Y1, CORNER_X0Y1};
      // (the ground in front of its post, in its screen column, hides the
      // post's lower part: the supports are drawn after all the ground, so a
      // raised block in front would otherwise show them through it)
      SDL_Rect oldClip;
      SDL_GetRenderClipRect(r, &oldClip);
      bool hadClip = SDL_RenderClipEnabled(r);
      {
        float px0, py0, d0, ax, ay, bx, by, dd;
        this->worldRenderer.worldToScreenF(x + 0.5f, y + 0.5f, groundMid, px0, py0, d0);
        this->worldRenderer.worldToScreenF(x + 1.5f, y + 0.5f, groundMid, ax, ay, dd);
        this->worldRenderer.worldToScreenF(x + 0.5f, y + 1.5f, groundMid, bx, by, dd);
        ax -= px0; ay -= py0; bx -= px0; by -= py0;
        // the world step straight down the screen
        float wdx = bx, wdy = -ax;
        if (wdx * ay + wdy * by < 0) {
          wdx = -wdx;
          wdy = -wdy;
        }
        float len = std::hypot(wdx, wdy);
        float clipBottom = 1e9f;
        if (len > 0.0001f) {
          wdx = wdx / len * 0.25f;
          wdy = wdy / len * 0.25f;
          for (int k = 1; k <= 28; k++) {
            float qx = x + 0.5f + wdx * k, qy = y + 0.5f + wdy * k;
            int tx = static_cast<int>(std::floor(qx)), ty = static_cast<int>(std::floor(qy));
            const MapTile *q = this->worldMap.getTile(tx, ty);
            if (!q)
              continue;
            float fx = qx - tx, fy = qy - ty;
            float top = q->cornerHeight[CORNER_X0Y0] * (1 - fx) + q->cornerHeight[CORNER_X1Y0] * fx;
            float bottom = q->cornerHeight[CORNER_X0Y1] * (1 - fx) + q->cornerHeight[CORNER_X1Y1] * fx;
            float h = top * (1 - fy) + bottom * fy;
            float sx2, sy2, d2;
            this->worldRenderer.worldToScreenF(qx, qy, h, sx2, sy2, d2);
            clipBottom = std::min(clipBottom, sy2);
          }
        }
        if (clipBottom < 1e8f) {
          SDL_Rect c = {-100000, -100000, 200000, static_cast<int>(std::ceil(clipBottom)) + 100000};
          if (hadClip) {
            SDL_Rect both;
            if (!SDL_GetRectIntersection(&c, &oldClip, &both))
              both = {0, 0, 0, 0};
            c = both;
          }
          SDL_SetRenderClipRect(r, &c);
        }
      }
      bool solid = t && *std::max_element(hh, hh + 4) - *std::min_element(t->cornerHeight, t->cornerHeight + 4) <= 2;
      if (solid) {
        float top[4], bottom[4];
        for (int i = 0; i < 4; i++) {
          top[i] = static_cast<float>(hh[cornerOrder[i]]);
          bottom[i] = static_cast<float>(t->cornerHeight[cornerOrder[i]]);
        }
        this->worldRenderer.drawSolid(r, db, x, y, top, bottom, 14, alpha);
      } else if (under > groundMid + 0.1f) {
        this->worldRenderer.drawBox(r, db, x + 0.5f - footing, y + 0.5f - footing, x + 0.5f + footing,
                                    y + 0.5f + footing, groundMid, groundMid + 0.3f, 14, true, alpha);
        this->worldRenderer.drawBox(r, db, x + 0.5f - pillar, y + 0.5f - pillar, x + 0.5f + pillar,
                                    y + 0.5f + pillar, groundMid + 0.3f, under, 14, false, alpha);
        // Tall: a beam along the deck to the next tile's pillar (east and
        // south, so each is drawn once)
        if (under - groundMid >= 4.0f)
          for (int dir : {1, 2}) {
            if (!this->walkways.joins(x, y, dir))
              continue;
            float bz = groundMid + (under - groundMid) * 0.5f;
            if (dir == 1)
              this->worldRenderer.drawBox(r, db, x + 0.5f, y + 0.5f - 0.06f, x + 1.5f, y + 0.5f + 0.06f, bz - 0.25f, bz,
                                          14, true, alpha);
            else
              this->worldRenderer.drawBox(r, db, x + 0.5f - 0.06f, y + 0.5f, x + 0.5f + 0.06f, y + 1.5f, bz - 0.25f, bz,
                                          14, true, alpha);
          }
      }
      SDL_SetRenderClipRect(r, hadClip ? &oldClip : nullptr);
      // The slab's edge under a level deck
      int lowest = *std::min_element(hh, hh + 4), highest = *std::max_element(hh, hh + 4);
      if (!solid && lowest == highest && t && lowest > *std::max_element(t->cornerHeight, t->cornerHeight + 4))
        this->worldRenderer.drawBox(r, db, static_cast<float>(x), static_cast<float>(y), x + 1.0f, y + 1.0f,
                                    lowest - slab, static_cast<float>(lowest), 14, false, alpha);
      // The deck
      auto connected = [&](int nx, int ny) {
        int dir = nx > x ? 1 : nx < x ? 3 : ny > y ? 2 : 0;
        if (this->walkways.joins(x, y, dir))
          return true;
        // Stairs' foot: a ground path whose edge meets it
        const MapTile *n = this->worldMap.getTile(nx, ny);
        if (!n || !this->worldMap.isPath(nx, ny))
          return false;
        int c0, c1, n0, n1;
        Walkways::edgeCorners(dir, c0, c1);
        Walkways::edgeCorners((dir + 2) & 3, n0, n1);
        return hh[c0] == n->cornerHeight[n0] && hh[c1] == n->cornerHeight[n1];
      };
      this->worldRenderer.drawPathPiece(r, SpriteDatabase::get(), type, x, y, hh, connected,
                                          tinted ? &tc : nullptr);
      // Railings along the open edges
      for (int dir = 0; dir < 4; dir++) {
        int dx, dy;
        Walkways::step(dir, dx, dy);
        if (connected(x + dx, y + dy))
          continue;
        int c0, c1;
        Walkways::edgeCorners(dir, c0, c1);
        float ax, ay, bx, by, dd;
        this->worldRenderer.worldToScreenF(x + cxs[c0], y + cys[c0], hh[c0] + 0.7f, ax, ay, dd);
        this->worldRenderer.worldToScreenF(x + cxs[c1], y + cys[c1], hh[c1] + 0.7f, bx, by, dd);
        float gx0, gy0, gx1, gy1;
        this->worldRenderer.worldToScreenF(x + cxs[c0], y + cys[c0], static_cast<float>(hh[c0]), gx0, gy0, dd);
        this->worldRenderer.worldToScreenF(x + cxs[c1], y + cys[c1], static_cast<float>(hh[c1]), gx1, gy1, dd);
        SDL_SetRenderDrawColor(r, 200, 180, 140, tinted ? tc.a : 255);
        SDL_RenderLine(r, ax, ay, bx, by);
        SDL_RenderLine(r, ax, ay + 1, bx, by + 1);
        for (int k = 0; k <= 4; k++) {
          float f = k / 4.0f;
          SDL_RenderLine(r, ax + (bx - ax) * f, ay + (by - ay) * f, gx0 + (gx1 - gx0) * f,
                              gy0 + (gy1 - gy0) * f);
        }
      }
    };
    out.push_back(d);
  };
  static const SDL_Color bulldozeRed{255, 70, 60, 255};
  for (const auto &kv : this->walkways.all())
    add(kv.first.first, kv.first.second, kv.second.h, kv.second.type,
        this->bulldozer && (kv.first == this->bulldozeDeck ||
                            std::find(this->dragDecks.begin(), this->dragDecks.end(), kv.first) != this->dragDecks.end())
            ? &bulldozeRed
            : nullptr);
  // The drag's decks, tinted
  if (this->line.active || this->smartPlan) {
    static const SDL_Color green{120, 255, 120, 230}, red{255, 90, 90, 230};
    for (const DeckPreview &p : this->deckPreview)
      if (!p.ground)
        add(p.x, p.y, p.h, this->pathTool, p.ok ? &green : &red);
  }
}

int World::deckAt(int x, int y, int &tx, int &ty) {
  if (!Features::elevatedPaths)
    return 0;
  const Camera &cam = worldRenderer.getCamera();
  float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
  float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
  Camera &c = worldRenderer.getCamera();
  float saved = c.zoom;
  c.zoom = zoom;
  // The deck whose top (as drawn, at its heights) is under the point; of
  // two, the one in front
  float best = -1e30f;
  int found = 0;
  for (const auto &kv : this->walkways.all()) {
    const int *h = kv.second.h;
    const float cx[4] = {0, 1, 1, 0}, cy[4] = {0, 0, 1, 1};
    const int ci[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X1Y1, CORNER_X0Y1};
    float px[4], py[4], d = 0;
    for (int i = 0; i < 4; i++)
      worldRenderer.worldToScreenF(kv.first.first + cx[i], kv.first.second + cy[i],
                                   static_cast<float>(h[ci[i]]), px[i], py[i], d);
    // Its top, or the side just under it (a unit and a half: the stairs'
    // or slab's face, not the open space down its pillars)
    float gx[4], gy[4];
    const MapTile *gt = this->worldMap.getTile(kv.first.first, kv.first.second);
    for (int i = 0; i < 4; i++) {
      float ground = gt ? static_cast<float>(gt->cornerHeight[ci[i]]) : 0.0f;
      worldRenderer.worldToScreenF(kv.first.first + cx[i], kv.first.second + cy[i],
                                   std::max(ground, h[ci[i]] - 1.5f), gx[i], gy[i], d);
    }
    auto inQuad = [&](const float *qx, const float *qy) {
      bool pos = false, neg = false;
      for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        float cross = (qx[j] - qx[i]) * (ly - qy[i]) - (qy[j] - qy[i]) * (lx - qx[i]);
        pos = pos || cross > 0;
        neg = neg || cross < 0;
      }
      return !(pos && neg);
    };
    bool inside = inQuad(px, py);
    for (int i = 0; i < 4 && !inside; i++) {
      int j = (i + 1) % 4;
      const float qx[4] = {px[i], px[j], gx[j], gx[i]}, qy[4] = {py[i], py[j], gy[j], gy[i]};
      inside = inQuad(qx, qy);
    }
    float sx, sy, depth;
    worldRenderer.worldToScreenF(kv.first.first + 0.5f, kv.first.second + 0.5f, 0.0f, sx, sy, depth);
    if (inside && depth > best) {
      best = depth;
      tx = kv.first.first;
      ty = kv.first.second;
      found = 1;
    }
  }
  c.zoom = saved;
  return found;
}

void World::setStaffTool(int type, int facing) {
  if (type == this->staffTool && facing == this->staffFacing)
    return;
  this->staffFacing = facing;
  if (type == this->staffTool)
    return;
  this->staffTool = type;
  this->staff.previewType = -1;
  this->hoverPrice = -1;
  if (type >= 0)
    this->bulldozer = false;
}

// Where guests come in: the path tile nearest the zoo's entrance (the
// building whose type ends in "gate", e.g. fgate), inside the zoo
void World::findEntrance() {
  const PlacedObjects::Object *gate = nullptr;
  for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
    const std::string &t = o.typeName;
    const bool mainGate = t.size() >= 4 && t.compare(t.size() - 4, 4, "gate") == 0;
    if (o.className == "building" && (mainGate || (!gate && Features::mods && this->fences.isZooGate(t))))
      gate = &o;
  }
  if (!gate)
    return;
  int gx = static_cast<int>(std::floor(gate->x)), gy = static_cast<int>(std::floor(gate->y));
  for (int r = 0; r < 12; r++)
    for (int dy = -r; dy <= r; dy++)
      for (int dx = -r; dx <= r; dx++) {
        if (std::max(std::abs(dx), std::abs(dy)) != r)
          continue;
        int x = gx + dx, y = gy + dy;
        if (this->worldMap.isPath(x, y) && this->fences.insideZoo(x, y) && this->fences.exhibitAt(x, y) < 0) {
          this->guests.setEntrance(x, y);
          SDL_Log("[Guests] entrance at %d,%d", x, y);
          return;
        }
      }
}

void World::startAmbience(const std::string &scenario) {
  Sound::get().stop(this->ambienceChannel);
  this->ambienceChannel = -1;
  std::string config = "worldlp.cfg";
  if (IniReader *scn = this->resourceManager->getIniReader(scenario)) {
    std::string c = scn->get("start", "worldconfig");
    if (!c.empty())
      config = c;
    delete scn;
  }
  if (IniReader *w = this->resourceManager->getIniReader(config)) {
    std::string name = w->get("worldsound", "name");
    if (!name.empty())
      this->ambienceChannel = Sound::get().loop(name, w->getInt("worldsound", "atten", 0));
    delete w;
  }
  this->birdCalls.clear();
  this->birdChance = 0;
  if (IniReader *b = this->resourceManager->getIniReader("worldsnd.cfg")) {
    std::string group = b->get("ambientlevels", "group", "happy");
    this->birdChance = b->getInt(group, "chance", 0);
    std::vector<std::string> sounds = b->getList(group, "sound"), probs = b->getList(group, "prob");
    for (size_t i = 0; i < sounds.size() && i < probs.size(); i++)
      this->birdCalls.push_back({sounds[i], std::atoi(probs[i].c_str())});
    delete b;
  }
}

// A building type's [UseSound]: name, attenuation, loops (zoo.exe
// ZTBuildingType::loadConfig 0x4c070a: 0x4c10d4 "loops" into +0x1e8 as == 1,
// 0x4c10ed attenuation +0x1ec, the name +0x1dc)
const World::UseSoundType &World::useSoundType(const std::string &file) {
  auto it = this->useSoundOf.find(file);
  if (it == this->useSoundOf.end()) {
    UseSoundType t;
    if (IniReader *ai = this->resourceManager->getIniReader(file)) {
      t.name = Utils::string_to_lower(ai->get("usesound", "name"));
      t.atten = ai->getInt("usesound", "attenuation", 0);
      t.loops = ai->getInt("usesound", "loops", 0) == 1;
      delete ai;
    }
    it = this->useSoundOf.emplace(file, t).first;
  }
  return it->second;
}

// zoo.exe 0x42cc1a (buildingAddUser 0x42ce0a, a user taken in): no
// [UseSound], nothing; else, unless it loops and the building has no users,
// and its sound isn't playing: the sound loaded with the type's attenuation
// (slot 0x48, +0x1ec); looping, its fade (+0x1b4) 0 and it's started looped
// where the building stands (slot 0x34); else played once there (slot 0x24)
void World::startUseSound(int index) {
  const auto &objs = this->placedObjects.objects();
  if (index < 0 || index >= static_cast<int>(objs.size()))
    return;
  const PlacedObjects::Object &o = objs[static_cast<size_t>(index)];
  const UseSoundType &t = this->useSoundType(PlacedObjects::fileOf(o));
  if (t.name.empty())
    return;
  UseSound &u = this->useSounds[o.id];
  if (Sound::playing(u.channel))
    return;
  float dx = 0, dy = 0;
  if (this->animals.viewOffset)
    this->animals.viewOffset(o.x, o.y, dx, dy);
  u.loops = t.loops;
  if (t.loops) {
    u.fade = 0;
    u.channel = Sound::get().loopAt(t.name, dx, dy, t.atten);
  } else {
    u.channel = Sound::get().playAt(t.name, dx, dy, t.atten);
  }
  ZT_STEP("0x42cc1a", "A building's use sound started", {"building", o.typeName}, {"sound", t.name},
          {"loops", t.loops ? 1 : 0}, {"channel", u.channel});
}

// zoo.exe ZTBuilding::update 0x434c4b: +0x1b4 + ms x 3 with no users
// (+0x18c < 1), - ms x 3 with some, kept to 0..5000
int World::useLoopFade(int fade, int ms, bool users) {
  const int step = ms * Original::useLoopFadePerMs;
  return std::clamp(users ? fade - step : fade + step, 0, Original::useLoopFadeMax);
}

// zoo.exe ZTBuilding::update 0x434c4b, class slot 0x28, each tick with its
// ms of play:
// - a looping use sound (type +0x1e8) playing: its fade (useLoopFade) set on
//   it (slot 0x4c) where the building is (slot 0x30); at 5000 it stops
//   (slot 0x60);
// - its [AmbientSound] (+0x1c0, made empty by the constructor 0x451152):
//   not playing, 0x41e3f8 starts it looped where the building is if the
//   type's attenuation (+0x1fc) and its distance come to 2200 at most, no
//   sooner than 1000 ms of real time after any building's last start
//   (0x6394e8); playing, moved where the building is, its own fade (+0x1b8,
//   0 from the start) left as it was, and over 2200 it stops (0x4b0bca).
//   Its fade's step writes +0x1b4 (+0x1b8 - ms x 3, so 0): while a
//   building's ambient sound plays, its looping use sound's fade starts
//   from 0 each tick;
// - a ride on the water (+0x240, cReturnBuilding) with no capacity yet
//   (+0x1c8): one of its doors on a lake tile sets it (rideCapacity
//   0x59398a) - ours: Guests' look for a building works it out each time
void World::updateBuildingSounds(float seconds) {
  if (!this->animals.viewOffset)
    return;
  this->buildingSoundClock += seconds;
  const uint64_t nowMs = SDL_GetTicks();
  bool mayStart = nowMs >= this->ambientNextMs;
  const int ms = static_cast<int>(std::lround(seconds * 1000.0f));
  const auto &objs = this->placedObjects.objects();
  // (each building's users: +0x18c, those taken in - buildingAddUser
  // 0x42ce0a - not yet let go)
  std::vector<int> users(objs.size(), 0);
  for (const Guests::Guest &g : this->guests.guests())
    if (g.state == Guests::State::Using && g.building >= 0 && g.building < static_cast<int>(objs.size()) &&
        (g.sitStep < 0 || g.takenIn))
      users[static_cast<size_t>(g.building)]++;
  // (gone buildings' use sounds stopped)
  for (auto it = this->useSounds.begin(); it != this->useSounds.end();)
    if (this->placedObjects.indexOf(it->first) < 0) {
      Sound::get().stop(it->second.channel);
      it = this->useSounds.erase(it);
    } else {
      ++it;
    }
  // (gone objects' loops stopped)
  for (auto it = this->buildingLoops.begin(); it != this->buildingLoops.end();)
    if (it->first >= static_cast<int>(objs.size())) {
      Sound::get().stop(it->second);
      it = this->buildingLoops.erase(it);
    } else {
      ++it;
    }
  for (size_t i = 0; i < objs.size(); i++) {
    const PlacedObjects::Object &o = objs[i];
    if (o.fence)
      continue;
    std::string file = PlacedObjects::fileOf(o);
    UseSound *use = nullptr;
    if (auto u = this->useSounds.find(o.id); u != this->useSounds.end())
      use = &u->second;
    if (use && use->loops && Sound::playing(use->channel)) {
      use->fade = useLoopFade(use->fade, ms, users[i] > 0);
      float dx = 0, dy = 0;
      this->animals.viewOffset(o.x, o.y, dx, dy);
      if (!Sound::get().place(use->channel, dx, dy, this->useSoundType(file).atten + use->fade) ||
          use->fade == Original::useLoopFadeMax) {
        Sound::get().stop(use->channel);
        use->channel = -1;
      }
    }
    if (o.randomStarted)
      if (IniReader *ai = this->resourceManager->getIniReader(file)) {
        const auto sound = ai->get("usesound", "name");
        float dx = 0, dy = 0;
        if (!sound.empty() && this->animals.viewOffset(o.x, o.y, dx, dy))
          Sound::get().playAt(sound, dx, dy, ai->getInt("usesound", "attenuation", 0));
        delete ai;
      }
    auto a = this->ambientOf.find(file);
    if (a == this->ambientOf.end()) {
      std::pair<std::string, int> s{"", 0};
      if (IniReader *ai = this->resourceManager->getIniReader(file)) {
        s.first = Utils::string_to_lower(ai->get("ambientsound", "name"));
        s.second = ai->getInt("ambientsound", "attenuation", 0);
        delete ai;
      }
      a = this->ambientOf.emplace(file, s).first;
    }
    if (a->second.first.empty())
      continue;
    float dx = 0, dy = 0;
    this->animals.viewOffset(o.x, o.y, dx, dy);
    int away = static_cast<int>(std::hypot(dx, dy) * 2.75f);
    bool near = a->second.second + away <= Original::buildingSoundReach;
    auto ch = this->buildingLoops.find(static_cast<int>(i));
    if (ch != this->buildingLoops.end()) {
      if (use)
        use->fade = 0; // (+0x1b4 = +0x1b8 - ms x 3, kept to 0..5000)
      if (!near || !Sound::get().place(ch->second, dx, dy, a->second.second)) {
        Sound::get().stop(ch->second);
        this->buildingLoops.erase(ch);
      }
    } else if (near && mayStart) {
      int c = Sound::get().loopAt(a->second.first, dx, dy, a->second.second);
      if (c >= 0)
        this->buildingLoops[static_cast<int>(i)] = c;
      mayStart = false;
      this->ambientNextMs = nowMs + Original::ambientStartGapMs;
      this->buildingSoundClock = 0;
    }
  }
  // Tank filters: the running or the decayed hum where it stands (zoo.exe
  // 0x497fb2), none broken or off; a change of state changes the sound
  const auto &filters = this->fences.filters();
  for (auto it = this->filterLoops.begin(); it != this->filterLoops.end();) {
    bool gone = it->first >= static_cast<int>(filters.size()) ||
                this->fences.filterSound(filters[it->first]).first != it->second.second;
    if (gone) {
      Sound::get().stop(it->second.first);
      it = this->filterLoops.erase(it);
    } else {
      ++it;
    }
  }
  for (size_t i = 0; i < filters.size(); i++) {
    const Fences::FilterType &fk = this->fences.filterType(filters[i].file);
    auto [file, atten] = this->fences.filterSound(filters[i]);
    if (file.empty())
      continue;
    float dx = 0, dy = 0;
    this->animals.viewOffset(filters[i].x + fk.footprintX * 0.5f, filters[i].y + fk.footprintY * 0.5f, dx, dy);
    auto ch = this->filterLoops.find(static_cast<int>(i));
    if (ch != this->filterLoops.end()) {
      if (!Sound::get().place(ch->second.first, dx, dy, atten)) {
        Sound::get().stop(ch->second.first);
        this->filterLoops.erase(ch);
      }
    } else {
      int c = Sound::get().loopAt(file, dx, dy, atten);
      if (c >= 0)
        this->filterLoops[static_cast<int>(i)] = {c, file};
    }
  }
}

void World::exhibitsNear(int x0, int y0, int x1, int y1, std::vector<int> &out) const {
  for (const Fences::Exhibit &e : this->fences.exhibits())
    for (auto [x, y] : e.tiles)
      if (x >= x0 && x < x1 && y >= y0 && y < y1) {
        out.push_back(e.id);
        break;
      }
}

void World::pickUpAnimal(int id) {
  const Animals::Member *m = this->animals.member(id);
  if (!m)
    return;
  int ex = m->exhibit, type = m->type;
  this->animals.snapshot(ex, this->worldMap, this->fences, Animals::Change::Animal);
  this->heldFromX = m->x;
  this->heldFromY = m->y;
  this->heldFromZ = m->swimZ;
  // (a loose one goes in its crate: infoPickUp 0x46ac7d, +0x3a3 set ->
  // animalPutInCrate 0x505941)
  if (m->escaped)
    this->animals.box(id);
  this->animals.carried = id;
  this->animals.markDirty(ex);
  this->animals.react(ex, Animals::Change::Animal, "", type, true, this->worldMap, this->fences);
  std::string file;
  int atten = 0;
  if (this->animals.soundOf(type, "pickupsound", file, atten))
    Sound::get().play(file, atten);
}

void World::sellAnimal(int id) {
  const Animals::Member *m = this->animals.member(id);
  if (!m)
    return;
  int ex = m->exhibit, type = m->type;
  this->animals.snapshot(ex, this->worldMap, this->fences, Animals::Change::Animal);
  this->animals.remove(id);
  this->animals.react(ex, Animals::Change::Animal, "", type, true, this->worldMap, this->fences);
}

void World::setTerrainTool(bool active, bool painting, int type, int size, int mode) {
  if (active != this->terrain.isActive()) {
    this->terrain.setActive(active);
    this->worldRenderer.setToolGrid(active || !this->pathTool.empty());
    this->hoverPrice = -1;
    if (active)
      this->bulldozer = false;
  }
  this->terrain.painting = painting;
  this->terrain.terrainType = type;
  this->terrain.size = std::clamp(size, 1, 5);
  this->terrain.mode = static_cast<TerrainTool::Mode>(std::clamp(mode, 0, 3));
}

// The brush on the ground: its outline, green
void World::drawBrush(SDL_Renderer *renderer) {
  if (!this->terrain.isActive() || !this->terrain.hasBrush())
    return;
  int x0, y0, x1, y1;
  this->terrain.brushRect(x0, y0, x1, y1);
  auto vertex = [&](int vx, int vy) {
    // The ground at a vertex: the highest of the tiles meeting there
    int h = -1000;
    for (int dy = 0; dy < 2; dy++)
      for (int dx = 0; dx < 2; dx++)
        if (const MapTile *t = this->worldMap.getTile(vx - dx, vy - dy)) {
          static const int corner[2][2] = {{CORNER_X0Y0, CORNER_X1Y0}, {CORNER_X0Y1, CORNER_X1Y1}};
          h = std::max(h, t->cornerHeight[corner[dy][dx]]);
        }
    float sx, sy, d;
    this->worldRenderer.worldToScreenF(static_cast<float>(vx), static_cast<float>(vy),
                                       static_cast<float>(h), sx, sy, d);
    return SDL_FPoint{sx, sy};
  };
  std::vector<SDL_FPoint> ring;
  for (int x = x0; x <= x1; x++) ring.push_back(vertex(x, y0));
  for (int y = y0 + 1; y <= y1; y++) ring.push_back(vertex(x1, y));
  for (int x = x1 - 1; x >= x0; x--) ring.push_back(vertex(x, y1));
  for (int y = y1 - 1; y >= y0; y--) ring.push_back(vertex(x0, y));
  SDL_SetRenderDrawColor(renderer, 60, 255, 60, 255);
  SDL_RenderLines(renderer, ring.data(), static_cast<int>(ring.size()));
}

void World::setObjectTool(const std::string &file, int cost, int facing) {
  if (file == this->objectTool && facing == this->objectFacing && cost == this->objectCost)
    return;
  // (the same object turned with Q / E: shown turned where it is, at once -
  // it vanished until the mouse next moved)
  bool turned = file == this->objectTool && !file.empty() && this->objectGhost;
  const bool changed=file!=this->objectTool;
  this->objectTool = file;
  if(changed) {
    this->objectPreview={};
    const auto a=file.find('/'),b=file.find('/',a+1),dot=file.find_last_of('.');
    if(a!=std::string::npos && b!=std::string::npos) {
      this->objectPreview.subClass=file.substr(a+1,b-a-1);
      this->objectPreview.typeName=file.substr(b+1,dot==std::string::npos?std::string::npos:dot-b-1);
      if(dot!=std::string::npos)this->objectPreview.ext=file.substr(dot);
      this->objectPreview.art=this->placedObjects.artOfFile(file);
      this->placedObjects.loadLayers(this->objectPreview);
    }
  }
  this->objectCost = cost;
  this->objectFacing = facing;
  this->objectGhost = false;
  this->hoverPrice = -1;
  if (!file.empty())
    this->bulldozer = false;
  if (turned && this->lastMouseX >= 0)
    this->mouseMove(this->lastMouseX, this->lastMouseY);
}

std::pair<int, int> World::footprintOf(const std::string &file) {
  auto it = this->footprints.find(file);
  if (it != this->footprints.end())
    return it->second;
  std::pair<int, int> fp{0, 0};
  if (IniReader *ai = this->resourceManager->getIniReader(PlacedObjects::typeFile(this->resourceManager, file))) {
    fp.first = ai->getInt("characteristics/integers", "cfootprintx", 0);
    fp.second = ai->getInt("characteristics/integers", "cfootprinty", 0);
    delete ai;
  }
  this->footprints[file] = fp;
  return fp;
}

// A rampaging animal onto a tile (zoo.exe 0x437572): each thing standing on
// it whose type is cRubbleable (its .ai; 1 unless it says 0 - zoo.exe's
// type loader 0x4ba5b0 starts it at 1) turned to rubble, once each. Rubble
// (0x47c2ac): the thing taken away, and in its place a tree's stump
// (cUsesTreeRubble: bstump1); for one half a tile wide or less small rubble
// (brubls1); else a piece of rubble (brubble1-4, any of the four) on each
// tile it covered, each 99 in 100 - the first with the rubble's
// cExplosionSound, and each playing its explode before it lies there
int World::rubbleTile(int tx, int ty) {
  auto keyOf = [this](const std::string &file, const char *key, int fallback) {
    std::string k = file + "|" + key;
    auto it = this->rubbleKeys.find(k);
    if (it != this->rubbleKeys.end())
      return it->second;
    int v = fallback;
    if (IniReader *ai = this->resourceManager->getIniReader(file)) {
      v = ai->getInt("characteristics/integers", key, fallback);
      delete ai;
    }
    this->rubbleKeys[k] = v;
    return v;
  };
  // (what stands on the tile, by id: taking one away moves the others)
  std::vector<int> ids;
  for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
    if (o.fence || o.className == "fences")
      continue;
    std::string file = PlacedObjects::fileOf(o);
    auto [fx, fy] = this->footprintOf(file);
    fx = std::max(1, fx);
    fy = std::max(1, fy);
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(fx, fy);
    float hx = fx / 4.0f, hy = fy / 4.0f;
    bool covers = o.x + hx > tx + 0.01f && o.x - hx < tx + 1 - 0.01f && o.y + hy > ty + 0.01f && o.y - hy < ty + 1 - 0.01f;
    if (covers && keyOf(file, "crubbleable", 1) != 0)
      ids.push_back(o.id);
  }
  return this->rubbleObjects(ids);
}

// Each of these things turned to rubble (zoo.exe its class slot 0x124: a
// building's toRubble 0x611bd6, anything else's objectToRubble 0x47c2ac),
// as a rampage does (rubbleTile) or the "Marwan Jubran" cheat (0x60d8e3)
int World::rubbleObjects(const std::vector<int> &ids) {
  auto keyOf = [this](const std::string &file, const char *key, int fallback) {
    std::string k = file + "|" + key;
    auto it = this->rubbleKeys.find(k);
    if (it != this->rubbleKeys.end())
      return it->second;
    int v = fallback;
    if (IniReader *ai = this->resourceManager->getIniReader(file)) {
      v = ai->getInt("characteristics/integers", key, fallback);
      delete ai;
    }
    this->rubbleKeys[k] = v;
    return v;
  };
  int n = 0;
  for (int id : ids) {
    int at = this->placedObjects.indexOf(id);
    if (at < 0)
      continue;
    PlacedObjects::Object o = this->placedObjects.objects()[at];
    std::string file = PlacedObjects::fileOf(o);
    auto [fx, fy] = this->footprintOf(file);
    fx = std::max(1, fx);
    fy = std::max(1, fy);
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(fx, fy);
    // A building's own way (zoo.exe ZTBuilding::toRubble 0x611bd6, its class
    // slot 0x124), unless its type's cForcesSceneryRubble (+0x13a,
    // sceneryTypeLoad 0x4ba5b0) sends it the scenery's way (0x47c2ac): its
    // rubble named 10512 "Rubble of %s" with the building's name; a
    // Restroom's (cNameID 8008) bathrubl, one half a tile wide or less
    // brubls1, any other brubble1-4 - each piece any of its kinds (0x40f103);
    // the pieces a tile apart (half a tile for brubls1) over all of the
    // footprint, every one put down (no 1-in-100 miss), at the middle of
    // its tile (0x40f0ea; brubls1 where it falls, 0x612a60), each row's
    // first sounding its cExplosionSound (0x47c863). Before either way, first
    // (0x611bea): a show's stand ends its show (0x6127b8: the show's 0x612d20
    // posts 10007, show over; then 0x50c813 its stands' guests put out) and
    // the guests inside are put out (buildingPutGuestsOut 0x5ae745). The
    // pieces of one thing share the list of their ids and keep its type
    // (+0x158, +0x15c: 0x612705, 0x612820; objectToRubble's 0x47c67d)
    std::vector<int> group;
    const int wreckedType = this->nameIdOf(o);
    if (o.subClass == "building") {
      const int tank = this->shows.standShow(o.id);
      if (tank >= 0 && this->shows.show(tank))
        this->shows.cancel(tank, "");
      const int out = this->guests.buildingGone(at);
      ZT_STEP("0x5ae745", "Wrecked: its show over, its guests put out", {"what", file}, {"show", tank},
              {"guests", out});
    } else {
      this->guests.buildingGone(at); // (ours: the guests' building indexes after it)
    }
    this->placedObjects.remove(at);
    n++;
    if (o.subClass == "building" && keyOf(file, "cforcessceneryrubble", 0) == 0) {
      std::vector<std::string> pool;
      const bool narrow = fx < 2 || fy < 2;
      if (o.nameId == Original::restroomNameId)
        pool = {"bathrubl"};
      else if (narrow)
        pool = {"brubls1"};
      else
        pool = {"brubble1", "brubble2", "brubble3", "brubble4"};
      const int step = o.nameId == Original::restroomNameId || !narrow ? 2 : 1;
      std::string name = this->resourceManager->getString(10512);
      if (size_t at = name.find("%s"); at != std::string::npos)
        name.replace(at, 2, o.label);
      const float left = o.x - fx / 4.0f, top = o.y - fy / 4.0f;
      int pieces = 0;
      for (int i = 0; i < fx; i += step) {
        for (int j = 0; j < fy; j += step) {
          float x = left + i * 0.5f + 0.25f, y = top + j * 0.5f + 0.25f;
          if (step == 2) {
            x = std::floor(x) + 0.5f;
            y = std::floor(y) + 0.5f;
          }
          const std::string pieceFile = "scenery/other/" + pool[std::rand() % pool.size()] + ".ai";
          if (!this->placedObjects.add(pieceFile, x, y, o.facing))
            continue;
          pieces++;
          PlacedObjects::Object *r = this->placedObjects.last();
          if (!r)
            continue;
          group.push_back(r->id);
          r->label = name;
          this->placedObjects.explode(*r);
          if (j == 0)
            if (IniReader *ai = this->resourceManager->getIniReader(pieceFile)) {
              // (and its cExplosionSoundAtten, read only with a sound: zoo.exe
              // ZTRubbleType::loadConfig 0x4c42a2, +0x16c)
              std::string sound = ai->get("characteristics/integers", "cexplosionsound");
              const int atten = ai->getInt("characteristics/integers", "cexplosionsoundatten", 0);
              delete ai;
              float dx = 0, dy = 0;
              if (!sound.empty() && this->animals.viewOffset && this->animals.viewOffset(x, y, dx, dy))
                Sound::get().playAt(sound, dx, dy, atten);
            }
        }
      }
      this->groupRubble(group, wreckedType);
      ZT_STEP("0x611bd6", "Building turned to rubble", {"what", file}, {"rubble", pool.size() == 1 ? pool[0] : "brubble1-4"},
              {"name", name}, {"pieces", pieces});
      continue;
    }
    // Its rubble, where it stood
    std::vector<std::pair<float, float>> spots;
    std::string kind;
    if (keyOf(file, "cusestreerubble", 0) != 0) {
      kind = "bstump1";
      spots.push_back({o.x, o.y});
    } else if (fx <= 1 || fy <= 1) {
      kind = "brubls1";
      spots.push_back({o.x, o.y});
    } else {
      // (a piece on each whole tile of it: its half tiles in twos)
      float left = o.x - fx / 4.0f, top = o.y - fy / 4.0f;
      for (int j = 0; j < std::max(1, fy / 2); j++)
        for (int i = 0; i < std::max(1, fx / 2); i++)
          spots.push_back({left + i + 0.5f, top + j + 0.5f});
    }
    bool first = true;
    for (auto [x, y] : spots) {
      if (std::rand() % 100 == 0)
        continue;
      std::string piece = kind.empty() ? "brubble" + std::to_string(1 + std::rand() % 4) : kind;
      std::string pieceFile = "scenery/other/" + piece + ".ai";
      if (!this->placedObjects.add(pieceFile, x, y, o.facing))
        continue;
      if (PlacedObjects::Object *r = this->placedObjects.last()) {
        group.push_back(r->id);
        this->placedObjects.explode(*r);
      }
      if (first) {
        first = false;
        if (IniReader *ai = this->resourceManager->getIniReader(pieceFile)) {
          std::string sound = ai->get("characteristics/integers", "cexplosionsound");
          const int atten = ai->getInt("characteristics/integers", "cexplosionsoundatten", 0); // (0x4c42a2)
          delete ai;
          float dx = 0, dy = 0;
          if (!sound.empty() && this->animals.viewOffset && this->animals.viewOffset(x, y, dx, dy))
            Sound::get().playAt(sound, dx, dy, atten);
        }
      }
    }
    this->groupRubble(group, wreckedType);
    ZT_STEP("0x47c2ac", "Turned to rubble", {"what", file}, {"rubble", kind.empty() ? "brubble1-4" : kind},
            {"pieces", static_cast<int>(spots.size())});
  }
  if (n > 0)
    this->reindex();
  return n;
}

// A thing's type as rubble keeps it (its cNameID: the type's slot 0x20) -
// a bought building's own, else its catalog entry's
int World::nameIdOf(const PlacedObjects::Object &o) const {
  if (o.nameId)
    return o.nameId;
  if (const CatalogItem *it = ItemCatalog::get().find(PlacedObjects::fileOf(o)))
    return it->nameId;
  return 0;
}

// Each piece of one thing's rubble: the ids of them all, the thing's type
// (zoo.exe toRubble 0x612705-0x61272f, objectToRubble 0x47c67d)
void World::groupRubble(const std::vector<int> &group, int type) {
  for (int id : group)
    if (PlacedObjects::Object *r = this->placedObjects.byId(id)) {
      r->rubbleGroup = group;
      r->rubbleOf = type;
    }
}

// zoo.exe 0x615a89 (ZTRubble's class slot 0x120): the type it was made from
// (world slot 0xc by its cNameID +0x15c) - that type's cost (slot 0xa4) x
// 0.5, 0.1 if that's 0; none, 1. Anything else: objectSellValue 0x41ec7f,
// its cost x sellFactor
float World::sellValue(const PlacedObjects::Object &o) const {
  if (o.rubbleOf || !o.rubbleGroup.empty()) {
    if (const CatalogItem *item = o.rubbleOf ? ItemCatalog::get().findName(o.rubbleOf) : nullptr) {
      const float v = item->cost * Original::rubbleSellFactor;
      return v == 0.0f ? Original::rubbleSellAtLeast : v;
    }
    return Original::rubbleSellUntyped;
  }
  if (const CatalogItem *it = ItemCatalog::get().find(PlacedObjects::fileOf(o)))
    return it->cost * Original::sellFactor;
  return 0;
}

// zoo.exe 0x48e50d (ZTRubble's class slot 0x78, a piece taken away): every
// other piece on its list taken away too (world slot 0x1c, its own list
// cleared first so it doesn't take the rest again), the list let go. ours:
// each with an undo step of its own, no money
int World::removeRubbleGroup(const PlacedObjects::Object &gone) {
  int n = 0;
  for (int id : gone.rubbleGroup) {
    if (id == gone.id)
      continue;
    const int at = this->placedObjects.indexOf(id);
    if (at < 0)
      continue;
    UndoStep u{UndoStep::Kind::RemovedObject};
    u.object = this->placedObjects.objects()[at];
    u.money = 0;
    this->recordUndo(u);
    this->guests.buildingGone(at);
    this->placedObjects.remove(at);
    n++;
  }
  return n;
}

// The world facing (0 N, 2 E, 4 S, 6 W) that shows as the buy panel's icon
// does in this turn of the view (0 SE, 1 SW, 2 NW, 3 NE)
int World::worldFacing(int iconFacing) const {
  static const CompassDirection sides[4] = {CompassDirection::SE, CompassDirection::SW,
                                            CompassDirection::NW, CompassDirection::NE};
  CompassDirection want = sides[((iconFacing % 4) + 4) % 4];
  for (int f = 0; f < 8; f += 2) {
    float angle = f * 3.14159265f / 4.0f;
    if (this->worldRenderer.screenSide(std::sin(angle), -std::cos(angle)) == want)
      return f;
  }
  return 4;
}

// Where an object being placed goes, as the original puts it (zoo.exe
// zooViewMouse 0x4ded90: 0x4df6f9-0x4df7df, then FUN_0040f26c): in the tile
// under the cursor, each way by its footprint there (half tiles, as
// cFootprintX/Y; none counts as one):
// - one half tile: the middle of the quarter of the tile the cursor is in
//   (x 16 or 48 of the tile's 64);
// - more: whole tiles covered - the tile's middle when half the footprint is
//   odd (2, 6 half tiles: 1 or 3 tiles), its corner when it's even (4: two
//   tiles, the cursor's tile and the one before)
// (it was the half-tile grid round the cursor, so a building two tiles long
// could straddle tiles by where the cursor happened to be)
// An animal, a guest or a member of staff held over the map: at its footprint's
// place on the half tiles, as an object (zooViewMouse 0x4ded90: every held
// unit, by its class slot 0x94 footprint, then 0x40f26c): one half tile, its
// quarter's middle; more, the tile's middle when half the footprint is odd,
// its corner when even. measured 12-27, the Lab's Play original, unit +0x114
// with the pointer moved: a zookeeper (1 x 1) at .25 and .75 only, a black
// leopard and a tapir (1 x 2) at .5 the long way and .25 / .75 the other, a
// dolphin (2 x 4) at .0 and .5. Ours held and put them down at any point
void World::snapUnit(int fx, int fy, int facing, float &x, float &y) {
  if (facing & Original::footprintSwapMask)
    std::swap(fx, fy);
  auto snap = [](float v, int n) {
    const float tile = std::floor(v);
    if (n <= 1)
      return tile + (v - tile < 0.5f ? 0.25f : 0.75f);
    return tile + ((n / 2) % 2 == 1 ? 0.5f : 0.0f);
  };
  x = snap(x, fx);
  y = snap(y, fy);
}

// The likeness at the cursor plays its standing animation while it can go
// where it is, and stops on its frame while it can't, the game paused or not:
// the placing node's +8, "fits here" (set by zooViewMouse 0x4ded90 at
// 0x4df030, cleared by each refusal; too little cash leaves it set), and at
// 0x4df3b9 the held one's slot 0x40 (unitAnimAdvance 0x435bbe) with the real
// ms since the last frame (0x6394cc). measured 12-27, the Lab's Play original,
// paused: a zookeeper on open ground and a camel in its pen moved; the
// zookeeper outside the wall and the camel out of a pen didn't
void World::tickHeld(int ms) {
  int kind = 0, who = -1;
  bool fits = false;
  if (this->animals.carried >= 0)
    kind = 1, who = this->animals.carried, fits = this->animals.carriedFit;
  else if (this->guests.carried >= 0)
    kind = 2, who = this->guests.carried, fits = this->guests.carriedFit;
  else if (this->staff.carried >= 0)
    kind = 3, who = this->staff.carried, fits = this->staff.carriedFit;
  else if (this->animals.previewType >= 0)
    kind = 4, who = this->animals.previewType * 2 + (this->animalFemale ? 1 : 0),
    fits = this->animals.previewFit == Fences::Fit::Ok;
  else if (this->staff.previewType >= 0)
    kind = 5, who = this->staff.previewType, fits = this->staff.previewFit == Fences::Fit::Ok;
  // (asked again every frame, the pointer still or not: zoo.exe 0x4df36c ->
  // zooViewMouse 0x4ded90 at the held one's own place - what's in the way may
  // have walked off, or walked in)
  if (kind == 1 || kind == 4) {
    this->refitHeld();
    fits = kind == 1 ? this->animals.carriedFit : this->animals.previewFit == Fences::Fit::Ok;
  } else {
    this->clearInTheWay();
  }
  int played = this->animals.heldMs;
  if (kind != this->heldKind || who != this->heldWho)
    played = 0; // (from its first frame)
  else if (fits)
    played += ms;
  this->heldKind = kind;
  this->heldWho = who;
  this->animals.heldMs = this->guests.heldMs = this->staff.heldMs = played;
}

void World::snapObject(const std::string &file, int facing, float &x, float &y) {
  auto [fx, fy] = this->footprintOf(file);
  fx = std::max(1, fx);
  fy = std::max(1, fy);
  if ((facing & 6) == 2 || (facing & 6) == 6)
    std::swap(fx, fy);
  auto snap = [](float at, int n) {
    float tile = std::floor(at);
    if (n == 1)
      return tile + (at - tile < 0.5f ? 0.25f : 0.75f);
    return tile + ((n / 2) % 2 == 1 ? 0.5f : 0.0f);
  };
  x = snap(x, fx);
  y = snap(y, fy);
}

// (the object held: over everything where it can't go, or a big one -
// Fences::heldOver)
bool World::heldObjectOver() {
  const auto [fx, fy] = this->footprintOf(this->objectTool);
  return Fences::heldOver(this->ghostFit == Fences::Fit::Ok, fx, fy);
}

const World::TankFlags &World::tankFlagsOf(const std::string &file) {
  auto it = this->tankFlags.find(file);
  if (it != this->tankFlags.end())
    return it->second;
  TankFlags f;
  if (IniReader *ai = this->resourceManager->getIniReader(file)) {
    const std::string ints = "characteristics/integers";
    f.underwater = ai->getInt(ints, "cunderwater", 0) != 0;
    f.surface = ai->getInt(ints, "csurface", 0) != 0;
    f.deadOnLand = ai->getInt(ints,"cdeadonland",0)!=0;
    f.depth = ai->getInt(ints, "cdepth", 0);
    f.avoidEdges = ai->getInt(ints, "cavoidedges", 0);
    f.height = ai->getInt(ints, "cheight", 0);
    f.walkable = ai->getInt(ints, "walkable", 0) == 1;
    f.walkableByTall = ai->getInt(ints, "walkablebytall", 0) == 1;
    f.rubbleable = ai->getInt(ints, "crubbleable", 0) == 1;
    f.show = ai->getInt(ints, "cshow", 0) == 1; // (0x4b4c13: sete, == 1)
    f.swims = ai->getInt(ints, "cswims", 0) == 1;
    f.onlySwims = ai->getInt(ints, "conlyswims", 0) == 1;
    f.cube = ai->getInt(ints, "cusesplacementcube", 0) != 0;
    f.land = ai->getInt(ints, "cland", 1) == 1;
    f.placeX = ai->getInt(ints, "cplacementfootprintx", 0);
    f.placeY = ai->getInt(ints, "cplacementfootprinty", 0);
    delete ai;
  }
  return this->tankFlags[file] = f;
}

Fences::Fit World::objectFit(const std::string &file, float x, float y, int facing) {
  this->fitMessage = 0;
  const auto &flags=this->tankFlagsOf(file);
  auto [fx, fy] = this->footprintOf(file);
  fx = std::max(1, fx);
  fy = std::max(1, fy);
  if ((facing & 6) == 2 || (facing & 6) == 6)
    std::swap(fx, fy);
  float hx = fx / 4.0f, hy = fy / 4.0f;
  int x0 = static_cast<int>(std::floor(x - hx + 0.01f)), x1 = static_cast<int>(std::floor(x + hx - 0.01f));
  int y0 = static_cast<int>(std::floor(y - hy + 0.01f)), y1 = static_cast<int>(std::floor(y + hy - 0.01f));
  for (int ty = y0; ty <= y1; ty++)
    for (int tx = x0; tx <= x1; tx++) {
      const MapTile *t = this->worldMap.getTile(tx, ty);
      if (!t || !this->fences.insideZoo(tx, ty))
        return Fences::Fit::Outside;
      // (a path is no bar: zoo.exe's object check 0x4f7fbd asks no path
      // flag - measured 11-24, the Lab's Play original, Dinosaur Digs
      // tutorial: a fern bush put down on a brick path and on the paved rim
      // inside the new exhibit; ours refused both)
      // (water terrain - tile +0x83 & 3, the lake's 9 and 10 - takes only
      // what swims: unitFootprintFits 0x4f7fbd, not lenient, refuses a water
      // tile when slot 0xbc (cSwims, scenery type +0x12f) is clear and a land
      // tile when slot 0xc0 (cOnlySwims, +0x133) is set; measured 11-25, the
      // Lab's Play original, Marine Mania tutorial: the Swim with Dolphins
      // put down on the lagoon)
      const bool lake = t->terrainType == 9 || t->terrainType == 10;
      if (lake && !flags.swims && !flags.onlySwims)
        return Fences::Fit::Outside;
      // cOnlySwims (scenery type +0x133, the object's class slot 0xc0) only on
      // water terrain: "This object must be placed on water terrain." (zoo.exe
      // 0x505c0a, after tankCheckPlacement). Kelp has cDeadOnLand, not
      // cOnlySwims: it goes down on dry land and shows dead there - measured
      // 11-25, the Lab's Play original, Marine Mania tutorial: three of six
      // kelp clicked off the water stood dry on the slab and counted for the
      // tutorial's six; ours refused them with that message
      if (flags.onlySwims && !lake) {
        this->fitMessage = 10564;
        return Fences::Fit::Outside;
      }
      // Not cLand (scenery type +0x12e clear; not a fence): every tile water
      // terrain (+0x83 & 3) or a tank's (+0x85 & 0x20), else the same "This
      // object must be placed on water terrain." (zoo.exe 0x4df3e8, from
      // zooViewMouse at 0x4e016d -> 10564 at 0x4e630c). The show objects, ice
      // floes and Atlantean ruins: measured 2026-12-20, the Lab's Play
      // original - an orca ball held over grass shows red
      if (!flags.land && !lake) {
        const int on = this->fences.exhibitAt(tx, ty);
        const Fences::Exhibit *e = on >= 0 ? this->fences.exhibit(on) : nullptr;
        if (!e || !e->tank) {
          this->fitMessage = 10564;
          return Fences::Fit::Outside;
        }
      }
      // In a tank (zoo.exe 0x4df688): only what goes under the water or on
      // its surface ("This object can not be placed in a tank."); a surface
      // one deep enough ("...a deeper tank.": cDepth against the water's
      // level in subtiles); not by its wall if it keeps off them (cAvoidEdges:
      // "...next to a tank wall."), not on the ladder's tile ("...too close to
      // the ladder or platform of the tank.")
      if (this->fences.exhibitAt(tx, ty) >= 0)
        if (const Fences::Exhibit *e = this->fences.exhibit(this->fences.exhibitAt(tx, ty)))
          if (e->tank) {
            const TankFlags &tf = this->tankFlagsOf(file);
            // (the ladder first, whatever it is: 0x4e1589 before 0x4e15c0)
            if (this->fences.byTankLadder(*e, tx, ty)) {
              this->fitMessage = 10562;
              return Fences::Fit::InTheWay;
            }
            if (!tf.underwater && !tf.surface) {
              this->fitMessage = 10559;
              return Fences::Fit::Outside;
            }
            if (tf.surface && tf.depth > this->fences.waterLevel(*e)) {
              this->fitMessage = 10560;
              return Fences::Fit::Outside;
            }
            if (tf.avoidEdges > 0 && this->fences.byTankWall(*e, tx, ty, tf.avoidEdges - 1)) {
              this->fitMessage = 10599;
              return Fences::Fit::InTheWay;
            }
          }
      // No fence through it
      if (tx < x1 && this->fences.at(Fences::Edge{false, tx + 1, ty}))
        return Fences::Fit::InTheWay;
      if (ty < y1 && this->fences.at(Fences::Edge{true, tx, ty + 1}))
        return Fences::Fit::InTheWay;
    }
  // Nothing else standing where it would
  for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
    if (o.fence)
      continue;
    auto [ox, oy] = this->footprintOf(PlacedObjects::fileOf(o));
    ox = std::max(1, ox);
    oy = std::max(1, oy);
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(ox, oy);
    if (std::fabs(o.x - x) < hx + ox / 4.0f - 0.01f && std::fabs(o.y - y) < hy + oy / 4.0f - 0.01f)
      return Fences::Fit::InTheWay;
  }
  return Fences::Fit::Ok;
}

// zoo.exe 0x41038b (objectShowsDead), for an object (isKindOf objects): the
// habitat on its own tile (unitTile 0x40f8ac; habitat manager +0x28 grid),
// kept only if it's a tank (its slot 0x20), and that tank's water (+0x188,
// whole height units - ours waterLevel). Then, by its kind's flags
// (sceneryTypeLoad 0x4ba5b0):
// - cDeadOnLand: with no tank, dead if any tile under it isn't water
//   (0x44a5eb); in a tank, a cSurface kind dead once the water's gone (<= 0),
//   any other once the water is no higher than its cHeight
// - cDeadOnFlatWater: dead if any tile under it is water (0x4f2ad3)
// - cDeadUnderwater: dead in a tank with water in it (> 0)
// The tiles under it (0x44a3f6): its footprint's whole tiles, as objectFit
// counts them; water: tile +0x83 & 3, the lake's terrain (9, 10)
bool World::objectShowsDead(const PlacedObjects::Object &o) {
  if (o.fence || !(o.deadOnLand || o.deadOnFlatWater || o.deadUnderwater))
    return false;
  const Fences::Exhibit *tank = nullptr;
  const int at = this->fences.exhibitAt(static_cast<int>(std::floor(o.x)), static_cast<int>(std::floor(o.y)));
  if (at >= 0)
    if (const Fences::Exhibit *e = this->fences.exhibit(at))
      if (e->tank)
        tank = e;
  const int water = tank ? this->fences.waterLevel(*tank) : 0;
  bool land = false, wet = false;
  auto [fx, fy] = this->footprintOf(PlacedObjects::fileOf(o));
  fx = std::max(1, fx);
  fy = std::max(1, fy);
  if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
    std::swap(fx, fy);
  const float hx = fx / 4.0f, hy = fy / 4.0f;
  const int x0 = static_cast<int>(std::floor(o.x - hx + 0.01f)), x1 = static_cast<int>(std::floor(o.x + hx - 0.01f));
  const int y0 = static_cast<int>(std::floor(o.y - hy + 0.01f)), y1 = static_cast<int>(std::floor(o.y + hy - 0.01f));
  for (int ty = y0; ty <= y1; ty++)
    for (int tx = x0; tx <= x1; tx++)
      if (const MapTile *t = this->worldMap.getTile(tx, ty))
        (t->terrainType == 9 || t->terrainType == 10 ? wet : land) = true;
  if (o.deadOnLand) {
    if (land && !tank)
      return true;
    if (tank && (o.deadSurface ? water <= 0 : water <= o.height))
      return true;
  }
  if (o.deadOnFlatWater && wet)
    return true;
  return o.deadUnderwater && tank && water > 0;
}

// The objects' looks kept up to date (zoo.exe 0x4104cd, the objects' class
// slot 0x84: each time the tiles under them change - a tank's water a step up
// or down (0x5ae565 -> redrawTiles 0x5ae51e -> 0x44a0bf), land raised, a
// tank made or adjusted, a zoo loaded - and on placing (0x4f40af)): dead,
// showDead (slot 0x130, 0x44a6ae); else alive again (0x410540). ours: looked
// at every frame, which comes to the same. A building's dead look also puts
// out the guests inside (ZTBuilding::showDead 0x4174dd -> 0x5ae745), unless a
// zoo's loading (ours: its first look, as it's loaded or placed)
void World::updateDeadLooks() {
  auto &list = this->placedObjects.all();
  for (size_t i = 0; i < list.size(); i++) {
    PlacedObjects::Object &o = list[i];
    if (!(o.deadOnLand || o.deadOnFlatWater || o.deadUnderwater))
      continue;
    const bool dead = this->objectShowsDead(o);
    if (dead && !o.dead && o.deadChecked && o.subClass == "building") {
      const int out = this->guests.putOut(static_cast<int>(i));
      ZT_STEP("0x4174dd", "Dead look: the building's guests put out", {"what", o.typeName}, {"guests", out});
    }
    if (dead != o.dead)
      ZT_STEP(dead ? "0x44a6ae" : "0x410540", dead ? "Dead look (idledead)" : "Alive again (idle)",
              {"what", o.typeName}, {"id", o.id});
    o.dead = dead;
    o.deadChecked = true;
  }
}

void World::setAnimalTool(int type, bool female, int facing) {
  // (the building it was over no longer lit)
  if (type != this->animalTool)
    this->placedObjects.highlights.clear();
  // (Adopt's rotation handed to the zoo view, zoo.exe 0x4df56d: +0x370)
  this->animalFacing = facing;
  if (type == this->animalTool && female == this->animalFemale)
    return;
  this->animalTool = type;
  this->animalFemale = female;
  this->animals.previewType = -1;
  this->hoverPrice = -1;
  if (type >= 0)
    this->bulldozer = false;
}

void World::centreOnAnimal(int id) {
  if (const Animals::Member *m = this->animals.member(id))
    this->centreOn(m->x, m->y);
}

void World::pickUpStaff(int id) {
  this->assigning = -1; // (Assign turned off first - zoo.exe 0x618553)
  this->staff.carried = id;
  if (const auto *m = this->staff.member(id)) {
    this->heldFromX = m->x;
    this->heldFromY = m->y;
    this->shows.specialistPickedUp(id);
    this->staff.moveTo(id, this->heldFromX, this->heldFromY);
  }
  this->reindex(); // A carried DRT base must not block its old footprint.
}

// (zoo.exe 0x46ab75 - Guests::pickUp)
void World::pickUpGuest(int id) {
  this->guests.pickUp(id);
  this->reindex();
}

void World::centreOnStaff(int id) {
  if (const Staff::Member *m = this->staff.member(id))
    this->centreOn(m->x, m->y);
}

// (zoo.exe 0x48c5e9, each frame while the view's +0x43c is on and something's
// selected, paused too, 0x444046: the view centred on where it is, its
// height too (+0x114) - a DRT base, type 8031, on its helicopter (+0x158);
// whatever scrolls the view meanwhile does nothing, 0x418dec, 0x419f4f)
void World::followTracked() {
  if (this->tracked < 0)
    return;
  float x = 0, y = 0, z = 0;
  if (this->trackedKind == Unit::Animal) {
    const Animals::Member *m = this->animals.member(this->tracked);
    if (!m) {
      this->tracked = -1;
      return;
    }
    x = m->x, y = m->y, z = this->animals.heightOf(*m, this->worldMap);
  } else if (this->trackedKind == Unit::Guest) {
    const Guests::Guest *g = this->guests.guest(this->tracked);
    if (!g) {
      this->tracked = -1;
      return;
    }
    x = g->x, y = g->y, z = this->guests.heightOf(*g);
  } else {
    const Staff::Member *m = this->staff.member(this->tracked);
    if (!m) {
      this->tracked = -1;
      return;
    }
    const Staff::Type &t = this->staff.types()[m->type];
    x = m->x, y = m->y, z = this->staff.heightOf(*m, this->worldMap);
    if (t.kind == Staff::Kind::Helicopter && m->heliStage == Staff::HeliStage::Parked) {
      const auto pad = Staff::baseTurn(m->baseFacing, t.padX, t.padY);
      x += pad.first, y += pad.second, z += t.padZ;
    } else if (t.kind == Staff::Kind::Helicopter) {
      x = m->heliX, y = m->heliY, z = m->heliZ;
    }
  }
  this->worldRenderer.centreOnWorld(x, y, z);
}

void World::centreOn(float x, float y) {
  const MapTile *t = this->worldMap.getTile(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
  this->worldRenderer.centreOnWorld(x, y, t ? static_cast<float>(t->height) : 0.0f);
}

void World::setFilterTool(bool on) {
  if (on == this->filterTool)
    return;
  this->filterTool = on;
  this->fences.filterFacing = 2;
  this->fences.previewFilterX = -1;
  if (on)
    this->fences.preview.clear();
  this->hoverPrice = -1;
  this->hoverTileX = -1;
  if (on)
    this->bulldozer = false;
}

void World::dropHovered() {
  this->staff.hovered = this->animals.hovered = this->guests.hovered = this->placedObjects.hovered = -1;
  this->fences.hoverPlatform = this->fences.hoverFilter = -1;
  this->fences.hoverGate = {false, -1, -1};
  this->hoverTipText.clear();
  this->hoverWallTop = false;
}

// zoo.exe 0x4a7272: each thing is tested as it's drawn (0x4333c2: a solid
// pixel of it under the cursor), and the last one that passes - the one in
// front - is what's pointed at
World::Pointed World::pointedThing(float lx, float ly) {
  Pointed p;
  float best = -1e30f, depth = -1e30f;
  const int object = this->placedObjects.pick(lx, ly, worldRenderer, worldMap, &depth);
  if (object >= 0) {
    p.object = object;
    best = depth;
  }
  const int item = this->items.pick(lx, ly, worldRenderer, worldMap, &depth);
  if (item >= 0 && depth > best) {
    p = {};
    p.item = item;
    best = depth;
  }
  const int filter = this->fences.filterAt(lx, ly, worldRenderer, worldMap, &depth);
  if (filter >= 0 && depth > best) {
    p = {};
    p.filter = filter;
    best = depth;
  }
  Fences::Edge e;
  const int platform = this->fences.platformAt(lx, ly, worldRenderer, worldMap, &e, &depth);
  if (platform >= 0 && depth > best) {
    p = {};
    p.platform = platform;
    p.edge = e;
    best = depth;
  }
  if (this->fences.pieceAt(lx, ly, worldRenderer, worldMap, e) && this->fences.piecePixel && this->fences.pieceDepth > best) {
    if (this->fences.at(e)) {
      p = {};
      p.fence = true;
      p.edge = e;
    }
  }
  return p;
}

void World::hoverOff() {
  this->dropHovered();
  this->objectGhost = false;
  this->animals.previewType = -1;
  this->fences.previewFilterX = -1;
  if (this->dragging)
    return;
  if (this->fenceTool >= 0)
    this->fences.preview.clear();
  this->hoverPrice = -1;
  this->hoverTileX = -1;
}

bool World::cancelLine() {
  if (!this->line.active)
    return false;
  this->line = {};
  this->pathDragging = false;
  this->deckPreview.clear();
  this->pathPreview.clear();
  this->hoverPrice = -1;
  return true;
}

// measured: in the original (the Lab's Play original, 2026-11-11) a right
// click while a fence or path is being dragged takes the drag back - its
// preview gone, nothing laid when the button's let go - and keeps the tool
// zoo.exe zooViewMouse 0x4ded90: a unit put down where another stands is
// refused, "This object cannot be placed because there is something in the
// way." (10555) - tileThingsCross 0x427360, each thing on the tile whose
// screen box crosses the new one's. ours: the boxes taken as half a tile
// round each, as Animals::canPlace takes them for another animal. measured
// 11-23, the Lab's Play original, Tutorial 2: a zookeeper over the Bengal
// tiger just adopted, red and refused with 10555; ours hired it there
bool World::animalInTheWay(float x, float y) const {
  for (const Animals::Member &m : this->animals.members())
    if (!m.hidden && std::fabs(m.x - x) < 0.5f && std::fabs(m.y - y) < 0.5f)
      return true;
  return false;
}

// zoo.exe 0x4dfc95, for an animal held where it can't go (0x4e134e): on each
// tile under its footprint (slot 0x98: cFootprintX/Y, its own even in a crate
// or egg), every unit is gathered and drawn red (slot 0xd0), and whatever
// fills the tile's quarters (0x4dfe84) that it can't stand over: slot 0xb8,
// 0x4147fd -> 0x4147b5 for all scenery, buildings and filters alike, its
// type's walkable, for a cTall animal walkableByTall. measured 2026-12-31, the Lab's Play original: a hammerhead
// held over a dolphin lit it red, and over the path a guest; 12-14, an
// allosaurus egg and a plains zebra held over a Kids Arcade lit it red,
// moved off it not
void World::lightInTheWay(float x, float y, int footX, int footY, int facing, bool tall) {
  this->clearInTheWay();
  this->litInTheWay = true;
  if (facing & Original::footprintSwapMask)
    std::swap(footX, footY);
  std::set<std::pair<int, int>> under;
  for (int i = 0; i < footX; i++)
    for (int j = 0; j < footY; j++) {
      const int tx = static_cast<int>(std::floor(x + (1 - footX) * 0.25f + i * 0.5f));
      const int ty = static_cast<int>(std::floor(y + (1 - footY) * 0.25f + j * 0.5f));
      if (this->fences.insideZoo(tx, ty))
        under.insert({tx, ty});
    }
  auto on = [&](float px, float py) {
    return under.count({static_cast<int>(std::floor(px)), static_cast<int>(std::floor(py))}) > 0;
  };
  for (const Animals::Member &m : this->animals.members()) {
    if (m.id == this->animals.carried || m.eaten || std::fabs(m.x - x) > 8.0f || std::fabs(m.y - y) > 8.0f)
      continue;
    const auto tiles = this->animals.mapTiles(m);
    if (std::any_of(tiles.begin(), tiles.end(), [&](const std::pair<int, int> &t) { return under.count(t) > 0; }))
      this->animals.inTheWay.push_back(m.id);
  }
  for (const Guests::Guest &g : this->guests.guests())
    if (!g.hidden && on(g.x, g.y))
      this->guests.inTheWay.push_back(g.id);
  for (const Staff::Member &m : this->staff.members()) {
    if (this->staff.types()[m.type].kind != Staff::Kind::Helicopter) {
      if (on(m.x, m.y))
        this->staff.inTheWay.push_back(m.id);
      continue;
    }
    // (a DRT base: a building, scenery/building/helibase.ai)
    const auto [bw, bh] = this->staff.baseFoot(m.type, m.baseFacing);
    if (std::any_of(under.begin(), under.end(), [&, w = bw, h = bh](const std::pair<int, int> &t) {
          return std::fabs(t.first + 0.5f - m.x) < w * 0.5f && std::fabs(t.second + 0.5f - m.y) < h * 0.5f;
        }))
      this->staff.inTheWay.push_back(m.id);
  }
  for (size_t i = 0; i < this->fences.filters().size(); i++) {
    const Fences::Filter &f = this->fences.filters()[i];
    const Fences::FilterType &k = this->fences.filterType(f.file);
    if (std::any_of(under.begin(), under.end(), [&](const std::pair<int, int> &t) {
          return t.first >= f.x && t.first < f.x + k.footprintX && t.second >= f.y && t.second < f.y + k.footprintY;
        }))
      this->fences.filtersInTheWay.push_back(static_cast<int>(i));
  }
  for (size_t i = 0; i < this->placedObjects.all().size(); i++) {
    const PlacedObjects::Object &o = this->placedObjects.all()[i];
    if (o.fence || std::fabs(o.x - x) > 16.0f || std::fabs(o.y - y) > 16.0f)
      continue;
    const std::string file = PlacedObjects::fileOf(o);
    const TankFlags &flags = this->tankFlagsOf(file);
    if (tall ? flags.walkableByTall : flags.walkable)
      continue;
    auto [ox, oy] = this->footprintOf(file);
    ox = std::max(1, ox);
    oy = std::max(1, oy);
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(ox, oy);
    // (any half tile of its footprint over any of the object's)
    if (std::fabs(o.x - x) < (ox + footX) / 4.0f - 0.01f && std::fabs(o.y - y) < (oy + footY) / 4.0f - 0.01f)
      this->placedObjects.highlights.push_back(static_cast<int>(i));
  }
}

void World::refitHeld() {
  if (this->animals.carried >= 0) {
    this->animals.hold(this->animals.carried, this->worldMap, this->fences);
    this->clearInTheWay();
    const Animals::Member *m = this->animals.member(this->animals.carried);
    if (m && !this->animals.carriedFit) {
      const auto &t = this->animals.types()[m->type];
      const auto age = t.forAge(m->baby);
      this->lightInTheWay(m->x, m->y, age.footX, age.footY, Animals::facingOf(*m), m->baby ? t.youngTall : t.tall);
    }
    return;
  }
  const int type = this->animals.previewType;
  if (type < 0)
    return;
  const float x = this->animals.previewX, y = this->animals.previewY;
  this->animals.previewFit = this->animals.canPlace(type, x, y, this->worldMap, this->fences,
                                                    this->animals.previewFacing, this->animals.adoptsAsEgg(type));
  this->clearInTheWay();
  const auto &t = this->animals.types()[type];
  const bool fits = this->animals.previewFit == Fences::Fit::Ok;
  if (!fits)
    this->lightInTheWay(x, y, t.footX, t.footY, this->animals.previewFacing, t.tall);
  // (zoo.exe 0x5ce19f: more than the cash, red - #71)
  this->animals.previewPoor = fits && !this->canAfford(t.cost);
  this->hoverPrice = fits ? t.cost : 0;
}

// zoo.exe 0x4e1542: with no message yet and something lit, 10555 "This object
// cannot be placed because there is something in the way."
int World::refusedMessage(Fences::Fit fit) const {
  if (this->animals.placeMessage)
    return this->animals.placeMessage;
  const bool lit = !this->animals.inTheWay.empty() || !this->guests.inTheWay.empty() ||
                   !this->staff.inTheWay.empty() || !this->fences.filtersInTheWay.empty() ||
                   (this->litInTheWay && !this->placedObjects.highlights.empty());
  return fit != Fences::Fit::Ok && lit ? 10555 : 0;
}

void World::clearInTheWay() {
  if (!this->litInTheWay)
    return;
  this->litInTheWay = false;
  this->animals.inTheWay.clear();
  this->guests.inTheWay.clear();
  this->staff.inTheWay.clear();
  this->fences.filtersInTheWay.clear();
  this->placedObjects.highlights.clear();
}

// The DRT base is a building (scenery/building/helibase.ai), put down by
// Hire Staff as an object (zoo.exe 0x4e58f9 -> setPlaceItem 0x4f189a with
// the helibase's objects type): the objects' fit, so another object standing
// in its footprint, or a fence through it, is in the way - as objectFit
// asks. measured 11-23, the Lab's Play original, Dinosaur Digs tutorial: the
// base red over the raised plaza with the T. rex statue on it; ours green
bool World::baseInTheWay(int type, float wx, float wy, int facing) {
  if (type < 0 || type >= static_cast<int>(this->staff.types().size()) ||
      this->staff.types()[type].kind != Staff::Kind::Helicopter)
    return false;
  const auto [px, py] = this->staff.placementPoint(type, wx, wy, facing);
  const auto [fw, fh] = this->staff.baseFoot(type, facing);
  for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
    if (o.fence)
      continue;
    auto [ox, oy] = this->footprintOf(PlacedObjects::fileOf(o));
    ox = std::max(1, ox);
    oy = std::max(1, oy);
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(ox, oy);
    if (std::fabs(o.x - px) < fw * 0.5f + ox / 4.0f - 0.01f && std::fabs(o.y - py) < fh * 0.5f + oy / 4.0f - 0.01f)
      return true;
  }
  const int x0 = static_cast<int>(std::floor(px - fw * 0.5f)), y0 = static_cast<int>(std::floor(py - fh * 0.5f));
  for (int ty = y0; ty < y0 + fh; ty++)
    for (int tx = x0; tx < x0 + fw; tx++) {
      if (tx < x0 + fw - 1 && this->fences.at(Fences::Edge{false, tx + 1, ty}))
        return true;
      if (ty < y0 + fh - 1 && this->fences.at(Fences::Edge{true, tx, ty + 1}))
        return true;
    }
  return false;
}

bool World::cancelTool() {
  if (this->cancelLine())
    return true;
  // The bulldozer's drag taken back, the tool kept; the button's release
  // then takes nothing (zoo.exe 0x509870, the bulldozer's class slot at
  // 0x630a20: bulldozeDrag(0), +8 cleared, +9 set)
  if (this->bulldozer && this->bulldozeDrag.pressed && this->bulldozeDrag.dragging) {
    this->bulldozeDrag.dragging = false;
    this->bulldozeDrag.cancelled = true;
    this->clearBulldozeRect();
    return true;
  }
  // (a guest held: back where it was - zoo.exe endPlacing 0x443df7)
  if (this->guests.carried >= 0) {
    this->guests.putBack();
    this->reindex();
    return true;
  }
  // (an animal or a staff member alike: 0x46b386, its place from +0x410)
  if (this->animals.carried >= 0) {
    const int id = this->animals.carried;
    if (const Animals::Member *m = this->animals.member(id)) {
      const float x = this->heldFromX, y = this->heldFromY;
      const int type = m->type, ex = this->fences.exhibitAt(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
      this->animals.snapshot(ex, this->worldMap, this->fences, Animals::Change::Animal);
      this->animals.drop(id, x, y, this->fences);
      // (its height too: zoo.exe 0x46b3d8 puts all of +0x410 back)
      if (Animals::Member *back = this->animals.member(id))
        back->swimZ = back->swimTo = this->heldFromZ;
      this->animals.react(ex, Animals::Change::Animal, "", type, false, this->worldMap, this->fences);
    }
    this->animals.carried = -1;
    this->reindex();
    return true;
  }
  if (this->staff.carried >= 0) {
    const int id = this->staff.carried;
    this->staff.carried = -1;
    this->staff.moveTo(id, this->heldFromX, this->heldFromY);
    this->staff.placed(id, this->worldMap, this->fences);
    this->reindex();
    return true;
  }
  const bool drag = this->dragging || this->pathDragging;
  this->assigning = -1;
  this->dragging = false;
  this->fences.preview.clear();
  if (this->pathDragging) {
    this->pathDragging = false;
    this->smartPlan = false;
    this->pathPreview.clear();
    this->pathLast = {-1, -1};
    this->hoverPrice = -1;
  }
  return drag;
}

void World::cycleFenceMode(int step) {
  int n = (static_cast<int>(this->fenceMode) + step + 4) % 4;
  this->fenceMode = static_cast<FenceMode>(n);
  if (this->dragging && this->dragMoved) {
    // Re-lay the drag in the new mode, to where the cursor is
    this->layDrag(this->dragVertexX, this->dragVertexY);
    this->hoverPrice = this->fencePreviewPrice();
  }
}

const char *World::fenceModeName(FenceMode m) {
  switch (m) {
  case FenceMode::Bend: return "Bend";
  case FenceMode::BendOther: return "Bend (other way)";
  case FenceMode::Straight: return "Straight";
  default: return "Rectangle";
  }
}

// zoo.exe 0x48e56c (fences: the zoo view's +0x3af set): the drag's fence,
// from the piece pressed (its tile and side) to the cursor (in 64ths of a
// tile). An L: first along the pressed piece's own way (x for a top or
// bottom side, y for a left or right one), then across. The far leg's side
// is picked by where the cursor is from the pressed piece's middle
// (0x40f26c with 0x49336d's point: 32,0 top, 63,32 right, 32,63 bottom,
// 0,32 left), moving the cursor's tile one back or on so the leg runs up
// the grid line the cursor is nearest; once the cursor is across the
// pressed piece (its tile's far half, or a tile beyond), a piece turns the
// corner (0x48ed20's cases), and a far leg going back over the first leg's
// end starts one tile short of it. Each leg 0x48ec4b (x) and 0x48eb89 (y).
void World::layOriginalDrag(int x64, int y64) {
  this->fences.preview.clear();
  auto add = [&](int tx, int ty, int side) {
    const Fences::Edge e = sideEdge(tx, ty, side);
    for (auto &p : this->fences.preview)
      if (p.first == e)
        return;
    this->fences.preview.push_back({e, this->fences.canPlace(e, this->worldMap)});
  };
  auto sign = [](int v) { return v > 0 ? 1 : v < 0 ? -1 : 0; };
  const int ax = this->pressTileX, ay = this->pressTileY, side = this->pressSide;
  int cx = static_cast<int>(std::floor(x64 / 64.0)), cy = static_cast<int>(std::floor(y64 / 64.0));
  const int subX = x64 - cx * 64, subY = y64 - cy * 64;
  // The pressed piece's middle
  static const int mid[8][2] = {{32, 0}, {63, 0}, {63, 32}, {63, 63}, {32, 63}, {0, 63}, {0, 32}, {0, 0}};
  const int px = ax * 64 + mid[side & 7][0], py = ay * 64 + mid[side & 7][1];
  const bool xFirst = side == 0 || side == 4; // (+0x3d0: 1, else 2)
  int xSide = side, ySide = side;             // (+0x3d8, +0x3dc)
  if (xFirst) {
    if (side == 0) {
      if (x64 < px) {
        if (y64 < py) { ySide = 2; cx--; } else ySide = 6;
      } else {
        if (y64 < py) { ySide = 6; cx++; } else ySide = 2;
      }
    } else {
      if (x64 > px) {
        if (y64 > py) { ySide = 6; cx++; } else ySide = 2;
      } else {
        if (y64 <= py) ySide = 6; else { ySide = 2; cx--; }
      }
    }
  } else {
    if (side == 6) {
      if (y64 < py) {
        if (x64 < px) { xSide = 4; cy--; } else xSide = 0;
      } else {
        if (x64 < px) { xSide = 0; cy++; } else xSide = 4;
      }
    } else {
      if (y64 > py) {
        if (x64 > px) { xSide = 0; cy++; } else xSide = 4;
      } else {
        if (x64 <= px) xSide = 0; else { xSide = 4; cy--; }
      }
    }
  }
  int dx = cx - ax, dy = cy - ay;
  const int sx = sign(dx), sy = sign(dy);
  // Across the pressed piece: a piece turns the corner
  bool corner = false;
  switch (side) {
  case 0: corner = sy > 0 || (sy == 0 && subY > 32); break;
  case 4: corner = sy < 0 || (sy == 0 && subY < 32); break;
  case 2: corner = sx < 0 || (sx == 0 && subX < 32); break;
  default: corner = sx > 0 || (sx == 0 && subX > 32); break;
  }
  // The far leg going back over the near leg's end
  const bool back = xFirst ? ((ySide == 6 && sx > 0) || (ySide == 2 && sx < 0))
                           : ((xSide == 4 && sy < 0) || (xSide == 0 && sy > 0));
  add(ax, ay, side);
  int tx = ax, ty = ay;
  auto legX = [&](int n) { for (int i = 0; i != n; i += sx) { tx += sx; add(tx, ty, xSide); } };
  auto legY = [&](int n) { for (int i = 0; i != n; i += sy) { ty += sy; add(tx, ty, ySide); } };
  if (xFirst) {
    if (back)
      dx -= sx;
    if (sx)
      legX(dx);
    if (back)
      tx += sx;
    if (corner)
      add(tx, ty, ySide);
    if (sy)
      legY(dy);
  } else {
    if (back)
      dy -= sy;
    if (sy)
      legY(dy);
    if (back)
      ty += sy;
    if (corner)
      add(tx, ty, xSide);
    if (sx)
      legX(dx);
  }
  this->dragMoved = this->fences.preview.size() > 1;
}

// The drag's fence from the press's grid point to the one at the cursor,
// in the current mode
void World::layDrag(int vx, int vy) {
  this->fences.preview.clear();
  this->dragVertexX = vx;
  this->dragVertexY = vy;
  auto add = [&](const Fences::Edge &e) {
    for (auto &p : this->fences.preview)
      if (p.first == e)
        return;
    this->fences.preview.push_back({e, this->fences.canPlace(e, this->worldMap)});
  };
  // Along one grid line from (x0, y0) to (x1, y1)
  auto run = [&](int x0, int y0, int x1, int y1) {
    while (x0 != x1) {
      int nx = x0 + (x1 > x0 ? 1 : -1);
      add({true, std::min(x0, nx), y0});
      x0 = nx;
    }
    while (y0 != y1) {
      int ny = y0 + (y1 > y0 ? 1 : -1);
      add({false, x0, std::min(y0, ny)});
      y0 = ny;
    }
  };
  const int px = this->pressVertexX, py = this->pressVertexY;
  bool xFirst = this->firstAxis != 1;
  switch (this->fenceMode) {
  case FenceMode::BendOther:
    xFirst = !xFirst;
    [[fallthrough]];
  case FenceMode::Bend:
    if (xFirst) {
      run(px, py, vx, py);
      run(vx, py, vx, vy);
    } else {
      run(px, py, px, vy);
      run(px, vy, vx, vy);
    }
    break;
  case FenceMode::Straight:
    if (std::abs(vx - px) >= std::abs(vy - py))
      run(px, py, vx, py);
    else
      run(px, py, px, vy);
    break;
  case FenceMode::Box:
    run(px, py, vx, py);
    run(vx, py, vx, vy);
    run(vx, vy, px, vy);
    run(px, vy, px, py);
    break;
  }
}

// zoo.exe 0x489f53: the walls dragged, priced from the height they started
// at (0x4ef687) - negative: money back
double World::wallDragPrice() const {
  const Fences::Exhibit *ex = this->wallDrag.tank >= 0 ? this->fences.exhibit(this->wallDrag.tank) : nullptr;
  if (!ex)
    return 0;
  return this->fences.wallChangeCost(ex->id, ex->wallSub - this->wallDrag.steps, ex->wallSub);
}

// (shown by the cursor as the original: the price cut to dollars, 0x443d97
// keeps it as an int)
int World::wallDragCost() const { return static_cast<int>(std::abs(this->wallDragPrice())); }

void World::mouseMove(int x, int y) {
  this->lastMouseX = x;
  this->lastMouseY = y;
  // A tank wall dragged: the walls follow the cursor up and down, a step
  // a height unit, the price beside it (as the original)
  if (this->wallDrag.tank >= 0) {
    const Camera &cam = worldRenderer.getCamera();
    float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
    Camera &c = worldRenderer.getCamera();
    float saved = c.zoom;
    c.zoom = zoom;
    float x0, y0, x1, y1, d;
    worldRenderer.worldToScreenF(0, 0, 0, x0, y0, d);
    worldRenderer.worldToScreenF(0, 0, 1, x1, y1, d);
    c.zoom = saved;
    float unit = std::max(1.0f, (y0 - y1) * zoom); // (a step: a height unit)
    int want = static_cast<int>((this->wallDrag.pressY - y) / unit);
    const int id = this->wallDrag.tank;
    // (measured in the original, 2026-11-07: the walls go a step further
    // only while the whole drag's price is within the cash - $764 and a $627
    // step: one step however far the mouse goes; $100: none - and letting go
    // charges that price, #72. zoo.exe 0x489efc: the price from the height
    // it started at, 0x4ef687 - free, or money back, always affordable)
    const int from = this->fences.exhibit(id) ? this->fences.exhibit(id)->wallSub - this->wallDrag.steps : 0;
    auto affords = [&](int steps) { return this->canAfford(this->fences.wallChangeCost(id, from, from + steps)); };
    while (this->wallDrag.steps < want && this->fences.canAdjustWall(id, 1) &&
           (this->wallDrag.steps < 0 || affords(this->wallDrag.steps + 1))) {
      this->fences.adjustWall(id, 1);
      this->wallDrag.steps++;
    }
    while (this->wallDrag.steps > want && this->fences.canAdjustWall(id, -1) &&
           (this->wallDrag.steps > 0 || affords(this->wallDrag.steps - 1))) {
      this->fences.adjustWall(id, -1);
      this->wallDrag.steps--;
    }
    this->hoverPrice = this->wallDragCost();
    return;
  }
  // (what was pointed at before let go first, then found again: with a thing
  // held, the name of the last one stayed beside it)
  this->dropHovered();
  if (this->bulldozer && this->bulldozeDrag.pressed) {
    // zoo.exe bulldozeMouse 0x509071 (0x4ec0b4): the cursor still on the
    // pressed tile and no more than 16 pixels from the press, it's a click
    // (a drag brought back there is one again); off that tile or further,
    // a drag - not after a right click took this press's drag back (+9,
    // 0x509870), until the button's let go
    {
      float cx = 0, cy = 0;
      const bool on = this->pick(x, y, cx, cy);
      const bool atPress = std::abs(x - this->bulldozeDrag.pressX) <= Original::bulldozeClickPixels &&
                           std::abs(y - this->bulldozeDrag.pressY) <= Original::bulldozeClickPixels &&
                           (!on || (static_cast<int>(std::floor(cx)) == this->bulldozeDrag.tx0 &&
                                    static_cast<int>(std::floor(cy)) == this->bulldozeDrag.ty0));
      if (atPress) {
        if (this->bulldozeDrag.dragging) {
          this->bulldozeDrag.dragging = false;
          this->clearBulldozeRect();
        }
      } else if (!this->bulldozeDrag.dragging && !this->bulldozeDrag.cancelled && this->bulldozeDrag.onMap) {
        this->bulldozeDrag.dragging = true;
      }
    }
    if (this->bulldozeDrag.dragging) {
      float wx, wy;
      if (this->pick(x, y, wx, wy)) {
        this->bulldozeDrag.tx1 = static_cast<int>(std::floor(wx));
        this->bulldozeDrag.ty1 = static_cast<int>(std::floor(wy));
      }
      this->highlight = {false, -1, -1};
      this->bulldozeDeck = this->bulldozePath = {-1, -1};
      this->fences.highlightFilter = -1;
      this->placedObjects.highlight = -1;
      this->bulldozeTip.clear();
      this->gatherBulldozeRect();
      return;
    }
  }
  if (this->bulldozer) {
    // What it would take away, drawn red, with what would come back for it
    // ("$56") and its name (as the original). In the order a click takes
    // them: a filter, a walkway deck, a fence, a path tile.
    this->highlight = {false, -1, -1};
    this->bulldozeDeck = this->bulldozePath = {-1, -1};
    this->fences.highlightFilter = -1;
    this->placedObjects.highlight = -1;
    this->hoverPrice = -1;
    this->bulldozeTip.clear();
    this->bulldozeBlocked = false;
    this->highlightPlatform = false;
    auto item = [](const std::string &file) -> const CatalogItem * {
      for (const CatalogItem &it : ItemCatalog::get().all())
        if (it.file == file)
          return &it;
      return nullptr;
    };
    Pointed on;
    {
      const Camera &cam = worldRenderer.getCamera();
      float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
      float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
      Camera &c = worldRenderer.getCamera();
      float saved = c.zoom;
      c.zoom = zoom;
      on = this->pointedThing(lx, ly);
      const int f = on.filter;
      c.zoom = saved;
      if (f >= 0) {
        this->fences.highlightFilter = f;
        // (what it sells for: ZTTankFilter::sellValue 0x50c961)
        this->hoverPrice = static_cast<int>(std::lround(this->fences.sellValue(f)));
        this->bulldozeTip = this->fences.filters()[f].name;
        return;
      }
    }
    // A tank's diver platform or its ladder: red by itself, with its tank's
    // name and its wall piece's price; a click asks to take that wall
    // (string 160). measured 12-27, the Lab's Play original: "Tank 2", $100
    if (on.platform >= 0) {
      this->highlight = on.edge;
      this->highlightPlatform = true;
      this->hoverPrice = this->fences.refundOf(on.edge);
      if (const Fences::Exhibit *ex = this->fences.exhibit(on.platform))
        this->bulldozeTip = ex->name;
      return;
    }
    // Scenery (rocks, trees, ...): red, its name, 80% back (as the
    // original: a Small Rock $60, a Large Rock $120)
    // (not what its data keeps - cDeletable, food and dung with it - nor what
    // stands outside the zoo: bulldozeThing 0x508f36, deleteHovered 0x509241.
    // measured 12-27, the Lab's Play original: over the entrance and a tree
    // outside the wall nothing lights)
    if (on.item >= 0) {
      this->bulldozeBlocked = true;
      return;
    }
    {
      const int o = on.object;
      if (o >= 0) {
        const PlacedObjects::Object &obj = this->placedObjects.objects()[o];
        if ((!obj.deletable && !this->fences.isEditing()) ||
            !this->fences.insideZoo(static_cast<int>(std::floor(obj.x)), static_cast<int>(std::floor(obj.y)))) {
          this->bulldozeBlocked = true;
          return;
        }
        const CatalogItem *it = item(PlacedObjects::fileOf(obj));
        this->placedObjects.highlight = o;
        this->hoverPrice = static_cast<int>(std::lround(this->sellValue(obj)));
        this->bulldozeTip = it ? it->name : obj.name;
        return;
      }
    }
    int dtx, dty;
    if (this->deckAt(x, y, dtx, dty)) {
      this->bulldozeDeck = {dtx, dty};
      const CatalogItem *it = item("paths/" + this->walkways.at(dtx, dty)->type + ".ai");
      this->hoverPrice = it ? static_cast<int>(std::lround(it->cost * 2 * Original::sellFactor)) : 0;
      if (it)
        this->bulldozeTip = it->name;
      return;
    }
    Fences::Edge e;
    if (this->pickFence(x, y, e)) {
      this->highlight = e;
      if (const Fences::Piece *p = this->fences.at(e)) {
        this->hoverPrice = this->fences.refundOf(e);
        this->bulldozeTip = this->fences.types()[p->type].name;
      }
      return;
    }
    float wx, wy;
    if (this->pick(x, y, wx, wy)) {
      int tx = static_cast<int>(std::floor(wx)), ty = static_cast<int>(std::floor(wy));
      if (this->worldMap.isPath(tx, ty) && !this->fences.insideZoo(tx, ty)) {
        this->bulldozeBlocked = true;
      } else if (this->worldMap.isPath(tx, ty)) {
        this->bulldozePath = {tx, ty};
        const CatalogItem *it =
            item("paths/" + this->worldMap.getPathTypes()[this->worldMap.getPathType(tx, ty)] + ".ai");
        this->hoverPrice = it ? static_cast<int>(std::lround(it->cost * Original::sellFactor)) : 0;
        if (it)
          this->bulldozeTip = it->name;
      }
    }
    return;
  }
  if (!this->pathTool.empty()) {
    float wx, wy;
    if (!this->pick(x, y, wx, wy)) {
      if (!this->pathDragging)
        this->pathPreview.clear();
      return;
    }
    int tx = static_cast<int>(std::floor(wx)), ty = static_cast<int>(std::floor(wy));
    if (this->line.active) {
      // (a drag only once the mouse has really moved: pressed on a deck's
      // side, the tile nearest is the ground in front)
      bool away = std::abs(x - this->line.pressX) + std::abs(y - this->line.pressY) > 8;
      if (this->line.pressed && !away && !this->line.moved && !this->line.clicked) {
        this->line.ex = this->line.sx;
        this->line.ey = this->line.sy;
      } else {
        this->aimLine(x, y);
      }
      if (this->line.pressed && away && (this->line.ex != this->line.sx || this->line.ey != this->line.sy))
        this->line.moved = true;
      this->layDeckPreview();
    } else if (this->pathDragging) {
      if (Features::pathModes) {
        this->layPathDrag(tx, ty);
        this->pathLast = {tx, ty};
      } else {
        this->addPathTile(tx, ty);
      }
      this->planSmartPath();
    } else {
      int dtx, dty;
      this->hoverDeck = {-1, -1};
      if (Features::elevatedPaths && raisable(this->pathTool) && this->deckAt(x, y, dtx, dty)) {
        this->hoverDeck = {dtx, dty};
        this->pathPreview.clear();
      } else {
        this->pathPreview = {{{tx, ty}, pathFit(tx, ty)}};
      }
    }
    int n = 0;
    if (this->line.active || this->smartPlan) {
      // Decks cost twice a path tile (their posts); what's there already
      // nothing
      for (auto &p : this->deckPreview)
        n += p.ok ? (p.ground ? (this->worldMap.isPath(p.x, p.y) ? 0 : 1)
                              : (this->walkways.at(p.x, p.y) ? 0 : 2))
                  : 0;
      n *= this->pathCost;
    } else {
      for (auto &p : this->pathPreview)
        n += p.second == Fences::Fit::Ok ? this->pathTilePrice(p.first.first, p.first.second) : 0;
    }
    this->hoverPrice = n;
    return;
  }
  // A guest picked up follows the cursor, green where it can be put down
  if (this->guests.carried >= 0) {
    float wx, wy;
    if (this->pick(x, y, wx, wy))
      if (Guests::Guest *g = const_cast<Guests::Guest *>(this->guests.guest(this->guests.carried))) {
        snapUnit(1, 1, 0, wx, wy); // (guests.ai: cFootprintX/Y 1)
        g->x = wx;
        g->y = wy;
        this->guests.carriedFit = this->guests.canPutDown(wx, wy, this->guests.carriedMessage);
      }
    return;
  }
  // A staff member picked up follows the cursor
  if (this->staff.carried >= 0) {
    float wx, wy;
    const int id = this->staff.carried;
    const Staff::Member *held = this->staff.member(id);
    if (this->pickStaff(x, y, held ? held->type : -1, wx, wy)) {
      if (const Staff::Member *m = this->staff.member(id)) {
        if (this->staff.types()[m->type].kind != Staff::Kind::Helicopter)
          snapUnit(1, 1, 0, wx, wy); // (keeper.ai, maint.ai...: cFootprintX/Y 1)
        this->staff.moveTo(id, -1000, -1000); // (not in its own way)
        this->staff.carriedFit = this->staff.canPlaceType(m->type, wx, wy, this->worldMap, this->fences) == Fences::Fit::Ok;
      }
      this->staff.moveTo(id, wx, wy);
      this->staff.hold(id, this->worldMap, this->fences);
    }
    return;
  }
  // The gate tool: the wall under the cursor lit, green where it can be
  // the gate (its price, $0 unless worn)
  if (this->gateTool) {
    Fences::Edge e;
    this->highlight = {false, -1, -1};
    this->hoverPrice = -1;
    if (this->pickFence(x, y, e, true) && this->fences.canGate(e)) {
      this->highlight = e;
      this->hoverPrice = this->fences.gateCostOf(e);
    }
    return;
  }
  // Terraforming: the brush follows the cursor; held, it paints or
  // raises and lowers the ground
  if (this->terrain.isActive()) {
    float wx, wy;
    if (!this->pick(x, y, wx, wy)) {
      this->hoverPrice = -1;
      return;
    }
    int tx = static_cast<int>(std::floor(wx)), ty = static_cast<int>(std::floor(wy));
    float px = (x - this->viewRect.x) / this->viewScale, py = (y - this->viewRect.y) / this->viewScale;
    if (this->terrain.isHeld()) {
      const Camera &cam = worldRenderer.getCamera();
      std::vector<int> near;
      int bx0, by0, bx1, by1;
      this->terrain.brushRect(bx0, by0, bx1, by1);
      int reach = this->terrain.painting ? 1 : 25;
      this->exhibitsNear(std::min(bx0, tx) - reach, std::min(by0, ty) - reach, std::max(bx1, tx + 1) + reach,
                         std::max(by1, ty + 1) + reach, near);
      for (int e : near)
        this->animals.snapshot(e, this->worldMap, this->fences);
      uint32_t before = this->worldMap.getGeneration();
      this->terrain.drag(tx, ty, px, py, 16.0f * (cam.zoom > 0 ? cam.zoom : 1.0f));
      if (this->worldMap.getGeneration() != before) {
        this->animals.markDirty();
        for (int e : near)
          this->animals.react(e, Animals::Change::Ground, "", -1, false, this->worldMap, this->fences);
      }
    } else {
      this->terrain.hover(tx, ty);
    }
    this->hoverPrice = this->terrain.painting ? static_cast<int>(this->terrain.strokeCost()) : -1;
    return;
  }
  // Placing an object: its likeness at the cursor, green "-$120" where it
  // can go, red "$0" where not
  if (!this->objectTool.empty()) {
    float wx, wy;
    const bool surface=this->tankFlagsOf(this->objectTool).surface || this->objectPreview.underIdle;
    const bool picked=surface?this->pickTankPlacement(x,y,[this](const Fences::Exhibit &tank) {
      return tank.level > -1e8f ? tank.level : tank.floorHeight+this->fences.waterLevel(tank);
    },wx,wy):this->pick(x,y,wx,wy);
    if (!picked) {
      this->objectGhost = false;
      this->hoverPrice = -1;
      return;
    }
    this->ghostFacing = this->worldFacing(this->objectFacing);
    this->snapObject(this->objectTool, this->ghostFacing, wx, wy);
    this->ghostX = wx;
    this->ghostY = wy;
    this->objectPreview.x=wx;this->objectPreview.y=wy;this->objectPreview.facing=this->ghostFacing;
    this->objectGhost = true;
    this->ghostFit = this->objectFit(this->objectTool, wx, wy, this->ghostFacing);
    this->hoverPrice = this->ghostFit == Fences::Fit::Ok ? this->objectCost : 0;
    // zoo.exe 0x5ce19f: an item that costs more than the cash (canAfford
    // 0x4fb08c) has its placement marked not possible - its preview red, its
    // price still shown - and a click on it is refused as any other, with no
    // insufficient-funds message (#71)
    this->ghostPoor = this->ghostFit == Fences::Fit::Ok && !this->canAfford(this->objectCost);
    return;
  }
  // An animal picked up follows the cursor
  if (this->animals.carried >= 0) {
    float wx, wy;
    const auto *animal=this->animals.member(this->animals.carried);
    const bool marine=animal && this->animals.types()[animal->type].underwater;
    // (the water's surface under the pointer, as adopting's below)
    const bool picked=marine?this->pickTankPlacement(x,y,[this](const Fences::Exhibit &tank) {
      return tank.level > -1e8f ? tank.level : tank.floorHeight+this->fences.waterLevel(tank);
    },wx,wy):this->pick(x,y,wx,wy);
    if (picked) {
      if (animal) {
        const auto [fx, fy] = this->animals.footprint(*animal, false);
        snapUnit(fx, fy, Animals::facingOf(*animal), wx, wy);
      }
      this->animals.moveTo(this->animals.carried, wx, wy);
      this->refitHeld();
    }
    return;
  }
  // Adopting: its likeness at the cursor, "-$800" over an exhibit, "$0"
  // anywhere else
  if (this->animalTool >= 0) {
    float wx, wy;
    const bool marine=this->animals.types()[this->animalTool].underwater;
    // A marine animal held over a tank: the point under the pointer at the
    // water's surface, as a show object's (measured 2026-12-20, the Lab's
    // Play original: a Hammerhead Shark held over a full tank 3 deep, 366
    // pointer pixels - its place, unit +0x114 of the zoo view's held list
    // +0x36c, matched the pick at the surface and the grass's view offsets,
    // none at the floor or the floor plus its depth, which ours took: the
    // tutorial's orca showed red at the click the original took)
    const bool picked=marine?this->pickTankPlacement(x,y,[this](const Fences::Exhibit &tank) {
      return tank.level > -1e8f ? tank.level : tank.floorHeight+this->fences.waterLevel(tank);
    },wx,wy):this->pick(x,y,wx,wy);
    if (!picked) {
      this->animals.previewType = -1;
      this->hoverPrice = -1;
      this->clearInTheWay();
      return;
    }
    this->animals.previewType = this->animalTool;
    this->animals.previewFemale = this->animalFemale;
    // (its facing +0x12c, zoo.exe zooViewMouse 0x4e00d3: from Adopt's
    // rotation and the view's - worldFacing, as staff and objects)
    this->animals.previewFacing = this->worldFacing(this->animalFacing);
    // Snapped as an object is (zooViewMouse 0x4ded90: every held unit, by
    // its class slot 0x94 footprint - an egg its egg's - then 0x40f26c):
    // one half tile, its quarter's middle; more, the tile's middle when half
    // the footprint is odd, its corner when even. measured 11-25, the Lab's
    // Play original, Marine Mania tutorial 2: the orca (4 x 6 half tiles) put
    // down at 31.0, 34.5; ours took the point under the pointer, by the far
    // wall, and its footprint wouldn't fit
    {
      const Animals::Type &at = this->animals.types()[this->animalTool];
      const bool egg = this->animals.adoptsAsEgg(this->animalTool);
      snapUnit(egg ? at.eggX : at.footX, egg ? at.eggY : at.footY, this->animals.previewFacing, wx, wy);
    }
    this->animals.previewX = wx;
    this->animals.previewY = wy;
    // Whether it fits, its price, and what's in the way lit red
    this->refitHeld();
    return;
  }
  if (this->staffTool >= 0) {
    float wx, wy;
    if (!this->pickStaff(x, y, this->staffTool, wx, wy)) {
      this->staff.previewType = -1;
      this->hoverPrice = -1;
      return;
    }
    this->staff.previewType = this->staffTool;
    // (a DRT base turned as Hire Staff's arrows have it, as an object by
    // its panel's facing: worldFacing)
    const int facing = this->worldFacing(this->staffFacing);
    this->staff.previewFacing = facing;
    if (this->staff.types()[this->staffTool].kind != Staff::Kind::Helicopter)
      snapUnit(1, 1, 0, wx, wy);
    const auto point = this->staff.placementPoint(this->staffTool, wx, wy, facing);
    this->staff.previewX = point.first;
    this->staff.previewY = point.second;
    const int over = this->fences.exhibitAt(static_cast<int>(std::floor(wx)), static_cast<int>(std::floor(wy)));
    const Fences::Exhibit *overTank = over >= 0 ? this->fences.exhibit(over) : nullptr;
    this->staff.previewTank = this->staff.dives(this->staffTool) && overTank && overTank->tank && overTank->water > 0 ? over : -1;
    this->staff.previewFit = this->staff.canPlaceType(this->staffTool, wx, wy, this->worldMap, this->fences, facing);
    if (this->staff.previewFit == Fences::Fit::Ok && (this->animalInTheWay(point.first, point.second) ||
                                                     this->baseInTheWay(this->staffTool, wx, wy, facing)))
      this->staff.previewFit = Fences::Fit::InTheWay;
    // (zoo.exe 0x5ce19f: more than the cash, red - #71)
    this->staff.previewPoor =
        this->staff.previewFit == Fences::Fit::Ok && !this->canAfford(this->staff.types()[this->staffTool].salary);
    // "-$1000" where one can go (the first month's pay), "$0" where not
    this->hoverPrice = this->staff.previewFit == Fences::Fit::Ok
                           ? this->staff.types()[this->staffTool].salary
                           : 0;
    return;
  }
  if (this->fenceTool < 0 && !this->filterTool && !this->bulldozer) {
    const Camera &cam = worldRenderer.getCamera();
    float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
    float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
    Camera &c = worldRenderer.getCamera();
    float saved = c.zoom;
    c.zoom = zoom;
    this->staff.hovered = this->staff.pick(lx, ly, worldRenderer, worldMap);
    this->animals.hovered = this->staff.hovered >= 0 || !this->pathTool.empty() || this->staffTool >= 0
                                ? -1
                                : this->animals.pick(lx, ly, worldRenderer, worldMap);
    this->guests.hovered = this->staff.hovered >= 0 || this->animals.hovered >= 0 || !this->pathTool.empty() ||
                                   this->staffTool >= 0
                               ? -1
                               : this->guests.pick(lx, ly, worldRenderer, worldMap);
    // A tank's diver platform: lit, its tank named; a tank wall: how to
    // raise and lower it (as the original)
    this->fences.hoverPlatform =
        this->staff.hovered >= 0 || !this->pathTool.empty() || this->staffTool >= 0
            ? -1
            : this->fences.platformAt(lx, ly, worldRenderer, worldMap);
    this->hoverTipText.clear();
    this->hoverWallTop = false;
    Pointed on;
    if (this->fences.hoverPlatform >= 0) {
      if (const Fences::Exhibit *ex = this->fences.exhibit(this->fences.hoverPlatform))
        this->hoverTipText = ex->name;
    } else if (this->animals.hovered >= 0) {
      if (const Animals::Member *m = this->animals.member(this->animals.hovered))
        this->hoverTipText = m->name;
    } else if (this->guests.hovered >= 0) {
      if (const Guests::Guest *g = this->guests.guest(this->guests.hovered))
        this->hoverTipText = g->name;
    } else if (this->staff.hovered < 0 && this->pathTool.empty() && this->staffTool < 0) {
      // (zoo.exe 0x433b34 -> 0x4fb45d: whatever's pointed at says its name -
      // a tree, a rock, a bench, a pile of food - and what a click opens is
      // lit too, PlacedObjects::hovered; the entrance says the zoo's name.
      // measured 12-27, the Lab's Play original: "Large Bench", "Dock",
      // "Meat (full)", "Large Poo" unlit; "Gift Shop 1987", the entrance's
      // "Death Mountain Zoo" lit)
      on = this->pointedThing(lx, ly);
      if (on.object >= 0) {
        const PlacedObjects::Object &o = this->placedObjects.objects()[on.object];
        if (o.selectable)
          this->placedObjects.hovered = o.id;
        this->hoverTipText = o.selectable && this->fences.isZooGate(o.typeName)
                                 ? (this->zooName.empty() ? this->worldMap.getZooName() : this->zooName)
                                 : this->placedObjects.nameOf(o);
      } else if (on.item >= 0) {
        if (const ZooItems::Item *i = this->items.item(on.item))
          this->hoverTipText = this->items.nameOf(*i);
      } else if (on.filter >= 0) {
        this->fences.hoverFilter = on.filter;
        this->hoverTipText = this->fences.filters()[on.filter].name;
      }
    }
    this->fences.hoverGate = {false, -1, -1};
    if (this->fences.hoverPlatform < 0 && this->animals.hovered < 0 && this->guests.hovered < 0 &&
        this->staff.hovered < 0 && on.fence && this->pathTool.empty() && this->staffTool < 0 &&
        this->objectTool.empty() && this->animalTool < 0) {
      const Fences::Edge e = on.edge;
        if (const Fences::Piece *p = this->fences.at(e)) {
          // (a tank wall's top - within 20 px under its rail, zoo.exe
          // 0x4fb5ab - drags up and down: its hint, help 1079, and the
          // up/down cursor, 0x433b34)
          if (p->tank >= 0 && !p->gate && this->fences.pieceBelowTop <= 20.0f) {
            this->hoverTipText = this->resourceManager->getString(31079);
            this->hoverWallTop = true;
          }
          // (an exhibit's gate: lit, its exhibit's name by the pointer.
          // measured 12-27, the Lab's Play original: "Bear Woods")
          if (p->gate && p->tank < 0) {
            this->fences.hoverGate = e;
            if (const Fences::Exhibit *ex = this->fences.exhibit(this->fences.exhibitOf(e)))
              this->hoverTipText = ex->name;
          }
        }
    }
    c.zoom = saved;
  }
  if (this->filterTool) {
    float wx, wy;
    if (!this->pick(x, y, wx, wy)) {
      this->fences.previewFilterX = -1;
      this->hoverPrice = -1;
      return;
    }
    // Snapped as any object (zoo.exe 0x4df6f9): an odd number of tiles
    // centred on the tile under the cursor, an even one on the grid point
    // nearest it
    const Fences::FilterType &k = this->fences.filterType();
    int fx = static_cast<int>(std::floor(wx - (k.footprintX - 1) * 0.5f));
    int fy = static_cast<int>(std::floor(wy - (k.footprintY - 1) * 0.5f));
    this->fences.previewFilterX = fx;
    this->fences.previewFilterY = fy;
    this->fences.previewFilterFit =
        this->fences.filterFit(fx, fy, this->worldMap, nullptr, &this->fences.filterFacing);
    this->hoverPrice = this->fences.previewFilterFit == Fences::Fit::Ok ? k.cost : 0;
    return;
  }
  if (this->fenceTool < 0)
    return;
  float wx, wy;
  if (!this->pickFence(x, y, wx, wy)) {
    if (!this->dragging) {
      this->fences.preview.clear();
      this->hoverPrice = -1; // off the map: no price
      this->hoverTileX = -1;
    }
    return;
  }
  // The tile under the cursor: can fence go round it?
  this->hoverTileX = static_cast<int>(std::floor(wx));
  this->hoverTileY = static_cast<int>(std::floor(wy));
  this->hoverTileFit = this->fences.tileFit(this->hoverTileX, this->hoverTileY, this->worldMap);
  if (this->dragging) {
    // From the press's grid point to the one at the cursor, in the current
    // mode. Until the cursor reaches another grid point, it's the one piece
    // pressed on. The way the drag starts (along x or y) is the bend's
    // first leg; it's decided afresh while the cursor is near the start.
    int vx = static_cast<int>(std::lround(wx)), vy = static_cast<int>(std::lround(wy));
    if (!Features::fenceModes) {
      // The original's drag, laid afresh from the press at every move
      this->layOriginalDrag(static_cast<int>(std::lround(wx * 64)), static_cast<int>(std::lround(wy * 64)));
      this->hoverPrice = this->fencePreviewPrice();
      return;
    }
    int dx = vx - this->pressVertexX, dy = vy - this->pressVertexY;
    if (dx == 0 && dy == 0)
      this->firstAxis = -1;
    else if (this->firstAxis < 0 || (std::abs(dx) <= 1 && std::abs(dy) <= 1 &&
                                     std::abs(dx) != std::abs(dy)))
      this->firstAxis = std::abs(dx) >= std::abs(dy) ? 0 : 1;
    if (dx != 0 || dy != 0)
      this->dragMoved = true;
    if (dx == 0 && dy == 0) {
      this->fences.preview = {
          {this->pressEdge, this->fences.canPlace(this->pressEdge, this->worldMap)}};
      this->dragVertexX = vx;
      this->dragVertexY = vy;
    } else {
      this->layDrag(vx, vy);
    }
  } else {
    // The piece the cursor is over
    Fences::Edge e = this->nearestEdge(wx, wy);
    this->fences.preview = {{e, this->fences.canPlace(e, this->worldMap)}};
  }
  this->hoverPrice = this->fencePreviewPrice();
}

int World::fencePreviewPrice() const {
  int sum = 0;
  for (const auto &p : this->fences.preview)
    if (p.second)
      sum += this->fences.layCost(p.first, this->fenceTool);
  return sum;
}

// ours, as the original's bulldozeRect (zoo.exe 0x5092f4): every tile in the
// rectangle, inside the zoo; on each its path, its walkway deck, the
// fence pieces along its edges (not the zoo's own walls, not a tank's) and
// the scenery on it - not buildings among the structures (its [Member]),
// as the original leaves them - lit red, the money back for them all shown
// ours: the drag's rectangle let go of (back to a click, or taken back)
void World::clearBulldozeRect() {
  this->dragPaths.clear();
  this->dragDecks.clear();
  this->dragObjects.clear();
  this->dragFences.clear();
  this->placedObjects.highlights.clear();
  this->hoverPrice = -1;
}

void World::gatherBulldozeRect() {
  this->dragPaths.clear();
  this->dragDecks.clear();
  this->dragObjects.clear();
  this->dragFences.clear();
  auto item = [](const std::string &file) -> const CatalogItem * {
    for (const CatalogItem &it : ItemCatalog::get().all())
      if (it.file == file)
        return &it;
    return nullptr;
  };
  const int x0 = std::min(this->bulldozeDrag.tx0, this->bulldozeDrag.tx1),
            x1 = std::max(this->bulldozeDrag.tx0, this->bulldozeDrag.tx1),
            y0 = std::min(this->bulldozeDrag.ty0, this->bulldozeDrag.ty1),
            y1 = std::max(this->bulldozeDrag.ty0, this->bulldozeDrag.ty1);
  float price = 0;
  for (int ty = y0; ty <= y1; ty++)
    for (int tx = x0; tx <= x1; tx++) {
      if (!this->worldMap.getTile(tx, ty) || !this->fences.insideZoo(tx, ty))
        continue;
      if (this->worldMap.isPath(tx, ty)) {
        this->dragPaths.push_back({tx, ty});
        if (const CatalogItem *it =
                item("paths/" + this->worldMap.getPathTypes()[this->worldMap.getPathType(tx, ty)] + ".ai"))
          price += it->cost * Original::sellFactor;
      }
      if (this->walkways.at(tx, ty)) {
        this->dragDecks.push_back({tx, ty});
        if (const CatalogItem *it = item("paths/" + this->walkways.at(tx, ty)->type + ".ai"))
          price += it->cost * 2 * Original::sellFactor;
      }
      for (const Fences::Edge &e : {Fences::Edge{true, tx, ty}, Fences::Edge{true, tx, ty + 1}, Fences::Edge{false, tx, ty},
                                    Fences::Edge{false, tx + 1, ty}}) {
        const Fences::Piece *p = this->fences.at(e);
        if (!p || p->tank >= 0 || this->fences.types()[p->type].zooWall)
          continue;
        bool known = false;
        for (const Fences::Edge &k : this->dragFences)
          known = known || (k.alongX == e.alongX && k.x == e.x && k.y == e.y);
        if (known)
          continue;
        this->dragFences.push_back(e);
        price += this->fences.refundOf(e);
      }
    }
  const auto &objects = this->placedObjects.objects();
  for (size_t i = 0; i < objects.size(); i++) {
    const int tx = static_cast<int>(std::floor(objects[i].x)), ty = static_cast<int>(std::floor(objects[i].y));
    if (tx < x0 || tx > x1 || ty < y0 || ty > y1 || !this->fences.insideZoo(tx, ty))
      continue;
    if (!objects[i].deletable && !this->fences.isEditing())
      continue;
    const CatalogItem *it = item(PlacedObjects::fileOf(objects[i]));
    if (it && it->members.count("structures"))
      continue; // (a building: left as it is, as the original)
    this->dragObjects.push_back(static_cast<int>(i));
    // (rubble: one piece of a group sold, the rest go with it, 0x48e50d)
    bool counted = false;
    for (int id : objects[i].rubbleGroup)
      for (size_t k = 0; k + 1 < this->dragObjects.size() && !counted; k++)
        counted = id != objects[i].id && objects[static_cast<size_t>(this->dragObjects[k])].id == id;
    if (!counted)
      price += this->sellValue(objects[i]);
  }
  this->placedObjects.highlights = this->dragObjects;
  this->hoverPrice = static_cast<int>(std::lround(price));
}

// The drag let go: the rectangle's paths, decks, scenery and fences taken,
// each with its money back - but the walls that would let an exhibit's
// animals out, which wait on the original's question (string 157): yes,
// they go too; no, they stay (watched in the original, 2026-11-06)
// (zoo.exe bulldozerRectSweep 0x50bd6d: each tile of the rectangle on the map
// and in the zoo - the game's +0x442 byte, set, lets it outside, which ours
// has no switch for - has its fence pieces bulldozed through bulldozeThing
// 0x508f36 and its things sold)
World::ToolResult World::bulldozeRectRelease() {
  ToolResult r;
  auto item = [](const std::string &file) -> const CatalogItem * {
    for (const CatalogItem &it : ItemCatalog::get().all())
      if (it.file == file)
        return &it;
    return nullptr;
  };
  for (const auto &[tx, ty] : this->dragPaths) {
    if (!this->worldMap.isPath(tx, ty))
      continue;
    int price = 0;
    if (const CatalogItem *it = item("paths/" + this->worldMap.getPathTypes()[this->worldMap.getPathType(tx, ty)] + ".ai"))
      price = it->cost;
    UndoStep u{UndoStep::Kind::RemovedPath};
    u.x = tx;
    u.y = ty;
    u.pathType = this->pathTypeAt(tx, ty);
    this->worldMap.setPath(tx, ty, "");
    u.money = price * Original::sellFactor;
    r.refund += u.money;
    this->recordUndo(u);
  }
  for (const auto &[tx, ty] : this->dragDecks)
    if (this->walkways.at(tx, ty)) {
      int price = 0;
      if (const CatalogItem *it = item("paths/" + this->walkways.at(tx, ty)->type + ".ai"))
        price = it->cost;
      this->walkways.remove(tx, ty);
      r.refund += price * 2 * Original::sellFactor;
    }
  // (scenery: by id, since a rubble piece takes the rest of its group with
  // it, 0x48e50d)
  std::vector<int> objects;
  for (int o : this->dragObjects)
    if (o >= 0 && o < static_cast<int>(this->placedObjects.objects().size()))
      objects.push_back(this->placedObjects.objects()[o].id);
  for (int id : objects) {
    const int o = this->placedObjects.indexOf(id);
    if (o < 0)
      continue;
    const PlacedObjects::Object gone = this->placedObjects.objects()[o];
    const std::string file = PlacedObjects::fileOf(gone);
    const float refund = this->sellValue(gone);
    UndoStep u{UndoStep::Kind::RemovedObject};
    u.object = gone;
    u.money = refund;
    this->recordUndo(u);
    const int ex = this->fences.exhibitAt(static_cast<int>(std::floor(gone.x)), static_cast<int>(std::floor(gone.y)));
    this->animals.snapshot(ex, this->worldMap, this->fences, Animals::Change::Object);
    this->guests.buildingGone(o);
    this->placedObjects.remove(o);
    this->removeRubbleGroup(gone);
    this->animals.markDirty();
    this->animals.react(ex, Animals::Change::Object, file, -1, true, this->worldMap, this->fences);
    r.refund += refund;
  }
  // (fences: an exhibit's wall to the open zoo, or between two, waits on
  // the question; the rest go now)
  for (const Fences::Edge &e : this->dragFences) {
    const Fences::Piece *pc = this->fences.at(e);
    if (!pc)
      continue;
    const int ex = e.alongX ? this->fences.exhibitAt(e.x, e.y - 1) : this->fences.exhibitAt(e.x - 1, e.y);
    const int other = this->fences.exhibitAt(e.x, e.y);
    const bool habitat = !this->fences.types()[pc->type].zooWall;
    if (habitat && ex != other) {
      this->pendingFences.push_back(e);
      continue;
    }
    UndoStep u{UndoStep::Kind::RemovedFence};
    u.edge = e;
    u.fenceType = !pc->gate && pc->tank < 0 ? pc->type : -1;
    u.money = this->removeFence(e);
    r.refund += u.money;
    if (u.fenceType >= 0)
      this->recordUndo(u);
  }
  if (!this->pendingFences.empty())
    r.askEscape = true;
  this->dragPaths.clear();
  this->dragDecks.clear();
  this->dragObjects.clear();
  this->dragFences.clear();
  this->placedObjects.highlights.clear();
  this->bulldozeDrag = {};
  this->reindex();
  this->hoverPrice = -1;
  return r;
}

// The bulldozer's click (let go where it was pressed): what's under it taken
World::ToolResult World::bulldozeClick(int x, int y) {
  ToolResult r;
  float wx = 0, wy = 0;
  bool onMap = this->pick(x, y, wx, wy);
    this->mouseMove(x,y); // Clicking consumes exactly the target highlighted at this position.
    if (this->bulldozeBlocked)
      return r;
    // A tank filter under it: sold (zoo.exe deleteHovered 0x509176 ->
    // sellObject 0x50a432 -> removeObject 0x50a0b0) for its sell value
    // (ZTTankFilter::sellValue 0x50c961), asked first (its cNeedsConfirm)
    {
      int f = this->fences.highlightFilter;
      if (f >= 0) {
        const Fences::Filter &fl = this->fences.filters()[f];
        if (Original::sellNeedsConfirm(this->resourceManager, fl.file)) {
          this->pendingSellObject = 0;
          this->pendingSellFilterX = fl.x;
          this->pendingSellFilterY = fl.y;
          r.askSell = Original::sellQuestion(this->resourceManager, fl.name, this->fences.sellValue(f));
          return r;
        }
        r.refund = this->fences.sellValue(f);
        this->fences.removeFilter(f);
        return r;
      }
    }
    // Scenery under it: taken away, 80% of its price back (ZTEntity::
    // objectSellValue 0x41ec7f); a building (cNeedsConfirm) asked first
    {
      int o = this->placedObjects.highlight;
      if (o >= 0) {
        const PlacedObjects::Object &it = this->placedObjects.objects()[o];
        if (Original::sellNeedsConfirm(this->resourceManager, PlacedObjects::fileOf(it))) {
          float value = 0;
          for (const CatalogItem &item : ItemCatalog::get().all())
            if (item.file == PlacedObjects::fileOf(it))
              value = item.cost * Original::sellFactor;
          this->pendingSellObject = it.id;
          this->pendingSellFilterX = this->pendingSellFilterY = -1;
          r.askSell = Original::sellQuestion(this->resourceManager, it.label.empty() ? it.name : it.label, value);
          return r;
        }
        r.refund = this->bulldozeObject(o);
        return r;
      }
    }
    // A walkway deck under it: taken down, 80% of its price back
    {
      int dtx, dty;
      if (this->deckAt(x, y, dtx, dty)) {
        std::string file = "paths/" + this->walkways.at(dtx, dty)->type + ".ai";
        int price = 0;
        for (const CatalogItem &item : ItemCatalog::get().all())
          if (item.file == file)
            price = item.cost;
        this->walkways.remove(dtx, dty);
        r.refund = price * 2 * Original::sellFactor;
        return r;
      }
    }
    Fences::Edge e=this->highlight;
    if (e.x<0) {
      // A path tile under it: lifted, 80% back
      if (onMap) {
        int tx = static_cast<int>(std::floor(wx)), ty = static_cast<int>(std::floor(wy));
        if (this->worldMap.isPath(tx, ty)) {
          // 80% of that path type's price (paths/<type>.ai)
          std::string file = "paths/" + this->worldMap.getPathTypes()[this->worldMap.getPathType(tx, ty)] + ".ai";
          int price = 0;
          for (const CatalogItem &item : ItemCatalog::get().all())
            if (item.file == file)
              price = item.cost;
          UndoStep u{UndoStep::Kind::RemovedPath};
          u.x = tx;
          u.y = ty;
          u.pathType = this->pathTypeAt(tx, ty);
          this->worldMap.setPath(tx, ty, "");
          r.refund = price * Original::sellFactor;
          u.money = r.refund;
          this->recordUndo(u);
        }
      }
      return r;
    }
    if (this->fences.tankOf(e) >= 0) {
      this->pendingDrain = e;
      r.askDrainTank = true;
      return r;
    }
    // An exhibit's wall between it and the open zoo: asked first (string
    // 157, as zoo.exe 0x50a6d5: whether or not animals are in it)
    {
      int ex = e.alongX ? this->fences.exhibitAt(e.x, e.y - 1) : this->fences.exhibitAt(e.x - 1, e.y);
      int other = this->fences.exhibitAt(e.x, e.y);
      const Fences::Piece *pc = this->fences.at(e);
      bool habitat = pc && !this->fences.types()[pc->type].zooWall;
      if (habitat && ex != other && (ex < 0 || other < 0)) {
        this->pendingFence = e;
        r.askEscape = true;
        return r;
      }
      // Between two exhibits: "Are you sure you want to merge %s with %s?"
      // (string 156, zoo.exe fenceMergeAsk 0x50a8d8); the one this side keeps its name
      if (habitat && ex >= 0 && other >= 0 && ex != other) {
        this->pendingFence = e;
        std::string s = this->resourceManager->getString(156);
        for (const std::string &n : {this->fences.exhibit(ex)->name, this->fences.exhibit(other)->name}) {
          size_t at = s.find("%s");
          if (at != std::string::npos)
            s.replace(at, 2, n);
        }
        r.askMerge = s;
        return r;
      }
    }
    {
      const Fences::Piece *pc = this->fences.at(e);
      UndoStep u{UndoStep::Kind::RemovedFence};
      u.edge = e;
      u.fenceType = pc && !pc->gate && pc->tank < 0 ? pc->type : -1;
      r.refund = this->removeFence(e);
      u.money = r.refund;
      if (u.fenceType >= 0)
        this->recordUndo(u);
    }
    this->hoverPrice = -1;
    return r;
  }

World::ToolResult World::mouseDown(int x, int y) {
  ZT_FN("", "The mouse pressed on the map");
  ToolResult r;
  float wx = 0, wy = 0;
  bool onMap = this->pick(x, y, wx, wy);
  this->undoFresh = true;
  ZT_STEP("", "Where on the ground", {"x", wx}, {"y", wy}, {"on the map", onMap ? 1.0 : 0.0},
          {"tool", this->bulldozer             ? "bulldozer"
                   : !this->objectTool.empty() ? this->objectTool
                   : this->animalTool >= 0     ? "animal"
                   : this->staffTool >= 0      ? "staff"
                   : this->fenceTool >= 0      ? "fence"
                   : !this->pathTool.empty()   ? "path"
                                               : "none"});
  if (this->bulldozer) {
    // (as the original: a press only marks where - what a click takes, or
    // the rectangle a drag makes, is taken on letting go: bulldozeRect
    // 0x5092f4, watched in the original 2026-11-06. zoo.exe bulldozerPress
    // 0x509a31, the bulldozer's slot 0x24: pressed (+0x38), the press tile
    // and the current one both the cursor's (+0xc, +0x18), the press point
    // kept (+0x24, +0x28) for the click-or-drag rule)
    this->mouseMove(x, y);
    this->bulldozeDrag = {};
    this->bulldozeDrag.pressed = true;
    this->bulldozeDrag.pressX = x;
    this->bulldozeDrag.pressY = y;
    this->bulldozeDrag.onMap = onMap;
    this->bulldozeDrag.tx0 = this->bulldozeDrag.tx1 = static_cast<int>(std::floor(wx));
    this->bulldozeDrag.ty0 = this->bulldozeDrag.ty1 = static_cast<int>(std::floor(wy));
    this->pendingFences.clear();
    return r;
  }
  // Putting a picked-up animal down, where it can go (else still held, and
  // the original's message)
  if (this->animals.carried >= 0) {
    int id = this->animals.carried;
    if (const Animals::Member *m = this->animals.member(id)) {
      float mx = m->x, my = m->y;
      this->refitHeld();
      const Fences::Fit fit = this->animals.canPlace(m->type, mx, my, this->worldMap, this->fences);
      if (fit == Fences::Fit::Ok) {
        int ex = this->fences.exhibitAt(static_cast<int>(std::floor(mx)), static_cast<int>(std::floor(my)));
        int type = m->type;
        this->animals.snapshot(ex, this->worldMap, this->fences, Animals::Change::Animal);
        this->animals.drop(id, mx, my, this->fences);
        // (selected, its window open again: zoo.exe placeObject 0x4d923c ->
        // ui_main_4b2322(it, 1), as a guest's below. measured 2026-12-31, the
        // Lab's Play original: a dolphin moved in its tank)
        r.animal = id;
        this->animals.react(ex, Animals::Change::Animal, "", type, false, this->worldMap, this->fences);
        std::string file;
        int atten = 0;
        if (this->animals.soundOf(type, "placesound", file, atten))
          Sound::get().play(file, atten);
      } else {
        r.messageId = this->refusedMessage(fit);
        Sound::get().play("sounds/noplace");
      }
    } else {
      this->animals.carried = -1;
    }
    return r;
  }
  // Putting a picked-up guest down (zoo.exe placeObject 0x4d923c ->
  // guestEnterWater 0x46b6a3); where it can't go, still held, and the
  // place's message if it has one (10311, 10555, 10561)
  if (this->guests.carried >= 0) {
    const int id = this->guests.carried;
    if (const Guests::Guest *g = this->guests.guest(id)) {
      const float gx = g->x, gy = g->y;
      int message = 0;
      if (this->guests.canPutDown(gx, gy, message)) {
        this->guests.putDown(id, gx, gy);
        this->reindex();
        r.guestDown = id;
      } else {
        r.messageId = message;
      }
    } else {
      this->guests.carried = -1;
    }
    return r;
  }
  // Putting a picked-up staff member down
  if (this->staff.carried >= 0) {
    int id = this->staff.carried;
    this->staff.carried = -1;
    if (const Staff::Member *m = this->staff.member(id)) {
      float mx = m->x, my = m->y;
      this->staff.moveTo(id, -1000, -1000); // (not in its own way)
      if (this->staff.canPlaceType(m->type, mx, my, this->worldMap, this->fences) == Fences::Fit::Ok) {
        this->staff.moveTo(id, mx, my);
        this->staff.placed(id, this->worldMap, this->fences);
        r.staff = id; // (its panel open again: zoo.exe 0x4d923c -> 0x5b0f93)
      } else {
        this->staff.carried = id; // can't go there: still held
        this->staff.moveTo(id, mx, my);
        this->staff.hold(id, this->worldMap, this->fences);
      }
      this->reindex();
    }
    return r;
  }
  // Assigning a keeper: the exhibit clicked (none has animals yet: "Zoo
  // staff cannot be assigned to empty exhibits.")
  if (this->assigning >= 0) {
    int who = this->assigning;
    this->assigning = -1;
    if (onMap) {
      int ex = this->fences.exhibitAt(static_cast<int>(std::floor(wx)), static_cast<int>(std::floor(wy)));
      if (ex >= 0)
        r.messageId = this->staff.assign(who, ex, this->fences);
    }
    return r;
  }
  if (!this->pathTool.empty()) {
    // A walkway under way: this press ends it (built on the release)
    if (this->line.active) {
      this->line.pressed = true;
      this->line.pressX = x;
      this->line.pressY = y;
      return r;
    }
    if (!onMap)
      return r;
    int ptx = static_cast<int>(std::floor(wx)), pty = static_cast<int>(std::floor(wy));
    // Raised, or pressing on a deck: a walkway from there (at height 0 off
    // a deck it comes down)
    const bool canRaise = Features::elevatedPaths && raisable(this->pathTool);
    int dtx, dty;
    bool fromDeck = canRaise && this->deckAt(x, y, dtx, dty);
    if (canRaise && this->buildHeight > 0) {
      this->startLine(fromDeck ? dtx : ptx, fromDeck ? dty : pty, fromDeck);
      this->line.pressed = true;
      this->line.pressX = x;
      this->line.pressY = y;
      return r;
    }
    // On the ground (or off a walkway): the original's path drag, stairs
    // added where it meets a cliff or a walkway
    this->pathDragging = true;
    this->pathPreview.clear();
    this->pathLast = {-1, -1};
    this->pathPress = {fromDeck ? dtx : ptx, fromDeck ? dty : pty};
    this->pathFirstAxis = -1;
    this->addPathTile(fromDeck ? dtx : ptx, fromDeck ? dty : pty);
    this->planSmartPath();
    this->hoverPrice = this->pathPreview.front().second == Fences::Fit::Ok ? this->pathTilePrice(this->pathPress.first, this->pathPress.second) : 0;
    return r;
  }
  if (this->gateTool) {
    Fences::Edge e;
    if (this->pickFence(x, y, e, true) && this->fences.canGate(e) && !this->canAfford(this->fences.gateCostOf(e))) {
      Sound::get().play("sounds/noplace");
      r.messageId = kInsufficientFunds;
    } else if (this->pickFence(x, y, e, true) && this->fences.canGate(e)) {
      r.cost = this->fences.gateCostOf(e);
      if(this->fences.tankOf(e)>=0)this->shows.cancel(this->fences.tankOf(e),"The show platform was moved.");
      this->fences.moveGate(e);
      Sound::get().play("sounds/place");
    } else {
      Sound::get().play("sounds/noplace");
    }
    this->mouseMove(x, y);
    return r;
  }
  if (this->terrain.isActive()) {
    if (!onMap)
      return r;
    float px = (x - this->viewRect.x) / this->viewScale, py = (y - this->viewRect.y) / this->viewScale;
    int tx = static_cast<int>(std::floor(wx)), ty = static_cast<int>(std::floor(wy));
    std::vector<int> near;
    int reach = this->terrain.painting ? 3 : 27;
    this->exhibitsNear(tx - reach, ty - reach, tx + reach, ty + reach, near);
    for (int e : near)
      this->animals.snapshot(e, this->worldMap, this->fences);
    uint32_t before = this->worldMap.getGeneration();
    this->terrain.press(tx, ty, px, py);
    if (this->worldMap.getGeneration() != before) {
      this->animals.markDirty();
      for (int e : near)
        this->animals.react(e, Animals::Change::Ground, "", -1, false, this->worldMap, this->fences);
    }
    return r;
  }
  if (!this->objectTool.empty()) {
    if (!onMap)
      return r;
    this->mouseMove(x, y);
    int ex = this->fences.exhibitAt(static_cast<int>(std::floor(this->ghostX)),
                                    static_cast<int>(std::floor(this->ghostY)));
    if (this->objectGhost && this->ghostFit == Fences::Fit::Ok)
      this->animals.snapshot(ex, this->worldMap, this->fences, Animals::Change::Object);
    ZT_STEP("", "Can the object go there? (objectFit)", {"object", this->objectTool}, {"x", this->ghostX},
            {"y", this->ghostY}, {"facing", this->ghostFacing},
            {"fit", this->ghostFit == Fences::Fit::Ok ? "yes" : this->ghostFit == Fences::Fit::InTheWay ? "something's in the way" : "no"},
            {"message", this->fitMessage}, {"exhibit", ex});
    if (this->objectGhost && this->ghostFit == Fences::Fit::Ok && !this->canAfford(this->objectCost)) {
      Sound::get().play("sounds/noplace"); // (red: refused, no message - zoo.exe 0x5ce19f, #71)
    } else if (this->objectGhost && this->ghostFit == Fences::Fit::Ok &&
        this->placedObjects.add(this->objectTool, this->ghostX, this->ghostY, this->ghostFacing)) {
      r.cost = this->objectCost;
      ZT_STEP("", "Placed; the animals there react", {"cost", r.cost}, {"objects", static_cast<double>(this->placedObjects.objects().size())});
      if (PlacedObjects::Object *o = this->placedObjects.last()) {
        o->openedMonth = this->fences.month();
        UndoStep u{UndoStep::Kind::Object};
        u.id = o->id;
        u.money = r.cost;
        this->recordUndo(u);
        r.buildingPlaced = o->className == "building";
        // (an entrance put on the zoo wall in the map editor: the wall opens
        // where it stands)
        if (this->fences.isEditing() && o->className == "building" && this->fences.isZooGate(o->typeName))
          this->openEntrance(*o);
      }
      this->reindex();
      this->animals.markDirty();
      Sound::get().play("sounds/place");
      this->animals.react(ex, Animals::Change::Object, this->objectTool, -1, false, this->worldMap, this->fences);
    } else if (this->objectGhost) {
      Sound::get().play("sounds/noplace");
      // (something standing where it would go, and no message of its own:
      // "This object cannot be placed because there is something in the
      // way." - zoo.exe zooViewMouse 0x4ded90 sets 0x293b (10555) when
      // 0x4dfc95 finds what's in the way; measured 11-24, the Lab's Play
      // original, Dinosaur Digs tutorial: the dinosaur cave over fern
      // bushes; ours refused it silently)
      r.messageId = this->fitMessage ? this->fitMessage
                                     : this->ghostFit == Fences::Fit::InTheWay ? 10555 : 0;
    }
    if (this->objectGhost && this->ghostFit == Fences::Fit::Outside &&
               !this->fences.insideZoo(static_cast<int>(std::floor(this->ghostX)),
                                       static_cast<int>(std::floor(this->ghostY)))) {
      r.outsideZoo = true;
    }
    this->mouseMove(x, y);
    return r;
  }
  if (this->animalTool >= 0) {
    this->mouseMove(x,y);
    if(this->animals.previewType<0)return r;
    wx=this->animals.previewX;wy=this->animals.previewY;
    int ex = this->fences.exhibitAt(static_cast<int>(std::floor(wx)), static_cast<int>(std::floor(wy)));
    const int facing = this->worldFacing(this->animalFacing);
    const bool egg = this->animals.adoptsAsEgg(this->animalTool);
    bool fits = this->animals.canPlace(this->animalTool, wx, wy, this->worldMap, this->fences, facing, egg) ==
                Fences::Fit::Ok;
    if (fits && !this->canAfford(this->animals.types()[this->animalTool].cost)) {
      Sound::get().play("sounds/noplace"); // (red: refused, no message - zoo.exe 0x5ce19f, #71)
      this->mouseMove(x, y);
      return r;
    }
    if (fits)
      this->animals.snapshot(ex, this->worldMap, this->fences, Animals::Change::Animal);
    int id = this->animals.adopt(this->animalTool, this->animalFemale, wx, wy, this->worldMap, this->fences, false,
                                 facing);
    ZT_STEP("", id >= 0 ? "Adopted" : "Can't go there", {"animal", id}, {"exhibit", ex},
            {"message", id >= 0 ? 0 : this->animals.placeMessage});
    if (id >= 0) {
      r.animalCost = this->animals.types()[this->animalTool].cost;
      {
        UndoStep u{UndoStep::Kind::Animal};
        u.id = id;
        u.money = r.animalCost;
        this->recordUndo(u);
      }
      // Its own placesound, else place.wav
      std::string file;
      int atten = 0;
      if (this->animals.soundOf(this->animalTool, "placesound", file, atten))
        Sound::get().play(file, atten);
      else
        Sound::get().play("sounds/place");
      this->animals.react(ex, Animals::Change::Animal, "", this->animalTool, false, this->worldMap, this->fences);
    } else {
      Sound::get().play("sounds/noplace");
      r.messageId = this->refusedMessage(
          this->animals.canPlace(this->animalTool, wx, wy, this->worldMap, this->fences, facing, egg));
    }
    this->mouseMove(x, y);
    return r;
  }
  if (this->staffTool >= 0) {
    if (this->staff.dives(this->staffTool))
      onMap = this->pickStaff(x, y, this->staffTool, wx, wy);
    if (!onMap)
      return r;
    if (this->staff.types()[this->staffTool].kind != Staff::Kind::Helicopter)
      snapUnit(1, 1, 0, wx, wy);
    if (!this->canAfford(this->staff.types()[this->staffTool].salary)) {
      Sound::get().play("sounds/noplace"); // (red: refused, no message - zoo.exe 0x5ce19f, #71)
      return r;
    }
    {
      const int facing = this->worldFacing(this->staffFacing);
      const auto point = this->staff.placementPoint(this->staffTool, wx, wy, facing);
      if (this->animalInTheWay(point.first, point.second) || this->baseInTheWay(this->staffTool, wx, wy, facing) ||
          this->staff.canPlaceType(this->staffTool, wx, wy, this->worldMap, this->fences, facing) ==
              Fences::Fit::InTheWay) {
        Sound::get().play("sounds/noplace");
        r.messageId = 10555;
        this->mouseMove(x, y);
        return r;
      }
    }
    int id = this->staff.hire(this->staffTool, wx, wy, this->worldMap, this->fences,
                              this->worldFacing(this->staffFacing));
    ZT_STEP("", id >= 0 ? "Hired" : "Can't go there", {"staff", id}, {"type", this->staff.types()[this->staffTool].key},
            {"x", wx}, {"y", wy});
    Sound::get().play(id >= 0 ? "sounds/place" : "sounds/noplace");
    if (id >= 0) {
      this->staff.placed(id, this->worldMap, this->fences);
      r.wage = this->staff.types()[this->staffTool].salary;
      r.staff = id;
      // (zoo.exe placeObject 0x4d9088: someone hired - its class staff - or a
      // DRT base, 8031, isn't put on Undo's list but empties it, 0x4f16f0(1);
      // measured 2026-12-20: a scientist hired, Undo grey)
      this->clearUndo();
    }
    this->mouseMove(x, y);
    return r;
  }
  if (this->filterTool) {
    this->mouseMove(x, y);
    int fx = this->fences.previewFilterX, fy = this->fences.previewFilterY;
    if (fx < 0)
      return r;
    if (this->fences.previewFilterFit == Fences::Fit::Ok && !this->canAfford(this->fences.filterType().cost)) {
      Sound::get().play("sounds/noplace");
      r.messageId = kInsufficientFunds;
    } else if (this->fences.placeFilter(fx, fy, this->worldMap)) {
      r.cost = this->fences.filterType().cost;
    } else if (this->fences.previewFilterFit == Fences::Fit::Outside) {
      // "Filters must be placed adjacent to a completed tank. Only one
      // filter can be placed next to a tank."
      r.messageId = 10517;
    }
    this->mouseMove(x, y);
    return r;
  }
  if (this->fenceTool < 0) {
    // No tool: a staff member opens its panel
    {
      const Camera &cam = worldRenderer.getCamera();
      float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
      float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
      Camera &c = worldRenderer.getCamera();
      float saved = c.zoom;
      c.zoom = zoom;
      r.staff = this->staff.pick(lx, ly, worldRenderer, worldMap);
      if (r.staff < 0)
        r.animal = this->animals.pick(lx, ly, worldRenderer, worldMap);
      if (r.staff < 0 && r.animal < 0)
        r.guest = this->guests.pick(lx, ly, worldRenderer, worldMap);
      // A building bought: its Building Information
      if (r.staff < 0 && r.animal < 0 && r.guest < 0) {
        const Pointed on = this->pointedThing(lx, ly);
        const int o = on.object;
        // (its type's cSelectable: a shelter, a tree or a bench answers no
        // click. measured: 2026-12-27, the Lab's Play original, a saved zoo:
        // a restroom and stands open their panel; a pine, a lean-to, a wood
        // shelter, a bench, a trash can and a rock nothing. Ours went by the
        // name alone, and everything in a loaded zoo has one)
        if (o >= 0 && this->placedObjects.objects()[o].selectable) {
          // (the entrance: Zoo Status. measured 12-27, the Lab's Play original)
          if (this->fences.isZooGate(this->placedObjects.objects()[o].typeName))
            r.zooEntrance = true;
          else if (!this->placedObjects.objects()[o].label.empty())
            r.building = this->placedObjects.objects()[o].id;
        }
        r.filter = on.filter;
      }
      c.zoom = saved;
      ZT_STEP("", "No tool: what's under the cursor", {"staff", r.staff}, {"animal", r.animal}, {"guest", r.guest},
              {"building", r.building});
      // (the one selected clicked again: zoo.exe 0x4d8926 -> 0x4edbb3)
      r.again = (r.staff >= 0 && r.staff == this->staff.selected) || (r.animal >= 0 && r.animal == this->animals.selected) ||
                (r.guest >= 0 && r.guest == this->guests.selected);
      // (a tank filter opens its panel)
      if (r.staff >= 0 || r.animal >= 0 || r.guest >= 0 || r.building >= 0 || r.zooEntrance || r.filter >= 0)
        return r;
    }
    // A tank's diver platform opens the tank (over its wall, so first)
    {
      const Camera &cam = worldRenderer.getCamera();
      float zoom = (cam.zoom > 0 ? cam.zoom : 1.0f) * this->viewScale;
      float lx = (x - this->viewRect.x) / zoom, ly = (y - this->viewRect.y) / zoom;
      Camera &c = worldRenderer.getCamera();
      float saved = c.zoom;
      c.zoom = zoom;
      int tank = this->fences.platformAt(lx, ly, worldRenderer, worldMap);
      c.zoom = saved;
      if (tank >= 0) {
        r.exhibit = tank;
        return r;
      }
    }
    // An exhibit's gate opens its information (as the original: not its
    // other fences, not its ground); a tank's wall is dragged up or down
    Fences::Edge e;
    if (this->pickFence(x, y, e))
      if (const Fences::Piece *p = this->fences.at(e)) {
        // (pointed at itself, not only near: as it lights)
        if (p->gate && this->fences.piecePixel) {
          r.exhibit = this->fences.exhibitOf(e);
        } else if (p->tank >= 0 && this->fences.pieceBelowTop <= 20.0f) {
          // (from its top only, where the up/down cursor shows - 0x4fb5ab)
          this->beginWallDrag(p->tank, y);
        }
      }
    // (zoo.exe 0x4d8934: nothing under the pointer, or a thing that can't be
    // selected - class slot 0xa4: grass, a path, a tree, a fence that's no
    // gate - and what was selected is let go, 0x5ce37c)
    r.nothing = r.exhibit < 0 && this->wallDrag.tank < 0;
    return r;
  }
  if (!onMap)
    return r;
  // The press puts down the piece under the cursor; dragging from there
  // lays more along the grid lines
  this->dragging = true;
  this->dragCount++;
  this->pickFence(x, y, wx, wy);
  this->pressEdge = this->nearestEdge(wx, wy);
  {
    // (zoo.exe 0x48f4cd: the tile under the press, the side the cursor's on)
    const int x64 = static_cast<int>(std::lround(wx * 64)), y64 = static_cast<int>(std::lround(wy * 64));
    this->pressTileX = static_cast<int>(std::floor(x64 / 64.0));
    this->pressTileY = static_cast<int>(std::floor(y64 / 64.0));
    this->pressSide = sideUnder(x64 - this->pressTileX * 64, y64 - this->pressTileY * 64);
  }
  // The press's grid point: the end of that piece nearest the cursor
  int ax = this->pressEdge.x, ay = this->pressEdge.y;
  int bx = this->pressEdge.alongX ? ax + 1 : ax, by = this->pressEdge.alongX ? ay : ay + 1;
  float da = (wx - ax) * (wx - ax) + (wy - ay) * (wy - ay);
  float db = (wx - bx) * (wx - bx) + (wy - by) * (wy - by);
  this->pressVertexX = da <= db ? ax : bx;
  this->pressVertexY = da <= db ? ay : by;
  this->dragMoved = false;
  this->firstAxis = -1;
  this->fences.preview = {
      {this->pressEdge, this->fences.canPlace(this->pressEdge, this->worldMap)}};
  this->hoverPrice = this->fencePreviewPrice();
  return r;
}

World::ToolResult World::mouseUp(int x, int y) {
  ZT_FN("", "The mouse released");
  ToolResult r;
  if (this->terrain.isHeld()) {
    this->terrain.release();
    return r;
  }
  if (this->wallDrag.tank >= 0) {
    this->mouseMove(x, y);
    r.tankWalls = this->wallDragPrice();
    // (zoo.exe 0x489fcd: let go at another height, on Undo's list as the
    // Adjust Wall buttons)
    if (const Fences::Exhibit *ex = this->fences.exhibit(this->wallDrag.tank); ex && this->wallDrag.steps)
      this->tankChanged(Fences::TankChange::Wall, ex->id, ex->wallSub - this->wallDrag.steps, r.tankWalls);
    this->wallDrag = {};
    this->hoverPrice = -1;
    return r;
  }
  if (this->bulldozer && this->bulldozeDrag.pressed) {
    // (its drag taken back by a right click: nothing - zoo.exe 0x50989a,
    // +9 cleared at 0x48b64f)
    if (this->bulldozeDrag.cancelled) {
      this->bulldozeDrag = {};
      this->mouseMove(x, y);
      return r;
    }
    const bool dragged = this->bulldozeDrag.dragging;
    this->mouseMove(x, y);
    this->bulldozeDrag.pressed = false;
    if (dragged)
      return this->bulldozeRectRelease();
    this->bulldozeDrag = {};
    return this->bulldozeClick(x, y);
  }
  if (this->line.active) {
    if (!this->line.pressed)
      return r;
    this->mouseMove(x, y);
    this->line.pressed = false;
    // A click on its start: the end follows the cursor until the next one
    if (!this->line.clicked && !this->line.moved) {
      this->line.clicked = true;
      return r;
    }
    // Ended where it started: nothing to build
    if (this->line.ex == this->line.sx && this->line.ey == this->line.sy) {
      this->cancelLine();
      return r;
    }
    r.cost = this->buildLine(r);
    // Clicked: carry on from its end; dragged: done
    if (this->line.clicked) {
      int ex = this->line.ex, ey = this->line.ey;
      this->startLine(ex, ey, this->walkways.at(ex, ey) != nullptr);
      this->line.clicked = true;
    } else {
      this->cancelLine();
    }
    return r;
  }
  if (this->pathDragging && this->smartPlan) {
    this->mouseMove(x, y);
    this->pathDragging = false;
    if (this->smartPlan) {
      r.cost = this->buildLine(r);
      this->smartPlan = false;
      this->pathLast = {-1, -1};
      return r;
    }
  }
  if (this->pathDragging) {
    this->mouseMove(x, y);
    this->pathDragging = false;
    // (more than the zoo has: none of it laid - zoo.exe 0x4fb08c, 10002)
    {
      int price = 0;
      for (auto &p : this->pathPreview)
        if (p.second == Fences::Fit::Ok && canLayPath(p.first.first, p.first.second))
          price += this->pathTilePrice(p.first.first, p.first.second);
      if (!this->canAfford(price)) {
        Sound::get().play("sounds/noplace");
        r.messageId = kInsufficientFunds;
        this->pathPreview.clear();
      }
    }
    // (over another kind of path: the tile's path changed, full price, no
    // money back for the old one, Undo putting the old one back - zoo.exe
    // placeObject 0x4d9088, a tile with a path, +0x83 & 8; on a lake tile
    // painted dirt first - layPathTile)
    for (auto &p : this->pathPreview)
      if (p.second == Fences::Fit::Ok && canLayPath(p.first.first, p.first.second))
        r.cost += this->layPathTile(p.first.first, p.first.second);
    ZT_STEP("", "Lays the path dragged", {"path", this->pathTool}, {"tiles", static_cast<double>(this->pathPreview.size())},
            {"cost", r.cost});
    this->pathPreview.clear();
    this->pathLast = {-1, -1};
    return r;
  }
  if (!this->dragging || this->fenceTool < 0)
    return r;
  this->mouseMove(x, y);
  this->dragging = false;
  // (more than the zoo has: none of it laid - zoo.exe 0x4fb08c, 10002)
  {
    int price = 0;
    for (auto &p : this->fences.preview)
      if (p.second && this->fences.canPlace(p.first, this->worldMap))
        price += this->fences.layCost(p.first, this->fenceTool);
    if (!this->canAfford(price)) {
      Sound::get().play("sounds/noplace");
      r.messageId = kInsufficientFunds;
      this->fences.preview.clear();
    }
  }
  for (auto &p : this->fences.preview) {
    if (p.second && this->fences.canPlace(p.first, this->worldMap)) {
      const int cost = this->fences.layCost(p.first, this->fenceTool);
      // (over another kind of fence: it's replaced, and undo puts it back)
      const Fences::Piece *was = this->fences.at(p.first);
      int oldType = was ? was->type : -1;
      float oldLife = was ? was->life : -1;
      this->fences.place(p.first, this->fenceTool, this->dragCount, this->worldMap);
      r.cost += cost;
      UndoStep u{UndoStep::Kind::Fence};
      u.edge = p.first;
      u.money = cost;
      u.fenceType = oldType;
      u.fenceLife = oldLife;
      this->recordUndo(u);
    } else if (this->fences.fit(p.first, this->worldMap) == Fences::Fit::Outside &&
               this->fences.outsideZooWall(p.first, this->worldMap)) {
      r.outsideZoo = true;
    }
  }
  ZT_STEP("", "Lays the fence dragged", {"fence", this->fences.types()[this->fenceTool].key},
          {"pieces", static_cast<double>(this->fences.preview.size())}, {"cost", r.cost},
          {"outside the zoo", r.outsideZoo ? 1.0 : 0.0});
  this->fences.preview.clear();
  if (r.cost > 0)
    r.newExhibits =
        this->fences.updateExhibits(this->worldMap, date.day, date.month, date.year);
  if (!r.newExhibits.empty())
    ZT_STEP("", "Shut off from the map's edge: a new exhibit", {"exhibits made", static_cast<double>(r.newExhibits.size())},
            {"first", r.newExhibits.front()});
  // zoo.exe 0x44e389: a tank made round things it can't hold asks first
  // (tankEmptyContents 0x458c2b(1, confirm) -> tankFillBlocked 0x485aa7,
  // 10552) - not while undoing (zooView +0x378), nor loading
  for (int id : r.newExhibits)
    if (const Fences::Exhibit *ex = this->fences.exhibit(id); ex && ex->tank && r.askTankFill < 0 &&
                                                               !this->tankContents(id).empty())
      r.askTankFill = id;
  return r;
}

std::string World::pathTypeAt(int x, int y) const {
  if (!this->worldMap.isPath(x, y))
    return "";
  const auto &types = this->worldMap.getPathTypes();
  int t = this->worldMap.getPathType(x, y);
  return t >= 0 && t < static_cast<int>(types.size()) ? types[t] : std::string();
}

int World::acceptTerrain() {
  const int charge = this->terrain.accept();
  if (charge != 0) {
    this->clearUndo();
    UndoStep u{UndoStep::Kind::Terrain};
    u.money = static_cast<float>(charge);
    this->recordUndo(u);
  }
  return charge;
}

void World::tankChanged(Fences::TankChange what, int tank, int before, double paid) {
  static constexpr UndoStep::Kind kinds[] = {UndoStep::Kind::TankWall, UndoStep::Kind::TankBase,
                                             UndoStep::Kind::TankFill, UndoStep::Kind::TankDrain};
  this->clearUndo();
  UndoStep u{kinds[static_cast<int>(what)]};
  u.id = tank;
  u.x = before;
  u.money = static_cast<float>(paid);
  this->recordUndo(u);
}

World::UndoMoney World::undo() {
  UndoMoney m;
  bool fences = false;
  for (auto it = this->undoSteps.rbegin(); it != this->undoSteps.rend(); ++it) {
    const UndoStep &u = *it;
    switch (u.kind) {
    case UndoStep::Kind::Object: {
      int i = this->placedObjects.indexOf(u.id);
      if (i >= 0) {
        this->placedObjects.remove(i);
        m.construction += u.money;
      }
      break;
    }
    case UndoStep::Kind::Animal:
      if (this->animals.member(u.id)) {
        this->animals.remove(u.id);
        m.animals += u.money;
      }
      break;
    case UndoStep::Kind::Terrain:
      this->terrain.undoAccepted();
      m.construction += u.money;
      break;
    case UndoStep::Kind::TankWall:
      // (kind 4: the walls set back to their height, 0x5af39e)
      if (const Fences::Exhibit *ex = this->fences.exhibit(u.id)) {
        const int step = u.x > ex->wallSub ? 1 : -1;
        while (ex->wallSub != u.x && this->fences.canAdjustWall(u.id, step))
          this->fences.adjustWall(u.id, step);
        m.construction += u.money;
      }
      break;
    case UndoStep::Kind::TankBase:
      // (kind 3, as the terrain: the tank's floor where it was)
      this->fences.adjustBase(u.id, u.x);
      m.construction += u.money;
      break;
    case UndoStep::Kind::TankFill:
      // (kind 8, 0: drained again, as the Drain button - 0x6064ed; still full,
      // no money back)
      if (this->fences.exhibit(u.id)) {
        if (const int refusal = this->fences.drainRefusal(u.id)) {
          m.tankNotEmpty = refusal == 1;
        } else {
          this->fences.drainExhibit(u.id);
          m.construction += u.money;
        }
      }
      break;
    case UndoStep::Kind::TankDrain:
      // (kinds 8, 1 and 7: filled again, 0x459d94, its purity as it was,
      // 0x49340d; draining was free)
      if (const Fences::Exhibit *ex = this->fences.exhibit(u.id)) {
        this->fences.fillExhibit(u.id, ex->salt);
        this->fences.setPurity(u.id, static_cast<float>(u.x));
      }
      break;
    case UndoStep::Kind::Path:
      this->worldMap.setPath(u.x, u.y, u.pathType);
      if (u.terrain >= 0)
        if (MapTile *t = this->worldMap.getTileMutable(u.x, u.y)) {
          t->terrainType = static_cast<uint8_t>(u.terrain); // (the lake back: undo kind 3)
          this->worldMap.touch();
        }
      m.construction += u.money;
      break;
    case UndoStep::Kind::Fence:
      if (this->fences.at(u.edge)) {
        if (u.fenceType >= 0) {
          // (it replaced another: that one back as it was)
          this->fences.setPieceType(u.edge, u.fenceType);
          if (u.fenceLife >= 0)
            this->fences.setLife(u.edge, u.fenceLife);
        } else {
          // (zoo.exe undoLastAction 0x4de527: each thing on the list taken
          // away by itself with what it cost, removeObject(it, price, 1, 0,
          // 1) - a tank wall piece alone, not the bulldozer's whole tank;
          // the tank it closed drained and gone with it)
          const auto &e = u.edge;
          const bool parts = this->fences.exhibitAt(e.alongX ? e.x : e.x - 1, e.alongX ? e.y - 1 : e.y) !=
                             this->fences.exhibitAt(e.x, e.y);
          this->fences.remove(u.edge, this->worldMap, false);
          // (each reshapes the exhibits as it goes, 0x50c3d8, while the
          // gates still say which of two is the one inside)
          if (parts) {
            this->fences.updateExhibits(this->worldMap, date.day, date.month, date.year);
            this->fences.dropOrphanGates();
          }
        }
        m.construction += u.money;
        fences = true;
      }
      break;
    case UndoStep::Kind::RemovedObject:
      this->placedObjects.restore(u.object);
      m.recycling -= u.money;
      break;
    case UndoStep::Kind::RemovedPath:
      this->worldMap.setPath(u.x, u.y, u.pathType);
      m.recycling -= u.money;
      break;
    case UndoStep::Kind::RemovedFence:
      if (!this->fences.at(u.edge) && this->fences.canPlace(u.edge, this->worldMap)) {
        this->fences.place(u.edge, u.fenceType, 0, this->worldMap);
        m.recycling -= u.money;
        fences = true;
      }
      break;
    }
  }
  this->undoSteps.clear();
  if (fences) {
    this->fences.updateExhibits(this->worldMap, date.day, date.month, date.year);
    this->fences.dropOrphanGates();
    for (const auto &tiles : this->fences.takeLostTanks()) {
      this->animals.boxSeaAnimals(tiles);
      this->items.removeOn(tiles);
    }
    this->animals.rehome(this->worldMap, this->fences);
  }
  this->animals.markDirty();
  this->reindex();
  return m;
}

// (zoo.exe: a building taken away puts its guests out first - its class
// slot 0x78, 0x50023a -> buildingPutGuestsOut 0x5ae745; a rubble piece takes
// the rest of its group, 0x48e50d; its money back its sell value, slot 0x120)
float World::bulldozeObject(int o) {
  std::string file = PlacedObjects::fileOf(this->placedObjects.objects()[o]);
  const PlacedObjects::Object gone = this->placedObjects.objects()[o];
  const float refund = this->sellValue(gone);
  {
    UndoStep u{UndoStep::Kind::RemovedObject};
    u.object = gone;
    u.money = refund;
    this->recordUndo(u);
  }
  int ex = this->fences.exhibitAt(static_cast<int>(std::floor(gone.x)), static_cast<int>(std::floor(gone.y)));
  ZT_STEP("", "Bulldozes scenery: 80% back", {"object", file}, {"refund", refund}, {"exhibit", ex});
  this->animals.snapshot(ex, this->worldMap, this->fences, Animals::Change::Object);
  this->guests.buildingGone(o);
  this->placedObjects.remove(o);
  this->removeRubbleGroup(gone);
  this->animals.markDirty();
  this->animals.react(ex, Animals::Change::Object, file, -1, true, this->worldMap, this->fences);
  this->reindex();
  this->bulldozeTip.clear();
  this->hoverPrice = -1;
  return refund;
}

// The sell question's Yes (zoo.exe removeObjectBooks 0x50c0b2: the dialog,
// then 0x4f94be takes it away and books the money)
float World::confirmSell() {
  float refund = 0;
  if (this->pendingSellObject) {
    int o = this->placedObjects.indexOf(this->pendingSellObject);
    if (o >= 0)
      refund = this->bulldozeObject(o);
  } else if (this->pendingSellFilterX >= 0) {
    const auto &list = this->fences.filters();
    for (size_t f = 0; f < list.size(); f++)
      if (list[f].x == this->pendingSellFilterX && list[f].y == this->pendingSellFilterY) {
        refund = this->fences.sellValue(static_cast<int>(f));
        this->fences.removeFilter(static_cast<int>(f));
        this->reindex();
        break;
      }
  }
  this->pendingSellObject = 0;
  this->pendingSellFilterX = this->pendingSellFilterY = -1;
  return refund;
}

int World::removeFence(const Fences::Edge &e) {
  int refund = this->fences.refundOf(e);
  this->fences.remove(e, this->worldMap);
  this->highlight = {false, -1, -1};
  this->fences.updateExhibits(this->worldMap, date.day, date.month, date.year);
  this->fences.dropOrphanGates();
  for (const auto &tiles : this->fences.takeLostTanks()) {
    this->animals.boxSeaAnimals(tiles);
    this->items.removeOn(tiles);
  }
  this->animals.markDirty();
  this->animals.rehome(this->worldMap, this->fences);
  return refund;
}

int World::confirmFenceRemoval() {
  // (a drag's walls: all of them, the question asked once)
  if (!this->pendingFences.empty()) {
    int refund = 0;
    for (const Fences::Edge &e : this->pendingFences)
      if (const Fences::Piece *pc = this->fences.at(e)) {
        UndoStep u{UndoStep::Kind::RemovedFence};
        u.edge = e;
        u.fenceType = !pc->gate && pc->tank < 0 ? pc->type : -1;
        u.money = this->removeFence(e);
        refund += u.money;
        if (u.fenceType >= 0)
          this->recordUndo(u);
      }
    this->pendingFences.clear();
    this->reindex();
    return refund;
  }
  if (this->pendingFence.x < 0)
    return 0;
  Fences::Edge e = this->pendingFence;
  this->pendingFence = {false, -1, -1};
  return this->removeFence(e);
}

// zoo.exe 0x45da8b: what's on a tank's tiles - each tile's four cells (its
// objects), its units (not a passing water effect, cIsTransient +0x6d) -
// that 0x45da65 picks: mode 1, what can't be under water (canBeUnderwater
// 0x459f52 false: a unit whose kind hasn't cUnderwater, an egg, an object
// whose kind has neither cUnderwater nor cSurface); in a show tank (its
// slot 0x20 and +4, 0x458c2b) mode 2 as well, whatever isn't cShow (type
// +0x6f: an animal's when it has tricks - 0x4b8cf2). The objects, food,
// dung and litter as fillBlocker finds them
World::TankContents World::tankContents(int tank) {
  TankContents c;
  const Fences::Exhibit *ex = this->fences.exhibit(tank);
  if (!ex)
    return c;
  const bool show = ex->show;
  auto in = [ex](float x, float y) {
    return ex->tiles.count({static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))}) > 0;
  };
  for (const PlacedObjects::Object &o : this->placedObjects.objects()) {
    if (o.fence || o.className == "fences")
      continue;
    const std::string file = PlacedObjects::fileOf(o);
    auto [fx, fy] = this->footprintOf(file);
    fx = std::max(1, fx);
    fy = std::max(1, fy);
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(fx, fy);
    const float hx = fx / 4.0f, hy = fy / 4.0f;
    bool covers = false;
    for (auto [tx, ty] : ex->tiles)
      if (o.x + hx > tx + 0.01f && o.x - hx < tx + 1 - 0.01f && o.y + hy > ty + 0.01f && o.y - hy < ty + 1 - 0.01f) {
        covers = true;
        break;
      }
    if (!covers)
      continue;
    int transient = 0;
    if (IniReader *ai = this->resourceManager->getIniReader(file)) {
      transient = ai->getInt("characteristics/integers", "cistransient", 0);
      delete ai;
    }
    const TankFlags &flags = this->tankFlagsOf(file);
    if (!transient && ((!flags.underwater && !flags.surface) || (show && !flags.show)))
      c.objects.push_back(o.id);
  }
  for (const ZooItems::Item &it : this->items.items()) {
    if (!in(it.x, it.y))
      continue;
    const std::string file = it.kind == ZooItems::Kind::Food ? ZooItems::foodFile(it.food)
                             : it.kind == ZooItems::Kind::Dung ? std::string(ZooItems::dinoDung(it) ? "scenery/other/dinopoo.ai" : "scenery/other/poo.ai")
                                                               : std::string("scenery/other/trash.ai");
    const TankFlags &flags = this->tankFlagsOf(file);
    if ((!flags.underwater && !flags.surface) || (show && !flags.show))
      c.items.push_back(it.id);
  }
  for (const Animals::Member &m : this->animals.members()) {
    // (an animal is on every tile it's listed on: its map footprint,
    // 0x4137df - an apatosaurus or a big crate on 2 x 2)
    bool on = false;
    for (auto [tx, ty] : this->animals.mapTiles(m))
      on = on || ex->tiles.count({tx, ty}) > 0;
    if (m.id == this->animals.carried || !on)
      continue;
    const Animals::Type &t = this->animals.types()[m.type];
    if (m.egg || !t.underwater || (show && !t.showAnimal))
      c.animals.push_back(m.id);
  }
  for (const Staff::Member &m : this->staff.members()) {
    if (!in(m.x, m.y))
      continue;
    const Staff::Type &t = this->staff.types()[m.type];
    if (!t.underwater || (show && !this->tankFlagsOf(t.file).show))
      c.staff.push_back(m.id);
  }
  for (const Guests::Guest &g : this->guests.guests())
    c.guests += !g.hidden && in(g.x, g.y) ? 1 : 0;
  return c;
}

// zoo.exe tankEmptyContents 0x458c2b (with 1, after 10552's Yes): each
// object taken away with its money back (removeObject 0x50a0b0, its class
// slot 0x120 - the sell value); each animal crated (0x505941) and put on
// the zoo ground by the tank (animalLayEgg 0x60da6b: from the outside tile
// of the tank's first boundary pair, +0x48's +4, on rings |dx| + |dy| = 3
// .. 50, a tile of the zoo's own habitat (+0x2c) with no unit on it), or
// failing that sold (slot 0x2a4, ZTAnimal::sellValue); staff put out the
// same way (0x60dd71, rings from 1, from the tile past its gate - 0x411285
// - else the same tile) or failing that let go; guests are left. Then its
// water (tankFillBlockedBy 0x459d94: silent while the tank has no gate
// yet, 0x410349). ours: the first such tile that's dry, off the paths, with
// nothing standing on it (the original scores each for no path, its cells
// free and a random part, 0x43f578, and takes the best); the boundary in
// tile order; food, dung and litter go with no money
float World::clearTankForFill(int tank) {
  const Fences::Exhibit *ex = this->fences.exhibit(tank);
  if (!ex)
    return 0;
  const TankContents c = this->tankContents(tank);
  // (the outside tile of its first boundary edge)
  int px = -1, py = -1;
  for (auto [x, y] : ex->tiles) {
    const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (auto &dd : d)
      if (px < 0 && !ex->tiles.count({x + dd[0], y + dd[1]})) {
        px = x + dd[0];
        py = y + dd[1];
      }
    if (px >= 0)
      break;
  }
  auto open = [&](int x, int y) {
    const MapTile *t = this->worldMap.getTile(x, y);
    if (!t || t->terrainType == 9 || t->terrainType == 10 || this->fences.exhibitAt(x, y) >= 0 ||
        !this->fences.insideZoo(x, y) || this->worldMap.isPath(x, y) || this->index.blocked(x, y))
      return false;
    auto on = [x, y](float ux, float uy) { return static_cast<int>(std::floor(ux)) == x && static_cast<int>(std::floor(uy)) == y; };
    for (const Animals::Member &m : this->animals.members())
      for (auto [ax, ay] : this->animals.mapTiles(m)) // (its map footprint, 0x4137df)
        if (ax == x && ay == y)
          return false;
    for (const Staff::Member &m : this->staff.members())
      if (on(m.x, m.y))
        return false;
    for (const Guests::Guest &g : this->guests.guests())
      if (!g.hidden && on(g.x, g.y))
        return false;
    return true;
  };
  auto spot = [&](int from, float &sx, float &sy) {
    for (int r = from; r <= 50 && px >= 0; r++)
      for (int dx = -r; dx <= r; dx++)
        for (int side = 0; side < 2; side++) {
          const int dy = side == 0 ? -(r - std::abs(dx)) : r - std::abs(dx);
          if (open(px + dx, py + dy)) {
            sx = px + dx + 0.5f;
            sy = py + dy + 0.5f;
            return true;
          }
        }
    return false;
  };
  float refund = 0;
  for (int id : c.objects)
    if (int o = this->placedObjects.indexOf(id); o >= 0)
      refund += this->bulldozeObject(o);
  for (int id : c.items)
    this->items.remove(id);
  for (int id : c.animals) {
    this->animals.box(id);
    float sx = 0, sy = 0;
    if (spot(3, sx, sy)) {
      this->animals.moveTo(id, sx, sy);
    } else {
      refund += static_cast<float>(this->animals.sellValue(id));
      this->sellAnimal(id);
    }
  }
  for (int id : c.staff) {
    float sx = 0, sy = 0;
    if (spot(1, sx, sy))
      this->staff.moveTo(id, sx, sy);
    else
      this->staff.fire(id);
  }
  this->animals.markDirty();
  this->animals.rehome(this->worldMap, this->fences);
  this->reindex();
  if (this->fences.fillBlocker && this->fences.fillBlocker(tank).empty())
    if (const Fences::Exhibit *e = this->fences.exhibit(tank))
      this->fences.fillExhibit(tank, e->salt);
  return refund;
}

int World::confirmDrain() {
  if (this->pendingDrain.x < 0)
    return 0;
  int refund = this->fences.refundOf(this->pendingDrain);
  this->fences.remove(this->pendingDrain, this->worldMap);
  this->pendingDrain = {false, -1, -1};
  this->highlight = {false, -1, -1};
  this->fences.updateExhibits(this->worldMap, date.day, date.month, date.year);
  // (its sea animals crated there and then, paused or not, as the original's
  // Yes does: zoo.exe 0x50c3d8 -> 0x458c2b)
  for (const auto &tiles : this->fences.takeLostTanks()) {
    this->animals.boxSeaAnimals(tiles);
    this->items.removeOn(tiles);
  }
  this->animals.markDirty();
  this->animals.rehome(this->worldMap, this->fences);
  return refund;
}
