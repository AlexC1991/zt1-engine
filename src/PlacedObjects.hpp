#ifndef PLACED_OBJECTS_HPP
#define PLACED_OBJECTS_HPP

#include <functional>
#include <map>
#include <algorithm>
#include <string>
#include <random>
#include <unordered_map>
#include <vector>

#include <SDL3/SDL.h>

#include "Fences.hpp"
#include "SelectArrow.hpp"

class Animation;
class ResourceManager;
class WorldMap;
class WorldRenderer;
class ZooReader;

// ============================================================================
// PLACED OBJECTS: what stands on the map - the entrance, fences, rocks,
// trees, buildings - as the map file places them
// ============================================================================
// Every object in the map file has a class, subclass and type (e.g.
// fences/zoowall/f, objects/other/srock1, building/building/fgate), a
// position in 64ths of a tile, a height in 16ths of a height unit and a
// facing (0 N, 2 E, 4 S, 6 W: the world's -y, +x, +y, -x).
//
// Fences stand on tile edges: the facing says which side of their tile
// (a fence at y = 2879 facing 4 is the south edge of tile row 44; at
// x = 1152 facing 6 the west edge of column 18). Their art is
// fences/<subclass>/<type>/idle, one frame per screen side of the tile
// (NE, SE, SW, NW), and idle30p / idle30n where the edge slopes.
// Everything else is objects/<type>/idle, one frame per facing as seen.
// Paths are drawn with the terrain; ambient animals (birds) aren't drawn
// yet.
// ============================================================================
class PlacedObjects {
  friend class SaveGame; // (saving and loading a game)
public:
  struct Object {
    std::string className, subClass, typeName, name;
    // Its file's extension: .ai, or a downloaded entity's .ucs (.uca, .ucb:
    // an old fan download made with APE)
    std::string ext = ".ai";
    float x = 0, y = 0; // tiles
    float z = 0;        // height units
    int facing = 0;     // 0-7, 0 = north (-y), clockwise
    bool fence = false;
    bool bought = false; // put down in this game (not the map's)
    // A building bought: its name ("Snack Machine 1"), price (stands),
    // takings and upkeep so far, what it sold, the month it opened
    int id = 0;
    std::string label;
    float price = -1;
    double income = 0, upkeep = 0;
    std::map<std::string, int> sold;
    int openedMonth = 0;
    // When it opened, in days since January 1 of year 1 (2001), fractional:
    // the original's opening time (ZTBuilding +0x180, a FILETIME set when
    // it's placed; before 2001 negative); kUnknownDay not known (a save
    // from before it was kept)
    static constexpr double kUnknownDay = -1e300;
    double openedDay = kUnknownDay;
    // Visitors (guests who went in): this month, last month, all told
    int visitorsNow = 0, visitorsLast = 0, visitorsTotal = 0;
    // Its colours (cIsColorReplaced buildings): the palette picked for
    // each part ([colorrep] replace=), -1 its defaultpal
    std::vector<int> colours;
    Animation *art = nullptr;
    Animation *slopeUp = nullptr, *slopeDown = nullptr; // fences
    // Stands (drink, hot dog, ice cream): the body behind the counter
    // (objects/<type>/bg), idle drawn over it; "used" in place of idle while
    // a guest is at it (set by the guests each tick)
    Animation *bg = nullptr, *used = nullptr;
    // A thing that stands half in the water and half out (a show tank's toys:
    // orcaball, otthoop, iceberg). Its [Animations] underidle is the part under
    // the surface and idle the part on it (cHasUnderwaterSection, with
    // cUnderwater and cSurface both set); the two are drawn either side of the
    // water's own pass, as a marine animal's under and surface layers are.
    // Without it, only idle was ever drawn - the toy sat on the surface and its
    // underidle, which is most of a ball or an iceberg, was never shown.
    bool onWater = false; // derived from cSurface; its upper art sorts with platforms and walls
    Animation *underIdle = nullptr;
    bool underwaterSection = false;
    bool inUse = false;
    // Simulation time, shared by every render strip of this object. Pausing
    // the zoo freezes shopkeepers, smoke, rides and customer-use sequences.
    double animTime = 0, useTime = 0;
    bool wasInUse = false;
    // A click opens its Building Information (its file's cSelectable)
    bool selectable = false;
    // The bulldozer may take it (its file's cDeletable): the entrance, docks,
    // street lamps and so on stay
    bool deletable = true;
    // Decorative eruptions use their definition's timed use cycle, without guests.
    bool randomUse = false, randomActive = false, randomStarted = false;
    float minUsePeriod = 20, maxUsePeriod = 60;
    int useAnimCount = 1;
    double randomWait = 0, randomTime = 0;
    bool showHidden = false; // A trick animation carries this object while it is used.
    // Trash cans: the rubbish in it (a guest's piece +1, taken while 24 or
    // less: 25 at most, cCapacity isn't used - zoo.exe 0x42d181), shown
    // half full over 12 (its "full" art never shows in the original:
    // 0x412513); emptied by maintenance workers
    int fill = 0;
    bool trashCan = false; // Rebuilt from the definition; not saved separately.
    Animation *half = nullptr;
    // A bought building's cNameID, and an animal house's program (an index
    // into its collection, cheapest first: zoo.exe inst+0x188)
    int nameId = 0, program = 0;
    // Rubble just made: its explode played once (seconds in; -1 done)
    Animation *explodeArt = nullptr;
    float exploding = -1;
    // Rubble: the ids of every piece the same thing left (ZTRubble +0x158,
    // filled by 0x612820 as each piece is made; this one too), and that
    // thing's type (its cNameID, +0x15c) - toRubble 0x611bd6 and
    // objectToRubble 0x47c2ac
    std::vector<int> rubbleGroup;
    int rubbleOf = 0;
    // Its dead look (zoo.exe showDead 0x44a6ae: its kind's [Animations]
    // idledead, the object's +0x11 set; 0x410540 idle again and +0x11
    // cleared), while World::objectShowsDead (0x41038b) holds. Not saved:
    // the original works it out again as a zoo loads
    Animation *deadArt = nullptr;
    bool dead = false, deadChecked = false;
    // Its kind's rules for it (sceneryTypeLoad 0x4ba5b0, each "== 1"):
    // cDeadOnLand +0x136, cDeadOnFlatWater +0x137, cDeadUnderwater +0x138,
    // cSurface +0x131; cHeight +0x64 (default 0)
    bool deadOnLand = false, deadOnFlatWater = false, deadUnderwater = false, deadSurface = false;
    int height = 0;
    // Its kind's [Member] lists "structures" (Hide Buildings takes it)
    bool structure = false;
  };
  // Its [Animations] explode played once, from its first frame (rubble
  // made by a rampage); then it lies there as it is
  void explode(Object &o);
  // Time on (game seconds): explosions played out
  void tick(float seconds);
  static int animationFrame(const Object &o, const Animation *art);
  static Animation *displayArt(const Object &o) {
    if (o.dead && o.deadArt)
      return o.deadArt; // (showDead 0x44a6ae: idledead in place of idle)
    return (o.inUse || o.randomActive) && o.used ? o.used : o.art;
  }

  // The HUD's Hide Foliage / Hide Buildings toggles: not drawn, not
  // picked (the zoo's entrance stays, as the original)
  bool hideFoliage = false, hideBuildings = false;
  bool hiddenNow(const Object &o) const {
    if(o.showHidden)return true;
    if (this->hideFoliage && o.subClass == "foliage")
      return true;
    // (zoo.exe ZTBuilding::draw 0x433aaf, the world's +0x3e bit 1: only a
    // building whose kind's [Member] lists "structures" - the zoo's
    // entrance, animal shelters and the like stay. ours: the one the zoo
    // view holds, +0x36c's first, isn't kept drawn)
    return this->hideBuildings && o.subClass == "building" && o.structure;
  }

  ~PlacedObjects();
  void load(const ZooReader &reader, ResourceManager *rm);
  void clear();
  // Draws every object over the terrain, back to front
  // 'under': whether a world point is under something raised (a walkway
  // deck): what stands there draws first, beneath it
  // The building whose information window is open: the selection arrow
  // over it (ui/select/selsmall, as over a selected animal or gate)
  int selected = -1;
  SelectArrow selectArrow;
  void draw(SDL_Renderer *renderer, const WorldRenderer &view,
            const WorldMap &map,
            const std::vector<Fences::Drawable> &fences = {},
            const std::function<bool(float x, float y)> &under = nullptr);
  // The tank a spot is in (-1: none): what's in a tank is drawn with it
  // (drawInTank), under its water and behind its front walls, not here
  std::function<int(float x, float y)> tankAt;
  std::function<float(const Object &,float ground)> tankHeight; // same height for drawing and picking
  // Whether a type is one of the entrance's pieces (Fences::isZooGate): placed,
  // it's a "building", as the map files have them
  std::function<bool(const std::string &type)> isEntrance;
  // A tank's objects, back to front: those under the water (surface false)
  // or those on it (true, at the water's level)
  void drawInTank(SDL_Renderer *renderer, const WorldRenderer &view, const WorldMap &map, int tank, bool surface,
                  float level, const std::function<bool(const std::string &)> &onSurface);

  const std::vector<Object> &objects() const { return this->list; }
  // The bulldozer: the scenery under window-logical pixels (in front
  // first), drawn red; taken away
  // (its depth, to tell which of two things is in front)
  int pick(float px, float py, const WorldRenderer &view, const WorldMap &map, float *depthOut = nullptr) const;
  // What pointing at it says: its own name, else its type's (zoo.exe
  // 0x4fb45d shows the unit's +0x108)
  std::string nameOf(const Object &o) const;
  int highlight = -1;
  // The building the pointer's on (its id; -1 none): yellow, as an animal or
  // a guest. measured 12-27, the Lab's Play original: a hot dog stand, a
  // restroom, a tree swing light up; a bench, a trash can, a fence don't -
  // what a click opens (cSelectable)
  int hovered = -1;
  bool isHovered(const Object &o) const { return this->hovered >= 0 && !o.fence && o.id == this->hovered; }
  // (the bulldozer's drag: these lit red too)
  std::vector<int> highlights;
  bool lit(int index) const {
    return index == this->highlight || std::find(this->highlights.begin(), this->highlights.end(), index) != this->highlights.end();
  }
  void remove(int index);
  // One taken away put back as it was (Undo)
  void restore(const Object &o) { this->list.push_back(o); }
  // A bought object put down (its catalogue file: scenery/<subclass>/<type>.ai)
  // at a point, facing 0 N, 2 E, 4 S, 6 W; false when it has no art
  bool add(const std::string &file, float x, float y, int facing);
  // The zoo's date now, in days since January 1 of year 1 (ZooSim::today),
  // kept up by the game loop: what a new object's openedDay is set to
  double today = 0;
  // The last one put down (to name it and so on)
  Object *last() { return this->list.empty() ? nullptr : &this->list.back(); }
  Object *byId(int id) {
    for (Object &o : this->list)
      if (o.id == id)
        return &o;
    return nullptr;
  }
  int indexOf(int id) const {
    for (size_t i = 0; i < this->list.size(); i++)
      if (this->list[i].id == id)
        return static_cast<int>(i);
    return -1;
  }
  std::vector<Object> &all() { return this->list; }
  // The art an object of a catalogue file stands as
  Animation *artOfFile(const std::string &file);
  // A building's colour parts (its .ai [colorrep]: replace= cr_partN from
  // building.ai, title=, defaultpal=; [cr_color] fullpal, ncolors): each
  // part's 16- or 8-colour palettes and their swatches. Null: it can't be
  // painted.
  struct ColourPart {
    int title = 0;
    int fallback = 0;           // its defaultpal's place in the list
    int size = 16;              // colours it replaces
    std::vector<std::string> pals;
    std::vector<SDL_Color> swatches;
  };
  struct Colouring {
    std::string fullPal;
    int fixed = 232;            // the full palette's own colours (the parts follow)
    std::vector<ColourPart> parts;
  };
  const Colouring *colouringOf(const std::string &file);
  // A part's colour picked (-1 its default): the building drawn in it
  void setColour(Object &o, int part, int choice);
  // The palette a part shows (its pick, else its default)
  int colourOf(const Object &o, int part);
  // Its catalogue file (scenery/<subclass>/<type>.ai)
  static std::string fileOf(const Object &o) { return "scenery/" + o.subClass + "/" + o.typeName + o.ext; }
  // ours: the type's file where fileOf's isn't one - the zoo's entrance is
  // saved as building/fgate, its file scenery/other/fgate.ai (zoo.exe finds a
  // type by its name, not a path). Read for its footprint, a 6 x 2 one: as
  // one tile, a stand and a restroom were placed over the gate, and the
  // original left both out when it loaded the zoo (Lab Play original, 11-22)
  static std::string typeFile(ResourceManager *rm, const std::string &file);
  void resolveExt(Object &o) const;

private:
  int nextId = 1;
  std::mt19937 randomUseRng{2001};
  std::map<std::string, int> counts; // per type: how many were ever bought
  std::vector<Object> list;
  ResourceManager *rm = nullptr;
  // Art shared by objects of a type (owned here)
  std::unordered_map<std::string, Animation *> art;
  Animation *artFor(const std::string &path);
  std::map<std::string, Colouring *> colourings; // per file (null: none)
  // Footprints (cFootprintX / Y, half-tiles) by file
  std::map<std::string, std::pair<int, int>> footprints;
  // (draw: the highest ground near each tile)
  std::vector<int> nearHighest;
  const WorldMap *nearHighestOf = nullptr;
  uint32_t nearHighestGeneration = 0;
public:
  std::pair<int, int> footprintOf(const Object &o);

private:
  // (each colour scheme's art, by file and picks)
  std::unordered_map<std::string, Animation *> paintedArt;
  Animation *paintedArtOf(const Object &o, const std::string &layer = "idle");
public:
  // An object's other layers (bg, used) as its colours make them
  void loadLayers(Object &o);
private:
};

#endif // PLACED_OBJECTS_HPP
