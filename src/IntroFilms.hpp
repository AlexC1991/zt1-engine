#ifndef INTRO_FILMS_HPP
#define INTRO_FILMS_HPP

#include <string>

class Window;
class IniReader;

// The two films the original plays before its loading screen: Microsoft's
// (MSLOGO) and Blue Fang's (BFLOGO), from the game's own folder - zoo.exe
// 0x52bcfd. None of them is shipped: they're played where the game is.
namespace IntroFilms {
// Plays them as zoo.ini's [UI] keys say (playMovie, playSecondMovie,
// movieVolume1/2), each skipped by a key or a click. False if the window
// was closed while they played (the original quits then)
bool play(Window *window, IniReader &ini, const std::string &gameFolder);
} // namespace IntroFilms

#endif // INTRO_FILMS_HPP
