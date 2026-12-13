#ifndef RESEARCH_HPP
#define RESEARCH_HPP

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

class ResourceManager;

// ============================================================================
// RESEARCH AND CONSERVATION
// ============================================================================
// research.cfg [branches] names the two branches (research/branres.cfg,
// research/brancon.cfg). A freeform zoo also has the expansions' (Dinosaur
// Digs researd.cfg, Marine Mania researe.cfg): their branches' categories
// follow the base game's in the branch of the same name (measured: 13
// research and 9 conservation categories). A game's tree is the one its
// script's [start] research= names (loadTree): a few scenarios have their
// own (Save the Marine Animals resscn32.cfg, Breeding the T. rex
// restrex.cfg...). A branch file's [branch] has
// its name, its categories (category=research/catexN.cfg, in order), its
// funding levels (funding=none/min/normal/max, each a section: name =
// the "%s normal" string, cost = dollars, work = progress a day). A category file's
// [category] names its programs (program=research/progexN.cfg); a program's
// [research] has its name, icon, cost (work to finish it), order (programs
// of a lower order come first), target (the cNameID it unlocks or improves)
// and effect (0 unlock target, 1 an exhibit for target's house, 2 train
// target staff, 4/5 zoo-wide).
//
// Which program is researched: one of those that can be researched now
// (each checked category's lowest order left), picked at random - the
// original picked differently in two new games (Swinging log toy and
// Lowland Gorilla, then Nutritional animal food and Thouarsus Cycad).
// Funding starts at none.
// ============================================================================
struct ResearchProgram {
  int nameId = 0;
  std::string file;
  std::string name;
  std::string icon;
  std::string entityIcon; // (an animal house's program: its button's picture)
  int helpId = 0;
  // (zoo.exe ZTResearchItem::loadConfig 0x590e00: cost through the float
  // reader 0x4b37c3, the rest whole numbers)
  float cost = 0;
  int order = 0;
  int target = 0;
  int effect = 0;
  int effectVal[3] = {0, 0, 0}; // effectval1-3: which, how much, how (add / set / percent)
  float progress = 0; // work done
  bool done = false;
  // The times a rename cheat applied its effect without its being done
  // (zoo.exe 0x607001 -> researchApplyEffect 0x58fb83; ours: not saved - the
  // original's save holds a program's progress alone)
  int cheatApplied = 0;
};

struct ResearchCategory {
  int nameId = 0;
  std::string file;
  std::string name;
  int expansion = 0; // 0 Zoo Tycoon, 1 Dinosaur Digs, 2 Marine Mania
  int helpId = 0;
  std::vector<ResearchProgram> programs;
};

struct ResearchFunding {
  std::string key; // none, min, normal, max
  std::string name; // "%s normal"
  // A month's cost and work, read as floats (zoo.exe researchBranchLoad
  // 0x590832: each funding= section's name as a number, cost and work
  // through the float reader 0x4b37c3)
  float cost = 0;
  float work = 0;
};

struct ResearchBranch {
  int nameId = 0;
  std::string file;
  std::string name;
  std::string noProgramIcon;
  std::vector<ResearchCategory> categories;
  std::vector<ResearchFunding> funding;
  int fundingLevel = 0;
  std::vector<bool> enabled; // the categories' checkboxes (all on)
  int currentCategory = -1, currentProgram = -1;
};

class Research {
  friend class SaveGame; // (saving and loading a game)
public:
  static Research &get();

  // Reads research.cfg and its files once (later calls do nothing)
  void load(ResourceManager *resource_manager, bool force = false);
  // The tree a game's script names in its [start] research= entries (zoo.exe
  // applyStartSettings 0x58ed1f), read again only when they differ from the
  // tree held; its programs are then picked afresh (restart() to clear them)
  void loadTree(ResourceManager *resource_manager, const std::vector<std::string> &entries);
  // The entries the tree held was read from
  std::vector<std::string> tree;

  std::vector<ResearchBranch> &branches() { return this->list; }
  ResearchBranch *branch(int index) {
    return index >= 0 && index < (int)this->list.size() ? &this->list[index]
                                                        : nullptr;
  }
  // The program a branch is working on (nullptr: none left)
  ResearchProgram *current(ResearchBranch &branch);
  // The next program of a category (lowest order not done), if any can be
  // researched now
  ResearchProgram *nextIn(ResearchCategory &category);
  // Picks what a branch researches next
  void pick(ResearchBranch &branch);
  // The research tick (zoo.exe 0x41f1ba): every 3 s of play each branch's
  // program gains its funding's work / 120 (the work a month); done at its
  // cost, the next one picked. The tick's share of the month's cost is paid
  // only while a program's being worked on, and only if the zoo has it: pay
  // (branch, dollars) says whether it was paid - no money, no progress.
  // completed: each program finished; finishedBranch: a branch with none left
  struct Tick {
    std::vector<ResearchProgram *> completed;
    std::vector<std::string> finishedBranches;
  };
  Tick advance(float seconds, const std::function<bool(int branch, double amount)> &pay);
  // An animal house's programs (research effect 1: its collections, the
  // free one from the start): those researched for a building of that
  // cNameID, by upkeep, cheapest first (zoo.exe 0x58ff14). effectVal: upkeep
  // a month (replacing its cUpkeep), adult and child happiness (replacing
  // its cAdultChange / cChildChange)
  std::vector<const ResearchProgram *> collectionFor(int nameId) {
    std::vector<const ResearchProgram *> out;
    for (ResearchBranch &b : this->list)
      for (ResearchCategory &c : b.categories)
        for (ResearchProgram &p : c.programs)
          if (p.effect == 1 && p.target == nameId && (p.done || p.cost <= 0 || p.cheatApplied > 0))
            out.push_back(&p);
    std::stable_sort(out.begin(), out.end(), [](const ResearchProgram *a, const ResearchProgram *b) {
      return a->effectVal[0] < b->effectVal[0];
    });
    return out;
  }
  // A new game: nothing researched, funding none, programs picked afresh
  void restart() {
    for (ResearchBranch &b : this->list) {
      for (ResearchCategory &c : b.categories)
        for (ResearchProgram &p : c.programs) {
          p.progress = 0;
          p.done = false;
          p.cheatApplied = 0;
        }
      b.fundingLevel = 0;
      b.enabled.assign(b.categories.size(), true);
      this->pick(b);
    }
    this->tickClock = 0;
  }
  float tickClock = 0;

private:
  std::vector<ResearchBranch> list;
  bool loaded = false;
  void build(ResourceManager *resource_manager, const std::vector<std::string> &entries);
  bool canResearch(const ResearchProgram &program) const;
};

#endif // RESEARCH_HPP
