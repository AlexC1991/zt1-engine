#include "Shows.hpp"
#include "World.hpp"
#include "IniReader.hpp"
#include "Research.hpp"
#include "LabTrace.hpp"
#include "Sound.hpp"
#include "OriginalConstants.hpp"
#include "Pathfinder.hpp"
#include "Settings.hpp"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace {
// zoo.exe 0x471399: a keeper on task 1 (about the zoo, no work), "Monitoring
// zoo" (10304) - the specialist's line once its show job (0x13) is over
constexpr int kShowOver = 10304;
// (tasks 0x65 and 0x7e, on its way to a tank: "Going to %s")
constexpr int kGoingToShow = 10303;
std::string lowerShow(std::string s) {
  for (char &c : s) { if (c == '\\') c = '/'; else c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
  return s;
}
std::pair<float,float> sideOf(const Fences::Edge &e, bool positive) {
  return e.alongX ? std::make_pair(e.x+0.5f,e.y+(positive?0.5f:-0.5f))
                  : std::make_pair(e.x+(positive?0.5f:-0.5f),e.y+0.5f);
}
template<class T> bool showMove(T &m, float speed, float seconds) {
  float left = std::max(0.0f,speed*seconds);
  while (m.pathAt < m.path.size()) {
    auto [x,y] = m.path[m.pathAt];
    float dx=x-m.x, dy=y-m.y, distance=std::hypot(dx,dy);
    if(distance>0.00001f) { m.fx=dx/distance; m.fy=dy/distance; }
    if(distance>left) { m.x+=m.fx*left; m.y+=m.fy*left; return false; }
    m.x=x; m.y=y; left-=distance; ++m.pathAt;
  }
  m.path.clear(); m.pathAt=0; return true;
}
}

void Shows::init(World *w, ResourceManager *resources) {
  world=w; rm=resources;
  // zoo.exe 0x440f0c: zoo.ini [AI] maxDistToGoToShow, read once (default 150)
  maxDistToGoToShow=::Settings::getInt("AI","maxDistToGoToShow",Original::maxDistToGoToShow);
  if(world)world->guests.showPick=[this](Guests::Guest &g){return pickShow(g);};
  if(world)world->guests.showStop=[this](int object){
    const int tank=standShow(object);
    if(tank>=0&&show(tank))cancel(tank,"");
  };
  if (!rm) return;
  if (IniReader *ini=rm->getIniReader("shows.cfg")) {
    // zoo.exe 0x5167ca and 0x51f59b: the game's values, including mod overrides.
    settings.interval[0]=ini->getInt("timing","continuousShowInterval",65);
    settings.interval[1]=ini->getInt("timing","frequentShowInterval",90);
    settings.interval[2]=ini->getInt("timing","infrequentShowInterval",120);
    settings.returnToKeeper=std::max(1,ini->getInt("behavior","returnToKeeperThreshold",5));
    settings.maxLength=std::clamp(ini->getInt("show","maxLength",20),1,100);
    settings.idealMin=ini->getInt("show","minIdealLength",5);
    settings.idealMax=ini->getInt("show","maxIdealLength",7);
    settings.badTrick=ini->getInt("trickSatisfactionThresholds","badTrick",0);
    settings.goodTrick=ini->getInt("trickSatisfactionThresholds","goodTrick",4);
    settings.greatTrick=ini->getInt("trickSatisfactionThresholds","greatTrick",8);
    settings.badShow=ini->getInt("showSatisfactionThresholds","badShow",33);
    settings.goodShow=ini->getInt("showSatisfactionThresholds","goodShow",66);
    settings.greatShow=ini->getInt("showSatisfactionThresholds","greatShow",100);
    auto number=[&](const char *key,double fallback) { std::string v=ini->get("cost",key);return v.empty()?fallback:std::atof(v.c_str()); };
    settings.admission=number("defaultShowAdmission",5.5);
    settings.admissionMin=number("minShowAdmission",0);
    settings.admissionMax=number("maxShowAdmission",12);
    settings.admissionStep=number("showAdmissionIncrement",0.25);
    settings.startSound=ini->get("sounds","startSound");
    delete ini;
  }
}

void Shows::clear() { list.clear();definitions.clear();incomePending=0;messages.clear();standLinks.clear();refreshIn=0;audienceStats={}; }
Shows::Show *Shows::show(int id) { auto i=list.find(id);return i==list.end()?nullptr:&i->second; }
const Shows::Show *Shows::show(int id) const { auto i=list.find(id);return i==list.end()?nullptr:&i->second; }

void Shows::refresh() {
  if(!world) return;
  auto &f=world->fences;
  for (const auto &ex : f.exhibits()) {
    if(!ex.tank) continue;
    if(ex.named)f.finishExhibit(ex.id,ex.name,world->worldMap);
    int showEdges=0, ordinaryEdges=0;
    for(const auto &[edge,p]:f.pieces()) {
      auto a=sideOf(edge,false), b=sideOf(edge,true);
      bool inA=ex.tiles.count({static_cast<int>(std::floor(a.first)),static_cast<int>(std::floor(a.second))})!=0;
      bool inB=ex.tiles.count({static_cast<int>(std::floor(b.first)),static_cast<int>(std::floor(b.second))})!=0;
      if(inA==inB || p.type<0)continue;
      (f.types()[p.type].showFence?showEdges:ordinaryEdges)++;
    }
    auto *e=f.exhibit(ex.id);
    e->show=showEdges>ordinaryEdges;
    if(e->show)world->items.removeIn(ex.id,ZooItems::Kind::Food);
    if(e->show && !list.count(ex.id)) {
      Show s;s.tank=ex.id;s.admission=settings.admission;s.openedDay=f.today;list.emplace(ex.id,std::move(s));
      if(!e->named && e->name.rfind("Tank",0)==0)e->name="Show "+e->name;
    }
  }
  for(auto i=list.begin();i!=list.end();) {
    const auto *e=f.exhibit(i->first);
    if(!e || !e->tank || !e->show) { cancel(i->first,"The show tank was removed or drained.");i=list.erase(i); }
    else ++i;
  }
  linkStands();countUpkeep();
  for(auto &[id,s]:list)if(s.openedDay<0)s.openedDay=f.today; // ours: a show saved before its day was kept
  // Recover pre-fix saves: an idle show tank is temporary accommodation.
  // Only infer a home when exactly one linked home exists.
  for(auto &[id,s]:list) {
    if(s.phase!=Phase::Waiting)continue;
    auto ports=links(id);std::map<int,Fences::Edge> homes;
    for(const auto &[edge,home]:ports)homes.emplace(home,edge);
    if(homes.size()!=1)continue;
    for(auto &m:world->animals.list) {
      // (nor a young one, born there while its mother performed - zoo.exe
      // 0x43103b looks at no show: actorStep sends no young one anywhere, so
      // it held up every show there till it was grown)
      if(m.exhibit!=id || m.showTank>=0 || m.boxed || m.baby || m.egg || m.dying || m.id==world->animals.carried)continue;
      Actor actor;actor.id=m.id;actor.home=homes.begin()->first;actor.portal=homes.begin()->second;actor.stage=3;
      s.actors.push_back(actor);m.showTank=id;m.showHome=actor.home;m.showTrick=m.showDone=false;
      m.stack.clear();m.path.clear();m.pathAt=0;m.stepping=false;
    }
    if(!s.actors.empty()) {
      s.phase=Phase::Returning;s.trainer=-1;s.elapsed=0;
      notice(s,"Returning stranded show animals to their linked home tank.");
    }
  }
}

void Shows::linkStands() {
  standLinks.clear();if(!world)return;
  // zoo.exe 0x59e349: the tile four steps in the stand's facing selects its show.
  static const int dx[4]={0,1,0,-1},dy[4]={-1,0,1,0};
  for(auto &stand:world->placedObjects.all()) {
    const auto &info=world->guests.infoOf(PlacedObjects::fileOf(stand));
    if(!info.satisfies.count("grandstand"))continue;
    const int side=(stand.facing&6)/2;
    const int id=world->fences.exhibitAt(static_cast<int>(std::floor(stand.x+dx[side]*4)),
                                        static_cast<int>(std::floor(stand.y+dy[side]*4)));
    standLinks[stand.id]=show(id)?id:-1;
    if(auto *s=show(id))stand.price=static_cast<float>(s->admission);
  }
}
// zoo.exe 0x59e725 (a show's upkeep recounted): the total less this month's,
// this month's again - its stands' monthly upkeep (0x59e8f0: each building
// whose show, 0x59e306 / 0x59e349, is this one; its buildingMonthlyUpkeep
// 0x59e17c, the type's cUpkeep) - and the total plus it
void Shows::countUpkeep() {
  std::map<int,double> now;
  for(const auto &stand:world->placedObjects.all()) {
    auto link=standLinks.find(stand.id);if(link==standLinks.end() || link->second<0)continue;
    const std::string file=PlacedObjects::fileOf(stand);
    auto u=standUpkeep.find(file);
    if(u==standUpkeep.end()) {
      double v=0;
      if(rm)if(IniReader *ai=rm->getIniReader(file)) {
        std::string text=ai->get("characteristics/floats","cupkeep");
        v=text.empty()?0.0:std::atof(text.c_str());delete ai;
      }
      u=standUpkeep.emplace(file,v).first;
    }
    now[link->second]+=u->second;
  }
  for(auto &[id,s]:list) {
    const double upkeep=now.count(id)?now[id]:0.0;
    s.upkeepTotal+=upkeep-s.upkeepNow;s.upkeepNow=upkeep;
  }
}

// zoo.exe rollMonthlyB 0x48b57e (each show at the month's end, from
// rollAllMonthly 0x4842a2): attendance and income to last month's, cleared;
// last month's upkeep is this month's, this month's counted again (0x59e8f0)
// and put on the total
void Shows::newMonth() {
  if(!world)return;
  for(auto &[id,s]:list) {
    s.visitorsLast=s.visitorsNow;s.visitorsNow=0;
    s.incomeLast=s.incomeNow;s.incomeNow=0;
    s.upkeepLast=s.upkeepNow;s.upkeepNow=0;
  }
  linkStands();countUpkeep();
}

// zoo.exe 0x474d1f: the whole days since the show tank formed (its +0x40 /
// +0x44), plus 29.9 cut, over 30, at least 1 (Original::monthsOpen)
int Shows::monthsOpen(const Show &s) const {
  const double today=world?world->fences.today:0;
  return Original::monthsOpen(s.openedDay<0?today:s.openedDay,today);
}

int Shows::standShow(int object) const {auto found=standLinks.find(object);return found==standLinks.end()?-1:found->second;}
bool Shows::setStandAdmission(int object,double price) {
  refresh();const int tank=standShow(object);return tank>=0 && setAdmission(tank,price);
}

std::vector<std::pair<Fences::Edge,int>> Shows::links(int tank) const {
  std::vector<std::pair<Fences::Edge,int>> result;
  if(!world)return result;
  for(const auto &[edge,p]:world->fences.pieces()) {
    int s=-1,home=-1;
    if(world->fences.showPortal(edge,s,home) && s==tank)result.push_back({edge,home});
  }
  return result;
}

const std::vector<Shows::Trick> &Shows::tricks(const std::string &file) {
  auto found=definitions.find(file);if(found!=definitions.end())return found->second;
  std::vector<Trick> out;
  if(rm)if(IniReader *ai=rm->getIniReader(file)) {
    std::string sub=lowerShow(ai->get("global","defaultsubtype","m"));
    std::string base="m/tricks";
    if(ai->getList(base,"trick").empty())base=sub+"/tricks";
    for(const auto &key:ai->getList(base,"trick")) {
      std::string section=base+"/"+key;
      int id=ai->getInt(section,"id",0);if(!id)continue;
      Trick t;t.key=lowerShow(key);t.id=id;
      t.kind=ai->getInt(section,"type",0);t.behavior=lowerShow(ai->get(section,"name",key));
      t.name=rm->getString(id);if(t.name.empty())t.name=key;
      t.complexity=ai->getInt(section,"complexity",0);
      t.satisfaction=ai->getInt(section,"satisfaction",0);
      t.delta=ai->getInt(section,"satisfactiondelta",0);
      t.depth=ai->getInt(section,"minimumdepth",0);
      t.building=ai->getInt(section,"building",0);
      t.available=ai->getInt(section,"defaultavailable",1)!=0;
      t.visible=ai->getInt(section,"visible",1)!=0;
      t.icon=ai->get(section,"normalIcon");t.pre=lowerShow(ai->get(section,"keeperpretrick"));
      t.post=lowerShow(ai->get(section,"keeperposttrick"));out.push_back(std::move(t));
    }
    delete ai;
  }
  return definitions.emplace(file,std::move(out)).first->second;
}
const Shows::Trick *Shows::find(const std::string &file,const std::string &key) {
  for(const auto &t:tricks(file))if(t.key==lowerShow(key) || std::to_string(t.id)==key)return &t;
  return nullptr;
}

std::vector<std::string> Shows::species(int tank) const {
  std::vector<std::string> result;
  if(!world)return result;
  auto ports=links(tank);
  for(const auto &a:world->animals.members()) {
    if(a.baby || a.egg || a.dying || a.boxed)continue;
    const auto &t=world->animals.types()[a.type];
    if(!std::any_of(ports.begin(),ports.end(),[&](const auto &p){
      int home=a.showHome>=0?a.showHome:a.exhibit;
      return p.second==home || (!t.onlyUnderwater &&
        world->fences.habitatRoot(p.second,world->worldMap)==home);
    }))continue;
    if(t.showAnimal && std::find(result.begin(),result.end(),t.file)==result.end())result.push_back(t.file);
  }
  return result;
}

std::string Shows::unavailable(int tank,const std::string &file,const Trick &t) const {
  if(!world)return "No zoo.";
  const auto *e=world->fences.exhibit(tank);
  if(!e || !e->tank || !e->show)return "Requires a show tank.";
  if(world->fences.waterLevel(*e)<t.depth)return "Requires a deeper show tank ("+std::to_string(t.depth)+").";
  if(!t.available) {
    bool researched=false;
    for(const auto &b:Research::get().branches())for(const auto &c:b.categories)for(const auto &p:c.programs)
      if(p.effect==6 && p.done && p.effectVal[0]==t.id)
        for(const auto &type:world->animals.types())if(type.file==file && type.nameId==p.target)researched=true;
    if(!researched)return "Requires trick research.";
  }
  // An object trick stands the object in the show tank (zoo.exe 0x5a6f96,
  // the trick-type-1 branch): the trick's "building" is the object's own
  // cNameID - 6502 for orcaball's Play with Ball - so it is the id every
  // placed object carries, not only the buildings.
  if(t.kind==1) {
    bool object=false;
    for(const auto &o:world->placedObjects.objects())
      if(o.nameId==t.building && world->fences.exhibitAt(static_cast<int>(std::floor(o.x)),static_cast<int>(std::floor(o.y)))==tank)object=true;
    if(!object)return "Requires its show object.";
  }
  (void)file;return {};
}

// A species new to the show, with startScript, starts with the original's
// default script (zoo.exe 0x46eeed, made when the script panel finds the
// species' script empty and new, 0x4751dc): every trick that's usable now -
// available and visible, deep enough, its show object in the tank (0x46e5bc,
// ours: unavailable()) - in the species' own order. 0x46eeed also puts the
// food reward (11299, 0x2c23) in each time the tricks' complexity reaches
// returnToKeeperThreshold; ours adds it the same way as the show plays
// (resolved()), so it isn't stored. measured 11-22: the Lab's Play original,
// Marine Mania Tutorial 2, a new orca show opened on Wave to Crowd and Spray
// Water. (The original keeps a script for each species, 0x5a997f; ours one,
// begun again when the species changes.)
bool Shows::selectSpecies(int tank,const std::string &file,bool startScript) {
  refresh();auto *s=show(tank);if(!s || s->phase!=Phase::Waiting)return false;
  auto choices=species(tank);
  if(std::find(choices.begin(),choices.end(),file)==choices.end())return false;
  if(s->species!=file) {
    s->species=file;s->script.clear();
    if(startScript)
      for(const auto &t:tricks(file))
        if(t.visible && static_cast<int>(s->script.size())<settings.maxLength && unavailable(tank,file,t).empty())
          s->script.push_back(t.key);
  }
  return true;
}
bool Shows::add(int tank,const std::string &key) {
  auto *s=show(tank);if(!s || s->phase!=Phase::Waiting || static_cast<int>(s->script.size())>=settings.maxLength)return false;
  const Trick *t=find(s->species,key);if(!t || !t->visible || !unavailable(tank,s->species,*t).empty())return false;
  s->script.push_back(t->key);return true;
}
bool Shows::remove(int tank,int index) {
  auto *s=show(tank);if(!s || s->phase!=Phase::Waiting || index<0 || index>=static_cast<int>(s->script.size()))return false;
  s->script.erase(s->script.begin()+index);return true;
}
bool Shows::move(int tank,int index,int by) {
  auto *s=show(tank);if(!s || s->phase!=Phase::Waiting || index<0 || index>=static_cast<int>(s->script.size()) || index+by<0 || index+by>=static_cast<int>(s->script.size()))return false;
  std::swap(s->script[index],s->script[index+by]);return true;
}
// zoo.exe 0x4cc86a: another wait than before starts afresh (showSetNextStart
// 0x4f2947: the next start a whole interval from now)
bool Shows::setFrequency(int tank,int f) {
  auto *s=show(tank);if(!s || f< -1 || f>2)return false;
  if(s->frequency!=f)s->clock=0;
  s->frequency=f;refreshIn=0;return true;
}
// zoo.exe show_AdmissionCost_click 0x61536b (typed) and the arrows,
// show_UpSpinner_click 0x4758aa (a step added): kept to min/maxShowAdmission
// and stored as it is (0x46ec56) - not rounded to the step
bool Shows::setAdmission(int tank,double price) {
  auto *s=show(tank);if(!s || !std::isfinite(price))return false;
  s->admission=std::clamp(price,settings.admissionMin,settings.admissionMax);
  linkStands();return true;
}

std::vector<Shows::Trick> Shows::resolved(Show &s,std::vector<int> *benefits) {
  // zoo.exe 0x474826: repeated entries lose benefit; complexity triggers treats.
  std::vector<Trick> result;std::map<int,int> counts,scores;int previous=-1,complexity=0;
  const Trick *food=nullptr;for(const auto &t:tricks(s.species))if(t.kind==3){food=&t;break;}
  auto append=[&](const Trick &t) {
    int count=++counts[t.id];
    if(count==1)scores[t.id]=t.satisfaction;
    else if(count%3==0 || previous==t.id)scores[t.id]-=t.delta;
    result.push_back(t);if(benefits)benefits->push_back(scores[t.id]);previous=t.id;
  };
  for(const auto &key:s.script)if(const auto *t=find(s.species,key)) {
    append(*t);complexity+=t->complexity;
    if(food && complexity>=settings.returnToKeeper){append(*food);complexity=0;}
  }
  return result;
}
int Shows::benefit(int tank) { auto *s=show(tank);if(!s)return 0;std::vector<int> b;resolved(*s,&b);int sum=0;for(int n:b)sum+=n;return sum; }

std::string Shows::ready(Show &s,bool staffed) const {
  if(!world)return "No zoo.";
  const auto *e=world->fences.exhibit(s.tank);
  if(!e || !e->tank || !e->show || world->fences.waterLevel(*e)<=0)return "Show tank has no water.";
  if(links(s.tank).empty())return "No home tank with a portal at the same water height.";
  auto choices=species(s.tank);
  if(s.species.empty() || std::find(choices.begin(),choices.end(),s.species)==choices.end())return "No adult show animal of the selected species in a linked home tank.";
  if(s.script.empty())return "The show script has no tricks.";
  if(!staffed)return {};
  bool assigned=false;
  for(const auto &m:world->staff.members()) {
    if(world->staff.types()[m.type].kind!=Staff::Kind::Trainer || m.id==world->staff.carried)continue;
    if(m.exhibits.empty())assigned=true; // Roaming specialists also handle scheduled shows.
    for(const auto &p:links(s.tank))if(std::find(m.exhibits.begin(),m.exhibits.end(),p.second)!=m.exhibits.end())assigned=true;
    // (a specialist put on the show tank itself counts too: the original lets
    // one be assigned to either tank of the pair, and the show tank is the one
    // the player has open when they assign it)
    if(std::find(m.exhibits.begin(),m.exhibits.end(),s.tank)!=m.exhibits.end())assigned=true;
  }
  return assigned?std::string():"No marine specialist available for this show tank.";
}

// ours: the show's state for the checks and the log; the message bar gets
// only the original's own show texts (post)
void Shows::notice(Show &s,const std::string &text) { s.status=text;SDL_Log("[Shows] tank %d: %s",s.tank,text.c_str()); }

// zoo.exe 0x49cec0 (messageBarShowUnit): a text by number, its %s filled in
// order (0x41ca7f / 0x6069e8), posted with its kind
void Shows::post(int id,int kind,int animal,const std::vector<std::string> &values) {
  if(!rm)return;
  std::string text=rm->getString(id);size_t from=0;
  for(const auto &v:values) {
    size_t at=text.find('%',from);
    while(at!=std::string::npos && at+1<text.size() && text[at+1]=='%')at=text.find('%',at+2);
    if(at==std::string::npos)break;
    size_t end=text.find('s',at);if(end==std::string::npos)break;
    text.replace(at,end-at+1,v);from=at+v.size();
  }
  messages.push_back({text,kind,animal});
}

// zoo.exe 0x5a99f1 (showWantsThisStaff, through habitatShowWantsKeeper
// 0x41680c): the show wants a marine specialist (+0x22, 0x59f94c) and none is
// at its tank yet (0x59eaad). It's a reason to visit the tank like the others
// (0x49d3a6 in 0x49d202, Staff::needsVisit), so one comes on its normal round
bool Shows::wantsSpecialist(int tank) const {
  auto it=list.find(tank);
  return it!=list.end() && it->second.phase==Phase::Waiting && it->second.wanted && it->second.trainer<0;
}

// zoo.exe Task 0x6e's first pick (0x42400a at 0x49eee6 -> 0x5aa1ec): a
// specialist at its duties in a tank whose show wants it conducts it (job
// 0x13 at the surface, 0x17 and up to it from under the water)
// ours: taken over as it reaches the tank's gate, or as it's done under the
// water; trainerStep has it climb to the platform from where it is
bool Shows::takeSpecialist(Staff::Member &m,int tank) {
  if(!wantsSpecialist(tank))return false;
  show(tank)->trainer=m.id;
  m.showTank=tank;m.dropX=m.outX;m.dropY=m.outY;
  m.phase=0;m.tank=tank;m.climbing=false;m.sweeping=false;m.job=Staff::Job::None;m.visit=-1;m.access=-1;
  m.path.clear();m.pathAt=0;m.idleLeft=0;m.playsLeft=0;
  return true;
}

// ours: a show started at once (start), not at its time - the checks and the
// Lab: a specialist not in the middle of a tank's duties
// (Staff::betweenDuties) is sent straight to it
bool Shows::claimSpecialist(Show &s) {
  const int tank=s.tank;const auto ports=links(tank);
  for(auto &m:world->staff.list) {
    if(world->staff.typeList[m.type].kind!=Staff::Kind::Trainer || m.id==world->staff.carried || m.showTank>=0 || m.water || m.climbing || (m.job==Staff::Job::Visit && !world->staff.betweenDuties(m)))continue;
    const bool assignedShow=std::find(m.exhibits.begin(),m.exhibits.end(),tank)!=m.exhibits.end();
    if(!m.exhibits.empty() && !assignedShow && !std::any_of(ports.begin(),ports.end(),[&](const auto &p){return std::find(m.exhibits.begin(),m.exhibits.end(),p.second)!=m.exhibits.end();}))continue;
    for(const auto &[edge,p]:world->fences.pieces()) {
      if(!p.gate || (p.tank!=tank && p.tank2!=tank))continue;
      auto a=sideOf(edge,false),b=sideOf(edge,true);
      bool aInside=world->fences.exhibitAt(static_cast<int>(std::floor(a.first)),static_cast<int>(std::floor(a.second)))==tank;
      auto outside=aInside?b:a;
      int x=static_cast<int>(std::floor(outside.first)),y=static_cast<int>(std::floor(outside.second));
      if(world->fences.exhibitAt(x,y)>=0)continue;
      if(!world->staff.walkTo(m.id,x,y,world->worldMap,world->fences))continue;
      m.showTank=tank;m.dropX=m.outX=outside.first;m.dropY=m.outY=outside.second;
      const auto inside=aInside?a:b;m.inX=inside.first;m.inY=inside.second;
      m.phase=0;m.tank=tank;m.water=0;m.z=0;m.climbing=false;m.job=Staff::Job::None;m.visit=-1;m.access=-1;
      m.idleLeft=0;m.playsLeft=0;
      m.dutyId=kGoingToShow;
      if(const auto *pool=world->fences.exhibit(tank))m.dutyArg=pool->name;
      s.trainer=m.id;break;
    }
    if(s.trainer>=0)break;
  }
  return s.trainer>=0;
}

// zoo.exe showStopEvent 0x612d20 on a waiting show: event 10007 (the stands
// close, 0x434cca), then its slot 0x14 (0x5a86a0: the state cleared, 0x5a8b25,
// and the next start a whole interval on, 0x4f2947). The specialist on its
// way finishes its way in, and comes out again
void Shows::callOff(Show &s,const std::string &why) {
  s.clock=0;s.status=why;
  if(!s.wanted)return;
  s.wanted=false;releaseAudience(s,true);notice(s,why);
  if(s.trainer>=0){s.actors.clear();s.phase=Phase::Returning;s.elapsed=0;}
}

bool Shows::start(int tank,std::string &why) {
  refresh();auto *s=show(tank);
  if(!s){why="Not a show tank.";return false;}
  if(s->phase!=Phase::Waiting){why="A show is already in progress.";return false;}
  why=ready(*s);if(!why.empty())return false;
  auto sequence=resolved(*s);
  for(const auto &t:sequence)if(!(why=unavailable(tank,s->species,t)).empty())return false;
  auto ports=links(tank);
  // zoo.exe 0x5a3de4 (showStartingAnnounce's loop over the show's
  // animals): each one not already in a show (0x41ebfd on +0x254, slot
  // 0x22c 0x437402) is sent (0x5a4075) - a sick one too; one held by its
  // keeper gives up at its task's start with 11005 (actorStep)
  auto portOf=[&](const Animals::Member &m) {
    const auto &t=world->animals.typeList[m.type];
    if(t.file!=s->species || m.baby || m.egg || m.boxed || m.dying || m.showTank>=0 || m.id==world->animals.carried)return ports.end();
    return std::find_if(ports.begin(),ports.end(),[&](const auto &port){
      return port.second==m.exhibit || (!t.onlyUnderwater &&
        world->fences.habitatRoot(port.second,world->worldMap)==m.exhibit);
    });
  };
  // ours: looked at before a specialist is sent, so a show that can't start
  // leaves everyone at what they're doing
  if(std::none_of(world->animals.list.begin(),world->animals.list.end(),[&](const auto &m){return portOf(m)!=ports.end();})) {
    why="No available adult show animals.";return false;
  }
  if(s->trainer<0 && !claimSpecialist(*s)){why="Marine specialists are busy or cannot reach the show platform.";return false;}
  s->actors.clear();
  for(auto &m:world->animals.list) {
    const auto &t=world->animals.typeList[m.type];
    auto p=portOf(m);
    if(p==ports.end())continue;
    Actor actor;actor.id=m.id;actor.home=p->second;actor.portal=p->first;
    resolved(*s,&actor.benefit);
    s->actors.push_back(std::move(actor));m.showTank=tank;m.showHome=p->second;
    m.stack.clear();m.path.clear();m.pathAt=0;m.stepping=false;m.showDone=false;m.showTrick=false;
    m.huntAnimal=m.fleeFrom=m.prey=m.huntStaff=-1;m.tag=false;m.foodItem=-1;
    m.moveAnim=t.anims[0].count("surfswim")?"surfswim":"swim";m.speed=t.slow;
  }
  planStaging(*s);
  s->phase=Phase::Gathering;s->elapsed=0;s->sent=false;
  // zoo.exe 0x59e773 (the show's waiting state, at 0x59f21b): a specialist
  // found and animals to send (0x59f07c) - event 10001, then 11490 "A marine
  // specialist will be starting a show shortly in %s." as kind 1
  // - posted by update, from 60 s before the start; here for a show begun
  // out of its turn (ours: the checks')
  notice(*s,"A marine specialist will be starting a show shortly.");
  if(!s->wanted)if(const auto *pool=world->fences.exhibit(tank))post(11490,1,-1,{pool->name});
  s->wanted=false;
  return true;
}

// zoo.exe ZTKeeper::handleEvents 0x423c03: a specialist on its show job
// (0x13) answers only the show's cues - event 0x271d plays the behaviour
// set at the trick's +0x28, 0x271f the one at +0x34 (the trick by the
// event's id, 0x5a2555; ours: keeperPreTrick and keeperPostTrick, not yet
// matched to those offsets), 0x2715 ends its part (0x5ed778); other jobs
// ignore them
void Shows::trainerCue(Show &s,const std::string &behavior) {
  auto *m=world->staff.member(s.trainer);if(!m || behavior.empty())return;
  const auto &type=world->staff.typeList[m->type];
  if(IniReader *ini=rm->getIniReader(type.file)) {
    auto lines=ini->getList(std::string(m->female?"f":"m")+"/behaviorset/"+behavior,"f");
    if(lines.empty())lines=ini->getList("m/behaviorset/"+behavior,"f");
    for(auto line:lines) {
      line=lowerShow(line);auto a=line.find('('),b=line.find_first_of(",)",a);
      if(a!=std::string::npos && b!=std::string::npos && line.find("fplay")!=std::string::npos) {
        std::string anim=line.substr(a+1,b-a-1);
        anim.erase(std::remove(anim.begin(),anim.end(),' '),anim.end());
        if(type.anims[m->female?1:0].count(anim) || type.anims[0].count(anim)){m->anim=anim;m->animTime=0;break;}
      }
    }
    delete ini;
  }
}

bool Shows::planStaging(Show &s) {
  const auto *tank=world->fences.exhibit(s.tank);
  if(!tank)return false;
  auto &animals=world->animals;
  std::vector<std::pair<Animals::Member*,std::pair<float,float>>> used;
  for(auto &actor:s.actors) {
    auto *m=animals.member(actor.id);if(!m || actor.stage==5)continue;
    float best=-1;
    std::pair<float,float> chosen;
    for(auto [x,y]:tank->tiles) {
      float gx=x+0.5f,gy=y+0.5f;
      if(!animals.standable(x,y,animals.typeList[m->type],s.tank,world->worldMap,world->fences))continue;
      float portalX=actor.portal.x+(actor.portal.alongX?0.5f:0),portalY=actor.portal.y+(actor.portal.alongX?0:0.5f);
      float portalDistance=std::hypot(gx-portalX,gy-portalY);
      // Leave a full body-width lane between a waiting performer and the
      // portal wall, so the next animal can enter and pass it safely.
      float arriving=0,turning=0;
      for(const auto &other:s.actors)if(const auto *visitor=animals.member(other.id)) {
        arriving=std::max(arriving,animals.bodyRadius(*visitor));
        const auto &type=animals.typeList[visitor->type];
        turning=std::max(turning,std::hypot(static_cast<float>(type.footX),static_cast<float>(type.footY))*0.25f+0.12f);
      }
      float normal=actor.portal.alongX?std::abs(gy-portalY):std::abs(gx-portalX);
      if(normal<animals.bodyRadius(*m)+arriving+turning+0.5f)continue;
      float clearance=100;
      bool room=true;
      for(const auto &p:used) {
        float spacing=animals.bodyRadius(*m)+animals.bodyRadius(*p.first)+0.5f;
        float d=std::hypot(gx-p.second.first,gy-p.second.second);
        if(d<spacing){room=false;break;}
        clearance=std::min(clearance,d);
      }
      if(!room)continue;
      // Keep whole bodies away from the boundary, including the portal lane.
      int margin=static_cast<int>(std::ceil(animals.bodyRadius(*m)));
      for(int dx=-margin;dx<=margin && room;++dx)
        for(int dy=-margin;dy<=margin;++dy)
          if(!tank->tiles.count({x+dx,y+dy})){room=false;break;}
      if(!room)continue;
      float score=std::min(clearance,6.0f)-portalDistance*0.05f;
      if(score>best){best=score;chosen={gx,gy};}
    }
    // No place that roomy: the tile across the portal, where the original
    // sends them all (zoo.exe Task85's whileGoing 0x5a3afa: the show gate's
    // tile in the show tank, no clear space asked for)
    if(best<0) {
      auto a=sideOf(actor.portal,false),b=sideOf(actor.portal,true);
      chosen=tank->tiles.count({static_cast<int>(std::floor(a.first)),static_cast<int>(std::floor(a.second))})?a:b;
    }
    actor.stageX=chosen.first;actor.stageY=chosen.second;
    used.push_back({m,chosen});
  }
  return true;
}

bool Shows::trainerStep(Show &s,float seconds,bool leaving) {
  auto &staff=world->staff;auto &map=world->worldMap;
  auto *m=staff.member(s.trainer);
  if(!m || m->id==staff.carried)return false;
  const auto *e=world->fences.exhibit(s.tank);if(!e)return false;
  m->showTank=s.tank;
  if(m->climbing) {
    m->climbTime+=seconds;
    const float k=std::min(1.0f,m->climbTime/std::max(0.1f,staff.animSeconds(*m,"climb")));
    m->x=m->climbFrom[0]+(m->climbTo[0]-m->climbFrom[0])*k;
    m->y=m->climbFrom[1]+(m->climbTo[1]-m->climbFrom[1])*k;
    m->z=m->climbFrom[2]+(m->climbTo[2]-m->climbFrom[2])*k-staff.groundAt(map,m->x,m->y);
    if(k<1)return false;
    m->climbing=false;m->water=0;m->anim="idle";m->animTime=0;
    m->phase=m->climbDown?4:2;
  }
  if(m->phase==0) {
    if(m->pathAt<m->path.size()) {
      m->anim="walk";showMove(*m,staff.typeList[m->type].speed,seconds);return false;
    }
    const float x=m->inX,y=m->inY;
    // Climb onto the platform inside the wall. Raising the outside tile
    // alone left the specialist standing in the air beside the ladder.
    staff.climb(*m,x,y,e->wallTop()-0.5f-staff.groundAt(map,x,y),false,false,0,map);
    m->phase=1;return false;
  }
  if(leaving && m->phase==2) {
    staff.climb(*m,m->outX,m->outY,0,true,false,0,map);
    m->phase=3;return false;
  }
  // zoo.exe Job19 (job 0x13: ctor 0x5aa181, ZTKeeper class only; jobId
  // 0x59f963; dtor 0x5a3168), the specialist at the show tank's surface:
  // Task 0x6e's first pick (0x42400a at 0x49eee6) when the habitat's show
  // wants this specialist (0x41680c -> 0x5a99f1), 0x13 at the surface
  // (water state 2) else 0x17, Job23_GoToPlatformExitTank (our phases 0-1).
  // begin 0x5aa24d: at the tank's entry point (tankEntryPoint 0x499cfa),
  // facing in from its tile (0x5aa20b), the habitat's show id kept in
  // +0x254; checkArrived 0x59f99f: no habitat - aborted (slot 0x174); the
  // show id changed, the show over (0x59f988), or off the surface - done.
  // Ours: phase 2 until the show's leaving (Shows::update) or cancel()
  if(m->phase==2) {
    staff.face(*m,m->inX,m->inY);
    // zoo.exe ZTKeeper::statusText 0x471399, job 0x13 (Job19, the
    // specialist in the show tank): 10326 "Conducting the %s show" with
    // the name (its type's slot 0x20, cNameID) of the habitat's show
    // species - its +0x50 list at +0xa4, the type id 0x59eaad counts the
    // habitat's animals by; no habitat or no species, 10325
    const int type=world->animals.typeOfFile(s.species);
    if(type>=0){m->dutyId=10326;m->dutyArg=world->animals.types()[type].displayName;}
    else{m->dutyId=10325;m->dutyArg.clear();}
    return !leaving;
  }
  return leaving && m->phase==4;
}

void Shows::actorStep(Show &s,Actor &a,float seconds) {
  if(a.stage==5)return; // A returned animal is released, including on later return ticks.
  auto &animals=world->animals;auto &fences=world->fences;auto *m=animals.member(a.id);
  if(!m || m->boxed || m->dying || m->baby || m->egg || m->id==animals.carried){
    if(auto *o=world->placedObjects.byId(a.object))o->showHidden=false;
    a.object=-1;
    if(m){m->showTank=m->showHome=-1;m->showTrick=m->showDone=false;}a.stage=5;return;
  }
  m->showTank=s.tank;m->showHome=a.home;
  auto *home=fences.exhibit(a.home);auto *tank=fences.exhibit(s.tank);
  if(!home || !home->tank || !tank || !tank->tank || !home->filling || !tank->filling) {animals.box(m->id);m->showTank=m->showHome=-1;a.stage=5;return;}
  auto first=sideOf(a.portal,false),second=sideOf(a.portal,true);
  bool firstHome=home->tiles.count({static_cast<int>(std::floor(first.first)),static_cast<int>(std::floor(first.second))})!=0;
  auto hp=firstHome?first:second,sp=firstHome?second:first;
  bool noRoute=false;
  // (over its goal's tile but still on its way up or down: not there yet,
  // zoo.exe 0x497713)
  auto diving=[&]{return m->byTiles&&m->pathAt<m->path.size()&&m->pathLevels.size()==m->path.size();};
  auto walk=[&](std::pair<float,float> target) {
    if(Pathfinder::arrived(m->x,m->y,target.first,target.second,0.12f)&&!diving())return true;
    if(m->pathAt<m->path.size())return false;
    const auto &type=animals.typeList[m->type];
    m->moveAnim=type.anims[m->female?1:0].count("surfswim")||type.anims[0].count("surfswim")?"surfswim":"swim";
    m->speed=type.slow;
    const auto *current=fences.exhibit(fences.exhibitAt(static_cast<int>(m->x),static_cast<int>(m->y)));
    if(!current || !current->tank)current=home;
    m->swimTo=current?std::max(0.0f,fences.waterLevel(*current)-2.0f):0;
    m->stack.clear();m->stepping=false;
    if(!animals.walkTo(*m,target.first,target.second,world->worldMap,fences)){a.elapsed+=seconds;noRoute=true;}
    return false;
  };
  // zoo.exe 0x5a3afa (Task85 GoToShowTank's start): the way to the show
  // tank is planned once, as the animal is sent - a route from its tank
  // (0x59e0a9), the landing tile and its water (0x4221c3), the move itself
  // (0x422127, refused while the animal is frozen, +0x20d: caught in a
  // chase or held) - and any of them failing gives up at once (0x5e94af)
  auto frozen=[&]{return m->caughtBy>=0 || m->tranquilised;};
  auto giveUp=[&]{
    if(auto *o=world->placedObjects.byId(a.object))o->showHidden=false;
    a.object=-1;
    // A failed approach in its home tank must not repeatedly crate/release
    // an otherwise healthy swimmer at the same unreachable position.
    if(fences.exhibitAt(static_cast<int>(std::floor(m->x)),static_cast<int>(std::floor(m->y)))!=a.home)animals.box(m->id);
    m->showTank=m->showHome=-1;m->showTrick=m->showDone=false;
    m->path.clear();m->pathAt=0;m->stack.clear();m->stepping=false;
    a.stage=5;notice(s,m->name+" could not reach its show destination.");
    // zoo.exe 0x5e94af: 11004 "%s is having trouble getting to %s.", or
    // 11005 "%s is being healed and can't make it to the show in %s." for
    // a frozen animal (+0x20d), kind 2, about the animal; +0x24f cleared
    if(tank)post(frozen()?11005:11004,2,m->id,{m->name,tank->name});
  };
  if(a.stage<=1 && frozen()){giveUp();return;}
  a.elapsed+=seconds;
  // ours: a 180 s limit on the whole trip (the original has none)
  if(a.elapsed>180) {giveUp();return;}
  if(a.stage==0) { if(walk(hp)){a.stage=1;a.elapsed=0;}else if(noRoute)giveUp();return; }
  if(a.stage==1) { if(walk({a.stageX,a.stageY})){a.stage=2;a.elapsed=0;m->exhibit=s.tank;}else if(noRoute)giveUp();return; }
  // (the way home, Task86 0x5a2f25: see cancel() for its rules). A route
  // that fails gives up at the first failure (giveUpHome), as the original's
  // task does (measured, #301), where ours used to try again for 180 s
  auto giveUpReturn=[&]{
    giveUpHome(*m,*home,fences.exhibitAt(static_cast<int>(std::floor(m->x)),static_cast<int>(std::floor(m->y))));
    m->showTank=m->showHome=-1;a.stage=5;
  };
  if(a.stage==3) {
    if(m->inside)animals.leaveShelter(*m);
    if(walk(sp)){a.stage=4;a.elapsed=0;}else if(noRoute)giveUpReturn();return;
  }
  if(a.stage==4) {
    auto landing=hp;
    float clearance=animals.bodyRadius(*m)*2+0.5f;
    if(a.portal.alongX)landing.second+=(hp.second<sp.second?-clearance:clearance);
    else landing.first+=(hp.first<sp.first?-clearance:clearance);
    if(walk(landing)) {m->showTank=m->showHome=-1;m->showTrick=false;m->showDone=false;m->exhibit=a.home;a.stage=5;m->stack.clear();m->stepping=false;a.elapsed=0;}
    else if(noRoute)giveUpReturn();
    return;
  }
  if(a.stage==5 || s.phase!=Phase::Performing)return;
  auto sequence=resolved(s);
  if(a.index>=static_cast<int>(sequence.size()))return;
  const Trick &trick=sequence[a.index];
  if(m->showDone) {
    m->showDone=false;m->showTrick=false;
    if(auto *o=world->placedObjects.byId(a.object))o->showHidden=false;
    a.object=-1;m->building=-1;
    if(trick.kind!=3) {
      int score=a.index<static_cast<int>(a.benefit.size())?a.benefit[a.index]:trick.satisfaction;
      a.score+=score;++a.completed;++s.tricksDone;
      for(auto &g:world->guests.list)if(g.showTank==s.tank && g.showSeat>=0) {
        // (zoo.exe ZTGuest::handleEvents 0x43a698: a great trick bGreatTrick,
        // a good one bGoodTrick, a bad one bBadTrick - fPlay, fPlayTime and
        // fPlayWithBase over gssit, then fKeepControl; an OK one none)
        const char *set=score>=settings.greatTrick?"bGreatTrick":score>=settings.goodTrick?"bGoodTrick":score<=settings.badTrick?"bBadTrick":nullptr;
        if(set)world->guests.startStandSet(g,set);
        // (the guest's thought, ZTGuest::handleEvents 0x43a698: a bad trick
        // 10610 "What was that supposed to be?", a good one 10612 "That was
        // a cool trick", a great one 10613 "Wow! that trick was
        // unbeleiveable"; an OK one none)
        if(score>=settings.greatTrick)world->guests.think(g,10613);
        else if(score>=settings.goodTrick)world->guests.think(g,10612);
        else if(score<=settings.badTrick)world->guests.think(g,10610);
      }
    }
    trainerCue(s,trick.post);++a.index;a.elapsed=0;return;
  }
  if(m->showTrick)return;
  std::string refusal=unavailable(s.tank,s.species,trick);
  const auto &type=animals.typeList[m->type];
  if(!refusal.empty() || m->sick) {++a.skipped;++s.tricksSkipped;++a.index;a.elapsed=0;return;}
  // zoo.exe 0x5a66c0 (the unit's trick call, class slot 0x210): a trick of kind
  // 3, the treat, is not played where the animal is - ZTAnimal's slot 0x208
  // (0x5a745e) starts task 0x7d, Task7d_GetTrickFood. Its whileGoing
  // (0x5a25cd): with no target yet, one tile at random of the 8 round the
  // inside of the tank's gate (0x4a8a23 -> 0x410349, the tile the specialist
  // stands by, then habitatNeighbourTile 0x49e9c2: the same tank's tiles),
  // routed to ("Going to get trick food"); no tile or no route, the task is
  // over ("Stopped going to get trick food") and the treat is not given.
  // atTarget (0x5a6cb2) then plays the trick as an ordinary one (slot 0x20c).
  // ours: the specialist's tile is its inside tile (inX, inY); the tank's
  // tiles stand for the habitat grid, the swim for the move (0x422127)
  if(trick.kind==3) {
    if(!a.food) {
      const auto *trainer=world->staff.member(s.trainer);
      std::vector<std::pair<int,int>> round;
      // (the tiles the animal's step cost refuses, slot 0x164 = 0x414b13: one holding an
      // object that blocks it, 0x4149e6. measured: the show tank's tiles on its wall ring hold
      // its tank walls (Tank walls, 0x62dbc0), the ones inside none, and the treat swim went
      // to the one empty tile of the 3 x 3 by the gate, 4 swims of 4 - ours: a tile with a wall
      // of this tank on a side)
      auto onWallRing=[&](int x,int y) {
        for(const auto &[edge,piece]:world->fences.pieces()) {
          if(piece.tank!=s.tank && piece.tank2!=s.tank)continue;
          const bool mine=edge.alongX?(edge.x==x && (edge.y==y || edge.y==y+1)):(edge.y==y && (edge.x==x || edge.x==x+1));
          if(mine)return true;
        }
        return false;
      };
      if(trainer && tank)
        for(int dx=-1;dx<=1;++dx)for(int dy=-1;dy<=1;++dy) {
          const int x=static_cast<int>(std::floor(trainer->inX))+dx,y=static_cast<int>(std::floor(trainer->inY))+dy;
          if((dx || dy) && tank->tiles.count({x,y}) && !onWallRing(x,y))round.push_back({x,y});
        }
      if(round.empty()) {
        ZT_STEP("0x5a25cd","Trick food: no tile by the specialist, task over",{"animal",m->id});
        ++a.skipped;++s.tricksSkipped;++a.index;a.elapsed=0;return;
      }
      const auto pick=round[std::uniform_int_distribution<size_t>(0,round.size()-1)(animals.rng)];
      a.foodX=pick.first+0.5f;a.foodY=pick.second+0.5f;a.food=true;
      ZT_STEP("0x5a25cd","Going to get trick food: a tile of the 3 x 3 by the specialist",{"animal",m->id},{"x",pick.first},{"y",pick.second});
    }
    if(!walk({a.foodX,a.foodY})) {
      if(noRoute) {
        ZT_STEP("0x5a25cd","Stopped going to get trick food (no route)",{"animal",m->id});
        a.food=false;++a.skipped;++s.tricksSkipped;++a.index;a.elapsed=0;
      }
      return;
    }
    a.food=false;
    ZT_STEP("0x5a6cb2","Trick food: there, the trick plays as an ordinary one",{"animal",m->id});
  }
  std::string set="b"+trick.behavior;
  if(trick.kind==1) {
    const PlacedObjects::Object *object=nullptr;
    for(const auto &o:world->placedObjects.objects())if(o.nameId==trick.building && fences.exhibitAt(static_cast<int>(std::floor(o.x)),static_cast<int>(std::floor(o.y)))==s.tank){object=&o;break;}
    if(!object){++a.skipped;++s.tricksSkipped;++a.index;return;}
    set="b"+lowerShow(object->typeName)+trick.behavior+"0";
    if(!Pathfinder::arrived(m->x,m->y,object->x,object->y,1.1f)||diving()) {walk({object->x,object->y});return;}
    if(std::any_of(s.actors.begin(),s.actors.end(),[&](const Actor &other){return other.id!=a.id && other.object==object->id;}))return;
    a.object=object->id;m->building=object->id;
    // The show toys' slot is the toy itself (slotpos 0,0, facing 0;
    // cUserTeleportsInside): the trick's art draws the toy round its user -
    // the orca's beach carries the whole stage, which keeps its place
    // (cHideBuilding 0) - so the user stands exactly on it, facing as it
    // does. Anywhere in the 1.1 tiles of arriving, the art's stage shows
    // beside the real one.
    {
      m->x=object->x;m->y=object->y;
      const float angle=static_cast<float>(object->facing)*3.14159265f/4.0f;
      m->fx=std::sin(angle);m->fy=-std::cos(angle);
    }
    // A cHideBuilding toy is drawn into the trick's own art from its first
    // frame (the orca's ballplay carries the ball, its beach the whole
    // stage), and that art plays before the set's fEnterBuilding: hidden
    // from here, else two show for the first step. fExitBuilding, or the
    // trick's cancel, shows it again.
    if(auto *used=world->placedObjects.byId(object->id))
      used->showHidden=animals.infoOf(PlacedObjects::fileOf(*used)).hideBuilding;
  }
  // Roll once when the animal is ready to perform, not on every route tick.
  bool skipped=trick.kind!=3 && m->happiness<=type.skipTrickHappiness &&
    std::uniform_int_distribution<int>(0,99)(animals.rng)<type.skipTrickChance;
  if(skipped || !animals.set(*m,set)) {
    if(auto *o=world->placedObjects.byId(a.object))o->showHidden=false;
    a.object=-1;m->building=-1;++a.skipped;++s.tricksSkipped;++a.index;a.elapsed=0;return;
  }
  m->stack.clear();m->path.clear();m->pathAt=0;m->stepping=false;
  m->showTrick=true;m->showDone=false;m->swimZ=m->swimTo=static_cast<float>(fences.waterLevel(*tank));
  animals.pushSet(*m,set);trainerCue(s,trick.pre);
  ZT_STEP("0x5a66c0","Performs a show trick",{"animal",m->id},{"trick",trick.key},{"show",s.tank});
}

// zoo.exe 0x5a2f25 (Task86 whileGoing), its failure end 0x5e9280, measured in
// the running original (#301, the home tank's link taken away mid-show):
// the show flag (+0x250) is cleared, 11004 "%s is having trouble getting to
// %s." is posted (priority 2; the animal and its home tank), the task ends
// and the animal stays where it is - in the show tank, swimming about as any
// animal there. It was not sent home or crated in the 45 s watched.
void Shows::giveUpHome(Animals::Member &m,const Fences::Exhibit &home,int actual) {
  m.showTrick=m.showDone=false;
  m.path.clear();m.pathAt=0;m.stack.clear();m.stepping=false;
  if(actual>=0)m.exhibit=actual;
  post(11004,2,m.id,{m.name,home.name});
}

void Shows::cancel(int tank,const std::string &why) {
  auto *s=show(tank);if(!s || !world)return;
  if(s->phase!=Phase::Waiting)++s->cancelled;
  bool returning=false;
  for(auto &a:s->actors) {
    if(auto *o=world->placedObjects.byId(a.object))o->showHidden=false;
    a.object=-1;
    if(auto *m=world->animals.member(a.id)) {
      if(m->inside)world->animals.leaveShelter(*m);
      m->showTrick=m->showDone=false;m->stack.clear();m->path.clear();m->pathAt=0;m->stepping=false;
      const int actual=world->fences.exhibitAt(static_cast<int>(std::floor(m->x)),static_cast<int>(std::floor(m->y)));
      int linkedShow=-1,linkedHome=-1;
      const auto *home=world->fences.exhibit(a.home),*pool=world->fences.exhibit(tank);
      const bool portal=world->fences.showPortal(a.portal,linkedShow,linkedHome) && linkedShow==tank && linkedHome==a.home;
      // zoo.exe 0x5a2f25 (Task86_ReturnHomeTank whileGoing): already in its
      // home tank - "Already in home tank", the task over at once, no swim to
      // the portal. Elsewhere, the show gate to home (tankGateTo 0x59e0a9), its
      // tile across the gate (0x40fa92) at the home tank's water, routed
      // (0x4221c3, 0x422127(1, 1)); a failed route gives up at once - the show
      // flag +0x250 cleared, 11004 posted, the task over, the animal left
      // where it is (measured, #301: giveUpHome)
      if(actual==a.home) {
        m->exhibit=a.home;m->showTank=m->showHome=-1;a.stage=5;
      } else if(!m->boxed && home && pool && home->filling && pool->filling && portal) {
        m->showTank=tank;m->showHome=a.home;a.stage=3;a.elapsed=0;returning=true;
      } else if(!m->boxed && home && pool && home->filling && pool->filling && !portal) {
        // measured (#301, Task86 0x5a2f25 in the running original, the home
        // tank's link to the show tank taken away mid-show): tankGateTo
        // 0x59e0a9 gives none, so the task gives up at once - the show flag
        // +0x250 cleared, 11004 posted - and the animal stays where it is,
        // in the show tank, swimming about as any animal there; nothing sent
        // it home in the 45 s watched (no crate)
        giveUpHome(*m,*home,actual);
        m->showTank=m->showHome=-1;a.stage=5;
      } else {
        // ours: a drained tank or a capsule already closed: keep the capsule
        // closed in the show tank until the player places it into a valid home.
        if(!m->boxed)world->animals.box(m->id);
        m->showTank=m->showHome=-1;a.stage=5;
      }
    } else a.stage=5;
  }
  if(auto *m=world->staff.member(s->trainer)) {
    if(m->climbing || m->z>0.01f){m->x=m->dropX;m->y=m->dropY;}
    m->showTank=m->tank=-1;m->water=0;m->z=0;m->climbing=false;m->phase=0;
    m->path.clear();m->pathAt=0;m->anim="idle";m->workCheck=3;m->dutyArg.clear();m->dutyId=kShowOver;
  }
  releaseAudience(*s,true);s->wanted=false;s->trainer=-1;s->phase=returning?Phase::Returning:Phase::Waiting;s->clock=0;s->elapsed=0;
  if(!returning)s->actors.clear();notice(*s,why);
}

// zoo.exe keeperRemoved 0x458759: a specialist removed while it works a show
// (+0x254 set from the show's start, showStartingAnnounce 0x5a3de4, until
// it's over, 0x5a8532) - the show stops at once (showStopEvent 0x612d20:
// event 10007, which the stands treat as the show's end, 0x5a2abf)
void Shows::specialistRemoved(int id) {
  for(auto &[tank,s]:list)
    if(s.trainer==id)cancel(tank,"The show stopped: its specialist was removed.");
}

// ours: picked up off its show's platform: a show under way stops, as in update
// (zoo.exe keeperRemoved 0x458759); between two it's let go, the wait going on.
// Left the show's, it was held unseen (Staff::collect) and stood still
// wherever it was put
void Shows::specialistPickedUp(int id) {
  for(auto &[tank,s]:list) {
    if(s.trainer!=id)continue;
    if(s.phase!=Phase::Waiting){cancel(tank,"The show was cancelled: specialist or tank unavailable.");continue;}
    s.trainer=-1;
    if(auto *m=world?world->staff.member(id):nullptr) {
      m->showTank=m->tank=-1;m->water=0;m->z=0;m->climbing=false;m->phase=0;
      m->path.clear();m->pathAt=0;m->anim="idle";
    }
  }
}

void Shows::finish(Show &s) {
  s.lastScore=0;for(const auto &a:s.actors)s.lastScore+=a.score;
  ++s.completed;releaseAudience(s,false);
  s.clock=0; // (zoo.exe 0x5a86b9: the next start an interval on from the show's end)
  s.phase=Phase::Returning;s.elapsed=0;for(auto &a:s.actors)if(a.stage!=5){a.stage=3;a.elapsed=0;}
  notice(s,"The show has ended.");
  // zoo.exe 0x5a85e9 (the show's performing state, its slot 5): 11492 "The
  // show has ended in %s." as kind 4
  if(const auto *pool=world->fences.exhibit(s.tank))post(11492,4,-1,{pool->name});
}

void Shows::update(float seconds) {
  if(!world || seconds<=0)return;
  refreshIn-=seconds;const bool poll=refreshIn<=0;if(poll){refresh();refreshIn=1.0f;}
  for(auto &[id,s]:list) {
    s.elapsed+=seconds;
    audiences(s,seconds);
    if(s.phase==Phase::Returning)s.clock+=seconds;
    if(s.phase==Phase::Returning && s.trainer<0) {
      for(auto &actor:s.actors)actorStep(s,actor,seconds);
      if(std::all_of(s.actors.begin(),s.actors.end(),[](const Actor &a){return a.stage==5;})) {
        s.actors.clear();s.phase=Phase::Waiting;s.elapsed=0;
        notice(s,"Show animals have returned home.");
      }
      continue;
    }
    auto *trainer=world->staff.member(s.trainer);
    bool samePlatform=false,havePlatform=false;float safeX=0,safeY=0;
    for(const auto &[edge,p]:world->fences.pieces())if(p.gate && (p.tank==id || p.tank2==id)) {
      const auto a=sideOf(edge,false),b=sideOf(edge,true);
      const bool aIn=world->fences.exhibitAt(static_cast<int>(a.first),static_cast<int>(a.second))==id;
      const auto inside=aIn?a:b,outside=aIn?b:a;
      if(world->fences.exhibitAt(static_cast<int>(outside.first),static_cast<int>(outside.second))>=0)continue;
      havePlatform=true;safeX=outside.first;safeY=outside.second;
      // ours: the same platform is the same edge - its tile in the tank and
      // the bank the specialist stepped off (a gate moved round its corner,
      // the access walk's convex turn 0x487f34, keeps the tank tile)
      samePlatform |= trainer && std::hypot(trainer->inX-inside.first,trainer->inY-inside.second)<0.01f &&
        std::hypot(trainer->outX-outside.first,trainer->outY-outside.second)<0.01f;
    }
    if(trainer && havePlatform && !samePlatform) {
      trainer->dropX=trainer->outX=safeX;trainer->dropY=trainer->outY=safeY;
      cancel(id,"The show platform moved; the show will restart from its new platform.");continue;
    }
    // zoo.exe showWaitingTick 0x59e773, a show between two performances,
    // measured with Play original (12-22, a dolphin show every 90 s: wanted
    // at 12801, on its way to the tank at 12848, in it at 12852, the dolphin
    // sent at 12861, over at 12875, the next one due at 12965)
    if(s.phase==Phase::Waiting) {
      if(s.frequency<0){callOff(s,"Shows disabled (Never).");continue;}
      if(s.trainer>=0 && (!trainer || trainer->id==world->staff.carried))s.trainer=-1;
      const bool inPlace=s.trainer>=0 && trainerStep(s,seconds);
      const float before=std::max(1,settings.interval[std::clamp(s.frequency,0,2)])-s.clock,left=before-seconds;
      s.clock+=seconds;
      if(left<=0) {
        // Due: with its specialist in the tank (0x59f07c) it starts; without,
        // or with anything else missing, the next try is an interval on
        std::string why=ready(s);
        if(why.empty() && !inPlace)why="No marine specialist was at the show tank in time.";
        if(!why.empty() || !start(id,why))callOff(s,why);
        continue;
      }
      // Every fifth second of the last 60 (0x59ec16, the 60 at 0x6355bc): the
      // show wants a specialist and its stands open (0x59f21b: +0x1e, event
      // 10001); with one in the tank, 11490 "A marine specialist will be
      // starting a show shortly in %s." as kind 1
      if(left<=Original::showCallLead && std::floor(left/5)!=std::floor(before/5)) {
        std::string why=ready(s,false);
        if(!why.empty()){callOff(s,why);continue;}
        if(!s.wanted){s.wanted=true;notice(s,"A marine specialist will be starting a show shortly.");}
        if(inPlace)if(const auto *pool=world->fences.exhibit(id))post(11490,1,-1,{pool->name});
      }
      if(s.wanted && s.trainer<0 && poll)
        s.status="Marine specialists are busy or cannot reach the show platform.";
      else if(!s.wanted && poll){std::string why=ready(s);s.status=why.empty()?"Waiting for next show.":why;}
      continue;
    }
    const auto *tank=world->fences.exhibit(id);
    auto portals=links(id);
    bool assigned=trainer && (trainer->exhibits.empty() || std::find(trainer->exhibits.begin(),trainer->exhibits.end(),id)!=trainer->exhibits.end() ||
      std::any_of(portals.begin(),portals.end(),[&](const auto &p){return std::find(trainer->exhibits.begin(),trainer->exhibits.end(),p.second)!=trainer->exhibits.end();}));
    if(!tank || !tank->filling || world->fences.waterLevel(*tank)<=0 || portals.empty() || !assigned) {cancel(id,"The show was cancelled: linked tanks or specialist assignment unavailable.");continue;}
    if(!trainer || trainer->id==world->staff.carried || !world->fences.exhibit(id)) {cancel(id,"The show was cancelled: specialist or tank unavailable.");continue;}
    // (it climbs out as the show ends, the animals still on their way home:
    // measured, Play original 12-22 - task 0x7f with the dolphin's 0x86)
    const bool leaving=s.phase==Phase::Returning;
    bool atPlatform=trainerStep(s,seconds,leaving);
    if(s.phase==Phase::Gathering && !atPlatform) {
      if(s.elapsed>180)cancel(id,"The specialist cannot reach the show platform.");
      continue;
    }
    if(s.phase==Phase::Gathering && !s.sent) {
      // zoo.exe 0x5a3de4 (showStartingAnnounce): the animals sent out (from
      // here, the specialist on the platform), then 11491 "A show is
      // starting in %s." as kind 4
      s.sent=true;if(tank)post(11491,4,-1,{tank->name});
    }
    for(auto &actor:s.actors)actorStep(s,actor,seconds);
    if(s.phase==Phase::Gathering && std::all_of(s.actors.begin(),s.actors.end(),[](const Actor &a){return a.stage==2 || a.stage==5;})) {
      if(std::all_of(s.actors.begin(),s.actors.end(),[](const Actor &a){return a.stage==5;})){cancel(id,"No show animal could reach the tank.");continue;}
      s.phase=Phase::Performing;s.elapsed=0;notice(s,"A show is starting.");
      if(!settings.startSound.empty())Sound::get().play(settings.startSound);
    }
    else if(s.phase==Phase::Performing) {
      int count=static_cast<int>(resolved(s).size());
      if(std::all_of(s.actors.begin(),s.actors.end(),[&](const Actor &a){return a.stage==5 || a.index>=count;}))finish(s);
    }
    else if(s.phase==Phase::Returning && leaving && atPlatform) {
      trainer->showTank=trainer->tank=-1;trainer->water=0;trainer->z=0;trainer->anim="idle";
      trainer->phase=0;trainer->workCheck=3;trainer->idleLeft=1;trainer->dutyArg.clear();trainer->dutyId=kShowOver;
      world->staff.lastVisit[id]=world->staff.clock; // (its duties in the tank over, 0x49ebe7)
      s.trainer=-1; // (the animals still out go on home without it)
    }
  }
}

void Shows::audiences(Show &s,float seconds) {
  auto &guests=world->guests;
  std::map<int,int> reserved;
  std::map<int,std::set<int>> seats;
  for(const auto &g:guests.list)if(g.showTank==s.tank) {
    ++reserved[g.showStand];if(g.showSeat>=0)seats[g.showStand].insert(g.showSeat);
  }
  auto leave=[&](Guests::Guest &g) {
    --reserved[g.showStand];seats[g.showStand].erase(g.showSeat);
    if(g.showSeat>=0)if(auto *stand=world->placedObjects.byId(g.showStand))stand->visitorsNow=std::max(0,stand->visitorsNow-1);
    g.x=g.showDoorX;g.y=g.showDoorY;g.showTank=g.showStand=g.showSeat=-1;g.showZ=0;g.showExit=0;
    g.building=-1;g.hidden=false;g.path.clear();g.pathAt=0;g.need.clear();g.state=Guests::State::Walking;
    world->guests.standClear(g);
    guests.play(g,"stand",1.0f);
  };
  for(auto &g:guests.list)if(g.showTank==s.tank) {
    auto *stand=world->placedObjects.byId(g.showStand);
    if(!stand || standShow(g.showStand)!=s.tank){leave(g);continue;}
    if(g.showSeat>=0 && !guests.positionShowSeat(g,*stand,g.showSeat)){leave(g);continue;}
    if(g.showExit>0) {
      g.showExit-=seconds;
      const char *anim=g.showExit>g.showExitLength-2 || g.showExit<1?"gssit":g.showRating==0?"gsboo":"gsovat";
      if(guests.typeList[g.type].anims.count(anim) && g.anim!=anim){g.anim=anim;g.animTime=0;}
      if(g.showExit<=0)leave(g);
      continue;
    }
    if(g.showSeat<0) {
      if(!showMove(g,g.speed,seconds))continue;
      auto &occupied=seats[g.showStand];
      int slot=0;while(occupied.count(slot))++slot;
      const auto &info=guests.infoOf(PlacedObjects::fileOf(*stand));
      const int capacity=std::min(info.capacity,static_cast<int>(info.drawSlots.size()));
      if(slot>=capacity){leave(g);continue;}
      g.showDoorX=g.x;g.showDoorY=g.y;
      if(!guests.positionShowSeat(g,*stand,slot)){leave(g);continue;}
      occupied.insert(slot);g.showSeat=slot;g.state=Guests::State::Using;g.hidden=false;g.anim="gssit";g.animTime=0;
      ++s.visitors;++s.visitorsNow;++audienceStats.admitted;s.income+=s.admission;s.incomeNow+=s.admission;incomePending+=s.admission;
      stand->income+=s.admission;++stand->visitorsNow;++stand->visitorsTotal;
      // (zoo.exe 0x5a8384: its show's tank (show +0xa0, its tile +0x8c) onto
      // its visited list, guestRecordVisit 0x4a840e)
      if(const auto *tank=world->fences.exhibit(s.tank);tank&&!tank->tiles.empty())
        guests.recordVisit(g,tank->tiles.begin()->first,tank->tiles.begin()->second);
    } else if(guests.standActive(g) && g.animTime>=g.playFor) {
      world->guests.standSetNext(g); // (its trick set's next line)
    }
  }
}

// zoo.exe 0x434cca (ZTBuilding's event handler, slot 0x10): a grandstand's
// +0x19c set at its show's 10001 (0x2711, posted as the show starts -
// showWaitingTick 0x59e773) and back to 0 at 10005, 10007, 10009 (the show
// over or called off; any event once it isn't linked to that show any more)
bool Shows::standOpen(int object) const {
  const Show *s=show(standShow(object));
  return s && (s->wanted || s->phase==Phase::Gathering || s->phase==Phase::Performing);
}

// zoo.exe 0x440f0c (chooseTask 0x43a6e4 at 0x440eb7, a habitat's first stand of
// a show 0x5a2b61): every show grandstand
// whose +0x19c is over 0 (standOpen), its Manhattan tiles from the guest's
// tile plus rand() % 15 (drawn for each); the smallest, unless its show's
// tank is on the guest's visited list (0x5a2bcd); none when that's over
// maxDistToGoToShow. Then (0x5a2cd5) its goal kind "show" (+0x24e), the
// grandstand's tile its destination (slot 0x2e4) and task 0x66 to it,
// priority 4, its off-path cost cNonPathCost ([0x6393ec] into +0x230) -
// "Going to show grandstand". ours: routed to a door tile of the stand
// (doorTiles), where audiences seats it
bool Shows::pickShow(Guests::Guest &g) {
  if(!world || g.leaving || g.showTank>=0)return false;
  auto &guests=world->guests;
  const int gx=static_cast<int>(std::floor(g.x)),gy=static_cast<int>(std::floor(g.y));
  int best=-1,bestDistance=INT_MAX;
  for(const auto &[id,tank]:standLinks) {
    if(!standOpen(id))continue;
    const auto *stand=world->placedObjects.byId(id);if(!stand)continue;
    const int distance=std::abs(static_cast<int>(std::floor(stand->x))-gx)+std::abs(static_cast<int>(std::floor(stand->y))-gy)+
                       std::uniform_int_distribution<int>(0,14)(guests.rng);
    if(distance<bestDistance && !guests.visitedExhibit(g,tank)){best=id;bestDistance=distance;}
  }
  ZT_STEP("0x440f0c","A show to go to? (the nearest open grandstand, maxDistToGoToShow)",{"grandstand",best},
          {"distance",best>=0?bestDistance:-1},{"maxDistToGoToShow",maxDistToGoToShow});
  if(best<0 || bestDistance>maxDistToGoToShow)return false;
  auto *stand=world->placedObjects.byId(best);if(!stand)return false;
  const auto &objects=world->placedObjects.all();
  for(auto [x,y]:guests.doorTiles(*stand)) {
    if(!guests.fleeGround(x,y))continue; // (a path or open ground: measured, the Lab's Play original 12-26)
    const bool at=gx==x && gy==y;
    if(!at && !guests.walkTo(g,x,y,guests.typeList[g.type].speed))continue;
    if(at){g.path.clear();g.pathAt=0;}
    g.showTank=standShow(best);g.showStand=best;g.showSeat=-1;g.showExit=0;
    g.building=static_cast<int>(stand-objects.data());g.showDoorX=x+0.5f;g.showDoorY=y+0.5f;
    g.need="show";g.target=g.showTank;g.state=Guests::State::Walking;
    g.guide=-1;g.tourHeard=false;
    return true;
  }
  return false;
}

void Shows::releaseAudience(Show &s,bool cancelled) {
  for(auto &g:world->guests.list)if(g.showTank==s.tank) {
    if(!cancelled && g.showSeat>=0) {
      g.showRating=s.lastScore<=settings.badShow?0:s.lastScore<settings.goodShow?1:s.lastScore<settings.greatShow?2:3;
      world->guests.think(g,10287+g.showRating);
      g.showExitLength=g.showRating==0?6.0f:g.showRating==1?5.0f:g.showRating==2?7.0f:9.0f;
      g.showExit=g.showExitLength;g.anim="gssit";g.animTime=0;world->guests.standClear(g);
    } else {
      if(cancelled && g.showSeat>=0)world->guests.think(g,10287);
      if(g.showSeat>=0)if(auto *stand=world->placedObjects.byId(g.showStand))stand->visitorsNow=std::max(0,stand->visitorsNow-1);
      g.x=g.showDoorX;g.y=g.showDoorY;g.showTank=g.showStand=g.showSeat=-1;g.showZ=0;g.showExit=0;
      g.path.clear();g.pathAt=0;g.building=-1;g.need.clear();g.hidden=false;g.state=Guests::State::Walking;
      world->guests.standClear(g);
      world->guests.play(g,"stand",1.0f);
    }
  }
}

std::string Shows::describe() const {
  std::ostringstream out;
  static const char *phases[]={"waiting","gathering","performing","returning"};
  for(const auto &[id,s]:list) {
    out<<"Show "<<id<<" "<<phases[static_cast<int>(s.phase)]<<" species="<<s.species<<" script="<<s.script.size()
       <<" staff="<<s.trainer<<" actors="<<s.actors.size()<<" clock="<<s.clock<<" completed="<<s.completed
       <<" cancelled="<<s.cancelled<<" tricks="<<s.tricksDone<<" skipped="<<s.tricksSkipped<<" score="<<s.lastScore
       <<" visitors="<<s.visitors<<" income="<<s.income
       <<" reserved="<<std::count_if(world->animals.members().begin(),world->animals.members().end(),[&](const auto &m){return m.showTank==id;})
       <<" status="<<s.status<<"\n";
    for(const auto &a:s.actors)out<<"  animal="<<a.id<<" home="<<a.home<<" stage="<<a.stage<<" trick="<<a.index<<" score="<<a.score<<"\n";
  }
  if(list.empty())out<<"No show tanks.\n";
  return out.str();
}

std::string Shows::command(const std::vector<std::string> &w) {
  refresh();
  if(w.size()<2 || w[1]=="list")return describe();
  int id=std::atoi(w[1].c_str());auto *s=show(id);
  if(!s)return "No such show tank.\n";
  if(w.size()==2)return describe();
  const std::string &op=w[2];
  if(op=="species") {
    if(w.size()>3)return selectSpecies(id,w[3])?"Species selected.\n":"Species unavailable.\n";
    std::string out;for(const auto &file:species(id))out+=file+"\n";return out;
  }
  if(op=="portals") {
    std::ostringstream out;
    for(const auto &[edge,home]:links(id)) {
      const auto *piece=world->fences.at(edge);
      out<<"Portal home="<<home<<" x="<<edge.x<<" y="<<edge.y<<" alongX="<<edge.alongX
         <<" openFrame="<<(piece?piece->open:0)<<" art="<<(world->fences.portalType(edge)!=nullptr)<<"\n";
    }
    return out.str().empty()?"No valid connecting portal.\n":out.str();
  }
  if(op=="tricks") {
    std::ostringstream out;for(const auto &t:tricks(s->species))out<<t.key<<" id="<<t.id<<" type="<<t.kind<<" depth="<<t.depth<<" visible="<<t.visible<<" "<<unavailable(id,s->species,t)<<"\n";return out.str();
  }
  if(op=="add" && w.size()>3)return add(id,w[3])?"Trick added.\n":"Trick unavailable or script full.\n";
  if(op=="remove" && w.size()>3)return remove(id,std::atoi(w[3].c_str()))?"Trick removed.\n":"Cannot remove trick.\n";
  if(op=="frequency" && w.size()>3)return setFrequency(id,std::atoi(w[3].c_str()))?"Frequency set.\n":"Invalid frequency.\n";
  if(op=="price" && w.size()>3)return setAdmission(id,std::atof(w[3].c_str()))?"Admission set.\n":"Invalid admission.\n";
  if(op=="run"){std::string why;return start(id,why)?"Show preparation started.\n":why+"\n";}
  if(op=="cancel"){cancel(id,"Cancelled by the test console.");return "Show cancelled.\n";}
  if(op=="script") {std::string out;for(const auto &key:s->script)out+=key+"\n";return out;}
  return "shows [tank] [species [file]|tricks|add key|remove index|script|frequency 0..2|price amount|run|cancel]\n";
}

std::string Shows::snapshot(bool actors) const {
  std::ostringstream out;out<<"SHOWS3 "<<list.size()<<' '<<std::setprecision(17)<<incomePending<<' ';
  for(const auto &[id,s]:list) {
    out<<id<<' '<<std::quoted(s.species)<<' '<<s.frequency<<' '<<s.admission<<' '<<(actors?s.clock:0)<<' '
       <<s.completed<<' '<<s.cancelled<<' '<<s.lastScore<<' '<<s.tricksDone<<' '<<s.tricksSkipped<<' '<<s.visitors<<' '<<s.income<<' '
       <<s.script.size()<<' ';
    for(const auto &key:s.script)out<<std::quoted(key)<<' ';
    out<<(actors?static_cast<int>(s.phase):0)<<' '<<(actors?s.trainer:-1)<<' '<<s.elapsed<<' '<<(actors?s.actors.size():0)<<' ';
    if(actors)for(const auto &a:s.actors)
      out<<a.id<<' '<<a.home<<' '<<a.stage<<' '<<a.index<<' '<<a.score<<' '<<a.completed<<' '<<a.skipped<<' '
         <<a.portal.alongX<<' '<<a.portal.x<<' '<<a.portal.y<<' '<<a.elapsed<<' '; // The trick restarts after loading; its object is acquired again.
    const auto *trainer=actors?world->staff.member(s.trainer):nullptr;
    out<<(trainer?trainer->dropX:0)<<' '<<(trainer?trainer->dropY:0)<<' ';
    out<<s.visitorsNow<<' '<<s.visitorsLast<<' '<<s.incomeNow<<' '<<s.incomeLast<<' '
       <<s.upkeepNow<<' '<<s.upkeepLast<<' '<<s.upkeepTotal<<' '<<s.openedDay<<' ';
  }
  size_t visitors=0;if(actors)for(const auto &g:world->guests.list)if(g.showTank>=0)++visitors;
  out<<visitors<<' ';
  if(actors)for(const auto &g:world->guests.list)if(g.showTank>=0)
    out<<g.id<<' '<<g.showTank<<' '<<g.showStand<<' '<<g.showSeat<<' '<<g.showDoorX<<' '<<g.showDoorY<<' '
       <<g.showZ<<' '<<g.showExit<<' '<<g.showExitLength<<' '<<g.showRating<<' ';
  return out.str();
}
bool Shows::restore(const std::string &text) {
  clear();if(text.empty()){refresh();return true;}
  std::istringstream in(text);std::string magic;size_t count=0;in>>magic>>count>>incomePending;
  if((magic!="SHOWS2" && magic!="SHOWS3") || count>1000 || !std::isfinite(incomePending))return false;
  const bool monthly=magic=="SHOWS3"; // (SHOWS2: saved before the monthly figures)
  for(size_t i=0;i<count && in;++i) {
    Show s;size_t n=0;int phase=0;float dropX=0,dropY=0;
    in>>s.tank>>std::quoted(s.species)>>s.frequency>>s.admission>>s.clock>>s.completed>>s.cancelled>>s.lastScore>>s.tricksDone>>s.tricksSkipped>>s.visitors>>s.income>>n;
    if(n>100)return false;
    for(size_t j=0;j<n;++j){std::string key;in>>std::quoted(key);s.script.push_back(key);}
    in>>phase>>s.trainer>>s.elapsed>>n;if(phase<0 || phase>3 || n>10000)return false;s.phase=static_cast<Phase>(phase);
    s.sent=s.phase!=Phase::Waiting; // ours: a reloaded show doesn't announce itself again
    for(size_t j=0;j<n;++j) {
      Actor a;in>>a.id>>a.home>>a.stage>>a.index>>a.score>>a.completed>>a.skipped>>a.portal.alongX>>a.portal.x>>a.portal.y>>a.elapsed;
      if(a.stage<0 || a.stage>5 || a.index<0 || a.index>200 || !std::isfinite(a.elapsed))return false;
      resolved(s,&a.benefit);s.actors.push_back(a);
    }
    in>>dropX>>dropY;
    if(monthly) {
      in>>s.visitorsNow>>s.visitorsLast>>s.incomeNow>>s.incomeLast>>s.upkeepNow>>s.upkeepLast>>s.upkeepTotal>>s.openedDay;
      for(double v:{s.incomeNow,s.incomeLast,s.upkeepNow,s.upkeepLast,s.upkeepTotal,s.openedDay})if(!std::isfinite(v))return false;
    }
    if(!std::isfinite(s.admission) || !std::isfinite(s.clock) || !std::isfinite(s.elapsed) || !std::isfinite(s.income) ||
       !std::isfinite(dropX) || !std::isfinite(dropY))return false;
    s.frequency=std::clamp(s.frequency,-1,2);s.admission=std::clamp(s.admission,settings.admissionMin,settings.admissionMax);
    if(!in || list.count(s.tank))return false;
    int id=s.tank;list.emplace(id,std::move(s));auto &saved=list.at(id);
    if(saved.phase==Phase::Gathering && !planStaging(saved))return false;
    saved.wanted=saved.phase==Phase::Waiting && saved.trainer>=0;
    if(saved.phase!=Phase::Waiting || saved.wanted) {
      for(auto &a:saved.actors)if(auto *m=world->animals.member(a.id)) {
        if(a.stage==5)continue;
        m->showTank=id;m->showHome=a.home;m->showTrick=m->showDone=false;
        const auto *tank=world->fences.exhibit(m->exhibit);
        m->swimZ=m->swimTo=tank?static_cast<float>(world->fences.waterLevel(*tank)):0;
      }
      if(auto *m=world->staff.member(saved.trainer)) {
        m->showTank=id;m->dropX=m->outX=dropX;m->dropY=m->outY=dropY;
        m->phase=0;m->water=0;m->climbing=false;m->tank=id;m->z=0;
        for(const auto &[edge,p]:world->fences.pieces())if(p.gate && (p.tank==id || p.tank2==id)) {
          const auto a=sideOf(edge,false),b=sideOf(edge,true);
          const bool aInside=world->fences.exhibitAt(static_cast<int>(std::floor(a.first)),static_cast<int>(std::floor(a.second)))==id;
          const auto outside=aInside?b:a,inside=aInside?a:b;
          if(std::hypot(outside.first-dropX,outside.second-dropY)>0.1f)continue;
          m->inX=inside.first;m->inY=inside.second;break;
        }
        if(saved.phase==Phase::Gathering || (saved.wanted && std::hypot(m->x-m->inX,m->y-m->inY)>0.1f)) {
          world->staff.walkTo(m->id,static_cast<int>(std::floor(dropX)),static_cast<int>(std::floor(dropY)),world->worldMap,world->fences);
        } else if(const auto *tank=world->fences.exhibit(id)) {
          m->path.clear();m->pathAt=0;m->phase=2;
          m->x=m->inX;m->y=m->inY;
          m->z=tank->wallTop()-0.5f-world->staff.groundAt(world->worldMap,m->x,m->y);
        }
      }
    }
  }
  size_t visitors=0;in>>visitors;if(visitors>100000)return false;
  for(size_t i=0;i<visitors && in;++i) {
    int id=-1,tank=-1,stand=-1,seat=-1,rating=0;float x=0,y=0,z=0,exit=0,length=0;
    in>>id>>tank>>stand>>seat>>x>>y>>z>>exit>>length>>rating;
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)||!std::isfinite(exit)||!std::isfinite(length))return false;
    auto *g=const_cast<Guests::Guest*>(world->guests.guest(id));if(!g || !show(tank))continue;
    g->showTank=tank;g->showStand=stand;g->showSeat=seat;g->showDoorX=x;g->showDoorY=y;
    g->showZ=z;g->showExit=exit;g->showExitLength=length;g->showRating=std::clamp(rating,0,3);
    g->hidden=false;g->anim="gssit";g->state=seat<0?Guests::State::Walking:Guests::State::Using;
    if(seat>=0)if(const auto *building=world->placedObjects.byId(stand))world->guests.positionShowSeat(*g,*building,seat);
    if(seat<0)world->guests.walkTo(*g,static_cast<int>(std::floor(x)),static_cast<int>(std::floor(y)),g->speed);
  }
  if(!in)return false;
  refresh();return true;
}
