#include "Goals.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>

#include "IniReader.hpp"
#include "LangText.hpp"
#include "ResourceManager.hpp"

namespace {
std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}
std::string trim(const std::string &s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
// (a key left empty, as "targb=", reads as 0)
int num(IniReader *ini, const std::string &sec, const std::string &key) {
  std::string v = trim(ini->get(sec, key));
  return v.empty() ? 0 : std::atoi(v.c_str());
}
// A normal goal's section
Goals::Goal readGoal(IniReader *ini, const std::string &file, const std::string &sec) {
  Goals::Goal g;
  g.name = sec;
  g.file = file;
  g.rulea = num(ini, sec, "rulea");
  g.ruleb = num(ini, sec, "ruleb");
  g.type = num(ini, sec, "type");
  g.value = num(ini, sec, "value");
  g.arga = num(ini, sec, "arga");
  g.argb = num(ini, sec, "argb");
  g.sticky = num(ini, sec, "sticky") != 0;
  g.optional = num(ini, sec, "optional") != 0;
  g.text = num(ini, sec, "text");
  g.hidden = num(ini, sec, "hidden") != 0 || !g.text;
  g.trulea = num(ini, sec, "trulea");
  g.truleb = num(ini, sec, "truleb");
  g.targa = num(ini, sec, "targa");
  g.targb = num(ini, sec, "targb");
  return g;
}
// The files an extragoals= entry names (goalsLoad 0x58de8a): split at its
// '.', every resource starting with the part before and ending with the
// part after (0x4b41f2), so freeform/unlock.scn brings unlock01..unlock20
std::vector<std::string> extraFiles(ResourceManager *rm, const std::string &entry) {
  std::string extra = lower(trim(entry));
  size_t dot = extra.rfind('.');
  if (dot == std::string::npos)
    return {};
  std::vector<std::string> found = rm->listResources(extra.substr(0, dot), extra.substr(dot));
  std::sort(found.begin(), found.end());
  return found;
}
} // namespace

// The scenario emptied (scenarioClear 0x4b2a7f, class slot 0x1c: its goals
// deleted, deleteGoals 0x4b2a48; its name cleared)
void Goals::clear() {
  this->goals.clear();
  this->roots.clear();
  this->durationMonths = 0;
  this->durationState = 1;
  this->nameId = this->durationText = 0;
  this->story.clear();
  this->durationIcon.clear();
  for (std::string &icon : this->icons)
    icon.clear();
  this->outcome = 0;
  this->scnPath.clear();
  this->awards.clear();
  this->clock = 0;
  // (the tutorial's click record put away, 0x592ea4)
  this->clicks.clear();
  this->clickWatching = false;
  this->lastPopupSection = 0;
}

// A scenario file opened (scenarioOpen 0x58de19, class slot 4: read as a
// config, then its goals, goalsLoad 0x58de8a)
void Goals::load(ResourceManager *rm, const std::string &scnPath, bool resume) {
  this->clear();
  this->rm = rm;
  if (!rm)
    return;
  IniReader *scn = rm->getIniReader(scnPath);
  if (!scn)
    return;
  this->scnPath = scnPath;
  // The scenario's own goal first: its time limit (ScenarioGoal::ctor
  // 0x58e218: [duration] nummonths; none, 0, is met at once)
  this->durationMonths = num(scn, "duration", "nummonths");
  this->durationState = this->durationMonths == 0 ? 1 : 0;
  // (the page's name and story, the three state icons, and the time limit's
  // line: its text and icon)
  this->nameId = num(scn, "desc", "name");
  this->story = trim(scn->get("desc", "story"));
  this->icons[0] = trim(scn->get("desc", "iconp"));
  this->icons[1] = trim(scn->get("desc", "iconc"));
  this->icons[2] = trim(scn->get("desc", "iconf"));
  this->durationText = num(scn, "duration", "text");
  this->durationIcon = trim(scn->get("duration", "icon"));
  // The map's own goals, then each extragoals= entry's files
  this->readGoals(scnPath, true);
  for (const std::string &extra : scn->getList("start", "extragoals"))
    for (const std::string &file : extraFiles(rm, extra))
      this->readGoals(file, lower(file) == lower(trim(extra)));
  // [start] triggers=: each section's trigger fired once, at once (not kept:
  // 0x591375 makes each and fires it). A saved zoo put back runs the
  // [resume] ones in their place (resumeScript 0x58fb34 -> applyStartSettings
  // 0x58ed1f with "resume")
  for (const std::string &t : scn->getList(resume ? "resume" : "start", "triggers")) {
    Goal g;
    g.file = scnPath;
    std::string sec = trim(t);
    g.trulea = num(scn, sec, "trulea");
    g.truleb = num(scn, sec, "truleb");
    g.targa = num(scn, sec, "targa");
    g.targb = num(scn, sec, "targb");
    this->fire(g, false);
  }
  delete scn;
}

// named: a file the [start] list names outright (our older saves kept only
// its goals)
void Goals::readGoals(const std::string &file, bool named) {
  IniReader *ini = this->rm->getIniReader(file);
  if (!ini)
    return;
  for (const std::string &name : ini->getList("goals", "goal")) {
    const size_t first = this->goals.size();
    this->roots.push_back(this->makeNode(ini, file, trim(name), 0));
    if (named && this->roots.back().kind == 0 && num(ini, trim(name), "rtype") == 0)
      this->goals[first].legacy = true;
  }
  delete ini;
}

// makeGoal 0x58e066: rtype 1 a goal group of all its child= goals
// (goalGroupCtor 0x59364c: "optional", each "child" made the same way),
// rtype 2 the same in order (0x593793); anything else a normal goal
Goals::Node Goals::makeNode(IniReader *ini, const std::string &file, const std::string &sec, int depth) {
  Node n;
  n.file = file;
  n.name = sec;
  n.optional = num(ini, sec, "optional") != 0;
  const int rtype = num(ini, sec, "rtype");
  if (rtype == 1 || rtype == 2) {
    n.kind = rtype;
    if (depth < 16)
      for (const std::string &child : ini->getList(sec, "child"))
        n.children.push_back(this->makeNode(ini, file, trim(child), depth + 1));
    return n;
  }
  Goal g = readGoal(ini, file, sec);
  g.depth = depth;
  n.goal = static_cast<int>(this->goals.size());
  this->goals.push_back(g);
  return n;
}

// The scenario's name (zoo.exe 0x4fc83c: [desc] name=, a string of the game's
// text) and its story ([desc] story=, a named TEXT resource: 0x4f00f6 finds it
// by that name in the language DLLs)
std::string Goals::scenarioName() const {
  return this->rm && this->nameId ? this->rm->getString(this->nameId) : "";
}
std::string Goals::scenarioStory() const {
  return this->story.empty() ? "" : langText(this->story);
}

// A goal's text (ScenarioGoal::loadConfig 0x58db3f: the string 0x41ca7f
// formats with the goal's value, arga and argb): each %d the next of them as
// a number, each %m (0x41ccd7: moneyToText 0x40eca1 with grouping on) as
// whole dollars, each %r (0x41cbfd) as the name of the type it names (its
// string)
std::string Goals::format(int textId, int value, int arga, int argb) const {
  const std::string raw = this->rm->getString(textId);
  const int args[3] = {value, arga, argb};
  std::string out;
  int next = 0;
  for (size_t i = 0; i < raw.size(); i++) {
    if (raw[i] == '%' && i + 1 < raw.size() && (raw[i + 1] == 'd' || raw[i + 1] == 'm' || raw[i + 1] == 'r')) {
      const int arg = next < 3 ? args[next] : 0;
      next++;
      if (raw[i + 1] == 'r')
        out += this->rm->getString(arg);
      else if (raw[i + 1] == 'm') {
        std::string digits = std::to_string(arg < 0 ? -arg : arg);
        for (int k = static_cast<int>(digits.size()) - 3; k > 0; k -= 3)
          digits.insert(k, ",");
        out += (arg < 0 ? "-$" : "$") + digits;
      } else
        out += std::to_string(arg);
      i++;
    } else
      out += raw[i];
  }
  return out;
}

void Goals::addLines(const Node &n, std::vector<Line> &out) const {
  if (n.kind != 0) {
    for (const Node &c : n.children)
      this->addLines(c, out);
    return;
  }
  // (a normal goal's slot 0x14, 0x4f041e: no text when hidden or without a
  // text= key, 0x58ddf3)
  const Goal &g = this->goals[n.goal];
  if (g.hidden || !g.text)
    return;
  // (the state's icon: pending, met, failed, then met again - 3)
  const int icon = g.state == 0 ? 0 : g.state == 2 ? 2 : 1;
  out.push_back({this->format(g.text, g.value, g.arga, g.argb), this->icons[icon]});
}

std::vector<Goals::Line> Goals::lines() const {
  std::vector<Line> out;
  if (!this->rm || this->scnPath.empty())
    return out;
  // The time limit first (the scenario's own goal, slot 0x1c = 0x4f042c: its
  // [duration] text with nummonths, slot 0x14 0x4f0484, and its own icon,
  // slot 0x18 0x4f0488)
  if (this->durationText)
    out.push_back({this->format(this->durationText, this->durationMonths, 0, 0), this->durationIcon});
  for (const Node &n : this->roots)
    this->addLines(n, out);
  return out;
}

// A node's update (its class's slot 4): a goal checked (goalCheck 0x4240f5);
// all of (0x41de4d): each child updated, any failed (2) fails it, else any
// not yet met (0) leaves it at 0, else met; in order (0x41ddf1): each child
// updated until one isn't met, whose state it takes (the rest wait)
void Goals::updateNode(Node &n) {
  if (n.kind == 0) {
    this->evaluate(this->goals[n.goal]);
    return;
  }
  int r = 1;
  for (Node &c : n.children) {
    this->updateNode(c);
    const int s = this->nodeState(c);
    if (n.kind == 1) {
      if (s == 2)
        r = 2;
      else if (s == 0 && r != 2)
        r = 0;
    } else {
      r = s;
      if (s != 1)
        break;
    }
    // (a modal popup opened: the rest of the group waits for it too, and
    // the group isn't done yet - measured 11-25, the Lab's Play original,
    // Marine Mania tutorial: popup 2 comes with Hire Staff still open behind
    // it, and the next step's click shuts the panel once OK is pressed; ours
    // went on to that click under the popup, which took it)
    if (this->heldByPopup && &c != &n.children.back()) {
      if (r == 1)
        r = 0;
      break;
    }
  }
  n.state = r >= 0 && r < 4 ? r : 0; // (setState 0x41ddda: 0..3)
}

// A node's state (slot 8: 0x41d754, 0x41de3b): an optional one is always met
int Goals::nodeState(const Node &n) const {
  if (n.optional)
    return 1;
  return n.kind == 0 ? this->goals[n.goal].state : n.state;
}

// The time limit (ScenarioGoal::checkDeadline 0x42425d): once the months
// played pass nummonths (not -1), 3 - and 2 if any other goal, updated then,
// isn't met (1) or 3
void Goals::checkDeadline() {
  if (this->durationState != 0 || this->durationMonths < 0 || !this->hooks.months)
    return;
  if (this->durationMonths >= this->hooks.months())
    return;
  this->durationState = 3;
  for (Node &n : this->roots) {
    this->updateNode(n);
    const int s = this->nodeState(n);
    if (s != 3 && s != 1)
      this->durationState = 2;
  }
}

// The scenario's list: its time limit, then each goal= of its files
void Goals::updateTop(int i) {
  if (i == 0)
    this->checkDeadline();
  else
    this->updateNode(this->roots[i - 1]);
}
// (the list's Nth goal, scenarioGoalAt 0x58eb71; the scenario's own goal's
// state, ScenarioGoal::getState 0x40f121, class slot 8)
int Goals::topState(int i) const {
  return i == 0 ? this->durationState : this->nodeState(this->roots[i - 1]);
}

// Checked every 1500 ms of the world's ticks (zoo.exe 0x435a48; not while
// paused)
void Goals::update(float seconds) {
  this->resumeIfClosed();
  if (this->heldByPopup)
    return;
  this->clock += seconds * 1000.0f;
  if (this->clock < 1500.0f)
    return;
  this->clock = 0;
  this->evaluateAll();
}

// goalsCheckTick 0x435a48 (not once it's over, +0x30, which
// scenarioStopIfRunning 0x58e33e sets to stopped): each of the list
// updated in turn; a failed one (2) or the time up (3) stops the round.
// Every one settled (none at 0) or stopped: scenarioComplete 0x48a408 asks
// allGoalsMet 0x48a726, once - each updated again; won (1) if every one is
// met (1) or 3, else lost (2)
void Goals::evaluateAll() {
  if (this->outcome != 0)
    return;
  this->resumeIfClosed();
  const int tops = 1 + static_cast<int>(this->roots.size());
  int result = 1;
  for (int i = 0; i < tops; i++) {
    this->updateTop(i);
    // (a modal popup opened: the round waits on it, popupClosed)
    if (this->heldByPopup)
      return;
    const int s = this->topState(i);
    if (s == 0) {
      result = 0;
    } else if (s == 2 || s == 3) {
      result = s;
      break;
    }
  }
  if (result == 0)
    return;
  this->outcome = 1;
  for (int i = 0; i < tops; i++) {
    this->updateTop(i);
    const int s = this->topState(i);
    if (s != 3 && s != 1)
      this->outcome = 2;
  }
  if (this->hooks.ended)
    this->hooks.ended(this->outcome);
}

// zoo.exe 0x4240f5: types 0-2 met when v >= / < / == value; 3-5 failed when
// so; 6-8 failed when v < / >= / != value, else met. A change to a new
// state fires the trigger; back to 0 resets quietly. Sticky: once only.
int Goals::result(const Goal &g) const {
  int v;
  if (g.rulea == 9)
    v = this->countState(g.ruleb);
  else if (g.rulea == 10)
    v = this->clickRule(g);
  else if (g.rulea == 11)
    v = this->listRule(g);
  else if (!this->hooks.measure)
    return 0;
  else
    v = this->hooks.measure(g);
  switch (g.type) {
  case 0: return v >= g.value ? 1 : 0;
  case 1: return v < g.value ? 1 : 0;
  case 2: return v == g.value ? 1 : 0;
  case 3: return v >= g.value ? 2 : 0;
  case 4: return v < g.value ? 2 : 0;
  case 5: return v == g.value ? 2 : 0;
  case 6: return v < g.value ? 2 : 1;
  case 7: return v >= g.value ? 2 : 1;
  case 8: return v != g.value ? 2 : 1;
  default: return 0;
  }
}

// Rule 9, the tutorials' step counter (zoo.exe 0x4f04be): the scenario
// manager's goals (0x638ff8 +0x34, each asked its state, slot 8) counted
// when their state is ruleb. Its list starts with the scenario's own goal -
// the time limit, met from the start when there is none - so a tutorial's
// first goal, "1 goal in state 1", is met at once, the next "2", and so on
// as each step's goals are met
int Goals::countNodes(const Node &n, int s) const {
  int count = this->nodeState(n) == s ? 1 : 0;
  for (const Node &c : n.children)
    count += this->countNodes(c, s);
  return count;
}
int Goals::countState(int s) const {
  int count = this->durationState == s ? 1 : 0;
  for (const Node &n : this->roots)
    count += this->countNodes(n, s);
  return count;
}

// Rule 10 (zoo.exe 0x4f0506): ruleb 0 the element is there and not hidden,
// else the element has been clicked - and gives the goal's value then, 0
// if not
int Goals::clickRule(const Goal &g) const {
  if (g.ruleb == 0)
    return this->hooks.visible && this->hooks.visible(g.arga) ? g.value : 0;
  return this->takeClick(g.arga) ? g.value : 0;
}

// Rule 11 (zoo.exe 0x61bb06): a list is there and has been clicked (0x4f052c);
// ruleb 0 gives its picked row, else 1 when that row's text is the string
// argb and -2 when it isn't (no list, or not clicked: -2 too)
int Goals::listRule(const Goal &g) const {
  const int none = -2;
  if (!this->hooks.listIndex || this->hooks.listIndex(g.arga) < 0)
    return none;
  if (!this->takeClick(g.arga))
    return none;
  if (g.ruleb == 0)
    return this->hooks.listIndex(g.arga);
  const std::string text = this->hooks.listText ? this->hooks.listText(g.arga) : "";
  return !text.empty() && this->rm && text == this->rm->getString(static_cast<uint32_t>(g.argb)) ? 1 : none;
}

// 0x4f052c: the first time it's asked, the click observer is registered
// (0x5b0f51) and it answers no; then an element not yet known is entered
// (nothing clicked) and no; a known one clicked since (bit 2 of its flags
// set by the observer) answers yes, once
bool Goals::takeClick(int element) const {
  if (!this->clickWatching) {
    this->clickWatching = true;
    return false;
  }
  auto it = this->clicks.find(element);
  if (it == this->clicks.end()) {
    this->clicks[element] = 0;
    return false;
  }
  if ((it->second & 2) == 0)
    return false;
  it->second = it->second != 2 ? 1 : 0;
  return true;
}

// An element the goals disable (zoo.exe 0x5a0ddb: not if it's off
// already; off, slot 0x70(1)) or hide (0x61c1bf: not if it's hidden
// already; slot 0x48, +0x7c |= 0x10) goes on the click record with bit 1,
// for tutorialUiReset 0x592ea4 to put back
bool Goals::uiDisable(int element, bool off) {
  const bool changed = this->hooks.disable && this->hooks.disable(element, off);
  if (changed && off)
    this->clicks[element] |= 1;
  return changed;
}

void Goals::uiHide(int element, bool hidden) {
  if (!this->hooks.hide)
    return;
  const bool shown = !this->hooks.visible || this->hooks.visible(element);
  this->hooks.hide(element, hidden);
  if (hidden && shown)
    this->clicks[element] |= 1;
}

// zoo.exe tutorialUiReset 0x592ea4 (as scenarioComplete 0x48a408 ends the
// scenario): each element on the click record with bit 1 - one the goals
// disabled or hid - enabled and shown again (slot 0x70(0), +0x7c &= ~0x10),
// the record emptied and the click observer let go. measured 11-23, the
// Lab's Play original, Tutorial 2's ending: Messages, Research, the
// scenario page and the four status buttons back in colour behind its
// last dialog; ours left them greyed
void Goals::uiReset() {
  for (const auto &[element, flags] : this->clicks)
    if (flags & 1) {
      if (this->hooks.disable)
        this->hooks.disable(element, false);
      if (this->hooks.hide)
        this->hooks.hide(element, false);
    }
  this->clicks.clear();
  this->clickWatching = false;
}

// 0x5b0f51: an element asked about before gets bit 2
void Goals::noteClick(int element) {
  auto it = this->clicks.find(element);
  if (it != this->clicks.end())
    it->second |= 2;
}

void Goals::evaluate(Goal &g) {
  if (g.sticky && g.state != 0)
    return;
  if (!this->hooks.measure)
    return;
  int result = this->result(g);
  if (result == 0) {
    g.state = 0;
    return;
  }
  if (result != g.state) {
    g.state = result;
    this->fire(g, false);
  }
}

// (ours: a save made before composites and extragoals patterns were read
// holds only the goals of the files named outright, outside composites)
void Goals::restore(const std::vector<int> &states) {
  std::vector<Goal *> order;
  for (Goal &g : this->goals)
    order.push_back(&g);
  if (states.size() != order.size()) {
    std::vector<Goal *> legacy;
    for (Goal &g : this->goals)
      if (g.legacy)
        legacy.push_back(&g);
    if (states.size() == legacy.size())
      order = legacy;
  }
  for (size_t i = 0; i < states.size() && i < order.size(); i++) {
    order[i]->state = states[i];
    if (states[i] != 0)
      this->fire(*order[i], true);
  }
}

std::vector<Goals::Slot> Goals::originalOrder(ResourceManager *rm, const std::string &scnPath) {
  std::vector<Slot> out;
  IniReader *scn = rm ? rm->getIniReader(scnPath) : nullptr;
  if (!scn)
    return out;
  Slot scenario;
  scenario.file = scnPath;
  out.push_back(scenario);
  // makeGoal 0x58e066: rtype 1 (0x59364c) and 2 (0x593793) hold child=
  // goals, each made the same way
  std::function<void(IniReader *, const std::string &, const std::string &, int)> add =
      [&](IniReader *ini, const std::string &file, const std::string &sec, int depth) {
        Slot s;
        s.file = file;
        s.name = sec;
        s.depth = depth;
        int rtype = num(ini, sec, "rtype");
        s.goal = rtype == 0;
        s.composite = rtype == 1 || rtype == 2;
        if (s.goal)
          s.rules = readGoal(ini, file, sec);
        out.push_back(s);
        if ((rtype == 1 || rtype == 2) && depth < 16)
          for (const std::string &child : ini->getList(sec, "child"))
            add(ini, file, trim(child), depth + 1);
      };
  auto addFile = [&](IniReader *ini, const std::string &file) {
    for (const std::string &name : ini->getList("goals", "goal"))
      add(ini, file, trim(name), 0);
  };
  addFile(scn, scnPath);
  for (const std::string &entry : scn->getList("start", "extragoals")) {
    for (const std::string &file : extraFiles(rm, entry)) {
      IniReader *ini = rm->getIniReader(file);
      if (!ini)
        continue;
      addFile(ini, file);
      delete ini;
    }
  }
  delete scn;
  return out;
}

namespace {
bool sameGoal(const Goals::Goal &g, const Goals::Slot &s) {
  return lower(g.file) == lower(s.file) && lower(g.name) == lower(s.name);
}
} // namespace

namespace {
// How many states a saved zoo of that version holds of these (zoo.exe
// scenarioLoad 0x58f97d reads one goal at a time until the block's end, and
// fails the zoo unless it ends there; before version 86 a composite reads
// none, 0x5950fd, so only the goals before the first composite can be held)
size_t heldStates(const std::vector<Goals::Slot> &slots, uint32_t version) {
  if (version > 0x55)
    return slots.size();
  for (size_t i = 0; i < slots.size(); i++)
    if (slots[i].composite)
      return i;
  return slots.size();
}
} // namespace

bool Goals::statesFit(uint32_t version) const {
  const std::vector<Slot> slots = originalOrder(this->rm, this->scnPath);
  return heldStates(slots, version) == slots.size();
}

std::vector<int> Goals::originalStates(const std::vector<int> &base, uint32_t version) const {
  std::vector<Slot> slots = originalOrder(this->rm, this->scnPath);
  slots.resize(heldStates(slots, version));
  std::vector<int> out(slots.size(), 0);
  for (size_t i = 0; i < slots.size(); i++) {
    if (i < base.size())
      out[i] = base[i];
    if (i == 0) {
      out[i] = this->durationState; // (the time limit's)
      continue;
    }
    if (slots[i].composite) {
      // (a composite's own state, as our tree has it)
      std::function<const Node *(const std::vector<Node> &)> find = [&](const std::vector<Node> &nodes) -> const Node * {
        for (const Node &n : nodes) {
          if (n.kind != 0 && lower(n.file) == lower(slots[i].file) && lower(n.name) == lower(slots[i].name))
            return &n;
          if (const Node *in = find(n.children))
            return in;
        }
        return nullptr;
      };
      if (const Node *n = find(this->roots))
        out[i] = n->state;
      continue;
    }
    if (!slots[i].goal)
      continue;
    auto own = std::find_if(this->goals.begin(), this->goals.end(),
                            [&](const Goal &g) { return sameGoal(g, slots[i]); });
    if (own != this->goals.end())
      out[i] = own->state;
    else if (out[i] == 0 && slots[i].depth == 0 && this->hooks.measures && this->hooks.measures(slots[i].rules))
      out[i] = this->result(slots[i].rules);
  }
  return out;
}

void Goals::restoreOriginal(const std::vector<int> &states, uint32_t version) {
  std::vector<Slot> slots = originalOrder(this->rm, this->scnPath);
  slots.resize(heldStates(slots, version));
  for (size_t i = 0; i < slots.size() && i < states.size(); i++) {
    if (i == 0) // (the time limit's: ScenarioGoal::setState 0x61c430)
      this->durationState = states[0];
    if (!slots[i].goal)
      continue;
    for (Goal &g : this->goals) {
      if (!sameGoal(g, slots[i]))
        continue;
      // (0x5950ab keeps 0..3)
      g.state = std::max(0, std::min(3, states[i]));
      if (g.state != 0)
        this->fire(g, true);
    }
  }
}

// zoo.exe goalPopup 0x4fc812 (a trigger's popup number above 0, not quiet,
// goes to loadScenarioPopup 0x5a1b15). A popup section of the goal's file,
// read over its [default]: the picture
// (image1) and text (longText1: a string id, or a lang0.dll TEXT name such
// as AWARD_AWARD1, whose words the map folder's award1.txt holds)
void Goals::showPopup(const std::string &file, int section) {
  if (!this->hooks.popup || !this->rm || section <= 0)
    return;
  IniReader *ini = this->rm->getIniReader(file);
  if (!ini)
    return;
  std::string sec = std::to_string(section);
  auto key = [&](const std::string &k) {
    std::string v = trim(ini->get(sec, k));
    return v.empty() ? trim(ini->get("default", k)) : v;
  };
  std::string longText = key("longtext1");
  Hooks::Popup popup;
  popup.layout = std::atoi(key("layout").c_str());
  popup.background = key("background");
  popup.icon = key("icon");
  popup.image1 = key("image1");
  popup.image2 = key("image2");
  // (a pause of exactly 1: 0x5a1b15 passes pause == 1 on; modal reads into the same place)
  popup.pause = std::atoi(key("pause").c_str()) == 1 || std::atoi(key("modal").c_str()) == 1;
  popup.ok = std::atoi(key("ok").c_str()) != 0;
  popup.cancel = std::atoi(key("cancel").c_str()) != 0;
  const int shortText1 = std::atoi(key("shorttext1").c_str()), shortText2 = std::atoi(key("shorttext2").c_str());
  const std::string longText2 = key("longtext2");
  const std::string persistent = key("persistentshorttext");
  const bool barLayout = !key("persistenttextlayout").empty();
  delete ini;
  // The reminder bar (0x5a1b15: persistentShortText, -1 the first goal still
  // to do, else a string id) and the record the bar's click opens again; a
  // popup without one clears the record
  // (a persistentShortText of 0 - the tutorials' last steps - puts it away)
  // - set once a modal popup has been closed (popupClosed). measured 11-22,
  // the Lab's Play original, Tutorial 1: no reminder bar while its first two
  // popups are up, "Select the Game Options button." once the second is
  // closed, the disk button lit then; ours had both at once
  bool modal = popup.pause;
  if (!modal)
    this->setReminder(persistent, file, section);
  std::string text;
  if (!longText.empty() && std::all_of(longText.begin(), longText.end(), ::isdigit)) {
    text = this->rm->getString(static_cast<uint32_t>(std::atoi(longText.c_str())));
  } else if (!longText.empty() && !(text = langText(longText)).empty()) {
    // (lang0.dll's TEXT resource of that name)
  } else if (!longText.empty()) {
    std::string dir = file.substr(0, file.find_last_of('/') + 1);
    size_t us = longText.find('_');
    std::string name = lower(us == std::string::npos ? longText : longText.substr(us + 1));
    int size = 0;
    if (void *bytes = this->rm->getFileBytes(dir + name + ".txt", &size)) {
      text.assign(static_cast<const char *>(bytes), static_cast<size_t>(size));
      free(bytes);
      text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
      text = trim(text);
    }
  }
  // (a longText1 gives the message by its name; without one, shortText1's string:
  // 0x5a1b15 sets the message element from either)
  if (text.empty() && longText.empty() && shortText1 > 0)
    text = this->rm->getString(static_cast<uint32_t>(shortText1));
  if (!longText2.empty() && !std::all_of(longText2.begin(), longText2.end(), ::isdigit))
    popup.text2 = langText(longText2);
  if (popup.text2.empty() && shortText2 > 0)
    popup.text2 = this->rm->getString(static_cast<uint32_t>(shortText2));
  popup.text = text;
  // (0x5a1b15: the reminder bar's layout, persistentTextLayout, put away
  // while the popup is up - its slot 0x48 - and its words set again once
  // it's closed. measured 11-22, the Lab's Play original, Tutorial 1's
  // third popup: no bar behind it; ours had kept the last one up)
  if (!text.empty() && barLayout && this->hooks.objective)
    this->hooks.objective("");
  if (!text.empty())
    this->hooks.popup(popup);
  if (modal && !text.empty()) {
    this->heldByPopup = true;
    this->heldPersistent = persistent;
    this->heldFile = file;
    this->heldSection = section;
  } else if (modal) {
    this->setReminder(persistent, file, section);
  }
}

void Goals::setReminder(const std::string &persistent, const std::string &file, int section) {
  const int persistentId = std::atoi(persistent.c_str());
  if (!persistent.empty() && this->hooks.objective) {
    this->hooks.objective(persistentId == -1 ? this->pendingObjective() : this->rm->getString(persistentId));
    this->lastPopupFile = file;
    this->lastPopupSection = persistentId == 0 ? 0 : section;
  } else {
    this->lastPopupSection = 0;
  }
}

void Goals::popupClosed() {
  if (!this->heldByPopup)
    return;
  this->heldByPopup = false;
  this->setReminder(this->heldPersistent, this->heldFile, this->heldSection);
  this->evaluateAll();
}

void Goals::resumeIfClosed() {
  if (this->heldByPopup && this->hooks.dialogUp && !this->hooks.dialogUp()) {
    this->heldByPopup = false;
    this->setReminder(this->heldPersistent, this->heldFile, this->heldSection);
  }
}

// (0x5a1b15 with a persistentShortText of -1: the scenario's goals in turn,
// the first still at 0 that has a text - not a group's children - gives its
// text, 0x4f041e)
std::string Goals::pendingObjective() const {
  if (this->durationState == 0 && this->durationText)
    return this->format(this->durationText, this->durationMonths, 0, 0);
  for (const Node &n : this->roots) {
    if (n.kind != 0 || this->nodeState(n) != 0)
      continue;
    const Goal &g = this->goals[n.goal];
    if (!g.hidden && g.text)
      return this->format(g.text, g.value, g.arga, g.argb);
  }
  return "";
}

// zoo.exe objectve_Message_click 0x4a09f8
void Goals::reopenPopup() {
  if (this->lastPopupSection != 0)
    this->showPopup(this->lastPopupFile, this->lastPopupSection);
}

// zoo.exe 0x4fc783. quiet: a saved game's states put back (no popups, no
// cash, no messages)
void Goals::fire(const Goal &g, bool quiet) {
  switch (g.trulea) {
  case 1:
    if (!quiet && this->hooks.message && g.targa > 0)
      this->hooks.message(g.targa);
    break;
  case 2:
    switch (g.truleb) {
    case 0:
      if (!quiet)
        this->showPopup(g.file, g.targa);
      break;
    case 1: // the tutorial clicks the element itself (0x5a0a10: 0x506f04 presses it
    case 2: // and lets go), then the popup targb - not when a saved game's put back
      if (!quiet) {
        if (this->hooks.click)
          this->hooks.click(g.targa);
        this->showPopup(g.file, g.targb);
      }
      break;
    case 3:
    case 4:
      if (this->uiDisable(g.targa, true) && !quiet && g.targb > 0)
        this->showPopup(g.file, g.targb);
      break;
    case 5:
    case 6:
      if (this->uiDisable(g.targa, false) && !quiet && g.targb > 0)
        this->showPopup(g.file, g.targb);
      break;
    case 7:
    case 8:
      this->uiHide(g.targa, true);
      break;
    case 9:
    case 10:
      this->uiHide(g.targa, false);
      break;
    case 12: // the same for each id= of section [targa]: disabled,
    case 13: // enabled, hidden, shown, or 16 a mix (d=, e=, h=, s=)
    case 14:
    case 15:
    case 16: {
      IniReader *ini = this->rm ? this->rm->getIniReader(g.file) : nullptr;
      if (!ini)
        break;
      std::string sec = std::to_string(g.targa);
      bool changed = false;
      auto apply = [&](const std::string &key, int action) {
        for (const std::string &v : ini->getList(sec, key)) {
          int id = std::atoi(trim(v).c_str());
          if (action <= 1)
            changed = this->uiDisable(id, action == 0) || changed;
          else
            this->uiHide(id, action == 2);
        }
      };
      if (g.truleb == 16) {
        apply("d", 0);
        apply("e", 1);
        apply("h", 2);
        apply("s", 3);
      } else {
        apply("id", g.truleb - 12);
      }
      delete ini;
      if (changed && !quiet && g.targb > 0 && g.truleb <= 13)
        this->showPopup(g.file, g.targb);
      break;
    }
    default:
      break;
    }
    break;
  case 3:
    if (!quiet && this->hooks.cash) {
      this->hooks.cash(g.targa, g.truleb);
      if (g.targb > 0 && this->hooks.message)
        this->hooks.message(g.targb);
    }
    break;
  case 4: {
    // One type made available or not (0x5a0fc2): truleb even yes, odd no;
    // 0-5 the type named targa, 6-7 every animal, 8-9 every type; 10 a
    // scenario's reward kept for freeform (0x598cdc). When it changed
    // anything (not quietly): 4-5 the popup targb, 2-3 the message targb
    // with the type's name
    if (g.truleb == 10) {
      if (this->hooks.reward)
        this->hooks.reward(g.targa);
      break;
    }
    const int kind = g.truleb >= 8 ? 2 : g.truleb >= 6 ? 1 : 0;
    const bool changed = this->hooks.available && this->hooks.available(kind, {g.targa}, g.truleb % 2 == 0);
    if (changed && !quiet) {
      if (g.truleb == 4 || g.truleb == 5)
        this->showPopup(g.file, g.targb);
      else if ((g.truleb == 2 || g.truleb == 3) && this->hooks.messageAbout)
        this->hooks.messageAbout(g.targb, g.targa);
    }
    break;
  }
  case 7: {
    // A list's types made available or not (0x5a1139): section [targa]'s
    // id= each; truleb 0, 2, 4 yes, else no; when it changed anything (not
    // quietly): 4-5 the popup targb, 2-3 the message targb
    IniReader *ini = this->rm ? this->rm->getIniReader(g.file) : nullptr;
    if (!ini)
      break;
    std::vector<int> ids;
    for (const std::string &v : ini->getList(std::to_string(g.targa), "id"))
      ids.push_back(std::atoi(trim(v).c_str()));
    delete ini;
    const bool on = g.truleb == 0 || g.truleb == 2 || g.truleb == 4;
    const bool changed = !ids.empty() && this->hooks.available && this->hooks.available(0, ids, on);
    if (changed && !quiet) {
      if (g.truleb == 4 || g.truleb == 5)
        this->showPopup(g.file, g.targb);
      else if ((g.truleb == 2 || g.truleb == 3) && this->hooks.message)
        this->hooks.message(g.targb);
    }
    break;
  }
  case 5:
    // An animal given (0x5a17a8, not when a saved game's states are put
    // back): of species targa and subtype m, f or y (truleb 0-2), put down
    // by the entrance, in its crate; then popup targb - none when no animal of that
    // species is made or no tile takes it
    if (quiet || g.truleb < 0 || g.truleb > 2)
      break;
    if (this->hooks.giveAnimal && this->hooks.giveAnimal(g.targa, g.truleb) && g.targb > 0)
      this->showPopup(g.file, g.targb);
    break;
  case 8:
    // Animals removed (0x61c27d, a loaded game too): those whose truleb 0
    // cNameID (the class slot 0x20), 1 family, 2 genus, 3 species (+0x1ec) is
    // targa; then popup targb
    if (this->hooks.removeAnimals)
      this->hooks.removeAnimals(g.truleb, g.targa);
    if (!quiet && g.targb > 0)
      this->showPopup(g.file, g.targb);
    break;
  case 9:
    // Sell Animal allowed (targa above 0) or greyed (0x61c408: 0x592fe3);
    // then popup targb
    if (this->hooks.sellAnimals)
      this->hooks.sellAnimals(g.targa > 0);
    if (!quiet && g.targb > 0)
      this->showPopup(g.file, g.targb);
    break;
  case 10:
    // Every research program done (0x47e76a -> 0x47e657, a loaded game
    // too; targa above 0 fills their progress)
    if (this->hooks.researchAll)
      this->hooks.researchAll(g.targa > 0);
    break;
  case 6:
    if (std::find(this->awards.begin(), this->awards.end(), g.targa) == this->awards.end()) {
      this->awards.push_back(g.targa);
      if (this->hooks.award)
        this->hooks.award(g.targa);
    }
    break;
  default:
    break;
  }
}
