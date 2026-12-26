#ifndef EMBED_HPP
#define EMBED_HPP

// The game inside another program's window (the ZT1 Lab app's Play view):
// zt1-engine.exe --embed <parent window handle>. The game's window becomes a
// child of that window; the parent says where it goes, and the game is
// told to come forward or go, as lines on stdin:
//   place <x> <y> <w> <h>   (device pixels, in the parent's client area;
//                            rect: the same on the screen)
//   show | hide | focus | quit
//   click <x> <y> | rclick <x> <y>   (a mouse click at the window's pixels)
//   move <x> <y>   (the mouse there, resting: hovering, tooltips)
//   press <x> <y> | release <x> <y>   (the left button down / up there:
//                      with moves between, a drag at the Lab's own pace)
//   snap   (the screen as drawn with its tooltip, tooltip.bmp)
//   elements   (every element on screen - id, name, where in the window's
//               pixels - into the log: [Elements] lines, for driving the
//               game and the original by the same clicks; then a [View] line,
//               where three tile corners are, and a [Goals] line, how a
//               scenario stands)
//   terrain <x0> <y0> <x1> <y1>   (each tile's terrain type in that
//               rectangle of tiles, a row a line - [Terrain] lines)
//   shot <file.bmp>   (the next frame as drawn, saved there - the same line
//                      the original's hook answers, so the Lab's Play
//                      picture works for both games)
//   volume <0-100>   (its own volume, src/SessionVolume.hpp)
//   open <file.zoo>   (that saved zoo loaded, from the menu or a game: the
//                      Lab opening one zoo in both games. The player's
//                      lastfile is left as it was)
//   run auto | on | hold   (auto: still while hidden; on: running even then,
//                      as the original does beside it; hold: still)
//   state   (its date and money, a [Embed] state line)
#include <SDL3/SDL.h>

#include <string>

namespace Embed {
// Makes the window a child of the parent (a handle as decimal or 0x hex);
// false if it can't
bool into(SDL_Window *window, const char *parentHandle);
// Whether --embed was given and worked
bool active();
// Asked to quit (the Lab app closing the game)
bool quitAsked();
// Embedded and not on show (the Lab on another view, or minimised): the
// game holds still - no updates, no sound - until it's shown again (unless
// told otherwise: run on, run hold)
bool hidden();
// Asked for its date and money (state): true once, then cleared
bool stateAsked();
// A saved zoo to load (open <file>): the path once, then ""
std::string openAsked();
// Real keys plus keys held by the Lab's input commands. Synthetic SDL events
// do not update SDL_GetKeyboardState; this does not change the user's keyboard.
const bool *keyboardState();
// Asked for a screenshot (snap): true once, then cleared
bool snapAsked();
// Asked for the elements on screen (elements): true once, then cleared
bool elementsAsked();
// Asked for a rectangle of tiles' terrain (terrain x0 y0 x1 y1): true once
// with its corners, then false
bool terrainAsked(int &x0, int &y0, int &x1, int &y1);
// Where the next frame is to be saved (shot <file>): the path once, then ""
std::string shotAsked();
// A switch flipped for this run only (feature <name> on|off): the line once,
// then ""
std::string featureAsked();
} // namespace Embed

#endif
