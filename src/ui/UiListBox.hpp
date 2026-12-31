#ifndef UI_LISTBOX_HPP
#define UI_LISTBOX_HPP

#include <functional>
#include <vector>
#include <string>
#include <SDL3/SDL.h>

#include "UiElement.hpp"
#include "UiScrollBar.hpp"
#include "../IniReader.hpp"
#include "../ResourceManager.hpp"

struct ListBoxItem {
    std::string text;
    std::string data;
    uint32_t textId = 0;
    std::string iconPath;
    SDL_Texture* iconTex = nullptr;
    bool loadAttempted = false; // [FIX] Prevents lag if file is missing
    bool checked = true;        // toggleselect lists: the item's checkbox
    bool noBox = false;         // toggleselect lists: words only, nothing to tick
    std::vector<std::string> lines; // toggleselect lists: wrapped text
    bool hasColor = false;          // its own text colour (a warning in red)
    SDL_Color color = {0, 0, 0, 255};
    // Column lists: its cells, each with its colour (alpha 0: the list's)
    std::vector<std::string> cells;
    std::vector<SDL_Color> cellColors;
    Animation* iconArt = nullptr; // an icon drawn from art (a guest's, in its colours)
    // ours: text kept whole at the row's right edge (a size); the row's own
    // text is shortened with "..." to leave room for it
    std::string right;
    // greyed: drawn in the list's grey (128,128,128 - measured 11-22, the
    // original's content filter in Tutorial 1) and not picked by a click
    bool disabled = false;
};

class Animation;

class UiListBox : public UiElement, public UiScrollable {
public:
    UiListBox(IniReader* ini_reader, ResourceManager* resource_manager, std::string name);
    ~UiListBox();

    UiAction handleInputs(std::vector<Input>& inputs) override;
    void draw(SDL_Renderer* renderer, SDL_Rect* layout_rect) override;

    // Its text's shadow: off unless the layout asks (zoo.exe UIListBox's
    // reset 0x4d38fa leaves +0x344 at the base reset's 0; loadConfig
    // 0x4d32c9 reads shadowtext). measured 12-14, the Lab's Play original:
    // the content filter list 22900 +0x344 0; the scenario list flat too
    bool shadowText() const { return this->ini_reader && this->ini_reader->getInt(this->name, "shadowtext", 0) != 0; }

    void addItem(const std::string& text, const std::string& data = "", const std::string& icon = "");
    void addItem(uint32_t textId, const std::string& data = "", const std::string& icon = "");
    void clear();
    // Paragraph lists (the Zookeeper Recommendations): each item wrapped
    // to the width, the layout's spacing= between them, in its own colour
    void setWrapped(bool on) { wrapped = on; }
    void addItem(const std::string& text, SDL_Color color);
    // Lists with column= offsets (the Commerce Building List): a row of
    // cells, the first from its column's left, the rest right-aligned to
    // the next column (the last to the list's edge), as measured
    void addRow(const std::vector<std::string>& cells, const std::vector<SDL_Color>& colors = {});
    // An item whose mini icon is art (not owned)
    void addItem(const std::string& text, Animation* iconArt);
    // An item's own text colour (the Message List's red news)
    void setItemColor(int index, SDL_Color color) {
        if (index >= 0 && index < (int)items.size()) { items[index].hasColor = true; items[index].color = color; }
    }

    // ours: an item's text at the right edge, kept whole (the Mod Menu's sizes)
    void setItemRight(int index, const std::string& text) {
        if (index >= 0 && index < (int)items.size()) items[index].right = text;
    }

    int getSelectedIndex() const { return selected_index; }
    void setSelectedIndex(int index) { selected_index = index; }
    std::string getSelectedData() const;
    std::string getSelectedText() const;
    size_t getItemCount() const { return items.size(); }
    // A wrapped row's lines, as they're drawn (the scenario page's goals)
    size_t getItemLines(size_t i) { wrapItems(nullptr); return i < items.size() ? items[i].lines.size() : 0; }
    void setItemDisabled(size_t i, bool off) { if (i < items.size()) items[i].disabled = off; }
    // A row's height, as the layout counts it
    int getRowHeight() const { return item_height; }

    void setSelectionAction(UiAction action) { selection_action = action; }
    // A row clicked twice (the layout's handledoubleclicks=1: the Scenario
    // list's "pick", zoo.exe scenario_ScenarioList_pick 0x4cb2f8 - the Play
    // button pressed when it's lit); within the time Windows gives a double
    // click (500 ms, ours: the system's)
    void setDoubleClickAction(UiAction action) { double_click_action = action; }
    // A row clicked, each click (the same row again too): the original's
    // list handlers run on every click (zoo.exe infostf2_AssignList_click
    // 0x61861b) - ours: a hook for them
    std::function<void(int)> onPick;
    // Clicked below its last row: the handler gets -1 (zoo.exe 0x4ed344 with
    // +0x37c, -1 where no row is, 0x5ac34a) - ours: a hook for it
    std::function<void()> onEmpty;
    // Told the id of every list a row of which is clicked (zoo.exe's click
    // observer 0x5b0f51, which the tutorials' rules 10 and 11 register)
    static std::function<void(int)> clickObserver;

    // toggleselect=1 lists (the research categories): every item has a
    // checkbox, drawn in the miniconwidth column; clicking toggles it
    bool isChecked(int index) const {
        return index >= 0 && index < (int)items.size() && items[index].checked;
    }
    void setChecked(int index, bool on) {
        if (index >= 0 && index < (int)items.size()) items[index].checked = on;
    }
    void setItemNoBox(int index) {
        if (index >= 0 && index < (int)items.size()) items[index].noBox = true;
    }

    // Id of the UIScrollBar this list uses ("scrollbar=" in the layout)
    int getScrollBarId() const { return scrollbar_id; }

    // UiScrollable
    int getScrollPosition() const override { return scroll_offset; }
    int getScrollMaximum() const override;
    int getScrollPage() const override {
        return toggle_select || wrapped || ownRows() ? fittingFrom(scroll_offset) : visible_items;
    }
    void setScrollPosition(int position) override;
    SDL_Rect getScrollBounds() const override { return cached_rect; }

private:
    std::vector<ListBoxItem> items;
    int selected_index = -1;
    int hover_index = -1;
    int scroll_offset = 0;
    int visible_items = 10;

    int x = 0, y = 0, dx = 100, dy = 200;

    SDL_Color forecolor = {156, 205, 183, 255};
    SDL_Color backcolor = {121, 104, 50, 255};
    SDL_Color highlightcolor = {156, 205, 183, 255};
    SDL_Color selectcolor = {255, 255, 255, 255};
    SDL_Color selectbackcolor = {121, 104, 50, 255};

    int font_id = 14002;
    int font_size_id = 0;
    int item_height = 16;
    int scrollbar_id = 0;

    bool transparent = true;
    int border = 2;

    bool centered = false; // justify=center (the content filter's list)
    bool toggle_select = false;
    bool wrapped = false;
    int minicon_height = 0; // (miniconheight=: a wrapped row with an icon is at least that tall)
    int spacing = 0;
    int minicon_width = 0;
    std::vector<int> columns; // column= (the first is the icon's)
    Animation* checkbox = nullptr;
    int line_height = 16;
    int itemHeight(const ListBoxItem& item) const;
    int fittingFrom(int first) const; // items that fit from first on
    // (measured 12-19, the Lab's Play original, the scenario screen's two
    // lists: the original puts a row's icon at the list's left edge, its
    // frame centred down the row and then moved by the frame's own anchor -
    // Animation::anchorOffset, as the HUD's buttons. Bullet, tick and clock
    // all land on the original's pixels. Only the 32 px icon columns are
    // measured: the scenario lists and the zoo's Scenario Information)
    bool anchorsIcons() const { return minicon_width == 32 && minicon_height == 32; }
    // (measured the same day there: a row's lines step the font's height and
    // one - GDI's spacing, as item_height - 16 px for 15 px Arial, and one
    // line sits as if it were that tall; elsewhere unmeasured, as it was)
    int linePitch() const { return anchorsIcons() || ownRows() ? line_height + 1 : line_height; }
    // Lists with a wide icon column: each row as tall as its own picture, no
    // less than miniconheight (none given: nothing) or its name's lines, the
    // picture at its own size (zoo.exe UIListBoxEntry::setNormalIcon
    // 0x417e94: the row's +0x24 the larger of the picture's box and the
    // list's +0x390, then the text's, broken at words in its column's width,
    // 0x417c8c; measured 12-31, the Lab, both
    // games: the Animal List's allosaurus 32 px, its buffalo 30; 12-27: the
    // Show Script's tricks and the completed research 32, icons 44 x 32)
    bool ownRows() const { return minicon_width >= 30 && !toggle_select && !wrapped && !anchorsIcons(); }
    void loadIcons();
    SDL_Rect anchoredIcon(Animation* icon, int rowY, int rowH, int iw, int ih) const;
    void wrapItems(SDL_Renderer* renderer);

    UiAction selection_action = UiAction::NONE;
    UiAction double_click_action = UiAction::NONE;
    int last_click_row = -1;
    unsigned long long last_click_tick = 0;
    SDL_Rect cached_rect = {0, 0, 0, 0};

    void parseColors(IniReader* ini, const std::string& section, const std::string& key, SDL_Color& color);
    int getItemAtPoint(int px, int py);

    SDL_Texture* loadIconTexture(SDL_Renderer* renderer, const std::string& path);
};

#endif // UI_LISTBOX_HPP