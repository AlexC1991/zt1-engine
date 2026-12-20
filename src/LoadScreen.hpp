#ifndef LOAD_SCREEN_HPP
#define LOAD_SCREEN_HPP

#include "ResourceManager.hpp"
#include "Config.hpp"
#include "Window.hpp"

class LoadScreen {
public:
  // The original's films before it (IntroFilms.hpp); false if the window
  // was closed while they played
  static bool films(Window * window);
  static void run(Window * window, Config * config, ResourceManager * resource_manager);
};

#endif // LOAD_SCREEN_HPP