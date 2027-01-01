#ifndef FONT_MANAGER_HPP
#define FONT_MANAGER_HPP
#include <functional>
#include <string>
#include <unordered_map>
#include <SDL3_ttf/SDL_ttf.h>

// ============================================================================
// FONT MANAGER
// ============================================================================
// Layouts name fonts by string-table id, as the original does: "font=14002"
// is the face ("Arial Bold") and "fontsize=14003" the point size ("10").
// The original draws them with Windows GDI: 96 DPI, no anti-aliasing, and a
// one-pixel dark shadow down and to the right. This reproduces that.
//
// UI scaling: with a text scale above 1 (menus scaled to fit the window),
// text is rendered by the font at the final screen size, so it stays sharp,
// with smoothing on and the shadow scaled to match. Callers keep working in
// layout units: querySize() reports a texture's size in those units.
// ============================================================================

class FontManager {
public:
  using StringLookup = std::function<std::string(uint32_t)>;

  FontManager();
  ~FontManager();

  // Where face names and sizes come from (the game's string table)
  void setStringLookup(StringLookup lookup) { strings = lookup; }

  // fontSizeId 0 = the size id that conventionally follows the face id
  // shadow: the text over a black copy of it one pixel down and right (a
  // layout's shadowtext, 1 unless it says 0)
  SDL_Texture *getStringTexture(SDL_Renderer *renderer, int fontId,
                                const std::string &string, SDL_Color color,
                                int fontSizeId = 0, bool shadow = true);

  // Height of one line of text in this font, in layout pixels
  int getLineHeight(int fontId, int fontSizeId = 0);
  // A text's width in layout pixels (measured at 1x, as the line height)
  int getTextWidth(int fontId, int fontSizeId, const std::string &text);
  // A line's width as zoo.exe's word breaks measure it (DrawText with
  // DT_WORDBREAK: the font's kerning pairs counted) - on Windows asked of
  // GDI itself, elsewhere getTextWidth
  int getWrapWidth(int fontId, int fontSizeId, const std::string &text);

  // Screen pixels per layout pixel for text rendered from now on
  void setScale(float scale) { this->scale = scale > 0.0f ? scale : 1.0f; }

  // Size of a texture from getStringTexture, in layout pixels
  void querySize(SDL_Texture *texture, int *w, int *h);

  // ours: the texts drawn are kept to be drawn again, and the money, the date
  // and the names keep making new ones: past kTextsKept of them, those not
  // asked for in the last idleMs are let go
  static constexpr size_t kTextsKept = 512;
  void trimTexts(Uint64 idleMs);
  size_t textsKept() const { return texture_cache.size(); }
  // (moved on each time any are: what holds a text from frame to frame - a
  // button - asks for it again)
  uint32_t textsTrimmed() const { return trims; }

private:
  StringLookup strings;
  float scale = 1.0f;
  std::unordered_map<std::string, TTF_Font *> fonts;
  std::unordered_map<std::string, SDL_Texture *> texture_cache;
  struct Drawn { float scale = 1.0f; Uint64 used = 0; }; // (when last asked for)
  std::unordered_map<SDL_Texture *, Drawn> texture_scale;
  size_t trim_at = kTextsKept;
  uint32_t trims = 0;

  TTF_Font *getFont(int fontId, int fontSizeId, float scale);
  void clearCache();
};
#endif
