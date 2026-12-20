#include "LoadScreen.hpp"

#include <SDL3/SDL.h>

#include "ArtScaler.hpp"
#include "IniReader.hpp"
#include "IntroFilms.hpp"
#include "OriginalConstants.hpp"
#include "Paths.hpp"

#include <thread>
#include <atomic>
#include <cmath>
#include <filesystem>

// ours: the [UI] keys the original reads at start, from the game's own
// zoo.ini where there is one (an installed engine keeps a zoo.ini of its
// own, which never had them), else ours
static std::string originalIni() {
  std::string game = Paths::gameDir();
  std::error_code ec;
  if (!game.empty() && std::filesystem::exists(game + "zoo.ini", ec))
    return game + "zoo.ini";
  return Paths::configFile();
}

bool LoadScreen::films(Window * window) {
  IniReader ini(originalIni());
  std::string game = Paths::gameDir();
  return IntroFilms::play(window, ini, game.empty() ? std::string(".") : game);
}

// The loading screen (zoo.exe 0x4bcd05..0x4bce88): the expansion's picture
// in the middle of the screen, and on it the loading bar - 0x52ae16 reads
// its rectangle, colour and shadow from zoo.ini's [UI] (put on the
// picture's corner), 0x4f202e draws it as loading goes on: the shadow in
// its colour, then the bar over it, both as wide as loading has got. ours:
// how far loading has got is our own loading's (the original counts its
// [UI] progresscalls)
void LoadScreen::run(Window * window, Config * config, ResourceManager * resource_manager) {
  (void) config;
  SDL_Texture * background = resource_manager->getLoadTexture(window->renderer);

  SDL_Event event;

  std::atomic<float> progress;
  std::atomic<bool> is_done = false;
  IniReader ini(originalIni());
  SDL_Color bar = {(Uint8) ini.getInt("UI", "progressRed", Original::progressRed),
                   (Uint8) ini.getInt("UI", "progressGreen", Original::progressGreen),
                   (Uint8) ini.getInt("UI", "progressBlue", Original::progressBlue), 255};
  SDL_Color shadow = {(Uint8) ini.getInt("UI", "progressShadowRed", Original::progressShadowRed),
                      (Uint8) ini.getInt("UI", "progressShadowGreen", Original::progressShadowGreen),
                      (Uint8) ini.getInt("UI", "progressShadowBlue", Original::progressShadowBlue), 255};
  const int left = ini.getInt("UI", "progressLeft", Original::progressLeft);
  const int top = ini.getInt("UI", "progressTop", Original::progressTop);
  const int width = ini.getInt("UI", "progressRight", Original::progressRight) - left;
  const int height = ini.getInt("UI", "progressBottom", Original::progressBottom) - top;
  const int shadowX = ini.getInt("UI", "progressShadowXOffset", Original::progressShadowXOffset);
  const int shadowY = ini.getInt("UI", "progressShadowYOffset", Original::progressShadowYOffset);
  SDL_Rect background_rect = {0, 0, 0, 0};
  if (background)
    ArtScaler::querySize(background, &background_rect.w, &background_rect.h);
  SDL_Rect window_rect;

  std::thread loading_thread(&ResourceManager::load_all, resource_manager, &progress, &is_done);
  while (is_done == false) {
    window->clear();
    if (SDL_PollEvent(&event)) {
      switch (event.type) {
        case SDL_EVENT_QUIT:
          std::exit(0);
          break;
      }
    }
    SDL_GetWindowSize(window->window, &window_rect.w, &window_rect.h);
    background_rect.x = window_rect.w /2 - background_rect.w / 2;
    background_rect.y = window_rect.h /2 - background_rect.h / 2;
    if (background) {
      if (ArtScaler::scaleOf(background) > 1)
        SDL_SetTextureScaleMode(background, SDL_SCALEMODE_LINEAR);
      ZT_RenderCopy(window->renderer, background, NULL, &background_rect);
    }

    // (0x4f202e: rounded, and never past the bar's own width)
    float got = progress;
    got = got < 0.0f ? 0.0f : (got > 100.0f ? 100.0f : got);
    int done = (int) std::lround(width * got / 100.0f);
    if (done > 0) {
      SDL_Rect r = {background_rect.x + left + shadowX, background_rect.y + top + shadowY, done, height};
      SDL_SetRenderDrawColor(window->renderer, shadow.r, shadow.g, shadow.b, 255);
      ZT_RenderFillRect(window->renderer, &r);
      r.x -= shadowX;
      r.y -= shadowY;
      SDL_SetRenderDrawColor(window->renderer, bar.r, bar.g, bar.b, 255);
      ZT_RenderFillRect(window->renderer, &r);
    }

    window->present();
  }
  if (background)
    SDL_DestroyTexture(background);
  loading_thread.join();
}
