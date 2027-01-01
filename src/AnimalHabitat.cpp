#include "Fences.hpp"
#include "WorldMap.hpp"
#include <cmath>
#include <map>

// Marine Mania checks land, ordinary water and tank water separately
// (animalCheckWater 0x438f6c; collectors 0x42fd50 and 0x4a39cc).
// A shore connects a pool to the land beside it. measured: in the running
// original (2026-11-21, Play original, a walrus in a pool inside a fenced
// land, the tank adjustment's wall buttons, habitat +0x184 and the joined
// sets at +0x8 read live) the two habitats are joined exactly while the
// tank's wall height is its initialSink 4 - the wall's top level with the
// ground - and not at 3, 5 or 6, whatever the water level is (it joined at
// 2 and 3 of 3). Raised display/show tanks do not provide a haul-out.
// zoo.exe 0x414728's tank branch is the same rule: the pool's wall height (+0x184)
// plus its first tile's height against the bank tile's corner heights on the
// shared edge, equal to step between them.
bool Fences::shoreAccess(const Edge &edge,const WorldMap &map,int &tank,int &land) const {
  int ax=edge.alongX?edge.x:edge.x-1,ay=edge.alongX?edge.y-1:edge.y;
  int a=exhibitAt(ax,ay),b=exhibitAt(edge.x,edge.y);
  const auto *ea=exhibit(a),*eb=exhibit(b);
  if(!ea || !eb || a==b || ea->tank==eb->tank)return false;
  const auto *pool=ea->tank?ea:eb,*bank=ea->tank?eb:ea;
  if(pool->show || !bank->named || bank->pocket)return false;
  int bx=ea->tank?edge.x:ax,by=ea->tank?edge.y:ay;
  const auto *tile=map.getTile(bx,by);if(!tile || tile->terrainType==9 || tile->terrainType==10)return false;
  // (0x5b2fa1: the bank's own fence back to back with the pool's wall keeps
  // them apart there, 0x45797b, 0x4579ab; else both corners of the bank tile
  // on the wall are level with its top, 0x450b5d, 0x450b7c - its far corners
  // don't matter)
  if(const auto back=this->wallBehind.find(edge);back!=this->wallBehind.end())
    if(const Piece *wall=this->at(edge);wall && this->typeList[wall->type].habitatFence &&
       this->typeList[back->second.type].habitatFence)return false;
  const bool after=bx==edge.x && by==edge.y; // (the edge is its first side, else its far one)
  const int one=after?CORNER_X0Y0:edge.alongX?CORNER_X0Y1:CORNER_X1Y0;
  const int two=after?(edge.alongX?CORNER_X1Y0:CORNER_X0Y1):CORNER_X1Y1;
  for(const int corner:{one,two})
    if(std::abs(pool->wallTop()-static_cast<float>(tile->cornerHeight[corner]))>0.01f)return false;
  tank=pool->id;land=bank->id;return true;
}
// ours: how many of a tank's walls are a shore to each land beside it. A
// shore has a tile of the tank on one side and another exhibit's on the
// other, so only those walls are looked at, not every piece in the zoo
static std::map<int,int> shores(const Fences &f,int id,const WorldMap &map) {
  std::map<int,int> banks;
  const auto *ex=f.exhibit(id);if(!ex || !ex->tank)return banks;
  auto look=[&](int nx,int ny,const Fences::Edge &edge) {
    const int beside=f.exhibitAt(nx,ny);
    if(beside<0 || beside==id)return;
    const Fences::Piece *p=f.at(edge);if(!p || (p->tank!=id && p->tank2!=id))return;
    int pool=-1,land=-1;
    if(f.shoreAccess(edge,map,pool,land) && pool==id)++banks[land];
  };
  for(const auto &[x,y]:ex->tiles) {
    look(x,y-1,Fences::Edge{true,x,y});look(x,y+1,Fences::Edge{true,x,y+1});
    look(x-1,y,Fences::Edge{false,x,y});look(x+1,y,Fences::Edge{false,x+1,y});
  }
  return banks;
}
std::vector<int> Fences::joinedLands(int id,const WorldMap &map) const {
  std::vector<int> lands;
  for(const auto &[land,n]:shores(*this,id,map))lands.push_back(land);
  return lands;
}
int Fences::habitatRoot(int id,const WorldMap &map) const {
  const auto *ex=exhibit(id);if(!ex || !ex->tank)return id;
  const std::map<int,int> banks=shores(*this,id,map);
  int root=id,count=0;
  for(auto [land,n]:banks)if(n>count){root=land;count=n;}
  return root;
}
std::set<int> Fences::habitatGroup(int id,const WorldMap &map) const {
  int root=habitatRoot(id,map);
  std::set<int> group{root};
  for(const auto &ex:exhibits())if(ex.tank && habitatRoot(ex.id,map)==root)group.insert(ex.id);
  return group;
}
