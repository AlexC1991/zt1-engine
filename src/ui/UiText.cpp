#include "UiText.hpp"
#include "../RenderSettings.hpp"
#include <sstream>
#include <vector>
#include <algorithm>
#include <cmath>
#include <map>
#include "../Input.hpp" 

// [STATE MANAGER]
static std::map<UiText*, int> scroll_y_map;
static UiText *s_editing = nullptr; // the box being edited

static int getScroll(UiText* ptr) { return scroll_y_map[ptr]; }
static void setScroll(UiText* ptr, int v) { scroll_y_map[ptr] = v; }

UiText::UiText(IniReader * ini_reader, ResourceManager * resource_manager, std::string name) {
  this->ini_reader = ini_reader;
  this->resource_manager = resource_manager;
  this->name = name;
  this->id = ini_reader->getInt(name, "id");
  this->font = ini_reader->getInt(name, "font");
  this->anchor = ini_reader->getInt(name, "anchor", 0);
  this->layer = ini_reader->getInt(name, "layer", 1);

  // Initial text: the layout's textid= string. Text without one (a name,
  // a price, the date) is filled in by the game.
  int string_id = ini_reader->getInt(name, "textid", 0);
  std::string raw =
      string_id > 0 ? this->resource_manager->getString(string_id) : "";
  if(raw.empty()) raw = (name == "version_label") ? "Version: ZT1-Engine 0.1" : "";
  
  this->setText(raw);

  this->editable = ini_reader->get(name, "type") == "UIEditableText";
  this->numeric = ini_reader->getInt(name, "numeric", 0) == 1;
  this->char_limit = ini_reader->getInt(name, "charlimit", 0);
}

bool UiText::isEditing() { return s_editing != nullptr; }
bool UiText::isBeingEdited() const { return s_editing == this; }

void UiText::beginEdit() {
  if (s_editing == this)
    return;
  if (s_editing)
    s_editing->endEdit(true);
  s_editing = this;
  this->all_selected = false;
  this->before_edit = this->text_string;
  // (keys already held when it opened - dragging a fence, the camera - aren't
  // typed in: typing counts once they're let go, or after a moment)
  this->edit_started = SDL_GetTicks();
  this->held_at_start = false;
  {
    int n = 0;
    const bool *keys = SDL_GetKeyboardState(&n);
    for (int k = 0; k < n && !this->held_at_start; k++)
      this->held_at_start = keys[k] != 0;
  }
  if (this->onBeginEdit)
    this->setText(this->onBeginEdit());
  SDL_StartTextInput(SDL_GetKeyboardFocus());
}

void UiText::endEdit(bool keep) {
  if (s_editing != this)
    return;
  s_editing = nullptr;
  this->all_selected = false;
  SDL_StopTextInput(SDL_GetKeyboardFocus());
  std::string typed = this->text_string;
  this->setText(this->before_edit);
  if (keep && this->onCommit)
    this->onCommit(typed);
}

void UiText::selectAll() {
  if (s_editing == this && !this->text_string.empty())
    this->all_selected = true;
}

UiText::~UiText() {
  if (s_editing == this)
    s_editing = nullptr;
  scroll_y_map.erase(this);
  if (text) SDL_DestroyTexture(text);
}

// [HELPER] Word Wrap - PARAGRAPH AWARE
static std::vector<std::string> splitToLines(std::string text, size_t max_chars) {
    std::vector<std::string> lines;
    std::stringstream ss(text);
    std::string segment;

    // 1. Split by Newline First (Respects explicit line breaks)
    while (std::getline(ss, segment, '\n')) {
        
        // FIX: If the segment is empty, it means we hit a blank line (\n\n)
        // We must push an empty string to force a visual line break.
        if (segment.empty()) {
            lines.push_back(""); 
            continue;
        }

        // 2. Wrap words WITHIN this paragraph
        std::istringstream words(segment);
        std::string word;
        std::string current_line;
        
        while (words >> word) {
            if (current_line.length() + word.length() + 1 > max_chars) {
                lines.push_back(current_line);
                current_line = word;
            } else {
                if (!current_line.empty()) current_line += " ";
                current_line += word;
            }
        }
        if (!current_line.empty()) lines.push_back(current_line);
    }
    return lines;
}

void UiText::setText(const std::string& newText) {
  if (text_string != newText) {
    text_string = newText;
    // 55 chars fits the box well
    this->cached_lines = splitToLines(newText, 55); 
    this->wrapped_width = -1;
    setScroll(this, 0); 
    this->rowScroll = 0;
  }
}

void UiText::setMessage(const std::string& newText) {
  text_string = newText;
  this->cached_lines = {newText};
  setScroll(this, 0);
}

// [INPUT] Mouse Wheel Support
UiAction UiText::handleInputs(std::vector<Input> &inputs) {
  if (this->editable) {
    for (const Input &input : inputs) {
      if (input.event == InputEvent::LEFT_CLICK) {
        SDL_Point p = {input.x, input.y};
        // (a box switched off can't be typed in - slot 0x6c: the show's
        // admission while it's Never, zoo.exe ui_show1_615794)
        if (SDL_PointInRect(&p, &this->last_rect) && !this->isDisabled())
          this->beginEdit();
        else if (s_editing == this)
          this->endEdit(true);
      } else if (s_editing != this) {
        continue;

      } else if (input.event == InputEvent::TEXT_INPUT && this->held_at_start &&
                 SDL_GetTicks() - this->edit_started < 400) {
        continue;
      } else if (input.event == InputEvent::TEXT_INPUT) {
        std::string add;
        for (const char *c = input.text; *c; c++)
          if (!this->numeric || (*c >= '0' && *c <= '9') || *c == '.')
            add += *c;
        // (all selected: what's typed replaces it)
        std::string next = (this->all_selected && !add.empty() ? std::string() : this->text_string) + add;
        if (!add.empty())
          this->all_selected = false;
        if (this->char_limit <= 0 || (int)next.size() <= this->char_limit)
          this->setText(next);
      } else if (input.event == InputEvent::KEY_DOWN) {
        if (input.key == SDLK_BACKSPACE && this->all_selected) {
          this->all_selected = false;
          this->setText("");
        } else if (input.key == SDLK_BACKSPACE && !this->text_string.empty()) {
          std::string s = this->text_string;
          s.pop_back();
          while (!s.empty() && (s.back() & 0xC0) == 0x80) // whole UTF-8 chars
            s.pop_back();
          this->setText(s);
        } else if (input.key == SDLK_RETURN || input.key == SDLK_KP_ENTER) {
          this->endEdit(true);
        }
      } else if (input.event == InputEvent::KEY_ESCAPE) {
        this->endEdit(false);
      }
    }
    return UiAction::NONE;
  }
  if (this->linked) {
    for (const auto &input : inputs)
      if (input.event == InputEvent::SCROLL_UP || input.event == InputEvent::SCROLL_DOWN) {
        SDL_Point p = {input.x, input.y};
        if (SDL_PointInRect(&p, &this->last_rect))
          this->setScrollPosition(this->rowScroll + (input.event == InputEvent::SCROLL_UP ? -1 : 1));
      }
    return UiAction::NONE;
  }
  if (cached_lines.size() <= 1) return UiAction::NONE; // Don't scroll single lines

  // [FIX] Add +15 pixels buffer to account for padding (the lines as
  // drawLines spaces them)
  int total_h = ((int)cached_lines.size() * (resource_manager->getFontLineHeight(font, ini_reader->getInt(name, "fontsize", 0)) + 1)) + 15;
  int view_h = dest_rect.h;
  int max_scroll = std::max(0, total_h - view_h);
  
  if (max_scroll == 0) return UiAction::NONE; // Nothing to scroll

  int current = getScroll(this);

  for (const auto& input : inputs) {
      if (input.event == InputEvent::SCROLL_UP) {
          SDL_Point p = {input.x, input.y};
          if (SDL_PointInRect(&p, &dest_rect)) {
              current -= 20;
              if (current < 0) current = 0;
              setScroll(this, current);
              return UiAction::NONE;
          }
      }
      else if (input.event == InputEvent::SCROLL_DOWN) {
          SDL_Point p = {input.x, input.y};
          if (SDL_PointInRect(&p, &dest_rect)) {
              current += 20;
              if (current > max_scroll) current = max_scroll;
              setScroll(this, current);
              return UiAction::NONE;
          }
      }
  }
  return UiAction::NONE;
}

void UiText::draw(SDL_Renderer * renderer, SDL_Rect * layout_rect) {
  // Being edited: the text with a blinking caret after it
  if (s_editing == this && this->all_selected) {
    // (selected: no caret; the letters in the box's fill on the text
    // colour, drawLines)
    const bool had = this->has_color_override;
    const SDL_Color keep = this->color_override;
    this->color_override = SDL_Color{30, 30, 18, 255};
    this->has_color_override = true;
    this->drawing_selected = true;
    this->drawLines(renderer, layout_rect);
    this->drawing_selected = false;
    this->has_color_override = had;
    this->color_override = keep;
    return;
  }
  if (s_editing == this) {
    std::vector<std::string> saved = this->cached_lines;
    this->cached_lines = {this->text_string +
                          ((SDL_GetTicks() / 500) % 2 ? " " : "|")};
    this->drawLines(renderer, layout_rect);
    this->cached_lines = saved;
    return;
  }
  this->drawLines(renderer, layout_rect);
}

void UiText::drawLines(SDL_Renderer * renderer, SDL_Rect * layout_rect) {
  this->ink = {0, 0, 0, 0};
  if (this->cached_lines.empty() && !this->linked) return;

  // 1. Calculate Container
  dest_rect = this->getRect(this->ini_reader->getSection(this->name), layout_rect);
  // A fitfont box is a line of its font tall; at y=bottom it sits on the
  // bottom edge (the main menu's Version_Label), not just under it
  if (this->ini_reader->get(this->name, "dy") == "fitfont" && dest_rect.h <= 0) {
    int lineH = resource_manager->getFontLineHeight(font, ini_reader->getInt(name, "fontsize", 0)) +
                2 * this->ini_reader->getInt(this->name, "border", 0);
    if (this->ini_reader->get(this->name, "y") == "bottom") {
      dest_rect.y -= lineH;
      dest_rect.h = lineH;
    }
  }

  // getRect shifts justified elements by their width (what buttons need);
  // text justifies itself inside its box below, so undo that shift. Without
  // this, centred text sits half a box too far right and right-justified
  // text (Starting Cash) a whole box, behind the Back button.
  const std::string justify = this->ini_reader->get(this->name, "justify");
  if (justify == "center")
    dest_rect.x -= dest_rect.w / 2;
  else if (justify == "right")
    dest_rect.x -= dest_rect.w;
  
  // border: the text sits that far inside its box on every side (the HUD's
  // date and money use 2; measured 2 px lower than without it)
  int border = this->ini_reader->getInt(this->name, "border", 0);
  if (this->input_box) {
    int lineH = resource_manager->getFontLineHeight(font, ini_reader->getInt(name, "fontsize", 0));
    SDL_Rect box = {dest_rect.x - 3, dest_rect.y - 2, dest_rect.w + 6, std::max(dest_rect.h, lineH) + 4};
    SDL_SetRenderDrawColor(renderer, 30, 30, 18, 255);
    ZT_RenderFillRect(renderer, &box);
    this->sel_top = box.y + 1;
    this->sel_h = box.h - 2;
    // (sunken: dark top and left, light bottom and right, a gold edge)
    SDL_SetRenderDrawColor(renderer, 12, 12, 6, 255);
    SDL_RenderLine(renderer, box.x, box.y, box.x + box.w - 1, box.y);
    SDL_RenderLine(renderer, box.x, box.y, box.x, box.y + box.h - 1);
    SDL_SetRenderDrawColor(renderer, 150, 140, 90, 255);
    SDL_RenderLine(renderer, box.x, box.y + box.h - 1, box.x + box.w - 1, box.y + box.h - 1);
    SDL_RenderLine(renderer, box.x + box.w - 1, box.y, box.x + box.w - 1, box.y + box.h - 1);
    SDL_Rect edge = {box.x - 1, box.y - 1, box.w + 2, box.h + 2};
    SDL_SetRenderDrawColor(renderer, 255, 186, 16, 255);
    ZT_RenderDrawRect(renderer, &edge);
  }
  if (border > 0) {
    dest_rect.x += border;
    dest_rect.y += border;
    dest_rect.w -= 2 * border;
    dest_rect.h -= 2 * border;
  }
  // Where it is, for getLastRect and clicks: a fitfont box is a line tall
  this->last_rect = dest_rect;
  if (this->last_rect.h <= 0)
    this->last_rect.h = resource_manager->getFontLineHeight(
        font, ini_reader->getInt(name, "fontsize", 0));

  if (this->linked) {
    this->drawRows(renderer);
    return;
  }
  // A text of several lines wraps its words at the box's width (zoo.exe's
  // texts: DrawText with DT_WORDBREAK in the box). measured 11-22, the Lab's
  // Play original, the Tutorial & Scenario story: "...successful zoo. Your
  // task is to" on one line, 357 px of the box's 374 - ours had cut every
  // text at 55 letters, "is to" onto the next line
  if (!this->linked && dest_rect.w > 0 && this->cached_lines.size() > 1 && this->wrapped_width != dest_rect.w) {
    const int fontSize = ini_reader->getInt(name, "fontsize", 0);
    std::vector<std::string> lines;
    std::stringstream paragraphs(this->text_string);
    std::string paragraph;
    while (std::getline(paragraphs, paragraph)) {
      std::istringstream words(paragraph);
      std::string word, current;
      bool any = false;
      while (words >> word) {
        any = true;
        const std::string candidate = current.empty() ? word : current + " " + word;
        if (!current.empty() && resource_manager->getWrapWidth(font, fontSize, candidate) > dest_rect.w) {
          lines.push_back(current);
          current = word;
        } else {
          current = candidate;
        }
      }
      lines.push_back(any ? current : std::string());
    }
    this->cached_lines = lines;
    this->wrapped_width = dest_rect.w;
  }
  bool is_multiline = (this->cached_lines.size() > 1);

  // One line of text wider than its box wraps at word breaks to the box's
  // width, each line justified like the text (e.g. the Staff panel's
  // duties). Long texts keep the scrolling box below.
  if (!is_multiline && dest_rect.w > 0) {
    const int fontSize = ini_reader->getInt(name, "fontsize", 0);
    auto width = [&](const std::string &str) {
      SDL_Texture *t = resource_manager->getStringTexture(
          renderer, font, str, SDL_Color{255, 255, 255, 255}, fontSize);
      int w = 0, h = 0;
      if (t)
        resource_manager->getTextSize(t, &w, &h);
      return w;
    };
    const std::string &text = this->cached_lines.front();
    if (width(text) > dest_rect.w || text.find('\n') != std::string::npos) {
      // (each of its own lines - the game's texts break some, "...sell
      // %s?\nRefund: " - wrapped in turn)
      std::vector<std::string> lines;
      std::istringstream paragraphs(text);
      std::string paragraph;
      while (std::getline(paragraphs, paragraph)) {
        if (!paragraph.empty() && paragraph.back() == '\r')
          paragraph.pop_back();
        std::string current;
        std::istringstream words(paragraph);
        std::string word;
        while (words >> word) {
          std::string candidate = current.empty() ? word : current + " " + word;
          // (fitted as zoo.exe's DrawText fits it: getWrapWidth - the
          // texture is a little wider; measured 11-29, the holiday tree
          // popup's "...you are now" on its first line)
          if (!current.empty() && resource_manager->getWrapWidth(font, fontSize, candidate) > dest_rect.w) {
            lines.push_back(current);
            current = word;
          } else {
            current = candidate;
          }
        }
        lines.push_back(current);
      }

      std::vector<std::string> colorValues = ini_reader->getList(name, "forecolor");
      SDL_Color color = {255, 228, 173, 255};
      if (colorValues.size() >= 3)
        color = {(uint8_t)std::atoi(colorValues[0].c_str()),
                 (uint8_t)std::atoi(colorValues[1].c_str()),
                 (uint8_t)std::atoi(colorValues[2].c_str()), 255};
      if (has_color_override)
        color = color_override;
      // (the font's height and one between lines, as a list's rows -
      // measured 11-22, the Lab's Play original: Tutorial 1's first popup,
      // Arial Bold 9, 15 px; ours had 14)
      int lineHeight = resource_manager->getFontLineHeight(font, fontSize) + 1;
      int y = dest_rect.y;
      for (const std::string &line : lines) {
        SDL_Texture *t = resource_manager->getStringTexture(renderer, font, line,
                                                            color, fontSize, this->shadowText());
        if (t) {
          int w = 0, h = 0;
          resource_manager->getTextSize(t, &w, &h);
          int x = dest_rect.x;
          if (justify == "center")
            x += (dest_rect.w - w) / 2;
          else if (justify == "right")
            x += dest_rect.w - w;
          SDL_Rect dst = {x, y, w, h};
          this->addInk(dst);
          if (RenderSettings::drawsUiText())
            ZT_RenderCopy(renderer, t, NULL, &dst);
        }
        y += lineHeight;
      }
      return;
    }
  }

  // 2. Clipped to its box (only if multiline). measured 11-22, the Lab's
  // Play original, the Tutorial & Scenario screen's story (scenario.lyt
  // Story, 50004, transparent): no fill behind it - the backdrop's pixels
  // as the picture has them (ours had darkened the box); its first line at
  // the box's corner, the lines 16 px apart for Arial Bold 10 - the font's
  // height and one, as a list's rows (ours: 4 px in, 14 apart)
  const int pitch = resource_manager->getFontLineHeight(font, ini_reader->getInt(name, "fontsize", 0)) + 1;
  // (ours: inside whatever it's drawn in - a page of the Options window clips
  // its rows, and a note's last line went over the description under them)
  SDL_Rect outer = {0, 0, 0, 0};
  const bool clipped = SDL_RenderClipEnabled(renderer);
  if (clipped)
      SDL_GetRenderClipRect(renderer, &outer);
  if (is_multiline) {
      SDL_Rect inside = dest_rect;
      if (clipped && !SDL_GetRectIntersection(&dest_rect, &outer, &inside))
          inside.w = inside.h = 0;
      SDL_SetRenderClipRect(renderer, &inside);
  }

  // 3. Color Setup
  std::vector<std::string> color_values = ini_reader->getList(name, "forecolor");
  SDL_Color color = {255, 228, 173, 255}; 
  if (color_values.size() >= 3) {
      try { color = {(uint8_t)std::stoi(color_values[0]), (uint8_t)std::stoi(color_values[1]), (uint8_t)std::stoi(color_values[2]), 255}; } catch (...) {}
  }
  if (has_color_override)
      color = color_override;

  // 4. Render Lines
  int start_x = dest_rect.x;
  int start_y = dest_rect.y;
  int current = getScroll(this);
  int y_pos = start_y - current;
  
  for (const std::string& line : cached_lines) {
      // Optimization: Skip lines outside view
      if (is_multiline) {
          if (y_pos + 20 < dest_rect.y) { y_pos += pitch; continue; }
          if (y_pos > dest_rect.y + dest_rect.h) break;
      }
      
      // If the line is empty (blank space), just skip drawing but ADVANCE Y
      if (line.empty()) {
          y_pos += pitch; 
          continue; 
      }

      SDL_Texture* t = resource_manager->getStringTexture(
          renderer, font, line, color, ini_reader->getInt(name, "fontsize", 0), this->shadowText());
      if (t) {
          int w, h;
          resource_manager->getTextSize(t, &w, &h);
          
          int draw_x = start_x;
          if (!is_multiline) {
              if (this->ini_reader->get(this->name, "justify") == "center") {
                  draw_x += (dest_rect.w - w) / 2;
              } else if (this->ini_reader->get(this->name, "justify") == "right") {
                  draw_x += (dest_rect.w - w);
              }
          }
          
          SDL_Rect dst = {draw_x, y_pos, w, h};
          this->addInk(dst);
          if (this->drawing_selected) {
              // (the selection: the text's width, the box's inside, in the
              // layout's text colour)
              const SDL_Color c = this->layoutColor();
              SDL_Rect sel = this->input_box ? SDL_Rect{draw_x, this->sel_top, w, this->sel_h} : dst;
              SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, 255);
              ZT_RenderFillRect(renderer, &sel);
          }
          if (RenderSettings::drawsUiText())
              ZT_RenderCopy(renderer, t, NULL, &dst);
      }
      y_pos += pitch; 
  }

  // 5. Reset Clip
  if (is_multiline) SDL_SetRenderClipRect(renderer, clipped ? &outer : NULL);

  // 6. Draw Scrollbar (Zoo Tycoon Style)
  int total_h = ((int)cached_lines.size() * pitch) + 15;
  if (is_multiline && total_h > dest_rect.h && RenderSettings::drawsUiArt()) {
      int bar_x = dest_rect.x + dest_rect.w - 10;
      int bar_h = dest_rect.h;
      int bar_w = 8;
      
      // Track
      SDL_SetRenderDrawColor(renderer, 30, 30, 30, 100);
      SDL_Rect track = {bar_x, dest_rect.y, bar_w, bar_h};
      ZT_RenderFillRect(renderer, &track);
      
      float view_ratio = (float)dest_rect.h / total_h;
      float scroll_ratio = (float)current / (total_h - dest_rect.h);
      
      if (scroll_ratio > 1.0f) scroll_ratio = 1.0f;
      if (scroll_ratio < 0.0f) scroll_ratio = 0.0f;

      int thumb_h = (int)(dest_rect.h * view_ratio);
      if (thumb_h < 20) thumb_h = 20;
      
      int max_thumb_y = dest_rect.h - thumb_h;
      int thumb_y = dest_rect.y + (int)(scroll_ratio * max_thumb_y);
      
      // Gold Thumb
      SDL_SetRenderDrawColor(renderer, 181, 159, 109, 255); 
      SDL_Rect thumb = {bar_x + 1, thumb_y, bar_w - 2, thumb_h};
      ZT_RenderFillRect(renderer, &thumb);
  }
}

// ours: a linked box (linkScrollBar): its rows from the scrolled one on
void UiText::drawRows(SDL_Renderer *renderer) {
  const int fontSize = ini_reader->getInt(name, "fontsize", 0);
  const int rowH = resource_manager->getFontLineHeight(font, fontSize) + 1;
  if (this->rowsText != this->text_string || this->rowsWidth != dest_rect.w) {
    this->rowsText = this->text_string;
    this->rowsWidth = dest_rect.w;
    this->rows.clear();
    // (measured as the unscrolled box measures its words - zoo.exe's
    // DrawText with DT_WORDBREAK - not by the drawn texture, a little wider)
    auto width = [&](const std::string &s) { return resource_manager->getWrapWidth(font, fontSize, s); };
    std::istringstream paragraphs(this->text_string);
    std::string paragraph;
    while (std::getline(paragraphs, paragraph)) {
      // (its own spaces kept, but for the one it's wrapped at. measured
      // 12-27, the Lab, both games, the Help window's Quick start: "1.  Click
      // the...", its paragraphs set in by three; ours closed them up)
      std::string word, current;
      size_t at = 0;
      while (at < paragraph.size()) {
        const size_t from = std::min(paragraph.find_first_not_of(" \t\r", at), paragraph.size());
        const size_t end = std::min(paragraph.find_first_of(" \t\r", from), paragraph.size());
        if (from == end)
          break; // (only spaces left)
        word = paragraph.substr(from, end - from);
        const std::string candidate = current + std::string(from - at, ' ') + word;
        at = end;
        // (wrapped to the box's whole width, the first letter at its
        // corner - measured 11-28, the Lab's Play original, Forest Zoo's
        // story on the scenario screen: "...a small plot of land in" on
        // one line, as the box without a bar)
        if (!current.empty() && width(candidate) > dest_rect.w) {
          this->rows.push_back(current);
          current = word;
        } else
          current = candidate;
      }
      this->rows.push_back(current);
    }
  }
  this->viewRows = std::max(1, dest_rect.h / rowH);
  this->rowScroll = std::clamp(this->rowScroll, 0, this->getScrollMaximum());
  SDL_Color color = this->has_color_override ? this->color_override : this->layoutColor();
  for (int i = this->rowScroll; i < static_cast<int>(this->rows.size()) && i - this->rowScroll < this->viewRows; i++) {
    if (this->rows[i].empty())
      continue;
    SDL_Texture *t = resource_manager->getStringTexture(renderer, font, this->rows[i], color, fontSize, this->shadowText());
    if (!t || !RenderSettings::drawsUiText())
      continue;
    int w = 0, h = 0;
    resource_manager->getTextSize(t, &w, &h);
    SDL_Rect dst = {dest_rect.x, dest_rect.y + (i - this->rowScroll) * rowH, w, h};
    this->addInk(dst);
    ZT_RenderCopy(renderer, t, NULL, &dst);
  }
}

// ours: the layout's forecolor, as draw() reads it (the same default)
SDL_Color UiText::layoutColor() const {
  SDL_Color color = {255, 228, 173, 255};
  if (!ini_reader)
    return color;
  std::vector<std::string> values = ini_reader->getList(name, "forecolor");
  if (values.size() >= 3)
    color = {(uint8_t)std::atoi(values[0].c_str()), (uint8_t)std::atoi(values[1].c_str()),
             (uint8_t)std::atoi(values[2].c_str()), 255};
  return color;
}
