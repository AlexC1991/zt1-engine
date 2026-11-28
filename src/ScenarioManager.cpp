#include "ScenarioManager.hpp"
#include "ResourceManager.hpp"
#include "Utils.hpp"
#include "Features.hpp"
#include "IniReader.hpp"
#include "Settings.hpp"
#include "LangText.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>
#include <vector>

// --- ENCODING FIX: Convert Windows-1252 to UTF-8 ---
static std::string cp1252_to_utf8(const std::string &str) {
  std::string out;
  for (unsigned char c : str) {
    if (c < 128) {
      out += c;
    } else {
      switch (c) {
      case 0x91:
        out += "\xE2\x80\x98";
        break; // Left Single Quote
      case 0x92:
        out += "\xE2\x80\x99";
        break; // Right Single Quote
      case 0x93:
        out += "\xE2\x80\x9C";
        break; // Left Double Quote
      case 0x94:
        out += "\xE2\x80\x9D";
        break; // Right Double Quote
      case 0x96:
        out += "\xE2\x80\x93";
        break; // En Dash
      case 0x97:
        out += "\xE2\x80\x94";
        break; // Em Dash
      case 0xA0:
        out += " ";
        break; // NBSP -> Space
      default:
        out += (char)(0xC0 | (c >> 6));
        out += (char)(0x80 | (c & 0x3F));
        break;
      }
    }
  }
  return out;
}

static std::string trim(const std::string &str) {
  if (str.empty())
    return "";
  size_t first = str.find_first_not_of(" \t\r\n");
  if (std::string::npos == first)
    return "";
  size_t last = str.find_last_not_of(" \t\r\n");
  return str.substr(first, (last - first) + 1);
}

// FIX: Sanitize that PRESERVES blank lines (Double Newlines)
static std::string loadRawText(ResourceManager *rm, const std::string &path) {
  int size = 0;
  void *content = rm->getFileContent(path, &size);
  if (!content || size <= 0)
    return "";

  std::string text((char *)content, size);
  free(content);

  // 1. Normalize Line Endings (\r\n -> \n)
  std::string clean;
  for (char c : text) {
    if (c == '\r')
      continue; // Skip CR, keep LF
    clean += c;
  }

  // 2. Fix Encoding (Boxes)
  return cp1252_to_utf8(clean);
}

// --- STRING FORMATTER ---
static std::string formatGoalString(const std::string &raw, IniReader *ini,
                                    const std::string &section,
                                    ResourceManager *rm) {
  std::string result = raw;

  int val = ini->getInt(section, "value", 0);
  int arga = ini->getInt(section, "arga", 0);
  if (arga == 0)
    arga = ini->getInt(section, "targa", 0);

  // Replace %d (Numbers)
  size_t pos = result.find("%d");
  if (pos != std::string::npos)
    result.replace(pos, 2, std::to_string(val));

  pos = result.find("%d");
  if (pos != std::string::npos)
    result.replace(pos, 2, std::to_string(arga));

  // Replace %s OR %r (Strings/Resources)
  size_t posS = result.find("%s");
  size_t posR = result.find("%r");
  size_t targetPos = std::string::npos;

  if (posS != std::string::npos)
    targetPos = posS;
  if (posR != std::string::npos) {
    if (targetPos == std::string::npos || posR < targetPos)
      targetPos = posR;
  }

  if (targetPos != std::string::npos) {
    if (arga > 0) {
      std::string name = rm->getString(arga);
      name = cp1252_to_utf8(name);
      if (name.empty())
        name = std::to_string(arga);
      result.replace(targetPos, 2, name);
    }
  }
  return result;
}

// --- CLASS IMPLEMENTATION ---

ScenarioManager::ScenarioManager(ResourceManager *resource_manager)
    : resource_manager(resource_manager) {
  SDL_Log("ScenarioManager initialized");

  // Initialize the scenario database with all scenarios
  database.initialize();
  SDL_Log("ScenarioDatabase initialized with %d entries", database.getCount());
}

ScenarioManager::~ScenarioManager() {
  scenarios.clear();
  freeform_maps.clear();
}

// zoo.exe 0x52428d (ZTScenarioMgr's constructor): every scenar*.cfg the
// resources hold (0x4b41f2, "scenar" + .cfg, a name of 12 letters or less,
// in name order) - scenario.cfg, scenarj (Dinosaur Digs), scenark (Marine
// Mania), scenarl and the updates' scenar01..03, scenar40..42 - each
// section a list entry by its name, a later file's taking it over; one with
// expansion= only when those expansions are in (DAT_0063858c & it == it).
// measured 11-22: the Lab's Play original lists Holiday Tree Farm, Surf
// and Turf, Arctic and Beach Resort Zoo, which ours (scenario, scenarj,
// scenark only) left out
void ScenarioManager::loadScenarios() {
  const Expansion e = Utils::getExpansion();
  const int have = (e == Expansion::DINOSAUR_DIGS || e == Expansion::ALL ? 1 : 0) |
                   (e == Expansion::MARINE_MANIA || e == Expansion::ALL ? 2 : 0);
  for (const std::string &file : resource_manager->listResources("scenar", ".cfg")) {
    if (file.size() > 12 || file.find('/') != std::string::npos)
      continue;
    IniReader *reader = resource_manager->getIniReader(file);
    if (!reader)
      continue;
    SDL_Log("Loading scenarios from %s", file.c_str());
    parseScenarioConfig(reader, have);
    delete reader;
  }
  SDL_Log("Loaded %zu scenarios total", scenarios.size());
}

void ScenarioManager::loadFreeformMaps() {
  IniReader *reader = nullptr;

  // Expansion 1: Dinosaur Digs
  if (Utils::getExpansion() >= Expansion::DINOSAUR_DIGS) {
    SDL_Log("Loading freeform maps from freeform1.cfg...");
    const char *dd_ff[] = {"freefo01.cfg", "freeform1.cfg", "freeform2.cfg",
                           "xfreeform1.cfg", nullptr};
    for (int i = 0; dd_ff[i] != nullptr; i++) {
      reader = resource_manager->getIniReader(dd_ff[i]);
      if (reader) {
        SDL_Log("Found Dinosaur Digs freeform: %s", dd_ff[i]);
        parseFreeformConfig(reader);
        delete reader;
        break;
      }
    }
  }

  // Expansion 2: Marine Mania
  if (Utils::getExpansion() >= Expansion::MARINE_MANIA) {
    SDL_Log("Loading freeform maps from freeform2.cfg...");
    const char *mm_ff[] = {"freefo02.cfg",  "freeform2.cfg",  "freeform3.cfg",
                           "freeform6.cfg", "xfreeform2.cfg", "xfreeform3.cfg",
                           nullptr};
    for (int i = 0; mm_ff[i] != nullptr; i++) {
      reader = resource_manager->getIniReader(mm_ff[i]);
      if (reader) {
        SDL_Log("Found Marine Mania freeform: %s", mm_ff[i]);
        parseFreeformConfig(reader);
        delete reader;
        break;
      }
    }
  }

  // The original lists the expansion maps first, then the base game's
  // Base Game
  SDL_Log("Loading freeform maps from freeform.cfg...");
  reader = resource_manager->getIniReader("freeform.cfg");
  if (reader) {
    parseFreeformConfig(reader);
    delete reader;
  }

  // Maps made in the ZT1 Lab, from mods switched on (the "custommaps" switch):
  // each freeform/*.scn of a mod that isn't one of the game's lists already,
  // with its name in [freeform] title= (there's no string table entry for
  // it), its description in the .txt beside it as the game's
  if (Features::customMaps) {
    std::set<std::string> listed;
    for (const FreeformMap &m : freeform_maps)
      listed.insert(Utils::string_to_lower(m.path));
    for (const std::string &file : resource_manager->listResources("freeform", ".scn")) {
      if (!resource_manager->fromMod(file) || listed.count(Utils::string_to_lower(file)))
        continue;
      IniReader *scn = resource_manager->getIniReader(file);
      if (!scn)
        continue;
      FreeformMap map;
      map.path = file;
      map.name = cp1252_to_utf8(scn->get("freeform", "title"));
      map.iconPath = scn->get("freeform", "icon");
      map.size = scn->get("freeform", "size");
      const bool design = !scn->get("start", "design").empty();
      delete scn;
      if (!design || map.name.empty())
        continue;
      if (map.size.empty())
        map.size = "Medium";
      std::string txt = file.substr(0, file.size() - 4) + ".txt";
      int size = 0;
      if (void *data = resource_manager->getFileContent(txt, &size)) {
        map.description = cp1252_to_utf8(std::string(static_cast<char *>(data), size));
        free(data);
        map.description.erase(std::remove(map.description.begin(), map.description.end(), '\r'), map.description.end());
      }
      SDL_Log("A map from a mod: %s (%s)", map.name.c_str(), file.c_str());
      freeform_maps.push_back(map);
    }
  }

  SDL_Log("Loaded %zu freeform maps", freeform_maps.size());
}

void ScenarioManager::parseScenarioConfig(IniReader *reader, int expansions) {
  for (const std::string &section : reader->getSections()) {
    if (section.empty())
      continue;

    std::string scenarioPath = reader->get(section, "scenario");
    if (scenarioPath.empty())
      continue;
    const int needs = reader->getInt(section, "expansion", 0);
    if (needs && (expansions & needs) != needs)
      continue;

    ScenarioInfo info;
    info.id = section;
    info.scenarioPath = scenarioPath;

    info.nameId = reader->getUnsignedInt(section, "name", 0);
    if (info.nameId > 0) {
      info.name = cp1252_to_utf8(resource_manager->getString(info.nameId));
    }
    if (info.name.empty())
      info.name = "Scenario: " + section;

    info.locks = reader->getList(section, "locks");

    // Sync with database
    if (database.getScenario(info.id)) {
      info.isLocked = (database.getState(info.id) == ScenarioState::LOCKED);
      info.stateMessage = database.getStateMessage(info.id);
      info.iconPath = database.getStateIcon(info.id);
    } else {
      // Default behavior for scenarios not in database (e.g. custom ones)
      // Check legacy lock logic if needed, or assume unlocked
      // For now, if it has 'locks' in .cfg, we might want to respect that,
      // but our database is the new source of truth.
      // Let's assume unlocked if not in database, unless it's a known
      // scenario.
      info.isLocked = false;
      info.stateMessage = "";
      info.iconPath = "ui/scenario/iconp/iconp"; // Default unlocked
    }
    info.unlocks = reader->getList(section, "unlocks");
    // (a section another file had already: this one now, 0x524d45)
    auto same = std::find_if(scenarios.begin(), scenarios.end(), [&](const ScenarioInfo &o) { return o.id == info.id; });
    if (same != scenarios.end())
      *same = info;
    else
      scenarios.push_back(info);
  }
}

void ScenarioManager::parseFreeformConfig(IniReader *reader) {
  // First, load raw freeform.cfg to parse comments for size categories
  std::map<std::string, std::string> sizeCategories;

  int cfgSize = 0;
  void *cfgData = resource_manager->getFileContent("freeform.cfg", &cfgSize);
  if (cfgData && cfgSize > 0) {
    std::string cfgContent((char *)cfgData, cfgSize);
    free(cfgData);

    // Parse comments to find size categories
    std::string currentSize = "Medium"; // Default
    std::stringstream ss(cfgContent);
    std::string line;

    while (std::getline(ss, line)) {
      // Remove CR if present
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }

      // Check for size category comments
      if (!line.empty() && line[0] == ';') {
        std::string comment = line.substr(1);
        // Convert to uppercase for comparison
        std::string upper;
        for (char c : comment)
          upper += toupper(c);

        if (upper.find("SMALL") != std::string::npos) {
          currentSize = "Small";
        } else if (upper.find("MEDIUM") != std::string::npos) {
          currentSize = "Medium";
        } else if (upper.find("LARGE") != std::string::npos) {
          currentSize = "Large";
        }
        continue;
      }

      // Check for freeform= lines
      if (line.find("freeform=") != std::string::npos ||
          line.find("Freeform=") != std::string::npos) {
        size_t eqPos = line.find('=');
        if (eqPos != std::string::npos) {
          std::string path = trim(line.substr(eqPos + 1));
          // Convert to lowercase for lookup
          std::string lowerPath;
          for (char c : path)
            lowerPath += tolower(c);
          sizeCategories[lowerPath] = currentSize;
        }
      }
    }
  }

  // Now parse the maps using IniReader
  std::vector<std::string> mapPaths = reader->getList("freeform", "freeform");
  for (const std::string &path : mapPaths) {
    if (path.empty())
      continue;
    FreeformMap map;
    map.path = path;

    // Look up size category
    std::string lowerPath;
    for (char c : path)
      lowerPath += tolower(c);
    auto it = sizeCategories.find(lowerPath);
    if (it != sizeCategories.end()) {
      map.size = it->second;
    } else {
      map.size = "Medium"; // Default
    }

    // The .scn's [freeform] section names the map (a string-table id, e.g.
    // 27010 = "Small Beach (Small)") and its preview picture (icon=)
    if (IniReader *scn = resource_manager->getIniReader(path)) {
      uint32_t nameId = scn->getUnsignedInt("freeform", "name", 0);
      if (nameId > 0)
        map.name = cp1252_to_utf8(resource_manager->getString(nameId));
      map.iconPath = scn->get("freeform", "icon");
      delete scn;
    }

    // The .txt next to the .scn holds the description
    std::string txtPath = path;
    if (txtPath.size() > 4)
      txtPath = txtPath.substr(0, txtPath.size() - 4) + ".txt";
    int size = 0;
    void *data = resource_manager->getFileContent(txtPath, &size);
    if (data) {
      std::string raw((char *)data, size);
      free(data);
      map.description = cp1252_to_utf8(raw);
      map.description.erase(std::remove(map.description.begin(),
                                        map.description.end(), '\r'),
                            map.description.end());
      while (!map.description.empty() && map.description.back() == '\n')
        map.description.pop_back();
    }

    if (map.name.empty())
      map.name = map.description.empty() ? "Map: " + map.path : map.description;

    map.startingCash = 50000;
    freeform_maps.push_back(map);
  }
}

const ScenarioInfo *ScenarioManager::getScenario(int index) const {
  if (index >= 0 && index < (int)scenarios.size())
    return &scenarios[index];
  return nullptr;
}

const FreeformMap *ScenarioManager::getFreeformMap(int index) const {
  if (index >= 0 && index < (int)freeform_maps.size())
    return &freeform_maps[index];
  return nullptr;
}

// FIX: Just return the sanitized string. Don't wrap it here.
// Let UiText.cpp handle the wrapping dynamically.
std::string
ScenarioManager::loadScenarioDescription(const std::string &scenarioPath) {
  size_t lastSlash = scenarioPath.find_last_of('/');
  if (lastSlash == std::string::npos)
    return "No description available.";
  std::string folder = scenarioPath.substr(0, lastSlash + 1);

  // The scenario's own story: its [desc] story=, a named TEXT resource of
  // the language DLLs (zoo.exe 0x4f00f6, as the in-game Scenario
  // Information reads it). Measured 11-28, the Lab's Play original: Holiday
  // Tree Farm (scn18, from the Updates folder, no start.txt beside it) shows
  // its story; ours had "No description available."
  if (IniReader *scn = this->resource_manager->getIniReader(scenarioPath)) {
    std::string key = scn->get("desc", "story");
    delete scn;
    while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back())))
      key.pop_back();
    while (!key.empty() && std::isspace(static_cast<unsigned char>(key.front())))
      key.erase(key.begin());
    if (!key.empty()) {
      std::string story = langText(key);
      while (!story.empty() && (story.back() == '\n' || story.back() == ' '))
        story.pop_back();
      if (!story.empty())
        return story;
    }
  }

  // (else the folder's text: start.txt (Tutorials) > p01.txt > desc.txt)
  std::vector<std::string> tryFiles = {folder + "start.txt", folder + "p01.txt",
                                       folder + "exstart.txt",
                                       folder + "desc.txt"};

  for (const std::string &file : tryFiles) {
    // Use loadRawText to get UTF-8 string with newlines intact (including
    // blank lines)
    std::string desc = loadRawText(this->resource_manager, file);
    if (!desc.empty())
      return desc;
  }
  return "No description available.";
}

std::vector<std::string>
ScenarioManager::loadScenarioObjectives(const std::string &scenarioPath) {
  // Check if we have hardcoded objectives in the database first
  for (const auto &scenario : database.getAllScenarios()) {
    // Check if paths match (simplistic check, but effective given current data)
    // Normalize paths to be sure
    std::string dbPath = scenario.scenarioPath;
    std::string reqPath = scenarioPath;

    // Simple substring check since paths might be relative/absolute
    // e.g. "scenario/scn01/scn01.scn"
    if (reqPath.find(dbPath) != std::string::npos ||
        dbPath.find(reqPath) != std::string::npos) {

      if (!scenario.useFileObjectives && !scenario.objectives.empty()) {
        return scenario.objectives;
      }
    }
  }

  std::vector<std::string> objectives;
  std::set<std::string> uniqueObjectives;

  IniReader *reader = resource_manager->getIniReader(scenarioPath);
  if (reader) {
    // First, collect all goals that are children of chain goals
    // These are tutorial steps and shouldn't be shown as main objectives
    std::set<std::string> childGoals;
    std::vector<std::string> goalKeys = reader->getList("goals", "goal");

    for (const std::string &sectionName : goalKeys) {
      // Check if this is a chain goal (rtype=2) that has child goals
      int rtype = reader->getInt(sectionName, "rtype", 0);
      if (rtype == 2) {
        // Get all child goals from this chain
        std::vector<std::string> children =
            reader->getList(sectionName, "child");
        for (const std::string &child : children) {
          childGoals.insert(child);
        }
      }
    }

    for (const std::string &sectionName : goalKeys) {
      // Skip if this goal is a child of a chain (tutorial step)
      if (childGoals.count(sectionName) > 0)
        continue;

      // Skip chain goals themselves (they don't have text, just children)
      int rtype = reader->getInt(sectionName, "rtype", 0);
      if (rtype == 2)
        continue;

      bool isHidden = reader->getInt(sectionName, "hidden", 0) == 1;
      if (isHidden)
        continue;

      int textId = reader->getInt(sectionName, "text", 0);

      if (textId > 0) {
        std::string objText = resource_manager->getString(textId);
        objText = cp1252_to_utf8(objText); // Fix boxes

        if (!objText.empty()) {
          objText =
              formatGoalString(objText, reader, sectionName, resource_manager);

          if (uniqueObjectives.find(objText) == uniqueObjectives.end()) {
            objectives.push_back(" - " + objText);
            uniqueObjectives.insert(objText);
          }
        }
      }
    }
    delete reader;
  }

  // Fallback: Comments (Tutorial 1)
  if (objectives.empty()) {
    std::string scnContent = loadRawText(this->resource_manager, scenarioPath);
    if (!scnContent.empty()) {
      std::stringstream ss(scnContent);
      std::string line;
      while (std::getline(ss, line)) {
        std::string clean = trim(line);
        if (!clean.empty() && clean[0] == ';') {
          std::string text = trim(clean.substr(1));
          if (text.empty() || text.find("$Id") != std::string::npos ||
              text.length() < 5)
            continue;

          if (isupper(text[0]) || text[0] == '"') {
            if (text.front() == '"' && text.back() == '"')
              text = text.substr(1, text.length() - 2);
            text = cp1252_to_utf8(text);

            if (uniqueObjectives.find(text) == uniqueObjectives.end()) {
              objectives.push_back(" - " + text);
              uniqueObjectives.insert(text);
            }
          }
        }
      }
    }
  }

  return objectives;
}

void ScenarioManager::syncWithDatabase() {
  SDL_Log("Syncing scenarios with database state...");

  for (auto &scenario : scenarios) {
    std::string lowerName = scenario.name;
    std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(),
                   ::tolower);

    // Determine expansion from name prefix
    bool isDinoDigs = (lowerName.find("dinosaur digs") != std::string::npos);
    bool isMarineMania = (lowerName.find("marine mania") != std::string::npos);

    // Determine difficulty from name
    bool isTutorial = (lowerName.find("tutorial") != std::string::npos);
    bool isBeginner = (lowerName.find("beginner") != std::string::npos);
    bool isIntermediate = (lowerName.find("intermediate") != std::string::npos);
    bool isAdvanced = (lowerName.find("advanced") != std::string::npos &&
                       lowerName.find("very advanced") == std::string::npos);
    bool isVeryAdvanced =
        (lowerName.find("very advanced") != std::string::npos);

    // Default: Tutorials and Beginners are unlocked, others locked
    if (isTutorial || isBeginner) {
      scenario.isLocked = false;
      scenario.stateMessage = "";
    } else {
      scenario.isLocked = true;

      // Set lock message based on expansion and difficulty
      if (isDinoDigs) {
        if (isIntermediate) {
          scenario.stateMessage =
              "You must complete all of the Dinosaur Digs beginner scenarios "
              "to unlock this scenario.";
        } else if (isAdvanced) {
          scenario.stateMessage =
              "You must complete all of the Dinosaur Digs intermediate "
              "scenarios to unlock this scenario.";
        } else {
          scenario.stateMessage =
              "You must complete all of the Dinosaur Digs advanced scenarios "
              "to unlock this scenario.";
        }
      } else if (isMarineMania) {
        // Special case: Super Zoo is always unlocked
        if (lowerName.find("super zoo") != std::string::npos) {
          scenario.isLocked = false;
          scenario.stateMessage = "";
        } else if (isIntermediate) {
          scenario.stateMessage =
              "You must complete all of the Marine Mania beginner scenarios "
              "to unlock this scenario.";
        } else if (isAdvanced) {
          scenario.stateMessage =
              "You must complete all of the Marine Mania intermediate "
              "scenarios to unlock this scenario.";
        } else {
          scenario.stateMessage =
              "You must complete all of the Marine Mania advanced scenarios "
              "to unlock this scenario.";
        }
      } else {
        // Base game
        if (isIntermediate) {
          scenario.stateMessage =
              "You must complete all of the Zoo Tycoon beginner scenarios to "
              "unlock this scenario.";
        } else if (isAdvanced) {
          scenario.stateMessage =
              "You must complete all of the Zoo Tycoon intermediate scenarios "
              "to unlock this scenario.";
        } else {
          scenario.stateMessage =
              "You must complete all of the Zoo Tycoon advanced scenarios to "
              "unlock this scenario.";
        }
      }
    }

    // Open or not, and done, as the original keeps them (zoo.exe 0x58eb28,
    // 0x4cae6a: zoo.ini [scenario] - every locks= name at 1 or less opens it,
    // its own unlocks= name at 1 or less is done; 3 when absent, 0x4cab6a:
    // a win keeps 1, a loss 2). The list's icon (0x4cacf3): done iconc,
    // open iconp, else iconf
    auto done = [](const std::string &token) { return Settings::getInt("scenario", token, 3) <= 1; };
    const bool open = std::all_of(scenario.locks.begin(), scenario.locks.end(), done);
    scenario.isLocked = !open;
    if (open)
      scenario.stateMessage = "";
    const bool completed = !scenario.unlocks.empty() && done(scenario.unlocks.front());
    scenario.iconPath = completed ? "ui/scenario/iconc/iconc"
                        : open    ? "ui/scenario/iconp/iconp"
                                  : "ui/scenario/iconf/iconf";
  }

  SDL_Log("Synced %d scenarios with database", (int)scenarios.size());
}

// zoo.exe 0x4cacf3 (the list filled) walks the scenario manager's map in
// order (0x4cae17: the n-th node, +0x1c its name id) - a map keyed by the
// .cfg sections' names, aa, ab ... gd across scenario.cfg, scenarj, scenark,
// scenarl and the updates' files. measured: the Lab's Play original lists
// the tutorials aa..ag first, then ba..bi, ca..cn and on, Southeast Asian
// (cn) after Aquatic Show Park (cl); ours had sorted by difficulty and name
void ScenarioManager::sortAsListed() {
  std::stable_sort(scenarios.begin(), scenarios.end(),
                   [](const ScenarioInfo &a, const ScenarioInfo &b) { return a.id < b.id; });
  SDL_Log("Sorted scenarios by their section names");
}