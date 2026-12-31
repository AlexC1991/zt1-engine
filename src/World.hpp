#ifndef WORLD_HPP
#define WORLD_HPP

#include "ResourceManager.hpp"
#include "WorldMap.hpp"
#include "WorldRenderer.hpp"
#include "SpriteDatabase.hpp"
#include "SpriteManager.hpp"
#include "EntityManager.hpp"
#include "PlacedObjects.hpp"
#include "Ambient.hpp"
#include "Staff.hpp"
#include "Animals.hpp"
#include "Guests.hpp"
#include "TerrainTool.hpp"
#include "ZooItems.hpp"
#include "WorldIndex.hpp"
#include "Walkways.hpp"
#include "ZooReader.hpp"
#include "Shows.hpp"
#include "DayNightLighting.hpp"
#include <array>
#include <SDL3/SDL.h>
#include <cmath>
#include <map>
#include <string>

// ============================================================================
// WORLD - Coordinator Class (Original ZT1 Engine Architecture)
// ============================================================================
// PURPOSE: Coordinate all world-related subsystems
// ARCHITECTURE:
//   - WorldMap: Pure data storage (tiles, terrain, elevation)
//   - WorldRenderer: Pure rendering (reads WorldMap, draws to screen)
//   - SpriteDatabase: Terrain sprite cache
//   - SpriteManager: Entity/object sprite cache
//   - EntityManager: Entity tracking and simulation
//   - ZooReader: Map file parser
// ============================================================================

class World {
  friend class SaveGame; // (saving and loading a game)
  friend class Shows; // Shared marine-show tasks use the normal routes and animation queues.
  friend std::string runParityChecks(class World &, class ResourceManager *); // (bulldozing rubble, #210)
  // (ZT_LIVE_SCENE's openfence: a fence piece bulldozed as the player does)
  friend int runLiveScene(class World &, class ZooSim &, const std::string &, const std::function<void(const char *)> &,
                          const std::function<bool(const std::string &)> &, const std::function<void(float)> &);
public:
    // The fence piece drawn at a window point
    bool pickFence(int x, int y, Fences::Edge &e, bool wholeFace = false);
    World(ResourceManager* resourceManager);
    ~World();

    // Load a map from .zoo/.scn file
    // Return false (and keep the previous map) if the file fails to load
    bool loadScenario(const std::string& path);
    bool loadFreeform(const std::string& path);
    std::string modRequiredReason(const std::string &mod) const;
    // A blank map, w x h tiles of flat grass with nothing on it (the Lab's
    // map editor; a map made there names its size in [start] blank =)
    bool loadBlank(int w, int h);
    // The inside of the zoo worked out again from its zoo walls and the
    // entrance's pieces as they stand (a map made in the Lab)
    void refindInside();
    // An entrance piece put on the zoo wall: the wall opens where it stands
    void openEntrance(const PlacedObjects::Object &o);

    // Update world state (simulation)
    // inputSeconds<0 preserves existing callers; accelerated Play supplies
    // independent real time, once per display frame (0 on later substeps).
    void update(const bool* state, float deltaTime, float inputSeconds = -1);

    // Render world (isometric terrain + entities)
    void draw(SDL_Renderer* renderer);

    // Where on the window the map is shown, and how much bigger than 1:1.
    // Like the original, the in-game screen is its 800x600 screen scaled to
    // fit and centred (rect = that area, scale = the UI scale); with the
    // widescreen option it is the whole window at 1:1.
    void setView(const SDL_Rect& rect, float scale) {
        viewRect = rect;
        viewScale = scale > 0.0f ? scale : 1.0f;
    }

    // Access subsystems
    WorldMap& getMap() { return worldMap; }
    WorldRenderer& getRenderer() { return worldRenderer; }
    EntityManager& getEntityManager() { return entityManager; }
    Camera& getCamera() { return worldRenderer.getCamera(); }

    // In-game HUD hooks
    void drawMiniMap(SDL_Renderer* renderer, const SDL_Rect& box);
    void miniMapClick(float fx, float fy);   // fractions across/down the box
    void rotateView(int steps);              // keeps the same spot centred
    void zoomStep(int direction);            // +1 in, -1 out
    void setPaused(bool p) { paused = p; }
    bool isPaused() const { return paused; }
    double getClock() const { return clock; } // seconds of play
    DayNightLighting &getLighting() { return lighting; }

    // Fences and exhibits
    Fences& getFences() { return fences; }
    const PlacedObjects& getObjects() const { return placedObjects; }
    // The map's (or imported save's) own original archive, as read
    const ZooReader &mapReader() const { return zooReader; }
    PlacedObjects &objectsMutable() { return placedObjects; }
    // The fence being laid (a type index into getFences().types(); -1: none)
    void setFenceTool(int type);
    int getFenceTool() const { return fenceTool; }
    void setBulldozer(bool on) {
      bulldozer = on;
      if (!on) {
        highlight = {false, -1, -1};
        bulldozeTip.clear();
        bulldozeDeck = bulldozePath = {-1, -1};
        fences.highlightFilter = -1;
        placedObjects.highlight = -1;
      }
    }
    bool isBulldozing() const { return bulldozer; }
    bool isBulldozer() const { return bulldozer; }
    // The mouse over the map (window pixels). Down/up return what was done:
    struct ToolResult {
        int cost = 0;                  // money spent (fence laid)
        std::vector<int> newExhibits;  // exhibits made (to be named)
        bool askDrainTank = false;     // a tank wall clicked: ask first
        bool askEscape = false;        // an exhibit's wall with animals: ask first
        std::string askMerge;          // a wall between two exhibits: "merge A with B?"
        std::string askSell;           // a building or tank filter bulldozed: "Are you sure you want to sell %s?" first (zoo.exe removeObject 0x50a0b0)
        int exhibit = -1;              // no tool: the exhibit clicked
        bool outsideZoo = false;       // fence tried outside the zoo wall
        int messageId = 0;             // a message to show (lang string)
        int filter = -1;               // no tool: the tank filter clicked
        int wage = 0;                  // staff hired: the first month's pay
        float refund = 0;              // bulldozed: money back (Recycling), cents and all (zoo.exe removeObject 0x50a0b0 takes a float)
        int staff = -1;                // a staff member clicked (or hired)
        int animal = -1;               // an animal clicked
        int guest = -1;                // a guest clicked
        int guestDown = -1;            // a held guest put down (its panel again)
        int building = -1;             // a building clicked (its id)
        bool again = false;            // no tool: the animal, guest or staff member clicked is the one selected (zoo.exe 0x4edbb3)
        bool nothing = false;          // no tool: a click on nothing that can be selected (zoo.exe 0x4d8934 -> 0x5ce37c)
        int animalCost = 0;            // an animal adopted: its price
        double tankWalls = 0;          // a tank's walls dragged: their price, negative for money back (zoo.exe 0x489f53)
        bool zooEntrance = false;      // the zoo's entrance clicked: Zoo Status
        bool buildingPlaced = false;   // a building placed (Zoo Status refreshed at once: zoo.exe 0x4516a9 -> 0x41739a)
        int askTankFill = -1;          // a tank closed round what it can't hold: 10552 asked first (zoo.exe 0x44e389 -> tankEmptyContents 0x458c2b)
    };
    // Where a world grid vertex is on the window (pixels), on the ground
    bool vertexToWindow(int vx, int vy, int &x, int &y);
    // (checks) where on the map a window pixel is, as a click finds it
    bool pickWindow(int x, int y, float &wx, float &wy) { return this->pick(x, y, wx, wy); }
    // Where a point at a height is on the window (pixels)
    void pointToWindow(float wx, float wy, float h, int &x, int &y);
    // A walkway being laid: stopped (true if there was one)
    bool cancelLine();
    bool isLayingLine() const { return line.active; }
    // A tank's walls being dragged up or down (no tool, as the original)
    bool isAdjustingTank() const { return wallDrag.tank >= 0; }
    // The walls dragged come down from above where they started: money back
    bool wallDragRefund() const { return wallDragPrice() < 0; }
    // What the cursor's over with no tool: a tank wall's hint, a diver
    // platform's tank
    const std::string &hoverTip() const { return hoverTipText; }
    // What the pointer's on let go (zoo.exe 0x433b34 -> 0x40fcdb with none):
    // nothing lit, no name
    void dropHovered();
    // The zoo's name, kept up by the game loop (what pointing at its
    // entrance says)
    std::string zooName;
    // Over a tank wall's top, where it drags up and down: the original's
    // up/down cursor (res0.dll cursor 13, zoo.exe cursor slot 4)
    bool overTankWallTop() const { return hoverWallTop; }
    void mouseMove(int x, int y);
    // Where the mouse last was over the map (the held object shown again
    // there at once when it's turned with Q / E)
    int lastMouseX = -1, lastMouseY = -1;
    // ours: (a check reads them) the held thing shown at the cursor, and how turned
    bool objectGhostShown() const { return objectGhost; }
    int ghostFacingOf() const { return ghostFacing; }
    bool ghostCentreIs(float x, float y) const { return std::fabs(ghostX - x) <= 1.01f && std::fabs(ghostY - y) <= 1.01f; }
    float ghostXOf() const { return ghostX; }
    float ghostYOf() const { return ghostY; }
    bool ghostFits() const { return ghostFit == Fences::Fit::Ok && !ghostPoor; }
    ToolResult mouseDown(int x, int y);
    ToolResult mouseUp(int x, int y);
    // A right click: a drag taken back (true), or else what's assigned
    bool cancelTool();
    float heldFromZ = 0; // (an animal's height in the water there, +0x418)
    float heldFromX = 0, heldFromY = 0; // where the animal or staff member held was picked up (zoo.exe +0x410)
    // The cursor left the map (over the HUD): no piece or price shown
    void hoverOff();
    // Placing a tank filter (picked in the fence list)
    void setFilterTool(bool on);
    bool getFilterTool() const { return filterTool; }
    // Laying paths (a type: "path", "dirtpath"; empty: none) at a price a
    // tile
    void setPathTool(const std::string &type, int cost);
    const std::string &getPathTool() const { return pathTool; }
    // Where a path tile can go: zoo ground (a lake tile too: it's painted
    // dirt first), not an exhibit, not under a rock or building, flat or a
    // ramp, no path of that type
    bool canLayPath(int x, int y) const { return pathFit(x, y) == Fences::Fit::Ok; }
    // Green: it can go; orange: a path's there already, or something stands
    // there; red: not zoo ground, an exhibit or too steep
    Fences::Fit pathFit(int x, int y) const;
    // A path tile's price there: the path's, and on a lake tile the dirt's
    // too (zoo.exe placementCheck 0x4f885e)
    int pathTilePrice(int x, int y) const;
    // A path tile laid (the lake under it painted dirt first, for Undo):
    // what it cost, 0 if it couldn't be
    int layPathTile(int x, int y, bool undoable = true);
    bool isDraggingPath() const { return pathDragging; }
    // The path types a walkway can be built of: solid built ones (not
    // dirt, sand, trails, ice, grass mats, rock or stepping stones)
    static bool raisable(const std::string &type);
    // (elevated paths) the height a path is laid at above the ground where
    // the drag starts, 0 = on the ground
    void adjustBuildHeight(int by);
    int getBuildHeight() const { return buildHeight; }
    Walkways &getWalkways() { return walkways; }
    // Hiring staff (a type of getStaff().types(); -1: none)
    // facing: Hire Staff's (its icons' 0-3: SE, SW, NW, NE as seen), for
    // the DRT base
    void setStaffTool(int type, int facing = 0);
    int getStaffTool() const { return staffTool; }
    // (an animal where a unit would be put down: zoo.exe 0x427360)
    bool animalInTheWay(float x, float y) const;
    void lightInTheWay(float x, float y, int footX, int footY, int facing, bool tall = false);
    void clearInTheWay();
    // The animal held or being adopted: whether it fits where it is, and
    // what's in its way lit
    void refitHeld();
    // Why it was refused: the message to show, 0 none
    int refusedMessage(Fences::Fit fit) const;
    bool litInTheWay = false; // (something's lit so)
    // (a DRT base over another object or a fence: zoo.exe 0x4f189a, the objects' fit)
    bool baseInTheWay(int type, float wx, float wy, int facing);
    Staff &getStaff() { return staff; }
    // The object being placed fits but costs more than the cash: shown red
    // (zoo.exe 0x5ce19f; the checks)
    bool objectPreviewPoor() const { return ghostPoor; }
    // The bulldozer being dragged: its rectangle (tiles) and what's in it
    // (the checks)
    bool bulldozeDragging() const { return bulldozeDrag.dragging; }
    size_t bulldozeDragCount() const { return dragPaths.size() + dragDecks.size() + dragObjects.size() + dragFences.size(); }
    // A tank's walls taken by their top at screen height pressY, as a press
    // there does (mouseDown; the checks start one with it)
    void beginWallDrag(int tank, int pressY) {
      this->wallDrag.tank = tank;
      this->wallDrag.pressY = pressY;
      this->wallDrag.steps = 0;
      this->hoverPrice = 0;
    }
    Shows &getShows() { return shows; }
    // The terraform tabs' tool (picked while a tab of the page is up)
    TerrainTool &getTerrainTool() { return terrain; }
    // Its settings from the page, each frame
    void setTerrainTool(bool active, bool painting, int type, int size, int mode);
    // The gate button: clicking an exhibit's wall makes it the gate
    void setGateTool(bool on) {
      gateTool = on;
      if (on)
        bulldozer = false;
    }
    bool getGateTool() const { return gateTool; }
    // Placing a bought object (shelters, toys, buildings, scenery, foliage,
    // rocks: its catalogue file; empty: none), facing as the buy panel's
    // icon shows it (0 SE, 1 SW, 2 NW, 3 NE)
    void setObjectTool(const std::string &file, int cost, int facing);
    const std::string &getObjectTool() const { return objectTool; }
    // Where it can go: inside the zoo wall, its footprint on clear ground
    // (not water or path, nothing standing there, no fence through it)
    Fences::Fit objectFit(const std::string &file, float x, float y, int facing);
    int fitMessage = 0; // (objectFit refused it: the original's message, a lang string; 0 none)
    // Whether an object is to show its dead look (zoo.exe 0x41038b), and
    // every object's look brought up to date with it (0x4104cd)
    bool objectShowsDead(const PlacedObjects::Object &o);
    void updateDeadLooks();
    // Its footprint in half tiles (cFootprintX, cFootprintY)
    std::pair<int, int> footprint(const std::string &file) { return footprintOf(file); }
    // Adopting animals (a type of getAnimals().types(), male or female;
    // -1: none), with Adopt's rotation (0 to 3, as its icons)
    void setAnimalTool(int type, bool female, int facing = 0);
    int getAnimalTool() const { return animalTool; }
    Animals &getAnimals() { return animals; }
    Guests &getGuests() { return guests; }
    // The zoo's rating and admission (adult), for who comes
    void setEconomy(int rating, double admission) {
      zooRating = rating;
      zooAdmission = admission;
    }
    int getZooRating() const { return zooRating; }
    double getZooAdmission() const { return zooAdmission; }
    // Animal Information's Move: it follows the cursor until a click puts
    // it down in an exhibit
    void pickUpAnimal(int id);
    int carriedAnimal() const { return this->animals.carried; }
    // Sold: gone, its exhibit's other animals reacting
    void sellAnimal(int id);
    void centreOnAnimal(int id);
    ZooItems &getItems() { return items; }
    WorldIndex &getIndex() { return index; }
    // What stands where changed (a filter put down, a base built)
    void reindex();
    // A rampaging animal onto a tile (zoo.exe 0x437572): each thing standing
    // on it that can be (cRubbleable) turned to rubble (0x47c2ac); how many
    int rubbleTile(int tx, int ty);
    // These things (placed objects' ids) turned to rubble; how many
    int rubbleObjects(const std::vector<int> &ids);
    // What a placed object sells for: rubble its own way (0x615a89), any
    // other its catalog cost x sellFactor (objectSellValue 0x41ec7f); 0 not
    // in the catalog
    float sellValue(const PlacedObjects::Object &o) const;
    // A rubble piece taken away: the rest of its group with it (ZTRubble's
    // class slot 0x78, 0x48e50d); how many more went
    int removeRubbleGroup(const PlacedObjects::Object &gone);
    // A thing's type as its rubble keeps it; its pieces made one group
    int nameIdOf(const PlacedObjects::Object &o) const;
    void groupRubble(const std::vector<int> &group, int type);
    // (debug) routes, blocked tiles and goals drawn over the map
    bool debugPaths = false;
    // (debug) each bought building's footprint outlined
    bool debugFootprints = false;
    void drawPathDebug(SDL_Renderer *renderer);
    // Staff Information's Move (the member follows the cursor until a
    // click puts it down) and Assign (the next exhibit clicked)
    void pickUpStaff(int id);
    // Guest Information's pick-up: the guest follows the cursor until a
    // click puts it down (Guests::canPutDown)
    void pickUpGuest(int id);
    void assignStaff(int id) { assigning = id; }
    bool isAssigning() const { return assigning >= 0; }
    // The view follows an animal, guest or staff member (-1: none) - Track in
    // its window
    enum class Unit { Staff, Animal, Guest };
    void track(Unit kind, int id) { trackedKind = kind; tracked = id; }
    void followTracked();
    void centreOnStaff(int id);
    // The view centred on a point of the ground (at its height)
    void centreOn(float x, float y);
    // The ground under window pixels x, y (tiles)
    bool groundAt(int x, int y, float &wx, float &wy) { return this->pick(x, y, wx, wy); }
    // A tile's path type ("path", "dirtpath"; empty: none)
    std::string pathTypeAt(int x, int y) const;
    // The ground at the middle of the view (tiles)
    bool viewCentre(float &x, float &y) {
      return this->pick(this->viewRect.x + this->viewRect.w / 2,
                        this->viewRect.y + this->viewRect.h / 2, x, y);
    }
    // How a fence drag lays out from the press to the cursor (Tab cycles,
    // Shift+Tab back, like Satisfactory's belt build modes): a line that
    // bends once (first along the way you started pulling), the same bent
    // the other way, straight only, or the whole rectangle
    enum class FenceMode { Bend, BendOther, Straight, Box };
    // Paths and walkways laid in a mode too (Bend, the other bend,
    // Straight; Tab cycles while a path is picked)
    void cyclePathMode(int step);
    FenceMode getPathMode() const { return pathMode; }
    // A path drag planned as a bridge (the ground too uneven for a path)
    bool isBridgePlan() const { return this->smartPlan && this->pathDragging; }
    void cycleFenceMode(int step);
    FenceMode getFenceMode() const { return fenceMode; }
    static const char *fenceModeName(FenceMode m);
    // Deletes the tank wall asked about (after the player agreed)
    // (what the clicked piece gives back)
    int confirmDrain();
    // Takes away the exhibit wall asked about ("Deleting this fence piece
    // will allow any animals in this exhibit to escape."): its refund
    int confirmFenceRemoval();
    // Takes away the building or filter the bulldozer asked about (its
    // cNeedsConfirm): its refund
    float confirmSell();
    // 10552's Yes: what's in the tank that can't be in it taken out, then
    // its water (zoo.exe tankEmptyContents 0x458c2b with 1): the money back
    // for what was sold (Recycling Benefit)
    float clearTankForFill(int tank);
    // What a tank holds that it can't keep under water (zoo.exe 0x45da8b:
    // 0x45da65's mode 1, and 2 too in a show tank)
    struct TankContents {
      std::vector<int> objects, items, animals, staff; // ids
      int guests = 0;
      bool empty() const {
        return objects.empty() && items.empty() && animals.empty() && staff.empty() && guests == 0;
      }
    };
    TankContents tankContents(int tank);
    // Undo (zoo.exe 0x4de527, the Single_Undo button 1075): one level -
    // everything done since the last click on the map, undone newest
    // first, with exactly the money it took or gave back
    struct UndoMoney {
      float construction = 0, animals = 0, recycling = 0;
      bool tankNotEmpty = false; // (a filling not undone: 10551, animals in the tank)
    };
    bool canUndo() const { return !this->undoSteps.empty(); }
    UndoMoney undo();
    // The terraforming paid for (its price; nothing changed: 0), and a tank
    // changed on Tank Adjustment (what it was before, what it cost): each
    // empties Undo's list and goes on it alone - zoo.exe terraformPay
    // 0x4da252, tankModBuy 0x4691cd, tankBaseBuy 0x46937e, tankFillBuy
    // 0x6115f2, tankDrainClick 0x611487: undoListClear 0x4f16f0(1), then
    // undoRecord 0x5b32de
    int acceptTerrain();
    void tankChanged(Fences::TankChange what, int tank, int before, double paid);
    // The bulldozer over something: its name (for the tooltip)
    const std::string &bulldozeName() const { return bulldozeTip; }
    // What the cursor's tool would cost there, and where (for its label)
    int hoverCost() const { return hoverPrice; }
    // The zoo's cash, for what can be bought (the game sets it before each
    // click; unlimited until then)
    double cash = 1e300;
    // A purchase the zoo can afford (zoo.exe 0x4fb08c): anything free, else
    // no more than the cash - so with none (or less) nothing can be bought.
    // Refused: 10002 "This purchase cannot be made at this time due to
    // insufficient funds." (0x48b843, the tank buttons 0x4691cd / 0x46937e,
    // filling a tank 0x6115f2)
    bool canAfford(double cost) const { return cost <= 0 || cost <= this->cash; }
    static constexpr int kInsufficientFunds = 10002;
    // While dragging the original shows the price as money going out
    bool isDraggingFence() const { return dragging && dragMoved; }
    // The current date, for exhibits made
    void setDate(int day, int month, int year) {
      date = {day, month, year};
      ambient.setDate(day, month);
    }
    Ambient &getAmbient() { return ambient; }

    // The mouse at the window's edge scrolls the map (off for the
    // screenshot tests, where the mouse is wherever it happens to be)
    bool edgeScroll = true;
    // ours: the keyboard pan's part of a pixel carried to the next frame
    float keyScrollX = 0, keyScrollY = 0;
    // A step, 30 a second: zoo.ini [UI] mouseScrollX (32 unless the Game
    // Options' scroll speed set it - zoo.exe 0x51a33c, 0x606800)
    static inline float kEdgeScrollPixels = 32.0f;
    static inline bool kEdgeScrollOn = true;
    // (loadBlank's size, for loadFreeform: a blank map instead of a .zoo)
    int blankW = 0, blankH = 0;

    // Camera control
    void setCameraPosition(int x, int y);
    void getCameraPosition(int& x, int& y) const;

private:
    struct UndoStep {
      enum class Kind {
        Object, Animal, Path, Fence, RemovedObject, RemovedPath, RemovedFence,
        Terrain, TankWall, TankBase, TankFill, TankDrain // (id: the tank, x: what it was before)
      } kind;
      int id = -1, x = 0, y = 0;
      std::string pathType;          // the tile's path before (Path, RemovedPath)
      int terrain = -1;              // (Path: the lake it was, painted dirt)
      Fences::Edge edge;
      int fenceType = -1;            // (RemovedFence; Fence: the kind it replaced)
      float fenceLife = -1;          // (Fence: the replaced one's wear)
      PlacedObjects::Object object;  // (RemovedObject)
      float money = 0;
    };
    std::vector<UndoStep> undoSteps;
    bool undoFresh = false; // a click on the map: the next thing done starts a new list
    // zoo.exe undoRecord 0x5b32de -> undoListAdd 0x4f8a1f: a step goes on the
    // end of the list, which is emptied first (undoListClear 0x4f15c8) when
    // a click on the map asked for a new one (+0x380: removeSelected
    // 0x48d065, 0x4d8411); a removal is kept once per thing (undoListHolds
    // 0x458b5f - removeObject 0x50a0b0 records each with the thing itself)
    void recordUndo(UndoStep step) {
      if (this->undoFresh) {
        this->undoSteps.clear();
        this->undoFresh = false;
      }
      this->undoSteps.push_back(std::move(step));
    }
    // (zoo.exe 0x4f16f0(1): nothing left to undo)
    void clearUndo() {
      this->undoSteps.clear();
      this->undoFresh = false;
    }
    ResourceManager* resourceManager;

    // Core subsystems (separated concerns)
    WorldMap worldMap;              // Pure data
    WorldRenderer worldRenderer;    // Pure rendering
    EntityManager entityManager;    // Entity tracking
    PlacedObjects placedObjects;    // The map's entrance, scenery
    Ambient ambient;                // Birds flying over
    std::vector<int> ambientIds;    // the scenario's [ambients] (cNameID)
    Staff staff;                    // Keepers, maintenance workers, ...
    Animals animals;                // The zoo's animals
    Shows shows;                    // Marine Mania performances
    bool gateTool = false;
    Guests guests;                  // The zoo's visitors
    int zooRating = 50;
    double zooAdmission = 22.0;
    void findEntrance();
    // The world's ambience (the scenario's worldConfig) and its random
    // bird calls (worldsnd.cfg)
    int ambienceChannel = -1;
    float birdClock = 0;
    float viewingSoundClock = 0; // (the viewing areas' guests counted for their crowd voices)
    struct BirdCall {
      std::string file;
      int prob = 0;
    };
    int birdChance = 0;
    std::vector<BirdCall> birdCalls;
    void startAmbience(const std::string &scenario);
    // Buildings' [AmbientSound] loops (fountains ...): heard near the view
    // (attenuation and distance under 2200), one started a second at most
    std::map<int, int> buildingLoops; // object index -> channel
    std::map<int, std::pair<int, std::string>> filterLoops; // filter index -> channel, its sound
    std::map<std::string, std::pair<std::string, int>> ambientOf; // file -> sound, attenuation
    float buildingSoundClock = 0;
    uint64_t ambientNextMs = 0; // (zoo.exe 0x6394e8: no ambient sound starts before this real time)
    // A building type's [UseSound] (zoo.exe ZTBuildingType +0x1dc name,
    // +0x1ec attenuation, +0x1e8 loops == 1)
    struct UseSoundType {
      std::string name;
      int atten = 0;
      bool loops = false;
    };
    std::map<std::string, UseSoundType> useSoundOf; // file -> its use sound
    const UseSoundType &useSoundType(const std::string &file);
    // A building's use sound playing (zoo.exe ZTBuilding +0x1bc) and its
    // fade (+0x1b4), by the building's id
    struct UseSound {
      int channel = -1;
      int fade = 0;
      bool loops = false;
    };
    std::map<int, UseSound> useSounds;
    void updateBuildingSounds(float seconds);
  public:
    // Where a held or hired unit of a footprint goes, by its facing
    static void snapUnit(int fx, int fy, int facing, float &x, float &y);
    // How long the held or hired one's animation has played, ms real ms on
    void tickHeld(int ms);
    // A guest taken in as a building's user: its use sound (zoo.exe
    // 0x42cc1a, from buildingAddUser 0x42ce0a)
    void startUseSound(int index);
    // A looping use sound's fade after ms of play (zoo.exe ZTBuilding::update
    // 0x434c4b): out while the building has no users, in while it has
    static int useLoopFade(int fade, int ms, bool users);
    // (the checks: a building's use sound now, -1 none, and its fade)
    int useSoundChannel(int id) const {
      auto it = this->useSounds.find(id);
      return it == this->useSounds.end() ? -1 : it->second.channel;
    }
    int useSoundFade(int id) const {
      auto it = this->useSounds.find(id);
      return it == this->useSounds.end() ? -1 : it->second.fade;
    }
    void stepBuildingSounds(float seconds) { this->updateBuildingSounds(seconds); }
  private:
    void exhibitsNear(int x0, int y0, int x1, int y1, std::vector<int> &out) const;
    std::vector<std::string> loadedMapResources;
    TerrainTool terrain;            // Terraforming
    void drawBrush(SDL_Renderer *renderer);
    std::string objectTool;
    int objectCost = 0, objectFacing = 0;
    // The object at the cursor: where (snapped), its facing, and whether it
    // can go there
    bool objectGhost = false;
    PlacedObjects::Object objectPreview;
    float ghostX = 0, ghostY = 0;
    int ghostFacing = 0;
    Fences::Fit ghostFit = Fences::Fit::Ok;
    bool ghostPoor = false; // (it fits, but costs more than the cash: red)
    std::map<std::string, std::pair<int, int>> footprints; // half tiles
    std::map<std::string, int> rubbleKeys; // (file|key: cRubbleable, cUsesTreeRubble)
    std::pair<int, int> footprintOf(const std::string &file);
    bool heldObjectOver();
    // An object's tank flags (zoo.exe's scenery loader: cUnderwater def+0x130,
    // cSurface +0x131, cDepth +0x68, cAvoidEdges +0x74)
    struct TankFlags {
      bool underwater = false, surface = false, deadOnLand = false;
      int depth = 0, avoidEdges = 0;
      // cHeight (type +0x64); walkable, walkableByTall, cRubbleable (scenery
      // type +0x56, +0x57, +0x59 - sceneryTypeLoad 0x4ba5b0)
      int height = 0;
      bool walkable = false, walkableByTall = false, rubbleable = false;
      bool show = false; // cShow (entity type +0x6f, loadConfig 0x4b4903): a show tank's
      // cSwims, cOnlySwims (scenery type +0x12f, +0x133, == 1: 0x4ba5b0)
      bool swims = false, onlySwims = false;
      bool cube = false; // cUsesPlacementCube (entity type +0x6e, loadConfig 0x4b4903 at 0x4b4bda)
      bool land = true;  // cLand == 1 (scenery type +0x12e, sceneryTypeLoad 0x4ba5b0 at 0x4bac33; 1 unless given)
      // cPlacementFootprintX/Y (scenery type +0xc0, sceneryTypeLoad 0x4ba5b0 at
      // 0x4baa02; the cFootprint's, +0xb4, unless given): 0 here when not given
      int placeX = 0, placeY = 0;
    };
    std::map<std::string, TankFlags> tankFlags;
    const TankFlags &tankFlagsOf(const std::string &file);
    int fencePreviewPrice() const; // the fence drag's pieces, priced
    int worldFacing(int iconFacing) const;
    void snapObject(const std::string &file, int facing, float &x, float &y);
    int animalTool = -1;
    bool animalFemale = false;
    int heldKind = 0, heldWho = -1; // whose animation tickHeld is playing
    Uint32 heldTick = 0;            // when it was last told the time
    int animalFacing = 0; // (Adopt's rotation, zoo.exe 0x63bb50)
    double clock = 0;               // seconds of play (not paused)
    DayNightLighting lighting;      // addition: resources owned by this zoo
    std::vector<int> frameTanks;    // ours: each tile's tank (-1 none) while a frame is drawn
    int frameTankAt(float x, float y) const;
    ZooItems items;                 // Food, dung, litter lying about
    WorldIndex index;               // Where everything is
    float reindexIn = 0;
    int staffTool = -1, assigning = -1, tracked = -1;
    Unit trackedKind = Unit::Staff;
    int staffFacing = 0; // (the staff tool's, as seen: Hire Staff's 0-3)
    std::string pathTool;
    int pathCost = 0;
    int buildHeight = 0;
    // A walkway being laid: straight along x or y from its start tile to
    // the tile nearest the cursor as drawn (at its height, not the ground
    // under it). Click, then click again to build it (and carry on from
    // its end), or drag and let go; Esc or a right click stops.
    struct WalkLine {
      bool active = false;   // started
      bool pressed = false;  // the button's down
      bool clicked = false;  // started with a click: the next click builds
      bool moved = false;    // dragged off its start
      bool fromDeck = false; // starting on a deck
      int sx = 0, sy = 0;    // start tile
      int ex = 0, ey = 0;    // end tile
      int pressX = 0, pressY = 0; // where the button went down (window)
      int firstAxis = -1;         // the way it first went: 0 x, 1 y
    } line;
    // A path drag that meets a cliff, a raised block or a walkway: planned
    // as one, with stairs and raised pieces where the ground can't carry
    // it (smartPlan: deckPreview holds the plan)
    bool smartPlan = false;
    FenceMode pathMode = FenceMode::Bend;
    std::pair<int, int> pathPress = {-1, -1}; // a ground drag's first tile
    int pathFirstAxis = -1;                   // the way it started: 0 x, 1 y
    // The tiles from one to another in the path mode: along one axis to the
    // corner, then the other (first along 'firstAxis', the way it started)
    std::vector<std::pair<int, int>> modeTiles(int sx, int sy, int ex, int ey, int firstAxis) const;
    void layPathDrag(int tx, int ty);
    // The path tool over a walkway: that deck lit (it starts from there)
    std::pair<int, int> hoverDeck = {-1, -1};
    std::vector<ZT_Vertex> deckOverlay; // (drawn after the decks)
    void planSmartPath();
    void aimLine(int x, int y);
    void startLine(int tx, int ty, bool fromDeck);
    int lineStartLevel(int dir) const;
    int buildLine(ToolResult &r);
    Walkways walkways;
    // A raised drag's tiles: each a deck (its corner heights) or a ground
    // path tile, and whether it can be built
    struct DeckPreview {
      int x, y;
      int h[4];
      bool ground;
      bool ok;
    };
    std::vector<DeckPreview> deckPreview;
    void layDeckPreview();
    void collectWalkways(std::vector<Fences::Drawable> &out);
    int deckAt(int sx, int sy, int &tx, int &ty); // a deck under window pixels
    bool pathDragging = false;
    std::vector<std::pair<std::pair<int, int>, Fences::Fit>> pathPreview;
    std::pair<int, int> pathLast = {-1, -1};
    void addPathTile(int x, int y);
    std::string bulldozeTip;
    // What the bulldozer's on can't be taken: a click takes nothing
    bool bulldozeBlocked = false;
    // The thing under window-logical pixels that's in front (the camera's
    // zoom as drawn): an object, food / dung / litter, a tank filter, or a
    // fence's own picture
    struct Pointed {
        int object = -1, item = -1, filter = -1;
        int platform = -1; // a tank's diver platform or its ladder: the tank (edge: its wall)
        bool fence = false;
        Fences::Edge edge{false, -1, -1};
    };
    Pointed pointedThing(float lx, float ly);
    // Zoomed out: the map drawn 1:1 and halved down to the view
    static constexpr int kShrinkLevels = 4;
    struct ShrinkLayer {
      SDL_Texture *tex = nullptr;
      int w = 0, h = 0;
    } shrinkLayers[kShrinkLevels];
    bool shrinkTarget(SDL_Renderer *renderer, int level, int w, int h);
    // The bulldozer over a walkway deck or a path tile: drawn red
    std::pair<int, int> bulldozeDeck = {-1, -1}, bulldozePath = {-1, -1};
    std::string hoverTipText;
    bool hoverWallTop = false;
    // A tank wall pressed and dragged: its tank, where the press was, the
    // steps it has gone up (down negative)
    struct {
      int tank = -1;
      int pressY = 0;
      int steps = 0;
    } wallDrag;
    // ours, as the original's bulldozer (bulldozeDrag 0x509605, bulldozeRect
    // 0x5092f4; watched in the original, 2026-11-06): pressed, nothing's
    // taken yet; moved more than 16 pixels (0x4ec0b4), a rectangle of tiles
    // from where it was pressed to the cursor, what's on them lit red with
    // the money back for it all; let go, a click takes what's under it, a
    // drag the rectangle's
    struct BulldozeDrag {
      bool pressed = false, dragging = false, onMap = false;
      bool cancelled = false; // (a right click took this press's drag back: zoo.exe +9)
      int pressX = 0, pressY = 0, tx0 = 0, ty0 = 0, tx1 = 0, ty1 = 0;
    } bulldozeDrag;
    std::vector<std::pair<int, int>> dragPaths, dragDecks;
    std::vector<int> dragObjects; // (indices of placedObjects' list)
    std::vector<Fences::Edge> dragFences;
    std::vector<Fences::Edge> pendingFences; // (a drag's walls waiting on the escape question)
    void gatherBulldozeRect();
    void clearBulldozeRect();
    ToolResult bulldozeClick(int x, int y);
    ToolResult bulldozeRectRelease();
    int wallDragCost() const;
    double wallDragPrice() const;
    Fences fences;                  // Fences, exhibits and tanks
    int fenceTool = -1;
    bool filterTool = false;
    bool bulldozer = false;
    bool dragging = false;
    int dragCount = 0;
    int dragVertexX = 0, dragVertexY = 0;
    int pressVertexX = 0, pressVertexY = 0;
    bool dragMoved = false;
    FenceMode fenceMode = FenceMode::Bend;
    int firstAxis = -1; // the way the drag started: 0 along x, 1 along y
    void layDrag(int vx, int vy);
    // (fencemodes off) the original's drag (zoo.exe 0x48e56c): the tile
    // pressed (the zoo view's +0x3c4) and the side of it (+0x35c: 0 top,
    // 2 right, 4 bottom, 6 left)
    int pressTileX = 0, pressTileY = 0, pressSide = 0;
    void layOriginalDrag(int x64, int y64);
    // The tile under the cursor, outlined while laying fence (green: fence
    // can go there; red: outside the zoo or water)
    int hoverTileX = -1, hoverTileY = -1;
    Fences::Fit hoverTileFit = Fences::Fit::Outside;
    void drawToolOverlay(SDL_Renderer *renderer);
    // The bulldozer's path tile, red (again after a tank redraws the ground
    // round it, which would cover it)
    void drawBulldozePath(SDL_Renderer *renderer);
 public:
    // The path tile the bulldozer would lift ({-1, -1}: none)
    std::pair<int, int> bulldozePathTile() const { return bulldozePath; }
    // The fence or tank wall piece it would take away (x -1: none)
    Fences::Edge bulldozeEdge() const { return highlight; }
 private:
    Fences::Edge pressEdge = {false, -1, -1}; // the piece under the press
    int hoverPrice = -1; // -1: none shown
    Fences::Edge highlight = {false, -1, -1};
    bool highlightPlatform = false; // (the platform on it, not the wall)
    Fences::Edge pendingDrain = {false, -1, -1};
    Fences::Edge pendingFence = {false, -1, -1};
    int pendingSellObject = 0;                   // (an object's id; 0 none)
    int pendingSellFilterX = -1, pendingSellFilterY = -1; // (a filter's tile)
    // The scenery or building at index o taken away by the bulldozer: undo
    // kept, its exhibit's animals told; its refund
    float bulldozeObject(int o);
    // A fence piece taken away: the exhibits worked out again, gates no
    // exhibit is behind made plain, the animals told
    int removeFence(const Fences::Edge &e);
    struct { int day, month, year; } date = {1, 0, 1};
    // Window pixels to the ground (world tiles); the nearest grid vertex and
    // edge
    bool pick(int x, int y, float &wx, float &wy);
    bool pickTankPlacement(int x,int y,const std::function<float(const Fences::Exhibit&)> &height,float &wx,float &wy);
    bool pickStaff(int x, int y, int type, float &wx, float &wy);
    void drawPathPreview(SDL_Renderer *renderer, const std::set<std::pair<int, int>> *only);
    // The same for the fence tool: over a tank's water, the point at its
    // rim's height (where its walls stand), not its sunken floor's - a wall
    // under the cursor, not two tiles nearer the viewer
    bool pickFence(int x, int y, float &wx, float &wy);
    Fences::Edge nearestEdge(float wx, float wy) const;
    ZooReader zooReader;           // Map file parser

    // Input handling
    void handleCameraInput(const bool* state, float deltaTime);
    void handleDebugInput(const bool* state);

    bool paused = false;
    int outputW = 1280, outputH = 720; // the map's area on the window
    SDL_Rect viewRect = {0, 0, 0, 0};  // empty = the whole window
    float viewScale = 1.0f;

    // The small map: its picture, each tile's colour on it (ABGR), when those
    // were worked out, and what part of the map and view it last showed
    SDL_Texture* miniMapTexture = nullptr;
    uint32_t miniMapGeneration = 0;
    int miniMapW = 0, miniMapH = 0;
    uint64_t miniMapAt = 0;
    std::map<std::string, std::array<int, 3>> miniColour;
    std::vector<uint32_t> miniTiles;
    std::array<int, 7> miniMapShown{};
    void miniMapColours();
    void miniMapWindow(int w, int h, int &firstI, int &firstJ, int &midI, int &midJ) const;
    bool miniTileAt(int i, int j, int &x, int &y) const;
    std::vector<uint32_t> miniMapPicture(int w, int h, int halfW, int halfH);

    // Debug state
    static int keyTimer;
    static bool showDebugInfo;
};

#endif // WORLD_HPP
