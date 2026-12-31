#ifndef UI_GAME_SCREEN_HPP
#define UI_GAME_SCREEN_HPP

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "UiElement.hpp"
#include "UiOptions.hpp"
#include "../Staff.hpp"
#include "../Animals.hpp"
#include "../Guests.hpp"
#include "../PlacedObjects.hpp"
#include "../OriginalConstants.hpp"

class UiButton;
class UiImage;
class UiLayout;
class UiListBox;
class ZooSim;
class Shows;
class Fences;
class UiScrollingRegion;
class UiText;
struct CatalogItem;

// ============================================================================
// THE IN-GAME SCREEN (ui/gamescrn.lyt)
// ============================================================================
// The original's in-game screen is a stack of layouts: the HUD (main.lyt)
// and its panels (buya.lyt, buyobj.lyt, ...), each hidden until opened and
// drawn in order of their [LayoutInfo] layer. The buy panels are layer 1
// and the HUD layer 2, so the panels slide out from under the toolbar.
//
// A HUD button with action=3 target=<layout id> toggles that panel; the
// toolbar buttons are a radio set, so opening one closes the others. A
// panel's close button (action=2 target=<its id>) closes it again.
// ============================================================================
class UiGameScreen : public UiElement {
  friend class SaveGame;
public:
  UiGameScreen(ResourceManager *resource_manager, const std::string &mainLayout,
               const std::string &screenLayout);
  ~UiGameScreen();

  UiAction handleInputs(std::vector<Input> &inputs) override;
  void draw(SDL_Renderer *renderer, SDL_Rect *layout_rect) override;
  // ours: with the UI's text drawn after its art (RenderSettings::UiPass), the
  // open windows go in groups, back to front, each its art then its text: a
  // window over another starts a new one, or the text of the one behind
  // showed through it. How many; and the one draw() draws (-1: all)
  int drawGroups(SDL_Renderer *renderer, SDL_Rect *layout_rect);
  int drawGroup = -1;

  // addition: the optional visual cycle extends the native date well along the bar.
  // An empty time restores the untouched original date/pause presentation.
  void setDateTime(const std::string &calendar, const std::string &time = "");

  // addition: session-only speed selection; changing it never changes Pause.
  void setGameSpeed(int speed);
  int gameSpeed() const { return this->selectedSpeed; }
  std::function<void(int)> onGameSpeed;
  SDL_Rect speedButtonRect() const;
  // ours: where the extended date well and its text were last drawn (checks)
  SDL_Rect getDateTimeWell() const { return this->dateTimeWell; }
  SDL_Rect getDateTimeTextRect() const { return this->dateTimeTextRect; }

  // Searches the HUD, then the panels
  UiElement *getElementById(int id);

  // The Zoo Status panel (zooinfo.lyt): what it shows about the zoo
  struct ZooInfo {
    std::string name;        // the entrance's
    double admission = 22.0; // adult; children pay half
    long cash = 0;
    long placedValue = 0;    // purchase cost of everything on the map
    // The zoo's value as the rating counts it (cash and every object's and
    // animal's price, zoo.exe zooRatingUpdate 0x41f881, kept in the books'
    // row 15), what Finances shows as Zoo Value (0x52fa39); -1 not yet
    long value = -1;
    int rating = 0;          // zoo rating, 0-100
    std::string month;       // the current month ("Jan")
    int staffCount = 0;
    int animalCount = 0, exhibitCount = 0, guestCount = 0, attractionCount = 0;
    int benefactorCount = 0; // zoo members (Number of Zoo Benefactors)
  };
  void setZooInfo(const ZooInfo &info);
  // Zoo Status while it's open: shown again every 10 s of real time, not
  // while paused (zoo.exe 0x401644, from 0x41a281); at once when a building
  // is placed (0x41739a)
  void zooStatusTick(uint64_t nowMs, bool paused);
  void forceZooStatus();
  // The game clock and books the panels show and charge funding to
  void setSim(ZooSim *sim);

  // Whether a point (layout units) is on the HUD, a panel or a dialog (the
  // map doesn't get the mouse there)
  bool isOverHud(int x, int y) const;
  // The fence picked in Buy Habitat while it is open (its .ai file; empty:
  // none)
  std::string fenceToolFile() const;
  // The staff picked in Hire Staff while it is open (its .ai file)
  std::string staffToolFile() const;
  // Hire Staff's facing (0-3: its icons' SE, SW, NW, NE), which its rotate
  // arrows turn for the DRT base (zoo.exe 0x63e46c)
  int staffToolFacing() const;
  // The path picked on Buy Habitat's Paths tab while it is open
  std::string pathToolFile() const;
  // Staff: their panels (Staff Information, ui/infostf.lyt; Staff List,
  // ui/mulstaff.lyt) and what their buttons ask of the world
  enum class StaffRequest { PickUp, Fire, Assign, Track, Select };
  void setStaff(Staff *staff, std::function<void(StaffRequest, int)> request);
  // ours: whether the zoo view is still picking exhibits for a keeper (the
  // Assign toggle goes off once it isn't)
  std::function<bool()> staffAssigning;
  void showStaff(int id);
  // A DRT base clicked on the map: its own panel (drt.lyt, 1400)
  void showDrt(int id);
  int shownDrtId() const { return this->shownDrt; }
  int shownStaffId() const { return this->shownStaff; }
  // Hire Staff's info plaque (splaque.lyt, 33) for a staff type's .ai, or
  // none (zoo.exe 0x481648)
  void showStaffPlaque(const std::string &file);
  const std::string &staffPlaqueShown() const { return this->staffPlaqueFile; }
  // Adopt Animals' info plaque (plaque.lyt, 27) for an animal's .ai, or
  // none (zoo.exe 0x483157)
  void showAdoptPlaque(const std::string &file);
  const std::string &adoptPlaqueShown() const { return this->adoptPlaqueFile; }
  void refreshStaff();
  // The bulldozer is on (the HUD's Clear Objects button)
  bool bulldozerOn() const;
  void bulldozerOff();
  // Q / E with something to put down: it turns (as the rotate buttons)
  void rotateHeld(int step);
  // The HUD's view toggles (main.lyt, ZUPDATE): 1066 foliage, 1067
  // buildings, 1068 guests; on (shown) to start, a click hides them
  bool viewShown(int id) const;
  // Adopt Animals: the animal picked and then its male or female button
  // (its .ai file; empty: none). A right click drops it.
  std::string animalToolFile(bool &female) const;
  // Adopt Animals' facing (0-3, as its icons), its rotate arrows' (zoo.exe
  // 0x63bb50), handed to the zoo view with the animal (0x4df56d)
  int animalToolFacing() const;
  // An object picked to place: Buy Objects' shelters, toys, buildings and
  // scenery, Adopt Animals' shelters and toys, Buy Habitat's foliage and
  // rocks (its .ai file and price; empty: none), and the facing its icon
  // shows (0 SE, 1 SW, 2 NW, 3 NE)
  std::string objectToolFile(int &cost, int &facing) const;
  void clearAnimalPick() { this->animalPick.clear(); }
  // A right click over the map: the animal or object picked is let go (as
  // the original: nothing picked in the grid)
  void dropPicks();
  // Buy Habitat's gate button (manual entrance placement): on or off, and
  // whether there's an exhibit for it
  bool gateMode() const;
  void setGateMode(bool on);
  std::function<bool()> exhibitsExist;
  // Animal Information (ui/infoanm.lyt) and what its buttons ask of the
  // world
  enum class AnimalRequest { PickUp, Sell, Select, Track };
  void setAnimals(Animals *animals, std::function<void(AnimalRequest, int)> request);
  void showAnimal(int id);
  // Opens an information window (6 animal, 9 guest, 17 staff, 20/21 building)
  void openInfo(int id);
  // The Animal List (mulanim.lyt, 16) and Guest List (mulguest.lyt, 12)
  void setupLists();
  // A building's paint tab and colour picker (over its Building
  // Information: infocomC.lyt 302, color.lyt 37)
  void setupColours();
  void refreshColours(UiLayout *building, PlacedObjects::Object *o, bool commerce);
  int colourPart = 0;
  std::vector<int> colourChoices; // the picker's buttons' palettes, in order
  void refreshLists();
  // Whether an animal / guest passes one of the lists' filters (0 all)
  bool animalPasses(const Animals::Member &m, int filter) const;
  bool guestPasses(const Guests::Guest &g, int filter) const;
  int shownAnimalId() const { return this->shownAnimal; }
  void refreshAnimal();
  // ours: a bar's value in Animal Information (for the checks), -1 if none
  int animalBarValue(int elementId) const;
  int animalBarBand(int elementId) const; // its colour: 0 red, 1 yellow, 2 green
  // Zookeeper Recommendations (ui/keprinfo.lyt): what would make an
  // animal happier, each line's text and whether it's a warning (red)
  std::function<std::vector<std::pair<std::string, bool>>(int)> animalAdvice;
  // Its Exhibit Suitability, 0-100
  std::function<int(int)> animalSuitability;
  void showAdvice(int id);
  // Guest Information (ui/infogst.lyt): happiness, drink, food, restroom
  // and energy bars; time in the park, favourite animal; thoughts
  void setGuests(Guests *guests, std::function<std::string(int)> animalName) {
    this->guests = guests;
    this->animalName = animalName;
  }
  void showGuest(int id);
  // Its PickupGuest (3416, ZUPDATE1's infogst.lyt): the guest held
  std::function<void(int)> guestPickUp;
  std::function<void(int)> guestTrack; // the view to follow it (-1 nothing)
  // A guest's name typed (its id, the name): set, then the rename cheats
  std::function<void(int, const std::string &)> guestRenamed;
  // A staff member's name typed (its id, the name): set, then the cheats
  std::function<void(int, const std::string &)> staffRenamed;
  // An exhibit's name typed (the name): the exhibit name cheats (0x5aee66),
  // then it is set
  std::function<void(const std::string &)> exhibitRenamed;
  // An animal's name typed (its id, the name): set, then the cheats
  std::function<void(int, const std::string &)> animalRenamed;
  // Building Information: a stand's (infocom.lyt: price, sell, totals and
  // averages, items sold) or another building's (infoncm.lyt: visitors)
  void setObjects(PlacedObjects *objects, std::function<void(int)> sell) {
    this->objects = objects;
    this->sellBuilding = sell;
  }
  void showBuilding(int id);
  void refreshBuilding();
  int monthNumber = 0; // months played (for "Months in operation")
  // The building shown's cLowCost and cHighCost (its .ai; 1 when not set,
  // ZTBuildingType::setDefaults 0x4c042c)
  float shownLowCost = 1, shownHighCost = 1;
  void refreshGuest();

  // Modal dialogs: ui/newname.lyt (a name to type, OK) and ui/confirm.lyt
  // (a question, Yes / No)
  void askName(const std::string &prompt, const std::string &initial,
               std::function<void(const std::string &)> done);
  void askConfirm(const std::string &message, std::function<void()> yes);
  // A scenario popup (confirmm.lyt, 45200: its picture, the text, OK) - an
  // award's, a donation's
  void popup(const std::string &image, const std::string &message);
  // The same with a scenario's own keys (zoo.exe loadScenarioPopup 0x5a1b15):
  // its layout (45100 confirml: the tutorials' bigger one; 45200 confirmm;
  // 45000 confirm) and the pictures and words set on the elements at the
  // layout's id + 1 background, + 2 icon, + 4 image 1, + 5 image 2, + 6 message
  struct ScenarioPopup {
    int layout = 45200;
    std::string background, icon, image1, image2, text;
    bool modal = true; // (pause=1 or modal=1: the game held till it's read)
  };
  void popup(const ScenarioPopup &spec);
  // A list's picked row as the tutorials' rule 11 reads it (zoo.exe 0x61bb06:
  // the list's +0x37c; -1 no such list) and its text. The content filter's
  // list is 22900: All, Zoo Tycoon, Dinosaur Digs, Marine Mania
  int listSelection(int id);
  std::string listText(int id);
  // A button pressed by the game itself (the tutorials' goalFire 2/1, 0x506f04):
  // a click in its middle, as the player's; the action it asked for
  UiAction clickElement(int id);
  // The same popup with Yes and No (zoo.exe 0x4ff63c's 4: the scenario's
  // ending, scenarioComplete 0x48a408)
  // (image: the picture in its image 1, 45204 - the scenario's ending's)
  void popupYesNo(const std::string &message, std::function<void()> yes, std::function<void()> no,
                  const std::string &image = "");
  // A question with Yes, No and Cancel (zoo.exe showDialog 0x4fff2c ->
  // 0x4ff63c style 3: confirm.lyt 45000 with its question picture, Yes
  // 45010, No 45011 and Cancel 45013 at their x / y, OK hidden; the answer
  // 6 / 7 / 2 from the buttons' targets). Cancel only closes it
  void askYesNoCancel(const std::string &message, std::function<void()> yes, std::function<void()> no);
  // (checks) Cancel pressed; an element of the dialog up
  void cancelDialog();
  UiElement *dialogElement(int id) const;
  bool dialogOpen() const { return this->dialog.layout != nullptr; }
  // The awards the zoo has received (Zoo Status: Zoo Awards, list 4124)
  void setAwards(const std::vector<int> &awards) { this->awards = awards; this->awardsListed = -1; }
  // The scenario page (Scenario Information, ui/zooinfo4.lyt, id 803) as the
  // game's goals give it: the scenario's name and story, and a line (text
  // and state icon) for each goal shown. Asked for when the page opens and,
  // with Zoo Status open, on its tick (zoo.exe 0x4f004a)
  struct ScenarioPage {
    std::string name, story;
    std::vector<std::pair<std::string, std::string>> lines;
  };
  std::function<ScenarioPage()> scenarioPage;
  // (checks) its elements as listed
  void refreshScenarioPage();
  UiLayout *scenarioPageLayout() const { return this->scenarioPanel; }
  // The tutorials' reminder bar (ui/objectve.lyt, id 45400: its Message button
  // 45406 across the top): shown with this text, or put away with "" - a
  // click on it is onObjectiveClick (objectve_Message_click 0x4a09f8)
  void setObjective(const std::string &text);
  std::string objectiveText() const { return this->objective; }
  void clickObjective();
  std::function<void()> onObjectiveClick;
  // the last dialog closed, none waiting (the goals held by a modal popup go
  // on then, as the original's goal round does once its dialog returns)
  std::function<void()> onDialogsGone;
  // A notice with just OK and the exclamation mark ("Plains Zebra 2 has
  // escaped.")
  void tell(const std::string &message);
  // An escaped animal's alert (zoo.exe escapeAlert 0x58cb88): the OK notice
  // with the exclaim icon, not modal - the game goes on behind it - and one
  // only: another while it's up (or waiting) puts its words in its place
  void alert(const std::string &message);
  // the dialog up holds the game (a modal one: popups with pause=, questions,
  // names - not an alert)
  bool dialogHolds() const { return this->dialog.layout != nullptr && this->dialog.held; }
  bool hasDialog() const { return this->dialog.layout != nullptr; }
  // The elements a scenario's goals have greyed out (trigger 2/3-6, 12-16):
  // a panel's own refresh doesn't light them again till a goal does
  void setScenarioDisabled(int id, bool off) {
    if (off)
      this->scenarioOff.insert(id);
    else
      this->scenarioOff.erase(id);
  }
  bool scenarioDisabled(int id) const { return this->scenarioOff.count(id) > 0; }
  std::set<int> scenarioOff;
  // (checks) the open dialog's message, and it answered: Yes / OK, or No
  std::string dialogMessage() const;
  void answerDialog(bool yes);
  void drawDialog(SDL_Renderer *renderer, SDL_Rect *layout_rect);
  // The Options window (the optionswindow extra: the disk button and Esc
  // open it in place of the original's side panel)
  UiOptions *options = nullptr;
  bool optionsOpen() const;

  // The exhibits (Exhibit/Show List, ui/mulhab.lyt)
  void setFences(Fences *fences, std::function<void(float, float)> centreOn);
  // A tank changed with Tank Adjustment's buttons: what it was before (the
  // walls' height, the base's step, the water's purity) and what it cost,
  // for Undo
  std::function<void(Fences::TankChange what, int tank, int before, double paid)> onTankChange;
  // The buy panels list again (a new month unlocked things), keeping what
  // is picked
  void refreshCatalog();
  // Opens the Exhibit/Show List on an exhibit (clicked on the map)
  void showExhibit(int id);
  void setShows(Shows *shows) { this->shows = shows; }
  // (beside: opened by the Exhibit/Show List's pick, the list left open)
  void showShow(int id, bool beside = false);
  void refreshShow();
  // (checks) the frequency list's row picked, as a click on it does
  void pickShowFrequency(int row);
  // Opens a tank filter's panel (filter.lyt: its name, Sell, its status
  // and upkeep)
  void showFilter(int index);
  int shownFilterIndex() const { return this->shownFilter; }
  // The message bar at the top: a warning for a few seconds (red, as the
  // original's "Zoo objects can only be placed inside the main zoo
  // wall."), and "The game is paused." while it is
  // The zoo's news (zoo.exe's message queue): on the message bar and kept
  // in the Message List, 25 at most, newest first; kind 0 general (white),
  // 1 good news (green), 2 urgent (red); the same news again within a
  // minute is dropped. A subject (an animal, guest, staff member) gets the
  // list's crosshair, and clicking it goes there.
  enum class Subject { None, Animal, Guest, Staff };
  void postMessage(const std::string &text, int kind = 0, Subject subject = Subject::None, int id = -1);
  void showMessage(const std::string &text, SDL_Color color = {255, 40, 40, 255},
                   Uint32 ms = 4000);
  void setPausedMessage(bool paused) { this->pausedMessage = paused; }
  // Tooltips, as the original: resting the cursor on a button shows its
  // help (lang string 30000 + its helpid: "Adjust wall up. Some animals
  // prefer a deep tank."); over the map, the tool's hint set here ("Click
  // to place a single fence piece, ...")
  void setWorldTip(const std::string &tip) { this->worldTip = tip; }
  // ours: where the tooltip was drawn this frame (the layout's pixels; w 0:
  // none) - the tool's mode box by the cursor keeps clear of it
  SDL_Rect shownTip{0, 0, 0, 0};
  // The tooltip that would show now (for tests): its text
  std::string tooltipText() const;
  void setMouse(int x, int y, Uint32 since) {
    this->mouseX = x;
    this->mouseY = y;
    this->mouseStill = since;
  }
  // A buy panel's grid scrolled to a row (for comparing pages with the
  // original); its last row it can scroll to
  int scrollBuyPanel(int panelId, int row);
  void refreshExhibits();
  const ZooInfo &zooInfo() const { return this->zoo; }

  bool isPanelOpen(int id) const;
  // Zoo Status' Commerce Building List: one row, and which of two comes first
  // by a column (0 name, 1 months open, 2 visitors, 3 profit, 4 profit a
  // month) - the numbers biggest first, smallest first when `up`
  struct CommerceRow {
    int id;
    std::string name, type;
    int months, visitors;
    double profit, average;
  };
  static bool commerceFirst(const CommerceRow &a, const CommerceRow &b, int column, bool up);
  // (checks) whether a column's header says smallest first
  bool commerceSortUp(int column) const { return column >= 0 && column < 5 && this->commerceUp[column]; }
  // The message bar held while the Message List is open (zoo.exe
  // message_Panel_show 0x4a03b4 sets the bar's flag +0x450, message_Panel_hide
  // 0x4a03fb clears it): the bar isn't drawn then (0x4197fc) or updated
  // (0x4fad0f); its message timer (0x4facad) goes on
  bool messageBarHeld() const { return this->isPanelOpen(29); }
  // The Help window (zoo.exe help.lyt, panel 38): a topic list - help.cfg's
  // [Topics] - and the topic's text; topic -1 is the one it was left on
  // (openHelp 0x484a32). Its About topic fills Version and product number
  // in: set by the program
  void openHelp(int topic = -1);
  int helpTopicShown() const { return this->helpShown; }
  size_t helpTopicCount() const { return this->helpTopics.size(); }
  std::string helpTopicText() const;
  std::string helpVersion, helpProductId;
  // Paths tab (our addition, elevatedpaths): the arrows under the list set
  // the walkway height, a line beside them says it
  std::function<void(int)> walkwayHeight;
  std::function<bool(const std::string &)> canRaise;
  void setWalkwayLabel(const std::string &text);
  // (tests) picks an item of an open buy panel's list by its file
  bool selectBuyItem(int panel, const std::string &file);
  // (checks) the file of the item a buy panel's list has selected, or ""
  std::string selectedBuyItem(int panel) const;
  // The exhibit (or tank) whose information is open, or -1
  int shownExhibitId() const { return this->isPanelOpen(30) ? this->shownExhibit : -1; }
  // ours (checks): an exhibit's row in the Exhibit List; its tabs' pages
  // shown as the tabs say (a tab clicked)
  int exhibitRow(int id) const {
    for (size_t i = 0; i < this->listedExhibits.size(); i++)
      if (this->listedExhibits[i] == id)
        return static_cast<int>(i);
    return -1;
  }
  void syncExhibitTabs();
  // ours (checks): the Exhibit List as a zoo just loaded leaves it (the UI's setup 0x5191b7: DAT_0063ead5 clear)
  void restartExhibitPages() { this->tankPageShown = false; }
  UiElement *exhibitElement(int id) const; // (in the Exhibit List only: ids 700-704 recur in other panels)
  // The exhibit whose gate the Exhibit List picked, selected (the arrow over
  // it), or -1: the list's own pick, not a keeper's (#266)
  int selectedGateExhibit() const {
    return this->isPanelOpen(30) && !this->exhibitLetGo && this->gateExhibit >= 0 &&
                   this->gateExhibit == (this->shownExhibit < 0 ? this->gateKept : this->shownExhibit)
               ? this->gateExhibit
               : -1;
  }
  // The exhibit shown, its tank's platform selected till a click on nothing
  // lets it go (the arrow over it), or -1
  int selectedTankExhibit() const {
    return this->exhibitLetGo ? -1 : this->shownExhibit < 0 ? this->gateKept : this->shownExhibit;
  }
  // A click on the map with nothing to select under it
  void pickNothing();
  // A click on the animal, guest or staff member that's selected already
  bool clickedAgain(int animal, int guest, int staff);
  // Sell Animal allowed, or not by a scenario (trigger 9)
  void allowSell(bool allowed);
  // Whether a point (layout units) is on an open panel (the wheel scrolls
  // its lists there rather than zooming the map)
  bool isOverPanel(int x, int y) const;
  // The building whose Building Information is open (-1: none)
  int shownBuildingId() const { return this->shownBuilding; }
  // ours: each layout on screen - the HUD's own and every open panel's (the
  // Lab's Play "elements" list)
  void forEachShownLayout(const std::function<void(UiLayout *)> &f) const {
    for (const Entry &e : this->entries)
      if (e.layout && (!e.panel || e.open))
        f(e.layout);
  }
  void setPanelOpen(int id, bool open);
  // Opens a panel as its HUD button would (closing the others) and, for a
  // buy panel, picks the tab for a category (empty: leave the tabs)
  void showPanel(int id, const std::string &category);
  // ESC: opens the game menu (Game Options), or closes it (or a drop-down
  // list) when open
  void toggleGameMenu();
  // ESC: closes what's on top (a dropped-down list, a question (as No),
  // the window opened last); false when nothing was open, and then ESC
  // opens the game menu
  bool closeTopmost();

  // Picks a panel's tab by its button id (e.g. the Terrain Types tab)
  void showTab(int panelId, int buttonId);
  // The content filter of a panel: drop its list down, or pick a choice
  // (0 all, 1 Zoo Tycoon, 2 Dinosaur Digs, 3 Marine Mania)
  void openFilter(int panelId);
  // The filter list, when it is down: drawn after everything else (its own
  // art and text passes, so no panel text shows through it)
  bool hasPopup() const { return this->filter.open; }
  void drawPopup(SDL_Renderer *renderer, SDL_Rect *layout_rect);
  void setFilter(int panelId, int choice);
  // The content filter every panel shares (0 All .. 3 Marine Mania; Mods: 0)
  int contentFilter() const {
    auto it = this->filterChoice.find(15);
    return it == this->filterChoice.end() || it->second == kFilterMods ? 0 : it->second;
  }
  // The filter's choices greyed, out of reach (zoo.exe applyStartSettings
  // 0x4576e4 -> 0x457754: a scenario's packs it hasn't got)
  std::set<int> filterOff;

private:
  std::unique_ptr<IniReader> dateTimeIni;
  std::unique_ptr<UiText> dateTimeText;
  std::string dateTime;
  SDL_Rect dateTimeWell = {};
  SDL_Rect dateTimeTextRect = {};
  int selectedSpeed = 1;
  bool speedDown = false;
  Uint32 speedPressUntil = 0; // (a click shown pressed in for a moment, however quick)
  SDL_Rect speedRect = {};
  SDL_Texture *speedArtwork = nullptr;
  SDL_Texture *speedNativeFaces[4] = {}; // Pause/Play, each native N/H face
  void drawSpeedControl(SDL_Renderer *renderer, const SDL_Rect &pause);
  void drawDateTime(SDL_Renderer *renderer);
  struct Entry {
    UiLayout *layout = nullptr;
    int id = 0;
    int layer = 0;
    bool panel = false;
    bool open = false;
    unsigned openedAt = 0;        // when it last opened (ESC closes the latest)
    bool crowded = false;         // (ours, smartstack: a bottom list with no room beside the others, so it lies over one)
    SDL_Rect rect = {0, 0, 0, 0}; // where it was last drawn
    // Its drag handle as the original marks it (the element with alias=-1:
    // Zoo Status' title, Recommendations', a plaque's...; 0: none)
    int handle = 0;
    // Dragged somewhere: drawn there (its top-left) until moved again
    bool moved = false;
    // (ours: the place came from zoo.ini, left in another size of window -
    // put wholly on the screen while it fits, until the player moves it)
    bool movedSaved = false;
    int moveX = 0, moveY = 0;
    // Its close button (the gold X: ui/sharedui/close), and - ours - the
    // lock beside it: locked, it can't be dragged (zoo.ini [Windows] l<id>)
    int closeId = 0;
    bool locked = false;
    SDL_Rect lockRect = {0, 0, 0, 0};
  };
  bool lockable(const Entry &e) const;
  // The entries back to front: as made, but (dragwindows) the windows by
  // when each was opened or last dragged
  std::vector<Entry *> drawOrder();
  std::vector<int> groupsOf(const std::vector<Entry *> &order);
  std::vector<Entry *> groupOrder; // (drawGroups' answer, kept for the frame's draws)
  std::vector<int> groupIds;
  // Whether a dragged window's place counts: with the dragwindows extra off,
  // only one dragged by the original's own handle, since the game started
  bool dragged(const Entry &e) const;
  // A window being dragged (its id; -1: none), where the mouse took it, and
  // whether it has moved yet (a click on the title doesn't move it)
  int dragId = -1, dragGrabX = 0, dragGrabY = 0, dragFromX = 0, dragFromY = 0;
  bool dragMoving = false;
  int lockDownId = -1; // (a window's lock held down: its id)
  bool beginDrag(int x, int y);
  void placePanels(SDL_Renderer *renderer, SDL_Rect *screen);
  unsigned openCount = 0;
  std::vector<Entry> entries; // in drawing order
  UiLayout *hud = nullptr;
  UiImage *messageBar = nullptr;
  std::string message;
  SDL_Color messageColor = {255, 255, 255, 255};
  Uint32 messageUntil = 0;
  bool pausedMessage = false;
  void drawMessage(SDL_Renderer *renderer, SDL_Rect *layout_rect);
  int mouseX = -1, mouseY = -1;
  Uint32 mouseStill = 0;
  std::string worldTip;
  void drawTooltip(SDL_Renderer *renderer, SDL_Rect *layout_rect);
  std::vector<UiButton *> panelButtons; // HUD buttons with action=3

  SDL_Rect panelRect(SDL_Renderer *renderer, const Entry &e,
                     SDL_Rect *screen);
  SDL_Rect anchorRect(const Entry &e, SDL_Rect *screen);

  // The buy panels (animals, objects, habitat, staff): their grid lists the
  // items of the chosen tab's category, and the picked item's name and
  // price show below it
  struct BuyPanel {
    int id = 0;
    UiScrollingRegion *region = nullptr;
    std::vector<UiButton *> tabs;
    std::string fixedCategory; // a panel without tabs (staff)
    UiText *title = nullptr;
    UiText *name = nullptr;
    UiText *cost = nullptr;
    UiText *duties = nullptr; // staff
    // The details under the grid (ids from the panel's layout; 0 = none)
    int male = 0, female = 0, info = 0, rotateLeft = 0, rotateRight = 0;
    int location = 0, habitat = 0, habitatFrame = 0, pref = 0, prefFrame = 0;
    int capacityLabel = 0, capacity = 0, era = 0;
    int fenceLabel = 0, fenceType = 0, gate = 0;
    UiLayout *layout = nullptr;
    std::string category;
    std::vector<const CatalogItem *> items;
    // which of its items' icons (0 SE, 1 SW, 2 NW, 3 NE): each panel its
    // own, as the original keeps one a panel (Adopt 0x63bb50, Objects
    // 0x63bba8, Build Exhibit 0x63bab8)
    int facing = 0;
    // each tab's last pick (category -> item file), picked again when the
    // tab comes back, as the original's 0x63bb18 (adoptListFill 0x4e334b)
    std::map<std::string, std::string> picked;
  };
  std::vector<BuyPanel> buyPanels;
  void setupBuyPanels();
  void refreshBuyPanel(BuyPanel &panel);
  void showItem(BuyPanel &panel, int index);
  // The rotate buttons: every item in that panel's grid turns a quarter,
  // all facing the same way (as in the original)
  void rotateItems(BuyPanel &panel, int step);
  const std::string &facingIcon(const BuyPanel &panel, const CatalogItem *item) const;
  // Which details the chosen tab shows, as the original does
  void showDetails(BuyPanel &panel, const CatalogItem *item);
  std::map<int, std::string> infoImages; // ui/infoimg.cfg: id -> image
  // Hire Staff (personel.lyt, 10): its pick let go - the texts emptied,
  // the labels and rotate arrows hidden, nothing held (zoo.exe
  // personel_Staff_off 0x4e6711)
  void hireStaffLetGo(BuyPanel &panel);
  // Its info plaque button and the plaque kept with what's held
  void refreshStaffPlaque();
  std::string staffPlaqueFile; // zoo.exe 0x63cf9c: the plaque's staff type
  // Adopt Animals' info plaque button and the plaque kept with what's held
  void refreshAdoptPlaque();
  std::string adoptPlaqueFile; // zoo.exe 0x64318c: the plaque's animal type

  // The Buy Habitat panel's Terrain Types and Terrain Height tabs, which
  // show ui/teraform.lyt over the panel
  struct Terrain {
    int type = 0;
    std::string icon, name;
    int cost = 0; // per tile
  };
  struct TerraformPage {
    UiLayout *panel = nullptr; // buldhab.lyt
    UiButton *typesTab = nullptr, *heightTab = nullptr;
    UiScrollingRegion *region = nullptr;
    UiImage *brush = nullptr;
    std::vector<std::string> brushes; // brush1 (1x1) .. brush5 (5x5)
    UiButton *plus = nullptr, *minus = nullptr;
    int brushIndex = 4;
    std::vector<Terrain> terrains;
    int selected = 0;
    bool shown = false;
    bool dozerGreyed = false; // the bulldozer's button, greyed by the page
    std::map<int, bool> covered; // the panel's own elements' hidden state
  } terraform;
  void setupTerraform();
  void refreshTerraform();
  void terraformBulldozer();
public:
  // The terrain brush's size, 1 to 5 tiles; 0 without the page. A zoo keeps
  // it with its view (see setTerraformSize)
  void putWindow(int id, int x, int y);
  std::vector<int> windowOrder();
  int terraformSize() const { return this->terraform.brushes.empty() ? 0 : this->terraform.brushIndex + 1; }
  void setTerraformSize(int size);
  // The terraform page as the player has set it: up or not, Terrain Types
  // or Height, the terrain picked (its type), the brush (1-5 tiles) and
  // the height tool (0 hills, 1 cliffs, 2 level hills, 3 level cliffs)
  struct TerraformState {
    bool active = false, painting = true;
    int type = 0, size = 2, mode = 0;
  };
  TerraformState terraformState() const;
  // What it costs so far (shown; negative: more than the zoo has) and
  // what Accept and Undo ask for
  void setTerraformCost(float cost);
  // (Terrain Types: a brush stroke's price where the brush is)
  void setTerrainStrokePrice(int price);
  std::function<void(bool accept)> terraformCommand;
private:

  // The research panel (research.lyt): its Status page (resrch1.lyt) shows
  // what each branch is working on; the Research and Conservation tabs
  // share one page (resrch2.lyt) listing that branch's categories, its
  // funding, and the shown category's program
  struct ResearchPanel {
    UiLayout *panel = nullptr;
    UiButton *researchTab = nullptr, *conservationTab = nullptr;
    int shownBranch = -1; // the category page's branch
    int shownFilter = -1; // and the content filter it was listed with
    std::vector<int> listed; // list row -> category
  } research;

  // The content filter: a panel's "All" button (action=1 target=152) drops
  // down ui/xpac.lyt's list - All, Zoo Tycoon, Dinosaur Digs, Marine Mania -
  // and the panel lists only that pack's items (by cExpansionID; research
  // categories by the pack that adds them)
  struct FilterPopup {
    UiLayout *layout = nullptr;
    UiListBox *list = nullptr;
    bool open = false;
    int owner = 0; // the panel it dropped down from
    // The game's list (All and the three packs), and the same a row taller
    // for Mods under them (Features::modFilter)
    UiLayout *packs = nullptr, *withMods = nullptr;
    UiListBox *packsList = nullptr, *withModsList = nullptr;
    IniReader *withModsIni = nullptr; // (withMods owns it: deleted with it)
  } filter;
  std::map<int, int> filterChoice; // panel id -> 0 all, 1..3 a pack, 4 mods
  int commerceColumn = 0;          // the Commerce Building List's header chosen
  bool commerceUp[5] = {};         // each column's direction (a click on the chosen header flips it)
  static constexpr int kFilterMods = 4;
  std::string filterLabel(int choice) const;

  // An action a button the game handles asked for (the game menu's Main
  // Menu and Exit Game), returned from the next handleInputs
  UiAction pendingAction = UiAction::NONE;
  // Whether an item of a pack (0..2) shows with a panel's filter (Mods:
  // only what a switched-on mod adds or changes)
  // An item of a buy panel's list by its [Member] lists (zoo.exe 0x4e8cc8)
  bool passesFilter(int panelId, const CatalogItem &item) const;
  bool passesFilter(int panelId, int expansion, bool fromMod = false) const {
    auto it = this->filterChoice.find(panelId);
    if (it != this->filterChoice.end() && it->second == kFilterMods)
      return fromMod;
    return it == this->filterChoice.end() || it->second == 0 ||
           it->second - 1 == expansion;
  }
  void setupResearch();
  void refreshResearch();

  struct Dialog {
    UiLayout *layout = nullptr;
    int textId = 0;          // the editable box (newname)
    std::string typed;
    std::function<void(const std::string &)> done;
    std::function<void()> yes;
    std::function<void()> no; // (No pressed)
    bool submit = false, cancel = false;
    bool dismiss = false; // (Cancel pressed: closed, nothing done)
    bool held = true;     // modal: the game held while it's up
    bool alert = false;   // an escape alert (alert())
    Uint32 closeAt = 0;   // closes itself then (SDL_GetTicks; 0: stays up)
  } dialog;
  std::string pendingAlert; // an alert waiting its turn, its latest words
  bool alertQueued = false;
  std::vector<std::function<void()>> dialogQueue; // waiting their turn
  void closeDialog();
  void handleDialog(std::vector<Input> &inputs);

  Fences *fences = nullptr;
  std::function<void(float, float)> centreOn;
  std::string walkwayText, fenceLabelText;
  UiLayout *exhibitPanel = nullptr;
  UiLayout *filterPanel = nullptr;
  Staff *staff = nullptr;
  std::function<void(StaffRequest, int)> staffRequest;
  UiLayout *staffPanel = nullptr, *staffList = nullptr;
  int shownStaff = -1, staffFilter = 0, staffListCount = -1;
  std::vector<int> listedStaff;
  // The Track button that's on, the view following what its window shows (0
  // none)
  int tracking = 0;
  void setTrack(UiLayout *z, int button, std::function<void()> follow);
  void trackOff();
  // Staff Information's exhibit list: the row last picked (-1 none)
  int keeperExhibitPick = -1;
  // The DRT base's panel, the base shown, when it's next refreshed (ms)
  UiLayout *drtPanel = nullptr;
  int shownDrt = -1;
  uint32_t drtRefreshAt = 0;
  bool drtRefreshNow = true;
  void refreshDrt();
  void pickStaffRow(int id);
  // The tile an exhibit's gate is on, its middle (false: no gate)
  bool exhibitGateTile(int id, float &x, float &y) const;
  void setupStaffPanels();
  void drawStaffPortrait(SDL_Renderer *renderer, int panel);
  std::string animalPick;
  bool animalPickFemale = false;
  Animals *animals = nullptr;
  std::function<void(AnimalRequest, int)> animalRequest;
  UiLayout *animalPanel = nullptr;
  int shownAnimal = -1;
  Guests *guests = nullptr;
  std::function<std::string(int)> animalName;
  int shownGuest = -1;
  PlacedObjects *objects = nullptr;
  std::function<void(int)> sellBuilding;
  int shownBuilding = -1;
  size_t guestThoughts = 0;
  std::string animalSexImage, animalTopThought;
  int animalCarer = 0; // (the plaque's picture shown: Animals::carerIndex)
public:
  // (the Lab's Play: snap - the next tooltip drawn saved as tooltip.bmp)
  bool tooltipShot = false;
private:
  // The original panel's Interface Size slider (Sound & Video), and its
  // live settings each frame
  UiScaleControl panelScale;
  void dragUiScale(SDL_Renderer *renderer);
  void setupAnimalPanel();
  struct HelpTopic {
    std::string title, text;
  };
  std::vector<HelpTopic> helpTopics;
  UiLayout *helpPanel = nullptr;
  int helpShown = -1, helpLast = 0;
  std::string helpRaw;
  void setupHelp();
  void refreshHelp();
  void showHelpTopic(int row);
  Shows *shows = nullptr;
  UiLayout *showPanelLayout = nullptr;
  int shownShow = -1;
  std::string showListSignature;
  void setupShows();
  bool showSelection(UiAction action);
  // The Game Options panel's settings pages, and the Extras tab
  void setupGameOptions();
  int extrasShownPage = 0; // ours: the Extras tab's page shown (more switches than fit)
  Uint32 tooltipDurationMs = 3000; // [UI] tooltipDuration (zoo.exe 0x539a66: 3000)
  int tooltipDelayMs = 1;          // [UI] tooltipDelay (drawTooltip)
  void drawAnimalPortrait(SDL_Renderer *renderer, int panel);
  // A panel's round window: who's shown, playing (drawRoundPicture)
  struct RoundPicture {
    int who = -1;
    Animation *art = nullptr;
    Uint32 drawn = 0, playedMs = 0;
  };
  std::map<int, RoundPicture> roundPictures;
  void drawRoundPicture(SDL_Renderer *renderer, int panel, int button, int who, Animation *a, int zoom = 0,
                        bool whilePaused = false);
  int shownFilter = -1;
  void setupFilterPanel();
  void refreshFilterPanel();
  std::vector<int> listedExhibits;
  std::vector<std::string> listedIcons; // each one's mini icon
  // The shown exhibit's Animals and Thoughts tabs, as listed
  std::vector<int> listedExhibitAnimals;
  std::vector<int> listedAnimalLooks, listedExhibitLooks; // which of its three list pictures each row has
  UiLayout *animalListPanel = nullptr, *guestListPanel = nullptr;
  // The Message List's messages, newest first, and how many are listed
  struct LoggedMessage {
    std::string text;
    int kind = 0;
    Subject subject = Subject::None;
    int id = -1;
    Uint32 at = 0;
  };
  std::vector<LoggedMessage> messageLog;
public:
  // zoo.ini [UI] minimumMessageInterval (zoo.exe 0x520a08), set at start
  static inline int minimumMessageInterval = Original::minimumMessageInterval;
  // ours: the Message List as kept, newest first (for the checks)
  size_t messageCount() const { return this->messageLog.size(); }
  const std::string &messageText(size_t i) const { return this->messageLog[i].text; }
private:
  int messageSerial = 0, messagesListedSerial = -1;
  size_t messagesListed = static_cast<size_t>(-1);
  std::string messageListTop;
  int animalFilter = 0, guestFilter = 0;
  std::vector<int> listedAnimals, listedGuests;
  int litAnimal = -1, litGuest = -1;
  int litExhibitAnimal = -1;
  std::vector<std::string> listedExhibitThoughts;
  int shownExhibit = -1, shownListCount = -1;
  int gateExhibit = -1;      // (the gate selected: selectedGateExhibit)
  int gateKept = -1;         // (its exhibit, when the list has none picked any more: clicked below its rows)
  bool exhibitLetGo = false; // (its gate or platform, let go: something else, or nothing, is selected)
  bool exhibitRowClicked = false; // (a row of the Exhibit List clicked, the lit one too)
  bool staffRowClicked = false;   // (and of the Staff List)
  void letBuildingGo();
  bool standShown = false; // (the building selected is a grandstand)
  bool sellAllowed = true;    // (zoo.exe 0x638856)
  // (the first tank picked since the zoo loaded has gone to Modify Tank:
  // zoo.exe DAT_0063ead5, set by 0x58b5ce, cleared by the UI's setup
  // 0x5191b7; the list just opened, its pages to settle: 0x46836c)
  bool tankPageShown = false, exhibitPagesDue = false;
  bool keeperPicking = false; // (a keeper's exhibit pick shows the list without selecting the gate)
  void setupExhibits();

  // Zoo Status: its pages' texts, graphs, marketing and admission
  ZooInfo zoo;
  uint64_t zooStatusDue = 0; // (zoo.exe 0x643670)
  ZooSim *sim = nullptr;
  UiLayout *zooPanel = nullptr;
  std::vector<int> awards;
  int awardsListed = -1, researchListed = -1;
  // Zoo Status's Commerce Building List (ZUPDATE zooinfo5.lyt) as listed
  std::vector<int> listedCommerce;
  std::string commerceShown;
  int commercePicked = -1;
  void chargeFunding(); // research, conservation, marketing a day
  struct MarketingLevel {
    std::string name; // "%s none"
    // (zoo.exe marketingLoadConfig 0x5916ff: each funding= section's name
    // and benefit as whole numbers, its cost through the float reader 0x4b37c3)
    float cost = 0;   // a month
    int benefit = 0;  // added to the rating that picks how often guests come
  };
  std::vector<MarketingLevel> marketing;
  int marketingLevel = 0;
public:
  // The marketing level's benefit (mktgnorm.cfg: 0 / 5 / 15 / 30): zoo.exe
  // 0x424375 adds it to the zoo rating when choosing the arrival chance
  // (the rating shown doesn't change)
  int marketingBenefit() const {
    return this->marketing.empty() ? 0 : this->marketing[std::clamp(this->marketingLevel, 0, (int)this->marketing.size() - 1)].benefit;
  }
private:
  void setupZooStatus();
  void refreshZooStatus();
  void setupScenarioPage();
  UiLayout *scenarioPanel = nullptr;
  UiLayout *objectivePanel = nullptr;
  std::string objective;
};

#endif // UI_GAME_SCREEN_HPP
