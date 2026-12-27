#ifndef ZOO_ITEMS_HPP
#define ZOO_ITEMS_HPP

#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "Fences.hpp"

class ResourceManager;
class WorldMap;
class WorldRenderer;

// What lies about the zoo for staff to deal with: food a keeper put down
// (food/<kind>/full, mid, small as it goes), dung in exhibits
// (objects/poo), litter on the grounds (objects/trash). For now these come
// from the TEST PANEL (fake stats, no animals or guests): an exhibit's fake
// animal count eats its food down a little every hour, nothing more.
class ZooItems {
  friend class SaveGame; // (saving and loading a game)
public:
  enum class Kind { Food, Dung, Litter };
  struct Item {
    int id = 0;
    Kind kind = Kind::Litter;
    int exhibit = -1;
    float x = 0, y = 0;
    float units = 0, full = 0; // food
    std::string food;          // food/<food>/...
  };

  void load(ResourceManager *rm);
  Animation *artOf(const Item &)const;
  void clear() { this->list.clear(); }
  const std::vector<Item> &items() const { return this->list; }
  const Item *item(int id) const;

  int add(Kind kind, int exhibit, float x, float y);
  // An animal's dung (zoo.exe 0x4a8f89): objects/other/poo, or dinopoo for a
  // cDinoZoodoo animal (its food holds the object's name, "dinopoo"), its
  // size in units as the original keeps it at +0x154 (setPooKind 0x4f429d:
  // 1 small, 2 giant, else the idle art)
  int addDung(int exhibit, float x, float y, bool dino, int size);
  static bool dinoDung(const Item &i) { return i.kind == Kind::Dung && i.food == "dinopoo"; }
  // A dung pile's type id, the cNameID of its .ai (poo 6062, dinopoo 6094):
  // what a keeper's cDirt lists
  int dirtType(const Item &i) const;
  // The food, dung or litter under window-logical pixels (its art's own
  // pixels; the one in front), its id or -1, and what pointing at it says:
  // "Meat (full)", "Large Poo", "Piece of trash"
  int pick(float px, float py, const WorldRenderer &view, const WorldMap &map, float *depthOut = nullptr) const;
  std::string nameOf(const Item &i) const;
  // Food for an exhibit: enough for its animals for a day or so
  int addFood(int exhibit, float x, float y, int animals, const std::string &food);
  // A keeper food's .ai (scenery/other/herbchow.ai; Marine Mania's are under
  // scenery/food/)
  static std::string foodFile(const std::string &food);
  // The tank a spot is in (-1: none): food in a tank is drawn with it
  std::function<int(float x, float y)> tankAt;
  mutable int onlyTank = -2;
  void drawInTank(SDL_Renderer *renderer, const WorldRenderer &view, const WorldMap &map, int tank) const;
  // A keeper's pile of chow (scenery/other/<food>.ai: cFoodUnits 1000)
  static constexpr float kChowUnits = 1000.0f;
  void remove(int id);
  void removeIn(int exhibit, Kind kind);
  // What lay on these tiles (a tank taken away: its food and dung go with
  // its water, as the original removes the objects in it - 0x458c2b)
  void removeOn(const std::set<std::pair<int, int>> &tiles);

  float foodIn(int exhibit) const;
  // Of one kind of food alone (zoo.exe 0x4a85da: the habitat's count of a
  // keeper food, +0xa8 by its cKeeperFoodType)
  float foodIn(int exhibit, const std::string &food) const;
  // An animal eats from a pile of food: what it got (the pile goes when
  // it's eaten up)
  float eat(int id, float units);
  std::vector<int> ofKind(Kind kind, int exhibit = -2) const; // -2: anywhere

  // Fake animals eat their exhibit's food (a few units each an hour)
  void update(float seconds, const Fences &fences);
  // Game time played (its art plays by it: the fish food's swirl, a pile
  // of chow's flies - still while paused)
  float clock = 0;
  void collect(const WorldRenderer &view, const WorldMap &map,
               std::vector<Fences::Drawable> &out) const;

  static constexpr float kFoodPerAnimal = 60.0f; // units put down an animal

private:
  ResourceManager *rm = nullptr;
  std::vector<Item> list;
  int nextId = 1;
  mutable std::map<std::string, Animation *> artCache;
  mutable std::map<std::string, std::string> foodSlots;
  mutable std::map<std::string, int> dirtIds;
  Animation *art(const std::string &path) const;
  // Where one is drawn, and what with (false: nothing to draw)
  bool placed(const Item &i, const WorldRenderer &view, const WorldMap &map, Fences::Drawable &d) const;
};

#endif // ZOO_ITEMS_HPP
