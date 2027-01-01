#ifndef UI_BUTTON_HPP
#define UI_BUTTON_HPP

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "UiElement.hpp"
#include "../CompassDirection.hpp"

// Forward declarations to avoid include cycles.
class IniReader;
class ResourceManager;
class Animation;

class UiButton : public UiElement {
public:
  UiButton(IniReader *ini_reader, ResourceManager *resource_manager,
           std::string name);
  ~UiButton();

  UiAction handleInputs(std::vector<Input> &inputs);
  void draw(SDL_Renderer *renderer, SDL_Rect *layout_rect);
  // Whether a point is on the button: its picture's drawn pixels, not its
  // rectangle, unless the layout says transparent=0 (zoo.exe uiHitTest
  // 0x4420b2, its flag +0xaf on by default at 0x4d2f1e) or colorasicon=1
  // (+0x2b9, read at 0x51040b: a colour's square, its frame hollow)
  bool covers(int x, int y) const;

  // Toggle buttons: layout state 2048 (e.g. the HUD's tree/guest/building
  // view toggles, which start on, and the toolbar's panel buttons) or 4096
  // (a choice in a radio set, e.g. a panel's tabs)
  bool isToggle() const { return (this->state_flags & (2048 | 4096)) != 0; }
  bool isToggledOn() const { return this->toggled_on; }
  // A colour shown inside the button's frame (the paint tab's swatches,
  // iconfirst=1: the colour drawn first, the frame over it); alpha 0 none
  void setFillColor(SDL_Color c) { this->fill_color = c; }
  // A picture drawn inside the frame (iconfirst=1: under it), centred
  void setIcon(Animation *icon) { this->icon = icon; }
  void setToggledOn(bool on) { this->toggled_on = on; }
  // Switched off, drawn greyed even while on (Hire Staff's info plaque
  // button: measured greyed with its plaque still up); others keep their
  // on frame, as a locked tick box must
  void setGreyWhenOff(bool on) { this->grey_first = on; }
  // Made a latching toggle by the game (the layout's state=2048 hidden)
  void setToggle(bool on) {
    if (on)
      this->state_flags |= 2048;
    else
      this->state_flags &= ~2048;
  }

  // Buttons of a UIRadioSet: turning one on turns the others off. They
  // start off unless the layout selects one (state 8, e.g. a panel's first
  // tab); the HUD's rating and panel buttons start off.
  void setRadioGroup(std::shared_ptr<std::vector<UiButton *>> group) {
    this->radio_group = group;
    this->toggled_on = (this->state_flags & 8) != 0;
  }
  // (its radio set, in the layout's order; none: null)
  const std::vector<UiButton *> *radioGroup() const { return this->radio_group.get(); }
  // Turns this choice on and the rest of its radio set off
  void choose() {
    if (this->radio_group)
      for (UiButton *b : *this->radio_group)
        b->toggled_on = false;
    this->toggled_on = true;
  }

  // Called when the player clicks the button (for buttons the game handles
  // itself, like the terraform brush's + and -)
  std::function<void()> onClick;

  // Played as any button is pressed (the original's uiclick.wav)
  static std::function<void()> clickSound;
  // Told the id of every button clicked (zoo.exe's click observer 0x5b0f51,
  // which the tutorials' rule 10 registers): the goals' "button clicked"
  static std::function<void(int)> clickObserver;
  // A button whose layout lists several animations: show that one
  void chooseAnimation(size_t index);
  // The layout's animation= and stringData= (e.g. a tab's category)
  std::string getAnimationPath() const {
    return this->ini_reader->get(this->name, "animation");
  }
  std::string getStringData() const {
    return this->ini_reader->get(this->name, "stringdata");
  }

  // The first helpid= (a tab's help string is also its panel's title); a
  // tab with several has one per content filter choice (the Animals tab:
  // Creatures, Animals, Dinosaurs, Animals)
  int getHelpId(int choice = 0) const {
    std::vector<std::string> ids = this->ini_reader->getList(this->name, "helpid");
    if (ids.empty())
      return 0;
    if (choice < 0 || choice >= (int)ids.size())
      choice = 0;
    return std::atoi(ids[choice].c_str());
  }
  // Text shown on the button, set by the game (e.g. a filter's "All")
  void setLabel(const std::string &label) {
    this->text_string = label;
    this->text = nullptr;
  }

  // The layout's action=/target= (3 = toggle panel <target>, 2 = close)
  int getActionType() const { return this->action_type; }
  int getActionTarget() const { return this->action_target; }

  // Where the layout puts it, last drawn: getLastRect without its art's own
  // shift (the circle's crossh.ani is drawn 4 px below its button)
  SDL_Rect layoutRect() const {
    return {this->last_rect.x - this->art_shift.x, this->last_rect.y - this->art_shift.y, this->last_rect.w,
            this->last_rect.h};
  }

private:
  int action_type = 0;
  int action_target = 0;
  bool repeating = false; // repeating=1: held down, it keeps clicking
  bool pressed = false;
  Uint32 press_time = 0, last_repeat = 0;
  static constexpr Uint32 kRepeatDelay = 400, kRepeatInterval = 100;
  bool toggled_on = true;
  bool grey_first = false;
  SDL_Color fill_color = {0, 0, 0, 0};
  Animation *icon = nullptr;
  std::shared_ptr<std::vector<UiButton *>> radio_group;
  std::string text_string = "";
  SDL_Texture *text = nullptr;
  uint32_t text_trims = 0; // (FontManager::textsTrimmed when it was asked for)
  SDL_Texture *shadow = nullptr;
  int font = 0;
  Animation *animation = nullptr;
  
  // Static Image Fallback
  SDL_Texture *tex_normal = nullptr;
  SDL_Texture *tex_hover = nullptr;
  SDL_Texture *tex_selected = nullptr;
  SDL_Texture *tex_disabled = nullptr;
  bool is_static = false;
  bool selected = false;
  bool selected_updated = false;
  bool has_select_color = false;
  bool text_grey = false; // its words drawn in graycolor (greyed out)
  bool transparent = false;
  bool pixel_hit = true;       // (transparent= not 0: covers)
  bool art_shown = false;      // (its animation is what's drawn, in shown_state)
  CompassDirection shown_state = CompassDirection::N;
  SDL_Rect dest_rect = {0, 0, 0, 0};
  SDL_Point art_shift = {0, 0}; // how far its art's anchor moved it (dest_rect has it in)
  SDL_Rect shadow_rect = {0, 0, 0, 0};

  UiAction getActionBasedOnName();
};

#endif // UI_BUTTON_HPP