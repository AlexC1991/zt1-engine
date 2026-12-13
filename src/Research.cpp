#include "Research.hpp"

#include <algorithm>
#include <cstdlib>

#include <mutex>
#include <random>

#include <SDL3/SDL.h>

#include "IniReader.hpp"
#include "ItemCatalog.hpp"
#include "ResourceManager.hpp"

Research &Research::get() {
  static Research research;
  return research;
}

static std::mt19937 &rng() {
  static std::mt19937 generator{std::random_device{}()};
  return generator;
}

static std::mutex &loadingLock() {
  static std::mutex loading; // see ItemCatalog::load
  return loading;
}

void Research::load(ResourceManager *rm, bool force) {
  std::lock_guard<std::mutex> lock(loadingLock());
  if (force) { this->list.clear(); this->loaded = false; }
  if (this->loaded)
    return;
  this->loaded = true;
  this->build(rm, {"research.cfg"});
}

void Research::loadTree(ResourceManager *rm, const std::vector<std::string> &entries) {
  this->load(rm); // (the menu's preload finished first)
  std::lock_guard<std::mutex> lock(loadingLock());
  if (entries == this->tree)
    return;
  this->list.clear();
  this->build(rm, entries);
}

// The tree from [start] research= entries (zoo.exe applyStartSettings
// 0x58ed1f): the tree emptied (0x5b0cb4), then each entry split at its last
// '.' and every resource starting with up to the first 6 letters before it
// and ending with the part after (min(dot, 6) at 0x58ef3e; 0x4b41f2 walks
// the matches in order) read for its [branches] branch= files (0x59064e) -
// so research.cfg brings researd.cfg and researe.cfg, respanda.cfg
// respandd.cfg, and resnoa.cfg resnoa2.cfg; a branch named as one already
// read adds its categories to it
void Research::build(ResourceManager *rm, const std::vector<std::string> &entries) {
  this->tree = entries;
  ItemCatalog::get().load(rm);

  auto text = [rm](IniReader *ini, const std::string &section,
                   const std::string &key) {
    int id = ini->getInt(section, key, 0);
    return id ? rm->getString(id) : std::string();
  };

  std::vector<std::string> branchFiles;
  for (std::string entry : entries) {
    std::transform(entry.begin(), entry.end(), entry.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    entry.erase(0, entry.find_first_not_of(" \t"));
    entry.erase(entry.find_last_not_of(" \t") + 1);
    const size_t dot = entry.rfind('.');
    if (dot == std::string::npos || dot + 1 >= entry.size())
      continue;
    std::vector<std::string> roots = rm->listResources(entry.substr(0, std::min<size_t>(dot, 6)), entry.substr(dot));
    std::sort(roots.begin(), roots.end());
    for (const std::string &file : roots) {
      IniReader *root = rm->getIniReader(file);
      if (!root)
        continue;
      for (const std::string &f : root->getList("branches", "branch"))
        branchFiles.push_back(f);
      delete root;
    }
  }
  for (const std::string &branchFile : branchFiles) {
    IniReader *b = rm->getIniReader(branchFile);
    if (!b)
      continue;
    ResearchBranch branch;
    branch.file = branchFile;
    branch.name = text(b, "branch", "name");
    branch.nameId = b->getInt("branch", "name", 0);
    branch.noProgramIcon = b->get("branch", "noprogicon");
    for (const std::string &key : b->getList("branch", "funding")) {
      ResearchFunding f;
      f.key = key;
      f.name = text(b, key, "name");
      f.cost = static_cast<float>(std::atof(b->get(key, "cost", "0").c_str()));
      f.work = static_cast<float>(std::atof(b->get(key, "work", "0").c_str()));
      branch.funding.push_back(f);
    }
    for (const std::string &categoryFile : b->getList("branch", "category")) {
      IniReader *c = rm->getIniReader(categoryFile);
      if (!c)
        continue;
      ResearchCategory category;
      category.file = categoryFile;
      // (its expansion= key: the category loader 0x590b76 reads it at 0x590c84)
      category.expansion = c->getInt("category", "expansion", 0);
      category.name = text(c, "category", "name");
      category.nameId = c->getInt("category", "name", 0);
      category.helpId = c->getInt("category", "helpid", 0);
      for (const std::string &programFile : c->getList("category", "program")) {
        IniReader *p = rm->getIniReader(programFile);
        if (!p)
          continue;
        ResearchProgram program;
        program.file = programFile;
        program.name = text(p, "research", "name");
        program.nameId = p->getInt("research", "name", 0);
        program.icon = p->get("research", "icon");
        program.entityIcon = p->get("research", "entityicon");
        program.helpId = p->getInt("research", "helpid", 0);
        program.cost = static_cast<float>(std::atof(p->get("research", "cost", "0").c_str()));
        program.order = p->getInt("research", "order", 0);
        program.target = p->getInt("research", "target", 0);
        program.effect = p->getInt("research", "effect", 0);
        for (int k = 0; k < 3; k++)
          program.effectVal[k] = p->getInt("research", "effectval" + std::to_string(k + 1), 0);
        category.programs.push_back(program);
        delete p;
      }
      branch.categories.push_back(category);
      delete c;
    }
    delete b;
    // An expansion's branch adds its categories to the base game's: the one
    // of the same name ID (0x59064e: [branch] name against each held
    // branch's +0xc - Breeding the T. rex's 23053 and 23052, neither with a
    // text, stay two)
    ResearchBranch *same = nullptr;
    for (ResearchBranch &existing : this->list)
      if (existing.nameId == branch.nameId)
        same = &existing;
    if (same)
      same->categories.insert(same->categories.end(), branch.categories.begin(),
                              branch.categories.end());
    else
      this->list.push_back(branch);
  }
  for (ResearchBranch &branch : this->list) {
    branch.enabled.assign(branch.categories.size(), true);
    this->pick(branch);
  }
  for (ResearchBranch &branch : this->list) {
    ResearchProgram *p = this->current(branch);
    SDL_Log("[Research] %s: %zu categories, researching %s", branch.name.c_str(),
            branch.categories.size(), p ? p->name.c_str() : "nothing");
  }
}

// Whether a program can be researched now: a new animal or object only
// while the zoo can't buy it yet; a house's exhibit, or training for a kind
// of staff, once the zoo has that house or staff
bool Research::canResearch(const ResearchProgram &program) const {
  const CatalogItem *target =
      program.target ? ItemCatalog::get().findName(program.target) : nullptr;
  bool available = target && target->unlockMonth == 0;
  switch (program.effect) {
  case 0:
    return !available;
  case 1:
  case 2:
    return program.target == 0 || available;
  default:
    return true;
  }
}

Research::Tick Research::advance(float seconds, const std::function<bool(int branch, double amount)> &pay) {
  Tick t;
  this->tickClock += seconds;
  while (this->tickClock >= 3.0f) {
    this->tickClock -= 3.0f;
    for (int i = 0; i < static_cast<int>(this->list.size()); i++) {
      ResearchBranch &b = this->list[i];
      if (b.funding.empty())
        continue;
      const ResearchFunding &f = b.funding[std::clamp(b.fundingLevel, 0, static_cast<int>(b.funding.size()) - 1)];
      // (nothing being researched: nothing paid - zoo.exe 0x41f1ba skips the
      // branch with no program)
      ResearchProgram *p = this->current(b);
      // (no program, or its category unchecked: nothing paid, and the branch
      // picks again at once - zoo.exe 0x41f1ba tests the category's +0x34
      // and runs 0x5b09f6 either way, so unchecking the category being
      // researched moves research at the next tick, not at the click)
      if (!p || b.currentCategory >= (int)b.enabled.size() || !b.enabled[b.currentCategory]) {
        this->pick(b);
        continue;
      }
      if (f.work <= 0)
        continue;
      // (the tick's share of a month's cost, if the zoo has it - spendCash
      // only when it's no more than the cash: none paid, no progress)
      if (!pay(i, f.cost / 120.0))
        continue;
      p->progress += f.work / 120.0f;
      if (p->progress < p->cost)
        continue;
      p->progress = p->cost;
      p->done = true;
      t.completed.push_back(p);
      this->pick(b);
      if (!this->current(b))
        t.finishedBranches.push_back(b.name);
    }
  }
  return t;
}

ResearchProgram *Research::nextIn(ResearchCategory &category) {
  // The lowest order with programs left is the one being worked through
  int lowest = -1;
  for (const ResearchProgram &p : category.programs)
    if (!p.done && (lowest < 0 || p.order < lowest) && this->canResearch(p))
      lowest = p.order;
  for (ResearchProgram &p : category.programs)
    if (!p.done && p.order == lowest && this->canResearch(p))
      return &p;
  return nullptr;
}

// zoo.exe 0x5b09f6 (the branch's pick, run by the tick 0x41f1ba): clears the
// branch's category and program, then goes through the checked categories
// (+0x34) in order: a program already begun (progress above 0, under its
// cost) is taken at once; otherwise the lowest order among every checked
// category's unfinished programs is found, and one of the programs with that
// order is chosen at random (the original's rand()).
// ours: a program that can't be researched yet (canResearch) is left out
void Research::pick(ResearchBranch &branch) {
  branch.currentCategory = branch.currentProgram = -1;
  int lowest = -1;
  for (int c = 0; c < (int)branch.categories.size(); c++) {
    if (c < (int)branch.enabled.size() && !branch.enabled[c])
      continue;
    ResearchCategory &category = branch.categories[c];
    for (int i = 0; i < (int)category.programs.size(); i++) {
      const ResearchProgram &p = category.programs[i];
      if (p.done || p.progress >= p.cost || p.cost <= 0 || !this->canResearch(p))
        continue;
      if (p.progress > 0) {
        branch.currentCategory = c;
        branch.currentProgram = i;
        return;
      }
      if (lowest < 0 || p.order < lowest)
        lowest = p.order;
    }
  }
  std::vector<std::pair<int, int>> candidates;
  for (int c = 0; c < (int)branch.categories.size(); c++) {
    if (c < (int)branch.enabled.size() && !branch.enabled[c])
      continue;
    ResearchCategory &category = branch.categories[c];
    for (int i = 0; i < (int)category.programs.size(); i++) {
      const ResearchProgram &p = category.programs[i];
      if (!p.done && p.progress < p.cost && p.cost > 0 && this->canResearch(p) && p.order <= lowest)
        candidates.push_back({c, i});
    }
  }
  if (candidates.empty())
    return;
  std::uniform_int_distribution<size_t> pickOne(0, candidates.size() - 1);
  auto chosen = candidates[pickOne(rng())];
  branch.currentCategory = chosen.first;
  branch.currentProgram = chosen.second;
}

ResearchProgram *Research::current(ResearchBranch &branch) {
  if (branch.currentCategory < 0 ||
      branch.currentCategory >= (int)branch.categories.size())
    return nullptr;
  ResearchCategory &c = branch.categories[branch.currentCategory];
  if (branch.currentProgram < 0 || branch.currentProgram >= (int)c.programs.size())
    return nullptr;
  return &c.programs[branch.currentProgram];
}
