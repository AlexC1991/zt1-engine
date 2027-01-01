#include <cstdlib>
#include "Fences.hpp"
#include "LightingAssets.hpp"
#include <unordered_map>
#include "Features.hpp"
#include "OriginalConstants.hpp"
#include <random>
#include "Sound.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <queue>

#include "Animation.hpp"
#include "IniReader.hpp"
#include "ItemCatalog.hpp"
#include "RenderSettings.hpp"
#include "GpuTankLayer.hpp"
#include <memory>

// ours: reference path retained for native pixel/state comparisons.
static bool reuseFenceWork = true;
void fenceWorkReuse(bool on) { reuseFenceWork = on; }
static bool composeTanksOnGpu = true; // guarded GPU path; native fallback preserves zoomed-in output
void fenceGpuComposition(bool on) { composeTanksOnGpu = on; }

// Art laid edge to edge drawn as one picture: at the art's own size into a
// clear layer, then the layer enlarged into place. A tank's glass and water
// sides are slanted pieces meeting along stepped edges, a height unit apart:
// each enlarged on its own (at a fractional zoom, every piece starting from
// a slightly different pixel) the steps of one no longer met the next's, a
// line at every piece - in every art look. Drawn 1:1 (or smaller) as it is
static void layered(SDL_Renderer *r, const std::function<void()> &draw) {
  float sx = 1.0f, sy = 1.0f;
  SDL_GetRenderScale(r, &sx, &sy);
  if (sx <= 1.001f && sy <= 1.001f) {
    RenderSettings::layeredDirect++;
    draw();
    return;
  }
  RenderSettings::layeredRuns++;
  // (what's set now, to put back after: the clip in the screen's own pixels -
  // the strips' clips are set that way, each edge rounded once; asked and put
  // back in the zoomed view's units, each lost up to a pixel, and a column
  // between two strips was left undrawn - the grass showing through)
  SDL_Texture *was = SDL_GetRenderTarget(r);
  SDL_Rect view, devView, devClip;
  SDL_GetRenderViewport(r, &view);
  const bool clipped = SDL_RenderClipEnabled(r);
  SDL_SetRenderScale(r, 1.0f, 1.0f);
  SDL_GetRenderClipRect(r, &devClip);
  // (and the viewport: asked in the view's units it comes back rounded, and
  // set back it moved the rest of the frame by up to a pixel)
  SDL_GetRenderViewport(r, &devView);
  SDL_SetRenderScale(r, sx, sy);
  // The part to draw, in the view's units: the clip's, a unit wider each
  // way (the clip, put back, cuts it exactly), kept to the view - a tank's
  // end strips reach a billion pixels out each way
  SDL_Rect whole = {0, 0, view.w, view.h}, clip = whole;
  if (clipped) {
    int x0 = static_cast<int>(std::floor(devClip.x / sx)) - 1, y0 = static_cast<int>(std::floor(devClip.y / sy)) - 1;
    int x1 = static_cast<int>(std::ceil((devClip.x + devClip.w) / sx)) + 1;
    int y1 = static_cast<int>(std::ceil((devClip.y + devClip.h) / sy)) + 1;
    SDL_Rect want = {x0, y0, x1 - x0, y1 - y0};
    if (!SDL_GetRectIntersection(&want, &whole, &clip))
      return;
  }
  if (clip.w <= 0 || clip.h <= 0)
    return;
  static SDL_Texture *layer = nullptr;
  static int lw = 0, lh = 0;
  if (!layer || lw < view.w || lh < view.h) {
    if (layer)
      SDL_DestroyTexture(layer);
    lw = std::max(lw, view.w);
    lh = std::max(lh, view.h);
    layer = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, lw, lh);
    if (layer)
      // (drawn over clear black, its colours already carry their alpha)
      SDL_SetTextureBlendMode(layer, SDL_ComposeCustomBlendMode(
                                         SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
                                         SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD));
  }
  if (!layer) {
    draw();
    return;
  }
  SDL_SetRenderTarget(r, layer);
  SDL_SetRenderScale(r, 1.0f, 1.0f);
  SDL_SetRenderViewport(r, nullptr);
  SDL_SetRenderClipRect(r, &clip);
  SDL_BlendMode mode;
  SDL_GetRenderDrawBlendMode(r, &mode);
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
  ZT_RenderFillRect(r, &clip);
  SDL_SetRenderDrawBlendMode(r, mode);
  const bool zoomedIn = RenderSettings::worldZoomedIn;
  RenderSettings::worldZoomedIn = false; // (the art's own frames, 1:1)
  // (each piece on whole pixels, as at 1x: zoomed in, the view sits at a
  // fraction of a pixel, and pieces half a pixel out drew a line at each join)
  const bool snapWas = RenderSettings::snapEdges;
  RenderSettings::snapEdges = true;
  draw();
  RenderSettings::snapEdges = snapWas;
  RenderSettings::worldZoomedIn = zoomedIn;
  RenderSettings::setScaleMode(layer, RenderSettings::lookFor(sx));
  SDL_SetRenderTarget(r, was);
  // (the viewport and clip in the screen's pixels as they were)
  SDL_SetRenderScale(r, 1.0f, 1.0f);
  SDL_SetRenderViewport(r, &devView);
  SDL_SetRenderClipRect(r, clipped ? &devClip : nullptr);
  SDL_SetRenderScale(r, sx, sy);
  SDL_FRect dst = {static_cast<float>(clip.x), static_cast<float>(clip.y), static_cast<float>(clip.w),
                   static_cast<float>(clip.h)};
  ZT_RenderCopyF(r, layer, &clip, &dst);
}

void drawLayered(SDL_Renderer *renderer, const std::function<void()> &draw) { layered(renderer, draw); }
#include "ResourceManager.hpp"
#include "Utils.hpp"
#include "WorldMap.hpp"
#include "WorldRenderer.hpp"
#include "ZooReader.hpp"

namespace {
// tanks.cfg (zoo.exe loadTankSettings 0x463a0e reads these keys; the
// values are the stock file's)
constexpr int kTankSink = 4;       // initialSink (height units: 0x45b92f takes it off the tiles')
constexpr int kTankSinkShow = 8;   // initialSinkShow (a show tank's, 0x46716e)
constexpr float kWaterOffset = 1.0f; // waterOffset -1: full is a unit under the rim
constexpr int kTankHeight = 5;     // initialHeight
constexpr int kTankHeightShow = 9; // initialHeightShow
constexpr int kMinWallHeight = 2;  // zoo.exe 0x5af226: the walls' least, empty
constexpr int kTankTerrain = 2;    // tankTerrain (sand)
constexpr int kTankTerrainShow = 17; // tankTerrainShow (gunite: showTankLook 0x5ab683)
constexpr int kTankMaxHeight = 20;     // maximumTankHeight
constexpr int kWallPriceDivisor = 5;   // wallHeightPriceDivisor
// (zoo.exe 0x459b19: a base step's price, habitat +0x1a4, is the tiles x
// the world's float +0x64 - measured: a 2 x 2 tank's base step $32)
constexpr int kBaseStepPerTile = 8;
constexpr double kSaltWaterPrice = 1.5;  // saltWater
constexpr double kFreshWaterPrice = 1.0; // freshWater
constexpr float kPurityDecaySeconds = 30.0f; // waterPurityDecayTime 30000 ms
constexpr float kSeeThroughPurity = Original::seeThroughPurity; // (zoo.exe 0x6390b0)

// A tank's water in height units (zoo.exe +0x188), up to its height
// (+0x184) + waterOffset (tankSetWater 0x5ae565 keeps it there); ours keeps
// it as a share of that, Exhibit::water
int waterTop(const Fences::Exhibit &ex) { return std::max(0, ex.wallSub - static_cast<int>(kWaterOffset)); }
int waterUnits(const Fences::Exhibit &ex) {
  const int top = waterTop(ex);
  return top > 0 ? static_cast<int>(std::lround(ex.water * static_cast<float>(top))) : 0;
}
void setWaterUnits(Fences::Exhibit &ex, int units) {
  const int top = waterTop(ex);
  ex.water = top > 0 ? static_cast<float>(std::clamp(units, 0, top)) / static_cast<float>(top) : 0.0f;
}

std::string fileStem(const std::string &file) {
  size_t slash = file.find_last_of('/'), dot = file.find_last_of('.');
  return file.substr(slash + 1, dot - slash - 1);
}
} // namespace

// ----------------------------------------------------------------------------
// Fence types: every fence and tank wall in the registry
// ----------------------------------------------------------------------------
void Fences::loadTypes(ResourceManager *rm) {
  this->rm = rm;
  this->selectArrow.load(rm);
  if (!this->typeList.empty())
    return;
  // How long a point of wear takes (zoo.exe loadDecaySettings 0x465e1a:
  // fences/fence.ai [Decay], milliseconds)
  if (IniReader *decay = rm->getIniReader("fences/fence.ai")) {
    this->minDecayTime = decay->getInt("decay", "mindecaytime", 0) / 1000.0f;
    this->maxDecayTime = decay->getInt("decay", "maxdecaytime", 0) / 1000.0f;
    delete decay;
  }
  std::map<std::string, Animation *> loaded;
  auto anim = [&](const std::string &path) -> Animation * {
    if (path.empty())
      return nullptr;
    auto it = loaded.find(path);
    if (it != loaded.end())
      return it->second;
    Animation *a = rm->hasResource(path + ".ani") ? rm->getAnimation(path) : nullptr;
    loaded[path] = a;
    return a;
  };
  ItemCatalog &catalog = ItemCatalog::get();
  catalog.load(rm);
  for (const CatalogItem &item : catalog.all()) {
    if (item.file.rfind("fences/", 0) != 0)
      continue;
    IniReader *ai = rm->getIniReader(item.file);
    if (!ai)
      continue;
    FenceType t;
    t.file = item.file;
    t.key = fileStem(item.file);
    t.savedKey = item.registryKey.empty() ? t.key : item.registryKey;
    t.name = item.name;
    t.cost = item.cost;
    t.height = item.height;
    t.gateCost = ai->getInt("g/characteristics/integers", "cpurchasecost", t.cost);
    // (zoo.exe ZTFenceType's load, slot 0x64 0x4bb6f6: a [TankFence] section
    // sets +0x192 and +0x193, a [HabitatFence] one +0x192 - the eight files
    // with [TankFence] are the ones the registry lists as tankwall)
    t.tank = item.registrySection == "tankwall";
    t.showFence = item.showFence;
    t.zooWall = item.members.count("zoowall") > 0;
    // (the section's name is what counts, empty or not: the file's text)
    {
      int size = 0;
      char *text = static_cast<char *>(rm->getFileContent(item.file, &size));
      const std::string s = text && size > 0 ? Utils::string_to_lower(std::string(text, static_cast<size_t>(size))) : "";
      std::free(text);
      t.habitatFence = s.find("[habitatfence]") != std::string::npos || s.find("[tankfence]") != std::string::npos;
    }
    // An animation value is a path (fences/tank1/g/gate/gate.ani) or a
    // name under fences/<key>/<sub>/
    auto artOf = [&](const std::string &sub, const std::string &key) -> Animation * {
      std::string v = ai->get(sub + "/animations", key);
      if (v.empty())
        v = ai->get("animations", key);
      if (v.empty())
        return nullptr;
      v = Utils::string_to_lower(v);
      if (v.find('/') != std::string::npos) {
        size_t dot = v.rfind(".ani");
        return anim(dot == std::string::npos ? v : v.substr(0, dot));
      }
      return anim("fences/" + t.key + "/" + sub + "/" + v + "/" + v);
    };
    const char *subs[2] = {"f", "g"};
    for (int s = 0; s < 2; s++) {
      t.art[s][0] = artOf(subs[s], "idle");
      t.art[s][1] = artOf(subs[s], "idle30p");
      t.art[s][2] = artOf(subs[s], "idle30n");
    }
    t.hasGate = t.art[1][0] != nullptr;
    if (!t.art[1][0]) // no gate art: the fence's own
      for (int i = 0; i < 3; i++)
        t.art[1][i] = t.art[0][i];
    if (t.tank) {
      const char *keys[4][3] = {{"blidle", "mlidle", "tlidle"},
                                {"bmidle", "mmidle", "tmidle"},
                                {"bridle", "mridle", "tridle"},
                                {"blridle", "mlridle", "tlridle"}};
      for (int c = 0; c < 4; c++)
        for (int l = 0; l < 3; l++)
          t.tankArt[c][l] = artOf("f", keys[c][l]);
      t.tankLow[0] = artOf("f", "tblidle");
      t.tankLow[1] = artOf("f", "tbmidle");
      t.tankLow[2] = artOf("f", "tbridle");
      t.tankLow[3] = t.tankLow[1];
      t.portal = artOf("f", "portal");
      if (!t.portal) t.portal = artOf("g", "portal");
      t.portalOpenSound = ai->get("portalsounds", "cPortalOpenSound");
      t.portalCloseSound = ai->get("portalsounds", "cPortalCloseSound");
      t.portalOpenAtten = ai->getInt("portalsounds", "cPortalOpenSoundAtten", 0);
      t.portalCloseAtten = ai->getInt("portalsounds", "cPortalCloseSoundAtten", 0);
      t.platform = artOf("g", "platform");
      t.ladder = artOf("g", "ladder");
      {
        std::string v = Utils::string_to_lower(ai->get("g/animations", "ladder"));
        size_t at = v.find("ladrin");
        if (at != std::string::npos) {
          v = v.substr(0, at) + "ladrout/ladrout";
          t.ladderOut = anim(v);
        }
      }
    }
    const std::string fints = "f/characteristics/integers";
    t.life = ai->getInt(fints, "clife", 10);
    t.decayedLife = ai->getInt(fints, "cdecayedlife", 5);
    t.decayDelta = ai->getInt(fints, "cdecaydelta", 25);
    t.strength = ai->getInt(fints, "cstrength", 200);
    t.jumpable = ai->getInt(fints, "cisjumpable", 0) != 0;
    t.climbable = ai->getInt(fints, "cisclimbable", 0) != 0;
    t.seeThrough = ai->getInt(fints, "cseethrough", 0) != 0;
    t.noDrawWater = ai->getInt(fints, "cnodrawwater", 0) != 0;
    t.gateSeeThrough = ai->getInt("g/characteristics/integers", "cseethrough", 0) != 0;
    t.gateHeight = ai->getInt("g/characteristics/integers", "cheight", t.height);
    t.electrified = ai->getInt(fints, "ciselectrified", 0) != 0;
    t.indestructible = ai->getInt(fints, "cindestructible", 0) != 0 || t.zooWall || t.tank;
    t.det[0] = artOf("f", "det");
    t.det[1] = artOf("f", "det30p");
    t.det[2] = artOf("f", "det30n");
    t.broke[0] = artOf("f", "broke");
    t.broke[1] = artOf("f", "broke30p");
    t.broke[2] = artOf("f", "broke30n");
    // A fence with no worn or broken art (the white picket fence: plain
    // [Animations], idle only) never wears in the original: zoo.exe picks
    // a worn or broken fence's art by its life (0x416ee8 fenceSetArtByLife,
    // from fenceRefreshArt 0x4268da; its animation object 0x4268b7) and, without it,
    // crashes loading the zoo. Real saves only ever have such fences at
    // full life.
    if (!t.det[0] && !t.broke[0])
      t.indestructible = true;
    delete ai;
    if (t.art[0][0])
      this->typeList.push_back(t);
  }
  this->water = nullptr;
  // The tank filter, listed with the fences
  for (const CatalogItem &item : catalog.all()) {
    if (item.registrySection != "filter" && item.file != "scenery/other/filter1.ai")
      continue;
    IniReader *ai = rm->getIniReader(item.file);
    if (!ai)
      continue;
    FilterType f;
    const std::string ints = "characteristics/integers";
    f.file = item.file;
    f.cost = item.cost;
    // (in half tiles: the filter's 2 x 2 is a tile)
    f.footprintX = std::max(1, (ai->getInt(ints, "cfootprintx", 2) + 1) / 2);
    f.footprintY = std::max(1, (ai->getInt(ints, "cfootprinty", 2) + 1) / 2);
    f.startHealth = ai->getInt(ints, "cstartinghealth", 10);
    f.decayedHealth = ai->getInt(ints, "cdecayedhealth", 5);
    f.decayTime = static_cast<float>(std::max(1, ai->getInt(ints, "cdecaytime", 200)));
    f.filterDelay = static_cast<float>(std::max(1, ai->getInt(ints, "cfilterdelay", 50)));
    f.upkeep = ai->getInt(ints, "cfilterupkeep", 50);
    f.clean = ai->getInt(ints, "cfiltercleanamount", 10);
    f.decayedClean = ai->getInt(ints, "cfilterdecayedcleanamount", 5);
    auto art = [&](const std::string &key) -> Animation * {
      std::string v = Utils::string_to_lower(ai->get("animations", key));
      size_t dot = v.rfind(".ani");
      return v.empty() ? nullptr : anim(dot == std::string::npos ? v : v.substr(0, dot));
    };
    f.idle = art("idle");
    f.decayed = art("decayed");
    f.off = art("off");
    f.broken = art("broken");
    // (loadZTTankFilterType 0x4c44aa: [FilterSounds])
    f.healthySound = Utils::string_to_lower(ai->get("filtersounds", "chealthysound"));
    f.decayedSound = Utils::string_to_lower(ai->get("filtersounds", "cdecayedsound"));
    f.healthyAtten = ai->getInt("filtersounds", "chealthyatten", 0);
    f.decayedAtten = ai->getInt("filtersounds", "cdecayedatten", 0);
    delete ai;
    this->filterKinds[f.file] = f;
    if (f.file == "scenery/other/filter1.ai") this->filterKind = f;
  }
  SDL_Log("[Fences] %zu fence types", this->typeList.size());
}

bool Fences::showPortal(const Edge &e, int &show, int &home) const {
  if(!this->at(e))return false;
  int ax=e.x-(e.alongX?0:1),ay=e.y-(e.alongX?1:0);
  const Exhibit *a=this->exhibit(this->exhibitAt(ax,ay));
  const Exhibit *b=this->exhibit(this->exhibitAt(e.x,e.y));
  if(!a || !b || a->id==b->id || !a->tank || !b->tank || a->show==b->show ||
     !a->filling || !b->filling || std::abs(a->wallTop()-b->wallTop())>0.01f ||
     a->wallSub<Original::portalMinWallHeight || b->wallSub<Original::portalMinWallHeight)return false;
  const auto pair=std::make_pair(a->show?a->id:b->id,a->show?b->id:a->id);
  const auto found=reuseFenceWork?sharedPortalCache.find(pair):sharedPortalCache.end();
  // (a piece that isn't their portal: no need to add up both tanks' water,
  // asked of every wall between them each frame)
  if(found!=sharedPortalCache.end() && !(e==found->second))return false;
  if(waterLevel(*a)<=0 || waterLevel(*b)<=0)return false;
  show=pair.first;home=pair.second;
  if(found!=sharedPortalCache.end())return true;
  std::vector<Edge> shared;
  for(const auto &[edge,piece]:this->edges) {
    int ax=edge.x-(edge.alongX?0:1),ay=edge.y-(edge.alongX?1:0);
    int left=this->exhibitAt(ax,ay),right=this->exhibitAt(edge.x,edge.y);
    if((left==show && right==home)||(left==home && right==show))shared.push_back(edge);
  }
  // The original's ui/help/portal.txt requires three adjacent segments.
  // Keep the portal off the corners and use one straight shared run.
  std::vector<Edge> longest;
  for (const Edge &start : shared) {
    Edge previous=start;
    if(start.alongX)--previous.x;else --previous.y;
    if(std::find(shared.begin(),shared.end(),previous)!=shared.end())continue;
    std::vector<Edge> run;
    Edge at=start;
    while(std::find(shared.begin(),shared.end(),at)!=shared.end()) {
      run.push_back(at);
      if(at.alongX)++at.x;else ++at.y;
    }
    if(run.size()>longest.size())longest=std::move(run);
  }
  const Edge portal=longest.size()>=3?longest[longest.size()/2]:Edge{false,-1,-1};
  if(reuseFenceWork)sharedPortalCache[pair]=portal;
  return longest.size()>=3 && e==portal;
}

const FenceType *Fences::portalType(const Edge &edge) const {
  int show=-1,home=-1;
  if(!showPortal(edge,show,home))return nullptr;
  if(const auto *p=at(edge))
    if(p->type>=0 && typeList[p->type].portal)return &typeList[p->type];
  for(const auto &[boundary,p]:this->edges)
    if((p.tank==show || p.tank2==show) && p.type>=0 &&
       typeList[p.type].showFence && typeList[p.type].portal)return &typeList[p.type];
  return nullptr;
}

int Fences::typeIndex(const std::string &key) const {
  for (size_t i = 0; i < this->typeList.size(); i++)
    if (this->typeList[i].key == key)
      return static_cast<int>(i);
  // (or by the name an original saved zoo gives it: tankwal1)
  for (size_t i = 0; i < this->typeList.size(); i++)
    if (this->typeList[i].savedKey == key)
      return static_cast<int>(i);
  return -1;
}

void Fences::clear() {
  sharedPortalCache.clear();
  keptTanks.reset();
  this->edges.clear();
  this->wallBehind.clear();
  this->tilesChanged();
  this->exhibitList.clear();
  this->filterList.clear();
  this->upkeepOwed = 0;
  this->preview.clear();
  this->placed = 0;
  this->made = 0;
  this->nameCounter = 1;
}

// ----------------------------------------------------------------------------
// The map's fences
// ----------------------------------------------------------------------------
void Fences::load(const ZooReader &reader, WorldMap &map) {
  this->clear();
  for (const ZooReader::ZooObject &obj : reader.getObjects()) {
    // (fences, and tank walls: Marine Mania's maps and saved zoos keep them
    // as their own class)
    if (obj.className != "fences" && obj.className != "tankwall")
      continue;
    int type = this->typeIndex(obj.subClass);
    if (type < 0)
      continue;
    int facing = 4;
    if (obj.decoded) {
      facing = static_cast<int>(obj.direction & 6);
    } else if (obj.payload.size() >= 20) {
      uint32_t f = 0;
      std::memcpy(&f, obj.payload.data() + 16, 4);
      facing = static_cast<int>(f & 6);
    }
    Edge e;
    Piece p;
    p.type = type;
    if (obj.decoded && obj.hasCondition)
      p.life = static_cast<float>(obj.life);
    p.gate = obj.typeName == "g";
    p.facing = facing;
    p.ownerX = obj.x >= 0 ? obj.x / 64 : (obj.x - 63) / 64;
    p.ownerY = obj.y >= 0 ? obj.y / 64 : (obj.y - 63) / 64;
    if (facing == 0 || facing == 4) {
      e.alongX = true;
      e.x = p.ownerX;
      e.y = static_cast<int>(std::lround(obj.y / 64.0));
    } else {
      e.alongX = false;
      e.x = static_cast<int>(std::lround(obj.x / 64.0));
      e.y = p.ownerY;
    }
    p.order = this->placed++;
    if (const Piece *old = this->at(e)) {
      const FenceType &was = this->typeList[old->type], &now = this->typeList[p.type];
      if (was.zooWall || now.zooWall) {
        this->wallBehind[e] = *old;
      } else if (was.habitatFence && !now.habitatFence) {
        // (a decoration on a wall that parts the ground - a rope along a
        // tank's wall - leaves the wall the edge's piece: the original keeps
        // both entities, and only the wall parts the habitats (0x44d598).
        // measured 11-28, the Lab's Play original, Marine Mania tutorial 3:
        // "Polar World Tank" stands with post-and-rope on four of its wall
        // pieces; ours kept the rope, the tank never closed and its polar
        // bears walked out "escaped". ours: the rope kept behind it, saved
        // and drawn with it)
        this->wallBehind[e] = p;
        continue;
      } else if (!was.habitatFence && now.habitatFence) {
        this->wallBehind[e] = *old;
      } else if (old->ownerX != p.ownerX || old->ownerY != p.ownerY) {
        // (two fences back to back, one on each tile's side: both stand -
        // measured 12-26, the Lab's Play original: a wall laid along a sunk
        // tank's own, on the ground above it, is drawn there; ours kept the
        // last and lost the other. Which is the tank's: ownWallFirst)
        this->wallBehind[e] = *old;
      }
    }
    this->edges[e] = p;
  }
  // Ground the map already shuts off (pockets behind the zoo's walls) isn't
  // an exhibit: remembered as it is
  this->updateExhibits(map, 1, 0, 1, true);
  this->mapRef = &map;
  this->mapEdit = &map;
  this->mapW = map.getWidth();
  this->mapH = map.getHeight();
  // The entrance's pieces, where the map stands them
  std::vector<GateSpot> gates;
  for (const ZooReader::ZooObject &obj : reader.getObjects()) {
    if (obj.className != "building" || !this->isZooGate(obj.typeName))
      continue;
    GateSpot g;
    g.type = obj.typeName;
    g.x = obj.x / 64.0f;
    g.y = obj.y / 64.0f;
    if (obj.payload.size() >= 20)
      std::memcpy(&g.facing, obj.payload.data() + 16, 4);
    gates.push_back(g);
  }
  this->entranceX = reader.getEntranceX();
  this->entranceY = reader.getEntranceY();
  this->findInside(gates);
  SDL_Log("[Fences] %zu fence pieces from the map", this->edges.size());
}

// Inside the main zoo wall, as the original works it out when a zoo loads
// (zoo.exe worldLoad 0x452e13 -> 0x594729): every tile starts inside (tile
// flag 0x40, set by 0x4c6964), then from the entrance it steps out of the
// gate the way the gate faces and floods from there (0x594848/0x5947c3),
// marking tiles outside. The flood stops at the entrance's pieces (0x59486c:
// isZooGate) and at fences of [Member] zoowall (0x5947b2: ZTFenceType+0x190,
// set by loadConfig 0x4bb8ed). What it can't reach - across the water, past
// the map's edge, under a glass dome - is inside. (Flooding in from the
// map's edges instead left Jungle River, Lunar, the crater and the resort
// with nowhere to build.)
void Fences::findInside(const std::vector<GateSpot> &gates) {
  int insideCount = 0;
  this->inside.assign(static_cast<size_t>(mapW) * mapH, 1);
  // The entrance is a building in the wall's gap: its footprint (from
  // scenery/other/<type>.ai, turned with its facing) closes the gap. Its
  // pieces are the buildings of [Member] zoogate - the gate itself and, on
  // some maps, side pieces either side of it (Tundra's fgate1 and fgate2:
  // left out, the inside leaked away through them and nothing could be built)
  std::vector<uint8_t> gate(static_cast<size_t>(mapW) * mapH, 0);
  std::vector<std::vector<std::pair<int, int>>> foot(gates.size());
  for (size_t i = 0; i < gates.size(); i++) {
    const GateSpot &g = gates[i];
    const std::string &t = g.type;
    int fx = 6, fy = 2;
    if (IniReader *ai = this->rm ? this->rm->getIniReader("scenery/other/" + t + ".ai") : nullptr) {
      fx = ai->getInt("characteristics/integers", "cfootprintx", fx);
      fy = ai->getInt("characteristics/integers", "cfootprinty", fy);
      delete ai;
    }
    // Footprints are in half tiles (a bathroom's 2 x 2 is a tile)
    fx = (fx + 1) / 2;
    fy = (fy + 1) / 2;
    if ((g.facing & 6) == 2 || (g.facing & 6) == 6)
      std::swap(fx, fy);
    float cx = g.x, cy = g.y;
    for (int y = static_cast<int>(std::floor(cy - fy / 2.0f)); y < cy + fy / 2.0f; y++)
      for (int x = static_cast<int>(std::floor(cx - fx / 2.0f)); x < cx + fx / 2.0f; x++)
        if (x >= 0 && y >= 0 && x < mapW && y < mapH) {
          gate[y * mapW + x] = 1;
          foot[i].push_back({x, y});
        }
  }
  this->building = gate;
  // The entrance itself: the piece standing on the map's entrance tile
  // (zoo.exe 0x594729: that tile's object; none there, no flood). With no
  // entrance tile known (ours: a zoo made without one), the piece whose type
  // ends in "gate" (fgate, aqgate; not the side pieces fgate1, aqtick1)
  int main = -1, x = 0, y = 0;
  if (this->entranceX >= 0 && this->entranceY >= 0) {
    x = this->entranceX;
    y = this->entranceY;
    for (size_t i = 0; i < gates.size() && main < 0; i++)
      for (auto [fx, fy] : foot[i])
        if (fx == x && fy == y)
          main = static_cast<int>(i);
  } else {
    for (size_t i = 0; i < gates.size(); i++) {
      const std::string &t = gates[i].type;
      if (main < 0 || (t.size() >= 4 && t.compare(t.size() - 4, 4, "gate") == 0))
        main = static_cast<int>(i);
    }
    if (main >= 0) {
      x = static_cast<int>(std::floor(gates[main].x));
      y = static_cast<int>(std::floor(gates[main].y));
    }
  }
  if (main >= 0)
    SDL_Log("[Fences] entrance %d,%d: %s facing %d", x, y, gates[main].type.c_str(),
            static_cast<int>(gates[main].facing & 6));
  else
    SDL_Log("[Fences] entrance %d,%d: no entrance piece on it, all of the map inside", x, y);
  std::vector<uint8_t> mainFoot(static_cast<size_t>(mapW) * mapH, 0);
  if (main >= 0)
    for (auto [fx, fy] : foot[main])
      mainFoot[fy * mapW + fx] = 1;
  std::queue<std::pair<int, int>> q;
  // Out of the gate the way it faces (0 N, 2 E, 4 S, 6 W: -y, +x, +y, -x),
  // to the first tile it doesn't stand on (zoo.exe 0x594729)
  if (main >= 0) {
    const int f = static_cast<int>(gates[main].facing) & 6;
    const int sx = f == 2 ? 1 : f == 6 ? -1 : 0, sy = f == 0 ? -1 : f == 4 ? 1 : 0;
    do {
      x += sx;
      y += sy;
    } while (x >= 0 && y >= 0 && x < mapW && y < mapH && mainFoot[y * mapW + x]);
    if (x >= 0 && y >= 0 && x < mapW && y < mapH) {
      this->inside[y * mapW + x] = 0;
      q.push({x, y});
    }
  }
  auto zooWall = [&](const Edge &e) {
    const Piece *p = this->at(e);
    auto behind = this->wallBehind.find(e);
    return (p && this->typeList[p->type].zooWall) ||
           (behind != this->wallBehind.end() && this->typeList[behind->second.type].zooWall);
  };
  while (!q.empty()) {
    auto [x, y] = q.front();
    q.pop();
    const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (auto &dd : d) {
      int nx = x + dd[0], ny = y + dd[1];
      if (nx < 0 || ny < 0 || nx >= mapW || ny >= mapH || !this->inside[ny * mapW + nx] ||
          gate[ny * mapW + nx])
        continue;
      Edge e;
      if (nx != x) {
        e.alongX = false;
        e.x = std::max(x, nx);
        e.y = y;
      } else {
        e.alongX = true;
        e.x = x;
        e.y = std::max(y, ny);
      }
      if (zooWall(e))
        continue;
      this->inside[ny * mapW + nx] = 0;
      q.push({nx, ny});
    }
  }
  for (uint8_t v : this->inside)
    insideCount += v;
  SDL_Log("[Fences] %d of %d tiles inside the zoo wall", insideCount, mapW * mapH);
}

// A building of [Member] zoogate (scenery/other/<type>.ai): the entrance's
// gate, and on some maps the side pieces either side of it - Tundra's
// fgate1 and fgate2 (left out, the inside leaked away through them and
// nothing could be built) - zoo.exe isZooGate 0x4a4389: the type's [Member]
// list (its slot 0x30) holds 'zoogate'. ours: a type whose file can't be
// read counts by its name ending in 'gate'
bool Fences::isZooGate(const std::string &t) const {
  auto it = this->gateTypes.find(t);
  if (it != this->gateTypes.end())
    return it->second;
  int size = 0;
  char *text = this->rm ? static_cast<char *>(this->rm->getFileContent("scenery/other/" + t + ".ai", &size)) : nullptr;
  bool found = false;
  if (!text)
    found = t.size() >= 4 && t.compare(t.size() - 4, 4, "gate") == 0;
  else {
    bool member = false;
    for (int i = 0; i < size && !found;) {
      int end = i;
      while (end < size && text[end] != '\n')
        end++;
      std::string line = Utils::string_to_lower(std::string(text + i, static_cast<size_t>(end - i)));
      line = line.substr(0, line.find(';'));
      line.erase(0, line.find_first_not_of(" \t\r"));
      line.erase(line.find_last_not_of(" \t\r") + 1);
      if (!line.empty() && line.front() == '[')
        member = line == "[member]";
      else if (member && line == "zoogate")
        found = true;
      i = end + 1;
    }
    free(text);
  }
  this->gateTypes[t] = found;
  return found;
}

const Fences::Piece *Fences::at(const Edge &e) const {
  auto it = this->edges.find(e);
  return it == this->edges.end() ? nullptr : &it->second;
}

// New pieces stand on the side of the tile above a horizontal edge (facing
// south) or right of a vertical one (facing west), as the map's do
Fences::Piece Fences::ownerFor(const Edge &e, const WorldMap &map) {
  Piece p;
  if (e.alongX) {
    p.ownerX = e.x;
    p.ownerY = e.y > 0 ? e.y - 1 : e.y;
    p.facing = e.y > 0 ? 4 : 0;
  } else {
    p.ownerY = e.y;
    p.ownerX = e.x < map.getWidth() ? e.x : e.x - 1;
    p.facing = e.x < map.getWidth() ? 6 : 2;
  }
  return p;
}

bool Fences::insideZoo(int x, int y) const {
  if (x < 0 || y < 0 || x >= mapW || y >= mapH || this->inside.empty())
    return false;
  // (editing a map in the Lab: anywhere on it)
  if (this->editing)
    return true;
  return this->inside[y * mapW + x] != 0;
}

bool Fences::outsideZooWall(const Edge &e, const WorldMap &map) const {
  int ax = e.alongX ? e.x : e.x - 1, ay = e.alongX ? e.y - 1 : e.y;
  for (auto [tx, ty] : {std::make_pair(ax, ay), std::make_pair(e.x, e.y)}) {
    const MapTile *t = map.getTile(tx, ty);
    if (t && t->terrainType != 9 && t->terrainType != 10 && !this->insideZoo(tx, ty))
      return true;
  }
  return false;
}

bool Fences::canPlace(const Edge &e, const WorldMap &map) const {
  return this->fit(e, map) == Fit::Ok;
}

Fences::Fit Fences::tileFit(int x, int y, const WorldMap &map, bool lakeOk) const {
  const MapTile *t = map.getTile(x, y);
  if (!t || (!lakeOk && (t->terrainType == 9 || t->terrainType == 10)))
    return Fit::Outside;
  if (x >= 0 && y >= 0 && x < this->mapW && y < this->mapH &&
      !this->building.empty() && this->building[y * this->mapW + x])
    return Fit::InTheWay;
  if (!this->insideZoo(x, y))
    return Fit::Outside;
  return Fit::Ok;
}

Fences::Fit Fences::fit(const Edge &e, const WorldMap &map) const {
  const int W = map.getWidth(), H = map.getHeight();
  if (e.alongX) {
    if (e.x < 0 || e.x >= W || e.y < 1 || e.y > H - 1)
      return Fit::Outside;
  } else {
    if (e.y < 0 || e.y >= H || e.x < 1 || e.x > W - 1)
      return Fit::Outside;
  }
  // A fence there already: the fence tool's kind replaces it (zoo.exe
  // 0x486965: any kind, a gate staying a gate; not the zoo's wall, not a
  // tank's, not with a tank wall)
  if (auto have = this->edges.find(e); have != this->edges.end()) {
    const Piece &p = have->second;
    if (!replaceable(p, this->previewType))
      return Fit::InTheWay;
    return Fit::Ok;
  }
  // Something standing across it
  if (this->edgeBlocked && this->edgeBlocked(e))
    return Fit::InTheWay;
  // The tiles either side: inside the zoo, not water, no building
  int ax = e.alongX ? e.x : e.x - 1, ay = e.alongX ? e.y - 1 : e.y;
  // Across a path (a path tile both sides): not with Features::noFenceOnPath
  // (the original lets it, and a tank then asks to clear the path, 10552);
  // along a path's side is fine
  if (Features::noFenceOnPath && map.isPath(ax, ay) && map.isPath(e.x, e.y))
    return Fit::InTheWay;
  // Inside a tank (zoo.exe fenceEdgeAllowed 0x4e027a: the tile's habitat a
  // tank, slot 0x20): only a tank wall (type +0x193, [TankFence]) of the
  // tank's own kind (+0x6f cIsShowFence against a show tank, habitat +0x4)
  // - measured 2026-11-18 in Play original: an exhibit tank's inner edges
  // take Concrete Edge and Glass and the Atlantean wall, not Striped
  // Scooped Edges (a show wall) nor an iron bar fence. (The original asks
  // of the tile under the cursor; an edge with no piece and a tank on one
  // side only isn't left by a closed tank, so either side's tank is asked)
  const FenceType *tool = this->previewType >= 0 && this->previewType < static_cast<int>(this->typeList.size())
                              ? &this->typeList[this->previewType]
                              : nullptr;
  for (auto [tx, ty] : {std::make_pair(ax, ay), std::make_pair(e.x, e.y)})
    if (const Exhibit *x = this->exhibit(this->exhibitAt(tx, ty)); x && x->tank)
      if (!tool || !tool->tank || tool->showFence != x->show)
        return Fit::InTheWay;
  Fit worst = Fit::Ok;
  for (auto [tx, ty] : {std::make_pair(ax, ay), std::make_pair(e.x, e.y)}) {
    Fit f = this->tileFit(tx, ty, map);
    if (f == Fit::Outside)
      return f;
    if (f == Fit::InTheWay)
      worst = f;
  }
  return worst;
}

bool Fences::replaceable(const Piece &p, int type) const {
  if (type < 0 || type >= static_cast<int>(this->typeList.size()) || p.tank >= 0)
    return false;
  if (p.type >= 0 && p.type < static_cast<int>(this->typeList.size()) && this->typeList[p.type].zooWall)
    return false;
  return !this->typeList[type].zooWall && !this->typeList[type].tankArt[1][0];
}

void Fences::place(const Edge &e, int type, int drag, const WorldMap &map) {
  sharedPortalCache.clear();
  if (auto have = this->edges.find(e); have != this->edges.end()) {
    // Over one already: replaced by a new one of this kind (a gate stays a
    // gate)
    if (!replaceable(have->second, type))
      return;
    have->second.type = type;
    have->second.life = static_cast<float>(this->typeList[type].life);
    have->second.period = 0; // (a new piece: its own decay time, 0x5b391c)
    have->second.order = this->placed++;
    have->second.drag = drag;
    have->second.open = 0;
    have->second.animMs = 0; // (a new piece: its animation from the start)
    return;
  }
  if (!this->canPlace(e, map))
    return;
  Piece p = ownerFor(e, map);
  p.type = type;
  p.life = static_cast<float>(this->typeList[type].life);
  p.order = this->placed++;
  p.drag = drag;
  this->edges[e] = p;
}

std::vector<uint8_t> Fences::fencedSides(int width, int height) const {
  std::vector<uint8_t> sides(static_cast<size_t>(width) * height, 0);
  auto mark = [&](int x, int y, int bit) {
    if (x >= 0 && y >= 0 && x < width && y < height)
      sides[static_cast<size_t>(y) * width + x] |= static_cast<uint8_t>(1 << bit);
  };
  auto each = [&](const std::map<Edge, Piece> &list) {
    for (const auto &[e, p] : list)
      if (e.alongX)
        mark(e.x, e.y, 0), mark(e.x, e.y - 1, 2);
      else
        mark(e.x, e.y, 3), mark(e.x - 1, e.y, 1);
  };
  each(this->edges);
  each(this->wallBehind);
  return sides;
}

void Fences::ownWallFirst(const Exhibit &ex) {
  for (auto &[e, behind] : this->wallBehind) {
    auto it = this->edges.find(e);
    if (it != this->edges.end() && this->typeList[behind.type].tank && ex.tiles.count({behind.ownerX, behind.ownerY}) &&
        !ex.tiles.count({it->second.ownerX, it->second.ownerY}) &&
        (!this->typeList[it->second.type].tank || it->second.tank < 0))
      std::swap(it->second, behind);
  }
}

void Fences::indexTiles() {
  int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
  for (const Exhibit &ex : this->exhibitList)
    if (ex.named)
      for (auto [x, y] : ex.tiles)
        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
  this->tileX0 = x0, this->tileY0 = y0;
  this->tileW = x1 >= x0 ? x1 - x0 + 1 : 0, this->tileH = y1 >= y0 ? y1 - y0 + 1 : 0;
  this->tileExhibit.assign(static_cast<size_t>(this->tileW) * this->tileH, -1);
  for (const Exhibit &ex : this->exhibitList)
    if (ex.named)
      for (auto [x, y] : ex.tiles) {
        int &at = this->tileExhibit[static_cast<size_t>(y - y0) * this->tileW + (x - x0)];
        if (at == -1) // (the first in the list, as the search finds)
          at = ex.id;
      }
  this->tileIndexed = true;
}

int Fences::exhibitAt(int x, int y) const {
  if (this->tileIndexed) {
    if (x < this->tileX0 || y < this->tileY0 || x - this->tileX0 >= this->tileW || y - this->tileY0 >= this->tileH)
      return -1;
    return this->tileExhibit[static_cast<size_t>(y - this->tileY0) * this->tileW + (x - this->tileX0)];
  }
  for (const Exhibit &ex : this->exhibitList)
    if (ex.named && ex.tiles.count({x, y}))
      return ex.id;
  return -1;
}

// (zoo.exe habitatsMatchAcross 0x45ce9a, 0x45cf03, 0x45cf65: whether a tile and
// its neighbour lie in the same habitat - ours compares exhibitAt of the two
// sides of an edge)
int Fences::exhibitOf(const Edge &e) const {
  // The tiles either side of it
  const int a = e.alongX ? this->exhibitAt(e.x, e.y - 1) : this->exhibitAt(e.x - 1, e.y);
  const int b = this->exhibitAt(e.x, e.y);
  if (a < 0 || b < 0 || a == b)
    return a >= 0 ? a : b;
  const Piece *p = this->at(e);
  if (!p || !p->gate)
    return a;
  // A gate between two exhibits is the gate of one of them (each habitat
  // keeps its own, +0x8c and +0x90, habitatSetGate 0x46616c). ours: the
  // piece doesn't say whose, so it's the one that has no other way out to the
  // zoo; a tank's platform is the tank's
  if (p->tank >= 0) {
    const Exhibit *other = this->exhibit(a);
    return p->tank == b && other && !other->tank ? b : a;
  }
  const bool outA = this->reachesZoo(a, &e), outB = this->reachesZoo(b, &e);
  // (both or neither: the older one's - the other was closed against it)
  return outA != outB ? (outA ? b : a) : std::min(a, b);
}

bool Fences::reachesZoo(int from, const Edge *but) const {
  std::vector<std::pair<int, int>> gates; // each gate's two sides
  for (const auto &[o, q] : this->edges)
    if (q.gate && q.tank < 0 && !(but && o == *but))
      gates.push_back({o.alongX ? this->exhibitAt(o.x, o.y - 1) : this->exhibitAt(o.x - 1, o.y),
                       this->exhibitAt(o.x, o.y)});
  std::set<int> seen{from};
  for (bool more = true; more;) {
    more = false;
    for (const auto &[c, d] : gates) {
      if (c == d || seen.count(c) == seen.count(d))
        continue;
      const int next = seen.count(c) ? d : c;
      if (next < 0)
        return true;
      seen.insert(next);
      more = true;
    }
  }
  return false;
}

// zoo.exe 0x411285 (habitatPastGateTile): the habitat's gate tile (+0x8c)
// stepped across its gate's side (+0x90, 0x40fa92) when that tile is the
// habitat's own, else the gate tile itself - the tile outside the gate; no
// gate, 0. ours: the gate is the exhibit's gate piece (the original keeps
// one, set by 0x435a0d); a tank's is its platform, not a portal into another
// tank (measured: 12-23, the scenario 41 zoo - all ten tanks' +0x8c the
// tile inside the platform, +0x90 its side)
bool Fences::pastGateTile(int exhibit, int &x, int &y) const {
  const Exhibit *ex = this->exhibit(exhibit);
  if (!ex)
    return false;
  bool found = false;
  for (const auto &[e, p] : this->edges) {
    if (!p.gate || (p.tank >= 0) != ex->tank)
      continue;
    const int ax = e.alongX ? e.x : e.x - 1, ay = e.alongX ? e.y - 1 : e.y;
    const bool aIn = this->exhibitAt(ax, ay) == exhibit, bIn = this->exhibitAt(e.x, e.y) == exhibit;
    if (aIn == bIn)
      continue;
    const int ox = aIn ? e.x : ax, oy = aIn ? e.y : ay;
    const bool between = this->exhibitAt(ox, oy) >= 0;
    if (between && (ex->tank || found || this->exhibitOf(e) != exhibit))
      continue;
    x = ox;
    y = oy;
    found = true;
    if (!between)
      return true;
  }
  return found;
}

// zoo.exe 0x50adf9 (habitatLeadsThrough): out through the first's gate and
// then each next one's, whether the second is met before the zoo's own ground
bool Fences::leadsThrough(int from, int to) const {
  for (size_t n = 0; n <= this->exhibitList.size(); n++) {
    int x, y;
    if (!this->pastGateTile(from, x, y))
      return false;
    from = this->exhibitAt(x, y);
    if (from < 0 || from == to)
      return from == to;
  }
  return false;
}

void Fences::updateGates(float seconds, const std::function<bool(const Edge &)> &someoneNear) {
  if (seconds <= 0) return;
  for (auto &[e, p] : this->edges) {
    const FenceType *portal=portalType(e);
    if (!portal && (!p.gate || p.tank >= 0)) {
      if(p.tank>=0)p.open=0;
      continue;
    }
    bool near = someoneNear(e);
    Animation *art = portal ? portal->portal : this->typeList[p.type].art[1][0];
    if (!art) { p.open = 0; continue; }
    const float frames = static_cast<float>(std::max(0, art->frameCount() - 1));
    const float rate = 1000.0f / std::max(1u, art->frameTimeMs());
    p.open = std::clamp(p.open, 0.0f, frames);
    if(portal && ((near && p.open<=0) || (!near && p.open>=frames))) {
      const auto &sound=near?portal->portalOpenSound:portal->portalCloseSound;
      if(!sound.empty())Sound::get().play(sound,near?portal->portalOpenAtten:portal->portalCloseAtten);
    }
    p.open = near ? std::min(frames, p.open + rate * seconds) : std::max(0.0f, p.open - rate * seconds);
  }
}

bool Fences::broken(const Edge &e) const {
  const Piece *p = this->at(e);
  return p && p->life == 0.0f && !p->gate;
}

int Fences::condition(int exhibit) const {
  const Exhibit *ex = this->exhibit(exhibit);
  if (!ex)
    return 0;
  int worst = 0;
  for (auto [x, y] : ex->tiles) {
    const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (auto &dd : d) {
      int nx = x + dd[0], ny = y + dd[1];
      if (ex->tiles.count({nx, ny}))
        continue;
      Edge e;
      if (nx != x) {
        e.alongX = false;
        e.x = std::max(x, nx);
        e.y = y;
      } else {
        e.alongX = true;
        e.x = x;
        e.y = std::max(y, ny);
      }
      const Piece *p = this->at(e);
      if (!p || p->gate)
        continue;
      const FenceType &t = this->typeList[p->type];
      float life = p->life < 0 ? static_cast<float>(t.life) : p->life;
      if (life <= 0)
        return 2;
      if (!t.indestructible && life <= t.decayedLife)
        worst = 1;
    }
  }
  return worst;
}

bool Fences::passable(const Edge &e, bool climber, bool jumper, int bash, int crush) const {
  const Piece *p = this->at(e);
  if (!p)
    return true;
  const FenceType &t = this->typeList[p->type];
  if (t.zooWall || p->gate || p->tank >= 0)
    return false;
  float life = p->life < 0 ? static_cast<float>(t.life) : p->life;
  if (life <= 0)
    return true;
  if (this->liveElectric(e))
    return false;
  if (climber && t.climbable)
    return true;
  if (jumper && t.jumpable)
    return true;
  int strength = std::max(1, t.strength - t.decayDelta * static_cast<int>(t.life - life));
  if (bash > strength)
    return true;
  return crush > 0 && crush >= t.height;
}

bool Fences::liveElectric(const Edge &e) const {
  const Piece *p = this->at(e);
  if (!p || p->gate)
    return false;
  const FenceType &t = this->typeList[p->type];
  float life = p->life < 0 ? static_cast<float>(t.life) : p->life;
  return t.electrified && life > t.decayedLife;
}

void Fences::breakPiece(const Edge &e) {
  auto it = this->edges.find(e);
  if (it == this->edges.end())
    return;
  const FenceType &t = this->typeList[it->second.type];
  if (t.zooWall || t.indestructible || it->second.gate || it->second.tank >= 0)
    return;
  it->second.life = 0;
  Sound::get().play("sounds/brokfenc");
}

void Fences::dropOrphanGates() {
  // A gate that's no exhibit's, or a second gate of an exhibit (joined): a
  // plain fence again. One between two exhibits stays while either has no
  // other (zoo.exe exhibitsReshape 0x50c3d8 leaves every gate but the two
  // joined habitats' alone, and 0x50adf9 follows such gates)
  std::set<int> gated;
  std::vector<Edge> inner; // those between two
  for (auto &[e, p] : this->edges) {
    if (!p.gate || p.tank >= 0)
      continue;
    const int a = e.alongX ? this->exhibitAt(e.x, e.y - 1) : this->exhibitAt(e.x - 1, e.y);
    const int b = this->exhibitAt(e.x, e.y);
    if (a >= 0 && b >= 0 && a != b)
      inner.push_back(e);
    else if (a == b || !gated.insert(a >= 0 ? a : b).second)
      p.gate = false;
  }
  // (whose is asked one at a time: a second gate gone, the first one left is
  // its exhibit's only way out - two exhibits joined inside a third
  // ... and never one that's the only way out of what's either side)
  for (const Edge &e : inner) {
    if (gated.insert(this->exhibitOf(e)).second)
      continue;
    const int a = e.alongX ? this->exhibitAt(e.x, e.y - 1) : this->exhibitAt(e.x - 1, e.y);
    const int b = this->exhibitAt(e.x, e.y);
    if ((this->reachesZoo(a, &e) || !this->reachesZoo(a)) && (this->reachesZoo(b, &e) || !this->reachesZoo(b)))
      this->edges[e].gate = false;
  }
}

bool Fences::canGate(const Edge &e) const {
  const Piece *p = this->at(e);
  if (!p || p->gate || this->typeList[p->type].zooWall)
    return false;
  int a = e.alongX ? this->exhibitAt(e.x, e.y - 1) : this->exhibitAt(e.x - 1, e.y);
  int b = this->exhibitAt(e.x, e.y);
  if((a>=0)==(b>=0))return false;
  const int ox=a>=0?e.x:(e.alongX?e.x:e.x-1),oy=a>=0?e.y:(e.alongX?e.y-1:e.y);
  return p->tank<0 || !this->platformBlocked || !this->platformBlocked(ox,oy);
}

int Fences::gateCostOf(const Edge &e) const {
  const Piece *p = this->at(e);
  if (!p)
    return 0;
  const FenceType &t = this->typeList[p->type];
  float life = p->life < 0 ? static_cast<float>(t.life) : p->life;
  return life > t.decayedLife ? 0 : t.gateCost;
}

void Fences::moveGate(const Edge &e) {
  if (!this->canGate(e))
    return;
  int a = e.alongX ? this->exhibitAt(e.x, e.y - 1) : this->exhibitAt(e.x - 1, e.y);
  int ex = a >= 0 ? a : this->exhibitAt(e.x, e.y);
  // (found before any goes: whose a gate between two is depends on the others)
  std::vector<Edge> was;
  for (const auto &[o, p] : this->edges)
    if (p.gate && this->exhibitOf(o) == ex)
      was.push_back(o);
  for (const Edge &o : was)
    this->edges[o].gate = false;
  auto it = this->edges.find(e);
  it->second.gate = true;
  if (it->second.life >= 0)
    it->second.life = static_cast<float>(this->typeList[it->second.type].life);
}

int Fences::tankOf(const Edge &e) const {
  const Piece *p = this->at(e);
  return p ? p->tank : -1;
}

static std::vector<Fences::Edge> boundaryOf(const Fences::Exhibit &ex);

// (zoo.exe fenceRemovedFromWorld 0x4ffd6e: the piece's side in its tile cleared
// (tileClearFenceSlot 0x4f165b) and the habitats either side reshaped
// (exhibitsReshape 0x50c3d8) - ours drops the piece and rebuilds the exhibits)
void Fences::remove(const Edge &e, WorldMap &map, bool wholeTank) {
  sharedPortalCache.clear();
  auto it = this->edges.find(e);
  if (it == this->edges.end())
    return;
  // (a fence back to back with one that goes stays, the edge's own now)
  auto standBehind = [this](const Edge &at) {
    if (auto b = this->wallBehind.find(at); b != this->wallBehind.end()) {
      this->edges[at] = b->second;
      this->wallBehind.erase(b);
    }
  };
  // (zoo.exe bulldozeFence 0x5090b5: a tank wall between two different
  // tanks takes the other tank's record of it too, 0x508c23 - ours keeps
  // one piece for both sides, tank and tank2, so it goes once)
  // For the exhibits' rebuild: whose gate this was, and whose side it stood on
  this->lastRemovedGateOf = it->second.gate ? this->exhibitOf(e) : -1;
  {
    int ox = it->second.ownerX, oy = it->second.ownerY;
    this->lastRemovedOwner = this->exhibitAt(ox, oy);
  }
  // A tank's wall piece takes the whole tank with it (as the original:
  // every wall piece and the gate's platform go, the water too); the hole
  // it was sunk into stays
  int tank = it->second.tank;
  if (tank >= 0) {
    if (Exhibit *ex = this->exhibit(tank)) {
      // (its sea animals go into crates: string 160, "...put any marine
      // animals in boxes")
      this->lostTanks.push_back(ex->tiles);
      this->drainTank(*ex);
      this->restoreGround(*ex, map);
      for (const Edge &w : wholeTank ? boundaryOf(*ex) : std::vector<Edge>{}) {
        auto p = this->edges.find(w);
        if (p != this->edges.end() && (p->second.tank == tank || p->second.tank < 0) &&
            this->typeList[p->second.type].tank) {
          this->edges.erase(p);
          if (!(w == e))
            standBehind(w);
        }
      }
    }
  }
  this->edges.erase(e);
  standBehind(e);
  (void)map;
}

Fences::Exhibit *Fences::exhibit(int id) {
  for (Exhibit &x : this->exhibitList)
    if (x.id == id)
      return &x;
  return nullptr;
}

// ----------------------------------------------------------------------------
// Exhibits: ground fences shut off from the map's edge
// ----------------------------------------------------------------------------
std::vector<int> Fences::updateExhibits(WorldMap &map, int day, int month, int year,
                                        bool loading) {
  sharedPortalCache.clear();
  this->tilesChanged();
  const int W = map.getWidth(), H = map.getHeight();
  std::vector<int> region(static_cast<size_t>(W) * H, -1);
  auto blocked = [&](int x, int y, int nx, int ny) {
    Edge e;
    if (nx != x) {
      e.alongX = false;
      e.x = std::max(x, nx);
      e.y = y;
    } else {
      e.alongX = true;
      e.x = x;
      e.y = std::max(y, ny);
    }
    // (zoo.exe 0x44d598, 0x44d820: only a piece whose type is a habitat
    // fence, +0x192, parts the ground - a picket fence round ground makes
    // no habitat. measured: the Lab's Play original listed none of our
    // every-item zoo's picket, hedge, rope, rail, low brick and cast-iron
    // exhibits; ours: the zoo wall kept behind a piece on the same edge too)
    auto parts = [&](const std::map<Edge, Piece> &pieces) {
      auto it = pieces.find(e);
      return it != pieces.end() &&
             (it->second.type < 0 || it->second.type >= static_cast<int>(this->typeList.size()) ||
              this->typeList[it->second.type].habitatFence);
    };
    return parts(this->edges) || parts(this->wallBehind);
  };
  std::vector<std::set<std::pair<int, int>>> regions;
  std::vector<bool> open; // reaches the map's edge
  for (int sy = 0; sy < H; sy++)
    for (int sx = 0; sx < W; sx++) {
      if (region[sy * W + sx] >= 0)
        continue;
      int id = static_cast<int>(regions.size());
      regions.emplace_back();
      open.push_back(false);
      std::queue<std::pair<int, int>> q;
      q.push({sx, sy});
      region[sy * W + sx] = id;
      while (!q.empty()) {
        auto [x, y] = q.front();
        q.pop();
        regions[id].insert({x, y});
        if (x == 0 || y == 0 || x == W - 1 || y == H - 1)
          open[id] = true;
        const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto &dd : d) {
          int nx = x + dd[0], ny = y + dd[1];
          if (nx < 0 || ny < 0 || nx >= W || ny >= H || region[ny * W + nx] >= 0)
            continue;
          if (blocked(x, y, nx, ny))
            continue;
          region[ny * W + nx] = id;
          q.push({nx, ny});
        }
      }
    }

  // Exhibits whose ground is no longer shut off as it was are gone
  std::vector<int> created;
  std::vector<bool> taken(regions.size(), false);
  // Exhibits reshaped (zoo.exe 0x50c3d8, 0x58a009; its helpers habitatMakeTank
  // 0x4877bf, habitatReshapeTank 0x48712c, habitatMakeLand 0x6044a5,
  // habitatSetGateFromFences 0x60477c, habitatRemakeAfterSplit 0x44ca8c): one split by a new
  // fence keeps itself (name, gate, keepers) on the side with its gate;
  // two joined by taking out the wall between: the one whose gate was in
  // that wall goes, else the one nested inside the other (reached only
  // through it), else the smaller; the survivor keeps its name and gate,
  // the other's gate becomes a plain fence again
  if (!loading) {
    this->lastRemovedGateOf = this->lastRemovedGateOf; // (set by remove)
    // (whose each gate is, before the exhibits' ground changes)
    std::map<Edge, int> gateOf;
    for (const auto &[e, p] : this->edges)
      if (p.gate && p.tank < 0)
        gateOf[e] = this->exhibitOf(e);
    auto gateTile = [&](const Exhibit &ex, int &gx, int &gy) {
      for (const auto &[e, whose] : gateOf)
        if (whose == ex.id) {
          int ax = e.alongX ? e.x : e.x - 1, ay = e.alongX ? e.y - 1 : e.y;
          if (ex.tiles.count({ax, ay})) { gx = ax; gy = ay; return true; }
          if (ex.tiles.count({e.x, e.y})) { gx = e.x; gy = e.y; return true; }
        }
      return false;
    };
    // Which closed ground each old exhibit's tiles lie in
    std::map<int, std::vector<Exhibit *>> claims; // region -> exhibits overlapping it
    for (Exhibit &ex : this->exhibitList) {
      if (ex.tank || !ex.named || ex.tiles.empty())
        continue;
      std::set<int> seen;
      for (auto [x, y] : ex.tiles)
        if (x >= 0 && y >= 0 && x < W && y < H) {
          int id = region[y * W + x];
          if (!open[id] && seen.insert(id).second)
            claims[id].push_back(&ex);
        }
    }
    for (auto &[id, exs] : claims) {
      if (taken[id])
        continue;
      Exhibit *keep = nullptr;
      if (exs.size() == 1) {
        // One exhibit's ground (made bigger, or a part of it split off):
        // its gate's side keeps it (no gate: the part with most of it)
        Exhibit *ex = exs[0];
        int gx, gy;
        bool hasGate = gateTile(*ex, gx, gy);
        bool gateHere = hasGate && region[gy * W + gx] == id;
        bool gateElsewhere = false;
        if (hasGate && !gateHere) {
          int gid = region[gy * W + gx];
          gateElsewhere = !open[gid];
        }
        if (gateHere || !gateElsewhere) {
          // (no gate anywhere closed: the part with most of its tiles)
          if (!gateHere) {
            int mine = 0, best = 0;
            std::map<int, int> overlap;
            for (auto [x, y] : ex->tiles)
              overlap[region[y * W + x]]++;
            for (auto [rid, n] : overlap)
              if (!open[rid]) {
                best = std::max(best, n);
                if (rid == id) mine = n;
              }
            if (mine < best)
              continue;
          }
          keep = ex;
        }
      } else {
        // Joined: whose gate was in the wall that went? (now inside the
        // joined ground, not on its edge)
        std::vector<Exhibit *> alive = exs;
        if (this->lastRemovedGateOf >= 0)
          for (Exhibit *ex : exs)
            if (ex->id == this->lastRemovedGateOf && alive.size() > 1)
              alive.erase(std::find(alive.begin(), alive.end(), ex));
        // Else the one reached only through the other goes (0x50ad40,
        // 0x50ad4d; both ways or neither: their sizes)
        if (alive.size() == 2) {
          const bool first = this->leadsThrough(alive[0]->id, alive[1]->id);
          const bool second = this->leadsThrough(alive[1]->id, alive[0]->id);
          if (first != second)
            alive.erase(alive.begin() + (first ? 0 : 1));
        }
        // Else the larger (0x486e44: at equal sizes the wall piece's own
        // side goes)
        keep = alive[0];
        for (Exhibit *ex : alive)
          if (ex->tiles.size() > keep->tiles.size() ||
              (ex->tiles.size() == keep->tiles.size() && keep->id == this->lastRemovedOwner))
            keep = ex;
        // (the others' gates are plain fences again, if it has its own)
        int gx, gy;
        if (this->pastGateTile(keep->id, gx, gy) && !(this->exhibitAt(gx, gy) >= 0))
          for (Exhibit *ex : exs)
            if (ex != keep)
              for (auto &[e, p] : this->edges)
                if (p.gate && p.tank < 0) {
                  const bool one = ex->tiles.count({e.alongX ? e.x : e.x - 1, e.alongX ? e.y - 1 : e.y}) > 0;
                  const bool other = ex->tiles.count({e.x, e.y}) > 0;
                  // (not one of an exhibit inside it)
                  if (one != other && this->exhibitAt(one ? e.x : (e.alongX ? e.x : e.x - 1),
                                                      one ? e.y : (e.alongX ? e.y - 1 : e.y)) < 0)
                    p.gate = false;
                }
      }
      if (!keep)
        continue;
      keep->tiles = regions[id];
      taken[id] = true;
    }
  }
  this->lastRemovedGateOf = this->lastRemovedOwner = -1;
  for (auto it = this->exhibitList.begin(); it != this->exhibitList.end();) {
    bool still = false;
    if (!it->tiles.empty()) {
      auto first = *it->tiles.begin();
      int id = region[first.second * W + first.first];
      still = !open[id] && regions[id] == it->tiles;
      if (still)
        taken[id] = true;
    }
    if (!still) {
      if (it->tank) {
        this->drainTank(*it);
        if (!loading)
          this->restoreGround(*it, map);
        if (!loading)
          this->lostTanks.push_back(it->tiles);
      }
      // (zoo.exe habitatMgrRemoveHabitat 0x50c515: off the manager's list
      // and deleted, by exhibitsReshape 0x50c3d8)
      it = this->exhibitList.erase(it);
    } else {
      ++it;
    }
  }
  // Newly shut off ground
  for (size_t id = 0; id < regions.size(); id++) {
    if (open[id] || taken[id])
      continue;
    Exhibit ex;
    ex.tiles = regions[id];
    if (loading) {
      ex.id = -static_cast<int>(id) - 1;
      ex.pocket = true;
      this->exhibitList.push_back(ex);
      continue;
    }
    ex.id = ++this->made;
    ex.constructedDay = day;
    ex.constructedMonth = month;
    ex.constructedYear = year;
    // A tank when every piece round it is a tank wall
    bool tank = true, any = false;
    // zoo.exe 0x44e1e8 (the tank's look, its class slot 0x2c showTankLook
    // 0x5ab683 or slot 0x30): a show tank when one of its walls is a show
    // wall (type +0x6f, cIsShowFence) and every other is one too - but a
    // wall it shares with another tank, which holds a record of its own
    // there (one each side, as the original's interior tiles do), stops
    // nothing
    bool showWall = false, allShow = true;
    std::vector<Edge> sharedOrdinary;
    int firstShowType = -1;
    for (auto [x, y] : ex.tiles) {
      const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      for (auto &dd : d) {
        int nx = x + dd[0], ny = y + dd[1];
        if (ex.tiles.count({nx, ny}))
          continue;
        Edge e;
        if (nx != x) {
          e.alongX = false;
          e.x = std::max(x, nx);
          e.y = y;
        } else {
          e.alongX = true;
          e.x = x;
          e.y = std::max(y, ny);
        }
        const Piece *p = this->at(e);
        if (!p)
          continue;
        any = true;
        if (this->typeList[p->type].showFence) {
          showWall = true;
          if (firstShowType < 0)
            firstShowType = p->type;
        } else {
          const Exhibit *other = p->tank >= 0 ? this->exhibit(p->tank) : nullptr;
          if (other && other->tank)
            sharedOrdinary.push_back(e);
          else
            allShow = false;
        }
        if (!this->typeList[p->type].tank)
          tank = false;
      }
    }
    ex.tank = tank && any;
    ex.show = ex.tank && showWall && allShow;
    // zoo.exe 0x44ce67: the piece just laid that parts the ground from the
    // entrance's side makes it a habitat (0x44e389(inside, outside, its
    // tile)), and the access check walks from that pair. ours: a drag's
    // pieces are laid in turn (Piece::order), so it's the boundary's last
    // laid
    for (auto [x, y] : ex.tiles) {
      const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      for (auto &dd : d) {
        int nx = x + dd[0], ny = y + dd[1];
        if (ex.tiles.count({nx, ny}))
          continue;
        Edge e = nx != x ? Edge{false, std::max(x, nx), y} : Edge{true, x, std::max(y, ny)};
        const Piece *p = this->at(e);
        if (p && (!ex.closingSet || p->order > this->at(ex.closing)->order)) {
          ex.closing = e;
          ex.closingSet = true;
        }
      }
    }
    // zoo.exe showTankLook 0x5ab683: then each of its walls that isn't a
    // show wall (the shared ones) is made the type of its first show wall
    // (the wall's slot 0x7c(type, 1)). ours: one piece stands for both
    // tanks' records on a shared edge, so the tank next door's side of it
    // turns too (the shared zoo's writer gives both records the show wall
    // already); its wear stays as it was (0x48676c not read for it)
    if (ex.show && firstShowType >= 0)
      for (const Edge &e : sharedOrdinary)
        if (auto it = this->edges.find(e); it != this->edges.end())
          it->second.type = firstShowType;
    // (zoo.exe habitatListAdd 0x44c7b2: onto the end of the habitat
    // manager's list, +0x1c..+0x24, and the exhibit lists redone - ours
    // build theirs when shown; the zoo's own ground, +0x2c set, is held
    // apart at +0x18, and ours keeps no record for it)
    this->exhibitList.push_back(ex);
    if (ex.tank)
      this->makeTank(this->exhibitList.back(), map);
    created.push_back(ex.id);
  }
  if(!loading)for(const auto &ex:this->exhibitList)
    if(ex.tank && ex.named)this->finishExhibit(ex.id,ex.name,map);
  return created;
}

// The edges round an exhibit
static std::vector<Fences::Edge> boundaryOf(const Fences::Exhibit &ex) {
  std::vector<Fences::Edge> out;
  for (auto [x, y] : ex.tiles) {
    const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (auto &dd : d) {
      int nx = x + dd[0], ny = y + dd[1];
      if (ex.tiles.count({nx, ny}))
        continue;
      Fences::Edge e;
      if (nx != x) {
        e.alongX = false;
        e.x = std::max(x, nx);
        e.y = y;
      } else {
        e.alongX = true;
        e.x = x;
        e.y = std::max(y, ny);
      }
      out.push_back(e);
    }
  }
  return out;
}

void Fences::finishExhibit(int id, const std::string &name, WorldMap &map) {
  (void)map;
  Exhibit *ex = this->exhibit(id);
  if (!ex)
    return;
  ex->name = name;
  if (!ex->named) // (the shows ask this of every named tank each second)
    this->tilesChanged();
  ex->named = true;
  // Already has one (a reshaped exhibit keeps its gate)
  for (const Edge &e : boundaryOf(*ex)) {
    auto it = this->edges.find(e);
    if (it != this->edges.end() && it->second.gate) {
      // (one that leads out of the exhibit beside it is that one's: this
      // one's own is still to come)
      if(!ex->tank){
        if(this->exhibitOf(e)==id)return;
        continue;
      }
      const int ax=e.alongX?e.x:e.x-1,ay=e.alongX?e.y-1:e.y;
      const bool aIn=ex->tiles.count({ax,ay})!=0;
      const int ox=aIn?e.x:ax,oy=aIn?e.y:ay;
      // (a building put in front of it leaves it where it is: the gate is
      // found again only as fences change - exhibitAccessCheck 0x44e4eb's
      // callers, and the queued one 0x435a0d filled by the gate's own piece
      // taken away, 0x50b351. measured 12-27, the Lab's Play original: a
      // snack machine on a show tank's and a home tank's outside tile, both
      // platforms stayed)
      if(this->exhibitAt(ox,oy)<0)return;
      it->second.gate=false; // A neighbouring tank covered its approach.
    }
  }
  // The gate: where its staff access check's walk settles (zoo.exe
  // exhibitAccessCheck 0x44e4eb at 0x466cc8: the piece on that pair made the
  // gate, 0x4666c5 / 0x466236 -> fenceMakeGate 0x46600c, habitatSetGate
  // 0x46616c). measured: three new exhibits in the original (2026-11-18) -
  // two on open grass got theirs on the piece laid last, at whichever end the
  // closing drag ended; one whose last piece faced a rock got it round the
  // corner, the next pair of the walk
  const Access acc = this->accessWalk(id, map, this->gateCross, this->gateRoute);
  if (!acc.gate)
    return;
  auto it = this->edges.find(acc.edge);
  // (0x4666c5: not a fence there, no gate - code 7)
  if (it == this->edges.end() || it->second.gate)
    return;
  // (fenceMakeGate 0x46600c only changes the piece's type: nothing is booked.
  // measured 12-27, the Lab's Play original, Free Admission: seven Post and
  // Rail pieces that closed an exhibit cost $630, seven times $90, and a 2 x 2
  // tank $1,040, eight walls; ours charged one piece more for the gate) and
  // starts its condition again (0x466117 -> 0x5b391c)
  it->second.gate = true;
  it->second.life = static_cast<float>(this->typeList[it->second.type].life);
  it->second.period = 0;
}

// zoo.exe exhibitAccessCheck 0x44e4eb, its walk: from the pair (inside,
// outside) of the piece that shut the exhibit off, each pair tested
// (gateCrossCheck 0x46676a): blocked - its code kept if none is yet; else the
// cheapest crossable one is the fallback (code 6), and the router's route
// from the zoo's entrance to the outside tile tried: none, on; a route, both
// tiles' slopes plain (tilePathPieceOk 0x416504, tile +0x81 - ours
// WorldMap::pathShapeOk) and the outside tile the zoo's own ground (habitat
// +0x2c): the gate's there, code 0. A route to anything else: that pair is
// the gate if nothing better comes, code 5, and the fallback's settled. Back
// at the first pair: the gate at the fallback (the first pair when nothing
// was crossable). The step (exhibitBoundaryStep 0x487f34): turned a quarter
// from outside->inside (d 0 -y, 2 +x, 4 +y, 6 -x; (d - 2) & 7), the tiles
// beyond the pair's: the inside one still in, the outside one not - on to
// them; both in - the inside moves to the outside's (round the outer
// corner); neither - the outside moves to the inside's (round the inner
// one); a diagonal pinch - no step, and the check ends there with no gate
// (0x488048 -> 0x466f0b; after a code-5 pair, 0x466ef5, the gate there and
// nothing said). It steps on past pairs whose outside tile isn't zoo land
// (0x40fb8d: +0x83 & 0x40)
Fences::Access Fences::accessWalk(int id, const WorldMap &map, const GateCross &cross,
                                  const GateRoute &route) const {
  Access out;
  const Exhibit *ex = this->exhibit(id);
  if (!ex || ex->tiles.empty())
    return out;
  auto in = [&](int x, int y) { return ex->tiles.count({x, y}) > 0; };
  auto zooLand = [&](int x, int y) {
    return this->inside.empty() ? x >= 0 && y >= 0 && x < mapW && y < mapH : this->insideZoo(x, y);
  };
  auto edgeOf = [](int ix, int iy, int ox, int oy) {
    return ox != ix ? Edge{false, std::max(ix, ox), iy} : Edge{true, ix, std::max(iy, oy)};
  };
  // The first pair: the closing piece's (a loaded exhibit: its gate's, else
  // its last laid piece's)
  Edge start;
  bool have = ex->closingSet;
  if (have)
    start = ex->closing;
  long last = -1;
  for (const Edge &e : boundaryOf(*ex)) {
    const Piece *p = this->at(e);
    if (!p || have)
      continue;
    if (p->gate) {
      start = e;
      have = true;
    } else if (p->order > last) {
      last = p->order;
      start = e;
    }
  }
  if (!have && last < 0)
    return out;
  struct Pair {
    int ix, iy, ox, oy;
    bool operator==(const Pair &o) const { return ix == o.ix && iy == o.iy && ox == o.ox && oy == o.oy; }
  };
  const int ax = start.alongX ? start.x : start.x - 1, ay = start.alongX ? start.y - 1 : start.y;
  const Pair first = in(ax, ay) ? Pair{ax, ay, start.x, start.y} : Pair{start.x, start.y, ax, ay};
  if (!in(first.ix, first.iy) || in(first.ox, first.oy))
    return out;
  // The tests themselves: the staff's (World sets them), or plain ones (ours:
  // the zoo wall impassable, a tank's covered approach blocked; a route to
  // any open zoo ground)
  auto openGround = [&](int x, int y) {
    if (!zooLand(x, y))
      return false;
    for (const Exhibit &other : this->exhibitList)
      if (other.tiles.count({x, y}))
        return false;
    return true;
  };
  auto crossOf = [&](const Pair &q, int &cost) {
    if (cross)
      return cross(id, q.ix, q.iy, q.ox, q.oy, cost);
    cost = 1;
    const Piece *p = this->at(edgeOf(q.ix, q.iy, q.ox, q.oy));
    if (p && this->typeList[p->type].zooWall)
      return 4;
    if (ex->tank && this->platformBlocked && this->platformBlocked(q.ox, q.oy))
      return 3;
    return 0;
  };
  auto routed = [&](int x, int y) { return route ? route(id, x, y) : openGround(x, y); };
  auto stepOnce = [&](Pair &q) {
    const int dx = q.ix - q.ox, dy = q.iy - q.oy;
    const int sx = dy, sy = -dx;
    const int Ax = q.ix + sx, Ay = q.iy + sy, Bx = q.ox + sx, By = q.oy + sy;
    const bool a = in(Ax, Ay), b = in(Bx, By);
    if (a && !b)
      q = {Ax, Ay, Bx, By};
    else if (a && b)
      q.ix = Bx, q.iy = By;
    else if (!a && !b)
      q.ox = Ax, q.oy = Ay;
    else
      return false;
    return true;
  };
  const int limit = 8 * static_cast<int>(ex->tiles.size()) + 16;
  auto step = [&](Pair &q) {
    for (int n = 0; n < limit; n++) {
      if (!stepOnce(q))
        return false;
      if (zooLand(q.ox, q.oy))
        return true;
    }
    return false;
  };
  auto gateAt = [&](const Pair &q, int code) {
    out.code = code;
    out.gate = true;
    out.edge = edgeOf(q.ix, q.iy, q.ox, q.oy);
    return out;
  };
  Pair q = first, best = first;
  int code = 0, bestCost = Original::impassableStepCost;
  bool settled = false;
  for (int n = 0; n < limit; n++) {
    int cost = Original::impassableStepCost;
    const int c = crossOf(q, cost);
    if (c != 0) {
      if (!settled && code == 0)
        code = c;
      if (!step(q))
        return out; // (no gate)
    } else {
      if (!settled && cost < bestCost) {
        bestCost = cost;
        best = q;
        code = 6;
      }
      if (!routed(q.ox, q.oy)) {
        if (!settled && code == 0)
          code = 6;
        if (!step(q))
          return out;
      } else if (map.pathShapeOk(q.ix, q.iy) && map.pathShapeOk(q.ox, q.oy) && openGround(q.ox, q.oy)) {
        return gateAt(q, 0);
      } else {
        best = q;
        settled = true;
        code = 5;
        if (!step(q))
          return gateAt(best, 0);
      }
    }
    if (q == first)
      return gateAt(best, code);
  }
  return gateAt(best, code);
}

// ----------------------------------------------------------------------------
// Tanks
// ----------------------------------------------------------------------------
// zoo.exe 0x45b92f: the floor is the tank tiles' average height (each
// tile's +0x3c, ours MapTile::height - the corner tileCornerHeight 0x40f4f9
// reads as it is - summed over the habitat's tiles, divided by their count,
// truncated), less initialSink, or initialSinkShow for a show tank
// (0x46716e), then 0x458c6a clamps it to -12..12
void Fences::makeTank(Exhibit &ex, WorldMap &map) {
  // (ours: the ground round the walls, for drawing them - the highest corner)
  int ground = INT32_MIN;
  int sum = 0, count = 0;
  for (auto [x, y] : ex.tiles)
    if (const MapTile *t = map.getTile(x, y)) {
      for (int c = 0; c < 4; c++)
        ground = std::max(ground, static_cast<int>(t->cornerHeight[c]));
      sum += t->height;
      count++;
    }
  ex.groundHeight = ground;
  const int average = count ? sum / count : 0;
  ex.floorHeight = std::clamp(average - (ex.show ? kTankSinkShow : kTankSink), -12, 12);
  for (auto [x, y] : ex.tiles)
    if (MapTile *t = map.getTileMutable(x, y)) {
      Exhibit::Ground &g = ex.before[{x, y}];
      g.height = t->height;
      for (int c = 0; c < 4; c++)
        g.corner[c] = t->cornerHeight[c];
      g.terrain = t->terrainType;
      for (int c = 0; c < 4; c++)
        t->cornerHeight[c] = ex.floorHeight;
      t->height = ex.floorHeight;
      t->terrainType = ex.show ? kTankTerrainShow : kTankTerrain;
    }
  // (the floor's tiles and those round them get their side codes again -
  // the walls' cliffs: 0x45b92f -> 0x45bbbb -> 0x45d935, 0x45e1c2)
  for (auto [x, y] : ex.tiles)
    map.updateSideCodesAround(x, y);
  // Paths inside go: the original clears each tank tile's path piece (tile
  // +0x81, the path's shape - 0x416504 - set to 0 at zoo.exe 0x45e8c8, in
  // 0x45b92f; not while a zoo loads, and this isn't reached then)
  for (auto [x, y] : ex.tiles)
    if (map.isPath(x, y))
      map.setPath(x, y, "");
  map.touch();
  SDL_Log("[Fences] tank %d: %zu tiles sunk from %d to %d", ex.id, ex.tiles.size(),
          ex.groundHeight, ex.floorHeight);
  this->ownWallFirst(ex);
  for (const Edge &e : boundaryOf(ex)) {
    auto it = this->edges.find(e);
    if (it == this->edges.end())
      continue;
    // (a wall of the tank next door: the two share it)
    if (it->second.tank >= 0 && it->second.tank != ex.id && this->exhibit(it->second.tank))
      it->second.tank2 = ex.id;
    else
      it->second.tank = ex.id;
  }
  ex.water = 0;                              // initialWaterLevel 0
  ex.wallSub = ex.show ? kTankHeightShow : kTankHeight; // a unit above the ground
  ex.salt = true;                            // initialSalinity 100
  // (something in it that can't be under water: left empty - zoo.exe
  // 0x45b92f -> 0x459d94; with no word of it, as 10550 waits for the tank's
  // gate, 0x410349, and a tank just made has none yet: 10552 is asked
  // instead, 0x44e389 -> 0x458c2b)
  if (std::string what = this->fillBlocker ? this->fillBlocker(ex.id) : std::string(); !what.empty()) {
    ex.filling = false;
    return;
  }
  ex.filling = true;                         // initialFillState 1
  // (zoo.exe 0x459d94: full at once while the game's paused, 0x5c86e5;
  // else a unit an update, update)
  if (this->paused)
    ex.water = 1;
  ex.level = -1e9f;
}

void Fences::restoreGround(Exhibit &ex, WorldMap &map) {
  if (!Features::tankGroundBack)
    return;
  for (auto [x, y] : ex.tiles)
    if (MapTile *t = map.getTileMutable(x, y)) {
      auto it = ex.before.find({x, y});
      if (it != ex.before.end()) {
        t->height = it->second.height;
        for (int c = 0; c < 4; c++)
          t->cornerHeight[c] = it->second.corner[c];
        t->terrainType = it->second.terrain;
      } else {
        // (a tank from an older save: level with the ground it sank from,
        // grass)
        t->height = ex.groundHeight;
        for (int c = 0; c < 4; c++)
          t->cornerHeight[c] = ex.groundHeight;
        t->terrainType = 0;
      }
    }
  for (auto [x, y] : ex.tiles)
    map.updateSideCodesAround(x, y); // (ours: the side codes follow, 0x45e1c2)
  ex.before.clear();
  map.touch();
}

// The water and the tall walls go; the hole stays (as the original - or
// the ground back, restoreGround)
void Fences::drainTank(Exhibit &ex) {
  ex.water = 0;
  ex.tank = false;
  for (auto &kv : this->edges) {
    if (kv.second.tank2 == ex.id)
      kv.second.tank2 = -1;
    if (kv.second.tank == ex.id) {
      kv.second.tank = kv.second.tank2;
      kv.second.tank2 = -1;
    }
  }
}

// zoo.exe tankDrainCheck 0x6064ed: no longer filling (+0x198); while the
// game's paused the water goes at once (tankSetWater(0)), else a unit an
// update (tankTick 0x49625f)
void Fences::drainExhibit(int id) {
  if (Exhibit *ex = this->exhibit(id)) {
    ex->filling = false;
    if (this->paused)
      ex->water = 0;
  }
}

bool Fences::fillExhibit(int id, bool salt) {
  Exhibit *ex = this->exhibit(id);
  // (a tank's plot: its floor moved off the ground - or, raised level with
  // it on Tank Adjustment, still a tank)
  if (!ex || (!ex->tank && ex->groundHeight == ex->floorHeight))
    return false;
  // zoo.exe 0x459d94: something in it that can't be under water (0x459e09)
  // - 10550 naming it, and no water; its water's kind is still the one
  // asked for (0x60644b sets it first)
  if (std::string what = this->fillBlocker ? this->fillBlocker(id) : std::string(); !what.empty()) {
    if (ex->tank)
      ex->salt = salt;
    this->fillRefusals.push_back(what);
    return false;
  }
  ex->tank = true;
  ex->salt = salt;
  ex->filling = true;
  // (zoo.exe 0x459d94: full at once while the game's paused, 0x5c86e5;
  // else a unit an update, tankTick 0x49625f)
  if (this->paused) {
    ex->water = 1;
    ex->level = -1e9f;
  }
  ex->purity = 100;
  if (ex->wallSub <= 0)
    ex->wallSub = kTankHeight;
  this->ownWallFirst(*ex);
  for (const Edge &e : boundaryOf(*ex)) {
    auto it = this->edges.find(e);
    if (it == this->edges.end() || !this->typeList[it->second.type].tank)
      continue;
    if (it->second.tank >= 0 && it->second.tank != ex->id && this->exhibit(it->second.tank))
      it->second.tank2 = ex->id;
    else if (it->second.tank2 != ex->id)
      it->second.tank = ex->id;
  }
  return true;
}

// zoo.exe 0x459b19: a wall step's price, habitat +0x19c - each tank wall
// piece's price (class slot 0xa4) / wallHeightPriceDivisor - and, while it
// fills, the water's, +0x1a0: the tiles x saltWater / freshWater
double Fences::wallStepCost(int id) const {
  const Exhibit *ex = this->exhibit(id);
  if (!ex)
    return 0;
  double walls = 0;
  for (const auto &kv : this->edges)
    if (kv.second.tank == id || kv.second.tank2 == id)
      walls += static_cast<double>(this->typeList[kv.second.type].cost) / kWallPriceDivisor;
  // (the water only while it has some: drained, the original shows $200)
  double water = ex->filling ? static_cast<double>(ex->tiles.size()) *
                                   (ex->salt ? kSaltWaterPrice : kFreshWaterPrice)
                             : 0.0;
  return walls + water;
}

// zoo.exe 0x4ef687: the walls taken from one height to another - a step's
// price (wallStepCost: habitat +0x19c, and +0x1a0 while it fills, +0x198)
// for each step above initialHeight (initialHeightShow for a show tank):
// up to it free, down from above it money back (a negative price, booked
// so by tankModBuy 0x4691cd and the wall drag 0x489f53)
double Fences::wallChangeCost(int id, int from, int to) const {
  const Exhibit *ex = this->exhibit(id);
  if (!ex)
    return 0;
  const int initial = ex->show ? kTankHeightShow : kTankHeight;
  const int steps = std::max(to, initial) - std::max(from, initial);
  return this->wallStepCost(id) * steps;
}

int Fences::baseStepCost(int id) const {
  const Exhibit *ex = this->exhibit(id);
  return ex ? static_cast<int>(ex->tiles.size()) * kBaseStepPerTile : 0;
}

// zoo.exe 0x5af226: no lower than 2, nor than a unit over the deepest
// thing in it (its depth less waterOffset -1; tankDepth); FUN_005af39e
// keeps the walls to it and the panel greys its down arrow there (0x5ae509)
int Fences::minWallHeight(int id) const {
  const int need = this->tankDepth ? this->tankDepth(id) : 0;
  return std::max(kMinWallHeight, need + static_cast<int>(kWaterOffset));
}

bool Fences::canAdjustWall(int id, int step) const {
  const Exhibit *ex = this->exhibit(id);
  if (!ex || !ex->tank)
    return false;
  // (zoo.exe 0x5ae509: down while the least, minWallHeight, is under the
  // height (+0x184); up while it's under maximumTankHeight)
  int sub = ex->wallSub + step;
  return step > 0 ? sub <= kTankMaxHeight : sub >= this->minWallHeight(id);
}

void Fences::adjustWall(int id, int step) {
  if (!this->canAdjustWall(id, step))
    return;
  // (zoo.exe 0x5af39e: no lower than the least)
  Exhibit *ex = this->exhibit(id);
  // (its water's units kept: raised, it fills on a unit an update; lowered,
  // cut to the new height + waterOffset at once - 0x5af39e -> 0x5acfe1)
  const int units = waterUnits(*ex);
  ex->wallSub = std::max(ex->wallSub + step, this->minWallHeight(id));
  // (zoo.exe tankWallsApplyHeight 0x459ab2 then sets each wall piece to it;
  // ours: the pieces take the exhibit's height)
  setWaterUnits(*ex, units);
  // (silent, as the original: no sound for the walls, filling or draining)
}

bool Fences::canAdjustBase(int id, int step) const {
  const Exhibit *ex = this->exhibit(id);
  if (!ex || !ex->tank || !this->mapEdit)
    return false;
  // (as the original: Adjust Base, 0x46937e, takes the floor a step and
  // 0x458c6a clamps it to -12..12 - nothing more: above the ground round
  // it too, a tank standing up out of the land)
  int floor = ex->floorHeight + step;
  return floor <= 12 && floor >= -12;
}

void Fences::adjustBase(int id, int step) {
  if (!this->canAdjustBase(id, step))
    return;
  Exhibit *ex = this->exhibit(id);
  ex->floorHeight += step;
  for (auto [x, y] : ex->tiles)
    if (MapTile *t = this->mapEdit->getTileMutable(x, y)) {
      for (int c = 0; c < 4; c++)
        t->cornerHeight[c] = ex->floorHeight;
      t->height = ex->floorHeight;
    }
  // (the side codes again, as the original's 0x45d935 after Adjust Base)
  for (auto [x, y] : ex->tiles)
    this->mapEdit->updateSideCodesAround(x, y);
  this->mapEdit->touch();
}

int Fences::fillCost(int id, bool salt) const {
  const Exhibit *ex = this->exhibit(id);
  if (!ex)
    return 0;
  // The tank's whole height (measured: a 2 x 2 tank 5 deep fills for
  // $30 salt, $20 fresh)
  int depth = std::max(0, ex->wallSub);
  double units = static_cast<double>(ex->tiles.size()) * depth;
  return static_cast<int>(std::lround(units * (salt ? kSaltWaterPrice : kFreshWaterPrice)));
}

void Fences::update(float seconds) {
  this->rippleClock += seconds * 1000.0f;
  // Wear (zoo.exe ZTFence::update 0x434b1d): a piece loses a point of its
  // cLife each time its own decay time runs out - a time drawn once for the
  // piece when it's made (0x5b391c), anywhere from minDecayTime to
  // maxDecayTime (fences/fence.ai [Decay]: 8 to 20 minutes). Each point lost
  // is cDecayDelta off its strength (passable)
  for (auto &kv : this->edges) {
    Piece &p = kv.second;
    p.animMs += seconds * 1000.0;
    const FenceType &t = this->typeList[p.type];
    // (one that never wears is whole - also one an earlier build wore down)
    if (p.life < 0 || t.indestructible)
      p.life = static_cast<float>(t.life);
    // (ours: with no [Decay] times read, nothing wears). A gate never does
    // (0x434b80: its type's name begins with a g)
    if (t.indestructible || p.gate || p.tank >= 0 || t.decayDelta <= 0 || this->maxDecayTime <= 0)
      continue;
    // Nor one nobody can stand beside: its own tile full or water (0x434bae,
    // 0x434c02), and the tile across too, or a zoo wall on that side of it
    // (0x43560a, 0x4356e0)
    if (this->nowhereToStand && this->nowhereToStand(p.ownerX, p.ownerY)) {
      const Edge &e = kv.first;
      const bool first = p.ownerX == e.x && p.ownerY == e.y;
      const auto back = this->wallBehind.find(e);
      if (this->nowhereToStand(first && !e.alongX ? e.x - 1 : e.x, first && e.alongX ? e.y - 1 : e.y) ||
          (back != this->wallBehind.end() && this->typeList[back->second.type].zooWall))
        continue;
    }
    if (p.period <= 0)
      p.period = this->minDecayTime +
                 std::uniform_real_distribution<float>(0.0f, 1.0f)(this->wearRng) *
                     (this->maxDecayTime - this->minDecayTime);
    p.life = std::max(0.0f, p.life - seconds / std::max(1.0f, p.period));
  }
  for (Exhibit &ex : this->exhibitList) {
    if (!ex.tank)
      continue;
    // zoo.exe tankTick 0x49625f: each update (Original::updateMs - measured
    // 2026-11-17: the elapsed ms it's given, 72-75 on a busy PC), filling
    // (+0x198) the water (+0x188) a height unit up to its height +
    // waterOffset (tankSetWater 0x5ae565), draining a unit down (0x5c882d).
    // Paused, no update (World stops it)
    ex.fillMs += seconds * 1000.0f;
    while (ex.fillMs >= static_cast<float>(Original::updateMs)) {
      ex.fillMs -= static_cast<float>(Original::updateMs);
      const int units = waterUnits(ex);
      if (ex.filling && units < waterTop(ex))
        setWaterUnits(ex, units + 1);
      else if (!ex.filling && units > 0)
        setWaterUnits(ex, units - 1);
    }
    // The water shown follows it: up at most a unit an update (measured:
    // the original draws +0x188 as it rises, a 20-high tank full in ~1.3 s),
    // down at once
    {
      float target = ex.floorHeight + ex.water * (ex.wallTop() - kWaterOffset - ex.floorHeight);
      if (ex.level < -1e8f || ex.level > target)
        ex.level = target;
      else
        ex.level = std::min(target, ex.level + seconds * 1000.0f / static_cast<float>(Original::updateMs));
    }
    // Waves now and then, while the water's clean (murkyWaterPurity 60)
    // (zoo.exe tankWavesAge 0x4962fb: each wave's age plus the tick's ms,
    // gone when over [0x6390b4] = 4000)
    for (Exhibit::Wave &w : ex.waves)
      w.age += seconds * 1000.0f;
    ex.waves.erase(std::remove_if(ex.waves.begin(), ex.waves.end(),
                                  [](const Exhibit::Wave &w) { return w.age > 4000.0f; }),
                   ex.waves.end());
    if (ex.water > 0 && ex.purity >= 60 && !ex.tiles.empty()) {
      ex.waveIn -= seconds * 1000.0f;
      if (ex.waveIn <= 0) {
        ex.waveIn = 40000.0f / static_cast<float>(ex.tiles.size());
        static std::mt19937 waveRng(12345);
        auto it = ex.tiles.begin();
        std::advance(it, std::uniform_int_distribution<size_t>(0, ex.tiles.size() - 1)(waveRng));
        ex.waves.push_back({it->first, it->second, std::uniform_int_distribution<int>(0, 7)(waveRng), 0.0f});
      }
    } else {
      ex.waves.clear();
    }
    // zoo.exe tankTick 0x49625f, its purity: +0x1ac counted down by the
    // elapsed ms, at 0 back to waterPurityDecayTime and purity - 1
    // (tankMurkyWarning 0x49340d)
    // Standing water gets dirty; fresh water poured in is clean
    if (ex.water <= 0.0f) {
      ex.purity = 100;
      ex.purityClock = 0;
      continue;
    }
    ex.purityClock += seconds;
    while (ex.purityClock >= kPurityDecaySeconds) {
      ex.purityClock -= kPurityDecaySeconds;
      setPurity(ex.id, ex.purity - 1.0f);
    }
  }
  for (Filter &f : this->filterList) {
    const FilterType &k = this->filterType(f.file);
    // zoo.exe ZTTankFilter::update 0x497e0f (0x498102): every 3 s, broken
    // or dry too, its months in operation counted from the day it was
    // built; when that's not 0 and has moved on, it's kept, and its upkeep
    // rolls: this month's becomes last month's (+0x16c to +0x168), this
    // month's starts from 0. (The calendar's month end doesn't touch it.)
    f.monthCheck -= seconds;
    if (f.monthCheck <= 0) {
      f.monthCheck = Original::filterMonthCheckSeconds;
      const int months = f.builtDay > Filter::kUnknownDay ? Original::monthsSince(f.builtDay, this->today) : 0;
      if (months != 0 && months != f.monthsRunning) {
        f.monthsRunning = months;
        f.upkeepLast = f.upkeepCurrent;
        f.upkeepCurrent = 0;
      }
    }
    f.decayClock += seconds;
    while (f.decayClock >= k.decayTime) {
      f.decayClock -= k.decayTime;
      f.health = std::max(0.0f, f.health - 1.0f);
    }
    Exhibit *ex = this->exhibit(f.tank);
    if (f.health <= 0 || !ex || !ex->tank || ex->water <= 0.0f)
      continue; // broken, or nothing to clean
    // (zoo.exe filterClean 0x49be17: the cleaning pass every cDelay; health
    // above the type's cDecayedHealth (+0x16c) adds cClean (+0x17c), else
    // cDecayedClean (+0x180), through tankAddPurity 0x49bd60)
    f.filterClock += seconds;
    while (f.filterClock >= k.filterDelay) {
      f.filterClock -= k.filterDelay;
      float amount = static_cast<float>(f.health > k.decayedHealth ? k.clean : k.decayedClean);
      ex->purity = std::min(100.0f, ex->purity + amount);
      // zoo.exe filterPayUpkeep 0x49bec7: the cost spent (upkeepOwed, taken by
      // main) and added to the month's (+0x16c) and lifetime (+0x170) upkeep
      this->upkeepOwed += k.upkeep;
      f.upkeepCurrent += k.upkeep;
      f.upkeepTotal += k.upkeep;
    }
  }
}

// zoo.exe 0x49340d (the purity set): kept to 0..100 (0x63af00); from over
// tanks.cfg's lowest band (0x6390b0, 1 - measured in the running original)
// to at or under it, the "too murky" message (10549, priority 0)
void Fences::setPurity(int tank, float purity) {
  Exhibit *ex = this->exhibit(tank);
  if (!ex)
    return;
  const bool was = ex->purity > kSeeThroughPurity;
  ex->purity = std::clamp(purity, 0.0f, 100.0f);
  if (was && ex->purity <= kSeeThroughPurity)
    this->murkyTanks.push_back(ex->id);
}

// ----------------------------------------------------------------------------
// Fence wear. A fence loses a point of its cLife every cDecayDelta days (an
// assumption, not yet measured against the original); worn to its
// cDecayedLife it shows its damaged art and a maintenance worker comes.
// ----------------------------------------------------------------------------
int Fences::refundOf(const Edge &e) const {
  const Piece *p = this->at(e);
  if (!p)
    return 0;
  const FenceType &t = this->typeList[p->type];
  // (zoo.exe 0x4f945b: broken, nothing; worn, half of the 80%)
  float life = p->life < 0 ? static_cast<float>(t.life) : p->life;
  if (life <= 0)
    return 0;
  float rate = life <= t.decayedLife ? 0.4f : 0.8f;
  return static_cast<int>(std::lround((p->gate ? t.gateCost : t.cost) * rate));
}

int Fences::layCost(const Edge &e, int type) const {
  if (type < 0 || type >= static_cast<int>(this->typeList.size()))
    return 0;
  // (zoo.exe 0x4e05f7: over one of the same kind not yet worn, free)
  if (const Piece *p = this->at(e))
    if (p->type == type) {
      float life = p->life < 0 ? static_cast<float>(this->typeList[type].life) : p->life;
      if (life > this->typeList[type].decayedLife)
        return 0;
    }
  return this->typeList[type].cost;
}

bool Fences::worn(const Edge &e) const {
  const Piece *p = this->at(e);
  if (!p || p->tank >= 0)
    return false;
  const FenceType &t = this->typeList[p->type];
  return !t.indestructible && p->life >= 0 && p->life <= t.decayedLife;
}

void Fences::repair(const Edge &e) {
  auto it = this->edges.find(e);
  if (it != this->edges.end())
    it->second.life = static_cast<float>(this->typeList[it->second.type].life);
}

float Fences::lifeOf(const Edge &e) const {
  const Piece *p = this->at(e);
  return p ? p->life : -1;
}

void Fences::setLife(const Edge &e, float life) {
  auto it = this->edges.find(e);
  if (it != this->edges.end())
    it->second.life = life;
}

Fences::FilterState Fences::filterState(const Filter &f) const {
  const Exhibit *ex = this->exhibit(f.tank);
  if (!ex || !ex->tank || ex->water <= 0.0f)
    return FilterState::Off;
  if (f.health <= 0)
    return FilterState::Broken;
  return f.health <= this->filterType(f.file).decayedHealth ? FilterState::Decayed : FilterState::Running;
}

std::pair<std::string, int> Fences::filterSound(const Filter &f) const {
  const FilterType &k = this->filterType(f.file);
  switch (this->filterState(f)) {
  case FilterState::Running: return {k.healthySound, k.healthyAtten};
  case FilterState::Decayed: return {k.decayedSound, k.decayedAtten};
  default: return {"", 0};
  }
}

void Fences::serviceFilter(int index) {
  // (zoo.exe 0x595c8e: health back to cStartingHealth; its decay countdown
  // runs on, not restarted; serviceAndDate 0x595cad: and the day it was
  // serviced, +0x180, is today)
  if (Filter *f = this->filter(index)) {
    f->health = static_cast<float>(this->filterType(f->file).startHealth);
    f->servicedDay = this->today;
  }
}

int Fences::takeUpkeep() {
  int whole = static_cast<int>(this->upkeepOwed);
  this->upkeepOwed -= whole;
  return whole;
}

// ----------------------------------------------------------------------------
// Tank filters
// ----------------------------------------------------------------------------
// (zoo.exe 0x5054f6: the tile's four sides in turn - north, east, south,
// west - each with a wall on it and a tank beyond that has no filter; the way
// it's held if that's one, else the last of them. measured 12-27, the Lab's
// Play original: a filter by the end of a long wall faces that wall; ours
// faced the tank's middle)
int Fences::filterSide(int x, int y, const FilterType &k, int held, int mine, int *tank) const {
  static const int steps[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
  int side = -1;
  for (int s = 0; s < 4 && side != held; s++)
    for (int ty = y; ty < y + k.footprintY && side != held; ty++)
      for (int tx = x; tx < x + k.footprintX && side != held; tx++) {
        const int nx = tx + steps[s][0], ny = ty + steps[s][1];
        if (nx >= x && nx < x + k.footprintX && ny >= y && ny < y + k.footprintY)
          continue;
        const int id = this->exhibitAt(nx, ny);
        const Exhibit *ex = id >= 0 && (mine < 0 || id == mine) ? this->exhibit(id) : nullptr;
        if (!ex || !ex->tank)
          continue;
        const Edge wall = steps[s][0] != 0 ? Edge{false, std::max(tx, nx), ty} : Edge{true, tx, std::max(ty, ny)};
        const Piece *p = this->at(wall);
        if (!p || (p->tank != id && p->tank2 != id))
          continue;
        bool taken = false;
        for (const Filter &o : this->filterList)
          taken = taken || (mine < 0 && o.tank == id);
        if (taken)
          continue;
        side = s * 2;
        if (tank)
          *tank = id;
      }
  return side;
}

void Fences::faceFilters() {
  for (Filter &f : this->filterList) {
    const int held = f.dx > 0 ? 2 : f.dx < 0 ? 6 : f.dy > 0 ? 4 : 0;
    const int side = this->filterSide(f.x, f.y, this->filterType(f.file), held, f.tank, nullptr);
    if (f.tank < 0 || side < 0)
      continue;
    f.dx = side == 2 ? 1.0f : side == 6 ? -1.0f : 0.0f;
    f.dy = side == 4 ? 1.0f : side == 0 ? -1.0f : 0.0f;
  }
}

Fences::Fit Fences::filterFit(int x, int y, const WorldMap &map, int *tank, int *facing) const {
  const FilterType &k = this->filterType();
  if (k.file.empty())
    return Fit::Outside;
  auto inside = [&](int tx, int ty) {
    return tx >= x && tx < x + k.footprintX && ty >= y && ty < y + k.footprintY;
  };
  Fit worst = Fit::Ok;
  for (int ty = y; ty < y + k.footprintY; ty++)
    for (int tx = x; tx < x + k.footprintX; tx++) {
      Fit f = this->tileFit(tx, ty, map);
      if (f == Fit::Outside)
        return f;
      if (f == Fit::InTheWay || this->exhibitAt(tx, ty) >= 0)
        worst = Fit::InTheWay;
      // No fence across it
      if (inside(tx + 1, ty) && this->edges.count({false, tx + 1, ty}))
        worst = Fit::InTheWay;
      if (inside(tx, ty + 1) && this->edges.count({true, tx, ty + 1}))
        worst = Fit::InTheWay;
      // No other filter on it
      for (const Filter &o : this->filterList) {
        const FilterType &other = this->filterType(o.file);
        if (tx >= o.x && tx < o.x + other.footprintX && ty >= o.y && ty < o.y + other.footprintY)
          worst = Fit::InTheWay;
      }
    }
  // Beside a completed tank (across one of its walls) that has no filter
  int found = -1;
  const int side = this->filterSide(x, y, k, facing ? *facing : this->filterFacing, -1, &found);
  if (facing && side >= 0)
    *facing = side;
  if (tank)
    *tank = found;
  if (found < 0)
    return Fit::Outside;
  return worst;
}

// (zoo.exe ZTTankFilterType::createTankFilter 0x45d893, class slot 0x5c: a
// new filter of its kind)
bool Fences::placeFilter(int x, int y, const WorldMap &map) {
  int tank = -1, facing = this->filterFacing;
  if (this->filterFit(x, y, map, &tank, &facing) != Fit::Ok)
    return false;
  const FilterType &k = this->filterType();
  Filter f;
  f.file = k.file;
  f.x = x;
  f.y = y;
  f.tank = tank;
  f.health = static_cast<float>(k.startHealth);
  f.placedMonth = this->monthNow;
  // (zoo.exe 0x47e864: built and serviced now, 1 month in operation)
  f.builtDay = f.servicedDay = this->today;
  f.monthsRunning = 1;
  f.monthCheck = Original::filterMonthCheckSeconds;
  const CatalogItem *item = ItemCatalog::get().find(k.file);
  f.name = (item ? item->name : "Filter") + " " + std::to_string(++this->filtersMade);
  // Toward the tank's wall it stands at
  f.dx = facing == 2 ? 1.0f : facing == 6 ? -1.0f : 0.0f;
  f.dy = facing == 4 ? 1.0f : facing == 0 ? -1.0f : 0.0f;
  this->filterList.push_back(f);
  return true;
}

float Fences::filterGround(const Filter &f, const WorldMap &map) const {
  const FilterType &k = this->filterType(f.file);
  int h = 0;
  for (int ty = f.y; ty < f.y + k.footprintY; ty++)
    for (int tx = f.x; tx < f.x + k.footprintX; tx++)
      if (const MapTile *t = map.getTile(tx, ty))
        for (int c = 0; c < 4; c++)
          h = std::max(h, static_cast<int>(t->cornerHeight[c]));
  return static_cast<float>(h);
}

// (by its picture, as anything pointed at: zoo.exe 0x4333c2. ours took any
// click within 30 pixels of its middle)
int Fences::filterAt(float px, float py, const WorldRenderer &view, const WorldMap &map, float *depthOut) const {
  float best = -1e30f;
  int found = -1;
  for (size_t i = 0; i < this->filterList.size(); i++) {
    const Filter &f = this->filterList[i];
    const FilterType &k = this->filterType(f.file);
    float sx, sy, d;
    view.worldToScreenF(f.x + k.footprintX * 0.5f, f.y + k.footprintY * 0.5f, this->filterGround(f, map), sx, sy, d);
    const CompassDirection side = view.screenSide(f.dx, f.dy);
    if (d > best && k.idle && k.idle->hitTestAnchored(px, py, sx, sy, side, 0)) {
      best = d;
      found = static_cast<int>(i);
    }
  }
  if (depthOut)
    *depthOut = best;
  return found;
}

void Fences::newMonth() {
  // (filters roll their upkeep on their own months: update above)
  for (Exhibit &ex : this->exhibitList) {
    ex.donationsLast = ex.donationsNow;
    ex.donationsNow = 0;
    ex.upkeepLast = ex.upkeepNow;
    ex.upkeepNow = 0;
  }
}

// (zoo.exe filterRemovedFromWorld 0x50558c: the tank's link to it cleared when it
// is this filter's, its linked objects (0x498270) and bubbles (0x4fb151) let go;
// filterServesTank 0x49805c and filterLinkValid 0x498026 test the link - ours
// keeps no link, a tank finds its filters by their tank id)
void Fences::removeFilter(int index) {
  if (index >= 0 && index < static_cast<int>(this->filterList.size()))
    this->filterList.erase(this->filterList.begin() + index);
}

// zoo.exe ZTTankFilter::sellValue 0x50c961: health (+0x15c) 0 or less,
// nothing; else its cost (type slot 0xa4) x 0.8, halved (0x630d54) while
// the health is at or under cDecayedHealth (type +0x16c)
float Fences::sellValue(int index) const {
  if (index < 0 || index >= static_cast<int>(this->filterList.size()))
    return 0;
  const Filter &f = this->filterList[index];
  if (f.health <= 0)
    return 0;
  const FilterType &k = this->filterType(f.file);
  float v = k.cost * Original::sellFactor;
  return f.health <= k.decayedHealth ? v * Original::sellHalf : v;
}

// ----------------------------------------------------------------------------
// Drawing
// ----------------------------------------------------------------------------
// Where a piece stands: its edge's ends (world vertices) and their heights,
// the higher side's where the edge is a cliff (a fence stands on top)
void Fences::edgeGeometry(const Edge &e, const Piece &p, const WorldMap &map, int &ax,
                          int &ay, int &bx, int &by, int &h0, int &h1) const {
  (void)p;
  if (e.alongX) {
    ax = e.x; ay = e.y; bx = e.x + 1; by = e.y;
  } else {
    ax = e.x; ay = e.y; bx = e.x; by = e.y + 1;
  }
  // The tiles on either side, and their corners at the edge's ends
  auto corner = [&](int tx, int ty, int vx, int vy, int &h) {
    const MapTile *t = map.getTile(tx, ty);
    if (!t)
      return;
    int c = (vx > tx ? 1 : 0) + (vy > ty ? 2 : 0); // x1? y1?
    static const int index[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X0Y1, CORNER_X1Y1};
    h = std::max(h, static_cast<int>(t->cornerHeight[index[c]]));
  };
  h0 = h1 = INT32_MIN;
  int t1x, t1y, t2x, t2y;
  if (e.alongX) {
    t1x = e.x; t1y = e.y - 1; t2x = e.x; t2y = e.y;
  } else {
    t1x = e.x - 1; t1y = e.y; t2x = e.x; t2y = e.y;
  }
  corner(t1x, t1y, ax, ay, h0);
  corner(t2x, t2y, ax, ay, h0);
  corner(t1x, t1y, bx, by, h1);
  corner(t2x, t2y, bx, by, h1);
  if (h0 == INT32_MIN)
    h0 = 0;
  if (h1 == INT32_MIN)
    h1 = 0;
}

namespace {
struct TankSide {
  int ix = 0, iy = 0, dx = 0, dy = 0;
  bool front = false;
  int outside = 0;
  // (the ground at each end: at the edge's (x, y), and its other end - on a
  // slope they differ, and the ground line between them slopes)
  int outsideA = 0, outsideB = 0;
};
} // namespace

static bool tankSide(const Fences::Exhibit &ex, const Fences::Edge &e, const WorldMap &map,
                     const WorldRenderer &view, TankSide &s) {
  int ax = e.alongX ? e.x : e.x - 1, ay = e.alongX ? e.y - 1 : e.y;
  bool aIn = ex.tiles.count({ax, ay}) > 0, bIn = ex.tiles.count({e.x, e.y}) > 0;
  if (aIn == bIn)
    return false;
  s.ix = aIn ? ax : e.x;
  s.iy = aIn ? ay : e.y;
  int ox = aIn ? e.x : ax, oy = aIn ? e.y : ay;
  s.dx = ox - s.ix;
  s.dy = oy - s.iy;
  CompassDirection side = view.screenSide(static_cast<float>(s.dx), static_cast<float>(s.dy));
  s.front = side == CompassDirection::SW || side == CompassDirection::SE;
  s.outside = s.outsideA = s.outsideB = ex.floorHeight;
  if (const MapTile *t = map.getTile(ox, oy)) {
    // (each end's corner: the vertex (x, y) and the one along the edge)
    auto cornerAt = [&](int vx, int vy) {
      static const int index[4] = {CORNER_X0Y0, CORNER_X1Y0, CORNER_X0Y1, CORNER_X1Y1};
      return static_cast<int>(t->cornerHeight[index[(vx > ox ? 1 : 0) + (vy > oy ? 2 : 0)]]);
    };
    s.outsideA = cornerAt(e.x, e.y);
    s.outsideB = e.alongX ? cornerAt(e.x + 1, e.y) : cornerAt(e.x, e.y + 1);
    // The outside tile's corners along the edge
    int c0, c1;
    if (s.dx > 0) {
      c0 = CORNER_X0Y0; c1 = CORNER_X0Y1;
    } else if (s.dx < 0) {
      c0 = CORNER_X1Y0; c1 = CORNER_X1Y1;
    } else if (s.dy > 0) {
      c0 = CORNER_X0Y0; c1 = CORNER_X1Y0;
    } else {
      c0 = CORNER_X0Y1; c1 = CORNER_X1Y1;
    }
    s.outside = std::min(t->cornerHeight[c0], t->cornerHeight[c1]);
  }
  return true;
}

// (a tank's wall by its solid pixels, as anything pointed at, zoo.exe
// 0x4333c2 - measured 12-27, the Lab's Play original: its rail, its posts and
// its foot, seen through the water too; its glass never, front or back, what
// stands behind it picked instead)
bool Fences::pieceAt(float px, float py, const WorldRenderer &view, const WorldMap &map,
                     Edge &found, bool wholeFace) const {
  float best = 20.0f * 20.0f; // within 20 logical pixels of its middle
  bool any = false;
  this->pieceBelowTop = 1e9f;
  this->piecePixel = false;
  this->pieceDepth = -1e30f;
  // A tank's wall: anywhere on its face, from the floor up to its top (a
  // raised one's middle was far from where it was looked for); of two in
  // the way, the nearer
  float nearest = -1e30f;
  for (const auto &kv : this->edges) {
    if (kv.second.tank < 0)
      continue;
    const Exhibit *x = this->exhibit(wholeFace ? kv.second.tank : this->drawnWith(kv.first, kv.second, map, view));
    if (!x)
      continue;
    int ax, ay, bx, by, h0, h1;
    this->edgeGeometry(kv.first, kv.second, map, ax, ay, bx, by, h0, h1);
    // (a front one - its outside toward the viewer - only above the ground:
    // under it is the ground in front of the tank)
    const Edge &e = kv.first;
    int ox = e.alongX ? e.x : e.x - 1, oy = e.alongX ? e.y - 1 : e.y;
    if (x->tiles.count({ox, oy}))
      ox = e.x, oy = e.y;
    int ix = ox == e.x && oy == e.y ? (e.alongX ? e.x : e.x - 1) : e.x;
    int iy = ox == e.x && oy == e.y ? (e.alongX ? e.y - 1 : e.y) : e.y;
    float tx, ty, outD, inD;
    view.worldToScreenF(ox + 0.5f, oy + 0.5f, 0, tx, ty, outD);
    view.worldToScreenF(ix + 0.5f, iy + 0.5f, 0, tx, ty, inD);
    // (a front one from the ground just outside it: where that's higher
    // than the tank's own, the ground hides the wall's foot - looked for
    // from the tank's ground, a sunken tank in a dip was picked from the
    // grass in front of it. ours: the ground at this wall's own ends, h0
    // and h1 - on a slope a tank's floor is sunk from its tiles' average,
    // #274, and the tank's highest corner can be as high as its walls)
    float low = static_cast<float>(x->floorHeight);
    if (outD > inD) {
      low = std::max(low, static_cast<float>(std::max(h0, h1)));
      if (const MapTile *out = map.getTile(ox, oy))
        low = std::max(low, static_cast<float>(out->height));
    }
    if (low >= x->wallTop())
      continue;
    float s0x, s0y, s1x, s1y, t0x, t0y, t1x, t1y, d0, d1;
    view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), low, s0x, s0y, d0);
    view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), low, s1x, s1y, d1);
    view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), x->wallTop(), t0x, t0y, d0);
    view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), x->wallTop(), t1x, t1y, d1);
    // (its posts stand out past its ends, and over its rail)
    const float past = wholeFace ? 0.0f : 24.0f;
    if (std::fabs(s1x - s0x) < 0.5f || px < std::min(s0x, s1x) - past || px > std::max(s0x, s1x) + past)
      continue;
    float f = std::clamp((px - s0x) / (s1x - s0x), 0.0f, 1.0f);
    float top = t0y + (t1y - t0y) * f - 4.0f, bottom = s0y + (s1y - s0y) * f;
    if (py < top - past || py > bottom + (outD > inD ? 0.0f : past))
      continue;
    // (a back wall - seen from inside, from the floor up: its face below
    // the ground's line only through the tank itself. On screen that depth
    // reaches down past the tank, over the ground and paths in front and
    // beside it, which then couldn't be picked)
    if (outD <= inD) {
      float g0x, g0y, g1x, g1y, gd;
      view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), static_cast<float>(x->groundHeight), g0x, g0y, gd);
      view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), static_cast<float>(x->groundHeight), g1x, g1y, gd);
      if (py > g0y + (g1y - g0y) * f) {
        float rx, ry;
        view.screenToWorldAt(px, py, static_cast<float>(x->groundHeight), rx, ry);
        if (!x->tiles.count({static_cast<int>(std::floor(rx)), static_cast<int>(std::floor(ry))}))
          continue;
      }
    }
    float depth = (d0 + d1) * 0.5f;
    if (depth > nearest && !wholeFace) {
      TankSide ts;
      if (!tankSide(*x, e, map, view, ts))
        continue;
      std::vector<TankPiece> pieces;
      this->tankPieces(e, kv.second, *x, view, ts.front, pieces);
      const CompassDirection side = view.screenSide(static_cast<float>(ts.dx), static_cast<float>(ts.dy));
      bool on = false;
      for (const TankPiece &tp : pieces) {
        if (tp.glass || tp.ladder || on)
          continue;
        float sx, sy, d;
        view.worldToScreenF((ax + bx) * 0.5f, (ay + by) * 0.5f, tp.height, sx, sy, d);
        on = tp.art->hitTestAnchored(px, py, sx, sy, side);
      }
      if (!on)
        continue;
    }
    if (depth > nearest) {
      nearest = depth;
      found = kv.first;
      any = true;
      this->pieceBelowTop = py - (top + 4.0f);
    }
  }
  // (an ordinary fence by the cursor, nearer than the tank's wall, wins:
  // the tank's always did, so pointing at the next exhibit's fence in front
  // of a tank picked the tank)
  const bool tankFound = any;
  const Edge tankEdge = found;
  float fenceDepth = -1e30f;
  any = false;
  // A fence piece under the pointer by its picture, drawn as collect draws it
  // (its middle at half its ends' height, facing its side, the worn or
  // sloped art): of those hit, the nearest. measured 11-28, the Lab's Play
  // original, Tutorial 1: the bulldozer at 350,398 took the front fence piece
  // whose upright stands there, about 20 px over its middle; ours looked only
  // within 20 px of the middle and missed it
  for (const auto &kv : this->edges) {
    const Piece &p = kv.second;
    if (p.tank >= 0 || p.type < 0 || p.type >= static_cast<int>(this->typeList.size()))
      continue;
    const FenceType &t = this->typeList[p.type];
    int ax, ay, bx, by, h0, h1;
    this->edgeGeometry(kv.first, p, map, ax, ay, bx, by, h0, h1);
    const float angle = p.facing * 3.14159265f / 4.0f;
    const CompassDirection side = view.screenSide(std::sin(angle), -std::cos(angle));
    Animation *const *set = t.art[p.gate ? 1 : 0];
    if (!p.gate && !t.indestructible && p.life >= 0) {
      if (p.life <= 0.0f && t.broke[0])
        set = t.broke;
      else if (p.life <= t.decayedLife && t.det[0])
        set = t.det;
    }
    Animation *art = set[0];
    if (h0 != h1) {
      float s0x, s0y, s1x, s1y, dd;
      view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), 0, s0x, s0y, dd);
      view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), 0, s1x, s1y, dd);
      const bool startLeft = side == CompassDirection::NE || side == CompassDirection::NW;
      const int hStart = ((s0x < s1x) == startLeft) ? h0 : h1, hEnd = ((s0x < s1x) == startLeft) ? h1 : h0;
      if (Animation *slope = set[hEnd > hStart ? 1 : 2])
        art = slope;
    }
    if (!art)
      continue;
    float sx, sy, d;
    view.worldToScreenF((ax + bx) * 0.5f, (ay + by) * 0.5f, (h0 + h1) * 0.5f, sx, sy, d);
    if (art->hitTestAnchored(px, py, sx, sy, side) && d > fenceDepth) {
      fenceDepth = d;
      found = kv.first;
      any = true;
    }
  }
  if (any) {
    this->piecePixel = true;
    if (tankFound && fenceDepth <= nearest) {
      this->pieceDepth = nearest;
      found = tankEdge;
      return true;
    }
    this->pieceDepth = fenceDepth;
    this->pieceBelowTop = 1e9f;
    return true;
  }
  for (const auto &kv : this->edges) {
    int ax, ay, bx, by, h0, h1;
    this->edgeGeometry(kv.first, kv.second, map, ax, ay, bx, by, h0, h1);
    // (a tank's walls only on their face, above: near one's top is the
    // ground behind it, a path there to be picked)
    if (kv.second.tank >= 0)
      continue;
    float h = (h0 + h1) * 0.5f + 1.0f; // about half way up a fence
    float sx, sy, d;
    view.worldToScreenF((ax + bx) * 0.5f, (ay + by) * 0.5f, h, sx, sy, d);
    float dist = (sx - px) * (sx - px) + (sy - py) * (sy - py);
    if (dist < best) {
      best = dist;
      found = kv.first;
      fenceDepth = d;
      any = true;
    }
  }
  if (tankFound && (!any || fenceDepth <= nearest)) {
    this->piecePixel = true;
    this->pieceDepth = nearest;
    found = tankEdge;
    return true;
  }
  if (any)
    this->pieceBelowTop = 1e9f;
  return any;
}

// A tank wall's edge: the tank tile inside it, the way out, whether it's at
// the front (its outside toward the viewer, down-left or down-right: the
// tank is seen through it) and the ground just outside it
// The water's and glass's art sets for how clean a tank is (tanks.cfg
// murkyWaterPurity 60, veryMurky 20, extremelyMurky 1)
static std::string scumSuffix(float purity) {
  return purity < 1 ? "es" : purity < 20 ? "hs" : purity < 60 ? "ls" : "";
}

// How see-through the original draws a tank's water and glass
constexpr Uint8 kTankAlpha = static_cast<Uint8>(Original::tankBlend * 255.0f + 0.5f);

// A tank wall's pieces, bottom to top. A wall L units high has its bottom
// rail's piece at the floor and its top rail's two units under the top (that
// art reaches up to the rim, the posts' caps past it), the rows between
// glass only but for the posts; at two units high one piece has both rails
// ("low"). Its glass, a pane a unit (anchored at the unit's foot), from the
// water to the top. The ends of a run of wall get the corner posts.
void Fences::tankPieces(const Edge &e, const Piece &p, const Exhibit &ex, const WorldRenderer &view,
                        bool front, std::vector<TankPiece> &out) const {
  const FenceType &t = this->typeList[p.type];
  int ax = e.x, ay = e.y, bx = e.alongX ? e.x + 1 : e.x, by = e.alongX ? e.y : e.y + 1;
  Edge prev = e, next = e;
  if (e.alongX) { prev.x--; next.x++; } else { prev.y--; next.y++; }
  auto isTankWall = [&](const Edge &n) {
    const Piece *q = this->at(n);
    return q && (q->tank == ex.id || q->tank2 == ex.id);
  };
  float s0x, s0y, s1x, s1y, d;
  view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), 0, s0x, s0y, d);
  view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), 0, s1x, s1y, d);
  bool prevLeft = s0x < s1x; // prev joins the edge at (ax, ay)
  bool left = isTankWall(prevLeft ? prev : next);
  bool right = isTankWall(prevLeft ? next : prev);
  // A back wall's art is drawn from inside the tank: its left and right
  // are the screen's the other way round
  if (!front)
    std::swap(left, right);
  int column = left && right ? 1 : right ? 0 : left ? 2 : 3;
  const int levels = ex.wallSub; // (a piece every height unit, 16 px)
  const int rows = std::max(1, levels);
  // (each a unit under the one above it from the top, the top one a unit
  // under the walls' height: its rail reaches it; a 1-high wall is the low
  // pieces alone - tankwall.ai's "1-height tank")
  // (the back walls' art at the same height as the front walls' - measured:
  // the original against ours, the same tanks at the same ground heights
  // (ZT_TANK_LAB=atltank,tankwall ZT_TANK_LAB_PATH, saved and loaded in
  // Play original, #101): their posts and rails line up to the pixel with
  // no drop, half a unit low with the 0.5 drop kept from the subtile walls)
  const float drop = 0.0f;
  for (int k = 0; k < rows; k++) {
    int level = rows == 1 ? -1 : k == 0 ? 0 : k == rows - 1 ? 2 : 1;
    Animation *a = level < 0 ? (t.tankLow[column] ? t.tankLow[column] : t.tankLow[1])
                             : t.tankArt[column][level];
    if (!a && level >= 0)
      a = t.tankArt[1][level];
    // The gate: the wall as everywhere, its ladder's rungs over it (as the
    // original: a back wall's on its inside face, a front wall's on its
    // outside face down to the ground)
    if (a)
      out.push_back({a, ex.floorHeight + k * 1.0f - drop, false, k == rows - 1});
    if (p.gate && t.ladder)
      out.push_back({t.ladder, ex.floorHeight + k * 1.0f - drop, false, k == rows - 1, true});
  }
  // (the ladder goes on over the rail to the platform, its rails the outer
  // legs of the platform's handles - measured: the original's a unit taller,
  // on a front wall 12-26 and on a back wall 12-27, the Lab side by side)
  if (p.gate && t.ladder)
    out.push_back({t.ladder, ex.floorHeight + rows * 1.0f - drop, false, true, true});
  // The glass: "\" edges (facing down-left / up-right) and "/" ones
  bool falling = (s1y - s0y) * (s1x - s0x) > 0;
  Animation *glass = this->waterPart("glass" + scumSuffix(ex.purity),
                                     falling ? (front ? "fgrey" : "bgrey") : (front ? "rgrey" : "lgrey"));
  float level = ex.level > -1e8f ? ex.level : ex.floorHeight + ex.water * (ex.wallTop() - kWaterOffset - ex.floorHeight);
  // zoo.exe 0x495793 (called at 0x4cdd14, 0x4d0274 for the back walls and
  // 0x4cfe34 for the front ones): a pane for each unit from the water's
  // height (habitat +0x188) up to the walls' (+0x184), front and back alike;
  // what's under the water has the water over it and no glass, and a wall
  // that's cNoDrawWater (type +0x199) has none at all
  if (glass && !t.noDrawWater)
    for (float h = ex.wallTop() - 1.0f; h > level - 0.5f; h -= 1.0f)
      out.push_back({glass, h, true, false});
}

std::pair<int, int> Fences::glassPanes(int tank, const WorldRenderer &view) const {
  std::pair<int, int> n{1 << 20, 0};
  const Exhibit *ex = this->exhibit(tank);
  if (ex)
    for (const auto &kv : this->edges)
      if (kv.second.tank == tank || kv.second.tank2 == tank)
        for (bool front : {false, true}) {
          std::vector<TankPiece> pieces;
          this->tankPieces(kv.first, kv.second, *ex, view, front, pieces);
          const int panes = static_cast<int>(std::count_if(pieces.begin(), pieces.end(), [](const TankPiece &p) { return p.glass; }));
          n = {std::min(n.first, panes), std::max(n.second, panes)};
        }
  return n;
}

int Fences::waterSubtiles(const Exhibit &ex) const {
  if (!ex.tank || ex.water <= 0)
    return 0;
  float level = ex.level > -1e8f ? ex.level : ex.floorHeight + ex.water * (ex.wallTop() - kWaterOffset - ex.floorHeight);
  return std::max(0, static_cast<int>(std::lround((level - ex.floorHeight) * 2.0f)));
}

bool Fences::tankHasGate(int tank) const {
  for (const auto &kv : this->edges)
    if (kv.second.gate && (kv.second.tank == tank || kv.second.tank2 == tank))
      return true;
  return false;
}

// zoo.exe tankDrainCheck 0x6064ed: with a unit that stops it (0x60656e), the
// message 10551 only if the tank has a gate (habitatGateTile 0x410349), else
// nothing at all - and the tank isn't drained either way
int Fences::drainRefusal(int tank) const {
  const Exhibit *ex = this->exhibit(tank);
  if (!ex || !(ex->animals > 0 || (this->drainBlocker && this->drainBlocker(tank))))
    return 0;
  return this->tankHasGate(tank) ? 1 : 2;
}

bool Fences::byTankLadder(const Exhibit &ex, int x, int y) const {
  for (const auto &[e, p] : this->edges) {
    if (!p.gate || (p.tank != ex.id && p.tank2 != ex.id))
      continue;
    int ax = e.alongX ? e.x : e.x - 1, ay = e.alongX ? e.y - 1 : e.y;
    int ix = ex.tiles.count({ax, ay}) ? ax : e.x, iy = ex.tiles.count({ax, ay}) ? ay : e.y;
    if (ix == x && iy == y)
      return true;
  }
  return false;
}

bool Fences::byTankWall(const Exhibit &ex, int x, int y, int r) const {
  for (int dy = -r; dy <= r; dy++)
    for (int dx = -r; dx <= r; dx++) {
      int tx = x + dx, ty = y + dy;
      if (!ex.tiles.count({tx, ty}))
        continue;
      for (const Edge &e : {Edge{true, tx, ty}, Edge{true, tx, ty + 1}, Edge{false, tx, ty}, Edge{false, tx + 1, ty}})
        if (const Piece *p = this->at(e))
          if (p->tank == ex.id || p->tank2 == ex.id)
            return true;
    }
  return false;
}

// A tank's near glass, corner by corner, for clipping what is drawn in it.
// Every edge of it that belongs to the tank is asked whether it faces the
// viewer (tankSide, the same test the wall art uses), and the ones that do
// give their two ends: at the water's level and at the tank's floor. Those
// corners are the shape a body in the water must not pass.
void Fences::tankNearGlass(const Exhibit &ex, const WorldMap &map, const WorldRenderer &view,
                           std::vector<std::array<float, 3>> &out) const {
  out.clear();
  if (!ex.tank || ex.tiles.empty())
    return;
  // (the tank's walls: an edge with a tank tile on one side and not the other)
  std::set<Edge> walls;
  for (const auto &t : ex.tiles) {
    const Edge four[4] = {Edge{true, t.first, t.second}, Edge{true, t.first, t.second + 1},
                          Edge{false, t.first, t.second}, Edge{false, t.first + 1, t.second}};
    for (const Edge &e : four) {
      const Piece *p = this->at(e);
      if (p && (p->tank == ex.id || p->tank2 == ex.id))
        walls.insert(e);
    }
  }
  if (walls.empty())
    return;
  // The whole rim, to tell whether every side has a wall (a tank short of one
  // is open to the air: its animals are drawn whole, as the original did)
  size_t rimSides = 0;
  for (const auto &t : ex.tiles) {
    const Edge four[4] = {Edge{true, t.first, t.second}, Edge{true, t.first, t.second + 1},
                          Edge{false, t.first, t.second}, Edge{false, t.first + 1, t.second}};
    for (const Edge &e : four) {
      int ax = e.alongX ? e.x : e.x - 1, ay = e.alongX ? e.y - 1 : e.y;
      const bool aIn = ex.tiles.count({ax, ay}) > 0, bIn = ex.tiles.count({e.x, e.y}) > 0;
      if (aIn != bIn)
        rimSides++;
    }
  }
  if (walls.size() < rimSides)
    return;
  // (the tank's own water level when it has one: wall height and fill, as
  // its water and glass are drawn - the height its fish swim at)
  const float top = ex.level > -1e8f ? ex.level
                                     : static_cast<float>(ex.floorHeight + this->waterLevel(ex));
  const float bottom = static_cast<float>(ex.floorHeight);
  for (const Edge &e : walls) {
    TankSide ts;
    if (!tankSide(ex, e, map, view, ts) || !ts.front)
      continue;
    const float x0 = static_cast<float>(e.alongX ? e.x : e.x - 1);
    const float y0 = static_cast<float>(e.alongX ? e.y - 1 : e.y);
    const float x1 = e.alongX ? x0 + 1.0f : x0;
    const float y1 = e.alongX ? y0 : y0 + 1.0f;
    out.push_back({x0, y0, top});
    out.push_back({x1, y1, top});
    out.push_back({x1, y1, bottom});
    out.push_back({x0, y0, bottom});
  }
}

int Fences::drawnWith(const Edge &e, const Piece &p, const WorldMap &map, const WorldRenderer &view) const {
  if (p.tank2 < 0)
    return p.tank;
  for (int id : {p.tank, p.tank2}) {
    TankSide ts;
    const Exhibit *ex = this->exhibit(id);
    if (ex && tankSide(*ex, e, map, view, ts) && !ts.front)
      return id;
  }
  return p.tank;
}

// The way a tank wall's art faces: from where it is (in or out of the
// tank), not the way it happened to be dragged (one dragged the other way
// put its corner posts at the wrong ends)
static CompassDirection tankSide(const WorldRenderer &view, const TankSide &ts) {
  return view.screenSide(static_cast<float>(ts.dx), static_cast<float>(ts.dy));
}

static CompassDirection ladderSide(const WorldRenderer &view, const TankSide &ts) {
  return tankSide(view, ts);
}

int Fences::platformAt(float px, float py, const WorldRenderer &view, const WorldMap &map, Edge *at,
                       float *depthOut) const {
  float best = -1e30f;
  int found = -1;
  for (const auto &kv : this->edges) {
    const Piece &p = kv.second;
    if (!p.gate || p.tank < 0)
      continue;
    const Exhibit *ex = this->exhibit(p.tank);
    if (!ex || !this->typeList[p.type].platform)
      continue;
    const Edge &e = kv.first;
    float mx = e.alongX ? e.x + 0.5f : static_cast<float>(e.x);
    float my = e.alongX ? static_cast<float>(e.y) : e.y + 0.5f;
    // (where it's drawn: the gate's middle at the walls' top, #156)
    float sx, sy, d;
    view.worldToScreenF(mx, my, ex->wallTop(), sx, sy, d);
    // (its picture where it's drawn, facing into the tank - a click on
    // the board opens the tank. measured 11-25, the Lab's Play original,
    // Marine Mania tutorial: the new tank's platform clicked on its board
    // opened its Exhibit panels; ours tested a box round the gate's middle,
    // which the board stands 25 px to one side of, and took the wall)
    TankSide ts;
    if (!tankSide(*ex, e, map, view, ts))
      continue;
    // (behind a front wall's rail, over a back wall's: as collect draws it)
    float wx, wy, wd;
    view.worldToScreenF(mx, my, ex->wallTop() - 2.0f, wx, wy, wd);
    float depth = ts.front ? wd - 0.05f : wd + 0.6f;
    bool on = this->typeList[p.type].platform->hitTestAnchored(px, py, sx, sy, tankSide(view, ts));
    // (its ladder: down the outside of a front wall to the ground)
    if (!on) {
      float gx0, gy0, gx1, gy1, gd;
      view.worldToScreenF(static_cast<float>(e.x), static_cast<float>(e.y), static_cast<float>(ts.outsideA), gx0, gy0, gd);
      view.worldToScreenF(static_cast<float>(e.x + (e.alongX ? 1 : 0)), static_cast<float>(e.y + (e.alongX ? 0 : 1)),
                          static_cast<float>(ts.outsideB), gx1, gy1, gd);
      const float along = std::fabs(gx1 - gx0) < 0.5f ? 0.5f : std::clamp((px - gx0) / (gx1 - gx0), 0.0f, 1.0f);
      std::vector<TankPiece> pieces;
      if (!ts.front || py <= gy0 + (gy1 - gy0) * along)
        this->tankPieces(e, p, *ex, view, ts.front, pieces);
      for (const TankPiece &tp : pieces) {
        if (!tp.ladder || on)
          continue;
        float lx, ly, ld;
        view.worldToScreenF(mx, my, tp.height, lx, ly, ld);
        on = tp.art->hitTestAnchored(px, py, lx, ly, ladderSide(view, ts));
      }
      if (on)
        depth = wd + 0.03f;
    }
    if (on && depth > best) {
      best = depth;
      found = ex->id;
      if (at)
        *at = e;
    }
  }
  if (depthOut)
    *depthOut = best;
  return found;
}

// ours: whether a fence type's art has lights (LightingAssets), asked once
static bool hasLights(const std::string &key) {
  static std::unordered_map<std::string, bool> known;
  auto it = known.find(key);
  if (it == known.end())
    it = known.emplace(key, LightingAssets::find(key) != nullptr).first;
  return it->second;
}

void Fences::collect(const WorldRenderer &view, const WorldMap &map,
                     std::vector<Drawable> &out) const {
  this->lit.clear();
  // Each tank's ground in front that stands higher than the ground at its
  // walls' feet (a rock column, a step up out of the pit): the top of each
  // such tile on the screen, its four corners in turn. Its front glass, posts
  // and diver platform are cut along those tops as along the ground line -
  // measured: the original draws such a column over the tank's front corner
  // post, rail and glass (ExavatorZoo, Lab Play original)
  using GroundTop = std::array<SDL_FPoint, 4>;
  std::map<int, const std::vector<GroundTop> *> frontTops;
  // (the highest of those tops over screen column x: 1e9 where there's none)
  auto topOver = [](const std::vector<GroundTop> *tops, float x) {
    float best = 1e9f;
    if (tops)
      for (const GroundTop &q : *tops)
        for (int k = 0; k < 4; k++) {
          const SDL_FPoint &a = q[k], &b = q[(k + 1) % 4];
          if (x < std::min(a.x, b.x) || x > std::max(a.x, b.x))
            continue;
          best = std::min(best, std::fabs(b.x - a.x) < 0.01f ? std::min(a.y, b.y) : a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x));
        }
    return best;
  };
  auto add = [&](const Edge &e, const Piece &p, int type, bool tinted, SDL_Color tint) {
    const bool placed = !tinted;
    const FenceType &t = this->typeList[type];
    if (p.gate && !tinted && e == this->hoverGate) {
      tinted = true;
      tint = Animation::kPointedAt;
    }
    int ax, ay, bx, by, h0, h1;
    this->edgeGeometry(e, p, map, ax, ay, bx, by, h0, h1);
    float angle = p.facing * 3.14159265f / 4.0f;
    CompassDirection side = view.screenSide(std::sin(angle), -std::cos(angle));
    float mx = (ax + bx) * 0.5f, my = (ay + by) * 0.5f;

    // A tank's walls: stacked from its floor to the top. A front one (the
    // tank seen through it) here, sorted with everything else, from the
    // ground outside it up (its top rail always); what's under that, and
    // the back ones, go with the tank's inside, under the ground in front
    // and the water. Its gate is wall too, the diver platform on it (the
    // ladder's with the inside).
    if (p.tank >= 0) {
      const Exhibit *ex = this->exhibit(this->drawnWith(e, p, map, view));
      TankSide ts;
      if (ex && t.tankArt[1][0] && tankSide(*ex, e, map, view, ts)) {
        const float top = ex->wallTop();
        // The ground line along its outside: what's under it isn't seen (as
        // the original: the ground in front hides the wall, the posts too)
        float g0x, g0y, g1x, g1y, gd;
        // (each end at its own ground: on a slope the line slopes with it -
        // measured: the original hides a front wall under ground rising
        // along it from the end where it starts to rise; at the lower end's
        // height for both, ours drew the wall's top and glass over the
        // slope, Lab Play original 11-22)
        view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), static_cast<float>(ts.outsideA), g0x, g0y, gd);
        view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), static_cast<float>(ts.outsideB), g1x, g1y, gd);
        if (g0x > g1x) {
          std::swap(g0x, g1x);
          std::swap(g0y, g1y);
        }
        // (past its ends: at the tank's front corner the ground turns back
        // up along the other front wall - the corner post cut there too; at
        // a side corner it stays level: never lower than the end, or
        // slivers of the posts showed in the grass)
        auto groundY = [&](float x) {
          float slope = (g1y - g0y) / std::max(0.001f, g1x - g0x);
          if (x <= g0x)
            return std::min(g0y, g0y - slope * (x - g0x));
          if (x >= g1x)
            return std::min(g1y, g1y - slope * (x - g1x));
          return g0y + slope * (x - g0x);
        };
        // (drawn in narrow strips, each cut at the ground under it)
        // (only across the art's own width: across the whole wall, every
        // piece by the ground made thousands of strips - a big raised tank
        // slowed the game to 20 frames a second)
        // (only a piece that crosses the ground line is cut, in narrow
        // strips across its own width - across the whole wall, every piece
        // by the ground made thousands of them, a big raised tank slowing the
        // game to 20 frames a second; one wholly over the line is drawn
        // whole, one wholly under it not at all)
        // (and, on a front wall, along the tops of the higher ground in front
        // of the tank, frontTops)
        const auto tankTops = frontTops.find(ex->id);
        const std::vector<GroundTop> *tops = ts.front && tankTops != frontTops.end() ? tankTops->second : nullptr;
        auto cutY = [&](float x) { return std::min(groundY(x), topOver(tops, x)); };
        // (whether a piece's art reaches over one of those tops' columns)
        auto underTop = [&](const Drawable &d) {
          float L, T, R, B;
          if (!tops || tops->empty() || !d.art || !d.art->anchoredBounds(d.sx, d.sy, d.side, L, T, R, B))
            return false;
          for (const GroundTop &q : *tops) {
            const float l = std::min({q[0].x, q[1].x, q[2].x, q[3].x}), r = std::max({q[0].x, q[1].x, q[2].x, q[3].x});
            const float t = std::min({q[0].y, q[1].y, q[2].y, q[3].y});
            if (r > L && l < R && t < B)
              return true;
          }
          return false;
        };
        auto pushCut = [&](const Drawable &d) {
          float L, T, R, B;
          if (!d.art || !d.art->anchoredBounds(d.sx, d.sy, d.side, L, T, R, B)) {
            out.push_back(d);
            return;
          }
          float lo = 1e9f, hi = -1e9f;
          for (float x : {L, R, std::clamp(g0x, L, R), std::clamp(g1x, L, R)}) {
            lo = std::min(lo, cutY(x));
            hi = std::max(hi, cutY(x));
          }
          // (the ground tops' corners within it too: the cut bends there)
          if (tops)
            for (const GroundTop &q : *tops)
              for (const SDL_FPoint &c : q)
                if (c.x > L && c.x < R) {
                  lo = std::min(lo, cutY(c.x));
                  hi = std::max(hi, cutY(c.x));
                }
          if (B <= lo) {
            out.push_back(d);
            return;
          }
          if (T >= hi)
            return;
          // (the line moves 2 px in 4 along a level wall: cut within a pixel;
          // ground rising along it moves it a pixel in each, cut in pixels)
          const float steep = std::fabs(g1y - g0y) / std::max(0.001f, g1x - g0x);
          const float step = steep > 0.6f ? 1.0f : 4.0f;
          for (float x = std::floor(L); x < R; x += step) {
            Drawable strip = d;
            strip.clip = true;
            strip.clipX0 = x;
            strip.clipX1 = x + step;
            // (under a ground top, the highest of it across the strip: at its
            // middle alone, a post by a rock column's edge showed past it)
            strip.clipY1 = std::min({groundY(x + step * 0.5f), topOver(tops, x), topOver(tops, x + step * 0.5f),
                                     topOver(tops, x + step)});
            if (strip.clipY1 > T)
              out.push_back(strip);
          }
        };
        // (the bulldozer's red one: the wall, or the platform and its ladder,
        // whichever is pointed at. measured 12-27, the Lab's Play original:
        // over the platform it and the ladder are red, over the wall's rail
        // under it the wall alone)
        const bool redWall = !tinted || !this->deleting || this->redPart != RedPart::Platform,
                   redPlatform = !tinted || !this->deleting || this->redPart != RedPart::Wall;
        if (p.gate && t.platform && redPlatform) {
          // Facing into the tank (its art is named a quarter turn round from
          // the way it faces: NE, SE, SW, NW in turn)
          // (its art lines up with a wall facing its way: the wall's own)
          CompassDirection in = tankSide(view, ts);
          float sx, sy, depth;
          // At the walls' top, on every side - measured: the original's
          // against ours on the same tanks, all four ways round (the tank
          // lab's zoo in Play original, #156): its platforms lie a height
          // unit over where a back wall's was drawn here (two units under the
          // rim), half a unit over a front wall's, and the same on a back wall
          // facing up-right, whose art had been lifted 8 px as if it sat lower.
          // On a front wall that's inside the tank behind its rail, the
          // handles over it.
          float px = mx, py = my;
          view.worldToScreenF(px, py, top, sx, sy, depth);
          // (no nudge along a front wall: measured, the original's lies right
          // at the wall's middle there too - 7 px along, ours stood off it)
          float wx, wy, wallDepth;
          view.worldToScreenF(mx, my, static_cast<float>(top - 2), wx, wy, wallDepth);
          bool lit = !tinted && this->hoverPlatform == ex->id;
          const SDL_Color yellow = Animation::kPointedAt;
          // (on a back wall: over the tank's inside, drawn in strips - sorted at
          // the wall's middle, the strips beside it covered half its board)
          Drawable plat{ts.front ? wallDepth - 0.05f : wallDepth + 0.6f, sx, sy, t.platform, in,
                        lit ? yellow : tint, tinted || lit};
          // (and after the tank's inside under its board: that's drawn in
          // strips a tile wide, each sorted at the deepest point of the back
          // walls in its columns - by a side corner that's deeper than the
          // wall's middle, and on a two-tile wall the strips there covered the
          // whole platform, where the original shows it; #156. The front walls
          // in those columns stand deeper still, and stay over it)
          if (!ts.front) {
            float L, T, R, B;
            if (t.platform->anchoredBounds(sx, sy, in, L, T, R, B)) {
              const float step = view.getTileWidth();
              float deepest = -1e30f;
              for (const Edge &be : boundaryOf(*ex)) {
                TankSide bs;
                if (!tankSide(*ex, be, map, view, bs) || bs.front)
                  continue;
                float x0, y0, d0, x1, y1, d1;
                view.worldToScreenF(static_cast<float>(be.x), static_cast<float>(be.y), 0, x0, y0, d0);
                view.worldToScreenF(static_cast<float>(be.x + (be.alongX ? 1 : 0)),
                                    static_cast<float>(be.y + (be.alongX ? 0 : 1)), 0, x1, y1, d1);
                if (std::fabs(x1 - x0) < 0.01f)
                  continue;
                // (the deepest of it over the strips that reach under the
                // board, a tile either side: it runs straight, so at one end
                // of that stretch)
                const float lo = std::max(std::min(x0, x1), L - step), hi = std::min(std::max(x0, x1), R + step);
                for (float at : {lo, hi})
                  if (lo <= hi)
                    deepest = std::max(deepest, d0 + (d1 - d0) * (at - x0) / (x1 - x0));
              }
              if (deepest > -1e29f)
                plat.depth = std::max(plat.depth, deepest + 0.005f);
            }
          }
          // (on a front wall down by the ground: the ground in front hides
          // it, only what's over the ground shows - the handles' tips)
          if (ts.front && (top < std::max(ts.outsideA, ts.outsideB) + 1.0f || underTop(plat)))
            pushCut(plat);
          else
            out.push_back(plat);
          if(placed && this->collectPlatformStaff)this->collectPlatformStaff(ex->id,plat.depth+0.001f,out);
          // (over the ladder's picture. measured 2026-12-27, the Lab's Play
          // original: a show tank's and a tank's, to the pixel)
          if (!tinted && this->selectedTank == ex->id && this->selectArrow) {
            float ax = sx, ay = sy;
            Animation *arrow = this->selectArrow.over(t.ladder, ladderSide(view, ts), 0, {1, 1}, ax, ay);
            out.push_back({wallDepth + 0.101f, ax, ay, arrow, CompassDirection::N, SDL_Color{255, 255, 255, 255}, false});
          }
        }
        // (a back wall: with the tank's inside, the bulldozer's red one too)
        if (!ts.front && (!tinted || this->deleting))
          return;
        std::vector<TankPiece> pieces;
        this->tankPieces(e, p, *ex, view, ts.front, pieces);
        side = tankSide(view, ts);
        for (const TankPiece &tp : pieces) {
          // (its glass: with the tank's inside, under the water's face; not
          // lit or red with the rest - measured 12-27, the Lab's Play original)
          if (tp.glass || !(tp.ladder ? redPlatform : redWall))
            continue;
          // (one whose art doesn't reach over the ground outside: with the
          // inside only, hidden by the ground in front)
          if (!tinted && tp.height + 1.75f <= ts.outside)
            continue;
          float sx, sy, depth;
          view.worldToScreenF(mx, my, tp.height, sx, sy, depth);
          // (the wall from the floor up; then the water's tint over all of it,
          // then the ladder's rungs - in among the wall's pieces, the ones above
          // cut them into bands, moving as the water rose)
          float order = depth + (tp.ladder ? 0.03f : 0.0f) +
                        (tp.height - ex->floorHeight) * (tp.ladder ? 0.0001f : 0.001f);
          bool litLadder = tp.ladder && !tinted && this->hoverPlatform == ex->id;
          Drawable d{order, sx, sy, tp.art, tp.ladder ? ladderSide(view, ts) : side,
                     litLadder ? Animation::kPointedAt : tint, tinted || litLadder};
          d.seamless = !tinted;
          // (the bulldozer's red one too: a front wall cut at the ground
          // outside, or its pieces down to the floor hung under the tank as a
          // red column; a back wall is seen down to the floor, through the
          // water - cut there, a sunken glass tank's showed its top rail only)
          // (whole only when over the ground at both ends: on a slope, the higher
          // end's ground still hides part of it)
          if ((tp.height >= std::max(ts.outsideA, ts.outsideB) + 0.01f && !underTop(d)) || (tinted && !ts.front)) {
            out.push_back(d);
            continue;
          }
          pushCut(d);
        }
        return;
      }
    }

    // Worn: its damaged or broken art (fences, not gates)
    Animation *const *set = t.art[p.gate ? 1 : 0];
    if (!p.gate && !t.indestructible && p.life >= 0 && !tinted) {
      if (p.life <= 0.0f && t.broke[0])
        set = t.broke;
      else if (p.life <= t.decayedLife && t.det[0])
        set = t.det;
    }
    Animation *art = set[0];
    if (h0 != h1) {
      float s0x, s0y, s1x, s1y, d;
      view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), 0, s0x, s0y, d);
      view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), 0, s1x, s1y, d);
      bool startLeft = side == CompassDirection::NE || side == CompassDirection::NW;
      bool firstIsLeft = s0x < s1x;
      int hStart = (firstIsLeft == startLeft) ? h0 : h1;
      int hEnd = (firstIsLeft == startLeft) ? h1 : h0;
      Animation *slope = set[hEnd > hStart ? 1 : 2];
      if (slope)
        art = slope;
    }
    if (!art)
      return;
    float sx, sy, depth;
    view.worldToScreenF(mx, my, (h0 + h1) * 0.5f, sx, sy, depth);
    Drawable d{depth, sx, sy, art, side, tint, tinted};
    // (a gate: as far open as it is)
    if (p.gate) {
      // Sloped gate art may have a different number of frames. Preserve
      // opening progress, and hold the last frame instead of wrapping it.
      const int baseLast = t.art[1][0] ? std::max(0, t.art[1][0]->frameCount() - 1) : 0;
      const int last = std::max(0, art->frameCount() - 1);
      d.frame = baseLast ? std::clamp(static_cast<int>(p.open * last / baseLast), 0, last) : 0;
    } else if (art->frameCount() > 1) {
      // A fence whose art is an animation - the electrified fences' current,
      // the bars' warning beacons (fences/dzbar, dzchn: 12 frames of 83 ms) -
      // plays it on the piece's own clock (zoo.exe 0x434899: each piece's
      // animation moved on by the game time passed), so pieces put up at
      // different times blink out of step, and a drag's together
      const uint32_t ms = art->frameTimeMs() ? art->frameTimeMs() : 83;
      d.frame = static_cast<int>(static_cast<uint64_t>(p.animMs / ms) % art->frameCount());
    }
    if (placed && hasLights(t.key))
      this->lit.push_back({art, d.frame < 0 ? 0 : d.frame, side, sx, sy, depth, mx, my, (h0 + h1) * 0.5f, t.key});
    // In two halves, each sorted at its own middle: a building's strips
    // are a quarter tile wide, sorted the same way, so one standing against
    // the fence goes behind all of it (sorted as a whole at its middle,
    // every other strip of the wall came over the fence)
    float s0x, s0y, d0, s1x, s1y, d1;
    view.worldToScreenF(static_cast<float>(ax), static_cast<float>(ay), static_cast<float>(h0), s0x, s0y, d0);
    view.worldToScreenF(static_cast<float>(bx), static_cast<float>(by), static_cast<float>(h1), s1x, s1y, d1);
    if (s0x > s1x) {
      std::swap(s0x, s1x);
      std::swap(s0y, s1y);
      std::swap(d0, d1);
    }
    // (its line on the ground, for what stands against it: sideOfFences)
    d.lineAxis = ay == by ? 0 : 1;
    d.laid = placed;
    d.lineAt = static_cast<float>(ay == by ? ay : ax);
    d.lineFrom = static_cast<float>(ay == by ? std::min(ax, bx) : std::min(ay, by));
    {
      // (half a tile to either side of it: the one drawn first is behind)
      float lx = ay == by ? mx : mx - 0.5f, ly = ay == by ? my - 0.5f : my;
      float hx = ay == by ? mx : mx + 0.5f, hy = ay == by ? my + 0.5f : my;
      float a, b, dl, dh;
      view.worldToScreenF(lx, ly, (h0 + h1) * 0.5f, a, b, dl);
      view.worldToScreenF(hx, hy, (h0 + h1) * 0.5f, a, b, dh);
      d.lowBehind = dl < dh;
    }
    Drawable left = d, right = d;
    left.clip = right.clip = true;
    left.depth = (3 * d0 + d1) / 4;
    left.clipX0 = -1e9f;
    left.clipX1 = sx;
    left.sx0 = s0x;
    left.sx1 = sx;
    left.foot0 = s0y;
    left.foot1 = right.foot0 = (s0y + s1y) * 0.5f;
    right.foot1 = s1y;
    right.depth = (d0 + 3 * d1) / 4;
    right.clipX0 = sx;
    right.clipX1 = 1e9f;
    right.sx0 = sx;
    right.sx1 = s1x;
    out.push_back(left);
    out.push_back(right);
    // The selected gate (ui_main_4b2322's selection, the Exhibit List's
    // pick: #266, measured 2026-11-17): the selection arrow over it, a
    // small one (measured 2026-12-27)
    if (placed && p.gate && this->selectedGate >= 0 && this->selectArrow && this->exhibitOf(e) == this->selectedGate) {
      float arx = sx, ary = sy;
      Animation *arrow = this->selectArrow.over(art, side, d.frame, {1, 1}, arx, ary);
      out.push_back({std::max(d0, d1) + 0.101f, arx, ary, arrow, CompassDirection::N, SDL_Color{255, 255, 255, 255},
                     false});
    }
  };

  // Each tank's inside: its back walls from the floor up (glazed), the
  // diver's ladder down into it, then the water over them, see-through:
  // the surface at the water's height, its sides behind the front glass.
  // Sorted at the back of the tank.
  struct Sprite {
    float depth, sx, sy;
    Animation *art;
    CompassDirection side;
    SDL_Color tint;
    bool tinted;
    int frame = -1;
    bool quad = false;    // (laid over its tile's diamond: q, top left right bottom)
    SDL_FPoint q[4] = {};
    // (a ripple's start: its frame follows the clock, a kept tank's too)
    long long ripple = -1;
  };
  // Its edges (for the waterline and the outline at the ground)
  struct Rim {
    float ax, ay, bx, by;
    bool front;
    int outside;
    int outsideA, outsideB; // (the ground at (ax, ay) and at (bx, by))
  };
  // ours: the tank's sprites are shared by its strips, each strip keeping
  // the ones that reach into it by index; each sprite's box is asked once
  // (copied into every strip, and every box asked again in each, two big
  // tanks spent 10 ms a frame here). The same sprites drawn, in the same order.
  struct Shared {
    std::vector<Sprite> back, water, frontLow;
    // (its waves, made each frame, and the ones that reach into each strip -
    // the strips' screen columns)
    std::vector<Sprite> waves;
    std::vector<std::vector<uint32_t>> wavePicks;
    std::vector<std::pair<float, float>> stripX;
  };
  // ours: each tank's inside - its sprites, strips and the ground over its
  // pit - kept from the frame it was made, with everything it was made from
  // (the view, the map, the fences, the tanks); made again only when one of
  // those has changed. A still view made it all again every frame: most of
  // the fences' time. Its ripples' frames move on the clock; its waves - they
  // come and go every few hundred ms, more often at speed - are made each
  // frame; its GPU layer (a frame's) is a new one each frame, as before
  struct Kept {
    std::vector<uint8_t> key;
    std::vector<Drawable> parts;
    std::shared_ptr<Shared> shared;
    std::vector<std::pair<uint32_t, unsigned>> ripples;
    std::shared_ptr<std::shared_ptr<GpuTankLayer>> gpu;
    bool onGpu = false;
    std::vector<GroundTop> tops; // (frontTops: the higher ground's in front of it)
  };
  using KeptMap = std::map<int, Kept>;
  if (!this->keptTanks)
    this->keptTanks = std::make_shared<KeptMap>();
  KeptMap &kept = *std::static_pointer_cast<KeptMap>(this->keptTanks);
  // (what every tank's is made from: the view, exactly - where three points
  // and a height land, which fixes the whole projection - the map, every
  // fence piece and every tank)
  std::vector<uint8_t> common;
  {
    auto put = [&common](const auto &v) {
      const uint8_t *b = reinterpret_cast<const uint8_t *>(&v);
      common.insert(common.end(), b, b + sizeof v);
    };
    static const float points[4][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (const auto &pt : points) {
      float sx, sy, d;
      view.worldToScreenF(pt[0], pt[1], pt[2], sx, sy, d);
      put(sx), put(sy), put(d);
    }
    put(view.getTileWidth()), put(view.getTileHeight()), put(&map), put(map.getGeneration());
    put(map.getWidth()), put(map.getHeight()), put(composeTanksOnGpu), put(reuseFenceWork), put(this->hoverPlatform);
    put(this->redPart);
    for (const Edge &e : this->redEdges)
      put(e.alongX), put(e.x), put(e.y);
    // (zoomed in, the art's upscaled set: the sprites' boxes asked of it)
    put(RenderSettings::worldZoomedIn);
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](const auto &v) {
      const uint8_t *b = reinterpret_cast<const uint8_t *>(&v);
      for (size_t i = 0; i < sizeof v; i++)
        h = (h ^ b[i]) * 1099511628211ull;
    };
    for (const auto &[e, p] : this->edges) {
      mix(e.alongX), mix(e.x), mix(e.y), mix(p.type), mix(p.gate), mix(p.facing), mix(p.ownerX), mix(p.ownerY);
      mix(p.order), mix(p.drag), mix(p.tank), mix(p.tank2), mix(p.open);
    }
    for (const Exhibit &other : this->exhibitList) {
      mix(other.id), mix(other.tank), mix(other.show), mix(other.tiles.size());
      if (!other.tank)
        continue;
      mix(other.filling), mix(other.water), mix(other.wallSub), mix(other.floorHeight), mix(other.groundHeight);
      for (auto t : other.tiles)
        mix(t);
    }
    put(h);
  }
  std::set<int> seen;
  for (const Exhibit &ex : this->exhibitList) {
    if (!ex.tank)
      continue;
    std::string set = (ex.salt ? "salt" : "fresh") + scumSuffix(ex.purity);
    Animation *surfaceArt = this->waterPart(set, "top");
    if (!surfaceArt)
      continue; // (drawn plain in drawWater)
    // (this tank's own: its water and its waves on top of the rest)
    std::vector<uint8_t> key = common;
    {
      auto put = [&key](const auto &v) {
        const uint8_t *b = reinterpret_cast<const uint8_t *>(&v);
        key.insert(key.end(), b, b + sizeof v);
      };
      put(ex.id), put(ex.level), put(ex.salt), put(ex.purity >= 60), put(set.size());
      key.insert(key.end(), set.begin(), set.end());
    }
    // Waves: salt twaterwv (waterwv1, 125 ms a frame), fresh frshwav (83 ms),
    // on the surface while the water's clean. Made each frame, the tank kept
    // or not, and drawn in among the water's sprites by depth - as when they
    // were sorted with them (they came after the tiles', so the water's
    // first at the same depth)
    const float waveLevel = ex.level > -1e8f ? ex.level
                                             : ex.floorHeight + ex.water * (ex.wallTop() - kWaterOffset - ex.floorHeight);
    auto makeWaves = [&](Shared &into) {
      into.waves.clear();
      into.wavePicks.assign(into.stripX.size(), {});
      if (!(ex.water > 0 && waveLevel > ex.floorHeight + 0.01f) || ex.purity < 60)
        return;
      Animation *wv = this->objectArt(ex.salt ? "objects/waterwv1/idle/idle" : "objects/frshwav/idle/idle");
      if (!wv)
        return;
      for (const Exhibit::Wave &w : ex.waves) {
        int frames = std::max(1, wv->frameCount());
        int frame = static_cast<int>(w.age / (ex.salt ? 125.0f : 83.0f));
        if (frame >= frames)
          continue; // (played once)
        float wx, wy, wd;
        view.worldToScreenF(w.x + 0.5f, w.y + 0.5f, waveLevel, wx, wy, wd);
        static const CompassDirection four[4] = {CompassDirection::NE, CompassDirection::SE, CompassDirection::SW,
                                                 CompassDirection::NW};
        Sprite sp{wd + 0.3f, wx, wy, wv, four[(w.facing / 2) % 4], SDL_Color{255, 255, 255, 255}, false};
        sp.frame = frame;
        into.waves.push_back(sp);
      }
      std::stable_sort(into.waves.begin(), into.waves.end(),
                       [](const Sprite &p, const Sprite &q) { return p.depth < q.depth; });
      // (each strip draws the ones that reach into it, as the water's)
      for (uint32_t i = 0; i < into.waves.size(); i++) {
        const Sprite &s = into.waves[i];
        float l, t, rr, b;
        if (!s.art->anchoredBounds(s.sx, s.sy, s.side, l, t, rr, b)) {
          l = s.sx - 64;
          rr = s.sx + 64;
        }
        for (size_t k = 0; k < into.stripX.size(); k++)
          if (rr > into.stripX[k].first - 2.0f && l < into.stripX[k].second + 2.0f)
            into.wavePicks[k].push_back(i);
      }
    };
    seen.insert(ex.id);
    if (auto found = kept.find(ex.id); reuseFenceWork && found != kept.end() && found->second.key == key) {
      Kept &k = found->second;
      for (auto [i, h] : k.ripples)
        k.shared->water[i].frame = static_cast<int>((this->rippleClock + static_cast<float>(h % 2000)) / 83.0f) % 19;
      makeWaves(*k.shared);
      if (k.onGpu)
        *k.gpu = std::make_shared<GpuTankLayer>();
      out.insert(out.end(), k.parts.begin(), k.parts.end());
      frontTops[ex.id] = &k.tops;
      continue;
    }
    kept.erase(ex.id);
    std::vector<Sprite> back, water, frontLow;
    std::vector<Rim> rims;
    float backDepth = 1e30f;
    for (const auto &kv : this->edges) {
      const Piece &p = kv.second;
      if (p.tank != ex.id && p.tank2 != ex.id)
        continue;
      // (a wall shared with the tank next door: drawn once, with the tank
      // it's the back wall of)
      if (this->drawnWith(kv.first, p, map, view) != ex.id)
        continue;
      const FenceType &t = this->typeList[p.type];
      TankSide ts;
      if (!t.tankArt[1][0] || !tankSide(ex, kv.first, map, view, ts))
        continue;
      const Edge &e = kv.first;
      float mx = e.alongX ? e.x + 0.5f : static_cast<float>(e.x);
      float my = e.alongX ? static_cast<float>(e.y) : e.y + 0.5f;
      float sx, sy, depth;
      view.worldToScreenF(mx, my, static_cast<float>(ex.floorHeight), sx, sy, depth);
      backDepth = std::min(backDepth, depth);
      rims.push_back({static_cast<float>(e.x), static_cast<float>(e.y),
                      e.alongX ? e.x + 1.0f : static_cast<float>(e.x),
                      e.alongX ? static_cast<float>(e.y) : e.y + 1.0f, ts.front, ts.outside, ts.outsideA, ts.outsideB});
      CompassDirection side = tankSide(view, ts);
      std::vector<TankPiece> pieces;
      this->tankPieces(e, p, ex, view, ts.front, pieces);
      const bool red = std::find(this->redEdges.begin(), this->redEdges.end(), e) != this->redEdges.end();
      // (at the back corner the right-hand wall's post is over the left-hand
      // one's: a tile's left back wall is drawn first, 0x4cdbf7, then its
      // right one, 0x4d0155 - over all of the left one's rows, 0.001 each)
      float insideX, insideY, insideDepth;
      view.worldToScreenF(ts.ix + 0.5f, ts.iy + 0.5f, static_cast<float>(ex.floorHeight), insideX, insideY, insideDepth);
      const float rightWall = !ts.front && sx > insideX ? 0.021f : 0.0f;
      // A shared portal belongs to the same tank pass as its wall. Drawing
      // it as an outside sprite put it over every swimming animal.
      if(!ts.front)if(const FenceType *portal=portalType(e)) {
        float px,py,pd;
        view.worldToScreenF(mx,my,ex.wallTop()-2.0f,px,py,pd);
        Sprite gate{depth+rightWall+0.04f,px,py,portal->portal,side,SDL_Color{255,255,255,255},false};
        gate.frame=std::clamp(static_cast<int>(p.open),0,std::max(0,portal->portal->frameCount()-1));
        back.push_back(gate);
      }
      for (const TankPiece &tp : pieces) {
        // (a front wall: drawn with everything else, cut at the ground; what's
        // under the ground isn't drawn at all, as the original - drawn here
        // under the ground in front, its top showed through a glass wall as
        // a band of concrete)
        // (but its glass: over the ripples and what swims there, under the
        // water's face - measured, 12-26: the ripples greyed by it in the
        // original, the face, the posts and the rail not)
        if (ts.front && (!tp.glass || tp.height + 1.75f <= ts.outside))
          continue;
        float rx, ry, rd;
        view.worldToScreenF(mx, my, tp.height, rx, ry, rd);
        if (ts.front) {
          float cx, cy, cd;
          view.worldToScreenF(ts.ix + 0.5f, ts.iy + 0.5f, tp.height, cx, cy, cd);
          frontLow.push_back({cd + 0.2f, rx, ry, tp.art, CompassDirection::N, SDL_Color{255, 255, 255, kTankAlpha}, true});
          continue;
        }
        // (its glass, then the wall from the floor up over it - zoo.exe
          // 0x4cdbf7 keeps the wall for after its glass 0x4cdd14 - then the
          // ladder's rungs - in among the wall's pieces, the ones above cut
          // them into bands, moving as the water rose)
          float order = depth + (tp.glass ? -0.01f : rightWall + (tp.ladder ? 0.03f : 0.0f)) +
                        (tp.height - ex.floorHeight) * ((tp.glass || tp.ladder) ? 0.0001f : 0.001f);
        const bool redPiece = red && this->redPart != (tp.ladder ? RedPart::Wall : RedPart::Platform);
        Sprite sp = tp.glass ? Sprite{order, rx, ry, tp.art, CompassDirection::N,
                                      SDL_Color{255, 255, 255, kTankAlpha}, true}
                             : Sprite{order, rx, ry, tp.art, tp.ladder ? ladderSide(view, ts) : side,
                                      redPiece ? Animation::kRefused : Animation::kPointedAt,
                                      redPiece || (tp.ladder && this->hoverPlatform == ex.id)};
        back.push_back(sp);
      }
      // A wall two tanks share: the original keeps a wall for each of them
      // there and draws both, so where they stand at different heights the
      // other's shows too - its rails at its own top and floor, its posts
      // up to them, its glass over this one's. measured 2026-12-27, the
      // Lab's Play original: a show tank beside a taller tank; ours drew the
      // front one's wall alone
      const Exhibit *other = p.tank2 < 0 || ts.front ? nullptr : this->exhibit(p.tank == ex.id ? p.tank2 : p.tank);
      TankSide os;
      if (other && other->tank && (other->wallTop() != ex.wallTop() || other->floorHeight != ex.floorHeight) &&
          tankSide(*other, e, map, view, os)) {
        pieces.clear();
        this->tankPieces(e, p, *other, view, os.front, pieces);
        for (const TankPiece &tp : pieces) {
          if (tp.ladder || (tp.glass && tp.height < ex.wallTop() - 0.99f))
            continue;
          float rx, ry, rd;
          view.worldToScreenF(mx, my, tp.height, rx, ry, rd);
          // (behind this tank's own: its posts' caps show in front)
          const float order = depth - (tp.glass ? 0.04f : 0.03f) + (tp.height - other->floorHeight) * 0.0005f;
          back.push_back(tp.glass ? Sprite{order, rx, ry, tp.art, CompassDirection::N,
                                           SDL_Color{255, 255, 255, kTankAlpha}, true}
                                  : Sprite{order, rx, ry, tp.art, tankSide(view, os), Animation::kRefused,
                                           red && this->redPart != RedPart::Platform});
        }
      }
    }
    if (backDepth > 1e29f)
      continue;
    std::stable_sort(back.begin(), back.end(),
                     [](const Sprite &p, const Sprite &q) { return p.depth < q.depth; });
    // The water: up to a unit under the walls' top (tanks.cfg waterOffset
    // -1), as it's shown rising
    float level = ex.level > -1e8f ? ex.level
                                   : ex.floorHeight + ex.water * (ex.wallTop() - kWaterOffset - ex.floorHeight);
    if (ex.water > 0 && level > ex.floorHeight + 0.01f) {
      const bool scum = !scumSuffix(ex.purity).empty();
      // (ours: each part's art and its three scum ones looked up once for the
      // tank, not by name for every tile every frame - the same art)
      struct Parts {
        Animation *plain = nullptr, *scummed[4] = {};
      };
      auto parts = [&](const char *part, const char *scumPart) {
        Parts ps;
        ps.plain = this->waterPart(set, part);
        if (scum)
          for (int n = 1; n < 4; n++)
            ps.scummed[n] = this->waterPart(set, scumPart + std::to_string(n));
        return ps;
      };
      const Parts tops = parts("top", "tscum"), fronts = parts("front", "fscum"), rights = parts("right", "rscum");
      auto variant = [&](const Parts &ps, int x, int y) {
        if (!scum)
          return ps.plain;
        unsigned h = static_cast<unsigned>(x * 73856093) ^ static_cast<unsigned>(y * 19349663);
        int n = h % 4;
        Animation *a = n == 0 ? nullptr : ps.scummed[n];
        return a ? a : ps.plain;
      };
      Animation *const ripple = ex.purity >= 60 ? this->objectArt("objects/edgrip/idle/idle") : nullptr;
      const SDL_Color see{255, 255, 255, kTankAlpha};
      for (auto [x, y] : ex.tiles) {
        float cx, cy, cd;
        view.worldToScreenF(x + 0.5f, y + 0.5f, level, cx, cy, cd);
        // Its sides on the front edges, from a unit under the ground there
        const int dd[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto &o : dd) {
          if (ex.tiles.count({x + o[0], y + o[1]}))
            continue;
          CompassDirection side = view.screenSide(static_cast<float>(o[0]), static_cast<float>(o[1]));
          bool left = side == CompassDirection::SW, right = side == CompassDirection::SE;
          if (!left && !right)
            continue;
          Animation *face = variant(left ? fronts : rights, x, y);
          if (!face)
            continue;
          Edge e = o[0] ? Edge{false, x + (o[0] > 0 ? 1 : 0), y} : Edge{true, x, y + (o[1] > 0 ? 1 : 0)};
          // A unit a piece, anchored at its foot, from the water's height
          // down (stacked from the floor up, the top one overlapped the one
          // under it, see-through twice: a dark band; two units apart they
          // left gaps of sand); what the ground hides is drawn over again
          float mx = x + 0.5f + o[0] * 0.5f, my = y + 0.5f + o[1] * 0.5f;
          // (over the front wall's glass, with it: frontLow. A piece wholly
          // under the ground outside is hidden by it)
          TankSide fs;
          const float ground = tankSide(ex, e, map, view, fs) ? static_cast<float>(fs.outside) : -1e9f;
          for (float h = level - 1.0f; h > ex.floorHeight - 1.0f + 0.01f && h + 1.75f > ground; h -= 1.0f) {
            float sx, sy, dep;
            view.worldToScreenF(mx, my, h, sx, sy, dep);
            frontLow.push_back({cd + 0.25f, sx, sy, face, CompassDirection::N, see, true});
          }
        }
        if (Animation *surface = variant(tops, x, y)) {
          Sprite sp{cd, cx, cy, surface, CompassDirection::N, see, true};
          sp.quad = true;
          const float wx[4] = {0, 1, 1, 0}, wy[4] = {0, 0, 1, 1};
          SDL_FPoint c[4];
          for (int k = 0; k < 4; k++) {
            float d;
            view.worldToScreenF(x + wx[k], y + wy[k], level, c[k].x, c[k].y, d);
          }
          // (in screen order: top, right, bottom, left)
          int top = 0;
          for (int k = 1; k < 4; k++)
            if (c[k].y < c[top].y)
              top = k;
          for (int k = 0; k < 4; k++)
            sp.q[k] = c[(top + k) % 4];
          // (clockwise on screen from the top: if not, swap right and left)
          if (sp.q[1].x < sp.q[3].x)
            std::swap(sp.q[1], sp.q[3]);
          water.push_back(sp);
        }
        // The ripple along each wall on the surface (tankripl: edgrip, 19
        // frames of 83 ms, each started 0-2 s in; clean water only)
        if (ex.purity >= 60)
          if (Animation *rip = ripple)
            for (auto &o : dd) {
              if (ex.tiles.count({x + o[0], y + o[1]}))
                continue;
              float ex2, ey2, ed;
              view.worldToScreenF(x + 0.5f + o[0] * 0.5f, y + 0.5f + o[1] * 0.5f, level, ex2, ey2, ed);
              unsigned h = static_cast<unsigned>(x * 92821 + y * 68917 + (o[0] + 2) * 131 + (o[1] + 2) * 17);
              int frame = static_cast<int>((this->rippleClock + static_cast<float>(h % 2000)) / 83.0f) % 19;
              Sprite sp{cd + 0.3f, ex2, ey2, rip, view.screenSide(static_cast<float>(o[0]), static_cast<float>(o[1])),
                        SDL_Color{255, 255, 255, 255}, false};
              sp.frame = frame;
              sp.ripple = h;
              water.push_back(sp);
            }
      }
      // (its waves: made each frame, makeWaves)
      std::stable_sort(water.begin(), water.end(),
                       [](const Sprite &p, const Sprite &q) { return p.depth < q.depth; });
    }
    // The ground in front of the tank (as far as the pit's depth reaches
    // down the screen), drawn again over the pit: it hides the walls, the
    // ladder and the water below its rim
    // (in front: below one of the tank's tiles in its screen column or the
    // next - not merely nearer than its back corner, which took in the
    // ground behind its back walls on a big tank and drew it over them)
    std::set<std::pair<int, int>> cover;
    {
      struct Spot {
        float sx, d;
      };
      std::vector<Spot> spots;
      for (auto [x, y] : ex.tiles) {
        float sx, sy, d;
        view.worldToScreenF(x + 0.5f, y + 0.5f, 0, sx, sy, d);
        spots.push_back({sx, d});
      }
      // (a little wider than a tile's half: the corner posts at the tank's
      // sides reach past its last column)
      const float column = view.getTileWidth() * 0.75f + 1.0f;
      const int reach = std::max(1, ex.groundHeight - ex.floorHeight) + 1;
      if(reuseFenceWork) {
        // ours: ask each neighbouring tile once, rather than once for every
        // overlapping tank neighbourhood. In a screen column only the minimum
        // tank depth matters to the original "any nearer tile" test.
        std::map<float,float> nearest;
        for(const auto &s:spots) {
          auto [at,inserted]=nearest.emplace(s.sx,s.d);
          if(!inserted)at->second=std::min(at->second,s.d);
        }
        const int width=map.getWidth(),height=map.getHeight();
        std::vector<uint8_t> candidates(size_t(width)*height,0);
        int x0=width,y0=height,x1=-1,y1=-1;
        for(auto [x,y]:ex.tiles) {
          const int left=std::max(0,x-reach),right=std::min(width-1,x+reach);
          const int top=std::max(0,y-reach),bottom=std::min(height-1,y+reach);
          x0=std::min(x0,left);x1=std::max(x1,right);y0=std::min(y0,top);y1=std::max(y1,bottom);
          for(int yy=top;yy<=bottom;++yy)for(int xx=left;xx<=right;++xx)candidates[size_t(yy)*width+xx]=1;
        }
        for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x) {
          if(!candidates[size_t(y)*width+x] || ex.tiles.count({x,y}))continue;
          float sx,sy,d;view.worldToScreenF(x+.5f,y+.5f,0,sx,sy,d);
          bool nearer=false;
          for(auto at=nearest.lower_bound(sx-column);at!=nearest.end() && at->first<=sx+column;++at)
            if(std::fabs(at->first-sx)<=column && d>at->second){nearer=true;break;}
          // (whose tile it is asked only of the ones in front: the same
          // tiles, a fraction of the exhibit lookups each frame)
          if(!nearer)continue;
          const Exhibit *neighbour=this->exhibit(this->exhibitAt(x,y));
          if(neighbour && neighbour->tank)continue;
          cover.insert({x,y});
        }
      } else for (auto [x, y] : ex.tiles)
        for (int dy = -reach; dy <= reach; dy++)
          for (int dx = -reach; dx <= reach; dx++) {
            int nx = x + dx, ny = y + dy;
            if (ex.tiles.count({nx, ny}) || cover.count({nx, ny}) || !map.getTile(nx, ny))
              continue;
            // A neighbouring tank owns its floor and water. Repainting its
            // ground here cuts an opaque strip through that tank's composite.
            const Exhibit *neighbour=this->exhibit(this->exhibitAt(nx,ny));
            if(neighbour && neighbour->tank)continue;
            float sx, sy, d;
            view.worldToScreenF(nx + 0.5f, ny + 0.5f, 0, sx, sy, d);
            for (const Spot &s : spots)
              if (std::fabs(s.sx - sx) <= column && d > s.d) {
                cover.insert({nx, ny});
                break;
              }
          }
    }

    // (and higher ground further off: a tile standing above the ground the
    // tank was sunk from reaches up the screen over it from further away -
    // measured: the raised rim of a pit two or three tiles in front hid the
    // tank's corner in the original (Excavation map, Lab Play original), where
    // ours drew the water and glass over it)
    {
      int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
      for (auto [x, y] : ex.tiles)
        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
      constexpr int kFarthest = 16; // ours: how far off to look
      auto highest = [&map](int x, int y) {
        const MapTile *t = map.getTile(x, y);
        return t ? std::max({t->cornerHeight[0], t->cornerHeight[1], t->cornerHeight[2], t->cornerHeight[3]}) : INT_MIN;
      };
      int hiAround = ex.groundHeight;
      for (int y = y0 - kFarthest; y <= y1 + kFarthest; y++)
        for (int x = x0 - kFarthest; x <= x1 + kFarthest; x++)
          hiAround = std::max(hiAround, highest(x, y));
      const int farReach = std::min(kFarthest, hiAround - ex.floorHeight + 1);
      std::vector<std::pair<float, float>> at; // (each tank tile's screen column and depth)
      std::vector<SDL_FPoint> floorAt;         // (and its floor's corners: the tank drawn down to them)
      for (auto [x, y] : ex.tiles) {
        float sx, sy, d;
        view.worldToScreenF(x + 0.5f, y + 0.5f, 0, sx, sy, d);
        at.push_back({sx, d});
        for (int k = 0; k < 4; k++) {
          SDL_FPoint p;
          view.worldToScreenF(float(x + (k == 1 || k == 2)), float(y + (k >= 2)), float(ex.floorHeight), p.x, p.y, d);
          floorAt.push_back(p);
        }
      }
      // (a raised tile reaches its own half a tile to each side over the tank's
      // columns, as well as the posts' reach past them: the near ground's
      // column test missed one by a tank's side, its post cap over it)
      const float column = view.getTileWidth() * 1.25f + 1.0f;
      for (int y = y0 - farReach; y <= y1 + farReach; y++)
        for (int x = x0 - farReach; x <= x1 + farReach; x++) {
          const int hi = highest(x, y);
          const int off = std::max({x0 - x, x - x1, y0 - y, y - y1});
          if (hi <= ex.groundHeight || off > hi - ex.floorHeight + 1 || ex.tiles.count({x, y}) || cover.count({x, y}))
            continue;
          float sx, sy, d;
          view.worldToScreenF(x + 0.5f, y + 0.5f, 0, sx, sy, d);
          bool nearer = false;
          for (const auto &[tx, td] : at)
            if (std::fabs(tx - sx) <= column && d > td) {
              nearer = true;
              break;
            }
          if (!nearer)
            continue;
          // (and only one whose top stands up over the tank's lowest point in
          // its columns: ground further off doesn't reach it on the screen)
          float top = 1e9f, l = 1e9f, r = -1e9f;
          if (const MapTile *t = map.getTile(x, y))
            for (int k = 0; k < 4; k++) {
              float px, py, pd;
              view.worldToScreenF(float(x + (k == 1 || k == 2)), float(y + (k >= 2)), float(t->cornerHeight[k]), px, py, pd);
              top = std::min(top, py), l = std::min(l, px), r = std::max(r, px);
            }
          const float reachX = view.getTileWidth() * 0.5f;
          float bottom = -1e9f;
          for (const SDL_FPoint &p : floorAt)
            if (p.x >= l - reachX && p.x <= r + reachX)
              bottom = std::max(bottom, p.y);
          if (top >= bottom)
            continue;
          const Exhibit *neighbour = this->exhibit(this->exhibitAt(x, y));
          if (neighbour && neighbour->tank)
            continue;
          cover.insert({x, y});
        }
      // (that ground is drawn again over the tank, after the rest of the
      // ground: so is whatever ground stands in front of it and reaches over
      // it on the screen, or a redrawn rim's cliff faces showed over the ground
      // in front of them - the order the ground was drawn in, kept. Only by
      // higher ground: on level ground nothing in front reaches over)
      if (hiAround > ex.groundHeight) {
        static const int ox[4] = {0, 1, 1, 0}, oy[4] = {0, 0, 1, 1}; // (WorldMap's TileCorner order)
        static const int nx[4] = {0, 1, 0, -1}, ny[4] = {-1, 0, 1, 0}; // (the tile beyond each edge, corner k to k + 1)
        struct Shot {
          float sx = 0, d = 0, l = 0, r = 0;
          SDL_FPoint top[4];
          std::vector<std::pair<SDL_FPoint, SDL_FPoint>> low; // (its front edges, down its cliff faces)
          bool made = false;
        };
        std::map<std::pair<int, int>, Shot> shots;
        auto depthAt = [&](int x, int y, float &sx) {
          float sy, d;
          view.worldToScreenF(x + 0.5f, y + 0.5f, 0, sx, sy, d);
          return d;
        };
        auto shot = [&](int x, int y) -> const Shot & {
          Shot &s = shots[{x, y}];
          if (s.made)
            return s;
          s.made = true;
          s.d = depthAt(x, y, s.sx);
          const MapTile *t = map.getTile(x, y);
          int h[4] = {0, 0, 0, 0};
          for (int k = 0; k < 4; k++) {
            h[k] = t ? t->cornerHeight[k] : 0;
            float d;
            view.worldToScreenF(float(x + ox[k]), float(y + oy[k]), float(h[k]), s.top[k].x, s.top[k].y, d);
          }
          s.l = std::min({s.top[0].x, s.top[1].x, s.top[2].x, s.top[3].x});
          s.r = std::max({s.top[0].x, s.top[1].x, s.top[2].x, s.top[3].x});
          for (int k = 0; k < 4; k++) {
            const int qx = x + nx[k], qy = y + ny[k];
            float qsx;
            if (depthAt(qx, qy, qsx) <= s.d)
              continue; // (a back edge)
            const MapTile *n = map.getTile(qx, qy);
            SDL_FPoint e[2];
            for (int j = 0; j < 2; j++) {
              const int c = (k + j) % 4, vx = x + ox[c], vy = y + oy[c];
              int down = h[c];
              if (n) // (down to the tile in front's corner there: the cliff face)
                for (int m = 0; m < 4; m++)
                  if (qx + ox[m] == vx && qy + oy[m] == vy)
                    down = std::min(down, n->cornerHeight[m]);
              float d;
              view.worldToScreenF(float(vx), float(vy), float(down), e[j].x, e[j].y, d);
            }
            s.low.push_back({e[0], e[1]});
          }
          return s;
        };
        auto lowerAt = [](const Shot &s, float px) {
          float y = -1e9f;
          for (const auto &[a, b] : s.low)
            if (px >= std::min(a.x, b.x) && px <= std::max(a.x, b.x))
              y = std::max(y, std::fabs(b.x - a.x) < 0.01f ? std::max(a.y, b.y) : a.y + (b.y - a.y) * (px - a.x) / (b.x - a.x));
          return y;
        };
        auto upperAt = [](const Shot &s, float px) {
          float y = 1e9f;
          for (int k = 0; k < 4; k++) {
            const SDL_FPoint &a = s.top[k], &b = s.top[(k + 1) % 4];
            if (px >= std::min(a.x, b.x) && px <= std::max(a.x, b.x))
              y = std::min(y, std::fabs(b.x - a.x) < 0.01f ? std::min(a.y, b.y) : a.y + (b.y - a.y) * (px - a.x) / (b.x - a.x));
          }
          return y;
        };
        // (the tiles round the tank by their screen columns, half a tile wide)
        const float half = view.getTileWidth() * 0.5f;
        std::map<int, std::vector<std::pair<int, int>>> columns;
        for (int y = y0 - farReach; y <= y1 + farReach; y++)
          for (int x = x0 - farReach; x <= x1 + farReach; x++)
            if (map.getTile(x, y) && !ex.tiles.count({x, y})) {
              float sx;
              depthAt(x, y, sx);
              columns[static_cast<int>(std::floor(sx / half))].push_back({x, y});
            }
        std::vector<std::pair<int, int>> todo(cover.begin(), cover.end());
        while (!todo.empty()) {
          const auto [tx, ty] = todo.back();
          todo.pop_back();
          const Shot &behind = shot(tx, ty);
          for (int c = static_cast<int>(std::floor(behind.l / half)) - 2; c <= static_cast<int>(std::floor(behind.r / half)) + 2; c++) {
            auto found = columns.find(c);
            if (found == columns.end())
              continue;
            for (auto [fx, fy] : found->second) {
              if (cover.count({fx, fy}))
                continue;
              const Shot &front = shot(fx, fy);
              const float l = std::max(behind.l, front.l) + 0.5f, r = std::min(behind.r, front.r) - 0.5f;
              if (front.d <= behind.d || l >= r)
                continue;
              bool over = false;
              for (int k = 0; k <= 4 && !over; k++) {
                const float px = l + (r - l) * k / 4.0f;
                over = upperAt(front, px) < lowerAt(behind, px) - 0.5f;
              }
              if (!over)
                continue;
              const Exhibit *neighbour = this->exhibit(this->exhibitAt(fx, fy));
              if (neighbour && neighbour->tank)
                continue;
              cover.insert({fx, fy});
              todo.push_back({fx, fy});
            }
          }
        }
      }
    }
    // (of that ground, the tiles standing higher than the ground the tank was
    // sunk from: their tops, frontTops)
    std::vector<GroundTop> tops;
    for (auto [cx, cy] : cover) {
      const MapTile *t = map.getTile(cx, cy);
      if (!t || std::max({t->cornerHeight[0], t->cornerHeight[1], t->cornerHeight[2], t->cornerHeight[3]}) <= ex.groundHeight)
        continue;
      static const float ox[4] = {0, 1, 1, 0}, oy[4] = {0, 0, 1, 1}; // (WorldMap's TileCorner order)
      GroundTop q;
      for (int k = 0; k < 4; k++) {
        float d;
        view.worldToScreenF(cx + ox[k], cy + oy[k], static_cast<float>(t->cornerHeight[k]), q[k].x, q[k].y, d);
      }
      tops.push_back(q);
    }
    Drawable inside{backDepth - 0.01f, 0, 0, nullptr, CompassDirection::N, SDL_Color{255, 255, 255, 255}, false};
    std::stable_sort(frontLow.begin(), frontLow.end(),
                     [](const Sprite &p, const Sprite &q) { return p.depth < q.depth; });
    // In vertical strips across the screen, each sorted at the tank's back
    // wall in that column (as one piece at its back corner, a tank beside
    // it came wrongly in front of or behind its walls); each strip draws
    // only what reaches into it
    struct Strip {
      float x0, x1, depth;
      float y1 = 1e9f; // (nothing under this row)
    };
    std::vector<Strip> strips;
    {
      float minX = 1e30f, maxX = -1e30f, minY = 0, maxY = 0, minD = 0, maxD = 0;
      for (const Rim &m : rims)
        for (int k = 0; k < 2; k++) {
          float sx, sy, d;
          view.worldToScreenF(k ? m.bx : m.ax, k ? m.by : m.ay, static_cast<float>(ex.groundHeight), sx, sy, d);
          if (sx < minX) {
            minX = sx;
            minY = sy;
            minD = d;
          }
          if (sx > maxX) {
            maxX = sx;
            maxY = sy;
            maxD = d;
          }
        }
      // (a tile wide: narrower, every sprite drawn in more of them - a
      // frame took twice as long with four big tanks)
      const float step = view.getTileWidth();
      // measured: the original draws a building standing behind a tank's
      // back wall (a DRT base along it) behind the glass and water all the
      // way along. A strip sorts at its back wall's deepest point (one of
      // its ends: the wall runs deeper toward the side corners), not its
      // middle: a building's narrower strips behind the wall's deeper half
      // came after the tank's and were drawn over its glass and water. The
      // front walls stand at least that deep in the same columns, so what's
      // in front of the tank still draws over it.
      auto backAt = [&](float at) {
        float depth = 1e30f;
        for (const Rim &m : rims) {
          if (m.front)
            continue;
          float ax, ay, da, bx, by, db;
          view.worldToScreenF(m.ax, m.ay, 0, ax, ay, da);
          view.worldToScreenF(m.bx, m.by, 0, bx, by, db);
          if (at < std::min(ax, bx) - 0.5f || at > std::max(ax, bx) + 0.5f || std::fabs(bx - ax) < 0.01f)
            continue;
          depth = std::min(depth, da + (db - da) * (at - ax) / (bx - ax));
        }
        return depth;
      };
      for (float x = minX; x < maxX - 0.5f; x += step) {
        float depth = -1e30f;
        for (float at : {x, std::min(x + step * 0.5f, maxX), std::min(x + step, maxX)}) {
          const float d = backAt(at);
          if (d < 1e29f)
            depth = std::max(depth, d);
        }
        if (depth < -1e29f)
          depth = backDepth;
        strips.push_back({x, std::min(x + step, maxX), depth - 0.01f});
      }
      // (past its side corners, only what's over the ground there: its
      // corner posts above it - under it they're hidden, the tank not seen
      // through the ground; reaching out under it, specks of the posts
      // showed in the grass beside a sunk tank)
      if (!strips.empty()) {
        strips.insert(strips.begin(), {-1e9f, minX, minD - 0.01f, minY});
        strips.push_back({maxX, 1e9f, maxD - 0.01f, maxY});
      }
    }
    auto bounds = [](const Sprite &s, float &l, float &rr) {
      float t, b;
      if (!s.art->anchoredBounds(s.sx, s.sy, s.side, l, t, rr, b)) {
        l = s.sx - 64;
        rr = s.sx + 64;
      }
    };
    struct Picks {
      std::vector<uint32_t> back, water, frontLow;
    };
    // (a strip's picks and the ground it covers, held once: the strip is
    // copied, a kept tank's every frame)
    struct StripParts {
      Picks picks;
      std::vector<std::pair<int, int>> cover;
    };
    auto shared = std::make_shared<Shared>();
    shared->back = std::move(back);
    shared->water = std::move(water);
    shared->frontLow = std::move(frontLow);
    auto spans = [&](const std::vector<Sprite> &all) {
      std::vector<std::pair<float, float>> lr;
      lr.reserve(all.size());
      for (const Sprite &sp : all) {
        float l, rr;
        bounds(sp, l, rr);
        lr.push_back({l, rr});
      }
      return lr;
    };
    const auto backSpan = spans(shared->back), waterSpan = spans(shared->water), frontSpan = spans(shared->frontLow);
    auto within = [&](const std::vector<std::pair<float, float>> &span, const Strip &st) {
      std::vector<uint32_t> some;
      for (size_t i = 0; i < span.size(); i++)
        // (and what's just past its edges: enlarged smoothly, a strip's edge
        // pixel blends in the one beyond - left out, a light seam showed)
        if (span[i].second > st.x0 - 2.0f && span[i].first < st.x1 + 2.0f)
          some.push_back(static_cast<uint32_t>(i));
      return some;
    };
    // (the cover tiles' screen columns, once)
    std::vector<std::pair<float, std::pair<int, int>>> coverAt;
    coverAt.reserve(cover.size());
    for (auto [cx, cy] : cover) {
      float sx, sy, d;
      view.worldToScreenF(cx + 0.5f, cy + 0.5f, 0, sx, sy, d);
      coverAt.push_back({sx, {cx, cy}});
    }
    const int tankId=ex.id;
    auto paintInterior=[this,tankId,level](SDL_Renderer *r,const Shared &all,const Picks *only,int strip) {
      auto each=[](const std::vector<Sprite> &list,const std::vector<uint32_t> *pick,const auto &draw) {
        if(pick)for(uint32_t i:*pick)draw(list[i]);
        else for(const Sprite &s:list)draw(s);
      };
      // (the water's sprites with the waves among them by depth, the water's
      // first at the same depth: the order they had sorted together)
      auto eachWater=[&all,only,strip](const auto &draw) {
        const std::vector<uint32_t> *pick=only?&only->water:nullptr;
        const std::vector<uint32_t> *wavePick=strip>=0?&all.wavePicks[size_t(strip)]:nullptr;
        const size_t n=pick?pick->size():all.water.size(),m=wavePick?wavePick->size():all.waves.size();
        auto water=[&](size_t k)->const Sprite &{return pick?all.water[(*pick)[k]]:all.water[k];};
        auto wave=[&](size_t k)->const Sprite &{return wavePick?all.waves[(*wavePick)[k]]:all.waves[k];};
        size_t i=0,j=0;
        while(i<n || j<m) {
          if(j<m && (i>=n || wave(j).depth<water(i).depth))draw(wave(j++));
          else draw(water(i++));
        }
      };
      auto anchored=[r](const Sprite &s){s.art->drawAnchored(r,s.sx,s.sy,s.side,s.tinted?&s.tint:nullptr,s.frame);};
      layered(r,[&]{each(all.back,only?&only->back:nullptr,anchored);});
      if(this->drawTankContents)this->drawTankContents(r,tankId,false,level);
      layered(r,[&]{
        static const SDL_FPoint diamond[4]={{.5f,2.f/32},{1.f-4.f/62,.5f},{.5f,1.f-2.f/32},{4.f/62,.5f}};
        eachWater([&](const Sprite &s){
          if(s.quad)s.art->drawMapped(r,s.side,s.frame,s.q,diamond,s.tint);
          else anchored(s);
        });
      });
      if(this->drawTankContents)this->drawTankContents(r,tankId,true,level);
      layered(r,[&]{each(all.frontLow,only?&only->frontLow:nullptr,anchored);});
    };
    // (its layer held where a kept tank's strips find each frame's new one)
    auto gpu=std::make_shared<std::shared_ptr<GpuTankLayer>>();
    std::shared_ptr<std::function<void(SDL_Renderer*)>> whole;
    const bool onGpu=composeTanksOnGpu && ex.tiles.size()>=64 && strips.size()>=8;
    if(onGpu) {
      *gpu=std::make_shared<GpuTankLayer>();
      whole=std::make_shared<std::function<void(SDL_Renderer*)>>([paintInterior,shared](SDL_Renderer *r){paintInterior(r,*shared,nullptr,-1);});
    }
    for (const Strip &st : strips)
      shared->stripX.push_back({st.x0, st.x1});
    makeWaves(*shared);
    const float halfTile = view.getTileWidth() * 0.5f;
    const size_t firstPart = out.size();
    for (const Strip &st : strips) {
      const int si = static_cast<int>(&st - strips.data());
      Picks picks{within(backSpan, st), within(waterSpan, st), within(frontSpan, st)};
      std::vector<std::pair<int, int>> cover1; // (sorted, as redrawGround takes them)
      for (const auto &[sx, tile] : coverAt)
        if (sx + halfTile > st.x0 && sx - halfTile < st.x1)
          cover1.push_back(tile);
      std::sort(cover1.begin(), cover1.end());
      cover1.erase(std::unique(cover1.begin(), cover1.end()), cover1.end());
      Drawable part = inside;
      part.depth = st.depth;
      part.clip = true;
      part.clipX0 = st.x0;
      part.clipX1 = st.x1;
      part.clipY1 = st.y1;
      auto held = std::make_shared<const StripParts>(StripParts{std::move(picks), std::move(cover1)});
      part.custom = [this, shared, held, si, paintInterior, gpu, whole](SDL_Renderer *r) {
      const Picks &picks = held->picks;
      const std::vector<std::pair<int, int>> &cover = held->cover;
      // The tank's walls and water are pieces laid edge to edge (a height
      // unit each, up the glass): drawn bigger and smoothed piece by piece,
      // each one's soft edge left a line where it meets the next. They're
      // drawn with hard pixel edges whatever the art look (flat see-through
      // colour, they look the same); what swims in the tank stays as picked
      // So each group of them is drawn at the art's own size into a layer and
      // the layer enlarged as one picture (Fences::layered); what swims in
      // the tank is drawn between them, at the zoom, as it was
      if(!*gpu || !(*gpu)->draw(r,*whole))paintInterior(r,*shared,&picks,si);
      if (this->redrawGround)
        this->redrawGround(r, cover);
      // (the line along the glass's foot is the ground's own: its tile's back
      // edge at a drop, WorldRenderer)
      };
      out.push_back(std::move(part));
    }
    Kept &k = kept[ex.id];
    k.tops = std::move(tops);
    frontTops[ex.id] = &k.tops;
    k.key = std::move(key);
    k.parts.assign(out.begin() + static_cast<std::ptrdiff_t>(firstPart), out.end());
    k.shared = shared;
    k.gpu = gpu;
    k.onGpu = onGpu;
    for (size_t i = 0; i < shared->water.size(); i++) {
      if (shared->water[i].ripple >= 0)
        k.ripples.push_back({static_cast<uint32_t>(i), static_cast<unsigned>(shared->water[i].ripple)});
    }
  }
  // (a tank gone: its kept inside with it)
  for (auto it = kept.begin(); it != kept.end();)
    it = seen.count(it->first) ? std::next(it) : kept.erase(it);

  for (const auto &kv : this->edges)
    add(kv.first, kv.second, kv.second.type, false, SDL_Color{255, 255, 255, 255});
  // (and the ones back to back with them: the original draws every piece)
  for (const auto &kv : this->wallBehind)
    add(kv.first, kv.second, kv.second.type, false, SDL_Color{255, 255, 255, 255});
  // Filters: running, decayed, or stopped, each drawn the way it faces.
  // measured 12-27, the Lab's Play original: one facing north shows its NW
  // art, one facing west its SW (ours turned them a quarter further)
  auto addFilter = [&](const Filter &f, Animation *a, bool tinted, SDL_Color tint) {
    const FilterType &fk = this->filterType(f.file);
    if (!a)
      return;
    const CompassDirection d = view.screenSide(f.dx, f.dy);
    float sx, sy, depth;
    view.worldToScreenF(f.x + fk.footprintX * 0.5f, f.y + fk.footprintY * 0.5f,
                        this->filterGround(f, map), sx, sy, depth);

    out.push_back({depth, sx, sy, a, d, tint, tinted});
  };
  for (const Filter &f : this->filterList) {
    const FilterType &fk = this->filterType(f.file);
    FilterState st = this->filterState(f);
    Animation *a = st == FilterState::Off       ? fk.off
                   : st == FilterState::Broken  ? (fk.broken ? fk.broken : fk.off)
                   : st == FilterState::Decayed ? fk.decayed
                                                : fk.idle;
    const int at = static_cast<int>(&f - this->filterList.data());
    bool red = this->highlightFilter == at ||
               std::find(this->filtersInTheWay.begin(), this->filtersInTheWay.end(), at) != this->filtersInTheWay.end();
    const bool yellow = !red && this->hoverFilter == static_cast<int>(&f - this->filterList.data());
    a = a ? a : fk.idle;
    addFilter(f, a, red || yellow,
              red ? Animation::kRefused : yellow ? Animation::kPointedAt : SDL_Color{255, 255, 255, 255});
    // (running and decayed play their 26 frames on the game's clock; off is one)
    if (a && !out.empty() && a->frameCount() > 1) {
      uint32_t ms = a->frameTimeMs() ? a->frameTimeMs() : 83;
      out.back().frame = static_cast<int>(static_cast<uint64_t>(this->rippleClock / ms) % a->frameCount());
    }
    // The filter whose panel is open: the selection arrow over it -
    // measured: the Lab's Play original put the arrow over a tank filter
    // picked on the map, in front of the tank post beside it, ours none
    // (11-22; filter1.ai: cFootprintX/Y 2)
    if (a && !out.empty() && this->selectArrow &&
        this->arrowFilter == static_cast<int>(&f - this->filterList.data())) {
      const float d = out.back().depth;
      float ax = out.back().sx, ay = out.back().sy;
      Animation *arrow = this->selectArrow.over(a, out.back().side, out.back().frame, {2, 2}, ax, ay);
      out.push_back({d + 1000.0f, ax, ay, arrow, CompassDirection::N, SDL_Color{255, 255, 255, 255}, false});
    }
  }
  if (this->previewFilterX >= 0) {
    const FilterType &fk = this->filterType();
    Filter f;
    f.file = fk.file;
    f.x = this->previewFilterX;
    f.y = this->previewFilterY;
    f.dx = this->filterFacing == 2 ? 1.0f : this->filterFacing == 6 ? -1.0f : 0.0f;
    f.dy = this->filterFacing == 4 ? 1.0f : this->filterFacing == 0 ? -1.0f : 0.0f;
    SDL_Color tint = this->previewFilterFit == Fit::Ok       ? Animation::kFits
                     : this->previewFilterFit == Fit::Outside ? Animation::kRefused
                                                              : Animation::kInTheWay;
    const size_t first = out.size();
    addFilter(f, fk.idle, true, tint);
    for (size_t k = first; k < out.size(); k++) // (held: Fences::heldOver, filter1.ai's footprint 2 x 2)
      out[k].over = heldOver(this->previewFilterFit == Fit::Ok, 2, 2);
  }
  if (this->previewType >= 0)
    for (const auto &pv : this->preview) {
      Piece p = ownerFor(pv.first, map);
      if(this->deleting)if(const Piece *placed=this->at(pv.first))p=*placed;
      p.type = this->previewType;
      const size_t first = out.size();
      add(pv.first, p, this->previewType, true,
          pv.second ? Animation::kFits
          : this->deleting || this->fit(pv.first, map) == Fit::Outside
              ? Animation::kRefused
              : Animation::kInTheWay);
      // (a piece held that can't go there: over everything, as anything held -
      // heldOver; the bulldozer's mark isn't held)
      if (!this->deleting)
        for (size_t k = first; k < out.size(); k++)
          out[k].over = heldOver(pv.second, 0, 0);
    }
}

Animation *Fences::objectArt(const std::string &path) const {
  auto it = this->waterArt.find(path);
  if (it != this->waterArt.end())
    return it->second;
  Animation *a = this->rm && this->rm->hasResource(path + ".ani") ? this->rm->getAnimation(path) : nullptr;
  this->waterArt[path] = a;
  return a;
}

Animation *Fences::waterPart(const std::string &set, const std::string &part) const {
  std::string path = "water/" + set + "/" + part + "/" + part;
  auto it = this->waterArt.find(path);
  if (it != this->waterArt.end())
    return it->second;
  Animation *a = this->rm && this->rm->hasResource(path + ".ani") ? this->rm->getAnimation(path)
                                                                  : nullptr;
  this->waterArt[path] = a;
  return a;
}

// The original's tank water (XPACK2 water/): each tile's surface ("top")
// at the water level and, on the tank's front edges, its sides seen through
// the glass ("front" down-left, "right" down-right), a height unit each,
// from a unit under the ground up (as the walls). The art set is the
// water's: salt or fresh, clean or with light / heavy / extreme scum
// (tanks.cfg murkyWaterPurity 60, veryMurky 20, extremelyMurky 1), the
// scummy surfaces and sides varying tile to tile.
void Fences::drawWater(SDL_Renderer *renderer, const WorldRenderer &view,
                       const WorldMap &map) const {
  (void)map;
  for (const Exhibit &ex : this->exhibitList) {
    if (!ex.tank || ex.water <= 0)
      continue;
    // Up to a unit below the walls' top (tanks.cfg waterOffset -1)
    float level = ex.floorHeight + ex.water * (ex.wallTop() - kWaterOffset - ex.floorHeight);
    std::string set = ex.salt ? "salt" : "fresh";
    if (ex.purity < 1)
      set += "es";
    else if (ex.purity < 20)
      set += "hs";
    else if (ex.purity < 60)
      set += "ls";
    const bool scum = set.size() > (ex.salt ? 4u : 5u);
    Animation *top = this->waterPart(set, "top");
    if (top)
      continue; // (with the art: the tank's inside, in collect)
    {
      // No art (Marine Mania missing): plain water
      std::vector<ZT_Vertex> v;
      std::vector<int> idx;
      SDL_Color c = {40, 110, 190, 150};
      for (auto [x, y] : ex.tiles) {
        float px[4], py[4], d;
        const float cx[4] = {0, 1, 1, 0}, cy[4] = {0, 0, 1, 1};
        for (int i = 0; i < 4; i++)
          view.worldToScreenF(x + cx[i], y + cy[i], level, px[i], py[i], d);
        int base = static_cast<int>(v.size());
        for (int i = 0; i < 4; i++)
          v.push_back({{px[i], py[i]}, c, {0, 0}});
        for (int i : {0, 1, 2, 0, 2, 3})
          idx.push_back(base + i);
      }
      SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
      ZT_RenderGeometry(renderer, nullptr, v.data(), static_cast<int>(v.size()), idx.data(),
                         static_cast<int>(idx.size()));
      continue;
    }
  }
}


// What stands on the open ground, against the fences in its own columns. The
// original draws a unit whole, on its own tile's turn, in groups of tiles no
// fence divides (order builder zoo.exe 0x491210, replay 0x4342ac / 0x4330ae):
// a group's back fences, then all its units, then its front fences (0x4919df,
// 0x491ad7, 0x491bf4, 0x491cd0) - and each tile's ground with its own group
// (0x491562, 0x491813), the ground outside a front fence later, over whatever
// of the unit's picture hangs past the fence's foot.
// measured 2026-12-31, the Lab's Play original and ours on the same zoo:
// elephants, hippos, bison, tigers and dinosaurs stood against each side of
// their fences. Sorted by depth alone, a head or tail came over the front
// fence beside it, and feet and shadows showed on the grass outside.
// ours: the ground's drawn first, all of it, and the fences in halves by
// depth, so the picture's cut into columns instead, each put behind or over
// the piece there and ended at a front one's foot. A group is taken as the
// exhibit (or the zoo outside them all). Not copied: a loose fence that shuts
// nothing off, along a row, is inside one group there (only the rows' first
// tiles are tested, 0x491e2f), so a foot past it still shows
void Fences::sideOfFences(std::vector<Drawable> &list, const WorldRenderer &view, float width, float height) const {
  std::vector<size_t> pieces;
  float widest = 0;
  for (size_t i = 0; i < list.size(); i++)
    if (list[i].lineAxis >= 0) {
      pieces.push_back(i);
      widest = std::max(widest, list[i].sx1 - list[i].sx0);
    }
  if (pieces.empty())
    return;
  std::sort(pieces.begin(), pieces.end(), [&](size_t a, size_t b) { return list[a].sx0 < list[b].sx0; });
  const float tile = view.getTileWidth();
  // (a level fence's foot moves a pixel in two)
  const float step = std::max(1.0f, tile / 32.0f);
  struct Near {
    float x0, x1, y0, y1, depth;
    bool behind, ground;
    float art0, art1; // (its picture's columns: a post stands out past its end)
  };
  std::map<std::pair<const Animation *, CompassDirection>, std::pair<float, float>> wide;
  auto columns = [&](const Drawable &f) {
    auto [it, fresh] = wide.try_emplace({f.art, f.side}, 0.0f, 0.0f);
    float l, t, r, b;
    if (fresh && f.art && f.art->anchoredBounds(f.sx, f.sy, f.side, l, t, r, b))
      it->second = {l - f.sx, r - f.sx};
    // (each half's own outer end: they meet at its middle)
    return std::pair<float, float>{f.clipX0 < -1e8f ? std::min(f.sx0, f.sx + it->second.first) : f.sx0,
                                   f.clipX1 > 1e8f ? std::max(f.sx1, f.sx + it->second.second) : f.sx1};
  };
  std::vector<Near> near;
  std::vector<Drawable> out; // (each one's columns where it was in the list)
  out.reserve(list.size() * 2);
  for (const Drawable &s : list) {
    out.push_back(s);
    if (!s.onGround || !s.art)
      continue;
    float L, T, R, B;
    if (!s.art->anchoredBounds(s.sx, s.sy, s.side, L, T, R, B))
      continue;
    if (R < 0 || L > width || B < 0 || T > height)
      continue;
    if (s.clip) {
      L = std::max(L, s.clipX0);
      R = std::min(R, s.clipX1);
    }
    if (L >= R)
      continue;
    const int home = this->exhibitAt(static_cast<int>(std::floor(s.gx)), static_cast<int>(std::floor(s.gy)));
    float cx, cy, centre;
    view.worldToScreenF(s.gx, s.gy, s.gz, cx, cy, centre);
    near.clear();
    bool change = false;
    auto k = std::lower_bound(pieces.begin(), pieces.end(), L - widest - tile * 0.5f,
                              [&](size_t a, float x) { return list[a].sx0 < x; });
    for (; k != pieces.end() && list[*k].sx0 < R + tile * 0.5f; ++k) {
      const Drawable &f = list[*k];
      const auto [art0, art1] = columns(f);
      if (art1 <= L || art0 >= R || std::max(f.foot0, f.foot1) < T || std::min(f.foot0, f.foot1) - tile * 3.0f > B)
        continue;
      const float across = f.lineAxis == 0 ? s.gy : s.gx, along = f.lineAxis == 0 ? s.gx : s.gy;
      const bool behind = (across < f.lineAt) == f.lowBehind;
      const int at = static_cast<int>(f.lineAt) - (behind == f.lowBehind ? 1 : 0), from = static_cast<int>(f.lineFrom);
      const bool own = (f.lineAxis == 0 ? this->exhibitAt(from, at) : this->exhibitAt(at, from)) == home;
      // (outside the exhibits only the pieces near it: the zoo goes all the
      // way round them)
      if ((!own || home < 0) &&
          (std::fabs(across - f.lineAt) > 3.0f || along < f.lineFrom - 3.0f || along > f.lineFrom + 4.0f))
        continue;
      // (another exhibit's, or past the end of its own: by which is nearer)
      if (!own && behind != (f.depth > centre))
        continue;
      const bool ground = behind && own && f.laid;
      near.push_back({f.sx0, f.sx1, f.foot0, f.foot1, f.depth, behind, ground, art0, art1});
      change = change || (behind ? s.depth > f.depth - 0.002f || (ground && std::min(f.foot0, f.foot1) < B)
                                 : s.depth < f.depth + 0.002f);
    }
    if (!change)
      continue;
    out.pop_back();
    const Drawable &whole = s;
    Drawable strip = whole;
    strip.clip = true;
    strip.split = true;
    strip.own = whole.depth;
    // (a big one's strip is sorted at its middle, a quarter tile wide; its
    // first and last reach further out)
    const float quarter = std::max(4.0f, tile / 4.0f);
    if (whole.clip)
      strip.ownAt = whole.clipX1 - whole.clipX0 <= quarter * 1.25f ? (whole.clipX0 + whole.clipX1) * 0.5f
                    : whole.clipX1 < whole.sx                      ? whole.clipX1 - quarter * 0.5f
                                                                   : whole.clipX0 + quarter * 0.5f;
    bool open = false;
    for (float x = std::floor(L), to; x < R; x = to) {
      // (a new column where a piece's picture starts or ends: a post is on
      // one side of the animal whole)
      to = x + step;
      for (const Near &n : near)
        for (float edge : {n.art0, n.art1})
          if (edge > x + 0.01f && edge < to)
            to = edge;
      const float m = (x + to) * 0.5f;
      float depth = whole.depth, under = 1e9f, foot = whole.clipY1;
      for (const Near &n : near) {
        if (m < n.art0 || m >= n.art1)
          continue;
        if (!n.behind) {
          depth = std::max(depth, n.depth + 0.002f);
          continue;
        }
        under = std::min(under, n.depth - 0.002f);
        if (n.ground && m >= n.x0 && m < n.x1)
          foot = std::min(foot, n.y0 + (n.y1 - n.y0) * (m - n.x0) / std::max(0.001f, n.x1 - n.x0));
      }
      depth = std::min(depth, under);
      if (foot >= B)
        foot = whole.clipY1;
      if (open && strip.depth == depth && strip.clipY1 == foot) {
        strip.clipX1 = whole.clip ? std::min(to, whole.clipX1) : to;
        continue;
      }
      if (open)
        out.push_back(strip);
      open = true;
      strip.depth = depth;
      strip.clipY1 = foot;
      strip.clipX0 = whole.clip ? std::max(x, whole.clipX0) : x;
      strip.clipX1 = whole.clip ? std::min(to, whole.clipX1) : to;
    }
    if (open)
      out.push_back(strip);
  }
  list = std::move(out);
}
