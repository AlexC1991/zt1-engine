#include "WorldIndex.hpp"

#include <algorithm>
#include <cmath>

#include "Fences.hpp"
#include "IniReader.hpp"
#include "ItemCatalog.hpp"
#include "PlacedObjects.hpp"
#include "ResourceManager.hpp"
#include "Utils.hpp"
#include "WorldMap.hpp"

// An object type's footprint (half tiles): scenery/<subclass>/<type>.ai
// (rocks under other, trees under foliage), else its catalogue entry
std::pair<int, int> WorldIndex::footprintOf(const std::string &subClass, const std::string &type,
                                            ResourceManager *rm) {
  std::string key = Utils::string_to_lower(subClass + "/" + type);
  for (size_t i = 0; i < this->footprintKeys.size(); i++)
    if (this->footprintKeys[i] == key)
      return this->footprintCache[i];
  std::pair<int, int> fp{0, 0};
  bool read = false;
  // (its .ai, or a downloaded entity's .ucs / .ucb / .uca: an old fan
  // download made with APE)
  if (rm)
    for (const char *ext : {".ai", ".ucs", ".ucb", ".uca"}) {
      std::string file = "scenery/" + Utils::string_to_lower(subClass) + "/" + Utils::string_to_lower(type) + ext;
      if (!rm->hasResource(file))
        continue;
      if (IniReader *ai = rm->getIniReader(file)) {
        fp.first = ai->getInt("characteristics/integers", "cfootprintx", 0);
        fp.second = ai->getInt("characteristics/integers", "cfootprinty", 0);
        delete ai;
        read = true;
      }
      break;
    }
  // (else the type's .ai in any scenery folder: the original finds an
  // entity's type by its name among every scenery type it loaded,
  // sceneryTypeLoad 0x4ba5b0 - the zoo gate's side pieces are saved as
  // buildings, building/fgate2, from scenery/other/fgate2.ai, and are in no
  // buy list. Measured 11-29, the Lab's Play original, Forest Zoo: the
  // 2-tile fgate2 at 15.0,41.5 holds tile 14,41 too - its quarter slots and
  // its entity list - so a donated crate goes elsewhere; ours had no
  // footprint for it and put the crocodile there)
  if (rm && !read) {
    const std::string tail = "/" + Utils::string_to_lower(type) + ".ai";
    for (const std::string &file : rm->listResources("scenery/", tail))
      if (IniReader *ai = rm->getIniReader(file)) {
        fp.first = ai->getInt("characteristics/integers", "cfootprintx", 0);
        fp.second = ai->getInt("characteristics/integers", "cfootprinty", 0);
        delete ai;
        read = true;
        break;
      }
  }
  if (rm && !read)
    for (const CatalogItem &item : ItemCatalog::get().all()) {
      if (Utils::string_to_lower(item.type) != Utils::string_to_lower(type))
        continue;
      if (IniReader *ai = rm->getIniReader(item.file)) {
        fp.first = ai->getInt("characteristics/integers", "cfootprintx", 0);
        fp.second = ai->getInt("characteristics/integers", "cfootprinty", 0);
        delete ai;
      }
      break;
    }
  this->footprintKeys.push_back(key);
  this->footprintCache.push_back(fp);
  return fp;
}

void WorldIndex::rebuild(const WorldMap &map, const PlacedObjects &objects, const Fences &fences,
                         ResourceManager *rm) {
  this->w = map.getWidth();
  this->h = map.getHeight();
  this->grid.assign(static_cast<size_t>(this->w) * this->h, What::Nothing);
  this->quarters.assign(static_cast<size_t>(this->w) * this->h, 0);
  this->walkables.assign(static_cast<size_t>(this->w) * this->h, 0);
  this->floats.assign(static_cast<size_t>(this->w) * this->h, 0);
  // The map's objects (rocks, trees, the entrance building)
  for (const PlacedObjects::Object &o : objects.objects()) {
    if (o.fence)
      continue;
    auto [fx, fy] = footprintOf(o.subClass, o.typeName, rm);
    if (fx <= 0 || fy <= 0)
      continue;
    // Facing east or west turns it
    if ((o.facing & 6) == 2 || (o.facing & 6) == 6)
      std::swap(fx, fy);
    float hx = fx / 4.0f, hy = fy / 4.0f; // half the footprint, in tiles
    What what = o.className == "building" ? What::Building : What::Object;
    const auto [walkable, floats] = this->walkableType(o.subClass, o.typeName, rm);
    // The quarter-tiles it covers (zoo.exe keeps four object slots a tile:
    // a quarter is taken when its middle is under the footprint), and a
    // tile with any taken is blocked - a one-tile rock on a tile corner
    // takes a quarter of four tiles (by tile middles alone it blocked
    // nothing, and animals walked into it); a small one, one quarter
    for (int qy = static_cast<int>(std::floor((o.y - hy) * 2)); qy <= static_cast<int>(std::floor((o.y + hy) * 2)); qy++)
      for (int qx = static_cast<int>(std::floor((o.x - hx) * 2)); qx <= static_cast<int>(std::floor((o.x + hx) * 2)); qx++) {
        float mx = qx * 0.5f + 0.25f, my = qy * 0.5f + 0.25f;
        if (mx > o.x - hx && mx < o.x + hx && my > o.y - hy && my < o.y + hy) {
          const int tx = static_cast<int>(std::floor(mx)), ty = static_cast<int>(std::floor(my));
          this->addBlock(tx, ty, 1, 1, what);
          if (tx >= 0 && ty >= 0 && tx < this->w && ty < this->h) {
            const size_t cell = static_cast<size_t>(ty) * this->w + tx;
            this->quarters[cell] |= static_cast<unsigned char>(1 << ((qx & 1) + 2 * (qy & 1)));
            this->walkables[cell] |= walkable ? 1 : 0;
            if (floats && (qx & 1) && (qy & 1))
              this->floats[cell] = 1;
          }
        }
      }
  }
  // Tank filters
  for (const Fences::Filter &f : fences.filters()) {
    const Fences::FilterType &k = fences.filterType(f.file);
    this->addBlock(f.x, f.y, k.footprintX, k.footprintY, What::Filter);
  }
}

int WorldIndex::quarterMask(int x, int y) const {
  if (x < 0 || y < 0 || x >= this->w || y >= this->h || this->quarters.empty())
    return 0;
  return this->quarters[static_cast<size_t>(y) * this->w + x];
}

bool WorldIndex::full(int x, int y) const {
  const What what = this->at(x, y);
  if (what == What::Filter || what == What::Base)
    return true;
  return this->quarterMask(x, y) == 15 && !this->quarterWalkable(x, y);
}

bool WorldIndex::floatingAt(int x, int y) const {
  if (x < 0 || y < 0 || x >= this->w || y >= this->h || this->floats.empty())
    return false;
  return this->floats[static_cast<size_t>(y) * this->w + x] != 0;
}

bool WorldIndex::quarterWalkable(int x, int y) const {
  if (x < 0 || y < 0 || x >= this->w || y >= this->h || this->walkables.empty())
    return false;
  return this->walkables[static_cast<size_t>(y) * this->w + x] != 0;
}

// A scenery type's walkable is 1 (zoo.exe sceneryTypeLoad 0x4ba5b0 sets type
// +0x56 at 0x4bab77, which the object's class slot 0xb4, 0x40fbbd, returns)
std::pair<bool, bool> WorldIndex::walkableType(const std::string &subClass, const std::string &type, ResourceManager *rm) {
  const std::string key = Utils::string_to_lower(subClass) + "/" + Utils::string_to_lower(type);
  auto found = this->walkableCache.find(key);
  if (found != this->walkableCache.end())
    return found->second;
  bool walkable = false, floats = false;
  if (rm)
    for (const char *ext : {".ai", ".ucs", ".ucb", ".uca"}) {
      const std::string file = "scenery/" + key + ext;
      if (!rm->hasResource(file))
        continue;
      if (IniReader *ai = rm->getIniReader(file)) {
        walkable = ai->getInt("characteristics/integers", "walkable", 0) == 1;
        floats = ai->getInt("characteristics/integers", "csurface", 0) == 1;
        delete ai;
      }
      break;
    }
  return this->walkableCache[key] = {walkable, floats};
}

void WorldIndex::addBlock(int x0, int y0, int bw, int bh, What what) {
  for (int y = y0; y < y0 + bh; y++)
    for (int x = x0; x < x0 + bw; x++)
      if (x >= 0 && y >= 0 && x < this->w && y < this->h)
        this->grid[static_cast<size_t>(y) * this->w + x] = what;
}

WorldIndex::What WorldIndex::at(int x, int y) const {
  if (x < 0 || y < 0 || x >= this->w || y >= this->h || this->grid.empty())
    return What::Nothing;
  return this->grid[static_cast<size_t>(y) * this->w + x];
}

void WorldIndex::clearMovers() {
  this->movers.clear();
  this->nexts.clear();
  this->heads.assign(static_cast<size_t>(std::max(0, this->w * this->h)), -1);
}

void WorldIndex::addMover(Kind kind, int id, float x, float y) {
  int tx = static_cast<int>(std::floor(x)), ty = static_cast<int>(std::floor(y));
  if (tx < 0 || ty < 0 || tx >= this->w || ty >= this->h || this->heads.empty())
    return;
  int i = static_cast<int>(this->movers.size());
  this->movers.push_back({kind, id, x, y});
  size_t cell = static_cast<size_t>(ty) * this->w + tx;
  this->nexts.push_back(this->heads[cell]);
  this->heads[cell] = i;
}

std::vector<WorldIndex::Mover> WorldIndex::near(float x, float y, float radius) const {
  std::vector<Mover> out;
  if (this->heads.empty())
    return out;
  int x0 = static_cast<int>(std::floor(x - radius)), x1 = static_cast<int>(std::floor(x + radius));
  int y0 = static_cast<int>(std::floor(y - radius)), y1 = static_cast<int>(std::floor(y + radius));
  for (int ty = std::max(0, y0); ty <= std::min(this->h - 1, y1); ty++)
    for (int tx = std::max(0, x0); tx <= std::min(this->w - 1, x1); tx++)
      for (int i = this->heads[static_cast<size_t>(ty) * this->w + tx]; i >= 0; i = this->nexts[i]) {
        const Mover &m = this->movers[i];
        if (std::hypot(m.x - x, m.y - y) <= radius)
          out.push_back(m);
      }
  std::sort(out.begin(), out.end(), [&](const Mover &a, const Mover &b) {
    return std::hypot(a.x - x, a.y - y) < std::hypot(b.x - x, b.y - y);
  });
  return out;
}

int WorldIndex::count(int x, int y) const {
  if (x < 0 || y < 0 || x >= this->w || y >= this->h || this->heads.empty())
    return 0;
  int n = 0;
  for (int i = this->heads[static_cast<size_t>(y) * this->w + x]; i >= 0; i = this->nexts[i])
    n++;
  return n;
}
