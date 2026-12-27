#include "ZooItems.hpp"
#include "OriginalConstants.hpp"

#include <algorithm>
#include <cmath>

#include "ResourceManager.hpp"
#include "ItemCatalog.hpp"
#include "IniReader.hpp"
#include "WorldMap.hpp"
#include "WorldRenderer.hpp"

namespace {
constexpr float kSecondsPerHour = 12.0f / 24.0f;
constexpr float kEatenPerHour = 2.5f; // units a fake animal eats an hour
} // namespace

void ZooItems::load(ResourceManager *rm) { this->rm = rm; }

Animation *ZooItems::art(const std::string &path) const {
  auto c = this->artCache.find(path);
  if (c != this->artCache.end())
    return c->second;
  Animation *a = this->rm && this->rm->hasResource(path + ".ani") ? this->rm->getAnimation(path) : nullptr;
  this->artCache[path] = a;
  return a;
}

const ZooItems::Item *ZooItems::item(int id) const {
  for (const Item &i : this->list)
    if (i.id == id)
      return &i;
  return nullptr;
}

int ZooItems::add(Kind kind, int exhibit, float x, float y) {
  Item i;
  i.id = this->nextId++;
  i.kind = kind;
  i.exhibit = exhibit;
  i.x = x;
  i.y = y;
  this->list.push_back(i);
  return i.id;
}

int ZooItems::addDung(int exhibit, float x, float y, bool dino, int size) {
  int id = add(Kind::Dung, exhibit, x, y);
  Item &i = this->list.back();
  i.food = dino ? "dinopoo" : "";
  i.units = i.full = static_cast<float>(std::clamp(size, 0, 2));
  return id;
}

// zoo.exe: a dirt object's type slot 0x20, its type's cNameID
int ZooItems::dirtType(const Item &i) const {
  const std::string file = dinoDung(i) ? "scenery/other/dinopoo.ai" : "scenery/other/poo.ai";
  auto it = this->dirtIds.find(file);
  if (it != this->dirtIds.end())
    return it->second;
  int id = 0;
  if (this->rm && this->rm->hasResource(file))
    if (IniReader *ai = this->rm->getIniReader(file)) {
      id = ai->getInt("characteristics/integers", "cnameid", 0);
      delete ai;
    }
  this->dirtIds[file] = id;
  return id;
}

static bool marineFood(const std::string &food) {
  return food == "krill" || food == "fish" || food == "chum" || food == "seagrass" || food == "urchin";
}

std::string ZooItems::foodFile(const std::string &food) {
  for (const CatalogItem &candidate : ItemCatalog::get().all())
    if (candidate.registrySection == "food" && candidate.type == food)
      return candidate.file;
  return (marineFood(food) ? "scenery/food/" : "scenery/other/") + food + ".ai";
}

int ZooItems::addFood(int exhibit, float x, float y, int animals, const std::string &food) {
  int id = add(Kind::Food, exhibit, x, y);
  Item &i = this->list.back();
  // A pile of chow (or Marine Mania's fish, chum...) is cFoodUnits (1000);
  // the fake animals' food as before
  i.units = i.full = (food.size() > 4 && food.compare(food.size() - 4, 4, "chow") == 0) || marineFood(food)
                         ? kChowUnits
                         : std::max(1, animals) * kFoodPerAnimal;
  i.food = food;
  if (this->rm && this->rm->hasResource(foodFile(food))) {
    if (IniReader *ai = this->rm->getIniReader(foodFile(food))) {
      i.units = i.full = std::max(1, ai->getInt("characteristics/integers", "cfoodunits", static_cast<int>(i.full)));
      delete ai;
    }
  }
  return id;
}

void ZooItems::remove(int id) {
  this->list.erase(std::remove_if(this->list.begin(), this->list.end(),
                                  [&](const Item &i) { return i.id == id; }),
                   this->list.end());
}

void ZooItems::removeIn(int exhibit, Kind kind) {
  this->list.erase(std::remove_if(this->list.begin(), this->list.end(),
                                  [&](const Item &i) { return i.exhibit == exhibit && i.kind == kind; }),
                   this->list.end());
}

void ZooItems::removeOn(const std::set<std::pair<int, int>> &tiles) {
  this->list.erase(std::remove_if(this->list.begin(), this->list.end(),
                                  [&](const Item &i) {
                                    return i.kind != Kind::Litter &&
                                           tiles.count({static_cast<int>(std::floor(i.x)), static_cast<int>(std::floor(i.y))});
                                  }),
                   this->list.end());
}

float ZooItems::foodIn(int exhibit) const {
  float n = 0;
  for (const Item &i : this->list)
    if (i.kind == Kind::Food && i.exhibit == exhibit)
      n += i.units;
  return n;
}

float ZooItems::foodIn(int exhibit, const std::string &food) const {
  float n = 0;
  for (const Item &i : this->list)
    if (i.kind == Kind::Food && i.exhibit == exhibit && i.food == food)
      n += i.units;
  return n;
}

float ZooItems::eat(int id, float units) {
  for (size_t k = 0; k < this->list.size(); k++) {
    Item &i = this->list[k];
    if (i.id != id || i.kind != Kind::Food)
      continue;
    float got = std::min(units, std::max(0.0f, i.units));
    i.units -= got;
    if (i.units <= 0)
      this->list.erase(this->list.begin() + k);
    return got;
  }
  return 0;
}

std::vector<int> ZooItems::ofKind(Kind kind, int exhibit) const {
  std::vector<int> out;
  for (const Item &i : this->list)
    if (i.kind == kind && (exhibit == -2 || i.exhibit == exhibit))
      out.push_back(i.id);
  return out;
}

void ZooItems::update(float seconds, const Fences &fences) {
  this->clock += seconds;
  for (Item &i : this->list) {
    if (i.kind != Kind::Food)
      continue;
    const Fences::Exhibit *ex = fences.exhibit(i.exhibit);
    int animals = ex ? ex->testAnimals : 0;
    i.units -= animals * kEatenPerHour * seconds / kSecondsPerHour;
  }
  this->list.erase(std::remove_if(this->list.begin(), this->list.end(),
                                  [&fences](const Item &i) {
                                    const auto *ex=fences.exhibit(i.exhibit);
                                    return i.kind==Kind::Food && (i.units<=0 || (ex && ex->show));
                                  }),
                   this->list.end());
}

void ZooItems::drawInTank(SDL_Renderer *renderer, const WorldRenderer &view, const WorldMap &map, int tank) const {
  std::vector<Fences::Drawable> out;
  this->onlyTank = tank;
  this->collect(view, map, out);
  this->onlyTank = -2;
  std::stable_sort(out.begin(), out.end(),
                   [](const Fences::Drawable &a, const Fences::Drawable &b) { return a.depth < b.depth; });
  for (const Fences::Drawable &d : out)
    if (d.art)
      d.art->drawAnchored(renderer, d.sx, d.sy, d.side, d.tinted ? &d.tint : nullptr, d.frame);
}

void ZooItems::collect(const WorldRenderer &view, const WorldMap &map,
                       std::vector<Fences::Drawable> &out) const {
  for (const Item &i : this->list) {
    // (in a tank: drawn with it, under the water - unless that's now)
    bool inTank = this->tankAt && this->tankAt(i.x, i.y) >= 0;
    if (this->onlyTank != -2 ? (!inTank || this->tankAt(i.x, i.y) != this->onlyTank) : inTank)
      continue;
    Fences::Drawable d{0, 0, 0, nullptr, CompassDirection::SE, {255, 255, 255, 255}, false};
    if (this->placed(i, view, map, d))
      out.push_back(d);
  }
}

bool ZooItems::placed(const Item &i, const WorldRenderer &view, const WorldMap &map, Fences::Drawable &d) const {
    SDL_Color white{255, 255, 255, 255};
    Animation *a=this->artOf(i);
    if (!a)
      return false;
    const MapTile *t = map.getTile(static_cast<int>(std::floor(i.x)), static_cast<int>(std::floor(i.y)));
    float h = t ? static_cast<float>(t->height) : 0;
    float sx, sy, depth;
    view.worldToScreenF(i.x, i.y, h, sx, sy, depth);
    // ours: art with a single view (no southern frame) kept visible with the
    // view it has, instead of submitting an empty one.
    auto side=a->lightingFrame(CompassDirection::SE,0).surface?CompassDirection::SE:CompassDirection::NE;
    if (i.kind == Kind::Litter) {
      // (each pile faces its own way: the original takes the dropping guest's
      // facing - 0x52da40, its +0x11c & 15 - which isn't kept here; the
      // litter's own number stands in for it, the same after a save)
      const float angle = static_cast<float>(i.id % 4) * 1.5707963f;
      side = view.screenSide(std::sin(angle), -std::cos(angle));
    }
    d = Fences::Drawable{depth - 0.01f, sx, sy, a, side, white, false};
    d.onGround = this->onlyTank == -2;
    d.gx = i.x, d.gy = i.y, d.gz = h;
    // (its frames play, as the original's do: each item from its own start)
    uint32_t ms = a->frameTimeMs() ? a->frameTimeMs() : 100;
    d.frame = static_cast<int>((this->clock + i.id * 0.37f) * 1000.0f / ms);
    return true;
}

// (zoo.exe 0x4333c2: the thing drawn last with a solid pixel under the
// cursor; for a type of cHitThreshold -1 anywhere in its picture's box,
// 0x4ed78f - Marine Mania's food, "Very forgiving hit test" in fish.ai)
int ZooItems::pick(float px, float py, const WorldRenderer &view, const WorldMap &map, float *depthOut) const {
  int found = -1;
  float best = -1e30f;
  for (const Item &i : this->list) {
    Fences::Drawable d{0, 0, 0, nullptr, CompassDirection::SE, {255, 255, 255, 255}, false};
    if (!this->placed(i, view, map, d) || d.depth <= best)
      continue;
    bool hit = d.art->hitTestAnchored(px, py, d.sx, d.sy, d.side, d.frame);
    if (!hit && i.kind == Kind::Food) {
      const std::string file = foodFile(i.food), key = file + "#hit";
      auto it = this->dirtIds.find(key);
      if (it == this->dirtIds.end()) {
        int threshold = 0;
        if (this->rm && this->rm->hasResource(file))
          if (IniReader *ai = this->rm->getIniReader(file)) {
            threshold = ai->getInt("characteristics/integers", "chitthreshold", 0);
            delete ai;
          }
        it = this->dirtIds.emplace(key, threshold).first;
      }
      float left = 0, top = 0, right = 0, bottom = 0;
      hit = it->second < 0 && d.art->anchoredBounds(d.sx, d.sy, d.side, left, top, right, bottom) && px >= left &&
            px < right && py >= top && py < bottom;
    }
    if (!hit)
      continue;
    best = d.depth;
    found = i.id;
  }
  if (depthOut)
    *depthOut = best;
  return found;
}

// zoo.exe 0x4fb45d: its type's name (cNameID); food's with how much is left
// (0x4fd3d4)
std::string ZooItems::nameOf(const Item &i) const {
  if (!this->rm)
    return "";
  if (i.kind == Kind::Dung)
    return this->rm->getString(this->dirtType(i));
  const std::string file = i.kind == Kind::Litter ? "scenery/other/trash.ai" : foodFile(i.food);
  auto it = this->dirtIds.find(file);
  if (it == this->dirtIds.end()) {
    int id = 0;
    if (this->rm->hasResource(file))
      if (IniReader *ai = this->rm->getIniReader(file)) {
        id = ai->getInt("characteristics/integers", "cnameid", 0);
        delete ai;
      }
    it = this->dirtIds.emplace(file, id).first;
  }
  std::string name = it->second > 0 ? this->rm->getString(it->second) : "";
  if (i.kind == Kind::Food) {
    const size_t at = name.find("%s");
    if (at != std::string::npos)
      name.replace(at, 2, this->rm->getString(Original::foodLevelText + Original::foodLevel(i.full > 0 ? i.units / i.full : 0)));
  }
  return name;
}

// ours: share the original food-stage art resolution with optional render passes.
Animation *ZooItems::artOf(const Item &i)const {
    Animation *a = nullptr;
    switch (i.kind) {
    case Kind::Food: {
      float share = i.full > 0 ? i.units / i.full : 0;
      std::string size = share > 0.66f ? "full" : share > 0.33f ? "mid" : "small";
      std::string cacheKey = i.food + "/" + size;
      auto slot = this->foodSlots.find(cacheKey);
      if (slot == this->foodSlots.end()) {
        std::string path;
        if (this->rm && this->rm->hasResource(foodFile(i.food))) {
          if (IniReader *ai = this->rm->getIniReader(foodFile(i.food))) {
            path = ai->get("animations", size == "full" ? "full" : size == "mid" ? "half" : "empty");
            delete ai;
          }
        }
        if (path.size() > 4 && path.compare(path.size() - 4, 4, ".ani") == 0)
          path.resize(path.size() - 4);
        if (path.find('/') == std::string::npos)
          path = "food/" + i.food + "/" + (path.empty() ? size : path) + "/" + (path.empty() ? size : path);
        slot = this->foodSlots.emplace(cacheKey, path).first;
      }
      a = this->art(slot->second);
      if (!a && size == "mid")
        a = this->art("food/" + i.food + "/med/med");
      break;
    }
    case Kind::Dung: {
      // (its size picks the art, as setPooKind 0x4f429d does: 1 small, 2
      // giant, else idle - each named in its .ai's [Animations]:
      // dinopoo.ai's idle is mid, its giant full)
      const std::string type = dinoDung(i) ? "dinopoo" : "poo";
      const int size = static_cast<int>(i.units);
      const std::string anim = size == 1 ? "small" : size == 2 ? "giant" : "idle";
      const std::string cacheKey = "dung/" + type + "/" + anim;
      auto slot = this->foodSlots.find(cacheKey);
      if (slot == this->foodSlots.end()) {
        std::string v;
        if (this->rm && this->rm->hasResource("scenery/other/" + type + ".ai"))
          if (IniReader *ai = this->rm->getIniReader("scenery/other/" + type + ".ai")) {
            v = ai->get("animations", anim, ai->get("animations", "idle"));
            delete ai;
          }
        slot = this->foodSlots.emplace(cacheKey, v.empty() ? std::string() : "objects/" + type + "/" + v + "/" + v).first;
      }
      a = slot->second.empty() ? nullptr : this->art(slot->second);
      if (!a)
        a = this->art("objects/poo/idle/idle");
      break;
    }
    case Kind::Litter:
      // A pile of litter is the object objects/other/trash (zoo.exe 0x52cfbe,
      // made where the guest stood by guestDropLitter 0x52da40):
      // scenery/other/trash.ai, its idle art in four views. items/trash is
      // the guest's inventory icon, a paper on a dark square - drawn on the
      // ground it showed as a small box
      a = this->art("objects/trash/idle/idle");
      break;
    }
  return a;
}
