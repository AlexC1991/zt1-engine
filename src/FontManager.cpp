#include "FontManager.hpp"
#include <SDL3/SDL.h>
#include "Utils.hpp"
#include "Paths.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <sstream>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

// Windows font file for a GDI face name. Only Arial and Arial Bold appear in
// the game's layouts.
std::string systemFontFile(std::string face) {
  std::transform(face.begin(), face.end(), face.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  const char *file = nullptr;
  if (face == "arial bold")
    file = "arialbd.ttf";
  else if (face == "arial")
    file = "arial.ttf";
  else if (face == "arial italic")
    file = "ariali.ttf";
  else if (face == "arial bold italic")
    file = "arialbi.ttf";
  if (!file)
    return "";

  std::vector<std::string> dirs;
  if (const char *windir = std::getenv("WINDIR"))
    dirs.push_back(std::string(windir) + "/Fonts/");
  dirs.push_back("C:/Windows/Fonts/");
  dirs.push_back("/usr/share/fonts/truetype/msttcorefonts/");
  for (const std::string &dir : dirs) {
    std::string path = dir + file;
    if (std::filesystem::exists(path))
      return path;
  }
  return "";
}

bool isBold(const std::string &face) {
  return face.find("Bold") != std::string::npos ||
         face.find("bold") != std::string::npos;
}

} // namespace

FontManager::FontManager() {}

FontManager::~FontManager() {
  this->clearCache();
  for (auto &f : this->fonts)
    if (f.second)
      TTF_CloseFont(f.second);
  TTF_Quit();
}

void FontManager::clearCache() {
  for (auto &entry : texture_cache)
    if (entry.second)
      SDL_DestroyTexture(entry.second);
  texture_cache.clear();
  texture_scale.clear();
}

void FontManager::trimTexts(Uint64 idleMs) {
  const Uint64 now = SDL_GetTicks();
  bool any = false;
  for (auto it = texture_cache.begin(); it != texture_cache.end();) {
    auto drawn = texture_scale.find(it->second);
    if (drawn != texture_scale.end() && now - drawn->second.used < idleMs) {
      ++it;
      continue;
    }
    if (drawn != texture_scale.end())
      texture_scale.erase(drawn);
    SDL_DestroyTexture(it->second);
    it = texture_cache.erase(it);
    any = true;
  }
  if (any)
    ++trims;
  // (not looked through again for every new text when all are in use)
  trim_at = std::max(kTextsKept, texture_cache.size() + kTextsKept / 2);
}

TTF_Font *FontManager::getFont(int fontId, int fontSizeId, float scale) {
  // The same font at another UI scale is another TTF_Font (rendered at that
  // DPI), so the scale is part of the key
  int dpi = static_cast<int>(96.0f * scale + 0.5f);
  std::string key = std::to_string(fontId) + "_" + std::to_string(fontSizeId) +
                    "_" + std::to_string(dpi);
  auto it = fonts.find(key);
  if (it != fonts.end())
    return it->second;

  std::string face = strings ? strings(fontId) : "";
  int points = 0;
  if (strings) {
    // The size id is given by the layout, or follows the face id
    std::vector<int> sizeIds;
    if (fontSizeId > 0)
      sizeIds.push_back(fontSizeId);
    sizeIds.push_back(fontId + 1);
    sizeIds.push_back(fontId + 2);
    for (int id : sizeIds) {
      points = std::atoi(strings(id).c_str());
      if (points > 0)
        break;
    }
  }
  if (points <= 0)
    points = 10;

  TTF_Font *font = nullptr;
  // (SDL3_ttf: opened, then sized at the DPI - SDL2_ttf's TTF_OpenFontDPI)
  auto open = [points, dpi](const std::string &path) {
    TTF_Font *f = TTF_OpenFont(path.c_str(), static_cast<float>(points));
    if (f)
      TTF_SetFontSizeDPI(f, static_cast<float>(points), dpi, dpi);
    return f;
  };
  std::string file = systemFontFile(face);
  if (!file.empty()) {
    font = open(file);
  }
  if (!font) {
    // Bundled fallback when the Windows font isn't available
    std::string fallback = isBold(face) ? "Aileron-Bold.otf" : "Aileron-Regular.otf";
    // (the engine's own fonts folder, beside the exe)
    font = open(Paths::appDir() + "fonts/" + fallback);
    SDL_Log("[FontManager] '%s' not found, using %s", face.c_str(),
            fallback.c_str());
  }
  if (font) {
    // At 1x, GDI-style: hinted for monochrome (rendered without smoothing).
    // Scaled up, ordinary hinting with smoothing reads better.
    TTF_SetFontHinting(font, dpi == 96 ? TTF_HINTING_MONO : TTF_HINTING_NORMAL);
  }
  fonts[key] = font;
  return font;
}

int FontManager::getLineHeight(int fontId, int fontSizeId) {
  // Layout metric: always measured at 1x
  TTF_Font *font = getFont(fontId, fontSizeId, 1.0f);
  return font ? TTF_GetFontHeight(font) : 14;
}

// zoo.exe's text boxes break their lines with DrawText's DT_WORDBREAK (the
// box's size 0x44389c, each line drawn 0x419b0c: 0x810 / 0x40c10), which
// fits a line by its width with the font's kerning pairs taken off - "r,",
// "AV", "Te" - where GetTextExtentPoint32 counts none. Measured 11-29:
// Holiday Tree Farm's holiday tree popup (confirmm.lyt Message, 309 wide,
// border 1: 307 for the text) keeps "...for a reindeer, you are now" on its
// first line, 308 px unkerned, 307 kerned; DrawText breaks it at 306. So the
// width is asked of GDI with the original's font (the face, its point size
// at 96 dpi, bold for a bold face): DT_CALCRECT | DT_SINGLELINE
int FontManager::getWrapWidth(int fontId, int fontSizeId, const std::string &text) {
#ifdef _WIN32
  if (text.empty() || !strings)
    return 0;
  static HDC dc = CreateCompatibleDC(nullptr);
  static std::map<std::pair<int, int>, HFONT> gdiFonts;
  HFONT &font = gdiFonts[{fontId, fontSizeId}];
  if (!font && dc) {
    const std::string face = strings(fontId);
    int points = 0;
    for (int id : {fontSizeId, fontId + 1, fontId + 2})
      if (id > 0 && points <= 0)
        points = std::atoi(strings(id).c_str());
    if (points <= 0)
      points = 10;
    std::string name = face;
    if (const size_t at = name.find(" Bold"); at != std::string::npos)
      name.erase(at, 5);
    font = CreateFontA(-MulDiv(points, 96, 72), 0, 0, 0, isBold(face) ? FW_BOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, name.c_str());
  }
  if (font && dc) {
    SelectObject(dc, font);
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0)
      MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), n);
    RECT r{0, 0, 0, 0};
    DrawTextW(dc, wide.c_str(), n, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    return r.right - r.left;
  }
#endif
  return getTextWidth(fontId, fontSizeId, text);
}

int FontManager::getTextWidth(int fontId, int fontSizeId, const std::string &text) {
  TTF_Font *font = getFont(fontId, fontSizeId, 1.0f);
  int w = 0, h = 0;
  if (font && !text.empty())
    TTF_GetStringSize(font, text.c_str(), 0, &w, &h);
  return w;
}

void FontManager::querySize(SDL_Texture *texture, int *w, int *h) {
  int tw = 0, th = 0;
  if (texture)
    ZT_QueryTexture(texture, nullptr, nullptr, &tw, &th);
  auto it = texture_scale.find(texture);
  float s = 1.0f;
  if (it != texture_scale.end()) {
    s = it->second.scale;
    it->second.used = SDL_GetTicks();
  }
  if (w)
    *w = static_cast<int>(tw / s + 0.5f);
  if (h)
    *h = static_cast<int>(th / s + 0.5f);
}

SDL_Texture *FontManager::getStringTexture(SDL_Renderer *renderer, int fontId,
                                           const std::string &string,
                                           SDL_Color color, int fontSizeId, bool withShadow) {
  if (string.empty())
    return nullptr;
  TTF_Font *font = getFont(fontId, fontSizeId, scale);
  if (!font)
    return nullptr;
  const bool smooth = scale > 1.01f;

  std::stringstream ss;
  ss << fontId << "_" << fontSizeId << "_" << scale << "_" << (int)color.r << "_"
     << (int)color.g << "_" << (int)color.b << "_" << (int)color.a << "_"
     << (withShadow ? "" : "ns_") << string;
  std::string key = ss.str();
  auto cached = texture_cache.find(key);
  if (cached != texture_cache.end()) {
    texture_scale[cached->second].used = SDL_GetTicks();
    return cached->second;
  }
  if (texture_cache.size() >= trim_at)
    trimTexts(10000);

  auto render = [&](SDL_Color c) {
    return smooth ? TTF_RenderText_Blended(font, string.c_str(), 0, c)
                  : TTF_RenderText_Solid(font, string.c_str(), 0, c);
  };
  SDL_Surface *text = render(color);
  SDL_Surface *shadow = render(SDL_Color{0, 0, 0, 255});
  if (!text || !shadow) {
    if (text)
      SDL_DestroySurface(text);
    if (shadow)
      SDL_DestroySurface(shadow);
    return nullptr;
  }

  // Text over its shadow, offset one layout pixel down and to the right
  int offset = std::max(1, static_cast<int>(scale + 0.5f));
  SDL_Surface *out = SDL_CreateSurface(text->w + offset, text->h + offset, SDL_PIXELFORMAT_ARGB8888);
  SDL_Texture *texture = nullptr;
  if (out) {
    SDL_FillSurfaceRect(out, nullptr, ZT_MapRGBA(out->format, 0, 0, 0, 0));
    if (smooth) {
      // Blend the smoothed glyph edges rather than overwriting
      SDL_SetSurfaceBlendMode(shadow, SDL_BLENDMODE_BLEND);
      SDL_SetSurfaceBlendMode(text, SDL_BLENDMODE_BLEND);
    }
    SDL_Rect shadowPos = {offset, offset, 0, 0};
    if (withShadow)
      SDL_BlitSurface(shadow, nullptr, out, &shadowPos);
    SDL_Rect textPos = {0, 0, 0, 0};
    SDL_BlitSurface(text, nullptr, out, &textPos);
    texture = SDL_CreateTextureFromSurface(renderer, out);
    SDL_DestroySurface(out);
  }
  SDL_DestroySurface(text);
  SDL_DestroySurface(shadow);

  if (texture) {
    // Drawn at the size it was rendered for, pixel for pixel
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    texture_cache[key] = texture;
    texture_scale[texture] = {scale, SDL_GetTicks()};
  }
  return texture;
}
