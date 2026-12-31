#ifndef WORLD_INDEX_HPP
#define WORLD_INDEX_HPP

#include <map>
#include <string>
#include <vector>

class Fences;
class PlacedObjects;
class ResourceManager;
class WorldMap;

// Where everything is, tile by tile, for anything that needs to know: what
// stands on a tile (a rock, a tree, a building, a tank filter, a DRT base)
// and who is on it (staff now; guests and animals later). Walkers route
// round what stands, step round each other, and ask who's about.
class WorldIndex {
public:
  enum class What : unsigned char { Nothing, Object, Building, Filter, Base };
  enum class Kind : unsigned char { Staff, Guest, Animal };
  struct Mover {
    Kind kind;
    int id;
    float x, y;
  };

  // What stands where: the map's objects by their footprint (cFootprintX /
  // Y, half tiles; a tile is blocked when the footprint covers its middle),
  // the entrance, tank filters, DRT bases (given as rectangles)
  void rebuild(const WorldMap &map, const PlacedObjects &objects, const Fences &fences,
               ResourceManager *rm);
  void addBlock(int x0, int y0, int w, int h, What what);

  What at(int x, int y) const;
  bool blocked(int x, int y) const { return at(x, y) != What::Nothing; }
  // The tile's four quarter slots (zoo.exe tile +4..+0x10): which of them an
  // object's footprint holds (bits 0-3: NW, NE, SW, SE) and whether one of
  // those objects can be walked through (the object's class slot 0xb4
  // 0x40fbbd, type +0x56, walkable = 1: sceneryTypeLoad 0x4bab77)
  int quarterMask(int x, int y) const;
  bool quarterWalkable(int x, int y) const;
  // Whether what stands there refuses an animal put down (zoo.exe
  // zooViewMouse 0x4ded90 at 0x4e11fd): all four quarters held, none by a
  // thing it can walk through
  bool full(int x, int y) const;
  // A thing that floats (scenery type +0x131, cSurface: 0x4bac52) in the
  // tile's south-east quarter (+0x10), the only one asked (0x4e1699)
  bool floatingAt(int x, int y) const;

  // Who's where: set every frame
  void clearMovers();
  void addMover(Kind kind, int id, float x, float y);
  // Everyone within a radius (tiles) of a point, nearest first
  std::vector<Mover> near(float x, float y, float radius) const;
  // How many are on a tile
  int count(int x, int y) const;

  int width() const { return this->w; }
  int height() const { return this->h; }

  // An object type's footprint, in half tiles, as blocking uses it (its
  // .ai's cFootprintX/Y, else its catalogue entry's; 0, 0: none found - it
  // blocks nothing)
  std::pair<int, int> footprintOf(const std::string &subClass, const std::string &type,
                                  ResourceManager *rm);

private:
  int w = 0, h = 0;
  std::vector<What> grid;
  std::vector<unsigned char> quarters, walkables, floats;
  std::map<std::string, std::pair<bool, bool>> walkableCache;
  // (walkable = 1, cSurface = 1)
  std::pair<bool, bool> walkableType(const std::string &subClass, const std::string &type, ResourceManager *rm);
  // Movers bucketed by tile (index -> first in 'movers', linked)
  std::vector<Mover> movers;
  std::vector<int> heads, nexts;
  std::vector<std::pair<int, int>> footprintCache; // per object type, half tiles
  std::vector<std::string> footprintKeys;
};

#endif // WORLD_INDEX_HPP
