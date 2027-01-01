#include <algorithm>
#include "UiButton.hpp"
#include "../RenderSettings.hpp"
#include <set>

#include "../Animation.hpp"
#include "../CompassDirection.hpp"
#include "../IniReader.hpp"
#include "../ResourceManager.hpp"

UiButton::UiButton(IniReader *ini_reader, ResourceManager *resource_manager,
                   std::string name) {
  this->ini_reader = ini_reader;
  this->resource_manager = resource_manager;
  this->name = name;

  this->id = ini_reader->getInt(name, "id");
  this->layer = ini_reader->getInt(name, "layer", 1);
  this->anchor = ini_reader->getInt(name, "anchor", 0);
  this->transparent = ini_reader->getInt(name, "transparent", 0) != 0;
  this->pixel_hit = ini_reader->getInt(name, "transparent", 1) != 0 &&
                    ini_reader->getInt(name, "colorasicon", 0) == 0;
  this->action_type = ini_reader->getInt(name, "action", 0);
  this->action_target = ini_reader->getInt(name, "target", 0);
  // Buttons that open a panel start off (the panel closed)
  if (this->action_type == 3)
    this->toggled_on = false;

  this->has_select_color = !ini_reader->get(name, "selectcolor", "").empty();
  this->repeating = ini_reader->getInt(name, "repeating", 0) == 1;

  this->font = ini_reader->getInt(name, "font");

  uint32_t string_id = (uint32_t)ini_reader->getUnsignedInt(name, "textid");
  this->text_string = this->resource_manager->getString(string_id);

  // Some buttons list several (Animal Information's recommendations:
  // the zookeeper's, the scientist's, the marine specialist's): the first,
  // until the game picks
  std::string animation_path = ini_reader->get(name, "animation");
  animation_path = animation_path.substr(0, animation_path.find(';'));
  if (!animation_path.empty()) {
    this->animation = resource_manager->sharedAnimation(animation_path); // (never freed here: one copy for all)
  }
}

void UiButton::chooseAnimation(size_t index) {
  std::vector<std::string> all = this->ini_reader->getList(this->name, "animation");
  if (index < all.size() && !all[index].empty())
    if (Animation *a = this->resource_manager->sharedAnimation(all[index]))
      this->animation = a;
}

UiButton::~UiButton() {
  for (UiElement *child : this->children) {
    delete child;
  }
}

std::function<void()> UiButton::clickSound;
std::function<void(int)> UiButton::clickObserver;

bool UiButton::covers(int x, int y) const {
  const SDL_Rect &d = this->dest_rect;
  if (x < d.x || x >= d.x + d.w || y < d.y || y >= d.y + d.h)
    return false;
  if (!this->pixel_hit || !this->art_shown || !this->animation)
    return true;
  // (a picture drawn at another size than its own - a mod's - by its box)
  int w = 0, h = 0;
  this->animation->queryTexture(this->shown_state, &w, &h);
  if (w != d.w || h != d.h)
    return true;
  return this->animation->drawnAt(x - d.x, y - d.y, this->shown_state);
}

UiAction UiButton::handleInputs(std::vector<Input> &inputs) {
  UiAction action = UiAction::NONE;

  // repeating=1 (the admission and cash arrows): held down on the button,
  // it clicks again after a moment, then steadily
  if (this->pressed) {
    bool down = (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) != 0;
    Uint32 now = SDL_GetTicks();
    if (!down || this->isDisabled()) {
      this->pressed = false;
    } else if (this->selected && now - this->press_time >= kRepeatDelay &&
               now - this->last_repeat >= kRepeatInterval) {
      this->last_repeat = now;
      if (this->onClick)
        this->onClick();
      if (this->action_type == 1 && this->action_target != 0)
        action = (UiAction)this->action_target;
      else if (this->action_type == 0)
        action = this->getActionBasedOnName();
    }
  }

  for (Input input : inputs) {
    if (input.type != InputType::POSITIONED) {
      continue;
    }

    if (!this->covers(input.position.x, input.position.y)) {
      this->selected_updated = true;
      this->selected = false;
      continue;
    }

    this->selected = true;
    this->selected_updated = true;

    // ours: switched off, it still takes a click on it. The layout gives a
    // click to everything under it, the last (topmost) answer winning: a
    // click on the zoom-in button at full zoom went on to the rotate button
    // under it, and the view turned
    if (this->isDisabled()) {
      if (input.event == InputEvent::LEFT_CLICK)
        action = UiAction::BLOCKED;
      continue;
    }

    switch (input.event) {
    case InputEvent::LEFT_CLICK:
      if (UiButton::clickSound)
        UiButton::clickSound();
      if (this->isToggle()) {
        // A radio choice (4096) stays chosen; other toggles flip
        bool on = (this->state_flags & 4096) ? true : !this->toggled_on;
        if (this->radio_group)
          for (UiButton *b : *this->radio_group)
            b->toggled_on = false;
        this->toggled_on = on;
      }
      if (this->action_type == 1) {
        if (this->action_target != 0) {
          action = (UiAction)this->action_target;
        }
      } else if (this->action_type == 2) {
        // Close a panel, or (no target) leave the credits
        if (this->action_target == 0)
          action = UiAction::CREDITS_EXIT;
        else
          action = (UiAction)(kPanelCloseAction + (this->action_target < 0
                                                       ? kPanelSelf
                                                       : this->action_target));
      } else if (this->action_type == 3 && this->action_target != 0) {
        action = (UiAction)(kPanelToggleAction + this->action_target);
      } else {
        action = this->getActionBasedOnName();
      }
      if (this->onClick)
        this->onClick();
      // (a latching toggle - state 2048, not a radio choice - is told to the
      // goals' click observer only as it comes on: measured 11-24, the Lab's
      // Play original, Dinosaur Digs tutorial: Hide/Show Guests clicked off
      // brought nothing, clicked back on the next popup - rule 10, arga 1068)
      if (clickObserver && !(this->isToggle() && !(this->state_flags & 4096) && !this->toggled_on))
        clickObserver(this->getId());
      if (this->repeating) {
        this->pressed = true;
        this->press_time = this->last_repeat = SDL_GetTicks();
      }
      break;

    default:
      break;
    }
  }

  handleInputChildren(inputs);
  return action;
}

void UiButton::draw(SDL_Renderer *renderer, SDL_Rect *layout_rect) {
  if (renderer == nullptr || layout_rect == nullptr) {
    return;
  }

  // (Re)build text textures when needed.
  // (a greyed button's words in its graycolor - measured 11-22, the Lab's
  // Play original: the Show Script's Show Frequency, off with no species
  // on offer, "Frequent" in grey (132,149,124), ours stayed yellow)
  const bool grey = this->isDisabled() && ini_reader->getList(name, "graycolor").size() == 3;
  if (!this->text_string.empty() &&
      (this->text == nullptr || grey != this->text_grey ||
       this->text_trims != this->resource_manager->texts().textsTrimmed() ||
       (this->selected_updated && this->has_select_color))) {
    std::vector<std::string> color_values;
    this->text_grey = grey;

    if (grey) {
      color_values = ini_reader->getList(name, "graycolor");
    } else if (this->selected && this->has_select_color &&
        !ini_reader->getList(name, "selectcolor").empty()) {
      color_values = ini_reader->getList(name, "selectcolor");
    } else {
      color_values = ini_reader->getList(name, "forecolor");
    }

    SDL_Color color = {0, 0, 0, 255};
    if (color_values.size() == 3) {
      color = {
          (uint8_t)std::stoi(color_values[0]),
          (uint8_t)std::stoi(color_values[1]),
          (uint8_t)std::stoi(color_values[2]),
          255,
      };
    }

    // The font manager draws the text with its shadow, like the original
    this->text = this->resource_manager->getStringTexture(
        renderer, this->font, this->text_string, color,
        ini_reader->getInt(name, "fontsize", 0));
    this->text_trims = this->resource_manager->texts().textsTrimmed();
    this->shadow = nullptr;

    this->selected_updated = false;
  }

  this->dest_rect =
      this->getRect(this->ini_reader->getSection(this->name), layout_rect);

  const std::string justify = this->ini_reader->get(this->name, "justify");
  const int alignAnchorX = this->dest_rect.x;
  auto alignedX = [&](int width) {
    if (justify == "center") return alignAnchorX - width / 2;
    if (justify == "right") return alignAnchorX - width;
    return alignAnchorX;
  };
  // getRect returns an alignment anchor for centered/right-justified
  // elements. Buttons need the rectangle's top-left for drawing and hit
  // testing, just as UiText converts its anchor back to a box before drawing.
  this->dest_rect.x = alignedX(this->dest_rect.w);

  SDL_Rect text_rect = {dest_rect.x, dest_rect.y, 0, 0};

  // Check if we already have a valid animation from the INI
  bool has_valid_animation = this->animation != nullptr &&
                             this->animation->isValid() &&
                             this->animation->hasFrames(CompassDirection::N);

  bool is_nav_button =
      (this->name == "Back" || this->name == "Play" ||
       this->name == "Play Map" || this->name == "Back to main menu" ||
       this->name == "back" || this->name == "play" ||
       this->name == "back to main menu" || this->text_string == "Back" ||
       this->text_string == "Play" || this->text_string == "back" ||
       this->text_string == "play");

  // [PATCH 1] Lazy Load STATIC Assets (e.g. Back_N.png) if loose files exist
  // Skip spinner buttons - they are handled by PATCH 3
  bool is_spinner =
      (this->name == "up_spinner" || this->name == "down_spinner");

  // [PATCH] Suppress repeated log warnings for missing resources
  static std::set<std::string> known_missing;

  if (this->tex_normal == nullptr && !this->is_static && !is_spinner &&
      !known_missing.contains(this->name)) {
    this->tex_normal =
        this->resource_manager->getTexture(renderer, this->name + "_N");
    this->tex_hover =
        this->resource_manager->getTexture(renderer, this->name + "_H");
    this->tex_selected =
        this->resource_manager->getTexture(renderer, this->name + "_S");
    this->tex_disabled =
        this->resource_manager->getTexture(renderer, this->name + "_G");

    if (this->tex_normal) {
      this->is_static = true;
    } else {
      // If failed, mark as missing so we don't try (and log) again
      known_missing.insert(this->name);
    }
  }

  // [PATCH 2] Broken "Play" Button Fix
  // "Play" buttons don't have their own assets - use Back's static PNG instead.
  if (!has_valid_animation && !this->is_static) {
    if (this->name == "Play" || this->name == "play" ||
        this->name == "Play Map" || this->name == "startscenario") {

      // Load the Back button's static textures for this Play button
      this->tex_normal = this->resource_manager->getTexture(renderer, "Back_N");
      this->tex_hover = this->resource_manager->getTexture(renderer, "Back_H");

      if (this->tex_normal) {
        this->is_static = true;
      }
    }
  }

  // [PATCH 3] Spinner Button Fix (UNCONDITIONAL)
  // Force spinners to use static BMP textures instead of animation.
  // This runs regardless of whether animation exists.
  // NOTE: Runtime names are lowercase: "up_spinner" and "down_spinner"
  if (!this->is_static) {

    if (this->name == "up_spinner") {

      this->tex_normal =
          this->resource_manager->getTexture(renderer, "ui/sharedui/spinup_N");
      this->tex_hover =
          this->resource_manager->getTexture(renderer, "ui/sharedui/spinup_H");
      this->tex_selected =
          this->resource_manager->getTexture(renderer, "ui/sharedui/spinup_S");
      this->tex_disabled =
          this->resource_manager->getTexture(renderer, "ui/sharedui/spinup_G");

      if (this->tex_normal) {
        this->is_static = true;
        this->animation = nullptr; // Bypass animation rendering
        has_valid_animation = false;
      }
    } else if (this->name == "down_spinner") {

      this->tex_normal =
          this->resource_manager->getTexture(renderer, "ui/sharedui/spindwn_N");
      this->tex_hover =
          this->resource_manager->getTexture(renderer, "ui/sharedui/spindwn_H");
      this->tex_selected =
          this->resource_manager->getTexture(renderer, "ui/sharedui/spindwn_S");
      this->tex_disabled =
          this->resource_manager->getTexture(renderer, "ui/sharedui/spindwn_G");

      if (this->tex_normal) {
        this->is_static = true;
        this->animation = nullptr; // Bypass animation rendering
        has_valid_animation = false;
      }
    }
  }

  // DRAWING LOGIC
  this->art_shown = has_valid_animation && !(this->is_static && is_nav_button);

  if (this->is_static && is_nav_button) {
    // Defer drawing until size is calculated
  } else if (has_valid_animation) {
    // UI animations use "directions" as states: N normal, H highlighted,
    // S selected (a toggle that is on), G greyed out
    CompassDirection state = CompassDirection::N;
    // A locked checkbox must still show that it is on. G is an empty box
    // in the original art, so use S for checked toggles even while disabled.
    if (this->grey_first && this->isDisabled() && this->animation->hasFrames(CompassDirection::G))
      state = CompassDirection::G;
    else if (this->isToggle() && this->toggled_on &&
        this->animation->hasFrames(CompassDirection::S))
      state = CompassDirection::S;
    else if (this->isDisabled() && this->animation->hasFrames(CompassDirection::G))
      state = CompassDirection::G;
    else if (this->selected && this->animation->hasFrames(CompassDirection::H))
      state = CompassDirection::H;

    this->shown_state = state;

    // Buttons like the cash spinners have no dx/dy in the layout; they are
    // as big as their animation frame
    if (this->dest_rect.w <= 0 || this->dest_rect.h <= 0) {
      int w = 0, h = 0;
      this->animation->queryTexture(state, &w, &h);
      if (w > 0 && h > 0) {
        this->dest_rect.w = w;
        this->dest_rect.h = h;
      }
    }
    // The original centres the art on its anchor point (only the art moves;
    // elements anchored to this button still use the layout position)
    int ax = 0, ay = 0;
    this->animation->anchorOffset(state, &ax, &ay);
    this->dest_rect.x += ax;
    this->dest_rect.y += ay;
    this->art_shift = {ax, ay};
    if (this->fill_color.a && RenderSettings::drawsUiArt()) {
      SDL_Rect in = {dest_rect.x + 2, dest_rect.y + 2, dest_rect.w - 4, dest_rect.h - 4};
      SDL_SetRenderDrawColor(renderer, this->fill_color.r, this->fill_color.g, this->fill_color.b, 255);
      ZT_RenderFillRect(renderer, &in);
    }
    if (this->icon && RenderSettings::drawsUiArt()) {
      int iw = 0, ih = 0;
      this->icon->queryTexture(CompassDirection::N, &iw, &ih);
      SDL_Rect ir = {dest_rect.x + (dest_rect.w - iw) / 2, dest_rect.y + (dest_rect.h - ih) / 2, iw, ih};
      this->icon->draw(renderer, &ir, CompassDirection::N);
    }
    if (RenderSettings::drawsUiArt())
      this->animation->draw(renderer, &dest_rect, state);
  } else if (this->is_static) {
    SDL_Texture *target = this->tex_normal;
    if (this->selected && this->tex_hover)
      target = this->tex_hover;

    // For spinners (and other static buttons with no size), get dimensions from
    // texture
    SDL_Rect render_rect = this->dest_rect;
    if ((render_rect.w <= 0 || render_rect.h <= 0) && target != nullptr) {
      int tw, th;
      ArtScaler::querySize(target, &tw, &th);
      render_rect.w = tw;
      render_rect.h = th;
      // Update the member dest_rect for hit testing
      this->dest_rect.w = tw;
      this->dest_rect.h = th;
      this->dest_rect.x = alignedX(tw);
      render_rect.x = this->dest_rect.x;
    }
    RenderSettings::applyArtScaleMode(target);
    if (RenderSettings::drawsUiArt())
      ZT_RenderCopy(renderer, target, nullptr, &render_rect);
  }

  if (this->text != nullptr) {
    int tw, th;
    this->resource_manager->getTextSize(this->text, &tw, &th);
    text_rect.w = tw;
    text_rect.h = th;

    if (this->ini_reader->get(this->name, "justify") == "center") {
      text_rect.x = dest_rect.x + (dest_rect.w - tw) / 2;
      text_rect.y = dest_rect.y + (dest_rect.h - th) / 2 - 1;
    } else {
      text_rect.x = dest_rect.x + 5;
      text_rect.y = dest_rect.y + 5;
    }
  }

  // A text button (the menu's lines, the Credits' and the new-items screen's):
  // dx wide and its line and two borders tall, the words from its top and
  // sides in by the border, in the middle between them for center, nothing
  // behind them (zoo.exe 0x40eb96: the text's box is +0x4c less twice the
  // border +0x84, "fitfont" its line and twice the border +0x88; drawn by
  // 0x419b0c, DrawTextA from the box's top). measured: the Lab's Play
  // original 12-23, the Credits' Exit has no fill though not transparent
  const bool plainText = !has_valid_animation && !this->is_static &&
                         this->ini_reader->get(this->name, "dy") == "fitfont" && text_rect.w > 0;
  if (plainText) {
    const int border = this->ini_reader->getInt(this->name, "border", 0);
    dest_rect.w = std::max(this->ini_reader->getInt(this->name, "dx", 0), text_rect.w + 2 * border);
    dest_rect.h = text_rect.h + 2 * border;
    dest_rect.x = alignedX(dest_rect.w);
    text_rect.x = justify == "center"  ? dest_rect.x + (dest_rect.w - text_rect.w) / 2
                  : justify == "right" ? dest_rect.x + dest_rect.w - border - text_rect.w
                                       : dest_rect.x + border;
    text_rect.y = dest_rect.y + border;
  }

  // --- AUTO-SIZING LOGIC ---
  if (dest_rect.w <= 1 || dest_rect.h <= 1) {
    if (text_rect.w != 0 && text_rect.h != 0) {

      // USER UI CONTROLS
      int offset_x = -4;
      int offset_y = -14;

      int padding_x = 5;
      int padding_y = 10;

      // REDUCED MIN SIZES
      int min_width = 130;
      int min_height = 55;

      if (is_nav_button) {
        dest_rect.x += offset_x;
        dest_rect.y += offset_y;

        dest_rect.w = (text_rect.w + padding_x > min_width)
                          ? text_rect.w + padding_x
                          : min_width;
        dest_rect.h = (text_rect.h + padding_y > min_height)
                          ? text_rect.h + padding_y
                          : min_height;
      } else {
        dest_rect.w =
            (text_rect.w + padding_x > 1) ? text_rect.w + padding_x : 1;
        dest_rect.h =
            (text_rect.h + padding_y > 1) ? text_rect.h + padding_y : 1;
      }

      // The button's width may only become known after measuring its label.
      // Reapply alignment using that final width (preserving nav padding).
      dest_rect.x = alignedX(dest_rect.w) + (is_nav_button ? offset_x : 0);

      // Re-Center Text
      text_rect.x = dest_rect.x + (dest_rect.w - text_rect.w) / 2;
      text_rect.y = dest_rect.y + (dest_rect.h - text_rect.h) / 2;
    } else {
      dest_rect.w = 1;
      dest_rect.h = 1;
    }
  }

  // Draw Static Nav Button (now that size is set)
  if (this->is_static) {
    SDL_Texture *t = this->tex_normal;
    if (this->selected && this->tex_hover) {
      t = this->tex_hover;
    }
    if (t) {
      RenderSettings::applyArtScaleMode(t);
      if (RenderSettings::drawsUiArt())
        ZT_RenderCopy(renderer, t, NULL, &dest_rect);
    }
  }

  // Fallback Gradient (Only if NO animation and NO image found)
  if (!has_valid_animation && !this->is_static && !plainText) {
    bool force_bg =
        (this->name == "Back" || this->name == "Play" || this->name == "back" ||
         this->name == "play" || this->name == "back to main menu" ||
         this->text_string == "Back" || this->text_string == "Play" ||
         this->text_string == "back" || this->text_string == "play");

    if ((!this->transparent || force_bg) && RenderSettings::drawsUiArt()) {
      SDL_SetRenderDrawColor(renderer, 40, 50, 40, 255);
      ZT_RenderFillRect(renderer, &dest_rect);

      SDL_Rect inner = {dest_rect.x + 2, dest_rect.y + 2, dest_rect.w - 4,
                        dest_rect.h - 4};
      SDL_SetRenderDrawColor(renderer, 70, 85, 60, 255);
      ZT_RenderFillRect(renderer, &inner);

      SDL_Rect highlight = {dest_rect.x + 2, dest_rect.y + 2, dest_rect.w - 4,
                            2};
      SDL_SetRenderDrawColor(renderer, 100, 115, 85, 255);
      ZT_RenderFillRect(renderer, &highlight);

      SDL_Rect shadow_line = {dest_rect.x + 2, dest_rect.y + dest_rect.h - 4,
                              dest_rect.w - 4, 2};
      SDL_SetRenderDrawColor(renderer, 50, 60, 45, 255);
      ZT_RenderFillRect(renderer, &shadow_line);
    }
  }

  if (this->shadow != nullptr && text_rect.w > 0 && text_rect.h > 0 &&
      RenderSettings::drawsUiText()) {
    shadow_rect = {text_rect.x - 1, text_rect.y + 1, text_rect.w, text_rect.h};
    ZT_RenderCopy(renderer, this->shadow, nullptr, &shadow_rect);
  }

  if (this->text != nullptr && text_rect.w > 0 && text_rect.h > 0 &&
      RenderSettings::drawsUiText()) {
    ZT_RenderCopy(renderer, this->text, nullptr, &text_rect);
  }

  this->last_rect = this->dest_rect; // where it is, for getLastRect
  this->drawChildren(renderer, &dest_rect);
}

// zoo.exe switchScreen_click 0x4190ff - the handler of startup's
// PlayFreeform, PlayScenario, ZooItems and Credits and mapselec's "Back to
// main menu" - does nothing: their layouts' action and target switch the
// screen. (ours: the menu screens act on those, Exit and Back to main menu
// by name)
UiAction UiButton::getActionBasedOnName() {
  UiAction action = UiAction::NONE;
  if (this->name == "exit") {
    action = UiAction::STARTUP_EXIT;
  } else if (this->name == "back to main menu") {
    action = UiAction::SCENARIO_BACK_TO_MAIN_MENU;
    } else {
    // In-game HUD buttons (ui/main.lyt, ids 1000-1099) report their id
    if (this->id == 7112 || this->id == 7113 || this->id == 11511 || this->id == 11512 || this->id == 50008 ||
        this->id == 11513 || this->id == 7141 || this->id == 7143 || this->id == 7144 || this->id == 7145 || (this->id >= 1000 && this->id < 1100)) {
      action = static_cast<UiAction>(this->id);
    }
  }
  return action;
}
