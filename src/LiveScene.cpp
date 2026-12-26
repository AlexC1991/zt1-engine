// ours: a check. ZT_LIVE_SCENE=<script>: a test zoo built from a short
// script, run, pictured and saved shared - the same scene then played in the
// original in the Lab (Play original), to compare the two side by side.
// One command a line ('#' starts a comment):
//   guests <n>                      n guests let in at the gate
//   run <seconds>                   the zoo run, unpaused
//   frames <name> <count> <secs>    run, a picture every secs (name-NNN)
//   capture <name> / centre <x> <y>
//   obj <file> <x> <y> <facing>     an object put down (no placing rules)
//   objnear <file> path|water <x> <y>   the first spot round x, y that the
//                                   placing rules allow, its door on a path
//                                   (and by water for "water")
//   animal <ai file> <x> <y> [f]    an animal put down (female with f)
//   staff <ai file> <x> <y>         a member of staff hired there
//   exhibit <fence key> <x> <y> <w> <h> <name>   a fence (or tank wall) loop
//   path <type> <x0> <y0> <x1> <y1> a rectangle of path
//   terrain <type> <x0> <y0> <x1> <y1>  ground painted (9 fresh water)
//   fire_staff                      every member of staff let go
//   date <month 1-12> <day>         the calendar run on to that day
//   log                             where every guest, animal and staff is
//   save <file.zoo>                 saved shared, for the original
//   ui sell <x> <y>                 the bulldozer on that tile (cash after)
//   tank <x> <y> salt|fresh|drain    that tank filled or drained
//   dung|dinodung|litter <x> <y>    a pile or a piece of litter put down
//   fill <x> <y> <units>            the trash can on that tile that full
//   health <x> <y> <units>          the animal nearest there that healthy
//   wear <x> <y> x|y <life>         that side of the tile's fence that worn
#include <array>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "Research.hpp"
#include "Animals.hpp"
#include "Fences.hpp"
#include "Guests.hpp"
#include "LabTrace.hpp"
#include "PlacedObjects.hpp"
#include "Staff.hpp"
#include "World.hpp"
#include "WorldMap.hpp"
#include "ZooItems.hpp"
#include "ZooSim.hpp"
#include "ZooReader.hpp"
#include "MemoryManager.hpp"
#include <iterator>

// (the game screen's own input, given by main: "click <element id>", "panel
// <n> [arg]", "mouse <x> <y>" - false when it couldn't)
std::function<bool(const std::string &)> g_liveSceneUi;

int runLiveScene(World &world, ZooSim &sim, const std::string &script,
                 const std::function<void(const char *)> &capture,
                 const std::function<bool(const std::string &)> &save, const std::function<void(float)> &tick) {
  std::map<std::string, int> *tally = nullptr;
  std::ifstream in(script);
  if (!in) {
    SDL_Log("[LiveScene] no script %s", script.c_str());
    return 1;
  }
  static bool noKeys[SDL_SCANCODE_COUNT] = {};
  WorldMap &map = world.getMap();
  Fences &fences = world.getFences();
  Guests &guests = world.getGuests();
  Animals &animals = world.getAnimals();
  // (each step as the game's own frame does it: the world, the books and
  // calendar, and the money and news passed on - main's tick)
  auto step = [&](float seconds) {
    for (float t = 0; t < seconds; t += 0.1f)
      tick(0.1f);
  };
  step(0.5f); // (the entrance is found on the zoo's first update)
  int failures = 0, drag = 1000, lineNo = 0;
  std::string line;
  while (std::getline(in, line)) {
    lineNo++;
    if (const size_t hash = line.find('#'); hash != std::string::npos)
      line.resize(hash);
    std::istringstream words(line);
    std::string cmd;
    if (!(words >> cmd))
      continue;
    bool ok = true;
    if (cmd == "guests") {
      int n = 0;
      words >> n;
      for (int k = 0; k < n; k++)
        guests.admit(0);
    } else if (cmd == "run") {
      float s = 0;
      words >> s;
      step(s);
    } else if (cmd == "frames") {
      std::string name;
      int count = 0;
      float every = 1;
      words >> name >> count >> every;
      for (int k = 0; k < count; k++) {
        char n[160];
        std::snprintf(n, sizeof n, "%s-%03d", name.c_str(), k);
        capture(n);
        step(every);
      }
    } else if (cmd == "capture") {
      std::string name;
      words >> name;
      capture(name.c_str());
    } else if (cmd == "centre") {
      float x = 0, y = 0;
      words >> x >> y;
      world.centreOn(x, y);
    } else if (cmd == "fit") {
      // ours: whether an object could go down at a map point, and why not
      std::string file;
      float x = 0, y = 0;
      int facing = 0;
      words >> file >> x >> y >> facing;
      const Fences::Fit f = world.objectFit(file, x, y, facing);
      SDL_Log("[LiveScene] fit %s at %.3f,%.3f: %s (message %d)", file.c_str(), x, y,
              f == Fences::Fit::Ok ? "yes" : f == Fences::Fit::InTheWay ? "in the way" : "no", world.fitMessage);
    } else if (cmd == "region") {
      // ours: the tiles reached from a tile without crossing a fence or a
      // tank's wall (up to 600), their bounds, and whether it reached past the
      // zoo's wall - is a fenced area closed, and how big
      int sx = 0, sy = 0;
      words >> sx >> sy;
      std::set<std::pair<int, int>> seen{{sx, sy}};
      std::vector<std::pair<int, int>> todo{{sx, sy}};
      bool open = false;
      while (!todo.empty() && seen.size() < 600) {
        auto [x, y] = todo.back();
        todo.pop_back();
        const std::pair<int, int> next[4] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
        const Fences::Edge between[4] = {{false, x + 1, y}, {false, x, y}, {true, x, y + 1}, {true, x, y}};
        for (int k = 0; k < 4; k++) {
          if (fences.at(between[k]) || seen.count(next[k]))
            continue;
          if (!map.getTile(next[k].first, next[k].second) || !fences.insideZoo(next[k].first, next[k].second)) {
            open = true;
            continue;
          }
          seen.insert(next[k]);
          todo.push_back(next[k]);
        }
      }
      int bx0 = 1 << 30, by0 = 1 << 30, bx1 = -1, by1 = -1;
      for (auto [x, y] : seen)
        bx0 = std::min(bx0, x), by0 = std::min(by0, y), bx1 = std::max(bx1, x), by1 = std::max(by1, y);
      SDL_Log("[LiveScene] region from %d,%d: %zu tiles (%d,%d .. %d,%d)%s", sx, sy, seen.size(), bx0, by0, bx1, by1,
              seen.size() >= 600 ? " - open (600 reached)" : open ? " - reaches the zoo's edge" : " - closed");
    } else if (cmd == "show") {
      // ours: a show tank's show - the species its linked home tanks offer,
      // and the show's own species, price and tricks
      int tank = 0;
      words >> tank;
      Shows &shows = world.getShows();
      std::string offered;
      for (const std::string &s : shows.species(tank))
        offered += s + " ";
      const Shows::Show *s = shows.show(tank);
      SDL_Log("[LiveScene] show %d: offered [%s] show %s species '%s' admission %.2f tricks %zu; income %.2f / %.2f / "
              "%.2f, upkeep %.2f / %.2f / %.2f, visitors %d / %d / %d",
              tank, offered.c_str(), s ? "yes" : "no", s ? s->species.c_str() : "", s ? s->admission : 0.0,
              s ? s->script.size() : 0, s ? s->incomeNow : 0.0, s ? s->incomeLast : 0.0, s ? s->income : 0.0,
              s ? s->upkeepNow : 0.0, s ? s->upkeepLast : 0.0, s ? s->upkeepTotal : 0.0, s ? s->visitorsNow : 0,
              s ? s->visitorsLast : 0, s ? s->visitors : 0);
    } else if (cmd == "showset") {
      // (showset <tank> <income> <upkeep> <visitors>: the show tank's show
      // given the first species its home tanks offer, its first trick that
      // needs nothing, and these books, all told and this month)
      int tank = 0, visitors = 0;
      double income = 0, upkeep = 0;
      words >> tank >> income >> upkeep >> visitors;
      Shows &shows = world.getShows();
      const std::vector<std::string> offered = shows.species(tank);
      ok = !offered.empty() && shows.selectSpecies(tank, offered.front());
      if (ok) {
        bool added = false;
        for (const Shows::Trick &t : shows.tricks(offered.front()))
          if (t.kind != 3 && shows.unavailable(tank, offered.front(), t).empty() && shows.add(tank, t.key)) {
            added = true;
            break;
          }
        Shows::Show *s = shows.show(tank);
        ok = added && s;
        if (s) {
          s->income = s->incomeNow = income;
          s->upkeepTotal = s->upkeepNow = upkeep;
          s->visitors = s->visitorsNow = visitors;
        }
      }
      if (const Shows::Show *s = shows.show(tank))
        SDL_Log("[LiveScene] showset %d: species '%s' tricks %zu income %.2f upkeep %.2f visitors %d", tank,
                s->species.c_str(), s->script.size(), s->income, s->upkeepTotal, s->visitors);
    } else if (cmd == "afit") {
      // ours: whether an animal could be adopted at a map point, and why not
      std::string file;
      float x = 0, y = 0;
      int facing = 0;
      words >> file >> x >> y >> facing;
      const int type = animals.typeOfFile(file);
      const Fences::Fit f = type >= 0 ? animals.canPlace(type, x, y, map, fences, facing, animals.adoptsAsEgg(type))
                                      : Fences::Fit::Outside;
      SDL_Log("[LiveScene] afit %s at %.3f,%.3f: %s (message %d)", file.c_str(), x, y,
              f == Fences::Fit::Ok ? "yes" : f == Fences::Fit::InTheWay ? "in the way" : "no", animals.placeMessage);
    } else if (cmd == "obj") {
      std::string file;
      float x = 0, y = 0;
      int facing = 0;
      words >> file >> x >> y >> facing;
      ok = world.objectsMutable().add(file, x, y, facing);
      world.reindex();
      if (ok)
        for (auto [dx, dy] : guests.doorTiles(world.getObjects().objects().back())) {
          const MapTile *t = map.getTile(dx, dy);
          SDL_Log("[LiveScene] %s door at %d,%d: %s", file.c_str(), dx, dy,
                  map.isPath(dx, dy) ? "path" : t && (t->terrainType == 9 || t->terrainType == 10) ? "water" : "ground");
        }
    } else if (cmd == "objnear") {
      std::string file, near;
      int cx = 0, cy = 0;
      words >> file >> near >> cx >> cy;
      auto waterBy = [&](int x, int y) {
        for (int dy = -2; dy <= 2; dy++)
          for (int dx = -2; dx <= 2; dx++)
            if (const MapTile *t = map.getTile(x + dx, y + dy); t && (t->terrainType == 9 || t->terrainType == 10))
              return true;
        return false;
      };
      ok = false;
      for (int r = 0; r < 30 && !ok; r++)
        for (int dy = -r; dy <= r && !ok; dy++)
          for (int dx = -r; dx <= r && !ok; dx++) {
            if (std::max(std::abs(dx), std::abs(dy)) != r)
              continue;
            const int tx = cx + dx, ty = cy + dy;
            if ((near == "water" && !waterBy(tx, ty)) || fences.exhibitAt(tx, ty) >= 0)
              continue;
            for (float off : {0.5f, 1.0f})
              for (int facing : {0, 2, 4, 6}) {
                if (ok || world.objectFit(file, tx + off, ty + off, facing) != Fences::Fit::Ok ||
                    !world.objectsMutable().add(file, tx + off, ty + off, facing))
                  continue;
                const PlacedObjects::Object &o = world.getObjects().objects().back();
                auto doors = guests.doorTiles(o);
                bool onPath = doors.empty();
                for (auto [px, py] : doors)
                  onPath = onPath || map.isPath(px, py);
                if (onPath) {
                  ok = true;
                  SDL_Log("[LiveScene] %s at %.1f,%.1f facing %d", file.c_str(), tx + off, ty + off, facing);
                } else {
                  world.objectsMutable().remove(static_cast<int>(world.getObjects().objects().size()) - 1);
                }
              }
          }
      world.reindex();
    } else if (cmd == "animal") {
      std::string file, sex;
      float x = 0, y = 0;
      words >> file >> x >> y >> sex;
      const int type = animals.typeOfFile(file);
      // ("egg": adopted as the player does - a dinosaur comes as its egg)
      // ("baby" / "fbaby": a young one, as a birth makes it - Animals' births)
      const bool baby = sex == "baby" || sex == "fbaby";
      const int id = type >= 0 ? animals.adopt(type, sex == "f" || sex == "fbaby", x, y, map, fences, sex != "egg") : -1;
      ok = id >= 0;
      // (no crate here: one put down outside every exhibit is loose, as if
      // it had just got out)
      if (Animals::Member *m = ok ? animals.member(id) : nullptr; m && m->exhibit < 0)
        m->escaped = true;
      if (ok && baby)
        if (Animals::Member *m = animals.member(id)) {
          m->baby = true;
          m->grow = 0;
        }
    } else if (cmd == "staff") {
      std::string file;
      float x = 0, y = 0;
      words >> file >> x >> y;
      const int type = world.getStaff().typeOfFile(file);
      const int id = type >= 0 ? world.getStaff().hire(type, x, y, map, fences) : -1;
      ok = id >= 0;
      if (ok) { // (as a click puts one down: a keeper inside an exhibit starts there)
        world.getStaff().placed(id, map, fences);
        SDL_Log("[LiveScene] staff id %d", id);
      }
    } else if (cmd == "exhibit") {
      std::string key, name;
      int x = 0, y = 0, w = 0, h = 0;
      words >> key >> x >> y >> w >> h;
      std::getline(words, name);
      name.erase(0, name.find_first_not_of(' '));
      const int type = fences.typeIndex(key);
      ok = type >= 0;
      if (ok) {
        for (int k = 0; k < w; k++) {
          fences.place({true, x + k, y}, type, drag, map);
          fences.place({true, x + k, y + h}, type, drag + 1, map);
        }
        for (int k = 0; k < h; k++) {
          fences.place({false, x, y + k}, type, drag + 2, map);
          fences.place({false, x + w, y + k}, type, drag + 3, map);
        }
        drag += 4;
        for (int id : fences.updateExhibits(map, 1, 0, 1))
          fences.finishExhibit(id, name.empty() ? "Exhibit" : name, map);
        world.reindex();
        ok = fences.exhibitAt(x, y) >= 0;
        // (a tank filled with salt water, as Fill Tank does)
        if (ok)
          if (const Fences::Exhibit *e = fences.exhibit(fences.exhibitAt(x, y)); e && e->tank)
            SDL_Log("[LiveScene] tank %d floor %d: filled %d", e->id, e->floorHeight,
                    static_cast<int>(fences.fillExhibit(e->id, true)));
      }
    } else if (cmd == "tank") {
      // (tank x y salt|fresh|drain: the tank at x, y filled with that water
      // as Fill Tank does, or drained)
      int x = 0, y = 0;
      std::string how;
      words >> x >> y >> how;
      const int id = fences.exhibitAt(x, y);
      ok = id >= 0;
      if (ok && how == "drain")
        fences.drainExhibit(id);
      else if (ok)
        ok = fences.fillExhibit(id, how != "fresh");
      for (const std::string &why : fences.takeFillRefusals())
        SDL_Log("[LiveScene] tank %d not filled: %s", id, why.c_str());
      if (const Fences::Exhibit *e = ok ? fences.exhibit(id) : nullptr)
        SDL_Log("[LiveScene] tank %d %s: salt %d wallSub %d level %d", id, how.c_str(), static_cast<int>(e->salt),
                e->wallSub, fences.waterLevel(*e));
    } else if (cmd == "clear") {
      // (ours: "clear x0 y0 x1 y1" - every object but fences whose middle
      // is in the box taken away, as the bulldozer does)
      int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> x0 >> y0 >> x1 >> y1;
      PlacedObjects &objs = world.objectsMutable();
      int n = 0;
      for (int i = static_cast<int>(objs.objects().size()) - 1; i >= 0; i--) {
        const PlacedObjects::Object &o = objs.objects()[i];
        if (!o.fence && o.x >= x0 && o.x < x1 + 1 && o.y >= y0 && o.y < y1 + 1) {
          objs.remove(i);
          n++;
        }
      }
      world.reindex();
      SDL_Log("[LiveScene] cleared %d objects", n);
    } else if (cmd == "corners") {
      // (ours: "corners x0 y0 x1 y1" - each tile's four corner heights,
      // x0y0 x1y0 x0y1 x1y1, and P on a path)
      int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> x0 >> y0 >> x1 >> y1;
      for (int y = y0; y <= y1; y++) {
        std::string row;
        for (int x = x0; x <= x1; x++)
          if (const MapTile *t = map.getTile(x, y)) {
            char buf[32];
            std::snprintf(buf, sizeof buf, " %d%d%d%d%c", t->cornerHeight[CORNER_X0Y0], t->cornerHeight[CORNER_X1Y0],
                          t->cornerHeight[CORNER_X0Y1], t->cornerHeight[CORNER_X1Y1], map.isPath(x, y) ? 'P' : ' ');
            row += buf;
          }
        SDL_Log("[LiveScene] corners %3d%s", y, row.c_str());
      }
    } else if (cmd == "tiles") {
      // (ours: "tiles x0 y0 x1 y1" - a text map of the box: ' ' outside the
      // zoo, P a path, E an exhibit's, o an object's middle, else the
      // tile's height (last digit; / when its corners differ))
      int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> x0 >> y0 >> x1 >> y1;
      std::set<std::pair<int, int>> held;
      for (const PlacedObjects::Object &o : world.getObjects().objects())
        if (!o.fence)
          held.insert({static_cast<int>(std::floor(o.x)), static_cast<int>(std::floor(o.y))});
      for (int y = y0; y <= y1; y++) {
        std::string row;
        for (int x = x0; x <= x1; x++) {
          const MapTile *t = map.getTile(x, y);
          char c = '?';
          if (!t)
            c = '#';
          else if (!fences.insideZoo(x, y))
            c = ' ';
          else if (map.isPath(x, y))
            c = 'P';
          else if (fences.exhibitAt(x, y) >= 0)
            c = 'E';
          else if (held.count({x, y}))
            c = 'o';
          else if (t->cornerHeight[0] != t->cornerHeight[1] || t->cornerHeight[0] != t->cornerHeight[2] ||
                   t->cornerHeight[0] != t->cornerHeight[3])
            c = '/';
          else
            c = static_cast<char>('0' + ((t->height % 10) + 10) % 10);
          row += c;
        }
        SDL_Log("[LiveScene] tiles %3d %s", y, row.c_str());
      }
    } else if (cmd == "wall") {
      // (ours: "wall x y units" - the tank at x, y's walls raised (or
      // lowered) that many steps, as its wall arrows do)
      int x = 0, y = 0, units = 0;
      words >> x >> y >> units;
      const int id = fences.exhibitAt(x, y);
      ok = id >= 0;
      if (ok)
        fences.adjustWall(id, units);
      for (int i = 0; ok && i < 40; i++)
        fences.update(1.0f);
      if (const Fences::Exhibit *e = ok ? fences.exhibit(id) : nullptr)
        SDL_Log("[LiveScene] tank %d walls: wallSub %d", id, e->wallSub);
    } else if (cmd == "filter") {
      // (filter <file> x y: a tank filter, its top-left tile there)
      std::string file;
      int x = 0, y = 0;
      words >> file >> x >> y;
      ok = fences.selectFilter(file) && fences.placeFilter(x, y, map);
      world.reindex();
    } else if (cmd == "path") {
      std::string type;
      int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> type >> x0 >> y0 >> x1 >> y1;
      for (int y = std::min(y0, y1); y <= std::max(y0, y1); y++)
        for (int x = std::min(x0, x1); x <= std::max(x0, x1); x++)
          map.setPath(x, y, type);
      map.touch();
      world.reindex();
    } else if (cmd == "terrain") {
      int type = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> type >> x0 >> y0 >> x1 >> y1;
      for (int y = std::min(y0, y1); y <= std::max(y0, y1); y++)
        for (int x = std::min(x0, x1); x <= std::max(x0, x1); x++)
          if (MapTile *t = map.getTileMutable(x, y))
            t->terrainType = static_cast<uint8_t>(type);
      map.touch();
      world.reindex();
    } else if (cmd == "height") {
      int h = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> h >> x0 >> y0 >> x1 >> y1;
      for (int y = std::min(y0, y1); y <= std::max(y0, y1); y++)
        for (int x = std::min(x0, x1); x <= std::max(x0, x1); x++)
          if (MapTile *t = map.getTileMutable(x, y)) {
            t->height = h;
            for (int c = 0; c < 4; c++)
              t->cornerHeight[c] = h;
          }
      // (each edge's side code made again, as the terrain tools do: the
      // original goes by them)
      for (int y = std::min(y0, y1) - 1; y <= std::max(y0, y1) + 1; y++)
        for (int x = std::min(x0, x1) - 1; x <= std::max(x0, x1) + 1; x++)
          map.updateSideCodes(x, y);
      map.touch();
      world.reindex();
    } else if (cmd == "fire_staff") {
      std::vector<int> ids;
      for (const Staff::Member &m : world.getStaff().members())
        ids.push_back(m.id);
      for (int id : ids)
        world.getStaff().fire(id);
    } else if (cmd == "date") {
      int month = 1, day = 1;
      words >> month >> day;
      for (int k = 0; k < 400 && !(sim.month() + 1 == month && sim.dayOfMonth() == day); k++)
        sim.update(ZooSim::kSecondsPerDay);
      ok = sim.month() + 1 == month && sim.dayOfMonth() == day;
    } else if (cmd == "trace") {
      // (trace: every traced step from now counted by its zoo.exe address
      // and what it is; tally: the counts, most first)
      static std::map<std::string, int> *steps = new std::map<std::string, int>();
      steps->clear();
      LabTrace::on = true;
      LabTrace::sink = [](const LabTrace::Step &st) {
        if (!st.enter && st.what)
          (*steps)[std::string(st.zoo ? st.zoo : "") + " " + st.what]++;
      };
      tally = steps;
    } else if (cmd == "follow") {
      // (follow <kind> <id> [zoo address]: every traced step of that one -
      // an animal, guest or staff member - logged with its values, or only
      // the steps of that zoo.exe address)
      static std::string kind, only;
      static int who = -1;
      kind.clear(), only.clear();
      words >> kind >> who >> only;
      LabTrace::on = true;
      LabTrace::sink = [](const LabTrace::Step &st) {
        if (st.enter || !st.what)
          return;
        const LabTrace::Who w = LabTrace::who();
        if (!w.kind || kind != w.kind || w.id != who || (!only.empty() && only != (st.zoo ? st.zoo : "")))
          return;
        std::string line = std::string(st.zoo ? st.zoo : "") + " " + st.what + ":";
        for (const LabTrace::Val &v : st.vals) {
          char buf[96];
          if (v.isText)
            std::snprintf(buf, sizeof buf, " %s=%s", v.name, v.text.c_str());
          else if (!std::isnan(v.from))
            std::snprintf(buf, sizeof buf, " %s=%g->%g", v.name, v.from, v.to);
          else
            std::snprintf(buf, sizeof buf, " %s=%g", v.name, v.to);
          line += buf;
        }
        SDL_Log("[Follow] %s", line.c_str());
      };
    } else if (cmd == "ui") {
      std::string rest;
      std::getline(words, rest);
      ok = g_liveSceneUi && g_liveSceneUi(rest);
    } else if (cmd == "books") {
      // ours: (books: the date, the cash and each Income / Expenses line
      // summed over every month kept, to compare with the original's
      // lifetime books, gameMgr+0x10+0x10d4)
      std::array<double, ZooSim::LineCount> sum{};
      for (const ZooSim::Month &m : sim.history())
        for (int k = 0; k < ZooSim::LineCount; k++)
          sum[k] += m.lines[k];
      SDL_Log("[LiveScene] books day %.3f (%d/%d) cash %.2f admissions %.0f admission %.2f donations %.2f concessions "
              "%.2f shows %.2f recycling %.2f construction %.2f animals %.2f upkeep %.2f wages %.2f research %.2f "
              "marketing %.2f guests %zu members %d rating %.1f",
              sim.today(), sim.month() + 1, sim.dayOfMonth(), sim.cash(), sum[0], sum[1], sum[2], sum[3], sum[4], sum[5],
              sum[6], sum[7], sum[8], sum[9], sum[10], sum[11], guests.guests().size(), guests.members, sim.rating());
    } else if (cmd == "tally") {
      std::vector<std::pair<int, std::string>> rows;
      if (tally)
        for (const auto &[k, n] : *tally)
          rows.push_back({n, k});
      std::sort(rows.rbegin(), rows.rend());
      for (const auto &[n, k] : rows)
        SDL_Log("[LiveScene] step %6d  %s", n, k.c_str());
    } else if (cmd == "log") {
      for (const Guests::Guest &g : guests.guests())
        if (g.x > -999)
          SDL_Log("[LiveScene] guest %u at %.2f,%.2f state %d anim %s leaving %d happy %d need '%s' route %zu/%zu to %d,%d needs %.0f %.0f %.0f %.0f",
                  g.id, g.x, g.y, static_cast<int>(g.state), g.anim.c_str(), static_cast<int>(g.leaving),
                  static_cast<int>(g.happiness), g.need.c_str(), g.pathAt, g.path.size(),
                  g.path.empty() ? -1 : g.path.back().first, g.path.empty() ? -1 : g.path.back().second, g.hunger,
                  g.thirst, g.tired, g.bathroom);
      double gSum = 0, aSum = 0;
      int gN = 0;
      for (const Guests::Guest &g : guests.guests())
        if (g.x > -999)
          gSum += g.happiness, gN++;
      for (const Animals::Member &m : animals.members()) {
        SDL_Log("[LiveScene] animal %d %s at %.2f,%.2f anim %s happy %d hunger %d energy %d health %d exhibit %d%s speed %.3f "
                "move %s set %s line %s mood %s building %d%s", m.id,
                m.name.c_str(), m.x, m.y, m.anim.c_str(), static_cast<int>(std::lround(m.happiness)),
                static_cast<int>(m.hunger), static_cast<int>(m.energy), static_cast<int>(m.health), m.exhibit, m.escaped ? " escaped" : "",
                m.speed, m.moveAnim.c_str(), m.stack.empty() ? "-" : m.stack.back().first.c_str(),
                animals.currentLine(m).c_str(), m.stack.empty() ? "-" : m.stack.front().first.c_str(), m.building,
                m.inside ? " inside" : "");
        aSum += m.happiness;
      }
      for (const Fences::Exhibit &e : fences.exhibits())
        SDL_Log("[LiveScene] exhibit %d '%s' happiness %d suitability %d water %.2f purity %.1f", e.id, e.name.c_str(),
                animals.exhibitHappiness(e.id), animals.exhibitSuitability(e.id), e.water, e.purity);
      {
        // (the totals read the same way in the original, its memory: guests'
        // +0x2b0 hunger, +0x2b8 thirst, +0x2c0 energy, +0x2c8 bathroom, litter
        // in hand, and the zoo's litter and dung)
        double hu = 0, th = 0, ti = 0, ba = 0;
        int n = 0, trash = 0, held = 0;
        for (const Guests::Guest &g : guests.guests())
          if (g.x > -999) {
            hu += g.hunger, th += g.thirst, ti += g.tired, ba += g.bathroom, n++;
            trash += g.trash ? 1 : 0;
            for (uint32_t it : g.inventory)
              held += it ? 1 : 0;
          }
        ZooItems &items = world.getItems();
        const size_t litter = items.ofKind(ZooItems::Kind::Litter).size(),
                     dung = items.ofKind(ZooItems::Kind::Dung).size(),
                     food = items.ofKind(ZooItems::Kind::Food).size();
        double ah = 0, af = 0, aH = 0;
        for (const Animals::Member &m : animals.members())
          ah += m.hunger, aH += m.health;
        (void)af;
        const size_t na = std::max<size_t>(1, animals.members().size());
        SDL_Log("[LiveScene] totals date %d/%d cash %.0f guests %d hunger %.1f thirst %.1f tired %.1f bathroom %.1f "
                "trash-in-hand %d items-held %d litter %zu dung %zu food %zu animal-hunger %.1f animal-health %.1f",
                sim.month() + 1, sim.dayOfMonth(), sim.cash(), n, n ? hu / n : 0.0, n ? th / n : 0.0, n ? ti / n : 0.0,
                n ? ba / n : 0.0, trash, held, litter, dung, food, ah / na, aH / na);
      }
      SDL_Log("[LiveScene] date %d/%d, guests %d happy %.1f on average, animals %zu happy %.1f on average, zoo rating %.1f",
              sim.month() + 1, sim.dayOfMonth(), gN, gN ? gSum / gN : 0.0, animals.members().size(),
              animals.members().empty() ? 0.0 : aSum / animals.members().size(), sim.rating());
      for (const Staff::Member &m : world.getStaff().members())
        SDL_Log("[LiveScene] staff %d %s at %.2f,%.2f job %d duty %d '%s' visit %d", m.id, m.name.c_str(), m.x, m.y,
                static_cast<int>(m.job), m.dutyId, m.dutyArg.c_str(), m.visit);
    } else if (cmd == "info") {
      int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1, paths = 0;
      for (int y = 0; y < map.getHeight(); y++)
        for (int x = 0; x < map.getWidth(); x++) {
          if (fences.insideZoo(x, y))
            x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
          paths += map.isPath(x, y);
        }
      int ex = -1, ey = -1;
      guests.entrance(ex, ey);
      SDL_Log("[LiveScene] map %d x %d, zoo %d,%d .. %d,%d, entrance %d,%d, %d path tiles, %zu exhibits", map.getWidth(),
              map.getHeight(), x0, y0, x1, y1, ex, ey, paths, fences.exhibits().size());
      {
        std::string counters;
        for (const auto &[key, count] : world.mapReader().getNameCounters())
          counters += " " + key + "=" + std::to_string(count);
        SDL_Log("[LiveScene] the map's name counters:%s", counters.c_str());
      }
      for (const Fences::Exhibit &e : fences.exhibits()) {
        int bx0 = 1 << 30, by0 = 1 << 30, bx1 = -1, by1 = -1;
        for (auto [x, y] : e.tiles)
          bx0 = std::min(bx0, x), by0 = std::min(by0, y), bx1 = std::max(bx1, x), by1 = std::max(by1, y);
        SDL_Log("[LiveScene] exhibit %d '%s' tank %d tiles %zu (%d,%d .. %d,%d) floor %d water %.2f", e.id,
                e.name.c_str(), static_cast<int>(e.tank), e.tiles.size(), bx0, by0, bx1, by1, e.floorHeight, e.water);
        std::string walls;
        for (auto [x, y] : e.tiles)
          for (auto [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            if (e.tiles.count({x + dx, y + dy}))
              continue;
            const Fences::Edge edge = dx ? Fences::Edge{false, std::max(x, x + dx), y} : Fences::Edge{true, x, std::max(y, y + dy)};
            const Fences::Piece *p = fences.at(edge);
            if (!p || !fences.types()[p->type].tank)
              walls += " " + std::string(p ? fences.types()[p->type].key : "none") + "@" + std::to_string(edge.x) + "," +
                       std::to_string(edge.y) + (edge.alongX ? "x" : "y");
          }
        SDL_Log("[LiveScene]   walls:%s", walls.c_str());
      }
      for (int y = y0; y <= y1; y += 1) {
        std::string row;
        for (int x = x0; x <= x1; x++)
          row += !fences.insideZoo(x, y) ? ' ' : map.isPath(x, y) ? '#' : fences.exhibitAt(x, y) >= 0 ? 'E'
                 : map.getTile(x, y) && (map.getTile(x, y)->terrainType == 9 || map.getTile(x, y)->terrainType == 10) ? '~' : '.';
        SDL_Log("[LiveScene] row %3d %s", y, row.c_str());
      }
    } else if (cmd == "route") {
      int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> x0 >> y0 >> x1 >> y1;
      std::vector<std::pair<int, int>> route;
      ok = guests.testRoute(x0, y0, x1, y1, route);
      SDL_Log("[LiveScene] guest route %d,%d to %d,%d: %d, %zu steps", x0, y0, x1, y1, static_cast<int>(ok), route.size());
      for (auto [tx, ty] : {std::pair{x0, y0}, std::pair{x1, y1}})
        if (const MapTile *t = map.getTile(tx, ty))
          SDL_Log("[LiveScene]   tile %d,%d height %d corners %d/%d/%d/%d path %d", tx, ty, t->height, t->cornerHeight[0],
                  t->cornerHeight[1], t->cornerHeight[2], t->cornerHeight[3], static_cast<int>(map.isPath(tx, ty)));
    } else if (cmd == "guesthappy") {
      // (guesthappy <v>: every guest in the zoo at that happiness - a test
      // save with the guests' goal met)
      float v = 0;
      words >> v;
      std::vector<int> ids;
      for (const Guests::Guest &g : guests.guests())
        ids.push_back(g.id);
      for (int id : ids)
        if (Guests::Guest *g = guests.guest(id))
          g->happiness = v;
    } else if (cmd == "researchdone") {
      // (researchdone <name id>: that research program finished - ours, a
      // test's shortcut past the months of funding it takes)
      int nameId = 0;
      words >> nameId;
      ok = false;
      for (ResearchBranch &b : Research::get().branches())
        for (ResearchCategory &c : b.categories)
          for (ResearchProgram &p : c.programs)
            if (p.nameId == nameId) {
              p.progress = p.cost;
              p.done = ok = true;
            }
    } else if (cmd == "animalhappy") {
      // (animalhappy <v>: every animal at that happiness - the original's
      // memPoke of each animal's +0x2a8, to hold a happiness goal met)
      float v = 0;
      words >> v;
      std::vector<int> ids;
      for (const Animals::Member &m : animals.members())
        ids.push_back(m.id);
      for (int id : ids)
        if (Animals::Member *m = animals.member(id))
          m->happiness = v;
    } else if (cmd == "happy") {
      // (happy: the guests' and animals' average happiness, the guests at
      // -100, afraid and fleeing - the original's memAvg of +0x2a8)
      double gSum = 0, aSum = 0;
      int gN = 0, bottom = 0, afraid = 0, fleeing = 0;
      for (const Guests::Guest &g : guests.guests())
        if (g.x > -999) {
          gSum += g.happiness, gN++;
          bottom += g.happiness <= -100 ? 1 : 0;
          afraid += g.sawEscape ? 1 : 0;
          fleeing += g.state == Guests::State::Fleeing ? 1 : 0;
        }
      for (const Animals::Member &m : animals.members())
        aSum += m.happiness;
      SDL_Log("[LiveScene] happy guests %d avg %.2f at-100 %d afraid %d fleeing %d animals avg %.2f escaped %d", gN,
              gN ? gSum / gN : 0.0, bottom, afraid, fleeing,
              animals.members().empty() ? 0.0 : aSum / animals.members().size(), animals.escapedCount());
    } else if (cmd == "openfence") {
      // (openfence <name>: one piece of the fence round the exhibit of the
      // first animal whose name holds it taken away, as the bulldozer does -
      // World::removeFence; not its gate)
      std::string want, where;
      words >> want >> where;
      // ("path": the piece whose outside tile is nearest a path, the side
      // guests walk by)
      const bool byPath = where == "path";
      int ex = -1;
      for (const Animals::Member &m : animals.members())
        if (m.name.find(want) != std::string::npos && m.exhibit >= 0) {
          ex = m.exhibit;
          break;
        }
      ok = false;
      if (const Fences::Exhibit *e = ex >= 0 ? fences.exhibit(ex) : nullptr; e && byPath) {
        Fences::Edge best{};
        int bestD = 1 << 30;
        for (auto [x, y] : e->tiles)
          for (const Fences::Edge &edge : {Fences::Edge{true, x, y}, Fences::Edge{true, x, y + 1}, Fences::Edge{false, x, y},
                                           Fences::Edge{false, x + 1, y}}) {
            const Fences::Piece *p = fences.at(edge);
            if (!p || p->gate)
              continue;
            const int nx = edge.alongX ? x : (edge.x == x ? x - 1 : x + 1), ny = edge.alongX ? (edge.y == y ? y - 1 : y + 1) : y;
            if (e->tiles.count({nx, ny}))
              continue;
            for (int r = 0; r < 6 && r * r < bestD; r++)
              for (int dy = -r; dy <= r; dy++)
                for (int dx = -r; dx <= r; dx++)
                  if (map.isPath(nx + dx, ny + dy) && dx * dx + dy * dy < bestD) {
                    bestD = dx * dx + dy * dy;
                    best = edge;
                  }
          }
        if (bestD < (1 << 30)) {
          SDL_Log("[LiveScene] openfence %s by the path: %d,%d%s taken away", want.c_str(), best.x, best.y, best.alongX ? "x" : "y");
          world.removeFence(best);
          ok = true;
        }
      } else if (const Fences::Exhibit *e = ex >= 0 ? fences.exhibit(ex) : nullptr)
        for (auto [x, y] : e->tiles) {
          for (const Fences::Edge &edge : {Fences::Edge{true, x, y}, Fences::Edge{true, x, y + 1}, Fences::Edge{false, x, y},
                                           Fences::Edge{false, x + 1, y}})
            if (const Fences::Piece *p = fences.at(edge); p && !p->gate) {
              const int nx = edge.alongX ? x : (edge.x == x ? x - 1 : x + 1), ny = edge.alongX ? (edge.y == y ? y - 1 : y + 1) : y;
              if (e->tiles.count({nx, ny}))
                continue;
              SDL_Log("[LiveScene] openfence %s: %d,%d%s taken away", want.c_str(), edge.x, edge.y, edge.alongX ? "x" : "y");
              world.removeFence(edge);
              ok = true;
              break;
            }
          if (ok)
            break;
        }
    } else if (cmd == "pick") {
      // (pick vx vy: the window pixel of a tile corner, and the map point
      // the mouse there and a pixel round it picks)
      int vx = 0, vy = 0;
      words >> vx >> vy;
      int px = 0, py = 0;
      world.vertexToWindow(vx, vy, px, py);
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          float wx = 0, wy = 0;
          world.pick(px + dx, py + dy, wx, wy);
          SDL_Log("[LiveScene] pick corner %d,%d at %d,%d%+d%+d -> %.4f,%.4f tile %d,%d", vx, vy, px, py, dx, dy, wx,
                  wy, static_cast<int>(std::floor(wx)), static_cast<int>(std::floor(wy)));
        }
    } else if (cmd == "hold") {
      // ours: (hold file x y [facing]: the object bought and held with the
      // mouse over that map point - on a tank's water, its surface - its
      // preview shown for a capture; hold off puts it down)
      std::string file;
      words >> file;
      if (file == "off") {
        world.setObjectTool("", 0, 0);
        world.hoverOff();
      } else {
        float x = 0, y = 0;
        int facing = 0;
        words >> x >> y >> facing;
        float h = 0;
        if (const MapTile *t = map.getTile(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))))
          h = t->cornerHeight[0];
        const int on = fences.exhibitAt(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)));
        if (const Fences::Exhibit *e = on >= 0 ? fences.exhibit(on) : nullptr)
          if (e->tank)
            h = e->level > -1e8f ? e->level : e->floorHeight + fences.waterLevel(*e);
        world.setObjectTool(file, 0, facing);
        int px = 0, py = 0;
        world.pointToWindow(x, y, h, px, py);
        world.mouseMove(px, py);
        ok = world.objectGhostShown();
        SDL_Log("[LiveScene] hold %s over %.2f,%.2f (window %d,%d): %s at %.3f,%.3f, %s (message %d)", file.c_str(), x,
                y, px, py, ok ? "shown" : "not shown", world.ghostXOf(), world.ghostYOf(),
                world.ghostFits() ? "fits" : "doesn't fit", world.fitMessage);
      }
    } else if (cmd == "dung" || cmd == "dinodung" || cmd == "litter") {
      float x = 0, y = 0;
      words >> x >> y;
      const int in = fences.exhibitAt(static_cast<int>(x), static_cast<int>(y));
      ok = (cmd == "litter" ? world.getItems().add(ZooItems::Kind::Litter, in, x, y)
                            : world.getItems().addDung(in, x, y, cmd == "dinodung", 0)) >= 0;
    } else if (cmd == "fill") {
      int x = 0, y = 0, units = 0;
      words >> x >> y >> units;
      ok = false;
      for (PlacedObjects::Object &o : const_cast<std::vector<PlacedObjects::Object> &>(world.getObjects().objects()))
        if (o.trashCan && static_cast<int>(o.x) == x && static_cast<int>(o.y) == y)
          o.fill = units, ok = true;
    } else if (cmd == "health") {
      float x = 0, y = 0, units = 0, best = 1e9f;
      words >> x >> y >> units;
      int near = -1;
      for (const Animals::Member &m : animals.members())
        if (const float d = std::hypot(m.x - x, m.y - y); d < best)
          best = d, near = m.id;
      if (Animals::Member *m = animals.member(near))
        m->health = units;
      ok = near >= 0;
    } else if (cmd == "wear") {
      int x = 0, y = 0;
      std::string along;
      float life = 1;
      words >> x >> y >> along >> life;
      const Fences::Edge e{along == "x", x, y};
      ok = fences.at(e) != nullptr;
      if (ok)
        fences.setLife(e, life);
    } else if (cmd == "fences") {
      int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> x0 >> y0 >> x1 >> y1;
      for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
          for (const Fences::Edge &e : {Fences::Edge{false, x, y}, Fences::Edge{true, x, y}})
            if (const Fences::Piece *p = fences.at(e))
              SDL_Log("[LiveScene] fence %s at %d,%d%s gate %d owner %d,%d side %d", fences.types()[p->type].key.c_str(),
                      e.x, e.y, e.alongX ? "x" : "y", static_cast<int>(p->gate), p->ownerX, p->ownerY, p->facing);
    } else if (cmd == "rating") {
      // (rating: each exhibit rated afresh, every traced part of its animals'
      // rating logged - the parts 0x415dd7 sums)
      auto keep = LabTrace::sink;
      const bool wasOn = LabTrace::on;
      LabTrace::on = true;
      LabTrace::sink = [](const LabTrace::Step &st) {
        if (st.enter || !st.what || std::string(st.what).find("rating") == std::string::npos)
          return;
        std::string line = std::string(st.zoo ? st.zoo : "") + " " + st.what + ":";
        for (const LabTrace::Val &v : st.vals) {
          char buf[96];
          if (v.isText)
            std::snprintf(buf, sizeof buf, " %s=%s", v.name, v.text.c_str());
          else
            std::snprintf(buf, sizeof buf, " %s=%g", v.name, v.to);
          line += buf;
        }
        SDL_Log("[LiveScene] %s", line.c_str());
      };
      animals.markDirty();
      for (const Fences::Exhibit &e : fences.exhibits())
        SDL_Log("[LiveScene] exhibit %d suitability %d", e.id, animals.exhibitSuitability(e.id));
      LabTrace::sink = keep;
      LabTrace::on = wasOn;
    } else if (cmd == "objects") {
      // (objects x0 y0 x1 y1: each object whose middle is in the box, and
      // each tile's quarter mask as the world's index has it)
      int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      words >> x0 >> y0 >> x1 >> y1;
      for (const PlacedObjects::Object &o : world.getObjects().objects())
        if (o.x >= x0 && o.x < x1 + 1 && o.y >= y0 && o.y < y1 + 1)
          SDL_Log("[LiveScene] object %s/%s at %.2f,%.2f facing %d%s", o.subClass.c_str(), o.typeName.c_str(), o.x, o.y,
                  o.facing, o.fence ? " (fence)" : "");
      for (int y = y0; y <= y1; y++) {
        std::string row;
        for (int x = x0; x <= x1; x++)
          row += " " + std::to_string(world.getIndex().quarterMask(x, y));
        SDL_Log("[LiveScene] quarters row %d from %d:%s", y, x0, row.c_str());
      }
    } else if (cmd == "readback") {
      // (readback <file>: a saved zoo's original part read as the original
      // reads it - each animal's stored happiness and needs)
      std::string file;
      words >> file;
      std::ifstream f(file, std::ios::binary);
      std::vector<char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      AssetBuffer buf;
      buf.data = bytes.data();
      buf.size = bytes.size();
      ZooReader z;
      ok = !bytes.empty() && z.load(buf);
      if (ok)
        SDL_Log("[LiveScene] readback marketing level %d scenario '%s' goal states %d", z.getMarketing(),
                z.getScenarioName().c_str(), static_cast<int>(z.getGoalStates().size()));
      if (ok) {
        std::string states;
        for (int32_t s : z.getGoalStates())
          states += std::to_string(s) + " ";
        SDL_Log("[LiveScene] readback states %s", states.c_str());
        // (each guest's recent kinds seen, +0x278: how many have any)
        int guests = 0, seen = 0;
        std::string first;
        for (const ZooReader::ZooObject &o : z.getObjects())
          if (o.className == "guests") {
            guests++;
            if (o.guest.attacked)
              SDL_Log("[LiveScene] readback guest %u attacked", o.id);
            if (!o.guest.seen.empty() && seen++ == 0)
              for (uint32_t id : o.guest.seen)
                first += std::to_string(id) + " ";
          }
        SDL_Log("[LiveScene] readback guests %d, %d with recent kinds seen (first: %s)", guests, seen, first.c_str());
        // (readback <file> <type>: that type's records, class and subclass)
        std::string only;
        words >> only;
        if (!only.empty())
          for (const ZooReader::ZooObject &o : z.getObjects())
            if (o.typeName == only || o.subClass == only)
              SDL_Log("[LiveScene] readback %s: class '%s' subclass '%s' decoded %d at %.2f,%.2f", only.c_str(),
                      o.className.c_str(), o.subClass.c_str(), static_cast<int>(o.decoded), o.x / 64.0, o.y / 64.0);
        // (each show: its interval and next start on the AI clock, 0x4f2947)
        for (const ZooReader::Habitat &h : z.getHabitats())
          if (h.show)
            SDL_Log("[LiveScene] readback show %u: interval %d next %u, AI clock %u (next - clock %lld)", h.showId,
                    h.showInterval, h.showNext, z.getAiTicks(),
                    static_cast<long long>(h.showNext) - static_cast<long long>(z.getAiTicks()));
        // (the birds, each as the original reads it: its type, place in 64ths)
        for (const ZooReader::ZooObject &o : z.getObjects())
          if (o.className == "ambient")
            SDL_Log("[LiveScene] readback bird %s at %.2f,%.2f z %d", o.typeName.c_str(), o.x / 64.0, o.y / 64.0, o.z);
      }
      if (ok)
        for (const ZooReader::ZooObject &o : z.getObjects())
          if (o.className == "animals")
            SDL_Log("[LiveScene] readback %s id %u happy %d hunger %d health %d energy %d checks %d %d %d %d %d %d %d",
                    o.typeName.c_str(), o.id, o.animal.happiness, o.animal.hunger, o.animal.health, o.animal.energy,
                    o.animal.checks[0], o.animal.checks[1], o.animal.checks[2], o.animal.checks[3], o.animal.checks[4],
                    o.animal.checks[5], o.animal.checks[6]);
    } else if (cmd == "save") {
      std::string file;
      words >> file;
      ok = save(file);
    } else {
      ok = false;
    }
    SDL_Log("[LiveScene] line %d: %s - %s", lineNo, line.c_str(), ok ? "ok" : "FAILED");
    failures += !ok;
  }
  SDL_Log("[LiveScene] done, %d failed", failures);
  return failures ? 1 : 0;
}
