#ifndef FEATURES_HPP
#define FEATURES_HPP

#include <string>
#include <vector>

// Our additions and changes to the original game, each a switch: off is
// always the original's behaviour. Flipped in game from the dev console
// ("features", "set <name> on|off"); an options menu comes much later.
namespace Features {
struct Switch {
  const char *name;
  const char *about;
  bool *value;
};

inline bool allUnlocked = true;   // freeform: every item from day one (off: month by month)
inline bool fenceModes = true;    // fence drag modes, Tab cycles (off: follows the mouse)
inline bool staffPaths = true;    // staff keep to paths, idle on them (off: roam open ground)
inline bool smoothRoutes = true;  // walkers' routes straightened (off: tile to tile)
inline bool mapTooltips = true;   // tool hints over the map (off: buttons only)
// HDR10 output on an HDR monitor, from the next start (off: an ordinary SDR
// picture). Game Options > Display, kept in zoo.ini [user] hdroutput
inline bool hdrOutput = false;
inline bool elevatedPaths = true; // ZT2-style walkways and stairs (off: none, as ZT1)
inline bool pathModes = true;     // path drags bend once, Tab cycles (off: follows the mouse)
inline bool wheelZoom = true;     // the mouse wheel zooms the map, never past a zoom button a scenario has greyed (off: it doesn't zoom, as the original - zoo.exe 0x4b072d is set only by the zoom buttons)
inline bool hotkeys = true;       // Esc puts the bulldozer away, Ctrl+Z undoes (off: the button only; a right click puts it away either way, as the original)
inline bool mods = true;          // mods switched on in the mods folder are loaded (off: the original's files only)
inline bool modMenu = true;       // the main menu's Get New Zoo Tycoon Items opens the Mod Menu (off: as the original)
inline bool updateChecks = true;  // startup checks in an official install (off: manual checks only; Updater.hpp)
inline bool misnamedArt = true;   // art the original ships under a misspelt name is used (off: those animations stay missing)
inline bool optionsWindow = true; // Game Options as a window with every setting, also on the main menu (off: the original side panel)
inline bool tankGroundBack = true; // a tank taken away leaves the ground as it was (off: the sunken hole stays, as the original)
inline bool noFenceOnPath = false; // fences and tank walls can't be built across a path (off, the default: they can, as the original - the Dinosaur Digs tutorial's exhibit crosses paving)
inline bool modFilter = true;     // the buy panels' content filter has a Mods choice (off: All and the three packs, as the original)
inline bool customMaps = true;    // freeform maps from mods (a map design over one of the game's maps) are listed and play (off: the game's maps only)
inline bool infoClosesLists = false; // an information window closes the bottom bar's open list (off: the list stays open under it, as the original)
inline bool smartStack = true;   // windows that would cover one another are placed beside it (off: where the original puts them)
inline bool dragWindows = true;  // every window can be dragged by its title and keeps its place (off: only those the original lets you drag)
inline bool suitabilityAdvice = true; // recommendations name what an unhappy animal's exhibit lacks (off: as the original, which can say "well suited")
inline bool tankClip = true;     // a tank animal's art is cut off at the water's edge (off: as the original, its body drawn on over the wall)
inline bool showStatus = true;   // the Show Script says why a show can't start or what it's doing, a grandstand's panel names its show (off: no such lines, as the original)
// addition: themed celebrations through the year (Celebrations.hpp) - the
// date shows its day, news a few days ahead, flyovers and guest colours on
// New Year, Valentine's Day, the zoo's birthday, Halloween and Christmas
// weeks. Look and sound only: the calendar, goals, books and rating are
// untouched. Off: the original's date and nothing else (#314)
inline bool celebrations = false;
// A cheat, switched in the Mod Menu or Game Options > Mods (the
// same switch): spending's still on the books, but the cash never goes down
// and anything can be bought (ZooSim::unlimited). Saved as Extras
// infinitemoney
inline bool infiniteMoney = false;

// addition: visual day/night cycle, lamp pools and directional ground shadows.
// Off by default: the original game's constant daylight, with no lighting pass.
inline bool dayNightLighting = false;
// addition: the 24-hour HUD clock on its own - not a player's switch any more
// (the clock comes with the day/night cycle and the speed control,
// gameTimeNeeded); kept for the HUD checks that draw it alone
inline bool showGameTime = false;
// addition: attached 1x/2x/5x HUD control; off restores the original controls.
inline bool fastForward = false;
// addition: the clock is shown while its own switch is on, and while the
// day/night cycle or the speed control is (you need the time with them).
// Each switch keeps its own setting: turning one off never hides the clock
// another still needs, and off all three is the original's date alone
inline bool gameTimeNeeded() { return dayNightLighting || fastForward; }
inline bool gameTimeShown() { return showGameTime || gameTimeNeeded(); }

inline std::vector<Switch> &all() {
  static std::vector<Switch> list = {
      {"daynight", "a twelve-minute day and night cycle, lights at dusk and directional scenery shadows; visual only (off: the original's constant daylight)", &dayNightLighting},
      {"fastforward", "an attached speed button cycles normal, double and five-times speed without changing pause (off: original controls and normal speed)", &fastForward},
      {"allunlocked", "freeform items all available from the start (off: released month by month)", &allUnlocked},
      {"fencemodes", "fence drag modes, Tab to cycle (off: the fence follows the mouse)", &fenceModes},
      {"staffpaths", "staff take paths and idle on them (off: wander open ground)", &staffPaths},
      {"smoothroutes", "routes straightened where the way is clear (off: tile by tile)", &smoothRoutes},
      {"maptooltips", "tool hints shown over the map (off: only on buttons)", &mapTooltips},
      {"elevatedpaths", "raised walkways and stairs, the wheel sets the height (off: none, as ZT1)", &elevatedPaths},
      {"pathmodes", "path and walkway drags bend once, Tab to cycle (off: the path follows the mouse)", &pathModes},
      {"hotkeys", "Esc puts the bulldozer away, Ctrl+Z undoes, Q / E turn an object being placed, Alt+Enter or F11 switches full screen (off: their buttons only)", &hotkeys},
      {"wheelzoom", "the mouse wheel zooms the map in and out, as far as the zoom buttons allow - not past one a scenario has greyed (off: the wheel doesn't zoom, as the original; the zoom buttons only)", &wheelZoom},
      {"mods", "mods switched on in the mods folder are loaded over the game's files (off: the original's files only)", &mods},
      {"modmenu", "the Mod Menu - your mods on or off, their folder - from Game Options' Mods (with the original options panel: the main menu's Get New Zoo Tycoon Items) (off: none, as the original, whose download service is gone)", &modMenu},
      {"updatechecks", "an installed official build checks for updates when it starts, and asks before downloading (off: Check now still works in Game Options > Updates)", &updateChecks},
      {"misnamedart", "Marine Mania art the game's files name wrongly (its own art, shipped under a misspelt name: the hammerhead's thrash, the marlin's, shadows) is found and shown (off: missing, as the original)", &misnamedArt},
      {"tankgroundback", "a tank taken away puts its ground back as it was before it sank - heights and terrain (off: the sunken hole stays, as the original)", &tankGroundBack},
      {"nofenceonpath", "fences and tank walls can't be built across a path (off: they can be, as the original - a tank then asks to clear the path before it fills)", &noFenceOnPath},
      {"modfilter", "the buy panels' content filter (All, Zoo Tycoon, Dinosaur Digs, Marine Mania) has a Mods choice too: only what your switched-on mods add or change (off: the original's four choices)", &modFilter},
      {"custommaps", "freeform maps made in the ZT1 Lab, from mods switched on, are in the map list and play - a map design over one of the game's maps: its ground, paths, fences and objects (off: the game's own maps only)", &customMaps},
      {"infocloseslists", "opening an information window (an animal, a guest, a keeper...) closes the bottom bar's open list - Animals, Guests, Exhibits or Staff - so it doesn't cover the window (off: the list stays open, as the original)", &infoClosesLists},
      {"smartstack", "a window opening where it would cover another open window goes beside it instead - above it, or to its left (off: where the original puts it, over the other)", &smartStack},
      {"dragwindows", "every window can be dragged by its title bar and stays where you leave it, next time too (off: only the windows the original lets you drag - Zoo Status, Recommendations, plaques, messages - and only until the game closes)", &dragWindows},
      {"suitabilityadvice", "while an animal's exhibit is less suitable than its kind wants, its Zookeeper Recommendations name each part costing it - native objects, foliage, rocks, hills, terrain - and never say the exhibit is well suited (off: as the original, which names only parts far off and can call an exhibit that angers an animal well suited)", &suitabilityAdvice},
      {"showstatus", "the Show Script window has a line under its lists saying why its show can't start yet (no water, no home tank, no species, no tricks, no marine specialist) or what the show is doing, a trick it can't do says (unavailable), and a grandstand's window names the show tank it serves (off: none of these, as the original)", &showStatus},
      {"tankclip", "a tank animal is drawn only as far as the water goes: its art is cut off at the glass, so a big fish turning by a wall no longer shows its head and tail over it, out across the ground (off: its whole sprite, as the original drew it)", &tankClip},
      {"celebrations", "themed celebrations through the year, for looks and sound only: the date shows its day (25 Dec, Year 1), news a few days ahead, a biplane over New Year and the zoo's birthday, witches through Halloween week and guests and buildings in the Halloween colours on 31 October, Santa through Christmas week, guests in pink on Valentine's Day; the calendar, goals, books and rating are not changed (off: the original's date and its own 15 September, 31 October and 25 December events only)", &celebrations},
      {"infinitemoney", "a cheat: buy anything whatever your cash - spending still shows in the zoo's finances, but your cash never goes down, and research, conservation and marketing are always paid for (off: the zoo's money, as the original)", &infiniteMoney},
      {"optionswindow", "Game Options opens as a window with every setting - graphics, sound, controls, gameplay - and the main menu has it too (off: the original's side panel, and no main menu entry)", &optionsWindow},
  };
  return list;
}
} // namespace Features

#endif // FEATURES_HPP
