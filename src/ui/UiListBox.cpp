#include "UiListBox.hpp"
#include "../RenderSettings.hpp"
#include <algorithm>
#include <sstream>

#include "../Animation.hpp"
#include "../ArtScaler.hpp"
#include "../CompassDirection.hpp"

UiListBox::UiListBox(IniReader* ini_reader, ResourceManager* resource_manager, std::string name) {
    this->name = name;
    this->ini_reader = ini_reader;
    this->resource_manager = resource_manager;

    this->id = ini_reader->getInt(name, "id", 0);
    this->layer = ini_reader->getInt(name, "layer", 1);
    this->anchor = ini_reader->getInt(name, "anchor", 0);

    this->x = ini_reader->getInt(name, "x", 0);
    this->y = ini_reader->getInt(name, "y", 0);
    this->dx = ini_reader->getInt(name, "dx", 100);
    this->dy = ini_reader->getInt(name, "dy", 200);

    this->font_id = ini_reader->getInt(name, "font", 14002);
    this->font_size_id = ini_reader->getInt(name, "fontsize", 0);
    this->scrollbar_id = ini_reader->getInt(name, "scrollbar", 0);

    parseColors(ini_reader, name, "forecolor", forecolor);
    parseColors(ini_reader, name, "backcolor", backcolor);
    parseColors(ini_reader, name, "highlightcolor", highlightcolor);
    parseColors(ini_reader, name, "selectcolor", selectcolor);
    // (a list without its own selection fill uses its backcolor: the exhibit
    // list's gold-brown, the Commerce Building List's grey)
    selectbackcolor = backcolor;
    parseColors(ini_reader, name, "selectbackcolor", selectbackcolor);

    this->transparent = ini_reader->getInt(name, "transparent", 1) == 1;
    this->border = ini_reader->getInt(name, "border", 2);

    // Rows are one pixel taller than the font (GDI's spacing): 16 px for
    // Arial Bold 10, which gives the original's 29 rows in the map list
    this->item_height = std::max(8, resource_manager->getFontLineHeight(
                                        font_id, font_size_id) + 1);
    this->visible_items = std::max(1, (dy - border * 2) / item_height);

    this->centered = ini_reader->get(name, "justify") == "center";
    this->toggle_select = ini_reader->getInt(name, "toggleselect", 0) == 1;
    this->spacing = std::max(0, ini_reader->getInt(name, "spacing", 0));
    this->minicon_width = ini_reader->getInt(name, "miniconwidth", 0);
    this->minicon_height = ini_reader->getInt(name, "miniconheight", 0);
    for (const std::string& c : ini_reader->getList(name, "column"))
        this->columns.push_back(std::atoi(c.c_str()));
    this->line_height = resource_manager->getFontLineHeight(font_id, font_size_id);
    // Lists with mini icons (the exhibit list's tank icons, 30 x 30) have
    // rows tall enough for them (measured: 30 px with its frame)
    // - or the layout's miniconheight when it gives one: measured 11-22, the
    // original's scenario list rows 32 px apart (scenario.lyt 32), its
    // Animal List's 30 (mulanim.lyt 30)
    if (this->minicon_width >= 30 && !this->toggle_select) {
        this->item_height = std::max(this->item_height, this->minicon_height > 0 ? this->minicon_height : 30);
        this->visible_items = std::max(1, (dy - border * 2) / item_height);
    }
    if (this->toggle_select)
        this->checkbox = resource_manager->sharedAnimation("ui/sharedui/checkbx/checkbx");

    SDL_Log("Created UiListBox: %s (id=%d, %dx%d, visible=%d items)",
            name.c_str(), id, dx, dy, visible_items);
}

UiListBox::~UiListBox() {
    clear();
}

void UiListBox::parseColors(IniReader* ini, const std::string& section, const std::string& key, SDL_Color& color) {
    std::vector<std::string> values = ini->getList(section, key);
    if (values.size() >= 3) {
        try {
            color.r = std::stoi(values[0]);
            color.g = std::stoi(values[1]);
            color.b = std::stoi(values[2]);
            color.a = 255;
        } catch (...) {}
    }
}

void UiListBox::addItem(const std::string& text, const std::string& data, const std::string& icon) {
    ListBoxItem item;
    item.text = text;
    item.data = data;
    item.textId = 0;
    item.iconPath = icon;
    item.iconTex = nullptr;
    item.loadAttempted = false; // Reset flag
    items.push_back(item);
}

void UiListBox::addItem(uint32_t textId, const std::string& data, const std::string& icon) {
    ListBoxItem item;
    item.textId = textId;
    item.data = data;
    item.iconPath = icon;
    item.iconTex = nullptr;
    item.loadAttempted = false; // Reset flag

    item.text = resource_manager->getString(textId);
    if (item.text.empty()) {
        item.text = "String #" + std::to_string(textId);
    }
    items.push_back(item);
}

void UiListBox::clear() {
    for (auto& item : items) {
        if (item.iconTex) {
            SDL_DestroyTexture(item.iconTex);
            item.iconTex = nullptr;
        }
    }
    items.clear();
    selected_index = -1;
    hover_index = -1;
    scroll_offset = 0;
}

// toggleselect lists: an item is as tall as its wrapped lines (measured:
// 30 px for two lines of Arial Bold 9, 16 for one)
int UiListBox::itemHeight(const ListBoxItem& item) const {
    if (ownRows()) {
        int iw = 0, ih = 0;
        if (item.iconArt) item.iconArt->queryTexture(CompassDirection::N, &iw, &ih);
        else if (item.iconTex) ArtScaler::querySize(item.iconTex, &iw, &ih);
        const int lines = item.cells.empty() ? std::max<int>(1, (int)item.lines.size()) : 1;
        const int h = std::max(minicon_height, lines * linePitch());
        return ih > h && ih <= dy ? ih : h;
    }
    int lines = std::max<int>(1, (int)item.lines.size());
    int h = lines * linePitch() + (wrapped ? spacing : 2);
    // ours: a wrapped row with an icon (the scenario page's goals) is as
    // tall as the icon column, measured 32 px against the original's
    if (wrapped && !toggle_select && !item.iconPath.empty())
        h = std::max(h, minicon_height);
    return h;
}

void UiListBox::addItem(const std::string& text, Animation* iconArt) {
    addItem(text);
    items.back().iconArt = iconArt;
}

void UiListBox::addRow(const std::vector<std::string>& cells, const std::vector<SDL_Color>& colors) {
    addItem(cells.empty() ? std::string() : cells.front());
    items.back().cells = cells;
    items.back().cellColors = colors;
}

void UiListBox::addItem(const std::string& text, SDL_Color color) {
    addItem(text);
    items.back().hasColor = true;
    items.back().color = color;
}

int UiListBox::fittingFrom(int first) const {
    int room = dy - border * 2, n = 0;
    for (int i = first; i < (int)items.size(); i++) {
        room -= itemHeight(items[i]);
        if (room < 0) break;
        n++;
    }
    return std::max(1, n);
}

int UiListBox::getScrollMaximum() const {
    if (toggle_select || wrapped || ownRows()) {
        // Scrolls until the last item is in view
        int room = dy - border * 2;
        int first = (int)items.size();
        while (first > 0 && room - itemHeight(items[first - 1]) >= 0) {
            room -= itemHeight(items[first - 1]);
            first--;
        }
        return first;
    }
    return std::max(0, (int)items.size() - visible_items);
}

void UiListBox::setScrollPosition(int position) {
    // (its rows' heights first)
    if (ownRows()) {
        loadIcons();
        wrapItems(nullptr);
    }
    scroll_offset = std::clamp(position, 0, getScrollMaximum());
}

std::string UiListBox::getSelectedData() const {
    if (selected_index >= 0 && selected_index < (int)items.size()) {
        return items[selected_index].data;
    }
    return "";
}

std::string UiListBox::getSelectedText() const {
    if (selected_index >= 0 && selected_index < (int)items.size()) {
        return items[selected_index].text;
    }
    return "";
}

void UiListBox::wrapItems(SDL_Renderer* renderer) {
    // (0x517f98: with no column= the text's runs to the list's width less its
    // border twice)
    int room = dx - minicon_width - (ownRows() ? border * 2 : 0);
    // (measured: the original breaks a row's words on the font's own widths,
    // as its DrawText does - FontManager::getWrapWidth - not on the drawn
    // line's picture, which is wider by its outline: "Select the Zoom Out
    // button, then the Zoom In button." fits one goal line in the original)
    (void)renderer;
    auto width = [&](const std::string& s) {
        return resource_manager->getWrapWidth(font_id, font_size_id, s);
    };
    for (ListBoxItem& item : items) {
        if (!item.lines.empty()) continue;
        std::istringstream words(item.text);
        std::string word, current;
        while (words >> word) {
            std::string candidate = current.empty() ? word : current + " " + word;
            if (!current.empty() && width(candidate) > room) {
                item.lines.push_back(current);
                current = word;
            } else {
                current = candidate;
            }
        }
        if (!current.empty() || item.lines.empty()) item.lines.push_back(current);
    }
}

int UiListBox::getItemAtPoint(int px, int py) {
    if (px < cached_rect.x || px > cached_rect.x + cached_rect.w ||
        py < cached_rect.y || py > cached_rect.y + cached_rect.h) {
        return -1;
    }
    int relative_y = py - cached_rect.y - border;
    if (toggle_select || wrapped || ownRows()) {
        for (int i = scroll_offset; i < (int)items.size(); i++) {
            relative_y -= itemHeight(items[i]);
            if (relative_y < 0) return i;
        }
        return -1;
    }
    int index = scroll_offset + (relative_y / item_height);
    if (index >= 0 && index < (int)items.size()) return index;
    return -1;
}

SDL_Texture* UiListBox::loadIconTexture(SDL_Renderer* renderer, const std::string& path) {
    if (path.empty()) return nullptr;

    // [FIX] Improved path detection for ZT1 assets
    // If passed "ui/scenario/iconp/iconp", it constructs:
    // Raw: "ui/scenario/iconp/N" (Assuming folder structure)
    // Pal: "ui/scenario/iconp/iconp.pal"
    if (path.find('.') == std::string::npos) {
        // Assume path is the "base name" (e.g. .../iconp)
        // Check if it looks like a folder structure
        size_t lastSlash = path.find_last_of("/\\");
        std::string folder = (lastSlash == std::string::npos) ? path : path.substr(0, lastSlash);

        // ZT1 sprites are usually inside a folder with an 'N' file
        // We will try to find "N" in that folder.
        std::string rawPath = folder + "/N";
        std::string palPath = path + ".pal";

        return resource_manager->getZt1Texture(renderer, rawPath, palPath);
    }
    else {
        return resource_manager->getTexture(renderer, path);
    }
}

std::function<void(int)> UiListBox::clickObserver;

UiAction UiListBox::handleInputs(std::vector<Input>& inputs) {
    UiAction result = UiAction::NONE;
    for (const Input& input : inputs) {
        int mx = input.position.x;
        int my = input.position.y;

        if (input.event == InputEvent::CURSOR_MOVE) {
            hover_index = getItemAtPoint(mx, my);
        }
        else if (input.event == InputEvent::LEFT_CLICK) {
            // (a list switched off takes no pick - the original's lists'
            // disable slot, 0x6c: the show script's while it's Never)
            if (this->isDisabled())
                continue;
            int clicked = getItemAtPoint(mx, my);
            if (clicked >= 0 && items[clicked].disabled)
                clicked = -1;
            if (clicked >= 0 && clickObserver)
                clickObserver(this->getId());
            if (toggle_select && clicked >= 0) {
                items[clicked].checked = !items[clicked].checked;
                if (selection_action != UiAction::NONE) result = selection_action;
            } else if (clicked >= 0 && clicked != selected_index) {
                selected_index = clicked;
                if (selection_action != UiAction::NONE) result = selection_action;
            }
            if (double_click_action != UiAction::NONE && clicked >= 0) {
                const unsigned long long now = SDL_GetTicks();
                if (clicked == last_click_row && now - last_click_tick <= 500) {
                    result = double_click_action;
                    last_click_row = -1;
                } else {
                    last_click_row = clicked;
                    last_click_tick = now;
                }
            }
            if (!toggle_select && clicked >= 0 && onPick) {
                selected_index = clicked;
                onPick(clicked);
            }
            if (clicked < 0 && onEmpty && SDL_PointInRect(&input.position, &cached_rect)) {
                selected_index = -1;
                onEmpty();
            }
        }
        else if (input.event == InputEvent::SCROLL_UP) {
            if (getItemAtPoint(mx, my) >= 0 ||
                (mx >= cached_rect.x && mx <= cached_rect.x + cached_rect.w &&
                 my >= cached_rect.y && my <= cached_rect.y + cached_rect.h)) {
                if (scroll_offset > 0) scroll_offset--;
            }
        }
        else if (input.event == InputEvent::SCROLL_DOWN) {
            if (getItemAtPoint(mx, my) >= 0 ||
                (mx >= cached_rect.x && mx <= cached_rect.x + cached_rect.w &&
                 my >= cached_rect.y && my <= cached_rect.y + cached_rect.h)) {
                setScrollPosition(scroll_offset + 1);
            }
        }
    }
    UiAction childAction = handleInputChildren(inputs);
    if (childAction != UiAction::NONE) result = childAction;
    return result;
}

void UiListBox::loadIcons() {
    for (ListBoxItem& item : items)
        if (!item.iconArt && !item.iconPath.empty() && item.iconPath.find('.') == std::string::npos)
            item.iconArt = resource_manager->sharedAnimation(item.iconPath);
}

void UiListBox::draw(SDL_Renderer* renderer, SDL_Rect* layout_rect) {
    cached_rect.x = layout_rect->x + x;
    cached_rect.y = layout_rect->y + y;
    cached_rect.w = dx;
    cached_rect.h = dy;

    // Art and text are drawn in separate passes under GPU FSR
    const bool art = RenderSettings::drawsUiArt();
    if (!transparent && art) {
        SDL_SetRenderDrawColor(renderer, backcolor.r, backcolor.g, backcolor.b, backcolor.a);
        ZT_RenderFillRect(renderer, &cached_rect);
    }
    // No outline: border= is only the inset (the original's map, filter and
    // research lists have none)

    // (the rows' heights are their pictures': ownRows)
    if (ownRows()) {
        loadIcons();
        wrapItems(renderer);
    }

    int item_y = cached_rect.y + border;
    int max_items = std::min(ownRows() ? fittingFrom(scroll_offset) : visible_items, (int)items.size() - scroll_offset);

    if (toggle_select || wrapped) {
        // Checkbox in the mini-icon column, then the name wrapped to the
        // rest of the width
        wrapItems(renderer);
        int count = std::min(fittingFrom(scroll_offset),
                             (int)items.size() - scroll_offset);
        for (int i = 0; i < count; i++) {
            ListBoxItem& item = items[scroll_offset + i];
            int h = itemHeight(item);
            if (toggle_select && checkbox && art && !item.noBox) {
                int bw = 0, bh = 0;
                checkbox->queryTexture(CompassDirection::N, &bw, &bh);
                SDL_Rect box = {cached_rect.x + (minicon_width - bw) / 2,
                                item_y + (h - bh) / 2, bw, bh};
                checkbox->draw(renderer, &box, item.checked ? CompassDirection::S
                                                            : CompassDirection::N);
            }
            const bool hasIcon = wrapped && !toggle_select && !item.iconPath.empty();
            if (hasIcon) {
                // The row's icon in the mini-icon column, as the plain rows'
                if (!item.iconArt && !item.iconTex && !item.loadAttempted) {
                    if (item.iconPath.find('.') == std::string::npos)
                        item.iconArt = resource_manager->sharedAnimation(item.iconPath);
                    if (!item.iconArt)
                        item.iconTex = loadIconTexture(renderer, item.iconPath);
                    item.loadAttempted = true;
                }
                int iw = 0, ih = 0;
                if (item.iconArt)
                    item.iconArt->queryTexture(CompassDirection::N, &iw, &ih);
                else if (item.iconTex)
                    ArtScaler::querySize(item.iconTex, &iw, &ih);
                const int column = minicon_width > 0 ? minicon_width : 24;
                if (iw > 0 && ih > 0 && art) {
                    SDL_Rect iconRect = {cached_rect.x + 1 + std::max(0, (column - iw) / 2), item_y + (h - ih) / 2, iw, ih};
                    if (item.iconArt && anchorsIcons())
                        iconRect = anchoredIcon(item.iconArt, item_y, h, iw, ih);
                    if (item.iconArt) {
                        item.iconArt->draw(renderer, &iconRect, CompassDirection::N);
                    } else {
                        SDL_SetTextureBlendMode(item.iconTex, SDL_BLENDMODE_BLEND);
                        RenderSettings::applyArtScaleMode(item.iconTex);
                        ZT_RenderCopy(renderer, item.iconTex, nullptr, &iconRect);
                    }
                }
            }
            int ty = wrapped && !hasIcon ? item_y : item_y + (h - (int)item.lines.size() * linePitch()) / 2;
            for (const std::string& line : item.lines) {
                SDL_Texture* t = resource_manager->getStringTexture(
                    renderer, font_id, line, item.hasColor ? item.color : forecolor, font_size_id, shadowText());
                if (t && RenderSettings::drawsUiText()) {
                    int tw = 0, th = 0;
                    resource_manager->getTextSize(t, &tw, &th);
                    SDL_Rect dst = {cached_rect.x + minicon_width, ty, tw, th};
                    ZT_RenderCopy(renderer, t, nullptr, &dst);
                }
                ty += linePitch();
            }
            item_y += h;
        }
        drawChildren(renderer, &cached_rect);
        return;
    }

    for (int i = 0; i < max_items; i++) {
        int item_index = scroll_offset + i;
        if (item_index >= (int)items.size()) break;

        ListBoxItem& item = items[item_index];
        const int item_height = ownRows() ? itemHeight(item) : this->item_height;

        // Measured from the original: the selection box starts 2 px left
        // of the list and runs to its right edge (the scrollbar sits outside)
        // - at the list's own left with big pictures (12-31, the Animal,
        // Guest, Staff and Exhibit lists)
        const int before = ownRows() ? 0 : 2;
        SDL_Rect item_rect = {
            cached_rect.x - before,
            item_y,
            cached_rect.w + before,
            item_height
        };

        SDL_Color* bg = nullptr;
        SDL_Color* fg = &forecolor;

        if (item_index == selected_index) {
            bg = &selectbackcolor;
            fg = &selectcolor;
            // (a see-through list's selected row: its border only, no
            // selectbackcolor fill - measured 11-22, the Lab's Play
            // original: the Exhibit/Show and Staff lists' picked rows the
            // panel's own colour inside, 46,59,48, ours were filled tan)
            SDL_SetRenderDrawColor(renderer, bg->r, bg->g, bg->b, 255);
            // - a list whose selectbackcolor isn't its backcolor is filled:
            // the Help window's topics (help.lyt 121,104,50 on 244,228,204;
            // measured 12-27, the Lab, both games: the picked topic white on
            // brown, ours white on the paper)
            const bool ownFill = selectbackcolor.r != backcolor.r || selectbackcolor.g != backcolor.g ||
                                 selectbackcolor.b != backcolor.b;
            if (art && (!transparent || ownFill)) ZT_RenderFillRect(renderer, &item_rect);
            SDL_SetRenderDrawColor(renderer, 255, 217, 90, 255);
            if (art) ZT_RenderDrawRect(renderer, &item_rect);
        }
        else if (item_index == hover_index) {
            SDL_SetRenderDrawColor(renderer, highlightcolor.r, highlightcolor.g, highlightcolor.b, 100);
            if (art) ZT_RenderFillRect(renderer, &item_rect);
        }
        item_rect.x = cached_rect.x - 2; // (its picture and text from here)
        item_rect.w = cached_rect.w + 2;

        // --- FIXED LAZY LOAD ---
        // Only try to load if we haven't tried before.
        if (!item.iconArt && !item.iconTex && !item.iconPath.empty() && !item.loadAttempted) {
            // Use the UI animation path: it receives the same HD/upscale
            // handling as the rest of the interface, including show tricks.
            if (item.iconPath.find('.') == std::string::npos)
                item.iconArt = resource_manager->sharedAnimation(item.iconPath);
            if (!item.iconArt)
                item.iconTex = loadIconTexture(renderer, item.iconPath);
            item.loadAttempted = true;
        }

        int text_x_offset = minicon_width > 0 ? minicon_width + 2 : 2;
        if (item.iconArt) {
            int iw = 0, ih = 0;
            item.iconArt->queryTexture(CompassDirection::N, &iw, &ih);
            int column = minicon_width > 0 ? minicon_width : 24;
            SDL_Rect iconRect;
            if (anchorsIcons() || ownRows()) {
                iconRect = anchoredIcon(item.iconArt, item_rect.y, item_height, iw, ih);
            } else {
            float fit = std::min(1.0f,std::min((column-6.0f)/std::max(1,iw),(item_height-4.0f)/std::max(1,ih)));
            iw = std::max(1,static_cast<int>(iw*fit));ih = std::max(1,static_cast<int>(ih*fit));
            iconRect = {item_rect.x + 3 + std::max(0, (column - 6 - iw) / 2),
                        item_rect.y + (item_height - ih) / 2, iw, ih};
            }
            if (minicon_width <= 0) text_x_offset = 24;
            if (art)
                item.iconArt->draw(renderer, &iconRect, CompassDirection::N);
        } else if (item.iconTex) {
            // Its own size where the list has a mini icon column, else small
            int iw = 18, ih = 18;
            if (minicon_width >= 30)
                ArtScaler::querySize(item.iconTex, &iw, &ih);
            SDL_Rect iconRect = {
                item_rect.x + 3,
                item_rect.y + (item_height - ih) / 2,
                iw, ih
            };
            SDL_SetTextureBlendMode(item.iconTex, SDL_BLENDMODE_BLEND);
            RenderSettings::applyArtScaleMode(item.iconTex);
            if (art)
                ZT_RenderCopy(renderer, item.iconTex, nullptr, &iconRect);
            if (minicon_width <= 0)
                text_x_offset = 24;
        }

        if (!item.cells.empty() && columns.size() >= 2) {
            float scale = dx > 0 ? cached_rect.w / static_cast<float>(dx) : 1.0f;
            for (size_t k = 0; k < item.cells.size() && k + 1 < columns.size(); k++) {
                const SDL_Color* c = fg;
                if (item_index != selected_index && k < item.cellColors.size() && item.cellColors[k].a)
                    c = &item.cellColors[k];
                SDL_Texture* t = resource_manager->getStringTexture(renderer, font_id, item.cells[k], *c, font_size_id, shadowText());
                if (!t || !RenderSettings::drawsUiText())
                    continue;
                int tw = 0, th = 0;
                resource_manager->getTextSize(t, &tw, &th);
                int left = cached_rect.x + static_cast<int>(columns[k + 1] * scale);
                int right = cached_rect.x + (k + 2 < columns.size() ? static_cast<int>(columns[k + 2] * scale) : cached_rect.w);
                SDL_Rect dst = {k == 0 ? left + 1 : right - 1 - tw, item_rect.y + (item_height - th) / 2, tw, th};
                ZT_RenderCopy(renderer, t, nullptr, &dst);
            }
        } else if (!item.text.empty()) {
            std::string label = item.text;
            SDL_Color color = item.hasColor && item_index != selected_index ? item.color : *fg;
            if (item.disabled)
                color = SDL_Color{128, 128, 128, 255};
            SDL_Texture* text_texture = resource_manager->getStringTexture(renderer,font_id,label,color,font_size_id,shadowText() && !item.disabled);

            // (ours: the right-edge text first, whole; the rest is left for the row's text)
            int right_w = 0;
            if (!item.right.empty()) {
                SDL_Texture* rt = resource_manager->getStringTexture(renderer, font_id, item.right, color, font_size_id, shadowText());
                if (rt) {
                    int rh = 0;
                    resource_manager->getTextSize(rt, &right_w, &rh);
                    SDL_Rect rr = {item_rect.x + item_rect.w - 3 - right_w, item_rect.y + (item_height - rh) / 2, right_w, rh};
                    if (RenderSettings::drawsUiText())
                        ZT_RenderCopy(renderer, rt, nullptr, &rr);
                    right_w += 10;
                }
            }
            if (text_texture) {
                int tex_w, tex_h;
                resource_manager->getTextSize(text_texture, &tex_w, &tex_h);
                // (a row as tall as its lines has them all)
                if (ownRows() && item.lines.size() > 1 && item.right.empty()) {
                    int line_y = item_rect.y + (item_height - (int)item.lines.size() * linePitch()) / 2;
                    const int room = std::max(0, item_rect.w - text_x_offset - 2);
                    for (std::string line : item.lines) {
                        SDL_Texture* t = resource_manager->getStringTexture(renderer, font_id, line, color, font_size_id, shadowText() && !item.disabled);
                        int lw = 0, lh = 0;
                        if (t) resource_manager->getTextSize(t, &lw, &lh);
                        // (a word wider than the column cut short: DrawText's
                        // 0x40c10 at 0x417d94, DT_WORD_ELLIPSIS)
                        while (t && lw > room && !line.empty()) {
                            size_t end = line.size() - 1;
                            while (end > 0 && (static_cast<unsigned char>(line[end]) & 0xc0) == 0x80) --end;
                            line.resize(end);
                            t = resource_manager->getStringTexture(renderer, font_id, line + "...", color, font_size_id, shadowText() && !item.disabled);
                            if (t) resource_manager->getTextSize(t, &lw, &lh);
                        }
                        if (t && RenderSettings::drawsUiText()) {
                            SDL_Rect dst = {item_rect.x + text_x_offset, line_y, lw, lh};
                            ZT_RenderCopy(renderer, t, nullptr, &dst);
                        }
                        line_y += linePitch();
                    }
                    item_y += item_height;
                    continue;
                }
                int available = std::max(0,item_rect.w-text_x_offset-2-right_w);
                // A name too long for the row goes onto two lines, broken at
                // a space, as the original draws it (measured: the Lab's Play
                // original, Staff List, "Maintenance Worker 1" over two
                // lines in its row, 11-22); only one too long even so is cut
                // short with "..."
                if (tex_w > available && !centered) {
                    SDL_Texture *first = nullptr, *second = nullptr;
                    int fw = 0, fh = 0, sw = 0, sh = 0;
                    for (size_t cut = label.rfind(' '); cut != std::string::npos && cut > 0;
                         cut = label.rfind(' ', cut - 1)) {
                        first = resource_manager->getStringTexture(renderer, font_id, label.substr(0, cut), color, font_size_id, shadowText());
                        second = resource_manager->getStringTexture(renderer, font_id, label.substr(cut + 1), color, font_size_id, shadowText());
                        if (!first || !second)
                            break;
                        resource_manager->getTextSize(first, &fw, &fh);
                        resource_manager->getTextSize(second, &sw, &sh);
                        if (fw <= available && sw <= available)
                            break;
                        first = second = nullptr;
                    }
                    if (first && second && fh + sh <= item_height + 4) {
                        int top = item_rect.y + (item_height - fh - sh) / 2, second_y = top + fh;
                        if (anchorsIcons()) {
                            top = item_rect.y + (item_height - 2 * linePitch()) / 2;
                            second_y = top + linePitch();
                        }
                        SDL_Rect r1 = {item_rect.x + text_x_offset, top, fw, fh};
                        SDL_Rect r2 = {item_rect.x + text_x_offset, second_y, sw, sh};
                        if (RenderSettings::drawsUiText()) {
                            ZT_RenderCopy(renderer, first, nullptr, &r1);
                            ZT_RenderCopy(renderer, second, nullptr, &r2);
                        }
                        item_y += item_height;
                        continue;
                    }
                }
                if (tex_w > available) {
                    // Keep native-resolution glyphs. Shrinking the destination
                    // rectangle squeezed long show names into blurry lettering.
                    do {
                        if (label.empty()) break;
                        size_t end=label.size()-1;
                        while(end>0 && (static_cast<unsigned char>(label[end])&0xc0)==0x80)--end;
                        label.resize(end);
                        text_texture=resource_manager->getStringTexture(renderer,font_id,label+"...",color,font_size_id,shadowText() && !item.disabled);
                        if(text_texture)resource_manager->getTextSize(text_texture,&tex_w,&tex_h);
                    } while(text_texture && tex_w>available);
                }
                SDL_Rect text_rect = {
                    centered ? item_rect.x + (item_rect.w - tex_w) / 2
                             : item_rect.x + text_x_offset,
                    item_rect.y + (item_height - (anchorsIcons() || ownRows() ? linePitch() : tex_h)) / 2,
                    tex_w, tex_h
                };
                if (text_texture && tex_w <= available && RenderSettings::drawsUiText())
                    ZT_RenderCopy(renderer, text_texture, nullptr, &text_rect);
            }
        }
        item_y += item_height;
    }

    // The scrollbar is its own element (UiScrollBar), linked by the layout
    drawChildren(renderer, &cached_rect);
}
SDL_Rect UiListBox::anchoredIcon(Animation* icon, int rowY, int rowH, int iw, int ih) const {
    int ax = 0, ay = 0;
    icon->anchorOffset(CompassDirection::N, &ax, &ay);
    return SDL_Rect{cached_rect.x + ax, rowY + rowH / 2 - ih / 2 + ay, iw, ih};
}