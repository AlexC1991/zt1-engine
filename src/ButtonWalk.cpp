// ours: the button walk (ZT_BUTTONS=<a saved zoo>, a --panel-shots check):
// every panel and information window of the game opened, and every button
// shown in it clicked once from that same state - with any button a click
// brings up (a tab's page) clicked in its turn. A button is listed as
// changing nothing when the click asks the game for no action, the picture
// (map and panels, the zoo paused) stays the same and so does the map's view: a button not hooked up, or
// one that rightly does nothing just then (its tab already open).
#include "World.hpp"
#include "ZooSim.hpp"
#include "ui/UiButton.hpp"
#include "ui/UiGameScreen.hpp"
#include "ui/UiLayout.hpp"

#include <cstdint>
#include <cstdio>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

int runButtonWalk(World &world, UiGameScreen &hud, const std::string &out,
                  const std::function<std::vector<std::uint32_t>()> &pixels,
                  const std::function<void(const char *)> &capture) {
  struct Shown {
    int id = 0;
    std::string name;
    SDL_Rect rect{};
    bool disabled = false, on = false, toggle = false;
  };
  auto shown = [&] {
    std::map<int, Shown> all;
    std::function<void(UiElement *)> add = [&](UiElement *e) {
      if (!e || e->isHidden())
        return;
      if (UiButton *b = dynamic_cast<UiButton *>(e); b && b->getId() && b->getLastRect().w > 0)
        all.emplace(b->getId(), Shown{b->getId(), b->getName(), b->getLastRect(), b->isDisabled(),
                                      b->isToggledOn(), b->isToggle()});
      for (UiElement *c : e->getChildren())
        add(c);
    };
    hud.forEachShownLayout([&](UiLayout *l) { add(l); });
    return all;
  };
  auto click = [&](const SDL_Rect &r) {
    Input in{};
    in.type = InputType::POSITIONED;
    in.event = InputEvent::LEFT_CLICK;
    in.position = {r.x + r.w / 2, r.y + r.h / 2};
    in.x = in.position.x;
    in.y = in.position.y;
    std::vector<Input> inputs = {in};
    const UiAction a = hud.handleInputs(inputs);
    std::vector<Input> none;
    const UiAction b = hud.handleInputs(none);
    return a != UiAction::NONE ? a : b;
  };
  auto away = [&] { // (the pointer off every button)
    Input in{};
    in.type = InputType::POSITIONED;
    in.event = InputEvent::CURSOR_MOVE;
    in.position = {400, 300};
    in.x = 400;
    in.y = 300;
    std::vector<Input> inputs = {in};
    hud.handleInputs(inputs);
  };
  auto view = [&] {
    int a = 0, b = 0, c = 0, d = 0;
    world.vertexToWindow(20, 20, a, b);
    world.vertexToWindow(40, 25, c, d);
    std::vector<int> now{a, b, c, d};
    for (const Fences::Exhibit &e : world.getFences().exhibits()) { // (a tank out of sight)
      now.push_back(e.wallSub);
      now.push_back(e.floorHeight);
    }
    now.push_back(world.carriedAnimal()); // (picked up: on the pointer)
    return now;
  };

  struct Root {
    std::string name;
    std::function<void()> open;
  };
  std::vector<Root> roots;
  roots.push_back({"sidebar", [] {}});
  for (int id : {3, 4, 8, 10, 15, 5, 7, 11, 12, 16, 18, 19, 30, 31, 35, 46, 803})
    roots.push_back({"panel " + std::to_string(id), [&hud, id] { hud.showPanel(id, ""); }});
  if (!world.getAnimals().members().empty())
    roots.push_back({"animal", [&] { hud.showAnimal(world.getAnimals().members().front().id); }});
  if (!world.getGuests().guests().empty())
    roots.push_back({"guest", [&] { hud.showGuest(world.getGuests().guests().front().id); }});
  std::set<std::string> kinds;
  for (const Staff::Member &m : world.getStaff().members()) {
    const std::string kind = world.getStaff().types()[m.type].key;
    if (!kinds.insert(kind).second)
      continue;
    if (world.getStaff().types()[m.type].kind == Staff::Kind::Helicopter)
      roots.push_back({"dinosaur recovery", [&hud, id = m.id] { hud.showDrt(id); }});
    else
      roots.push_back({"staff " + kind, [&hud, id = m.id] { hud.showStaff(id); }});
  }
  for (const Fences::Exhibit &e : world.getFences().exhibits()) {
    const std::string kind = e.show ? "show tank" : e.tank ? "tank" : "land exhibit";
    if (!e.pocket && kinds.insert(kind).second)
      roots.push_back({kind, [&hud, id = e.id] { hud.showExhibit(id); }});
  }
  int shops = 0, plain = 0;
  for (const PlacedObjects::Object &o : world.getObjects().objects())
    if (o.className == "building" && (o.price >= 0 ? shops : plain)++ < 3)
      roots.push_back({"building " + o.typeName, [&hud, id = o.id] { hud.showBuilding(id); }});

  std::ofstream rep(out + "/buttons.txt");
  int clicked = 0, dead = 0, greyed = 0;
  std::set<int> sidebar;
  for (const Root &root : roots) {
    // The state a click is made from: the window opened afresh and the
    // clicks that led there
    auto reach = [&](const std::vector<int> &path) {
      for (int k = 0; k < 12 && hud.hasDialog(); k++)
        hud.closeTopmost();
      hud.showPanel(0, "");
      for (int k = 0; k < 6 && hud.closeTopmost(); k++) {
      }
      root.open();
      away();
      pixels();
      pixels();
      for (int id : path) {
        const auto now = shown();
        const auto it = now.find(id);
        if (it == now.end())
          return false;
        click(it->second.rect);
        away();
        pixels();
        pixels();
      }
      return true;
    };
    reach({});
    const std::map<int, Shown> first = shown();
    if (root.name == "sidebar") {
      for (const auto &[id, s] : first)
        sidebar.insert(id);
    } else if ([&] {
                 for (const auto &[id, s] : first)
                   if (!sidebar.count(id))
                     return false;
                 return true;
               }()) {
      rep << root.name << ": no window" << std::endl;
      continue;
    }
    std::set<int> seen;
    std::deque<std::vector<int>> todo;
    auto queue = [&](const std::map<int, Shown> &now, const std::vector<int> &path) {
      for (const auto &[id, s] : now)
        if ((root.name == "sidebar" || !sidebar.count(id)) && seen.insert(id).second) {
          if (s.disabled) {
            rep << root.name << ": " << id << " " << s.name << " greyed" << std::endl;
            greyed++;
            continue;
          }
          std::vector<int> p = path;
          p.push_back(id);
          todo.push_back(p);
        }
    };
    queue(first, {});
    std::string file = "walk_" + root.name;
    for (char &c : file)
      if (c == ' ')
        c = '_';
    capture(file.c_str());
    while (!todo.empty()) {
      const std::vector<int> path = todo.front();
      todo.pop_front();
      const int id = path.back();
      if (!reach(std::vector<int>(path.begin(), path.end() - 1)))
        continue;
      const auto now = shown();
      const auto it = now.find(id);
      if (it == now.end())
        continue;
      const auto viewBefore = view();
      const std::vector<std::uint32_t> still = pixels(), before = pixels();
      const UiAction action = click(it->second.rect);
      const bool dialog = hud.hasDialog();
      away();
      pixels();
      const std::vector<std::uint32_t> after = pixels();
      size_t changed = 0;
      for (size_t i = 0; i < after.size() && i < before.size(); i++) // (not what moves by itself)
        changed += after[i] != before[i] && still[i] == before[i];
      const bool moved = view() != viewBefore;
      clicked++;
      const bool nothing = action == UiAction::NONE && !dialog && !moved && changed < 6;
      dead += nothing;
      rep << root.name << ": ";
      for (size_t i = 0; i + 1 < path.size(); i++)
        rep << path[i] << " > ";
      rep << id << " " << it->second.name << (nothing ? " NOTHING" : "")
          << (nothing && it->second.toggle && it->second.on ? " (already on)" : "") << " | action "
          << static_cast<int>(action) << (dialog ? " question" : "") << (moved ? " view or tank" : "") << " pixels " << changed
          << std::endl;
      if (!dialog && path.size() < 4 && root.name != "sidebar")
        queue(shown(), path);
    }
  }
  rep << "clicked " << clicked << ", nothing changed " << dead << ", greyed " << greyed << std::endl;
  SDL_Log("[Buttons] clicked %d, nothing changed %d, greyed %d", clicked, dead, greyed);
  return 0;
}
