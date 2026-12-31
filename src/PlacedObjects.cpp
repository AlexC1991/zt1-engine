#include "PlacedObjects.hpp"
#include "ItemCatalog.hpp"
#include "OriginalConstants.hpp"
#include "Utils.hpp"
#include "PalletManager.hpp"
#include "IniReader.hpp"
#include "Features.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <cstring>
#include <cstdlib>

#include "Animation.hpp"
#include "ResourceManager.hpp"
#include "WorldMap.hpp"
#include "WorldRenderer.hpp"
#include "ZooReader.hpp"

namespace FrameProfile { extern bool active; void record(const char *name, double elapsed); }
namespace { bool cullWorldSprites = true; }
// Reference path for the Lab's pixel comparisons; normal drawing always enables it.
extern void worldTerrainCulling(bool enabled);
void worldSpriteCulling(bool enabled) { cullWorldSprites = enabled; worldTerrainCulling(enabled); }

PlacedObjects::~PlacedObjects() { this->clear(); }

void PlacedObjects::clear() {
  this->list.clear();
  this->hovered = -1;
  this->nextId = 1;
  this->counts.clear();
  for (auto &kv : this->art)
    delete kv.second;
  this->art.clear();
}

Animation *PlacedObjects::artFor(const std::string &path) {
  auto it = this->art.find(path);
  if (it != this->art.end())
    return it->second;
  Animation *a = this->rm && this->rm->hasResource(path + ".ani")
                     ? this->rm->getAnimation(path)
                     : nullptr;
  this->art[path] = a;
  return a;
}

Animation *PlacedObjects::artOfFile(const std::string &file) {
  size_t slash = file.find_last_of('/'), dot = file.find_last_of('.');
  if (slash == std::string::npos)
    return nullptr;
  std::string type = file.substr(slash + 1, dot == std::string::npos ? std::string::npos : dot - slash - 1);
  std::string path = "objects/" + type + "/idle/idle";
  if (this->rm)
    if (IniReader *ai = this->rm->getIniReader(file)) {
      std::string own = Utils::string_to_lower(ai->get("animations", "idle"));
      if (own.empty() && Features::mods) own = Utils::string_to_lower(ai->get("animations", "empty"));
      delete ai;
      if (!own.empty()) {
        if (own.size() > 4 && own.compare(own.size() - 4, 4, ".ani") == 0) own.resize(own.size() - 4);
        path = own.find('/') == std::string::npos ? "objects/" + type + "/" + own + "/" + own : own;
      }
    }
  return this->artFor(path);
}

const PlacedObjects::Colouring *PlacedObjects::colouringOf(const std::string &file) {
  auto it = this->colourings.find(file);
  if (it != this->colourings.end())
    return it->second;
  Colouring *c = nullptr;
  if (this->rm)
    if (IniReader *ai = this->rm->getIniReader(file)) {
      if (ai->getInt("characteristics/integers", "ciscolorreplaced", 0)) {
        std::vector<std::string> parts = ai->getList("colorrep", "replace");
        std::vector<std::string> titles = ai->getList("colorrep", "title");
        std::vector<std::string> defaults = ai->getList("colorrep", "defaultpal");
        std::string colour = ai->get("colorrep", "color");
        IniReader *shared = this->rm->getIniReader("building.ai");
        if (!parts.empty() && !colour.empty() && shared) {
          c = new Colouring();
          c->fullPal = ai->get(colour, "fullpal");
          c->fixed = ai->getInt(colour, "ncolors", 232);
          for (size_t p = 0; p < parts.size(); p++) {
            ColourPart part;
            part.title = p < titles.size() ? std::atoi(titles[p].c_str()) : 0;
            part.size = shared->getInt(parts[p], "ncolors", 16);
            part.pals = shared->getList(parts[p], "pal");
            for (const std::string &ui : shared->getList(parts[p], "ui_info")) {
              std::vector<std::string> fc = shared->getList(ui, "forecolor");
              SDL_Color s = {0, 0, 0, 255};
              if (fc.size() >= 3)
                s = {static_cast<Uint8>(std::atoi(fc[0].c_str())), static_cast<Uint8>(std::atoi(fc[1].c_str())),
                     static_cast<Uint8>(std::atoi(fc[2].c_str())), 255};
              part.swatches.push_back(s);
            }
            part.swatches.resize(part.pals.size(), SDL_Color{0, 0, 0, 255});
            for (size_t i = 0; i < part.pals.size() && p < defaults.size(); i++)
              if (part.pals[i] == defaults[p])
                part.fallback = static_cast<int>(i);
            c->parts.push_back(part);
          }
        }
        delete shared;
      }
      delete ai;
    }
  this->colourings[file] = c;
  return c;
}

int PlacedObjects::colourOf(const Object &o, int part) {
  const Colouring *c = this->colouringOf(fileOf(o));
  if (!c || part < 0 || part >= static_cast<int>(c->parts.size()))
    return -1;
  int pick = part < static_cast<int>(o.colours.size()) ? o.colours[part] : -1;
  return pick >= 0 && pick < static_cast<int>(c->parts[part].pals.size()) ? pick : c->parts[part].fallback;
}

// The palette its art names, with each part's colours swapped in (after its
// own ncolors: 16 for the first part, 8 for the second): zoo.exe 0x433f0f,
// 0x433fbd - not fullpal's, which thirteen types (cinema, icecart, popcart,
// shrkhous ...) name another building's
Animation *PlacedObjects::paintedArtOf(const Object &o, const std::string &layer) {
  std::string path = "objects/" + o.typeName + "/" + layer + "/" + layer;
  if (this->rm)
    if (IniReader *ai = this->rm->getIniReader(fileOf(o))) {
      std::string own = Utils::string_to_lower(ai->get("animations", layer));
      delete ai;
      if (!own.empty()) {
        if (own.size() > 4 && own.compare(own.size() - 4, 4, ".ani") == 0) own.resize(own.size() - 4);
        path = own.find('/') == std::string::npos ? "objects/" + o.typeName + "/" + own + "/" + own : own;
      }
    }
  const Colouring *c = this->colouringOf(fileOf(o));
  if (!c || !this->rm)
    return this->rm && this->rm->hasResource(path + ".ani") ? this->artFor(path) : (layer == "idle" ? o.art : nullptr);
  std::string key = path;
  for (size_t p = 0; p < c->parts.size(); p++)
    key += "#" + std::to_string(this->colourOf(o, static_cast<int>(p)));
  auto it = this->paintedArt.find(key);
  if (it != this->paintedArt.end())
    return it->second;
  Animation *a = nullptr;
  PalletManager *pm = this->rm->getPalletManager();
  if (this->rm->hasResource(path + ".ani")) {
    std::vector<std::pair<int, uint32_t>> paint;
    int at = c->fixed;
    for (size_t p = 0; p < c->parts.size(); p++) {
      const ColourPart &part = c->parts[p];
      int pick = this->colourOf(o, static_cast<int>(p));
      std::string name = pick >= 0 ? part.pals[pick] : std::string();
      Pallet *pal = name.empty() ? nullptr : pm->getPallet(name);
      for (int i = 0; pal && i < part.size; i++)
        if (pal->color_count > static_cast<uint32_t>(i + 1))
          paint.emplace_back(at + i, pal->colors[i + 1]);
      at += part.size;
    }
    PalletManager::setPaint(key, paint);
    a = this->rm->getAnimation(path);
    PalletManager::clearOverrides();
  }
  if (!a && layer == "idle")
    a = o.art;
  this->paintedArt[key] = a;
  return a;
}

void PlacedObjects::loadLayers(Object &o) {
  // (a trash can's half-full art)
  o.trashCan = o.typeName == "trshcan";
  if (Features::mods && this->rm)
    if (IniReader *ai = this->rm->getIniReader(fileOf(o))) {
      o.trashCan = o.trashCan || (!ai->get("animations", "empty").empty() &&
                                  !ai->get("animations", "half").empty() && !ai->get("animations", "full").empty());
      delete ai;
    }
  // (zoo.exe ZTEntityType::loadConfig 0x4b4903, every placed thing's
  // [Characteristics/Integers]: cIconZoom, cHitThreshold, cShow,
  // cUsesPlacementCube, cIsTransient, cHasUnderwaterSection, cExpansionID,
  // cDrawsLate, cForceShadowBlack, cUsesRealShadows, cHasShadowImages,
  // cUseNumbersInName, cMoveable, AvailableAtStartup, DefaultSubtype - ours
  // reads each where it's used: the underwater part and random use here,
  // cUseNumbersInName in naming, the shadows with the art)
  if (this->rm)
    if (IniReader *ai = this->rm->getIniReader(fileOf(o))) {
      const std::string ints = "characteristics/integers";
      // (its cNameID - the type's name - for a map's or save's objects as
      // much as a placed one: the goals count entities by it, 0x4f0ff2 rule
      // 2. measured 11-25, the Lab's Play original, Marine Mania tutorial 2:
      // "Purchase and place 3 grandstands" (8 Show Grandstands) met once
      // three were added to the map's own; ours counted only those put down)
      if (o.nameId == 0)
        o.nameId = ai->getInt(ints, "cnameid", 0);
      // (cSelectable, default 0: zoo.exe sceneryTypeLoad 0x4ba5b0, type +0x128)
      o.selectable = ai->getInt(ints, "cselectable", 0) == 1;
      // (cDeletable, +0x129: 0 and the bulldozer passes it by - bulldozeRect
      // 0x50953c, deleteHovered 0x509241, bulldozerRelease 0x509938)
      o.deletable = ai->getInt(ints, "cdeletable", 1) != 0;
      o.onWater=ai->getInt(ints,"csurface",0)!=0;
      // (a thing that stands half in the water: its underidle is the part below
      // the surface, idle the part on it)
      if (ai->getInt(ints, "chasunderwatersection", 0) != 0 && ai->getInt(ints, "cunderwater", 0) != 0 &&
          ai->getInt(ints, "csurface", 0) != 0)
        o.underIdle = this->paintedArtOf(o, "underidle");
      o.randomUse = ai->getInt(ints, "crandomuse", 0) != 0;
      if (o.randomUse) {
        o.minUsePeriod = std::max(1, ai->getInt(ints, "cminuseperiod", 20));
        o.maxUsePeriod = std::max(o.minUsePeriod, static_cast<float>(ai->getInt(ints, "cmaxuseperiod", 60)));
        o.useAnimCount = std::max(1, ai->getInt(ints, "cuseanimcount", 1));
        if (!o.randomActive && o.randomWait <= 0)
          o.randomWait = std::uniform_real_distribution<float>(o.minUsePeriod, o.maxUsePeriod)(randomUseRng);
        o.used = this->paintedArtOf(o, "used");
      }
      // (its dead look: sceneryTypeLoad 0x4ba5b0's keys, each "== 1"; the
      // idledead its [Animations] names - none, no art change, as showDead
      // 0x44a6ae finds no animation by that name)
      o.deadOnLand = ai->getInt(ints, "cdeadonland", 0) == 1;
      o.deadOnFlatWater = ai->getInt(ints, "cdeadonflatwater", 0) == 1;
      o.deadUnderwater = ai->getInt(ints, "cdeadunderwater", 0) == 1;
      o.deadSurface = ai->getInt(ints, "csurface", 0) == 1;
      o.height = ai->getInt(ints, "cheight", 0);
      o.deadArt = (o.deadOnLand || o.deadOnFlatWater || o.deadUnderwater) && !ai->get("animations", "idledead").empty()
                      ? this->paintedArtOf(o, "idledead")
                      : nullptr;
      delete ai;
    }
  if (const CatalogItem *item = ItemCatalog::get().find(fileOf(o)))
    o.structure = item->members.count("structures") > 0;
  if (o.trashCan) o.half = this->paintedArtOf(o, "half");
  if (o.subClass != "building")
    return;
  // (a building that can be painted starts in its default colours)
  if (this->colouringOf(fileOf(o)))
    o.art = this->paintedArtOf(o, "idle");
  o.bg = this->paintedArtOf(o, "bg");
  o.used = this->paintedArtOf(o, "used");
}


void PlacedObjects::setColour(Object &o, int part, int choice) {
  const Colouring *c = this->colouringOf(fileOf(o));
  if (!c || part < 0 || part >= static_cast<int>(c->parts.size()))
    return;
  if (static_cast<int>(o.colours.size()) < static_cast<int>(c->parts.size()))
    o.colours.resize(c->parts.size(), -1);
  o.colours[part] = choice;
  o.art = this->paintedArtOf(o);
  this->loadLayers(o);
}

// A map's or save's object names only its type: its file is the .ai, or a
// downloaded entity's .ucs / .ucb / .uca when there's no .ai by that name
void PlacedObjects::resolveExt(Object &o) const {
  o.ext = ".ai";
  if (!this->rm || this->rm->hasResource(fileOf(o)))
    return;
  for (const char *e : {".ucs", ".ucb", ".uca"}) {
    o.ext = e;
    if (this->rm->hasResource(fileOf(o)))
      return;
  }
  o.ext = ".ai";
}

// (zoo.exe: its type's create, class slot 0x5c - ZTSceneryType 0x412977,
// ZTBuildingType 0x45134e (ZTBuilding's constructor 0x451152: its counters
// and lists cleared), ZTPathType 0x451b8a, ZTFoodType 0x4fd1de,
// ZTRubbleType 0x48e370 (ZTRubble 0x48e343) - a new object of its class.
// ours: one Object, its class by its folder)
bool PlacedObjects::add(const std::string &file, float x, float y, int facing) {
  // scenery/<subclass>/<type>.ai
  size_t a = file.find('/'), b = file.find('/', a + 1), dot = file.find_last_of('.');
  if (a == std::string::npos || b == std::string::npos)
    return false;
  Object o;
  o.subClass = file.substr(a + 1, b - a - 1);
  o.typeName = file.substr(b + 1, dot == std::string::npos ? std::string::npos : dot - b - 1);
  if (dot != std::string::npos && dot > b)
    o.ext = file.substr(dot);
  // (as the map file names them: rocks and foliage are "objects"; the
  // entrance's pieces, under scenery/other/, "building")
  o.className = o.subClass == "building" || (this->isEntrance && this->isEntrance(o.typeName)) ? "building" : "objects";
  o.bought = true;
  o.x = x;
  o.y = y;
  o.facing = facing & 7;
  o.art = this->artOfFile(file);
  if (!o.art)
    return false;
  o.id = this->nextId++;
  o.openedDay = this->today;
  this->loadLayers(o);
  // Its cNameID, which a show trick names as the object it needs (zoo.exe
  // loads the tricks' "building" and matches the object placed in the tank
  // by it): every object has one, not only the buildings - a show toy
  // (objects/orcaball: cNameID 6502) is scenery.
  if (this->rm)
    if (IniReader *ai = this->rm->getIniReader(file)) {
      const std::string ints = "characteristics/integers";
      int nameId = ai->getInt(ints, "cnameid", 0);
      o.nameId = nameId;
      // Buildings are numbered by type ("Snack Machine 1"; cUseNumbersInName 0
      // and scenery go without) - zoo.exe ZTBuilding::defaultName 0x4e530d:
      // its type's name text, " " and the type's count so far plus one
      // (0x4f6cc5, by the type's short name); its price its cDefaultCost
      // (ZTBuilding::setup 0x450f17: type +0x178 into +0x1ac)
      if (o.subClass == "building") {
        bool numbers = ai->getInt(ints, "cusenumbersinname", 1) != 0;
        std::string cost = ai->get("characteristics/floats", "cdefaultcost");
        o.price = cost.empty() ? -1.0f : static_cast<float>(std::atof(cost.c_str()));
        const CatalogItem *item = ItemCatalog::get().find(file);
        o.label = item ? item->name : this->rm->getString(nameId);
        if (numbers)
          o.label += " " + std::to_string(++this->counts[o.typeName]);
      }
      delete ai;
    }
  this->list.push_back(o);
  return true;
}

void PlacedObjects::explode(Object &o) {
  o.explodeArt = nullptr;
  o.exploding = -1;
  if (!this->rm)
    return;
  std::string path;
  if (IniReader *ai = this->rm->getIniReader(fileOf(o))) {
    path = ai->get("animations", "explode");
    delete ai;
  }
  // (objects/brubble2/used/used.ani: the art's name without .ani)
  if (path.size() > 4 && path.compare(path.size() - 4, 4, ".ani") == 0)
    path.resize(path.size() - 4);
  if (path.empty() || !this->rm->hasResource(path + ".ani"))
    return;
  o.explodeArt = this->artFor(path);
  if (o.explodeArt)
    o.exploding = 0;
}

int PlacedObjects::animationFrame(const Object &o, const Animation *art) {
  if (!art || art->frameCount() <= 1) return 0;
  // Idle and used can point to the same cached animation (aviary, boat
  // shack, changing room). The active state, not pointer equality alone,
  // chooses the clock; otherwise those buildings freeze when unoccupied.
  const double time = art == o.used && o.randomActive ? o.randomTime
                    : art == o.used && o.inUse ? o.useTime : o.animTime;
  return static_cast<int>(std::fmod(time * 1000.0 / std::max(1u, art->frameTimeMs()), art->frameCount()));
}

void PlacedObjects::tick(float seconds) {
  if (seconds <= 0) return;
  for (Object &o : this->list) {
    o.animTime += seconds;
    o.useTime = o.inUse ? (o.wasInUse ? o.useTime + seconds : 0) : 0;
    o.wasInUse = o.inUse;
    o.randomStarted = false;
    if (o.randomUse && o.used) {
      double remaining = seconds;
      const double length = std::max(0.001, o.used->frameCount() * std::max(1u, o.used->frameTimeMs()) * 0.001 * o.useAnimCount);
      while (remaining > 0) {
        if (o.randomActive) {
          const double step = std::min(remaining, std::max(0.0, length - o.randomTime));
          o.randomTime += step; remaining -= step;
          if (o.randomTime >= length) {
            o.randomActive = false; o.randomTime = 0;
            o.randomWait = std::uniform_real_distribution<float>(o.minUsePeriod, o.maxUsePeriod)(randomUseRng);
          }
        } else {
          const double step = std::min(remaining, std::max(0.0, o.randomWait));
          o.randomWait -= step; remaining -= step;
          if (o.randomWait <= 0) { o.randomActive = true; o.randomTime = 0; o.randomStarted = true; }
        }
      }
    }
    if (o.exploding >= 0 && o.explodeArt) {
      o.exploding += seconds;
      if (o.exploding * 1000.0f >= o.explodeArt->frameCount() * o.explodeArt->frameTimeMs())
        o.exploding = -1;
    }
  }
}

// (zoo.exe objectRemovedFromWorld 0x4fe778: a building's, food's or filter's
// removal - the kind lists told, its footprint tiles cleared, the registries
// unlinked, Zoo Status redone; ours drops it from the list and the tiles'
// index)
void PlacedObjects::remove(int index) {
  if (index < 0 || index >= static_cast<int>(this->list.size()))
    return;
  this->list.erase(this->list.begin() + index);
  this->highlight = this->hovered = -1;
}

std::string PlacedObjects::nameOf(const Object &o) const {
  if (o.nameId == Original::namelessWhenPointedAt)
    return "";
  if (!o.label.empty())
    return o.label;
  return this->rm && o.nameId > 0 ? this->rm->getString(o.nameId) : o.name;
}

int PlacedObjects::pick(float px, float py, const WorldRenderer &view, const WorldMap &map, float *depthOut) const {
  int found = -1;
  float best = -1e30f;
  for (size_t i = 0; i < this->list.size(); i++) {
    const Object &o = this->list[i];
    // Anything but a fence, the map's own things too: the bulldozer passes by
    // what's not deletable, a click what's not selectable. (ours only knew
    // buildings bought in it: one in a zoo the original saved couldn't be
    // clicked or sold)
    if (o.fence || !o.art || this->hiddenNow(o))
      continue;
    float z = o.z;
    if (const MapTile *t = map.getTile(static_cast<int>(std::floor(o.x)), static_cast<int>(std::floor(o.y)))) {
      float fx = o.x - std::floor(o.x), fy = o.y - std::floor(o.y);
      float top = t->cornerHeight[CORNER_X0Y0] * (1 - fx) + t->cornerHeight[CORNER_X1Y0] * fx;
      float bottom = t->cornerHeight[CORNER_X0Y1] * (1 - fx) + t->cornerHeight[CORNER_X1Y1] * fx;
      z = top * (1 - fy) + bottom * fy;
    }
    float sx, sy, depth;
    if(this->tankHeight)z=this->tankHeight(o,z);
    view.worldToScreenF(o.x, o.y, z, sx, sy, depth);
    const float angle=o.facing*3.14159265f/4.0f;
    const auto side=view.screenSide(std::sin(angle),-std::cos(angle));
    bool hit=false;
    for(Animation *layer:{displayArt(o),o.bg,o.underIdle})
      if(layer && layer->hitTestAnchored(px,py,sx,sy,side,animationFrame(o,layer)))hit=true;
    if(!hit)continue;
    if (depth > best) {
      best = depth;
      found = static_cast<int>(i);
    }
  }
  if (depthOut)
    *depthOut = best;
  return found;
}

void PlacedObjects::load(const ZooReader &reader, ResourceManager *rm) {
  this->clear();
  this->rm = rm;
  // Keep original object identities: guests, shows and jobs refer to them.
  for (const auto &obj : reader.getObjects())
    if (obj.id > 0 && obj.id < static_cast<uint32_t>(INT32_MAX))
      this->nextId = std::max(this->nextId, static_cast<int>(obj.id) + 1);
  std::set<int> usedIds;
  for (const ZooReader::ZooObject &obj : reader.getObjects()) {
    if (reader.drtBase(obj))
      continue;
    // Paths are drawn with the terrain, fences by Fences, ambient animals
    // not yet
    if (obj.className == "paths" || obj.className == "ambient" ||
        obj.className == "fences")
      continue;
    // (a saved zoo's tank walls are Fences', its food and dung ZooItems', its
    // animals, guests and staff live: SaveGame::loadOriginal)
    static const std::set<std::string> live = {"tankwall", "filter", "food", "animals", "guests", "staff",
                                               "keeper",   "maint", "tour", "helicopter"};
    if (live.count(obj.className) || obj.typeName == "poo" || obj.typeName == "dinopoo" || obj.typeName == "trash")
      continue;
    // (a tank's wall ripples and surface waves, saved by the original as
    // they were at the time, all at 0,0: the tank makes its own - measured
    // 11-29, the Lab's Play original made 316 tankripl after loading a zoo of
    // ours that holds none; ours, Fences' ripples and waves. Kept, an
    // original Marine Mania save drew 389 of them at the map's corner)
    if (obj.typeName == "tankripl" || obj.typeName == "twaterwv" || obj.typeName == "frshwav")
      continue;
    Object o;
    o.className = obj.className;
    o.subClass = obj.subClass;
    o.typeName = obj.typeName;
    resolveExt(o);
    // (a registry's subclass needn't be the type's folder: the original
    // finds a saved object's type by its class's type name - Marine Mania's
    // show buoy is building/building/showarea, its file scenery/toys/showarea.ai.
    // measured 11-29: a zoo the Lab's Play original saved with one was
    // refused here, "Missing content: showarea.ai". Likewise a file the
    // registry doesn't list - the lean-to and stable the original saves as
    // building/leanto1 and building/stable1, an old copy in scenery/building
    // but registered in scenery/other: ours left them out of the value)
    if (this->rm && (!this->rm->hasResource(fileOf(o)) ||
                     (!ItemCatalog::get().find(fileOf(o)) && !ItemCatalog::get().registered(fileOf(o)))))
      for (const CatalogItem &item : ItemCatalog::get().all()) {
        const size_t slash = item.file.find_last_of('/');
        const size_t first = item.file.find('/');
        if (slash == std::string::npos || first == slash || item.file.compare(0, 8, "scenery/") != 0 ||
            item.file.compare(slash + 1, std::string::npos, obj.typeName + ".ai") != 0)
          continue;
        o.subClass = item.file.substr(first + 1, slash - first - 1);
        resolveExt(o);
        break;
      }
    o.name = obj.name;
    o.label = obj.name;
    // (rubble: its group's ids and the type it was, ZTRubble::load 0x48e392)
    for (uint32_t id : obj.rubbleIds)
      o.rubbleGroup.push_back(static_cast<int>(id));
    o.rubbleOf = obj.rubbleOf;
    o.id = obj.id > 0 && obj.id < static_cast<uint32_t>(INT32_MAX) ? static_cast<int>(obj.id) : this->nextId++;
    if (!usedIds.insert(o.id).second) { o.id = this->nextId++; usedIds.insert(o.id); }
    o.x = obj.x / 64.0f;
    o.y = obj.y / 64.0f;
    o.z = obj.z / 16.0f;
    // Its direction (loadUnitCommon +0x12c; the payload's fifth word for
    // scenery, where a record wasn't decoded)
    if (obj.decoded) {
      o.facing = static_cast<int>(obj.direction & 7);
    } else if (obj.payload.size() >= 20) {
      uint32_t f = 0;
      std::memcpy(&f, obj.payload.data() + 16, 4);
      o.facing = static_cast<int>(f & 7);
    }
    o.fence = obj.className == "fences";
    if (o.fence) {
      std::string base = "fences/" + obj.subClass + "/" + obj.typeName + "/";
      o.art = this->artFor(base + "idle/idle");
      o.slopeUp = this->artFor(base + "idle30p/idle30p");
      o.slopeDown = this->artFor(base + "idle30n/idle30n");
    } else {
      o.art = this->artOfFile(fileOf(o));
      o.colours.assign(obj.colours.begin(), obj.colours.end());
      this->loadLayers(o);
    }
    if (o.art)
      this->list.push_back(o);
  }
  SDL_Log("[PlacedObjects] %zu objects with art", this->list.size());
}

// A tile's corner height (TileCorner order X0Y0, X1Y0, X1Y1, X0Y1)
static int cornerHeight(const WorldMap &map, int tx, int ty, int corner) {
  const MapTile *t = map.getTile(tx, ty);
  return t ? t->cornerHeight[corner] : 0;
}

void PlacedObjects::drawInTank(SDL_Renderer *renderer, const WorldRenderer &view, const WorldMap &map, int tank,
                               bool surface, float level, const std::function<bool(const std::string &)> &onSurface) {
  // Upper toy layers sort with platforms and front walls in draw().
  // Only their submerged halves belong in the water composite.
  if(surface)return;
  struct One {
    float depth, sx, sy;
    const Object *o;
    CompassDirection side;
  };
  std::vector<One> all;
  for (const Object &o : this->list) {
    if (o.fence || this->hiddenNow(o) || !this->tankAt || this->tankAt(o.x, o.y) != tank)
      continue;
    // A thing with both halves (a show tank's toys) is in BOTH passes: its
    // underidle below the water, its idle on the surface. Anything else is in
    // the one pass its kind belongs to.
    if (!o.underIdle && onSurface && onSurface(fileOf(o)) != surface)
      continue;
    float angle = o.facing * 3.14159265f / 4.0f;
    CompassDirection side = view.screenSide(std::sin(angle), -std::cos(angle));
    float z = o.z;
    if (const MapTile *t = map.getTile(static_cast<int>(std::floor(o.x)), static_cast<int>(std::floor(o.y))))
      z = static_cast<float>(t->cornerHeight[0]);
    // (half in the water: its body is at the surface, its underidle hung below
    // it - the tank's own water pass is drawn between the two)
    if (surface || o.underIdle)
      z = level;
    float sx, sy, depth;
    if(this->tankHeight)z=this->tankHeight(o,z);
    view.worldToScreenF(o.x, o.y, z, sx, sy, depth);
    all.push_back({depth, sx, sy, &o, side});
  }
  std::stable_sort(all.begin(), all.end(), [](const One &a, const One &b) { return a.depth < b.depth; });
  static const SDL_Color red = Animation::kRefused, yellow = Animation::kPointedAt;
  for (const One &d : all) {
    // (the bulldozer over it: red, as everywhere)
    const SDL_Color *tint = this->lit(static_cast<int>(d.o - this->list.data())) ? &red
                            : this->isHovered(*d.o)                              ? &yellow
                                                                                 : nullptr;
    if (d.o->bg)
      d.o->bg->drawAnchored(renderer, d.sx, d.sy, d.side, tint, animationFrame(*d.o, d.o->bg));
    // (under the water, the underidle; on the surface, idle)
    Animation *art = d.o->underIdle && !surface ? d.o->underIdle : displayArt(*d.o);
    if (art)
      art->drawAnchored(renderer, d.sx, d.sy, d.side, tint, animationFrame(*d.o, art));
  }
}

std::string PlacedObjects::typeFile(ResourceManager *rm, const std::string &file) {
  if (!rm || rm->hasResource(file) || file.rfind("scenery/", 0) != 0)
    return file;
  const std::string other = "scenery/other/" + file.substr(file.find_last_of('/') + 1);
  return rm->hasResource(other) ? other : file;
}

std::pair<int, int> PlacedObjects::footprintOf(const Object &o) {
  std::string file = fileOf(o);
  auto it = this->footprints.find(file);
  if (it != this->footprints.end())
    return it->second;
  std::pair<int, int> fp{0, 0};
  if (this->rm)
    if (IniReader *ai = this->rm->getIniReader(typeFile(this->rm, file))) {
      fp.first = ai->getInt("characteristics/integers", "cfootprintx", 0);
      fp.second = ai->getInt("characteristics/integers", "cfootprinty", 0);
      delete ai;
    }
  this->footprints[file] = fp;
  return fp;
}

void PlacedObjects::draw(SDL_Renderer *renderer, const WorldRenderer &view,
                         const WorldMap &map,
                         const std::vector<Fences::Drawable> &fences,
                         const std::function<bool(float x, float y)> &under) {
  const bool profiling = FrameProfile::active;
  const Uint64 setupStart = profiling ? SDL_GetPerformanceCounter() : 0;
  double customMs = 0, spriteMs = 0, clipMs = 0;
  auto elapsed = [](Uint64 start) { return 1000.0 * (SDL_GetPerformanceCounter() - start) / SDL_GetPerformanceFrequency(); };
  struct Drawn {
    float depth, sx, sy;
    const Object *o;
    Animation *art;
    CompassDirection side;
    const SDL_Color *tint;
    int frame = -1;
    const std::function<void(SDL_Renderer *)> *custom = nullptr;
    // A strip of a big object: only the screen columns from clipX0 to
    // clipX1 drawn (clip: none)
    bool clip = false;
    float clipX0 = 0, clipX1 = 0;
    float clipY1 = 1e9f;
    bool seamless = false; // (a tank wall's piece: drawLayered with its neighbours)
    // (stands on the open ground there, footprint half its size: cutByGround)
    bool onGround = false;
    float gx = 0, gy = 0, gz = 0, reach = 0;
    // (a column of one cut against the fences: Fences.hpp Drawable::split)
    bool split = false;
    float own = 0, ownAt = 1e9f;
  };
  std::vector<Drawn> drawn;
  drawn.reserve(this->list.size());
  for (const Object &o : this->list) {
    if (this->hiddenNow(o))
      continue;
    // Floor scenery stays under the water. A toy's upper layer joins
    // the world depth sort so a nearby platform does not always cover it.
    const bool inTank=!o.fence && this->tankAt && this->tankAt(o.x,o.y)>=0;
    if(inTank && !o.onWater && !o.underIdle)continue;
    // The facing as a world direction, then as the screen side it shows
    float angle = o.facing * 3.14159265f / 4.0f;
    float fx = std::sin(angle), fy = -std::cos(angle);
    CompassDirection side = view.screenSide(fx, fy);
    Animation *art = o.art;
    float x = o.x, y = o.y, z = o.z;
    if (o.fence) {
      // The tile side it stands on: its two corners, and their heights
      int tx = static_cast<int>(std::floor(o.x)), ty = static_cast<int>(std::floor(o.y));
      int c0, c1; // corners in world order along the edge
      int ax, ay, bx, by;
      switch (o.facing & 6) {
      case 0: c0 = CORNER_X0Y0; c1 = CORNER_X1Y0; ax = tx; ay = ty; bx = tx + 1; by = ty; break;
      case 4: c0 = CORNER_X0Y1; c1 = CORNER_X1Y1; ax = tx; ay = ty + 1; bx = tx + 1; by = ty + 1; break;
      case 2: c0 = CORNER_X1Y0; c1 = CORNER_X1Y1; ax = tx + 1; ay = ty; bx = tx + 1; by = ty + 1; break;
      default: c0 = CORNER_X0Y0; c1 = CORNER_X0Y1; ax = tx; ay = ty; bx = tx; by = ty + 1; break;
      }
      int h0 = cornerHeight(map, tx, ty, c0), h1 = cornerHeight(map, tx, ty, c1);
      x = (ax + bx) * 0.5f;
      y = (ay + by) * 0.5f;
      z = (h0 + h1) * 0.5f;
      if (h0 != h1) {
        // Sloped: idle30p where the edge rises going clockwise round its
        // tile on screen (NE and NW sides start at their left end, SE and
        // SW at their right), idle30n where it falls
        float s0x, s0y, s1x, s1y, d;
        view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), 0, s0x, s0y, d);
        view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), 0, s1x, s1y, d);
        bool startLeft = side == CompassDirection::NE || side == CompassDirection::NW;
        bool firstIsLeft = s0x < s1x;
        int hStart = (firstIsLeft == startLeft) ? h0 : h1;
        int hEnd = (firstIsLeft == startLeft) ? h1 : h0;
        Animation *slope = hEnd > hStart ? o.slopeUp : o.slopeDown;
        if (slope)
          art = slope;
      }
    }
    // Standing on the ground as it is now (it sinks with a tank, follows
    // terraforming)
    if (!o.fence) {
      const MapTile *t = map.getTile(static_cast<int>(std::floor(x)),
                                     static_cast<int>(std::floor(y)));
      if (t) {
        float fx = x - std::floor(x), fy = y - std::floor(y);
        float top = t->cornerHeight[CORNER_X0Y0] * (1 - fx) + t->cornerHeight[CORNER_X1Y0] * fx;
        float bottom = t->cornerHeight[CORNER_X0Y1] * (1 - fx) + t->cornerHeight[CORNER_X1Y1] * fx;
        z = top * (1 - fy) + bottom * fy;
      }
    }
    float sx, sy, depth;
    if(inTank && this->tankHeight)z=this->tankHeight(o,z);
    view.worldToScreenF(x, y, z, sx, sy, depth);
    // Under a walkway deck: drawn before it (a deck sorts half a tile on)
    if (under && under(x, y))
      depth -= 1.0f;
    static const SDL_Color red = Animation::kRefused, yellow = Animation::kPointedAt;
    const SDL_Color *mark = this->lit(static_cast<int>(&o - this->list.data())) ? &red
                            : this->isHovered(o)                                 ? &yellow
                                                                                 : nullptr;
    // (dead, its idledead; in use, its used. measured 12-27, the Lab's Play
    // original: kelp on dry land lies flat and brown; ours marked it dead
    // and drew it alive, the dead look only drawn in a tank)
    if (Animation *look = displayArt(o); look != o.art)
      art = look;
    if (o.half && o.fill > 12)
      art = o.half;
    // A big one (more than a tile across): drawn in strips a quarter tile
    // wide, each sorted at the front of its footprint in that strip, so a
    // fence or animal behind part of it goes behind that part and one in
    // front goes in front (sorted as a whole at its middle, the fence along
    // its back went through it)
    std::pair<int, int> fp = o.fence ? std::pair<int, int>{0, 0} : this->footprintOf(o);
    // The selected building (its Building Information open): the selection
    // arrow over it
    if (!o.fence && o.id == this->selected && this->selectArrow && art) {
      float ax = sx, ay = sy;
      Animation *arrow = this->selectArrow.over(art, side, animationFrame(o, art), fp, ax, ay);
      drawn.push_back({depth + 1000.0f, ax, ay, &o, arrow, CompassDirection::N, nullptr, -1});
    }
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(fp.first, fp.second);
    if (fp.first > 2 || fp.second > 2) {
      float hx = fp.first / 4.0f, hy = fp.second / 4.0f;
      float cxs[4], cds[4];
      const float px[4] = {x - hx, x + hx, x + hx, x - hx}, py[4] = {y - hy, y - hy, y + hy, y + hy};
      for (int k = 0; k < 4; k++) {
        float csy;
        view.worldToScreenF(px[k], py[k], z, cxs[k], csy, cds[k]);
      }
      int L = 0, R = 0, F = 0;
      for (int k = 1; k < 4; k++) {
        if (cxs[k] < cxs[L]) L = k;
        if (cxs[k] > cxs[R]) R = k;
        if (cds[k] > cds[F]) F = k;
      }
      // The footprint's front edge, seen from above: the most forward depth
      // at a screen x
      auto front = [&](float at) {
        if (at <= cxs[F]) {
          float w = cxs[F] - cxs[L];
          return w > 0.001f ? cds[L] + (at - cxs[L]) / w * (cds[F] - cds[L]) : cds[F];
        }
        float w = cxs[R] - cxs[F];
        return w > 0.001f ? cds[R] + (cxs[R] - at) / w * (cds[F] - cds[R]) : cds[F];
      };
      float step = std::max(4.0f, view.getTileWidth() / 4.0f);
      int strips = std::max(1, static_cast<int>(std::ceil((cxs[R] - cxs[L]) / step)));
      for (int k = 0; k < strips; k++) {
        float xa = cxs[L] + k * step, xb = std::min(cxs[R], xa + step);
        // (at its middle, as a fence piece's halves are: one along its front
        // goes in front of it all)
        float d = front((xa + xb) * 0.5f) - 0.02f;
        if (under && under(x, y))
          d -= 1.0f;
        Drawn strip{d, sx, sy, &o, art, side, mark, animationFrame(o, art)};
        strip.clip = true;
        // (the first and last reach out to the art's edges: eaves)
        strip.clipX0 = k == 0 ? -1e9f : xa;
        strip.clipX1 = k == strips - 1 ? 1e9f : xb;
        strip.onGround = !o.fence && !inTank && !(under && under(x, y));
        strip.gx = x, strip.gy = y, strip.gz = z, strip.reach = std::max(hx, hy);
        if (o.bg) {
          Drawn back = strip;
          back.art = o.bg;
          back.frame = animationFrame(o, o.bg);
          back.depth -= 0.001f;
          drawn.push_back(back);
        }
        drawn.push_back(strip);
      }
      continue;
    }
    if (o.bg)
      drawn.push_back({depth - 0.01f, sx, sy, &o, o.bg, side, mark, animationFrame(o, o.bg)});
    // (rubble just made: its explode, frame by frame from the first)
    if (o.exploding >= 0 && o.explodeArt && o.explodeArt->frameTimeMs() > 0) {
      int f = static_cast<int>(o.exploding * 1000.0f / o.explodeArt->frameTimeMs());
      drawn.push_back({depth, sx, sy, &o, o.explodeArt, side, mark,
                       std::min(f, std::max(0, o.explodeArt->frameCount() - 1))});
      continue;
    }
    drawn.push_back({depth, sx, sy, &o, art, side, mark, animationFrame(o, art)});
    drawn.back().onGround = !o.fence && !inTank && !(under && under(x, y));
    drawn.back().gx = x, drawn.back().gy = y, drawn.back().gz = z;
  }
  for (const Fences::Drawable &f : fences)
    drawn.push_back({f.depth, f.sx, f.sy, nullptr, f.art, f.side,
                     f.tinted ? &f.tint : nullptr, f.frame, f.custom ? &f.custom : nullptr,
                     f.clip, f.clipX0, f.clipX1, f.clipY1, f.seamless, f.onGround, f.gx, f.gy, f.gz, 0.0f, f.split,
                     f.own, f.ownAt});
  // Do not sort or submit art that cannot touch the view. In particular,
  // off-screen fence halves used to change SDL's clip for every map edge,
  // flushing the renderer even though no pixels from those pieces were visible.
  // Keep custom passes unless their explicit clip is off-screen, and keep
  // unknown art bounds conservatively.
  // Use the art's full canvas, including tall/airborne frames and mirrored anchors.
  if (cullWorldSprites) {
    SDL_Rect viewport;
    SDL_GetRenderViewport(renderer, &viewport);
    const float width = static_cast<float>(viewport.w);
    const float height = static_cast<float>(viewport.h);
    constexpr float margin = 2.0f; // outward rounding at fractional zoom/odd view sizes
    drawn.erase(std::remove_if(drawn.begin(), drawn.end(), [&](const Drawn &d) {
      // A custom tank pass is still bounded by its strip's scissor. Skip an
      // entirely off-screen strip before invoking its water, contents and ground passes.
      if (d.clip && (d.clipX1 < -margin || d.clipX0 > width + margin || d.clipY1 < -margin))
        return true;
      if (d.custom || !d.art) return false;
      // An anchor inside the view can be kept without querying its canvas.
      if (d.sx >= -margin && d.sx <= width + margin && d.sy >= -margin && d.sy <= height + margin)
        return false;
      float left, top, right, bottom;
      if (!d.art->anchoredBounds(d.sx, d.sy, d.side, left, top, right, bottom)) return false;
      return right < -margin || left > width + margin || bottom < -margin || top > height + margin;
    }), drawn.end());
  }
  // Behind higher ground: the original draws the ground among the things on it,
  // each tile after what stands behind it (zoo.exe 0x4342ac: its order list's
  // tiles, -2, and the things on them, -3), so a tile standing higher than
  // the ground a thing is on hides it from that tile's top edge down.
  // measured 2026-12-27, the Lab's Play original: the jumping fountains sunk a
  // step into a freeform zoo's entrance, their stone sides out of sight. Here
  // the ground's drawn first, all of it, so the thing's cut along those edges
  // instead, in narrow strips
  // (ours: the highest ground within nine tiles of each, made once a change
  // of the map, so nothing's looked for where the ground is level)
  constexpr int kNear = 9;
  const int mapW = map.getWidth(), mapH = map.getHeight();
  if (this->nearHighestOf != &map || this->nearHighestGeneration != map.getGeneration()) {
    this->nearHighestOf = &map;
    this->nearHighestGeneration = map.getGeneration();
    std::vector<int> row(static_cast<size_t>(mapW) * mapH), &all = this->nearHighest;
    all.assign(row.size(), -1000000);
    auto spread = [](const std::vector<int> &from, std::vector<int> &to, int lines, int length, int line, int step) {
      for (int l = 0; l < lines; l++)
        for (int i = 0; i < length; i++) {
          int best = -1000000;
          for (int j = std::max(0, i - kNear); j <= std::min(length - 1, i + kNear); j++)
            best = std::max(best, from[static_cast<size_t>(l) * line + static_cast<size_t>(j) * step]);
          to[static_cast<size_t>(l) * line + static_cast<size_t>(i) * step] = best;
        }
    };
    for (int y = 0; y < mapH; y++)
      for (int x = 0; x < mapW; x++)
        if (const MapTile *t = map.getTile(x, y))
          all[static_cast<size_t>(y) * mapW + x] = *std::max_element(t->cornerHeight, t->cornerHeight + 4);
    spread(all, row, mapH, mapW, mapW, 1);
    spread(row, all, mapW, mapH, 1, mapW);
  }
  std::vector<Drawn> cut;
  // The higher tiles near it: each corner's place on the screen, where it
  // would be at the thing's own height, and its back corner (kept for the
  // next: one cut against a fence comes in columns, one after another)
  struct Higher { SDL_FPoint at[4]; float level[4]; float backX, backDepth; };
  std::vector<Higher> higher;
  std::array<float, 6> higherOf{};
  bool higherMade = false;
  for (Drawn &d : drawn) {
    if (!d.onGround || !d.art || d.custom)
      continue;
    const int cx = static_cast<int>(std::floor(d.gx)), cy = static_cast<int>(std::floor(d.gy));
    if (cx < 0 || cy < 0 || cx >= mapW || cy >= mapH)
      continue;
    const float highest = static_cast<float>(this->nearHighest[static_cast<size_t>(cy) * mapW + cx]);
    if (highest <= d.gz + 0.01f)
      continue;
    float L, T, R, B;
    if (!d.art->anchoredBounds(d.sx, d.sy, d.side, L, T, R, B))
      continue;
    if (d.clip) {
      L = std::max(L, d.clipX0);
      R = std::min(R, d.clipX1);
    }
    if (L >= R)
      continue;
    const float unitPx = view.getHeightUnitPixels(), half = view.getTileWidth() * 0.5f;
    const float rise = highest - d.gz + std::max(0.0f, B - d.sy) / unitPx;
    const int reach = std::min(kNear, static_cast<int>(std::ceil(rise + d.reach)) + 1);
    static const int dx[4] = {0, 1, 1, 0}, dy[4] = {0, 0, 1, 1};
    static const int corner[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X1Y1, CORNER_X0Y1};
    const std::array<float, 6> of = {d.gx, d.gy, d.gz, d.sx, d.sy, static_cast<float>(reach)};
    const bool again = higherMade && of == higherOf;
    if (!again)
      higher.clear();
    higherOf = of;
    higherMade = true;
    for (int ty = cy - reach; !again && ty <= cy + reach; ty++)
      for (int tx = cx - reach; tx <= cx + reach; tx++) {
        const MapTile *t = map.getTile(tx, ty);
        if (!t || static_cast<float>(*std::max_element(t->cornerHeight, t->cornerHeight + 4)) <= d.gz + 0.01f)
          continue;
        Higher q;
        q.backDepth = 1e9f;
        for (int k = 0; k < 4; k++) {
          const float h = static_cast<float>(t->cornerHeight[corner[k]]);
          float depth;
          view.worldToScreenF(static_cast<float>(tx + dx[k]), static_cast<float>(ty + dy[k]), h, q.at[k].x, q.at[k].y, depth);
          q.level[k] = q.at[k].y + (h - d.gz) * unitPx;
          if (depth < q.backDepth)
            q.backDepth = depth, q.backX = q.at[k].x;
        }
        higher.push_back(q);
      }
    if (higher.empty())
      continue;
    // (a strip of a big one is sorted by the depth at its middle, a quarter
    // tile wide; the first and last reach further out)
    const float quarter = std::max(4.0f, view.getTileWidth() / 4.0f);
    float middle = d.ownAt;
    const float order = d.split ? d.own : d.depth;
    if (d.clip && !d.split)
      middle = d.clipX1 - d.clipX0 <= quarter * 1.25f ? (d.clipX0 + d.clipX1) * 0.5f
               : d.clipX1 < d.sx                      ? d.clipX1 - quarter * 0.5f
                                                      : d.clipX0 + quarter * 0.5f;
    // (the highest of those in front of it over a column: 1e9 for none)
    auto topAt = [&](float x) {
      float best = 1e9f;
      for (const Higher &q : higher) {
        if (std::fabs(x - q.backX) >= half)
          continue;
        const float at = d.clip && std::fabs(middle) < 1e8f ? std::min(half, std::fabs(middle - q.backX))
                                                            : std::fabs(x - q.backX);
        if (q.backDepth + at / half < order)
          continue;
        for (int k = 0; k < 4; k++) {
          const int j = (k + 1) & 3;
          const float x0 = q.at[k].x, x1 = q.at[j].x;
          if (x < std::min(x0, x1) || x > std::max(x0, x1) || std::fabs(x1 - x0) < 0.01f)
            continue;
          const float s = (x - x0) / (x1 - x0), y = q.at[k].y + (q.at[j].y - q.at[k].y) * s;
          if (y < q.level[k] + (q.level[j] - q.level[k]) * s - 0.5f)
            best = std::min(best, y);
        }
      }
      return best;
    };
    // (strips two pixels wide, as the tiles' edges step; ones cut alike joined)
    const size_t first = cut.size();
    bool any = false;
    for (float x = std::floor(L); x < R; x += 2.0f) {
      float y = std::min(d.clipY1, topAt(x + 1.0f));
      if (y >= B)
        y = 1e9f;
      else
        any = true;
      if (cut.size() > first && cut.back().clipY1 == y) {
        cut.back().clipX1 = std::min(x + 2.0f, d.clip ? d.clipX1 : 1e9f);
        continue;
      }
      Drawn strip = d;
      strip.clip = true;
      strip.clipX0 = d.clip ? std::max(x, d.clipX0) : x;
      strip.clipX1 = std::min(x + 2.0f, d.clip ? d.clipX1 : 1e9f);
      strip.clipY1 = y;
      cut.push_back(strip);
    }
    if (!any) {
      cut.resize(first);
      continue;
    }
    d.art = nullptr; // (its strips instead)
  }
  if (!cut.empty()) {
    drawn.erase(std::remove_if(drawn.begin(), drawn.end(), [](const Drawn &d) { return !d.art && !d.custom; }), drawn.end());
    cut.erase(std::remove_if(cut.begin(), cut.end(), [](const Drawn &d) { return d.clipY1 < -2.0f; }), cut.end());
    drawn.insert(drawn.end(), cut.begin(), cut.end());
  }
  std::stable_sort(drawn.begin(), drawn.end(),
                   [](const Drawn &a, const Drawn &b) {
                     // (two put against one fence piece: the nearer over the other)
                     if (a.depth != b.depth)
                       return a.depth < b.depth;
                     return (a.split ? a.own : a.depth) < (b.split ? b.own : b.depth);
                   });

  // Clip rects set in the screen's own pixels (at scale 1), each edge
  // rounded once: set in logical pixels, SDL floors each strip's left edge
  // and width apart - at most zooms a column fell between two strips (the
  // ground showing through as a line), and rounding out by hand drew a
  // column twice (see-through water darker there)
  float sxScale = 1, syScale = 1;
  SDL_GetRenderScale(renderer, &sxScale, &syScale);
  SDL_SetRenderScale(renderer, 1.0f, 1.0f);
  SDL_Rect oldClip;
  SDL_GetRenderClipRect(renderer, &oldClip);
  SDL_SetRenderScale(renderer, sxScale, syScale);
  bool hadClip = SDL_RenderClipEnabled(renderer);
  if (profiling) FrameProfile::record("sprite preparation", elapsed(setupStart));
  auto setDeviceClip = [&](const SDL_Rect *r) {
    const Uint64 start = profiling ? SDL_GetPerformanceCounter() : 0;
    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
    SDL_SetRenderClipRect(renderer, r);
    SDL_SetRenderScale(renderer, sxScale, syScale);
    if (profiling) clipMs += elapsed(start);
  };
  for (size_t i = 0; i < drawn.size(); i++) {
    const Drawn &d = drawn[i];
    // A run of a tank wall's pieces, one after another in the order: drawn
    // as one picture (Fences.hpp drawLayered)
    if (d.seamless && !d.clip && !d.custom && d.art) {
      size_t j = i;
      while (j < drawn.size() && drawn[j].seamless && !drawn[j].clip && !drawn[j].custom && drawn[j].art)
        j++;
      const Uint64 start = profiling ? SDL_GetPerformanceCounter() : 0;
      drawLayered(renderer, [&] {
        for (size_t k = i; k < j; k++)
          drawn[k].art->drawAnchored(renderer, drawn[k].sx, drawn[k].sy, drawn[k].side, drawn[k].tint, drawn[k].frame);
      });
      if (profiling) spriteMs += elapsed(start);
      i = j - 1;
      continue;
    }
    if (d.clip) {
      // (the strip's columns, the whole height; within any clip there was)
      int x0 = d.clipX0 < -1e8f ? -1000000 : static_cast<int>(std::lround(d.clipX0 * sxScale));
      int x1 = d.clipX1 > 1e8f ? 1000000 : static_cast<int>(std::lround(d.clipX1 * sxScale));
      int y1 = d.clipY1 > 1e8f ? 1000000 : static_cast<int>(std::lround(d.clipY1 * syScale));
      SDL_Rect r = {x0, -1000000, x1 - x0, y1 + 1000000};
      if (r.w <= 0)
        continue;
      if (hadClip) {
        SDL_Rect both;
        if (!SDL_GetRectIntersection(&r, &oldClip, &both))
          continue;
        r = both;
      }
      setDeviceClip(&r);
    }
    const Uint64 start = profiling ? SDL_GetPerformanceCounter() : 0;
    if (d.custom)
      (*d.custom)(renderer);
    else if (d.art)
      d.art->drawAnchored(renderer, d.sx, d.sy, d.side, d.tint, d.frame);
    if (profiling) (d.custom ? customMs : spriteMs) += elapsed(start);
    if (d.clip)
      setDeviceClip(hadClip ? &oldClip : nullptr);
  }
  if (profiling) {
    FrameProfile::record("tank composite", customMs);
    FrameProfile::record("sprite submission", spriteMs);
    FrameProfile::record("sprite clip changes", clipMs);
  }
}
