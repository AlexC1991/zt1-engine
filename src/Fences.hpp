#ifndef FENCES_HPP
#define FENCES_HPP

#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "CompassDirection.hpp"
#include "SelectArrow.hpp"

class Animation;
class ResourceManager;
class WorldMap;
class WorldRenderer;
class ZooReader;

// ============================================================================
// FENCES AND EXHIBITS
// ============================================================================
// Measured against the original:
// - Fences stand on tile edges. Dragging with a fence picked lays one along
//   the grid lines the cursor passes (a staircase where it runs across
//   them); each piece costs the fence's price, charged when the button is
//   let go.
// - A loop of fence that shuts off ground from the zoo makes an exhibit: a
//   "New Exhibit Name:" box (ui/newname.lyt) offers "Exhibit N" ("Tank N"
//   for tank walls; N counts every exhibit made), and on OK a gate (the
//   fence's g subtype, the same price) goes into the loop where it was
//   started. The Exhibit/Show List (ui/mulhab.lyt, the HUD's exhibit
//   button) lists them; one shows when it was constructed, its upkeep and
//   whether staff are assigned.
// - Tank walls (fences with [TankFence]: Marine Mania) make a tank: the
//   ground inside sinks 4 height units (tanks.cfg initialSink), the floor
//   becomes sand (tankTerrain) and the walls run from the floor to one unit
//   above the ground (initialHeight 5), built of stacked pieces (bottom,
//   middle, top; left/right ends and single columns differ), and it fills
//   with salt water. Bulldozing a piece asks first ("Deleting this wall
//   piece will drain the tank ..."), then drains it: the water and the tall
//   walls go, the hole stays.
// ============================================================================
// A kind of fence or tank wall: the original's ZTFenceType and ZTTankWallType
// (their class names 'fences' 0x401f9e and 'tankwall' 0x402106, isKindOf by
// name 0x4aa7e4; a piece made by create, slot 0x5c: 0x5b3a55, 0x45cd6b)
struct FenceType {
  std::string key;  // registry key and the map's subclass: chainlnk, atltank
  // the original's registry key where it isn't the file's name: saved zoos
  // name fences/tankwall.ai tankwal1 (twall01.cfg)
  std::string savedKey;
  std::string file; // fences/chainlnk.ai
  std::string name;
  int cost = 0, gateCost = 0;
  int height = 0;
  bool tank = false;    // [TankFence]
  bool showFence = false; // cIsShowFence (Marine Mania show-tank walls).
  bool seeThrough = false; // cSeeThrough: a glass wall (the tank seen through it)
  bool noDrawWater = false; // cNoDrawWater (zoo.exe type +0x199): a solid wall, no glass on it
  // Its gate's own (g/Characteristics/Integers): cSeeThrough, cHeight - the
  // gates of see-through fences are solid (chain-link, glass: 0)
  bool gateSeeThrough = false;
  int gateHeight = 0;
  bool zooWall = false; // the zoo's own walls (not an exhibit's)
  // a [HabitatFence] or [TankFence] section (zoo.exe ZTFenceType +0x192):
  // it shuts ground off into an exhibit - the white picket, hedges, ropes
  // and low theme walls haven't one
  bool habitatFence = true;
  // [f|g][flat, rising, falling]
  Animation *art[2][3] = {{nullptr, nullptr, nullptr}, {nullptr, nullptr, nullptr}};
  // Its own g subtype (gate art): the white picket, hedges, the theme packs'
  // walls have none - the original has no "g" of them, and drops a saved one
  bool hasGate = true;
  // Tank pieces (f only): [left end, middle, right end, single column] x
  // [bottom, middle, top], and the low ones for a one-unit wall
  Animation *tankArt[4][3] = {};
  Animation *tankLow[4] = {};
  // A tank's gate: the platform keepers stand on, its ladder into the water
  Animation *platform = nullptr, *ladder = nullptr;
  Animation *portal = nullptr;
  std::string portalOpenSound, portalCloseSound;
  int portalOpenAtten = 0, portalCloseAtten = 0;
  Animation *ladderOut = nullptr; // (its ladrout beside ladrin: the .ai names only ladrin)
  // Wear (f/Characteristics: cLife, cDecayedLife, cDecayDelta; tank walls
  // cIndestructible): worn down to cDecayedLife it shows its "det" art, at
  // nothing its "broke" art; [flat, rising, falling]
  int life = 10, decayedLife = 5, decayDelta = 25;
  bool indestructible = false;
  // What keeps animals in (cStrength: an animal stronger than it gets
  // through; cIsJumpable, cIsClimbable, cIsElectrified)
  int strength = 200;
  bool jumpable = false, climbable = false, electrified = false;
  Animation *det[3] = {}, *broke[3] = {};
};

// Art drawn as one picture when the view is zoomed in: at its own size into a
// clear layer, enlarged once (pieces laid edge to edge - a tank's glass,
// walls and water sides - enlarged one by one left a line at every join)
void drawLayered(SDL_Renderer *renderer, const std::function<void()> &draw);

// The fences and the exhibits they shut off: the original's ZTHabitatMgr
// (made by createHabitatMgr 0x464925) and its habitats
class Fences {
  friend class DayNightLighting; // addition: reads the same native wall/platform geometry, never changes it.
  friend class SaveGame; // (saving and loading a game)
public:
  // An edge of the tile grid: along x at line y (horizontal) or along y at
  // line x (vertical)
  struct Edge {
    bool alongX = true;
    int x = 0, y = 0;
    bool operator<(const Edge &o) const {
      if (alongX != o.alongX)
        return alongX < o.alongX;
      if (y != o.y)
        return y < o.y;
      return x < o.x;
    }
    bool operator==(const Edge &o) const {
      return alongX == o.alongX && x == o.x && y == o.y;
    }
  };
  struct Piece {
    int type = -1;   // into types()
    bool gate = false;
    int facing = 4;  // 0 N, 2 E, 4 S, 6 W: the side of its owner tile
    int ownerX = 0, ownerY = 0;
    long order = 0;  // when it was placed (for the gate)
    int drag = 0;    // which drag laid it
    int tank = -1;   // the tank exhibit it walls, raised (-1: none)
    int tank2 = -1;  // a second tank, on its other side (a wall two share)
    float life = -1; // its wear left (cLife when new; -1: not set yet)
    // Its own decay time (zoo.exe 0x5b391c, ZTFence+0x168): the seconds a
    // point of its wear takes (0: not drawn yet)
    float period = 0;
    float open = 0;  // a gate: how far open (its art's frames, 0 shut)
    // Its own animation's clock, ms since it was put up (zoo.exe: each
    // piece's animation, entity +0x74, moved on by the game time its update
    // is given - 0x434b1d -> 0x434ad7 -> 0x434899; still while paused)
    double animMs = 0; // (a double: a float lost whole ms after hours of play)
  };
  // What the original saves for a piece's decay time, in seconds: its own,
  // or one not drawn yet the least there is
  float wearPeriod(const Piece &p) const { return p.period > 0 ? p.period : this->minDecayTime; }
  struct Exhibit {
    int id = 0;
    std::string name;
    std::set<std::pair<int, int>> tiles;
    bool tank = false;
    bool show = false; // Derived from its show-wall boundary, not its name.
    bool named = false;
    bool pocket = false; // shut off when the map was made: not an exhibit
    // The piece whose laying shut it off (zoo.exe 0x44ce67 -> 0x44e389): its
    // staff access check's walk starts there (ours: not saved; a loaded one
    // starts at its gate)
    Edge closing;
    bool closingSet = false;
    int constructedDay = 1, constructedMonth = 0, constructedYear = 1;
    // Tanks: the ground they sank from, and the water (0-1 full)
    int groundHeight = 0, floorHeight = 0;
    // Tanks: the ground as it was before it sank (each tile's corners,
    // height and terrain), put back when the tank goes
    // (Features::tankGroundBack)
    struct Ground {
      int32_t height = 0, corner[4] = {0, 0, 0, 0};
      uint8_t terrain = 0;
    };
    std::map<std::pair<int, int>, Ground> before;
    float water = 0;
    // Tanks: the walls' height over the floor in height units (tanks.cfg's
    // units are the tiles': tankEntryPoint 0x499cfa counts the walls x16
    // world units as FUN_0040f26c the tile's height - 16 px a step, seen
    // in the original's shots: a new tank's wall is 5 x 16 px), raised and
    // lowered on Tank Adjustment; salt or fresh water, and whether it is
    // filling (else draining)
    int wallSub = 0;
    float wallTop() const { return static_cast<float>(this->floorHeight + this->wallSub); }
    // The water's height as shown: it follows the walls and base up a
    // unit a second (down at once); unset until first drawn
    float level = -1e9f;
    bool salt = true;
    bool filling = true;
    // How clean its water is (tanks.cfg: initialWaterPurity 100, a point
    // lost every waterPurityDecayTime; murky under 60, very under 20)
    float purity = 100;
    // Waves on the surface (zoo.exe 0x496382: twaterwv / frshwav, one on a
    // random tile every 40000 / tiles ms while the water's clean, gone
    // after 4 s): where, which way, how old (ms); the countdown to the next
    struct Wave {
      int x, y, facing;
      float age;
    };
    std::vector<Wave> waves;
    float waveIn = 0;
    float purityClock = 0;
    // The game's ms toward the tank's next update (zoo.exe tankTick
    // 0x49625f: the water a height unit an update; Original::updateMs)
    float fillMs = 0;
    // DEV CONSOLE fake stats (no animals yet): how many animals it "has"
    // and what kind, for the staff to look after
    int testAnimals = 0;
    bool testDino = false, testCarnivore = false;
    // Its real animals (set each frame); with the fake ones, what the
    // staff look after
    int animals = 0;
    int dinosaurs = 0; // of them, dinosaurs (scientists' work, not keepers')
    // Whose work it is: dinosaurs there (or test ones) for a scientist, zoo
    // animals (or test ones) for a keeper
    bool forScientist() const { return !tank && (dinosaurs > 0 || (animals == 0 && testAnimals > 0 && testDino)); }
    bool forKeeper() const { return !tank && (animals > dinosaurs || (animals == 0 && testAnimals > 0 && !testDino)); }
    int animalCount() const { return testAnimals + animals; }
    // Its books (zoo.exe hab+0xfc..0x110, rolled over monthly at
    // 0x48430c): guests' donations, and upkeep (keepers' food piles at
    // their cPurchaseCost, vet visits at 20% of the animal's price): this
    // month, last month, all told
    double donationsNow = 0, donationsLast = 0, donationsTotal = 0;
    double upkeepNow = 0, upkeepLast = 0, upkeepTotal = 0;
    // Popularity (0x468732): guests' viewing time since it was built (game
    // seconds on the guests' clock; builtAt unset (NaN) until first seen -
    // before the clock's start for an exhibit loaded from an original zoo,
    // from its habitat +0x120 and +0x128)
    double viewed = 0, builtAt = std::numeric_limits<double>::quiet_NaN();
    bool builtKnown() const { return builtAt == builtAt; }
    // 0-100: 15 x the guests watching it at once, on average
    int popularity(double now) const {
      if (!builtKnown() || now - builtAt <= 0)
        return 0;
      return static_cast<int>(std::clamp(viewed / (now - builtAt) * 15.0, 0.0, 100.0));
    }
  };

  void loadTypes(ResourceManager *rm);
  // The map's fences (its fences/<key>/<f|g> objects)
  void load(const ZooReader &reader, WorldMap &map);
  void clear();

  const std::vector<FenceType> &types() const { return this->typeList; }
  int typeIndex(const std::string &key) const;
  const Piece *at(const Edge &e) const;
  const std::map<Edge, Piece> &pieces() const { return this->edges; }
  // The pieces standing behind another on the same edge (wallBehind): the
  // original keeps both as entities, so both count where it counts fences
  const std::map<Edge, Piece> &piecesBehind() const { return this->wallBehind; }
  // The sides of each tile a fence stands on, for the ground's blends
  // (WorldRenderer::setFencedSides)
  std::vector<uint8_t> fencedSides(int width, int height) const;

  // Where fence can go: inside the main zoo wall (the original: "Zoo
  // objects can only be placed inside the main zoo wall"), not on water.
  // Worked out from the map's zoo walls when it loads.
  bool insideZoo(int x, int y) const;
  // The entrance's pieces (buildings of [Member] zoogate: the gate, and the
  // posts or booths either side of it), where they stand, facing
  struct GateSpot {
    std::string type;
    float x = 0, y = 0; // tiles
    uint32_t facing = 0;
  };
  // The inside worked out again from the zoo walls as they are and these
  // entrance pieces (a map made in the Lab: its own wall and entrance)
  void findInside(const std::vector<GateSpot> &gates);
  // Whether a building type is one of the entrance's pieces
  bool isZooGate(const std::string &type) const;
  // Editing a map (the Lab's map editor): anywhere on the map counts as
  // inside - walls, entrances and scenery go anywhere; insideZoo is the
  // zoo's own inside again when it's off
  void setEditing(bool on) { this->editing = on; }
  bool isEditing() const { return this->editing; }
  // Laying fence: whether a piece can go on an edge, and putting it there
  bool canPlace(const Edge &e, const WorldMap &map) const;
  // Why a piece can or can't go somewhere: it can (drawn green), not there
  // at all: off the map, outside the zoo, on water (red), or something is
  // in the way: a fence already, a building (orange)
  enum class Fit { Ok, Outside, InTheWay };
  Fit fit(const Edge &e, const WorldMap &map) const;
  // The same for a tile (the one under the cursor); lakeOk: a lake tile
  // judged as land (the path tool's: zoo.exe placeObject 0x4d9088 lays a
  // path on a lake tile, painted dirt first)
  Fit tileFit(int x, int y, const WorldMap &map, bool lakeOk = false) const;
  // A piece that can't go because it's outside the main zoo wall (on land)
  bool outsideZooWall(const Edge &e, const WorldMap &map) const;
  void place(const Edge &e, int type, int drag, const WorldMap &map);
  // The tank a wall is drawn with: its own, or of two sharing it the one
  // it's the back wall of (from the other it's the front: one face)
  int drawnWith(const Edge &e, const Piece &p, const WorldMap &map, const WorldRenderer &view) const;
  // A tank's water level in subtiles (zoo.exe tank+0x188: what animals'
  // and objects' cDepth is measured against)
  int waterSubtiles(const Exhibit &ex) const;
  // The water's level over the floor in whole height units (the original's
  // tank +0x188: animals' cDepth, trick and scenery depths)
  // The panes of glass on each of a tank's walls (tankPieces), fewest and
  // most, for the checks
  std::pair<int, int> glassPanes(int tank, const WorldRenderer &view) const;
  int waterLevel(const Exhibit &ex) const { return this->waterSubtiles(ex) / 2; }
  // What a tank's animals may be drawn on: its NEAR glass walls at the water
  // level and at its floor, as world points (x, y, z). A tank is seen from
  // outside through the walls at its front (tankSide: the ones whose outside
  // faces down-left or down-right), so those are the edges its art must not
  // pass - not a silhouette of the whole water, which reaches down to the
  // floor's near edge and so lets a fish overhang the glass and land on the
  // ground in front of it. Which walls are near follows the view's rotation,
  // which is why one rotation looked right and the next did not.
  // Cleared when the tank has a side with no wall at all: then there is no
  // glass to clip to and its animals are drawn whole, as the original did.
  void tankNearGlass(const Exhibit &ex, const WorldMap &map, const WorldRenderer &view,
                     std::vector<std::array<float, 3>> &out) const;
  bool showPortal(const Edge &edge, int &show, int &home) const;
  const FenceType *portalType(const Edge &edge) const;
  // Its tile inside the gate (the ladder's and platform's); within r tiles
  // of its wall (0: one of the tile's own sides is the wall)
  bool byTankLadder(const Exhibit &ex, int x, int y) const;
  bool byTankWall(const Exhibit &ex, int x, int y, int r) const;
  // A piece a fence can be laid over, replacing it
  bool replaceable(const Piece &p, int type) const;
  // What laying a piece of this kind there costs (over the same kind not
  // yet worn: nothing)
  int layCost(const Edge &e, int type) const;
  // Taking a piece away (bulldozer); a tank it walled drains first
  // (wholeTank false: undo's - the piece alone, its tank drained and gone)
  void remove(const Edge &e, WorldMap &map, bool wholeTank = true);

  // After fence changes: ground newly shut off becomes an exhibit (returned,
  // waiting to be named); exhibits opened up are gone
  // A gate no exhibit is behind any more is a plain piece again (as the
  // original, when an exhibit is opened up)
  void dropOrphanGates();
  // Going out through an exhibit's gate, and each next one's: met before the zoo?
  bool leadsThrough(int from, int to) const;
  // Buy Habitat's gate button ("Click to manually choose where to place the
  // entrance along an exhibit."): a piece between an exhibit and the open
  // zoo becomes its gate (the old one a plain fence), free unless worn
  // (then the gate's price)
  bool canGate(const Edge &e) const;
  int gateCostOf(const Edge &e) const;
  void moveGate(const Edge &e);
  // Whether an animal inside an exhibit can get out over the piece on an
  // edge (zoo.exe 0x414a73): no piece, or a broken one; else not the zoo's
  // walls or a gate, not a live electric fence; a climber over a climbable
  // one, a jumper over a jumpable one, a stronger one through it (its
  // strength worn down a cDecayDelta for each life it has lost)
  bool passable(const Edge &e, bool climber, bool jumper, int bash, int crush) const;
  // A live electric fence on the edge (zoo.exe 0x4a44a0): an electrified
  // kind (cIsElectrified), not a gate, its wear still above cDecayedLife
  bool liveElectric(const Edge &e) const;
  bool broken(const Edge &e) const;
  // Gates open for approaching staff and close afterwards, using the
  // frame count and timing of their own artwork.
  void updateGates(float seconds, const std::function<bool(const Edge &)> &someoneNear);
  // (tests) a piece made another type, as new
  void setPieceType(const Edge &e, int type) {
    auto it = this->edges.find(e);
    if (it != this->edges.end() && type >= 0 && type < static_cast<int>(this->typeList.size())) {
      it->second.type = type;
      it->second.life = static_cast<float>(this->typeList[type].life);
    }
  }
  // Something standing across an edge (a building, rock or tree's
  // footprint): no fence there
  std::function<bool(const Edge &)> edgeBlocked;
  std::function<bool(int x,int y)> platformBlocked; // static obstruction on the outside approach
  std::function<bool(int x,int y)> nowhereToStand; // full, or water: a fence wears only beside a tile that isn't
  // The state of an exhibit's fence (zoo.exe 0x449920, the Exhibit/Show
  // List's icon): 2 a piece broken, 1 a piece worn to its cDecayedLife
  // (one that wears), else 0
  int condition(int exhibit) const;
  // Broken through (life 0): anything can pass it until it's repaired
  void breakPiece(const Edge &e);
  std::vector<int> updateExhibits(WorldMap &map, int day, int month, int year,
                                 bool loading = false);
  Exhibit *exhibit(int id);
  const Exhibit *exhibit(int id) const {
    return const_cast<Fences *>(this)->exhibit(id);
  }
  const std::vector<Exhibit> &exhibits() const { return this->exhibitList; }
  // Names a new exhibit and puts its gate in (the fence's g piece where its
  // staff access check's walk settles, accessWalk), which costs nothing
  void finishExhibit(int id, const std::string &name, WorldMap &map);
  // zoo.exe exhibitAccessCheck 0x44e4eb's walk round an exhibit's boundary
  // pairs (inside tile, outside tile) from the piece that shut it off: where
  // its gate goes and the code it ends with (0 accessible, 1 / 3 "The
  // entrance to %s is blocked...", 4 / 6 "%s is inaccessible to zoo staff.",
  // 5 and 7 nothing said); no gate when the walk can't go on
  struct Access {
    int code = 7;
    bool gate = false;
    Edge edge;
  };
  // gateCrossCheck 0x46676a for one pair: 0 crossable (cost: the step's),
  // else 1, 3 or 4; and the router's route from the zoo's entrance to an
  // outside tile
  using GateCross = std::function<int(int exhibit, int ix, int iy, int ox, int oy, int &cost)>;
  using GateRoute = std::function<bool(int exhibit, int ox, int oy)>;
  Access accessWalk(int id, const WorldMap &map, const GateCross &cross, const GateRoute &route) const;
  // (set by World: the staff's own tests; unset, plain ones - ours)
  GateCross gateCross;
  GateRoute gateRoute;
  int exhibitCount() const { return this->made; }
  // The number in a new exhibit's default name ("Exhibit 1"): the habitat
  // manager's counter (+0x68), handed out and then counted on (zoo.exe
  // 0x44e9f9, from habitatDefaultName 0x44df34). A zoo loaded: 1 (habitatMgrLoad
  // 0x4c7e6c), then each of its exhibits takes one as it is made again (the
  // habitat's constructor calls habitatDefaultName, 0x44ded0), so the
  // next is one more than it has - measured 12-27, the Lab's Play original, a
  // saved Free Admission with four: the counter 5, "Exhibit 5" and "Tank 5"
  // offered; ours offered "Exhibit 1", a name it had. A scenario's
  // resethabitats= sets 1 again
  int nextExhibitNumber() { return this->nameCounter++; }
  void countLoadedNames() {
    this->nameCounter = 1;
    for (const Exhibit &ex : this->exhibitList)
      this->nameCounter += ex.pocket ? 0 : 1;
  }
  void resetExhibitNumber() { this->nameCounter = 1; }
  // zoo.exe 0x4ca4fa (a scenario's resetfences=): every fence and tank wall
  // piece made new (fenceStartCondition 0x5b391c: its cLife back, its own
  // decay time drawn again)
  void renewPieces() {
    for (auto &kv : this->edges) {
      kv.second.life = static_cast<float>(this->typeList[kv.second.type].life);
      kv.second.period = 0;
    }
  }
  // Drains a tank (its Drain button): the water runs out a height unit an
  // update, the tank stays - at once while the game's paused
  void drainExhibit(int id);
  // A tank drained fills again, with salt or fresh water (Fill Tank): a
  // height unit an update, full at once while the game's paused
  // Filled (false: refused - something in it can't be under water, see
  // fillBlocker)
  bool fillExhibit(int id, bool salt = true);
  // The game paused (zoo.exe theGame +0x440): filling and draining happen at
  // once (0x459d94 -> 0x5c86e5, 0x6064ed). ours: the world sets it each
  // frame; till then (checks that build tanks with no world) as paused
  bool paused = true;
  // The first thing in a tank that can't be under water, by its kind's name
  // ("" none) - zoo.exe 0x459e09; the world fills it in
  std::function<std::string(int exhibit)> fillBlocker;
  // Whether a tank holds an animal on its tiles, which stops it being
  // drained (zoo.exe tankDrainCheck 0x6064ed -> 0x60656e); the world fills it in
  std::function<bool(int exhibit)> drainBlocker;
  // Whether a tank has a gate (zoo.exe habitatGateTile 0x410349, the habitat's
  // +0x8c still in it): a gate piece in one of its walls
  bool tankHasGate(int tank) const;
  // A drain asked for (tankDrainCheck 0x6064ed): 0 nothing in the way, 1 an
  // animal in it and a gate - 10551 is shown, 2 an animal in it and no gate -
  // nothing is shown or done
  int drainRefusal(int tank) const;
  // Tanks refused their water: what was in each (for 10550, "The %s must be
  // removed from the tank before it can be filled with water.")
  std::vector<std::string> takeFillRefusals() { return std::move(this->fillRefusals); }
  // Tank Adjustment (tanks.cfg; prices measured in the original): a step
  // of the wall costs each wall piece's price / wallHeightPriceDivisor and
  // the water a tile deeper takes (2 x 2 Concrete Edge and Glass, salt:
  // 8 x $25 + 4 x $1.50 = $206); a step of the base $8 a tile ($32). The
  // walls stand at most
  // maximumTankHeight above the floor and no lower than the ground around;
  // the base (the whole tank) recesses into the ground or comes up out of
  // it, its floor staying below the ground. Filling: the water's price
  // (saltWater / freshWater per unit, tiles x depth).
  double wallStepCost(int id) const;
  // The walls from one height to another: free up to initialHeight, money
  // back (negative) coming down from above it (zoo.exe 0x4ef687)
  double wallChangeCost(int id, int from, int to) const;
  int baseStepCost(int id) const;
  // The lowest the walls may go: 2, or a unit over the deepest thing in it
  // (zoo.exe 0x5af226)
  int minWallHeight(int id) const;
  // The deepest thing in a tank, in height units: an object's cDepth
  // (zoo.exe 0x5af392); an animal's cDepth, or more where an object on its
  // tile has a greater cHeight (0x5af19b); the world fills it in
  std::function<int(int exhibit)> tankDepth;
  bool canAdjustWall(int id, int step) const;
  void adjustWall(int id, int step);
  bool canAdjustBase(int id, int step) const;
  void adjustBase(int id, int step);
  int fillCost(int id, bool salt) const;
  // Tank Adjustment's changes, as Undo takes them back (World::tankChanged)
  enum class TankChange { Wall, Base, Fill, Drain };
  // The exhibit a tank wall piece belongs to (-1: none)
  int tankOf(const Edge &e) const;
  // Tanks taken apart since last asked (their tiles): the sea animals in
  // each go into crates (zoo.exe 0x50c3d8 -> 0x458c2b(tank, 0) -> 0x505941)
  std::vector<std::set<std::pair<int, int>>> takeLostTanks() { return std::move(this->lostTanks); }
  // Tanks whose water just became too murky to see into, since last asked
  // (zoo.exe 0x49340d: 10549 "Guests can not see the animals inside %s
  // because the water is too murky.")
  std::vector<int> takeMurkyTanks() { return std::move(this->murkyTanks); }
  // zoo.exe 0x49340d (a tank's purity set, +0x1a8): kept to 0..100
  // (0x63af00, tanks.cfg's purity); from over the lowest band (0x6390b0) to
  // at or under it, the tank goes on the murky list above
  void setPurity(int tank, float purity);
  // The (named) exhibit a tile is in, or a piece walls (-1: none)
  int exhibitAt(int x, int y) const;
  // ours: exhibitAt's answers kept by tile (its search through every exhibit
  // was most of a big zoo's update). Made by indexTiles, on the main thread
  // at each update's start; whatever changes an exhibit's tiles, its named
  // or the list calls tilesChanged, and exhibitAt searches until the next
  void indexTiles();
  void tilesChanged() { this->tileIndexed = false; }
  int exhibitOf(const Edge &e) const;
  // ours: whether there's a way from an exhibit to the zoo, gate by gate (but:
  // a gate left out of it)
  bool reachesZoo(int from, const Edge *but = nullptr) const;
  // The tile past an exhibit's gate, outside it (false: no gate)
  bool pastGateTile(int exhibit, int &x, int &y) const;
  // A low tank shore inside a fenced land exhibit, at the water's level.
  bool shoreAccess(const Edge &e, const WorldMap &map, int &tank, int &land) const;
  int habitatRoot(int exhibit, const WorldMap &map) const;
  // The lands joined to a tank (zoo.exe's +0x8 set: the lands beside it while
  // its wall is level with the ground), ascending by id - the order they were made
  std::vector<int> joinedLands(int tank, const WorldMap &map) const;
  std::set<int> habitatGroup(int exhibit, const WorldMap &map) const;

  // Tanks fill over time, their water gets dirty, filters clean it; fences
  // wear
  void update(float seconds);
  // Fence wear: worn (down to its cDecayedLife, needing a maintenance
  // worker), mended back to new
  bool worn(const Edge &e) const;
  // What the bulldozer gives back for a piece (measured: 80% of its price,
  // a $70 chain-link piece $56; a tank's other walls nothing)
  int refundOf(const Edge &e) const;
  void repair(const Edge &e);
  float lifeOf(const Edge &e) const;
  void setLife(const Edge &e, float life);
  // A maintenance worker's service: the filter as good as new
  void serviceFilter(int index);

  // Tank filters (scenery/other/filter1.ai): a 2x2 machine on land beside
  // a completed tank, its hose over the wall; one to a tank. It cleans the
  // water every cFilterDelay seconds (cFilterCleanAmount points, fewer once
  // decayed) for cFilterUpkeep each time; its health runs down a point every
  // cDecayTime seconds: decayed at cDecayedHealth, stopped at 0.
  struct FilterType {
    std::string file;
    int cost = 200, footprintX = 2, footprintY = 2;
    int startHealth = 10, decayedHealth = 5;
    float decayTime = 200, filterDelay = 50;
    int upkeep = 50, clean = 10, decayedClean = 5;
    Animation *idle = nullptr, *decayed = nullptr, *off = nullptr, *broken = nullptr;
    std::string healthySound, decayedSound;
    int healthyAtten = 0, decayedAtten = 0;
  };
  struct Filter {
    std::string file = "scenery/other/filter1.ai";
    int x = 0, y = 0; // the footprint's top-left tile
    int tank = -1;    // the exhibit it cleans
    float health = 10;
    float decayClock = 0, filterClock = 0;
    float dx = 0, dy = 0; // toward its tank (world)
    std::string name;     // "Filter 1" (cUseNumbersInName)
    int placedMonth = 0;  // the game month it went in (what saves before 17 kept)
    // zoo.exe ZTTankFilter (constructor 0x45d55f, reset 0x47e864): the day
    // it was built (+0x178) and last serviced (+0x180, serviceAndDate
    // 0x595cad), on the zoo's calendar (ZooSim::today; kUnknownDay: a save
    // before 17, its placedMonth's first day); its months in operation
    // (+0x188, from 1) and the 3 s countdown to counting them (+0x18c)
    static constexpr double kUnknownDay = -1e300;
    double builtDay = kUnknownDay, servicedDay = kUnknownDay;
    int monthsRunning = 1;
    float monthCheck = 3.0f;
    double upkeepLast = 0, upkeepCurrent = 0, upkeepTotal = 0;
  };
  const FilterType &filterType(const std::string &file = "") const {
    auto it = this->filterKinds.find(file.empty() ? this->selectedFilter : file);
    return it == this->filterKinds.end() ? this->filterKind : it->second;
  }
  bool selectFilter(const std::string &file) {
    if (!this->filterKinds.count(file)) return false;
    this->selectedFilter = file;
    return true;
  }
  // What a filter is doing (zoo.exe 0x45d234): Off while its tank has no
  // water (the tick 0x497e0f stops it: no cleaning, no sound), Broken at no
  // health, Decayed at cDecayedHealth or under, else Running
  enum class FilterState { Running, Decayed, Broken, Off };
  FilterState filterState(const Filter &f) const;
  // Its sound file and attenuation now ([FilterSounds]: the healthy one
  // running, the decayed one decayed, none broken or off; zoo.exe 0x497f5c)
  std::pair<std::string, int> filterSound(const Filter &f) const;
  const std::vector<Filter> &filters() const { return this->filterList; }
  // A filter with its top-left tile at (x, y): whether it can go there
  // (Ok; Outside: not land in the zoo, or no completed tank beside it
  // without a filter; InTheWay: a fence, a building, an exhibit or another
  // filter there), and which tank it would clean
  // (facing: the way it's held - 0 north, 2 east, 4 south, 6 west - and out,
  // the way it would stand: filterSide)
  Fit filterFit(int x, int y, const WorldMap &map, int *tank = nullptr, int *facing = nullptr) const;
  // The way the filter being placed is held (kept from tank to tank)
  int filterFacing = 2;
  // The filters of a save, each turned to the tank wall it stands at
  void faceFilters();
  bool placeFilter(int x, int y, const WorldMap &map);
  // The filter drawn nearest a logical screen point (-1: none near)
  int filterAt(float sx, float sy, const WorldRenderer &view, const WorldMap &map, float *depthOut = nullptr) const;
  void removeFilter(int index);
  // What a filter sells for (zoo.exe ZTTankFilter::sellValue 0x50c961,
  // class slot 0x120): broken, nothing; at cDecayedHealth or under, half of
  // 80% of its cost; else 80%
  float sellValue(int index) const;
  Filter *filter(int index) {
    return index >= 0 && index < static_cast<int>(this->filterList.size())
               ? &this->filterList[index]
               : nullptr;
  }
  // The game's month count (filters note when they went in) and a new
  // month (this month's upkeep becomes last month's)
  void setMonth(int month) { this->monthNow = month; }
  // ours: the zoo's date now (ZooSim::today), kept up by the game loop: what
  // a new filter's built day is, and what its months count to
  double today = 0;
  int month() const { return this->monthNow; }
  void newMonth();
  // Upkeep billed since last asked (whole dollars)
  int takeUpkeep();
  // The filter being placed (x < 0: none)
  int previewFilterX = -1, previewFilterY = -1;
  Fit previewFilterFit = Fit::Ok;

  // The piece drawn nearest a logical screen point (the bulldozer picks by
  // what is drawn: a tank wall stands well above its sunken floor); false
  // when none is within reach
  // (wholeFace: a tank's wall anywhere on its face, its glass too)
  bool pieceAt(float sx, float sy, const WorldRenderer &view, const WorldMap &map,
               Edge &found, bool wholeFace = false) const;
  // After pieceAt found a tank wall: how far under its top (its rail) the
  // point was, logical pixels (zoo.exe 0x4fb5ab: within 20 of the top the
  // wall can be dragged - the up/down cursor and its hint)
  mutable float pieceBelowTop = 0;
  // Whether the point was on the piece's own picture (not only near it), and
  // how near the piece is
  mutable bool piecePixel = false;
  mutable float pieceDepth = -1e30f;

  // Drawing: each piece (and the preview) as a drawable for PlacedObjects
  // zoo.exe 0x4df880-0x4df8a1 (the zoo view's draw 0x432bd7): a held thing is
  // sorted into the world only where it fits (its node's +8; too little cash
  // leaves it set) and if its footprint (slot 0x94, half tiles) is up to 2 each
  // way; else it's drawn after the world (0x4dfb18), over everything. measured
  // 12-31, the Lab's Play original: a dolphin held over a tank's walls
  static bool heldOver(bool fits, int footX, int footY) { return !fits || footX > 2 || footY > 2; }
  struct Drawable {
    float depth, sx, sy;
    Animation *art;
    CompassDirection side;
    SDL_Color tint;
    bool tinted;
    int frame = -1; // which frame (art that plays: staff walking); -1 its own
    // Drawn by code instead of art (a walkway deck with its posts)
    std::function<void(SDL_Renderer *)> custom;
    // Half a fence piece: only the screen columns from clipX0 to clipX1
    // (clip: all of it)
    bool clip = false;
    float clipX0 = 0, clipX1 = 0;
    float clipY1 = 1e9f; // (and nothing under this row: a tank wall's piece
                         // under the ground in front of it)
    // A fence piece's half: its line on the ground - along x (y = lineAt)
    // or along y (x = lineAt), from lineFrom to lineFrom + 1 - and its
    // screen columns sx0..sx1, its foot at rows foot0..foot1 there
    // (lineAxis -1: not a fence piece)
    int lineAxis = -1;
    float lineAt = 0, lineFrom = 0, sx0 = 0, sx1 = 0, foot0 = 0, foot1 = 0;
    // (one laid, not one only shown at the cursor: nothing's cut at its foot)
    bool laid = false;
    // (which of its sides is behind it as the view's turned: the side below
    // lineAt, or the one above)
    bool lowBehind = true;
    // A strip of a big animal (Animals::collect): where it stands
    bool animalStrip = false;
    // A tank animal's above-water art that leaves the water - a leap, a
    // spray, a show trick (the stage, the ball): not cut to the tank's
    // outline like the rest of its surface art
    bool airborne = false;
    float wx = 0, wy = 0;
    // One held that goes over everything (heldOver)
    bool over = false;
    // Something standing on the open ground, and where: cut along the top of
    // any higher ground in front of it (PlacedObjects::draw)
    bool onGround = false;
    float gx = 0, gy = 0, gz = 0;
    // A column of one cut against the fences (sideOfFences): the depth it was
    // sorted at before, the nearer of two put against one piece going over the
    // other by it, and the screen column that depth was taken at (1e9: the
    // whole picture's)
    bool split = false;
    float own = 0, ownAt = 1e9f;
    // A tank wall's piece: drawn with the pieces next to it in one picture,
    // enlarged together (drawLayered: piece by piece, a line at each)
    bool seamless = false;
  };
  // Animals, staff and guests put on the right side of the fence pieces in
  // their own columns: behind the ones in front of them, over the ones at
  // their back, and nothing of them under a front one's foot (see there)
  // (width, height: the view's - what's outside it is left alone)
  void sideOfFences(std::vector<Drawable> &list, const WorldRenderer &view, float width, float height) const;
  void collect(const WorldRenderer &view, const WorldMap &map,
               std::vector<Drawable> &out) const;
  // Water surfaces of tanks without the water art (drawn with the terrain;
  // with the art a tank's inside is drawn in collect)
  void drawWater(SDL_Renderer *renderer, const WorldRenderer &view,
                 const WorldMap &map) const;
  // A tank's diver platform under window-logical pixels: its tank, or -1
  // (at: the wall piece it hangs on; depthOut: how near it's drawn)
  int platformAt(float px, float py, const WorldRenderer &view, const WorldMap &map, Edge *at = nullptr,
                 float *depthOut = nullptr) const;
  // The platform the cursor's over (drawn yellow), the tank whose panel is
  // open (its arrow over the platform)
  int hoverPlatform = -1;
  // The bulldozer over a filter: drawn red
  int highlightFilter = -1;
  std::vector<int> filtersInTheWay; // red under an animal held (World::lightInTheWay)
  // The pointer over a filter with no tool: drawn yellow
  int hoverFilter = -1;
  // Game time (ms) for the water's ripples along the walls
  float rippleClock = 0;
  // How long a point of a fence's wear takes (zoo.exe loadDecaySettings
  // 0x465e1a: fences/fence.ai [Decay] minDecayTime and maxDecayTime,
  // milliseconds there; seconds here)
  float minDecayTime = 0, maxDecayTime = 0;
  std::mt19937 wearRng{2001};
  // What's in a tank (its objects, its animals), drawn with its inside:
  // those under the water before it (surface false), on it after
  std::function<void(SDL_Renderer *, int tank, bool surface, float level)> drawTankContents;
  // Show staff on the deck sort immediately after that platform's artwork.
  std::function<void(int tank, float depth, std::vector<Drawable> &out)> collectPlatformStaff;
  // The exhibit gate under the cursor: lit, as an animal is
  Edge hoverGate{false, -1, -1};
  // addition: the land fence pieces collect drew whose art has lights of its
  // own (LightingAssets: the electrified bars' warning beacons) - their art,
  // pose and place, for the day and night lighting's glow and light
  struct LitPiece {
    Animation *art;
    int frame;
    CompassDirection side;
    float sx, sy, depth; // (logical screen, as drawn)
    float x, y, z;       // (the piece's middle on the ground)
    std::string key;     // (its type: fences/<key>.ai)
  };
  const std::vector<LitPiece> &litPieces() const { return this->lit; }
  mutable std::vector<LitPiece> lit;
  // Draws some tiles' ground again (the world's terrain), over a tank's
  // inside where the ground in front of it hides the pit
  std::function<void(SDL_Renderer *, const std::vector<std::pair<int, int>> &)> redrawGround; // (sorted)
  int selectedTank = -1;
  // The exhibit whose gate is selected (the Exhibit List's pick, #266): an
  // arrow over its gate; -1 none
  int selectedGate = -1;
  // The filter whose panel is open: an arrow over it; -1 none
  int arrowFilter = -1;
  SelectArrow selectArrow;

  // The placement preview: edges and whether they can be built
  std::vector<std::pair<Edge, bool>> preview;
  int previewType = -1;
  bool deleting = false; // the preview is the bulldozer's piece (red)
  // What the bulldozer would take, red (a tank's back walls are drawn with
  // the tank's inside), and which part of a tank's wall with its platform:
  // each is pointed at by itself
  std::vector<Edge> redEdges;
  enum class RedPart { Both, Wall, Platform };
  RedPart redPart = RedPart::Both;

private:
  // Which side of the tile a filter there stands with its hose at a tank's
  // wall (0, 2, 4, 6; -1 none), and the tank
  int filterSide(int x, int y, const FilterType &k, int held, int mine, int *tank) const;
  std::vector<FenceType> typeList;
  std::map<Edge, Piece> edges;
  // Edges where the map stands a zoo wall and another fence back to back,
  // one on each tile's side (Lunar's glass, the Crater's tank walls): the
  // original keeps both (a fence per tile side, zoo.exe 0x5947c3 reads
  // each); edges keeps the last, so the piece behind it is kept here (the
  // inside of the zoo and saved zoos see it)
  std::map<Edge, Piece> wallBehind;
  // The piece behind an edge's is the edge's own where the tank it walls is
  // on that one's side
  void ownWallFirst(const Exhibit &ex);
  // ours: the shared wall's portal location depends on topology, not the
  // animation tick. Filling, water height and show classification stay live.
  mutable std::map<std::pair<int,int>, Edge> sharedPortalCache;
  // ours: each tank's inside as collect last made it, with what it was made
  // from (collect's own types, so held without naming them)
  mutable std::shared_ptr<void> keptTanks;
  FilterType filterKind;
  std::map<std::string, FilterType> filterKinds;
  std::string selectedFilter = "scenery/other/filter1.ai";
  std::vector<Filter> filterList;
  int filtersMade = 0, monthNow = 0;
  double upkeepOwed = 0;
  float filterGround(const Filter &f, const WorldMap &map) const;
  std::vector<Exhibit> exhibitList;
  std::vector<int> tileExhibit; // (indexTiles: from tileX0, tileY0, tileW wide)
  int tileX0 = 0, tileY0 = 0, tileW = 0, tileH = 0;
  bool tileIndexed = false;
  std::vector<std::set<std::pair<int, int>>> lostTanks;
  std::vector<int> murkyTanks;
  std::vector<std::string> fillRefusals;
  int lastRemovedGateOf = -1, lastRemovedOwner = -1;
  long placed = 0;
  int made = 0; // exhibits ever made (their ids)
  int nameCounter = 1; // (nextExhibitNumber: habitatMgr +0x68)
  ResourceManager *rm = nullptr;
  Animation *water = nullptr;
  // The tank water's art (water/<salt|fresh><scum>/<part>), loaded as used
  mutable std::map<std::string, Animation *> waterArt;
  Animation *objectArt(const std::string &path) const; // (cached, as waterPart)
  Animation *waterPart(const std::string &set, const std::string &part) const;
  // A tank wall's pieces (see Fences.cpp), and which end of its run it is
  struct TankPiece {
    Animation *art;
    float height; // what it's anchored at (height units)
    bool glass; // a pane of glass (drawn see-through) rather than wall
    bool top;   // the top rail's piece
    bool ladder = false; // the gate's ladder (lit with the platform)
  };
  void tankPieces(const Edge &e, const Piece &p, const Exhibit &ex, const WorldRenderer &view,
                  bool front, std::vector<TankPiece> &out) const;
  std::vector<uint8_t> inside; // per tile: within the main zoo wall
  bool editing = false;
  mutable std::map<std::string, bool> gateTypes; // (type -> of [Member] zoogate)
  std::vector<uint8_t> building; // per tile: under a building (the entrance)
  int mapW = 0, mapH = 0;
  // The map's entrance tile, as its file stores it (zoo.exe habitatMgrLoad
  // 0x4c7e6c: +0x10, +0x14); -1: none known
  int entranceX = -1, entranceY = -1;
  const WorldMap *mapRef = nullptr;
  WorldMap *mapEdit = nullptr; // the map tanks sink into

  void edgeGeometry(const Edge &e, const Piece &p, const WorldMap &map, int &ax,
                    int &ay, int &bx, int &by, int &h0, int &h1) const;
  static Piece ownerFor(const Edge &e, const WorldMap &map);
  void makeTank(Exhibit &ex, WorldMap &map);
  // A tank gone: its ground back as it was (Features::tankGroundBack; off:
  // the hole stays, as the original)
  void restoreGround(Exhibit &ex, WorldMap &map);
  void drainTank(Exhibit &ex);
};

#endif // FENCES_HPP
