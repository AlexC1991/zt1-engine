#ifndef GOALS_HPP
#define GOALS_HPP

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

class ResourceManager;
class IniReader;

// The scenario goal engine (zoo.exe 0x58de8a loads, 0x4240f5 checks,
// 0x4fc783 fires): a map's .scn [goals] goal= and each extragoals= file's
// (freeform: donation.scn, awards.scn, unlock.scn). Every 1.5 s of game
// time each goal measures its rule (rulea, ruleb, arga, argb) against
// value by type; when its state changes to met it fires its trigger
// (trulea, truleb, targa, targb): a popup, a UI element disabled or enabled,
// cash, an award. Sticky goals fire once, ever.
class Goals {
public:
  struct Goal {
    std::string name, file;
    int rulea = 0, ruleb = 0, type = 0, value = 0, arga = 0, argb = 0;
    bool sticky = false, hidden = false, optional = false;
    int text = 0;
    int trulea = 0, truleb = 0, targa = 0, targb = 0;
    int state = 0;
    int depth = 0; // (a composite's child: 1, its children 2...)
    // (kept by our saves before composites and extragoals patterns were
    // read: a goal of a file named outright, not a composite's)
    bool legacy = false;
  };
  // The goal tree (zoo.exe makeGoal 0x58e066): a goal, or a composite of
  // child= goals - rtype 1 (0x59364c, class 0x6352f8) all of them, rtype 2
  // (0x593793, class 0x6352cc) them in order
  struct Node {
    int kind = 0;  // 0 a goal (goals[goal]), 1 all of, 2 in order
    int goal = -1;
    bool optional = false;
    int state = 0;
    std::string file, name;
    std::vector<Node> children;
  };
  // What the engine asks of the game
  struct Hooks {
    // A rule's measure (zoo.exe 0x41d665)
    std::function<int(const Goal &)> measure;
    // Whether measure knows the goal's rule (rules it doesn't know read 0)
    std::function<bool(const Goal &)> measures;
    // A popup (loadScenarioPopup 0x5a1b15): the keys of its section over its
    // [default]
    struct Popup {
      int layout = 0;                           // layout: 45100, 45200 or 45000 (confirml, confirmm, confirm)
      std::string background, icon, image1, image2;
      std::string text, text2;                  // longText1 / shortText1, longText2 / shortText2
      bool ok = true, cancel = false, pause = false;
    };
    std::function<void(const Popup &)> popup;
    // The tutorials' reminder bar (objectve.lyt) shown with this text, as a
    // popup with a persistentShortText sets it (loadScenarioPopup 0x5a1b15)
    std::function<void(const std::string &text)> objective;
    // a dialog still up (the held popup's), so a round knows when it's gone
    std::function<bool()> dialogUp;
    // A UI element disabled (true) or enabled; true when that changed it
    std::function<bool(int element, bool disable)> disable;
    std::function<void(int element, bool hide)> hide;
    // A UI element there and not hidden (rule 10, ruleb 0: 0x5ee058)
    std::function<bool(int element)> visible;
    // A list's picked row and its text (rule 11, 0x61bb06; -1: no such list)
    std::function<int(int element)> listIndex;
    std::function<std::string(int element)> listText;
    // A UI element clicked by the tutorial itself (goalFire 2/1, 2/2:
    // 0x506f04 presses the element, which then does what a click does)
    std::function<void(int element)> click;
    // Cash: 0 booked and added, 1 added, 2 set to
    std::function<void(int amount, int mode)> cash;
    std::function<void(int stringId)> message;
    std::function<void(int award)> award;
    // What can be bought (goalFire 4, 7): kind 0 the types of those name
    // ids, 1 every animal, 2 every type; true when it changed anything
    std::function<bool(int kind, const std::vector<int> &ids, bool available)> available;
    // A scenario's reward kept for freeform (4/10: 0x598cdc)
    std::function<void(int nameId)> reward;
    // A message naming a type (4/2, 4/3: string stringId with its name)
    std::function<void(int stringId, int nameId)> messageAbout;
    // The months played (the game manager's month + year * 12, 0x42425d)
    std::function<int()> months;
    // The scenario over (allGoalsMet 0x48a726): 1 won, 2 lost
    std::function<void(int outcome)> ended;
    // goalFire 5 (0x5a17a8): an animal of that species (cNameID) and subtype
    // (0 m, 1 f, 2 y) put down near the entrance; true when it was placed
    std::function<bool(int species, int subtype)> giveAnimal;
    // goalFire 8 (0x61c27d): every animal removed whose kind is id (0 species,
    // 1 family, 2 genus, 3 species +0x1ec)
    std::function<void(int kind, int id)> removeAnimals;
    // goalFire 9 (0x61c408): Sell Animal in Animal Information allowed or not
    std::function<void(bool allowed)> sellAnimals;
    // goalFire 10 (0x47e76a): all research done (0x47e657); finish: the
    // programs' progress filled too
    std::function<void(bool finish)> researchAll;
  };

  void setHooks(Hooks hooks) { this->hooks = std::move(hooks); }
  const Hooks &getHooks() const { return this->hooks; } // (checks)
  // A map's goals (and its [start] triggers= fired once; a saved zoo put
  // back (resume), its [resume] ones instead - zoo.exe resumeScript 0x58fb34)
  void load(ResourceManager *rm, const std::string &scnPath, bool resume = false);
  void clear();
  void update(float seconds);
  // Every goal checked now (tests)
  void evaluateAll();
  const std::vector<Goal> &all() const { return this->goals; }
  // (checks) the state a goal's rule gives now: 0 not met, 1 met, 2 failed
  int stateNow(const Goal &g) const { return this->result(g); }
  std::vector<Goal> &mutableAll() { return this->goals; }
  // Awards received, in order
  std::vector<int> awards;
  // A saved game's states put back: what they did done again, silently
  // (no popups, no cash: zoo.exe 0x595083)
  void restore(const std::vector<int> &states);

  // The script the goals were loaded from ("" when none)
  const std::string &script() const { return this->scnPath; }
  // One saved goal state of the original's list (goalsLoad 0x58de8a): the
  // scenario's own goal (ctor 0x58e218) first; then each [goals] goal= of
  // the script, then of every file each [start] extragoals= entry finds
  // (split at its '.': every resource starting with the part before and
  // ending with the part after, 0x4b41f2, so freeform/unlock.scn brings
  // unlock01..unlock20 too); a composite (rtype 1, 2) has its child= goals
  // straight after it. goal: a normal goal (rtype 0), with its rules.
  struct Slot {
    std::string file, name;
    bool goal = false, composite = false;
    int depth = 0; // (a composite's child: 1, its children 2...)
    Goal rules;
  };
  static std::vector<Slot> originalOrder(ResourceManager *rm, const std::string &scnPath);
  // The states an original saved game holds for this script, in that order:
  // each goal we track has its own; the rest keep base's (the zoo's saved
  // states, by index as zoo.exe reads them, 0x5950ab), or, for a goal of
  // the list's own (not a composite's child) still at 0 there whose rule we
  // measure, what it measures now. A saved zoo of version 85 or before
  // (version: its own) holds no composite's states: a composite reads
  // nothing then (0x5950fd), so its states stop at the first composite
  std::vector<int> originalStates(const std::vector<int> &base, uint32_t version) const;
  // Whether a saved zoo of that version holds every goal's state (none
  // of version 85 or before past the first composite - heldStates)
  bool statesFit(uint32_t version) const;
  // An original saved game's states put back by the same order (silently,
  // as restore)
  void restoreOriginal(const std::vector<int> &states, uint32_t version);

  // The scenario's time limit ([duration] nummonths, ScenarioGoal::ctor
  // 0x58e218): none (0) met at once; -1 never over
  int durationMonths = 0;
  int durationState = 1;
  // The outcome, once every goal's settled (allGoalsMet 0x48a726, its
  // +0x30): 0 playing, 1 won, 2 lost
  int outcome = 0;
  const std::vector<Node> &tree() const { return this->roots; }
  // The reminder bar clicked (objectve_Message_click 0x4a09f8): the last
  // popup that set it opened again, while there is one
  void reopenPopup();
  // A modal popup up (pause= or modal= 1): the goals wait on it - zoo.exe's
  // loadScenarioPopup 0x5a1b15 sets the reminder bar only once its modal
  // dialog, 0x4ff63c, returns, and the round goes on from there
  bool heldByPopup = false;
  // The popup closed: its reminder bar set, the round carried on
  void popupClosed();
  // the held popup gone however it was closed: its reminder bar set
  void resumeIfClosed();
  // A button clicked (the click observer 0x5b0f51, registered with the UI
  // by the first rule 10 asked, 0x4f052c): rule 10 sees it, once, if it
  // was asked about this element before
  void noteClick(int element);
  // zoo.exe tutorialUiReset 0x592ea4: what the goals disabled or hid, back
  void uiReset();

  // The scenario page's words (Scenario Information, ui/zooinfo4.lyt, filled
  // by zoo.exe 0x4f004a): the scenario's name (its [desc] name= string, via
  // 0x4fc83c), its story (the [desc] story= TEXT resource, 0x4f0497 through
  // 0x4f0264) and one line for the time limit and for each goal shown: the
  // list as the scenario manager holds it (+0x34..+0x38), each goal's slot
  // 0x1c (0x4f042c: its text, a goal marked hidden or without a text none;
  // a composite, 0x4f0016, its children in turn) with the icon of its state
  // (0x4f048c: [desc] iconp, iconc, iconf, iconc - readIcons 0x58e0c0)
  struct Line {
    std::string text, icon;
  };
  std::string scenarioName() const;
  std::string scenarioStory() const;
  std::vector<Line> lines() const;

private:
  ResourceManager *rm = nullptr;
  std::string scnPath;
  std::vector<Goal> goals;
  std::vector<Node> roots;
  Node makeNode(IniReader *ini, const std::string &file, const std::string &sec, int depth);
  void updateNode(Node &n);
  int nodeState(const Node &n) const;
  void checkDeadline();
  int topState(int i) const;
  void updateTop(int i);
  Hooks hooks;
  float clock = 0;
  // The scenario's [desc] and [duration] words (zoo.exe 0x4fc83c, 0x4f0497,
  // 0x58e0c0, ScenarioGoal::ctor 0x58e218)
  int nameId = 0, durationText = 0;
  std::string story, durationIcon, icons[3];
  void addLines(const Node &n, std::vector<Line> &out) const;
  std::string format(int textId, int value, int arga, int argb) const;
  void readGoals(const std::string &file, bool fromList);
  void evaluate(Goal &g);
  int result(const Goal &g) const;
  void fire(const Goal &g, bool quiet);
  void showPopup(const std::string &file, int section);
  // Rule 9 (0x4f04be): how many goals of the scenario's list - the time
  // limit first, a composite and its children - are in state s
  int countState(int s) const;
  int countNodes(const Node &n, int s) const;
  // Rule 10 (0x4f0506)
  int clickRule(const Goal &g) const;
  int listRule(const Goal &g) const;
  bool takeClick(int element) const;
  // (an element disabled or hidden by a goal, kept on the click record)
  bool uiDisable(int element, bool off);
  void uiHide(int element, bool hidden);
  mutable bool clickWatching = false;       // (0x63e370: the observer registered)
  mutable std::map<int, int> clicks;        // (0x63e360: element -> flags, 2 clicked)
  // The last popup that set the reminder bar (the original's record at
  // 0x638f28: its section, kept until a popup without one), and the text a
  // persistentShortText of -1 gives
  std::string lastPopupFile;
  int lastPopupSection = 0;
  std::string pendingObjective() const;
  // the held popup's reminder bar (its persistentShortText, file, section)
  std::string heldPersistent, heldFile;
  int heldSection = 0;
  void setReminder(const std::string &persistent, const std::string &file, int section);
};

#endif // GOALS_HPP
